#include "crimson_terrain.h"
#include "crimson_landscape_brush_settings.h"
#include "crimson_terrain_ground_material.h"
#include "crimson_terrain_visibility.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/image.h"
#include "scene/resources/material.h"
#include "scene/resources/image_texture.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr int TARGET_BLOCK_SIDE = 64;
constexpr int TARGET_BLOCK_BYTES = TARGET_BLOCK_SIDE * TARGET_BLOCK_SIDE;
constexpr int LEGACY_FINE_BLOCK_SIDE = 64;
constexpr int MAX_WEIGHT = 255;

bool valid_target(const StringName &p_key) {
	return !p_key.is_empty() && String(p_key).length() <= 128;
}

int target_offset(Vector2i p_position) {
	const Vector2i local = p_position % TARGET_BLOCK_SIDE;
	return local.y * TARGET_BLOCK_SIDE + local.x;
}

bool paint_blocks_have_channel(const Dictionary &p_blocks, const Rect2i &p_samples, int p_side, int p_stride, int p_channel) {
	const Vector2i first = p_samples.position / p_side;
	const Vector2i last = (p_samples.get_end() - Vector2i(1, 1)) / p_side;
	for (int by = first.y; by <= last.y; ++by) {
		for (int bx = first.x; bx <= last.x; ++bx) {
			const Vector2i index(bx, by);
			const Variant *entry = p_blocks.getptr(index);
			if (!entry) {
				continue;
			}
			const PackedByteArray block = *entry;
			const Vector2i start = index * p_side;
			const Rect2i used = p_samples.intersection(Rect2i(start, Vector2i(p_side, p_side)));
			const uint8_t *data = block.ptr();
			for (int y = used.position.y; y < used.get_end().y; ++y) {
				int offset = ((y - start.y) * p_side + used.position.x - start.x) * p_stride + p_channel;
				for (int x = 0; x < used.size.x; ++x, offset += p_stride) {
					if (data[offset] != 0) {
						return true;
					}
				}
			}
		}
	}
	return false;
}

uint8_t to_weight(real_t p_value) {
	return uint8_t(CLAMP(Math::round(p_value), real_t(0), real_t(MAX_WEIGHT)));
}

float store_layer_weight(float p_weight) {
	return Math::round(CLAMP(p_weight, 0.0f, 1.0f) * 65535.0f) / 65535.0f;
}

int material_slot(const StringName &p_layer) {
	for (int slot = 0; slot < Terrain::PAINT_LAYER_COUNT; ++slot) {
		if (p_layer == Terrain::get_paint_target_key(slot)) {
			return slot;
		}
	}
	return -1;
}

Error pack_target_image_blocks(Vector2i p_size, const PackedByteArray &p_pixels, uint8_t p_blank, bool p_keep_blank, Dictionary &r_blocks) {
	if (p_pixels.size() != int64_t(p_size.x) * p_size.y) {
		return ERR_INVALID_DATA;
	}
	const uint8_t *source = p_pixels.ptr();
	const Vector2i limit = p_size - Vector2i(1, 1);
	const Vector2i last_block = limit / TARGET_BLOCK_SIDE;
	for (int by = 0; by <= last_block.y; ++by) {
		for (int bx = 0; bx <= last_block.x; ++bx) {
			const Vector2i at(bx, by);
			const Vector2i first = at * TARGET_BLOCK_SIDE;
			const Vector2i last = (first + Vector2i(TARGET_BLOCK_SIDE - 1, TARGET_BLOCK_SIDE - 1)).min(limit);
			const int span = last.x - first.x + 1;
			bool needs_override = p_keep_blank;
			for (int y = first.y; y <= last.y && !needs_override; ++y) {
				const uint8_t *row = source + int64_t(y) * p_size.x + first.x;
				needs_override = std::any_of(row, row + span, [p_blank](uint8_t p_value) { return p_value != p_blank; });
			}
			if (!needs_override) {
				continue;
			}
			PackedByteArray block;
			const Error allocated = block.resize_initialized(TARGET_BLOCK_BYTES);
			if (allocated != OK) {
				return allocated;
			}
			uint8_t *destination = block.ptrw();
			for (int y = first.y; y <= last.y; ++y) {
				std::memcpy(destination + (y - first.y) * TARGET_BLOCK_SIDE, source + int64_t(y) * p_size.x + first.x, span);
			}
			r_blocks[at] = block;
		}
	}
	return OK;
}

#ifdef TOOLS_ENABLED
enum class PaintAllowListOwner {
	UNLOADED,
	ALLOWED,
	DISALLOWED,
};

uint8_t restrict_paint_allow_list_weight(const Terrain &p_terrain, const StringName &p_layer,
		Vector2i p_sample, uint8_t p_previous, uint8_t p_edited, HashMap<Vector2i, PaintAllowListOwner> &r_cache) {
	if (p_previous == p_edited) {
		return p_previous;
	}
	const int pitch = p_terrain.get_paint_segments_per_cell();
	const Vector2i last = p_sample / pitch;
	const Vector2i first = (last - Vector2i(p_sample.x % pitch == 0, p_sample.y % pitch == 0)).max(Vector2i());
	bool allowed = false;
	bool disallowed = false;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i cell(x, z);
			const PaintAllowListOwner *owner = r_cache.getptr(cell);
			if (!owner) {
				PaintAllowListOwner access = PaintAllowListOwner::UNLOADED;
				if (p_terrain.is_editor_terrain_component_loaded(cell)) {
					access = p_terrain.is_paint_component_allowed(p_layer, cell) ? PaintAllowListOwner::ALLOWED : PaintAllowListOwner::DISALLOWED;
				}
				owner = &r_cache.insert(cell, access)->value;
			}
			allowed = allowed || *owner == PaintAllowListOwner::ALLOWED;
			disallowed = disallowed || *owner == PaintAllowListOwner::DISALLOWED;
		}
	}
	// A shared sample can only take a new positive weight when every loaded owner allows it.
	return allowed ? (disallowed ? 0 : p_edited) : p_previous;
}
#endif // TOOLS_ENABLED
} // namespace

StringName Terrain::get_paint_target_key(int p_layer) {
	switch (p_layer) {
		case 0:
			return SNAME("base");
		case 1:
			return SNAME("layer_1");
		case 2:
			return SNAME("layer_2");
		case 3:
			return SNAME("layer_3");
		default:
			return StringName();
	}
}

PackedStringArray Terrain::get_paint_target_keys() const {
	PackedStringArray keys;
	for (int slot = 0; slot < PAINT_LAYER_COUNT; ++slot) {
		keys.push_back(get_paint_target_key(slot));
	}
	PackedStringArray custom;
	for (const KeyValue<Variant, Variant> &entry : paint_target_maps) {
		const StringName key = entry.key;
		if (material_slot(key) < 0 && !_is_generated_cut(key)) {
			custom.push_back(key);
		}
	}
	for (const KeyValue<Variant, Variant> &entry : paint_target_materials) {
		const StringName key = entry.key;
		if (!custom.has(key)) {
			custom.push_back(key);
		}
	}
	for (const String &key : imported_paint_target_keys) {
		if (!custom.has(key)) {
			custom.push_back(key);
		}
	}
	custom.sort();
	keys.append_array(custom);
	return keys;
}

PackedStringArray Terrain::get_visible_paint_target_keys() const {
	PackedStringArray keys;
	for (int slot = 0; slot < PAINT_LAYER_COUNT; ++slot) {
		keys.push_back(get_paint_target_key(slot));
	}
	PackedStringArray custom = imported_paint_target_keys;
	for (const Variant &key : paint_target_materials.keys()) {
		if (!custom.has(key) && !is_deleted_paint_target(key)) {
			custom.push_back(key);
		}
	}
	custom.sort();
	keys.append_array(custom);
	return keys;
}

PackedStringArray Terrain::get_paint_targets_in_material_order() const {
	PackedStringArray ordered;
	for (int slot = 0; slot < PAINT_LAYER_COUNT; ++slot) {
		const StringName key = get_paint_target_key(slot);
		if (!is_deleted_paint_target(key) && (slot == 0 || get_paint_layer_material(slot).is_valid() || has_paint_target_data(key))) {
			ordered.push_back(key);
		}
	}
	for (const String &key : imported_paint_target_keys) {
		if (!ordered.has(key) && !is_deleted_paint_target(key)) {
			ordered.push_back(key);
		}
	}
	for (const String &key : named_paint_material_order) {
		if (!ordered.has(key) && !is_deleted_paint_target(key)) {
			ordered.push_back(key);
		}
	}
	return ordered;
}

void Terrain::set_paint_target_display(const Dictionary &p_display) {
	Dictionary display;
	const int order = p_display.get(SNAME("order"), 0);
	if (order > 0 && order < 4) {
		display[SNAME("order")] = order;
	}
	if (bool(p_display.get(SNAME("descending"), false))) {
		display[SNAME("descending")] = true;
	}
	const PackedStringArray requested = p_display.get(SNAME("custom"), PackedStringArray());
	PackedStringArray custom;
	for (const String &key : requested) {
		if (valid_target(key) && !custom.has(key)) {
			custom.push_back(key);
		}
	}
	if (!custom.is_empty()) {
		display[SNAME("custom")] = custom;
	}
	if (paint_target_display != display) {
		paint_target_display = display;
		emit_signal(SNAME("paint_layers_changed"));
	}
}

bool Terrain::_paint_sample_in_loaded_component(Vector2i p_sample, int p_density, bool p_loaded_only) const {
	const Vector2i owner = p_sample / p_density;
	const Vector2i first = owner - Vector2i(p_sample.x % p_density == 0, p_sample.y % p_density == 0);
	for (int y = MAX(first.y, 0); y <= MIN(owner.y, cell_count.y - 1); ++y) {
		for (int x = MAX(first.x, 0); x <= MIN(owner.x, cell_count.x - 1); ++x) {
			const Vector2i cell(x, y);
			if (has_terrain_component(cell) && (!p_loaded_only || is_cell_preview_visible(cell))) {
				return true;
			}
		}
	}
	return false;
}

bool Terrain::is_paint_target_used(const StringName &p_layer) const {
	const bool streamed = Object::cast_to<StreamingWorld>(get_parent()) != nullptr;
#ifdef TOOLS_ENABLED
	const bool editor = Engine::get_singleton()->is_editor_hint();
#endif
	HashMap<Vector2i, bool> loaded;
	const auto component_loaded = [&](Vector2i p_cell) {
		if (const bool *entry = loaded.getptr(p_cell)) {
			return *entry;
		}
		bool eligible;
#ifdef TOOLS_ENABLED
		if (editor) {
			eligible = is_editor_terrain_component_loaded(p_cell);
		} else
#endif
		{
			eligible = has_terrain_component(p_cell) && (!streamed || is_cell_preview_visible(p_cell));
		}
		loaded.insert(p_cell, eligible);
		return eligible;
	};
	const auto sample_loaded = [&](Vector2i p_sample, int p_density) {
		const Vector2i owner = p_sample / p_density;
		const bool column_edge = p_sample.x % p_density == 0;
		const bool row_edge = p_sample.y % p_density == 0;
		return component_loaded(owner) ||
				(column_edge && component_loaded(owner - Vector2i(1, 0))) ||
				(row_edge && component_loaded(owner - Vector2i(0, 1))) ||
				(column_edge && row_edge && component_loaded(owner - Vector2i(1, 1)));
	};
	const Dictionary painted = paint_target_maps.get(p_layer, Dictionary());
	if (paint_target_segments > 0) {
		const Vector2i limit = cell_count * paint_target_segments;
		for (const KeyValue<Variant, Variant> &entry : painted) {
			const Vector2i origin = Vector2i(entry.key) * TARGET_BLOCK_SIDE;
			const Vector2i size = (limit - origin + Vector2i(1, 1)).min(Vector2i(TARGET_BLOCK_SIDE, TARGET_BLOCK_SIDE));
			const PackedByteArray bytes = entry.value;
			const uint8_t *data = bytes.ptr();
			for (int y = 0; y < size.y; ++y) {
				for (int x = 0; x < size.x; ++x) {
					if (data[y * TARGET_BLOCK_SIDE + x] != 0 && sample_loaded(origin + Vector2i(x, y), paint_target_segments)) {
						return true;
					}
				}
			}
		}
	}
	const int slot = material_slot(p_layer);
	if (slot < 0 || (slot == 0 && get_paint_layer_material(0).is_null()) ||
			(fine_paint_weights.is_empty() && legacy_paint_weights.is_empty())) {
		return false;
	}
	if (slot > 0) {
		const int stride = PAINT_LAYER_COUNT - 1;
		const Vector2i limit = cell_count * PAINT_SEGMENTS_PER_CELL;
		for (const KeyValue<Variant, Variant> &entry : fine_paint_weights) {
			const Vector2i origin = Vector2i(entry.key) * LEGACY_FINE_BLOCK_SIDE;
			const Vector2i size = (limit - origin + Vector2i(1, 1)).min(Vector2i(LEGACY_FINE_BLOCK_SIDE, LEGACY_FINE_BLOCK_SIDE));
			const PackedByteArray bytes = entry.value;
			const uint8_t *data = bytes.ptr();
			for (int y = 0; y < size.y; ++y) {
				for (int x = 0; x < size.x; ++x) {
					const int index = (y * LEGACY_FINE_BLOCK_SIDE + x) * stride + slot - 1;
					const Vector2i sample = origin + Vector2i(x, y);
					if (data[index] != 0 && sample_loaded(sample, PAINT_SEGMENTS_PER_CELL) &&
							_sample_paint_target(p_layer, Vector2(sample) / PAINT_SEGMENTS_PER_CELL) > 0.0) {
						return true;
					}
				}
			}
		}
	}
	for (int y = 0; y < cell_count.y; ++y) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, y);
			if (!component_loaded(cell)) {
				continue;
			}
			for (int row = 0; row <= SEGMENTS_PER_CELL; ++row) {
				for (int column = 0; column <= SEGMENTS_PER_CELL; ++column) {
					if (_sample_paint_target(p_layer, Vector2(cell) + Vector2(column, row) / SEGMENTS_PER_CELL) > 0.0) {
						return true;
					}
				}
			}
		}
	}
	return false;
}

bool Terrain::can_edit_paint_targets() const {
	return _has_height_data() && !terrain_save_in_progress &&
			(!height_edit_layers.is_enabled() || _is_paint_edit_layer_editable(height_edit_layers.get_selected_layer()));
}

bool Terrain::fill_paint_target_layer(const StringName &p_layer, bool p_fill) {
	if (!can_edit_paint_targets() || !get_paint_targets_in_material_order().has(p_layer)) {
		return false;
	}
	const bool streamed = Object::cast_to<StreamingWorld>(get_parent()) != nullptr;
#ifdef TOOLS_ENABLED
	const bool editor = Engine::get_singleton()->is_editor_hint();
#endif
	HashSet<Vector2i> loaded;
	for (int z = 0; z < cell_count.y; ++z) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, z);
#ifdef TOOLS_ENABLED
			// Editor component ownership and loading are independent of the viewport's detail meshes.
			if (editor) {
				if (is_editor_terrain_component_loaded(cell)) {
					loaded.insert(cell);
				}
				continue;
			}
#endif
			if (has_terrain_component(cell) && (!streamed || is_cell_preview_visible(cell))) {
				loaded.insert(cell);
			}
		}
	}
	if (loaded.is_empty()) {
		return false;
	}
	const int pitch = get_paint_segments_per_cell();
	const uint8_t weight = p_fill ? MAX_WEIGHT : 0;
	const Rect2i samples(Vector2i(), _paint_target_size());
	const Rect2i changed = _edit_paint_samples(p_layer, samples, [&](const Vector2i &p_position, uint8_t p_previous) {
		const Vector2i cell = p_position / pitch;
		const bool column_edge = p_position.x % pitch == 0;
		const bool row_edge = p_position.y % pitch == 0;
		const bool has_loaded_owner = loaded.has(cell) ||
				(column_edge && loaded.has(cell - Vector2i(1, 0))) ||
				(row_edge && loaded.has(cell - Vector2i(0, 1))) ||
				(column_edge && row_edge && loaded.has(cell - Vector2i(1, 1)));
		return has_loaded_owner ? weight : p_previous;
	});
	_refresh_paint_target_cells(changed);
	return changed.has_area();
}

#ifdef TOOLS_ENABLED
bool Terrain::delete_paint_target_layer(const StringName &p_key) {
	if (p_key == SNAME("base") || !can_edit_paint_targets() || !get_paint_targets_in_material_order().has(p_key)) {
		return false;
	}
	HashSet<Vector2i> loaded;
	for (int y = 0; y < cell_count.y; ++y) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, y);
			const NodePath owner = landscape_component_levels.get(cell, NodePath());
			if (has_terrain_component(cell) && !hidden_overview_cells.has(cell) && (owner.is_empty() || get_node_or_null(owner))) {
				loaded.insert(cell);
			}
		}
	}
	const int pitch = get_paint_segments_per_cell();
	const Rect2i changed = _edit_paint_samples(p_key, Rect2i(Vector2i(), _paint_target_size()), [&](const Vector2i &p_at, uint8_t p_previous) -> uint8_t {
		if (p_previous == 0) {
			return 0;
		}
		const Vector2i owner = p_at / pitch;
		const Vector2i first = owner - Vector2i(p_at.x % pitch == 0, p_at.y % pitch == 0);
		for (int y = first.y; y <= owner.y; ++y) {
			for (int x = first.x; x <= owner.x; ++x) {
				if (loaded.has(Vector2i(x, y))) {
					return 0;
				}
			}
		}
		return p_previous;
	}, true);
	_refresh_paint_target_cells(changed);
	imported_paint_target_keys.erase(p_key);
	set_paint_target_material(p_key, Ref<Material>());
	PackedStringArray deleted = deleted_paint_target_keys;
	deleted.push_back(p_key);
	_set_deleted_paint_target_keys(deleted);
	return true;
}
#endif

void Terrain::_set_imported_paint_target_keys(const PackedStringArray &p_keys) {
	imported_paint_target_keys.clear();
	for (const String &key : p_keys) {
		if (valid_target(key) && material_slot(key) < 0 && !imported_paint_target_keys.has(key)) {
			imported_paint_target_keys.push_back(key);
		}
	}
}

void Terrain::_set_deleted_paint_target_keys(const PackedStringArray &p_keys) {
	PackedStringArray validated;
	for (const String &key : p_keys) {
		if (key != "base" && valid_target(key) && !validated.has(key)) {
			validated.push_back(key);
		}
	}
	if (validated == deleted_paint_target_keys) {
		return;
	}
	deleted_paint_target_keys = validated;
	_refresh_paint_blend_projection();
	if (is_inside_tree()) {
		emit_signal(SNAME("paint_layers_changed"));
	}
}

StringName Terrain::_editor_paint_target_key(int p_layer) const {
	if (p_layer < PAINT_LAYER_COUNT) {
		const StringName key = get_paint_target_key(p_layer);
		return is_deleted_paint_target(key) ? StringName() : key;
	}
	const PackedStringArray keys = get_visible_paint_target_keys();
	return p_layer < keys.size() ? StringName(keys[p_layer]) : StringName();
}

Ref<Material> Terrain::get_paint_target_material(const StringName &p_layer) const {
	const int slot = material_slot(p_layer);
	return slot >= 0 ? get_paint_layer_material(slot) : Ref<Material>(paint_target_materials.get(p_layer, Variant()));
}

bool Terrain::configure_named_paint_material(const Ref<ShaderMaterial> &p_material, const Rect2i &p_region, int p_samples_per_cell, int p_near_snow_samples_per_cell) const {
	if (p_material.is_null() || !p_region.has_area() || p_samples_per_cell <= 0 || !has_terrain() || paint_target_materials.is_empty() || paint_target_maps.is_empty()) {
		clear_crimson_terrain_named_paint(p_material);
		return false;
	}
	TypedArray<Material> materials;
	Vector<StringName> targets;
	targets.push_back(SNAME("layer_1"));
	targets.push_back(SNAME("layer_2"));
	targets.push_back(SNAME("layer_3"));
	targets.push_back(SNAME("base"));
	const int pitch = paint_target_segments;
	const Vector2i first = (p_region.position * pitch - Vector2i(1, 1)).max(Vector2i()) / TARGET_BLOCK_SIDE;
	const Vector2i last = ((p_region.get_end() * pitch + Vector2i(1, 1)).min(cell_count * pitch)) / TARGET_BLOCK_SIDE;
	const Rect2i included(first, last - first + Vector2i(1, 1));
	bool snow = p_near_snow_samples_per_cell > p_samples_per_cell && crimson_terrain_ground_has_snow(p_material);
	for (const String &name : get_visible_paint_target_keys()) {
		const StringName target(name);
		const Ref<Material> material = get_paint_target_material(target);
		if (material_slot(target) >= 0 || material.is_null()) {
			continue;
		}
		const Dictionary blocks = paint_target_maps.get(target, Dictionary());
		bool active = false;
		for (const KeyValue<Variant, Variant> &entry : blocks) {
			if (included.has_point(entry.key)) {
				active = true;
				break;
			}
		}
		if (active) {
			targets.push_back(target);
			materials.push_back(material);
			if (!snow && p_near_snow_samples_per_cell > p_samples_per_cell) {
				snow = bool(material->get_meta(SNAME("crimson_terrain_snow_surface"), false));
			}
		}
	}
	if (materials.is_empty()) {
		clear_crimson_terrain_named_paint(p_material);
		return false;
	}

	const int planes = (targets.size() + 3) / 4;
	int samples_per_cell = snow ? p_near_snow_samples_per_cell : p_samples_per_cell;
	Vector2i size = p_region.size * samples_per_cell + Vector2i(3, 3);
	// Preserve painted contours where a low-detail mesh meets a resident tile.
	// Keep the temporary RGBA8 mask arrays within 16 MiB per near patch.
	while (samples_per_cell > p_samples_per_cell && int64_t(size.x) * size.y * planes > 4 * 1024 * 1024) {
		samples_per_cell = MAX(p_samples_per_cell, samples_per_cell / 2);
		size = p_region.size * samples_per_cell + Vector2i(3, 3);
	}
	const Vector2i origin = p_region.position * samples_per_cell - Vector2i(1, 1);
	const Vector2i limit = cell_count * samples_per_cell;
	Vector<PackedByteArray> pixel_planes;
	Vector<uint8_t *> output;
	ERR_FAIL_COND_V(pixel_planes.resize(planes) != OK || output.resize(planes) != OK, false);
	for (int plane = 0; plane < planes; ++plane) {
		PackedByteArray &pixels = pixel_planes.write[plane];
		ERR_FAIL_COND_V(pixels.resize_initialized(int64_t(size.x) * size.y * 4) != OK, false);
		output.write[plane] = pixels.ptrw();
	}
	Vector<StringName> groups;
	Vector<int> target_group;
	ERR_FAIL_COND_V(target_group.resize(targets.size()) != OK, false);
	for (int i = 0; i < targets.size(); ++i) {
		const StringName group = paint_edit_layer_base != 0 && get_paint_target_blend_mode(targets[i]) == PAINT_BLEND_ADVANCED
				? StringName()
				: _paint_blend_group_key(targets[i]);
		target_group.write[i] = -1;
		if (!group.is_empty()) {
			int index = groups.find(group);
			if (index < 0) {
				index = groups.size();
				groups.push_back(group);
			}
			target_group.write[i] = index;
		}
	}
	Vector<real_t> weights;
	Vector<real_t> group_totals;
	ERR_FAIL_COND_V(weights.resize(targets.size()) != OK || group_totals.resize(groups.size()) != OK, false);
	real_t *values = weights.ptrw();
	real_t *totals = group_totals.ptrw();
	for (int z = 0; z < size.y; ++z) {
		for (int x = 0; x < size.x; ++x) {
			const Vector2 at = Vector2((origin + Vector2i(x, z)).clamp(Vector2i(), limit)) / samples_per_cell;
			for (int group = 0; group < groups.size(); ++group) {
				totals[group] = 0.0;
			}
			for (int i = 0; i < targets.size(); ++i) {
				values[i] = is_deleted_paint_target(targets[i]) ? 0.0 : _sample_paint_target(targets[i], at);
				if (target_group[i] >= 0) {
					totals[target_group[i]] += values[i];
				}
			}
			for (int i = 0; i < targets.size(); ++i) {
				if (target_group[i] >= 0) {
					const real_t total = totals[target_group[i]];
					if (total > 0.0) {
						values[i] /= groups[target_group[i]] == SNAME("legacy") ? total : MAX(real_t(1.0), total);
					}
				}
			}
			values[3] = MAX(real_t(0.0), values[3] - _sample_legacy_paint_target(at, 0));
			const int64_t texel = (int64_t(z) * size.x + x) * 4;
			for (int target = 0; target < targets.size(); ++target) {
				output[target / 4][texel + target % 4] = to_weight(values[target] * MAX_WEIGHT);
			}
		}
	}
	Vector<Ref<Image>> images;
	for (int plane = 0; plane < planes; ++plane) {
		images.push_back(Image::create_from_data(size.x, size.y, false, Image::FORMAT_RGBA8, pixel_planes[plane]));
	}
	Ref<Texture2DArray> atlas;
	atlas.instantiate();
	ERR_FAIL_COND_V(atlas->create_from_images(images) != OK, false);
	const Vector2 uv_scale = Vector2(real_t(samples_per_cell) / cell_size, real_t(samples_per_cell) / cell_size) / Vector2(size);
	const Vector2 uv_offset = Vector2(1.5, 1.5) / Vector2(size) - Vector2(p_region.position * cell_size) * uv_scale;
	set_crimson_terrain_named_paint(p_material, materials, atlas, Vector4(uv_scale.x, uv_scale.y, uv_offset.x, uv_offset.y));
	return true;
}

void Terrain::load_streaming_paint_targets(const Ref<Image> &p_distant_heightfield) {
	if (_has_height_data() || p_distant_heightfield.is_null() ||
			!p_distant_heightfield->has_meta(SNAME("terrain_paint_target_state"))) {
		return;
	}
	const int pitch = p_distant_heightfield->get_meta(SNAME("terrain_height_segments_per_cell"), SEGMENTS_PER_CELL);
	if (is_supported_height_resolution(pitch)) {
		height_segments_per_cell = pitch;
		_load_paint_weights(p_distant_heightfield);
	}
}

void Terrain::set_paint_target_material(const StringName &p_layer, const Ref<Material> &p_material) {
	ERR_FAIL_COND(!valid_target(p_layer));
	const int slot = material_slot(p_layer);
	if (slot >= 0) {
		set_paint_layer_material(slot, p_material);
	} else {
		ERR_FAIL_COND(p_material.is_valid() && !Object::cast_to<BaseMaterial3D>(p_material.ptr()));
		Dictionary materials = paint_target_materials.duplicate();
		if (p_material.is_null()) {
			materials.erase(p_layer);
		} else {
			materials[p_layer] = p_material;
		}
		_set_named_paint_materials(materials);
	}
	if (p_material.is_valid() && is_deleted_paint_target(p_layer)) {
		PackedStringArray deleted = deleted_paint_target_keys;
		deleted.erase(p_layer);
		_set_deleted_paint_target_keys(deleted);
	}
}

real_t Terrain::get_paint_target_hardness(const StringName &p_layer) const {
	const int slot = material_slot(p_layer);
	return slot >= 0 ? paint_layer_hardness[slot] : real_t(named_paint_target_hardness.get(p_layer, 0.0));
}

void Terrain::set_paint_target_hardness(const StringName &p_layer, real_t p_hardness) {
	ERR_FAIL_COND(!valid_target(p_layer) || !Math::is_finite(p_hardness));
	const int slot = material_slot(p_layer);
	if (slot >= 0) {
		Vector4 hardness = paint_layer_hardness;
		hardness[slot] = p_hardness;
		set_paint_layer_hardness(hardness);
		return;
	}
	const real_t hardness = CLAMP(p_hardness, real_t(0.0), real_t(1.0));
	if (hardness == get_paint_target_hardness(p_layer)) {
		return;
	}
	if (hardness > 0.0) {
		named_paint_target_hardness[p_layer] = hardness;
	} else {
		named_paint_target_hardness.erase(p_layer);
	}
	emit_signal(SNAME("paint_layer_hardness_changed"));
}

void Terrain::_set_named_paint_target_hardness(const Dictionary &p_hardness) {
	Dictionary validated;
	for (const KeyValue<Variant, Variant> &entry : p_hardness) {
		const StringName layer = entry.key;
		const real_t hardness = entry.value;
		if (valid_target(layer) && material_slot(layer) < 0 && Math::is_finite(hardness) && hardness > 0.0) {
			validated[layer] = MIN(hardness, real_t(1.0));
		}
	}
	if (validated != named_paint_target_hardness) {
		named_paint_target_hardness = validated;
		emit_signal(SNAME("paint_layer_hardness_changed"));
	}
}

Dictionary Terrain::_get_paint_edit_layer_state() const {
	Dictionary state;
	if (paint_edit_layer_base != 0) {
		state[SNAME("base")] = paint_edit_layer_base;
		state[SNAME("maps")] = paint_edit_layer_maps.duplicate(true);
		state[SNAME("absolute")] = paint_edit_layer_absolute.duplicate(true);
		state[SNAME("alpha")] = paint_edit_layer_alpha.duplicate();
		state[SNAME("subtractive")] = paint_edit_layer_subtractive.duplicate();
		state[SNAME("segments")] = paint_target_segments;
	}
	return state;
}

bool Terrain::_set_paint_edit_layer_state(const Dictionary &p_state) {
	const int64_t base = p_state.get(SNAME("base"), int64_t(0));
	const int resolution = p_state.get(SNAME("segments"), get_paint_segments_per_cell());
	if (base < 0 || resolution <= 0 || (!is_supported_height_resolution(resolution) && resolution != paint_resolution)) {
		return false;
	}
	const auto validate_sources = [this, resolution](const Dictionary &p_sources, Dictionary &r_sources) {
		for (const KeyValue<Variant, Variant> &source : p_sources) {
			if (source.key.get_type() != Variant::INT || int64_t(source.key) <= 0 || source.value.get_type() != Variant::DICTIONARY) {
				return false;
			}
			Dictionary row;
			row[SNAME("maps")] = source.value;
			row[SNAME("segments")] = resolution;
			Dictionary maps, groups, allow;
			int segments = 0;
			if (!_validate_paint_target_state(row, maps, segments, groups, allow)) {
				return false;
			}
			r_sources[source.key] = maps;
		}
		return true;
	};
	Dictionary maps, absolute, alpha, subtractive;
	if (!validate_sources(p_state.get(SNAME("maps"), Dictionary()), maps) ||
			!validate_sources(p_state.get(SNAME("absolute"), Dictionary()), absolute)) {
		return false;
	}
	const Dictionary alphas = p_state.get(SNAME("alpha"), Dictionary());
	for (const KeyValue<Variant, Variant> &entry : alphas) {
		const real_t opacity = entry.value;
		if (entry.key.get_type() != Variant::INT || int64_t(entry.key) <= 0 || !Math::is_finite(opacity) || opacity < 0.0 || opacity > 1.0) {
			return false;
		}
		alpha[entry.key] = opacity;
	}
	const Dictionary blend = p_state.get(SNAME("subtractive"), Dictionary());
	for (const KeyValue<Variant, Variant> &entry : blend) {
		if (entry.key.get_type() != Variant::INT || int64_t(entry.key) <= 0 || entry.value.get_type() != Variant::PACKED_STRING_ARRAY) {
			return false;
		}
		const PackedStringArray targets = entry.value;
		for (const String &target : targets) {
			if (!valid_target(target)) {
				return false;
			}
		}
		subtractive[entry.key] = targets;
	}
	paint_edit_layer_base = base;
	paint_edit_layer_maps = maps;
	paint_edit_layer_absolute = absolute;
	paint_edit_layer_alpha = alpha;
	paint_edit_layer_subtractive = subtractive;
	if (base > 0) {
		paint_target_segments = resolution;
	}
	return true;
}

void Terrain::_initialize_paint_edit_layers() {
	if (!height_edit_layers.is_enabled() || paint_edit_layer_base != 0) {
		return;
	}
	_ensure_paint_target_grid();
	const Dictionary base = height_edit_layers.get_layers()[0];
	paint_edit_layer_base = base["id"];
	paint_edit_layer_maps[paint_edit_layer_base] = paint_target_maps.duplicate();
	paint_target_state_dirty = true;
}

void Terrain::_remove_paint_edit_layer(int64_t p_id) {
	paint_edit_layer_maps.erase(p_id);
	paint_edit_layer_absolute.erase(p_id);
	paint_edit_layer_alpha.erase(p_id);
	paint_edit_layer_subtractive.erase(p_id);
}

void Terrain::set_landscape_spline_paint_layer(int64_t p_layer_id, const Dictionary &p_targets) {
	if (!_has_height_data() || (p_layer_id != 0 && !height_edit_layers.has_layer(p_layer_id))) {
		return;
	}
	_initialize_paint_edit_layers();
	if (paint_spline_layer_id == p_layer_id && paint_spline_layer_targets == p_targets) {
		return;
	}
	Dictionary candidate, groups, allow;
	int segments = 0;
	Dictionary data;
	data[SNAME("maps")] = p_targets;
	data[SNAME("segments")] = paint_target_segments;
	ERR_FAIL_COND(!_validate_paint_target_state(data, candidate, segments, groups, allow));
	paint_spline_layer_id = p_layer_id;
	paint_spline_layer_targets = p_layer_id != 0 ? candidate : Dictionary();
	_refresh_paint_edit_layers();
}

bool Terrain::_is_paint_edit_layer_editable(int64_t p_id) const {
	for (const Variant &record : height_edit_layers.get_layers()) {
		const Dictionary layer = record;
		if (int64_t(layer["id"]) == p_id) {
			return bool(layer["visible"]) && !bool(layer["locked"]) && int(layer["blend"]) != CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND;
		}
	}
	return false;
}

float Terrain::get_paint_edit_layer_alpha(int64_t p_id) const {
	return paint_edit_layer_alpha.get(p_id, 1.0);
}

bool Terrain::set_paint_edit_layer_alpha(int64_t p_id, float p_alpha) {
	if (!_has_height_data() || !height_edit_layers.has_layer(p_id) || !Math::is_finite(p_alpha) || !_is_paint_edit_layer_editable(p_id)) {
		return false;
	}
	_initialize_paint_edit_layers();
	const float alpha = CLAMP(p_alpha, 0.0f, 1.0f);
	if (alpha == get_paint_edit_layer_alpha(p_id)) {
		return false;
	}
	paint_edit_layer_alpha[p_id] = alpha;
	_refresh_paint_edit_layers();
	return true;
}

bool Terrain::is_paint_edit_layer_subtractive(int64_t p_id, const StringName &p_target) const {
	const PackedStringArray targets = paint_edit_layer_subtractive.get(p_id, PackedStringArray());
	return targets.has(p_target);
}

bool Terrain::set_paint_edit_layer_subtractive(int64_t p_id, const StringName &p_target, bool p_enabled) {
	if (!_has_height_data() || !valid_target(p_target) || !_is_paint_edit_layer_editable(p_id) || terrain_save_in_progress ||
			is_paint_edit_layer_subtractive(p_id, p_target) == p_enabled) {
		return false;
	}
	_initialize_paint_edit_layers();
	PackedStringArray targets = paint_edit_layer_subtractive.get(p_id, PackedStringArray());
	if (p_enabled) {
		targets.append(p_target);
		paint_edit_layer_subtractive[p_id] = targets;
	} else {
		targets.erase(p_target);
		if (targets.is_empty()) {
			paint_edit_layer_subtractive.erase(p_id);
		} else {
			paint_edit_layer_subtractive[p_id] = targets;
		}
	}
	_refresh_paint_edit_layers();
	return true;
}

real_t Terrain::_sample_active_paint_edit_layer(const StringName &p_target, Vector2 p_cell_position) const {
	if (paint_edit_layer_base == 0) {
		return _sample_paint_target(p_target, p_cell_position);
	}
	const int64_t layer = height_edit_layers.get_selected_layer();
	const Dictionary targets = paint_edit_layer_maps.get(layer, Dictionary());
	const Dictionary blocks = targets.get(p_target, Dictionary());
	const Vector2i limit = cell_count * paint_target_segments;
	const Vector2 sample = (p_cell_position * paint_target_segments).clamp(Vector2(), Vector2(limit));
	const Vector2i first = sample.floor();
	const Vector2i last = (first + Vector2i(1, 1)).min(limit);
	const Vector2 fraction = sample - Vector2(first);
	const auto read = [&](Vector2i p_at) -> real_t {
		const Variant *data = blocks.getptr(p_at / TARGET_BLOCK_SIDE);
		if (data) {
			return real_t(PackedByteArray(*data)[target_offset(p_at)]) / MAX_WEIGHT;
		}
		return layer == paint_edit_layer_base ? _sample_legacy_paint_target(Vector2(p_at) / paint_target_segments, material_slot(p_target)) : 0.0;
	};
	const real_t a = read(first);
	if (fraction == Vector2()) {
		return a;
	}
	return Math::lerp(Math::lerp(a, read(Vector2i(last.x, first.y)), fraction.x), Math::lerp(read(Vector2i(first.x, last.y)), read(last), fraction.x), fraction.y);
}

PackedByteArray Terrain::_compose_paint_layer_block(Vector2i p_block, const StringName &p_target, int64_t p_before_layer, const Array &p_layers) const {
	const int target_slot = material_slot(p_target);
	const bool use_advanced = get_paint_target_blend_mode(p_target) == PAINT_BLEND_ADVANCED;
	const StringName group = use_advanced ? _paint_blend_group_key(p_target) : StringName();
	Vector<float> composed;
	ERR_FAIL_COND_V(composed.resize_initialized(TARGET_BLOCK_BYTES) != OK, PackedByteArray());
	float *out = composed.ptrw();
	const Vector2i origin = p_block * TARGET_BLOCK_SIDE;
	const Vector2i limit = cell_count * paint_target_segments;
	const Vector2i local_last = (limit - origin).min(Vector2i(TARGET_BLOCK_SIDE - 1, TARGET_BLOCK_SIDE - 1));
	for (const Variant &entry : p_layers) {
		const Dictionary layer = entry;
		const int64_t id = layer["id"];
		if (id == p_before_layer) {
			break;
		}
		const float alpha = get_paint_edit_layer_alpha(id);
		if (!bool(layer["visible"]) || alpha == 0.0f) {
			continue;
		}
		const Dictionary targets = paint_edit_layer_maps.get(id, Dictionary());
		const Dictionary absolute = paint_edit_layer_absolute.get(id, Dictionary());
		if (id == paint_spline_layer_id) {
			const PackedByteArray coverage = Dictionary(paint_spline_layer_targets.get(p_target, Dictionary())).get(p_block, PackedByteArray());
			if (!coverage.is_empty()) {
				for (int i = 0; i < TARGET_BLOCK_BYTES; ++i) {
					out[i] = store_layer_weight(Math::lerp(out[i], 1.0f, alpha * float(coverage[i]) / MAX_WEIGHT));
				}
			}
		}
		const PackedByteArray surface = Dictionary(absolute.get(p_target, Dictionary())).get(p_block, PackedByteArray());
		if (!surface.is_empty()) {
			for (int i = 0; i < TARGET_BLOCK_BYTES; ++i) {
				out[i] = store_layer_weight(Math::lerp(out[i], float(surface[i]) / MAX_WEIGHT, alpha));
			}
			continue;
		}
		const PackedByteArray authored = Dictionary(targets.get(p_target, Dictionary())).get(p_block, PackedByteArray());
		const bool subtractive = is_paint_edit_layer_subtractive(id, p_target);
		Vector<PackedByteArray> peers;
		if (use_advanced && !subtractive) {
			for (const KeyValue<Variant, Variant> &target : targets) {
				// Subtraction applies to the peer's own output. Its authored coverage still weights the group.
				if (StringName(target.key) != p_target && !_is_generated_cut(target.key) && !is_deleted_paint_target(target.key) && _paint_blend_group_key(target.key) == group) {
					const PackedByteArray samples = Dictionary(target.value).get(p_block, PackedByteArray());
					if (!samples.is_empty()) {
						peers.push_back(samples);
					}
				}
			}
		}
		const bool fallback = id == paint_edit_layer_base && target_slot >= 0 && authored.is_empty();
		if (authored.is_empty() && !fallback && peers.is_empty()) {
			continue;
		}
		for (int y = 0; y <= local_last.y; ++y) {
			for (int x = 0; x <= local_last.x; ++x) {
				const int i = y * TARGET_BLOCK_SIDE + x;
				const float own = fallback ? _sample_legacy_paint_target(Vector2(origin + Vector2i(x, y)) / paint_target_segments, target_slot) : (authored.is_empty() ? 0.0f : float(authored[i]) / MAX_WEIGHT);
				float total = own;
				for (const PackedByteArray &peer : peers) {
					total += float(peer[i]) / MAX_WEIGHT;
				}
				const float factor = total * alpha;
				if (subtractive) {
					out[i] = store_layer_weight(out[i] - own * alpha);
				} else if (use_advanced) {
					out[i] = store_layer_weight(out[i] * (1.0f - MIN(factor, 1.0f)) + own * alpha / MAX(factor, 1.0f));
				} else {
					out[i] = store_layer_weight(out[i] + own * alpha);
				}
			}
		}
	}
	PackedByteArray bytes;
	ERR_FAIL_COND_V(bytes.resize(TARGET_BLOCK_BYTES) != OK, PackedByteArray());
	uint8_t *data = bytes.ptrw();
	for (int i = 0; i < TARGET_BLOCK_BYTES; ++i) {
		data[i] = to_weight(out[i] * MAX_WEIGHT);
	}
	return bytes;
}

void Terrain::_refresh_paint_edit_layers(const Rect2i &p_region) {
	if (paint_edit_layer_base == 0) {
		return;
	}
	const Vector2i limit = cell_count * paint_target_segments;
	const Rect2i bounds = p_region.has_area() ? p_region : Rect2i(Vector2i(), limit + Vector2i(1, 1));
	const Vector2i first = bounds.position / TARGET_BLOCK_SIDE;
	const Vector2i last = (bounds.get_end() - Vector2i(1, 1)) / TARGET_BLOCK_SIDE;
	const Rect2i blocks_bounds(first, last - first + Vector2i(1, 1));
	const Array layers = height_edit_layers.get_layers();
	HashSet<Vector2i> blocks;
	HashSet<StringName> targets;
	const auto collect = [&](const Dictionary &maps) {
		for (const KeyValue<Variant, Variant> &target : maps) {
			targets.insert(target.key);
			const Dictionary values = target.value;
			for (const Variant &key : values.keys()) {
				const Vector2i block = key;
				if (blocks_bounds.has_point(block)) {
					blocks.insert(block);
				}
			}
		}
	};
	collect(paint_target_maps);
	for (const KeyValue<Variant, Variant> &source : paint_edit_layer_maps) {
		collect(source.value);
	}
	for (const KeyValue<Variant, Variant> &source : paint_edit_layer_absolute) {
		collect(source.value);
	}
	collect(paint_spline_layer_targets);
	const auto collect_legacy = [&](const Dictionary &values, int p_pitch) {
		if (values.is_empty()) {
			return;
		}
		for (int slot = 1; slot < PAINT_LAYER_COUNT; ++slot) {
			targets.insert(get_paint_target_key(slot));
		}
		const real_t scale = real_t(paint_target_segments) / p_pitch;
		for (const Variant &key : values.keys()) {
			const Vector2i old_sample = Vector2i(key) * TARGET_BLOCK_SIDE;
			const Vector2i begin = (Vector2(old_sample) * scale).floor();
			const Vector2i end = Vector2i((Vector2(old_sample + Vector2i(TARGET_BLOCK_SIDE, TARGET_BLOCK_SIDE)) * scale).ceil()).min(limit);
			const Rect2i legacy_bounds(begin / TARGET_BLOCK_SIDE, end / TARGET_BLOCK_SIDE - begin / TARGET_BLOCK_SIDE + Vector2i(1, 1));
			const Rect2i overlap = legacy_bounds.intersection(blocks_bounds);
			for (int y = overlap.position.y; y < overlap.get_end().y; ++y) {
				for (int x = overlap.position.x; x < overlap.get_end().x; ++x) {
					blocks.insert(Vector2i(x, y));
				}
			}
		}
	};
	collect_legacy(legacy_paint_weights, SEGMENTS_PER_CELL);
	collect_legacy(fine_paint_weights, PAINT_SEGMENTS_PER_CELL);
	Rect2i changed;
	for (const StringName &target : targets) {
		Dictionary effective = Dictionary(paint_target_maps.get(target, Dictionary())).duplicate();
		for (const Vector2i &block : blocks) {
			const PackedByteArray merged = _compose_paint_layer_block(block, target, 0, layers);
			if (merged.is_empty()) {
				continue;
			}
			const PackedByteArray previous = effective.get(block, PackedByteArray());
			if (previous == merged) {
				continue;
			}
			const bool has_values = std::any_of(merged.begin(), merged.end(), [](uint8_t value) { return value != 0; });
			const bool keep_legacy_override = material_slot(target) >= 0 && (!legacy_paint_weights.is_empty() || !fine_paint_weights.is_empty());
			if (has_values || keep_legacy_override) {
				effective[block] = merged;
			} else if (!effective.erase(block)) {
				continue;
			}
			const Rect2i affected(block * TARGET_BLOCK_SIDE, Vector2i(TARGET_BLOCK_SIDE, TARGET_BLOCK_SIDE));
			changed = changed.has_area() ? changed.merge(affected) : affected;
		}
		if (effective.is_empty()) {
			paint_target_maps.erase(target);
		} else {
			paint_target_maps[target] = effective;
		}
	}
	paint_target_state_dirty = true;
	if (changed.has_area()) {
		_refresh_paint_target_cells(changed.intersection(Rect2i(Vector2i(), limit + Vector2i(1, 1))), true);
	} else {
		emit_signal(SNAME("terrain_edited"));
	}
}

Ref<Image> Terrain::get_paint_edit_layer_input(int64_t p_id, const StringName &p_target) const {
	ERR_FAIL_COND_V(!_has_height_data() || !height_edit_layers.has_layer(p_id) || !valid_target(p_target), Ref<Image>());
	const Vector2i size = _paint_target_size();
	ERR_FAIL_COND_V(int64_t(size.x) * size.y > Image::MAX_PIXELS, Ref<Image>());
	const Array layers = height_edit_layers.get_layers();
	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize_initialized(int64_t(size.x) * size.y) != OK, Ref<Image>());
	uint8_t *destination = pixels.ptrw();
	for (int by = 0; by < size.y; by += TARGET_BLOCK_SIDE) {
		for (int bx = 0; bx < size.x; bx += TARGET_BLOCK_SIDE) {
			const PackedByteArray block = _compose_paint_layer_block(Vector2i(bx, by) / TARGET_BLOCK_SIDE, p_target, p_id, layers);
			ERR_FAIL_COND_V(block.is_empty(), Ref<Image>());
			const int rows = MIN(TARGET_BLOCK_SIDE, size.y - by);
			const int width = MIN(TARGET_BLOCK_SIDE, size.x - bx);
			for (int y = 0; y < rows; ++y) {
				std::memcpy(destination + (by + y) * int64_t(size.x) + bx, block.ptr() + y * TARGET_BLOCK_SIDE, width);
			}
		}
	}
	return Image::create_from_data(size.x, size.y, false, Image::FORMAT_L8, pixels);
}

Error Terrain::write_paint_edit_layer_surface(int64_t p_id, const StringName &p_target, const Ref<Image> &p_surface) {
	ERR_FAIL_COND_V(!_has_height_data() || !valid_target(p_target) || p_surface.is_null(), ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V(!_is_paint_edit_layer_editable(p_id) || terrain_save_in_progress, ERR_BUSY);
	const Vector2i size = _paint_target_size();
	ERR_FAIL_COND_V(p_surface->get_size() != size || p_surface->has_mipmaps() || (p_surface->get_format() != Image::FORMAT_L8 && p_surface->get_format() != Image::FORMAT_R8), ERR_INVALID_PARAMETER);
	_initialize_paint_edit_layers();
	const PackedByteArray samples = p_surface->get_data();
	Dictionary blocks;
	for (int by = 0; by < size.y; by += TARGET_BLOCK_SIDE) {
		for (int bx = 0; bx < size.x; bx += TARGET_BLOCK_SIDE) {
			PackedByteArray block;
			ERR_FAIL_COND_V(block.resize_initialized(TARGET_BLOCK_BYTES) != OK, ERR_OUT_OF_MEMORY);
			uint8_t *destination = block.ptrw();
			const int rows = MIN(TARGET_BLOCK_SIDE, size.y - by);
			const int width = MIN(TARGET_BLOCK_SIDE, size.x - bx);
			for (int y = 0; y < rows; ++y) {
				std::memcpy(destination + y * TARGET_BLOCK_SIDE, samples.ptr() + (by + y) * int64_t(size.x) + bx, width);
			}
			blocks[Vector2i(bx, by) / TARGET_BLOCK_SIDE] = block;
		}
	}
	Dictionary targets = Dictionary(paint_edit_layer_absolute.get(p_id, Dictionary())).duplicate();
	targets[p_target] = blocks;
	paint_edit_layer_absolute[p_id] = targets;
	_refresh_paint_edit_layers();
	return OK;
}

Dictionary Terrain::_get_paint_target_state() const {
	Dictionary state;
	if (!paint_target_maps.is_empty() || !paint_target_groups.is_empty() || !paint_component_allow_list.is_empty() || paint_edit_layer_base != 0) {
		state[SNAME("maps")] = paint_target_maps.duplicate(true);
		state[SNAME("version")] = 1;
		state[SNAME("segments")] = paint_target_segments;
		state[SNAME("groups")] = paint_target_groups.duplicate();
		state[SNAME("allow_list")] = paint_component_allow_list.duplicate();
		if (paint_edit_layer_base != 0) {
			state[SNAME("edit_layers")] = _get_paint_edit_layer_state();
		}
	}
	return state;
}

bool Terrain::_validate_paint_target_state(const Dictionary &p_state, Dictionary &r_maps, int &r_segments, Dictionary &r_groups, Dictionary &r_allow_list) const {
	if (p_state.is_empty()) {
		return true;
	}
	if (int(p_state.get(SNAME("version"), 1)) != 1) {
		return false;
	}
	const Variant maps_value = p_state.get(SNAME("maps"), Dictionary());
	const Variant groups_value = p_state.get(SNAME("groups"), Dictionary());
	const Variant allowed_value = p_state.get(SNAME("allow_list"), Dictionary());
	if (maps_value.get_type() != Variant::DICTIONARY || groups_value.get_type() != Variant::DICTIONARY || allowed_value.get_type() != Variant::DICTIONARY) {
		return false;
	}
	r_maps = Dictionary(maps_value).duplicate(true);
	r_groups = Dictionary(groups_value).duplicate();
	r_allow_list = Dictionary(allowed_value).duplicate();
	r_segments = p_state.get(SNAME("segments"), 0);
	if (r_segments < 0 || (r_segments > MAX_HEIGHT_SEGMENTS_PER_CELL && r_segments != paint_resolution) || (!r_maps.is_empty() && r_segments == 0)) {
		return false;
	}
	const Vector2i limit = cell_count * r_segments / TARGET_BLOCK_SIDE;
	for (const KeyValue<Variant, Variant> &entry : r_maps) {
		if (entry.key.get_type() != Variant::STRING_NAME || !valid_target(entry.key) || entry.value.get_type() != Variant::DICTIONARY) {
			return false;
		}
		const Dictionary blocks = entry.value;
		for (const KeyValue<Variant, Variant> &block : blocks) {
			if (block.key.get_type() != Variant::VECTOR2I || block.value.get_type() != Variant::PACKED_BYTE_ARRAY) {
				return false;
			}
			const Vector2i at = block.key;
			const PackedByteArray data = block.value;
			if (at.x < 0 || at.y < 0 || at.x > limit.x || at.y > limit.y || data.size() != TARGET_BLOCK_BYTES) {
				return false;
			}
		}
	}
	for (const KeyValue<Variant, Variant> &entry : r_groups) {
		if (entry.key.get_type() != Variant::STRING_NAME || entry.value.get_type() != Variant::STRING_NAME || !valid_target(entry.key) || !valid_target(entry.value)) {
			return false;
		}
	}
	for (const KeyValue<Variant, Variant> &entry : r_allow_list) {
		if (entry.key.get_type() != Variant::VECTOR2I || !_is_valid_cell(entry.key) || entry.value.get_type() != Variant::PACKED_STRING_ARRAY) {
			return false;
		}
	}
	return true;
}

void Terrain::_write_paint_target_state(const Ref<Image> &p_heightfield) const {
	Dictionary state = _get_paint_target_state();
	state.erase(SNAME("edit_layers")); // The source edit layers are stored alongside their shared IDs.
	if (!state.is_empty()) {
		p_heightfield->set_meta(SNAME("terrain_paint_target_state"), state);
		// The older coarse metadata is a render projection. The legacy source remains separate.
		p_heightfield->set_meta(SNAME("terrain_legacy_paint_weights"), legacy_paint_weights);
	}
}

void Terrain::_clip_paint_target_maps() {
	const Vector2i limit = cell_count * paint_target_segments / TARGET_BLOCK_SIDE;
	Dictionary clipped;
	for (const KeyValue<Variant, Variant> &entry : paint_target_maps) {
		const Dictionary blocks = entry.value;
		Dictionary keep;
		for (const KeyValue<Variant, Variant> &block : blocks) {
			const Vector2i at = block.key;
			if (at.x <= limit.x && at.y <= limit.y) {
				keep[block.key] = block.value;
			}
		}
		if (!keep.is_empty()) {
			clipped[entry.key] = keep;
		}
	}
	paint_target_maps = clipped;
	for (const Variant &key : paint_component_allow_list.keys()) {
		if (!_is_valid_cell(key)) {
			paint_component_allow_list.erase(key);
		}
	}
}

real_t Terrain::_sample_paint_target(const StringName &p_layer, const Vector2 &p_cell_position) const {
	const int slot = material_slot(p_layer);
	const Variant *entry = paint_target_maps.getptr(p_layer);
	if (!entry) {
		return _sample_legacy_paint_target(p_cell_position, slot);
	}
	const Dictionary blocks = *entry;
	const Vector2i limit = cell_count * paint_target_segments;
	const Vector2 sample = (p_cell_position * paint_target_segments).clamp(Vector2(), Vector2(limit));
	const Vector2i first = sample.floor();
	const Vector2i last = (first + Vector2i(1, 1)).min(limit);
	const Vector2 fraction = sample - Vector2(first);
	const auto read = [&](Vector2i p_sample) -> real_t {
		const Variant *value = blocks.getptr(p_sample / TARGET_BLOCK_SIDE);
		if (value) {
			const PackedByteArray bytes = *value;
			return real_t(bytes[target_offset(p_sample)]) / MAX_WEIGHT;
		}
		return _sample_legacy_paint_target(Vector2(p_sample) / paint_target_segments, slot);
	};
	const real_t northwest = read(first);
	if (fraction == Vector2()) {
		return northwest;
	}
	return Math::lerp(Math::lerp(northwest, read(Vector2i(last.x, first.y)), fraction.x),
			Math::lerp(read(Vector2i(first.x, last.y)), read(last), fraction.x), fraction.y);
}

bool Terrain::_paint_targets_intersect(const Rect2 &p_cell_region) const {
	if (paint_target_maps.is_empty()) {
		return false;
	}
	const Vector2 margin(1.0, 1.0);
	const Vector2i first = (p_cell_region.position * paint_target_segments - margin).floor().max(Vector2());
	const Vector2i last = (p_cell_region.get_end() * paint_target_segments + margin).ceil().min(Vector2(cell_count * paint_target_segments));
	for (const KeyValue<Variant, Variant> &entry : paint_target_maps) {
		if (material_slot(entry.key) < 0) {
			continue;
		}
		const Dictionary blocks = entry.value;
		for (const KeyValue<Variant, Variant> &block : blocks) {
			const Vector2i at = Vector2i(block.key) * TARGET_BLOCK_SIDE;
			if (Rect2i(at, Vector2i(TARGET_BLOCK_SIDE, TARGET_BLOCK_SIDE)).intersects(Rect2i(first, last - first + Vector2i(1, 1)))) {
				return true;
			}
		}
	}
	return false;
}

Color Terrain::_project_paint_targets(const Vector2 &p_cell_position) const {
	const StringName keys[4] = { SNAME("layer_1"), SNAME("layer_2"), SNAME("layer_3"), SNAME("base") };
	const bool explicit_base = paint_target_maps.has(keys[3]);
	Vector4 weights(0.0, 0.0, 0.0, explicit_base ? _sample_paint_target(keys[3], p_cell_position) : 0.0);
	for (int slot = 0; slot < 3; ++slot) {
		if (!is_deleted_paint_target(keys[slot])) {
			weights[slot] = _sample_paint_target(keys[slot], p_cell_position);
		}
	}
	if (!paint_target_blend_modes.is_empty() || !paint_target_groups.is_empty()) {
		StringName groups[4];
		for (int slot = 0; slot < 4; ++slot) {
			if (paint_edit_layer_base == 0 || get_paint_target_blend_mode(keys[slot]) != PAINT_BLEND_ADVANCED) {
				groups[slot] = _paint_blend_group_key(keys[slot]);
			}
		}
		const Vector4 source = weights;
		for (int slot = 0; slot < 4; ++slot) {
			if (groups[slot].is_empty()) {
				continue;
			}
			real_t sum = 0.0;
			for (int other = 0; other < 4; ++other) {
				if (groups[other] == groups[slot]) {
					sum += source[other];
				}
			}
			if (sum > 0.0) {
				weights[slot] /= groups[slot] == SNAME("legacy") ? sum : MAX(real_t(1.0), sum);
			}
		}
	}
	Vector3 overlays(weights.x, weights.y, weights.z);
	const real_t extra_base = explicit_base
			? MAX(real_t(0.0), weights.w - _sample_legacy_paint_target(p_cell_position, 0))
			: real_t(0.0);
	// The four-slot material bridge has an automatic base and normalized legacy RGB.
	const real_t total = overlays.x + overlays.y + overlays.z;
	overlays /= MAX(real_t(1.0), total + extra_base);
	const int first = to_weight(overlays.x * MAX_WEIGHT);
	const int second = to_weight((overlays.x + overlays.y) * MAX_WEIGHT);
	const int third = to_weight((overlays.x + overlays.y + overlays.z) * MAX_WEIGHT);
	return Color::from_rgba8(first, second - first, third - second, 0);
}

Color Terrain::_project_paint_targets(const Vector2i &p_fine_sample) const {
	return _project_paint_targets(Vector2(p_fine_sample) / PAINT_SEGMENTS_PER_CELL);
}

float Terrain::get_editor_layer_weight_at_height_vertex(Vector2i p_sample, int p_layer) const {
	return _sample_paint_target(get_paint_target_key(p_layer), Vector2(p_sample) / height_segments_per_cell);
}

void Terrain::_refresh_paint_target_cells(const Rect2i &p_target_region, bool p_composite_current) {
	if (p_target_region.has_area()) {
		if (paint_edit_layer_base != 0 && !p_composite_current) {
			_refresh_paint_edit_layers(p_target_region);
			return;
		}
		_refresh_generated_cuts(p_target_region);
		const real_t fine_scale = real_t(PAINT_SEGMENTS_PER_CELL) / get_paint_segments_per_cell();
		const Vector2i limit = cell_count * PAINT_SEGMENTS_PER_CELL;
		const Vector2i first = Vector2i((Vector2(p_target_region.position - Vector2i(1, 1)) * fine_scale).floor()).max(Vector2i());
		const Vector2i last = Vector2i((Vector2(p_target_region.get_end()) * fine_scale).ceil()).min(limit);
		_refresh_edited_paint_samples(Rect2i(first, last - first + Vector2i(1, 1)));
	}
}

bool Terrain::_paste_independent_region_paint(const Dictionary &p_clip, Vector2 p_center, real_t p_angle,
		real_t p_strength, real_t p_edge, Vector2 p_planar_scale, const RegionPasteBrush *p_brush) {
	const bool editor_gizmo = p_clip.has("gizmo_destination_bias");
	const bool imported_heightmap = p_clip.has("gizmo_heightmap_samples");
	const Dictionary imported_layers = p_clip.get("gizmo_layer_pixels", Dictionary());
	const Dictionary bytes_by_layer = p_clip.get("paint_target_pixels", Dictionary());
	const bool has_copied_weights = editor_gizmo ? !bytes_by_layer.is_empty() :
			!paint_target_maps.is_empty() || bool(p_clip.get("paint_has_independent_targets", false));
	if (imported_layers.is_empty() && (imported_heightmap || !has_copied_weights)) {
		return false;
	}
	const real_t gizmo_step = p_clip.get("step", 0.0);
	const real_t source_step = p_clip.get("paint_target_step", gizmo_step);
	const Vector2i gizmo_size = p_clip.get("size", Vector2i());
	const Vector2i source_size = p_clip.get("paint_target_size", gizmo_size);
	const Vector2 source_origin = p_clip.get("paint_target_origin", Vector2());
	const PackedFloat32Array source_mask = p_clip.get("coverage", PackedFloat32Array());
	const Rect2i mode_region = p_clip.get("gizmo_mode_gate_region", Rect2i());
	const PackedByteArray mode_gate = p_clip.get("gizmo_mode_gate", PackedByteArray());
	if (source_size.x < 1 || source_size.y < 1 || !Math::is_finite(source_step) || source_step <= 0.0 ||
			gizmo_size.x < 1 || gizmo_size.y < 1 || !Math::is_finite(gizmo_step) || gizmo_step <= 0.0 ||
			!p_planar_scale.is_finite() || p_planar_scale.x == 0.0 || p_planar_scale.y == 0.0 ||
			(!source_mask.is_empty() && source_mask.size() != int64_t(gizmo_size.x) * gizmo_size.y) ||
			(!mode_gate.is_empty() && (!mode_region.has_area() || mode_gate.size() != mode_region.get_area()))) {
		return false;
	}
	const real_t vertex_metres = real_t(cell_size) / height_segments_per_cell;
	const Vector2 unscaled_extent = Vector2(source_size - Vector2i(1, 1)) * (source_step * 0.5);
	const bool rotated_source = p_clip.has("gizmo_source_center") && p_clip.has("gizmo_source_size");
	const Vector2 source_center = p_clip.get("gizmo_source_center", source_origin + unscaled_extent);
	const real_t source_angle = p_clip.get("gizmo_source_rotation", 0.0);
	const Vector2 source_box = p_clip.get("gizmo_source_size", unscaled_extent * 2.0);
	const Vector2 bias = p_clip.get("gizmo_destination_bias", Vector2());
	const bool ordinary_brush = p_brush && p_clip.has("gizmo_brush_footprint");
	const Vector2 scaled_extent = (rotated_source ? source_box * 0.5 : unscaled_extent) * p_planar_scale.abs();
	const Vector2 extent = ordinary_brush ? scaled_extent : scaled_extent.max(Vector2(vertex_metres, vertex_metres) * 0.5);
	if (!source_origin.is_finite() || !source_center.is_finite() || !extent.is_finite() || !bias.is_finite() || !Math::is_finite(source_angle)) {
		return false;
	}
	const real_t cosine = Math::cos(p_angle);
	const real_t sine = Math::sin(p_angle);
	const Vector2 projected_bounds = extent * Math::abs(cosine) + Vector2(extent.y, extent.x) * Math::abs(sine);
	const Rect2 footprint = ordinary_brush ? Rect2(p_clip["gizmo_brush_footprint"]) : Rect2();
	const Vector2 begin_world = ordinary_brush ? footprint.position : p_center - projected_bounds;
	const Vector2 end_world = ordinary_brush ? footprint.get_end() : p_center + projected_bounds;
	const Vector2 sample_limit(cell_count * height_segments_per_cell);
	const Vector2i begin = (begin_world / vertex_metres).floor().clamp(Vector2(), sample_limit);
	const Vector2i end = (end_world / vertex_metres).ceil().clamp(Vector2(), sample_limit);
	Rect2i affected(begin, end - begin + Vector2i(1, 1));
	if (p_brush) {
		affected = affected.intersection(p_brush->bounds);
		if (!affected.has_area()) {
			return false;
		}
	}
	HashSet<StringName> layers;
	if (!editor_gizmo && !imported_heightmap) {
		for (const KeyValue<Variant, Variant> &layer : paint_target_maps) {
			layers.insert(layer.key);
		}
	}
	for (const KeyValue<Variant, Variant> &layer : bytes_by_layer) {
		if (layer.key.get_type() == Variant::STRING_NAME && valid_target(layer.key) && layer.value.get_type() == Variant::PACKED_BYTE_ARRAY) {
			layers.insert(layer.key);
		}
	}
	for (const KeyValue<Variant, Variant> &layer : imported_layers) {
		if (layer.key.get_type() == Variant::STRING_NAME && valid_target(layer.key) && layer.value.get_type() == Variant::PACKED_BYTE_ARRAY) {
			layers.insert(layer.key);
		}
	}
	Rect2i dirty;
	const PackedStringArray registered = editor_gizmo ? get_paint_target_keys() : PackedStringArray();
	for (const StringName &layer : layers) {
		if (editor_gizmo && !registered.has(String(layer))) {
			continue;
		}
		const bool imported = imported_layers.has(layer);
		const PackedByteArray bytes = imported ? imported_layers.get(layer, PackedByteArray()) : bytes_by_layer.get(layer, PackedByteArray());
		const Vector2i size = imported ? gizmo_size : source_size;
		if (!bytes.is_empty() && bytes.size() != int64_t(size.x) * size.y) {
			continue;
		}
		const uint8_t fallback = layer == SNAME("base") ? MAX_WEIGHT : 0;
		const Rect2i changed = _edit_paint_target(layer, affected, [&](const Vector2i &p_sample, uint8_t p_before) -> uint8_t {
			if (!_has_component_at_sample(p_sample)) {
				return p_before;
			}
			if (!mode_gate.is_empty()) {
				const Vector2i at = p_sample - mode_region.position;
				if (!mode_region.has_point(p_sample) || mode_gate[at.y * mode_region.size.x + at.x] == 0) {
					return p_before;
				}
			}
			const Vector2 local = Vector2(p_sample) * vertex_metres;
			const Vector2 offset = local - p_center;
			const Vector2 rotated(offset.x * cosine + offset.y * sine, offset.y * cosine - offset.x * sine);
			if (rotated_source && !ordinary_brush && (Math::abs(rotated.x) >= extent.x || Math::abs(rotated.y) >= extent.y)) {
				return p_before;
			}
			const real_t brush_weight = p_brush ? p_brush->get_weight(p_sample) : 1.0;
			const real_t falloff = ordinary_brush ? 1.0 : _region_paste_weight(rotated, extent, p_edge);
			const real_t amount = MIN(real_t(1), p_strength * falloff * _height_region_position_weight(local) * brush_weight);
			if (amount <= 0.0) {
				return p_before;
			}
			const Vector2 source_offset = rotated_source
					? ((rotated + bias) * p_planar_scale.sign() + extent - bias) / p_planar_scale.abs() - (source_box - Vector2(gizmo_step, gizmo_step)) * 0.5
					: rotated / p_planar_scale;
			const Vector2 source_half = (source_box - Vector2(gizmo_step, gizmo_step)) * 0.5;
			const Vector2 gizmo_at = (source_offset + source_half) / gizmo_step;
			const auto selected = [&](int p_x, int p_y) -> real_t {
				if (p_x < 0 || p_y < 0 || p_x >= size.x || p_y >= size.y) {
					return p_before;
				}
				const int offset = p_y * size.x + p_x;
				return bytes.is_empty() ? fallback : bytes[offset];
			};
			const auto sample_raster = [&](Vector2 p_at) -> real_t {
				const Vector2 at = imported ? p_at : p_at.clamp(Vector2(), Vector2(size - Vector2i(1, 1)));
				const Vector2i first = at.floor();
				const Vector2i last = imported ? first + Vector2i(1, 1) : (first + Vector2i(1, 1)).min(size - Vector2i(1, 1));
				const Vector2 fraction = at - Vector2(first);
				return Math::lerp(Math::lerp(selected(first.x, first.y), selected(last.x, first.y), fraction.x),
						Math::lerp(selected(first.x, last.y), selected(last.x, last.y), fraction.x), fraction.y);
			};
			if (ordinary_brush) {
				const auto sample_gizmo = [&](Vector2i p_corner) -> real_t {
					if (!Rect2i(Vector2i(), gizmo_size).has_point(p_corner)) {
						return p_before;
					}
					const Vector2 offset_in_source = Vector2(p_corner) * gizmo_step - source_half;
					const Vector2 source_at = (source_center + offset_in_source.rotated(source_angle) - source_origin) / source_step;
					const real_t weight = imported ? selected(p_corner.x, p_corner.y) : sample_raster(source_at);
					const real_t ratio = source_mask.is_empty() ? 1.0 : source_mask[p_corner.y * gizmo_size.x + p_corner.x];
					return Math::lerp(real_t(p_before), weight, ratio);
				};
				const Vector2i first = gizmo_at.floor();
				const Vector2 fraction = gizmo_at - Vector2(first);
				const real_t value = Math::lerp(
						Math::lerp(sample_gizmo(first), sample_gizmo(first + Vector2i(1, 0)), fraction.x),
						Math::lerp(sample_gizmo(first + Vector2i(0, 1)), sample_gizmo(first + Vector2i(1, 1)), fraction.x), fraction.y);
				const real_t target = CLAMP(Math::floor(value), real_t(0), real_t(MAX_WEIGHT));
				return uint8_t(CLAMP(Math::lerp(real_t(p_before), target, amount), real_t(0), real_t(MAX_WEIGHT)));
			}
			const real_t value = sample_raster(imported ? gizmo_at : (source_center + source_offset.rotated(source_angle) - source_origin) / source_step);
			real_t selection = 1.0;
			if (!source_mask.is_empty()) {
				const Vector2 limit(gizmo_size - Vector2i(1, 1));
				const Vector2 mask_at = (rotated_source ? gizmo_at : source_offset / gizmo_step + limit * 0.5).clamp(Vector2(), limit);
				const Vector2i upper = mask_at.floor();
				const Vector2i lower = (upper + Vector2i(1, 1)).min(Vector2i(limit));
				const Vector2 weights = mask_at - Vector2(upper);
				selection = Math::lerp(
						Math::lerp(real_t(source_mask[upper.y * gizmo_size.x + upper.x]), real_t(source_mask[upper.y * gizmo_size.x + lower.x]), weights.x),
						Math::lerp(real_t(source_mask[lower.y * gizmo_size.x + upper.x]), real_t(source_mask[lower.y * gizmo_size.x + lower.x]), weights.x),
						weights.y);
			}
			return to_weight(Math::lerp(real_t(p_before), value, amount * selection));
		});
		if (changed.has_area()) {
			dirty = dirty.has_area() ? dirty.merge(changed) : changed;
		}
	}
	_refresh_paint_target_cells(dirty);
	return dirty.has_area();
}

void Terrain::_ensure_paint_target_grid() {
	if (paint_target_maps.is_empty() && paint_edit_layer_base == 0) {
		paint_target_segments = get_paint_segments_per_cell();
		return;
	}
	if (paint_target_segments == get_paint_segments_per_cell()) {
		return;
	}
#ifdef TOOLS_ENABLED
	Dictionary remapped_edit_layers;
	if (paint_edit_layer_base != 0) {
		ERR_FAIL_COND(_retile_paint_edit_layer_state(cell_count, Vector2(), 1.0, get_paint_segments_per_cell(), remapped_edit_layers) != OK);
	}
#endif
	const real_t scale = real_t(get_paint_segments_per_cell()) / paint_target_segments;
	const Vector2i last_sample = cell_count * get_paint_segments_per_cell();
	Dictionary resized;
	for (const KeyValue<Variant, Variant> &entry : paint_target_maps) {
		const Dictionary blocks = entry.value;
		HashSet<Vector2i> destinations;
		for (const KeyValue<Variant, Variant> &block : blocks) {
			const Vector2i origin = Vector2i(block.key) * TARGET_BLOCK_SIDE;
			const Vector2i first = Vector2i((Vector2(origin - Vector2i(1, 1)) * scale).floor()).max(Vector2i()) / TARGET_BLOCK_SIDE;
			const Vector2i last = Vector2i((Vector2(origin + Vector2i(TARGET_BLOCK_SIDE, TARGET_BLOCK_SIDE)) * scale).ceil()).min(last_sample) / TARGET_BLOCK_SIDE;
			for (int y = first.y; y <= last.y; ++y) {
				for (int x = first.x; x <= last.x; ++x) {
					destinations.insert(Vector2i(x, y));
				}
			}
		}
		Dictionary target;
		for (const Vector2i &block : destinations) {
			PackedByteArray bytes;
			ERR_FAIL_COND(bytes.resize_initialized(TARGET_BLOCK_BYTES) != OK);
			uint8_t *data = bytes.ptrw();
			const Vector2i first = block * TARGET_BLOCK_SIDE;
			const Vector2i last = (first + Vector2i(TARGET_BLOCK_SIDE - 1, TARGET_BLOCK_SIDE - 1)).min(last_sample);
			for (int y = first.y; y <= last.y; ++y) {
				for (int x = first.x; x <= last.x; ++x) {
					const Vector2i sample(x, y);
					data[target_offset(sample)] = to_weight(_sample_paint_target(entry.key, Vector2(sample) / get_paint_segments_per_cell()) * MAX_WEIGHT);
				}
			}
			target[block] = bytes;
		}
		resized[entry.key] = target;
	}
	paint_target_maps = resized;
	paint_target_segments = get_paint_segments_per_cell();
#ifdef TOOLS_ENABLED
	if (!remapped_edit_layers.is_empty()) {
		ERR_FAIL_COND(!_set_paint_edit_layer_state(remapped_edit_layers));
	}
#endif
}

Ref<Image> Terrain::get_paint_target_image(const StringName &p_layer) const {
	return _get_paint_target_image(p_layer, false);
}

Ref<Image> Terrain::get_active_paint_target_image(const StringName &p_layer) const {
	return _get_paint_target_image(p_layer, true);
}

Ref<Image> Terrain::_get_paint_target_image(const StringName &p_layer, bool p_active_layer) const {
	ERR_FAIL_COND_V(!_has_height_data() || !valid_target(p_layer), Ref<Image>());
	const Vector2i size = _paint_target_size();
	const int width = size.x;
	const int depth = size.y;
	ERR_FAIL_COND_V_MSG(int64_t(width) * depth > Image::MAX_PIXELS, Ref<Image>(), "The complete paint grid exceeds the image limit. Use cell queries or sparse paint weights.");
	PackedByteArray bytes;
	ERR_FAIL_COND_V(bytes.resize(int64_t(width) * depth) != OK, Ref<Image>());
	uint8_t *data = bytes.ptrw();
	const bool use_active = p_active_layer && paint_edit_layer_base != 0;
	const int64_t active = height_edit_layers.get_selected_layer();
	const Dictionary sources = use_active ? Dictionary(paint_edit_layer_maps.get(active, Dictionary())) : paint_target_maps;
	const int slot = !use_active || active == paint_edit_layer_base ? material_slot(p_layer) : -1;
	const bool has_legacy = slot >= 0 && (!fine_paint_weights.is_empty() || !legacy_paint_weights.is_empty());
	const bool resample = paint_target_segments != get_paint_segments_per_cell() && sources.has(p_layer);
	const Dictionary blocks = resample ? Dictionary() : Dictionary(sources.get(p_layer, Dictionary()));
	const uint8_t blank = slot == 0 ? MAX_WEIGHT : 0;
	for (int y = 0; y < depth; ++y) {
		for (int x = 0; x < width;) {
			const Vector2i origin(x, y);
			const int span = MIN(TARGET_BLOCK_SIDE, width - x);
			uint8_t *destination = data + y * width + x;
			const Variant *entry = blocks.getptr(origin / TARGET_BLOCK_SIDE);
			if (entry) {
				const PackedByteArray block = *entry;
				std::memcpy(destination, block.ptr() + target_offset(origin), span);
			} else if (resample || has_legacy) {
				for (int column = 0; column < span; ++column) {
					const Vector2 at = Vector2(x + column, y) / get_paint_segments_per_cell();
					const real_t weight = use_active ? _sample_active_paint_edit_layer(p_layer, at) : _sample_paint_target(p_layer, at);
					destination[column] = to_weight(weight * MAX_WEIGHT);
				}
			} else {
				std::memset(destination, blank, span);
			}
			x += span;
		}
	}
	return Image::create_from_data(width, depth, false, Image::FORMAT_L8, bytes);
}

bool Terrain::set_paint_target_image(const StringName &p_layer, const Ref<Image> &p_full_grid) {
	ERR_FAIL_COND_V(!_has_height_data() || !valid_target(p_layer) || p_full_grid.is_null() || p_full_grid->has_mipmaps(), false);
	const Vector2i size = _paint_target_size();
	ERR_FAIL_COND_V(p_full_grid->get_size() != size || (p_full_grid->get_format() != Image::FORMAT_L8 && p_full_grid->get_format() != Image::FORMAT_R8), false);
	_initialize_paint_edit_layers();
	const int64_t edit_layer = height_edit_layers.get_selected_layer();
	const bool use_stack = paint_edit_layer_base != 0;
	if (use_stack && !_is_paint_edit_layer_editable(edit_layer)) {
		return false;
	}
	const int slot = !use_stack || edit_layer == paint_edit_layer_base ? material_slot(p_layer) : -1;
	const bool can_use_fallback = slot < 0 || (fine_paint_weights.is_empty() && legacy_paint_weights.is_empty());
	const uint8_t blank = slot == 0 ? MAX_WEIGHT : 0;
	Dictionary blocks;
	ERR_FAIL_COND_V(pack_target_image_blocks(size, p_full_grid->get_data(), blank, !can_use_fallback, blocks) != OK, false);
	_ensure_paint_target_grid();
	Dictionary targets = use_stack ? Dictionary(paint_edit_layer_maps.get(edit_layer, Dictionary())).duplicate() : paint_target_maps;
	if (targets.get(p_layer, Dictionary()) == blocks) {
		return false;
	}
	if (blocks.is_empty()) {
		targets.erase(p_layer);
	} else {
		targets[p_layer] = blocks;
	}
	if (use_stack) {
		paint_edit_layer_maps[edit_layer] = targets;
	}
	paint_target_state_dirty = true;
	_refresh_paint_target_cells(Rect2i(Vector2i(), size));
	return true;
}

Error Terrain::_pack_landscape_import_targets(const Vector2i &p_grid, const Dictionary &p_images, Dictionary &r_targets) const {
	for (const KeyValue<Variant, Variant> &entry : p_images) {
		const StringName key = entry.key;
		const Ref<Image> image = entry.value;
		if (!valid_target(key) || image.is_null() || image->get_size() != p_grid || image->has_mipmaps() ||
				(image->get_format() != Image::FORMAT_L8 && image->get_format() != Image::FORMAT_R8)) {
			return ERR_INVALID_DATA;
		}
		Dictionary blocks;
		const Error error = pack_target_image_blocks(p_grid, image->get_data(), material_slot(key) == 0 ? MAX_WEIGHT : 0, false, blocks);
		if (error != OK) {
			return error;
		}
		r_targets[key] = blocks;
	}
	return OK;
}

StringName Terrain::get_paint_target_blend_group(const StringName &p_layer) const {
	return paint_target_groups.get(p_layer, StringName());
}

int Terrain::get_paint_target_blend_mode(const StringName &p_layer) const {
	const int fallback = get_paint_target_blend_group(p_layer).is_empty() ? PAINT_BLEND_NONE : PAINT_BLEND_ADVANCED;
	return paint_target_blend_modes.get(p_layer, fallback);
}

void Terrain::_refresh_paint_blend_projection() {
	_refresh_paint_edit_layers();
	if (!_has_height_data() || paint_target_segments <= 0) {
		return;
	}
	HashSet<Vector2i> touched;
	const real_t scale = real_t(SEGMENTS_PER_CELL) / paint_target_segments;
	for (const KeyValue<Variant, Variant> &target : paint_target_maps) {
		if (material_slot(target.key) < 0) {
			continue;
		}
		const Dictionary blocks = target.value;
		for (const Variant &key : blocks.keys()) {
			const Vector2 origin = Vector2(Vector2i(key) * TARGET_BLOCK_SIDE) * scale;
			const int span = int(Math::ceil(TARGET_BLOCK_SIDE * scale)) + 1;
			_collect_painted_cells(Rect2i(origin.floor(), Vector2i(span, span)), touched);
		}
	}
	for (const Vector2i &cell : touched) {
		_update_coarse_paint(Rect2i(cell * PAINT_SEGMENTS_PER_CELL, Vector2i(PAINT_SEGMENTS_PER_CELL, PAINT_SEGMENTS_PER_CELL)));
	}
	_update_painted_cells(touched);
}

void Terrain::_set_paint_target_blend_modes(const Dictionary &p_modes) {
	Dictionary validated;
	for (const KeyValue<Variant, Variant> &entry : p_modes) {
		const int mode = entry.value;
		if (valid_target(entry.key) && mode >= PAINT_BLEND_NONE && mode <= PAINT_BLEND_ADVANCED) {
			validated[entry.key] = mode;
		}
	}
	if (paint_target_blend_modes != validated) {
		paint_target_blend_modes = validated;
		// PackedScene restores this storage property before terrain hydration.
		// Treating it as a new edit would make hydrate_terrain_source() return ERR_BUSY.
		if (!is_inside_tree() && !_has_height_data()) {
			return;
		}
		paint_target_state_dirty = true;
		_refresh_paint_blend_projection();
		emit_signal(SNAME("paint_layers_changed"));
#ifdef TOOLS_ENABLED
		_refresh_fine_paint_materials();
#endif
		emit_signal(SNAME("terrain_edited"));
	}
}

void Terrain::set_paint_target_blend_mode(const StringName &p_layer, int p_mode) {
	ERR_FAIL_COND(!valid_target(p_layer) || p_mode < PAINT_BLEND_NONE || p_mode > PAINT_BLEND_ADVANCED);
	Dictionary modes = paint_target_blend_modes.duplicate();
	modes[p_layer] = p_mode;
	_set_paint_target_blend_modes(modes);
}

StringName Terrain::_paint_blend_group_key(const StringName &p_layer) const {
	switch (get_paint_target_blend_mode(p_layer)) {
		case PAINT_BLEND_FINAL:
			return SNAME("legacy");
		case PAINT_BLEND_ADVANCED:
			return StringName("advanced:" + String(get_paint_target_blend_group(p_layer)));
		default:
			return StringName();
	}
}

void Terrain::set_paint_target_blend_group(const StringName &p_layer, const StringName &p_group) {
	ERR_FAIL_COND(!valid_target(p_layer));
	ERR_FAIL_COND(!p_group.is_empty() && !valid_target(p_group));
	if (get_paint_target_blend_group(p_layer) == p_group) {
		return;
	}
	if (p_group.is_empty()) {
		paint_target_groups.erase(p_layer);
	} else {
		paint_target_groups[p_layer] = p_group;
	}
	paint_target_state_dirty = true;
	_refresh_paint_blend_projection();
	emit_signal(SNAME("paint_layers_changed"));
#ifdef TOOLS_ENABLED
	_refresh_fine_paint_materials();
#endif
	emit_signal(SNAME("terrain_edited"));
}

bool Terrain::is_paint_component_allowed(const StringName &p_layer, Vector2i p_component) const {
	const PackedStringArray keys = paint_component_allow_list.get(p_component, PackedStringArray());
	return keys.has(p_layer);
}

void Terrain::set_paint_component_allowed(const StringName &p_layer, Vector2i p_component, bool p_allowed) {
	ERR_FAIL_COND(!valid_target(p_layer) || !_is_valid_cell(p_component));
	PackedStringArray keys = paint_component_allow_list.get(p_component, PackedStringArray());
	if (p_allowed && !keys.has(p_layer)) {
		keys.push_back(p_layer);
	} else if (!p_allowed && keys.has(p_layer)) {
		keys.erase(p_layer);
	} else {
		return;
	}
	if (keys.is_empty()) {
		paint_component_allow_list.erase(p_component);
	} else {
		paint_component_allow_list[p_component] = keys;
	}
	paint_target_state_dirty = true;
	emit_signal(SNAME("terrain_edited"));
}

// Height-authored tools (splines, snow and region operations) still provide a
// callback indexed into their height raster. Return dirty bounds in paint samples.
Rect2i Terrain::_edit_paint_target(const StringName &p_layer, const Rect2i &p_height_region,
		const std::function<uint8_t(const Vector2i &, uint8_t)> &p_operation) {
	const int pitch = get_paint_segments_per_cell();
	if (pitch == height_segments_per_cell || !p_height_region.has_area()) {
		return _edit_paint_samples(p_layer, p_height_region, p_operation);
	}
	const real_t scale = real_t(pitch) / height_segments_per_cell;
	const Vector2i first = Vector2i(((Vector2(p_height_region.position) - Vector2(0.5, 0.5)) * scale).ceil()).max(Vector2i());
	const Vector2i end = Vector2i(((Vector2(p_height_region.get_end()) - Vector2(0.5, 0.5)) * scale).ceil()).min(_paint_target_size());
	return _edit_paint_samples(p_layer, Rect2i(first, end - first), [&](const Vector2i &p_at, uint8_t p_previous) -> uint8_t {
		const Vector2i source = (Vector2(p_at) / scale).round();
		return p_height_region.has_point(source) ? p_operation(source, p_previous) : p_previous;
	});
}

Rect2i Terrain::_edit_paint_samples(const StringName &p_layer, const Rect2i &p_target_region,
		const std::function<uint8_t(const Vector2i &, uint8_t)> &p_operation, bool p_allocated_only) {
	if (!p_target_region.has_area()) {
		return Rect2i();
	}
	_ensure_paint_target_grid();
	_initialize_paint_edit_layers();
	const int64_t edit_layer = height_edit_layers.get_selected_layer();
	const bool use_stack = paint_edit_layer_base != 0;
	if (use_stack && !_is_paint_edit_layer_editable(edit_layer)) {
		return Rect2i();
	}
	Dictionary targets = use_stack ? Dictionary(paint_edit_layer_maps.get(edit_layer, Dictionary())).duplicate() : paint_target_maps;
	Dictionary blocks = Dictionary(targets.get(p_layer, Dictionary())).duplicate();
	const bool legacy_source = material_slot(p_layer) > 0 && (!use_stack || edit_layer == paint_edit_layer_base) &&
			(!legacy_paint_weights.is_empty() || !fine_paint_weights.is_empty());
	// Missing blocks of an independent RGB layer start at zero. Legacy
	// coverage and the implicit base still need their authored defaults.
	const bool zero_default = _is_generated_cut(p_layer) || (material_slot(p_layer) > 0 && !legacy_source);
	if (p_allocated_only && blocks.is_empty() && !legacy_source) {
		return Rect2i();
	}
	const Vector2i limit = cell_count * get_paint_segments_per_cell();
	const Vector2i first_block = p_target_region.position / TARGET_BLOCK_SIDE;
	const Vector2i last_block = (p_target_region.get_end() - Vector2i(1, 1)) / TARGET_BLOCK_SIDE;
	Vector2i changed_first = limit;
	Vector2i changed_last(-1, -1);
	for (int by = first_block.y; by <= last_block.y; ++by) {
		for (int bx = first_block.x; bx <= last_block.x; ++bx) {
			const Vector2i block_position(bx, by);
			const Vector2i origin = block_position * TARGET_BLOCK_SIDE;
			const Vector2i end = (origin + Vector2i(TARGET_BLOCK_SIDE - 1, TARGET_BLOCK_SIDE - 1)).min(limit);
			const Vector2i from = origin.max(p_target_region.position);
			const Vector2i to = end.min(p_target_region.get_end() - Vector2i(1, 1));
			PackedByteArray bytes = blocks.get(block_position, PackedByteArray());
			if (p_allocated_only && bytes.is_empty() && !legacy_source) {
				continue;
			}
			uint8_t *destination = nullptr;
			for (int y = from.y; y <= to.y; ++y) {
				for (int x = from.x; x <= to.x; ++x) {
					const Vector2i sample(x, y);
					const int offset = target_offset(sample);
					const uint8_t previous = bytes.is_empty()
							? (zero_default ? 0 : to_weight(_sample_active_paint_edit_layer(p_layer, Vector2(sample) / get_paint_segments_per_cell()) * MAX_WEIGHT))
							: bytes[offset];
					const uint8_t next = p_operation(sample, previous);
					if (next == previous) {
						continue;
					}
					if (!destination) {
						if (bytes.is_empty()) {
							ERR_CONTINUE(bytes.resize_initialized(TARGET_BLOCK_BYTES) != OK);
							if (!zero_default) {
								uint8_t *original = bytes.ptrw();
								for (int row = origin.y; row <= end.y; ++row) {
									for (int column = origin.x; column <= end.x; ++column) {
										const Vector2i at(column, row);
										original[target_offset(at)] = to_weight(_sample_active_paint_edit_layer(p_layer, Vector2(at) / get_paint_segments_per_cell()) * MAX_WEIGHT);
									}
								}
							}
						}
						destination = bytes.ptrw();
					}
					destination[offset] = next;
					changed_first = changed_first.min(sample);
					changed_last = changed_last.max(sample);
				}
			}
			if (destination) {
				blocks[block_position] = bytes;
			}
		}
	}
	if (changed_last.x < 0) {
		return Rect2i();
	}
	targets[p_layer] = blocks;
	if (use_stack) {
		paint_edit_layer_maps[edit_layer] = targets;
	}
	paint_target_state_dirty = true;
	return Rect2i(changed_first, changed_last - changed_first + Vector2i(1, 1));
}

#ifdef TOOLS_ENABLED
void Terrain::apply_editor_paint_operation(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, int p_layer,
		const std::function<uint8_t(const Vector2i &, uint8_t, float)> &p_operation, int p_restriction, int p_max_layers) {
	const StringName key = _editor_paint_target_key(p_layer);
	if (key.is_empty()) {
		return;
	}
	Rect2i bounds;
	Vector<float> brush;
	if (!_build_landscape_editor_brush(p_points, p_radius, p_falloff, bounds, brush, true, true, get_paint_segments_per_cell())) {
		return;
	}
	const float *coverage = brush.ptr();
	HashMap<Vector2i, bool> allowed;
	HashMap<Vector2i, PaintAllowListOwner> allow_list;
	const Rect2i updated = _edit_paint_samples(key, bounds, [&](const Vector2i &p_position, uint8_t p_previous) -> uint8_t {
		const Vector2i local = p_position - bounds.position;
		const float weight = coverage[local.y * bounds.size.x + local.x];
		if (weight <= 0.0f || !_has_component_at_sample(p_position, get_paint_segments_per_cell())) {
			return p_previous;
		}
		if (p_restriction != 0 && p_restriction != 3) {
			const Vector2i component = (p_position / get_paint_segments_per_cell()).min(cell_count - Vector2i(1, 1));
			bool *can_paint = allowed.getptr(component);
			if (!can_paint) {
				can_paint = &allowed.insert(component, _paint_target_can_edit_component(key, component, p_restriction, p_max_layers))->value;
			}
			if (!*can_paint) {
				return p_previous;
			}
		}
		const uint8_t edited = p_operation(p_position, p_previous, weight);
		return p_restriction == 3 ? restrict_paint_allow_list_weight(*this, key, p_position, p_previous, edited, allow_list) : edited;
	});
	_refresh_paint_target_cells(updated);
}

bool Terrain::is_paint_target_used_in_cell(const StringName &p_layer, Vector2i p_cell) const {
	// Catalogue queries use the hydrated source, including both owners of shared edge samples.
	return _has_height_data() && has_terrain_component(p_cell) && valid_target(p_layer) &&
			!is_deleted_paint_target(p_layer) && _paint_component_has_target(p_layer, p_cell, true);
}

bool Terrain::_paint_component_has_target(const StringName &p_layer, Vector2i p_cell, bool p_composed) const {
	const int64_t active = height_edit_layers.get_selected_layer();
	const bool uses_stack = paint_edit_layer_base != 0 && !p_composed;
	const Dictionary targets = uses_stack ? Dictionary(paint_edit_layer_maps.get(active, Dictionary())) : paint_target_maps;
	const Variant *entry = targets.getptr(p_layer);
	const int slot = material_slot(p_layer);
	if (slot == 0 && !entry) {
		return false; // The automatic base is a material fallback, not an allocated target.
	}
	const bool uses_legacy = (!uses_stack || active == paint_edit_layer_base) && slot >= 0 &&
			(!legacy_paint_weights.is_empty() || !fine_paint_weights.is_empty());
	if (!entry && !uses_legacy) {
		return false;
	}
	int segments = get_paint_segments_per_cell();
	if (p_composed) {
		const auto lattice_area = [p_cell](int p_segments) {
			return Rect2i(p_cell * p_segments, Vector2i(p_segments + 1, p_segments + 1));
		};
		if (entry && paint_target_segments > 0 &&
				paint_blocks_have_channel(*entry, lattice_area(paint_target_segments), TARGET_BLOCK_SIDE, 1, 0)) {
			return true;
		}
		if (!uses_legacy || slot == 0) {
			return false;
		}
		const int stride = PAINT_LAYER_COUNT - 1;
		const bool has_fine = paint_blocks_have_channel(fine_paint_weights, lattice_area(PAINT_SEGMENTS_PER_CELL), LEGACY_FINE_BLOCK_SIDE, stride, slot - 1);
		const bool has_coarse = paint_blocks_have_channel(legacy_paint_weights, lattice_area(SEGMENTS_PER_CELL), SEGMENTS_PER_CELL, stride, slot - 1);
		if (!has_fine && !has_coarse) {
			return false;
		}
		// An independent block can override legacy weights, and a fine legacy block can override coarse weights.
		if (!entry && (has_fine || fine_paint_weights.is_empty())) {
			return true;
		}
		segments = PAINT_SEGMENTS_PER_CELL;
	}
	const Vector2i first = p_cell * segments;
	const Vector2i last = first + Vector2i(segments, segments);
	for (int y = first.y; y <= last.y; ++y) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2 at = Vector2(x, y) / segments;
			const real_t weight = p_composed ? _sample_paint_target(p_layer, at) : _sample_active_paint_edit_layer(p_layer, at);
			if (weight > 0.0) {
				return true;
			}
		}
	}
	return false;
}

bool Terrain::_paint_target_can_edit_component(const StringName &p_layer, Vector2i p_cell, int p_restriction, int p_max_layers) const {
	if (p_restriction == 3) {
		return is_paint_component_allowed(p_layer, p_cell);
	}
	if (p_restriction == 2) {
		return _paint_component_has_target(p_layer, p_cell, false);
	}
	return p_restriction != 1 || _paint_target_within_component_limit(p_layer, p_cell, p_max_layers, false);
}

bool Terrain::_paint_target_within_component_limit(const StringName &p_layer, Vector2i p_cell, int p_max_layers, bool p_composed, bool p_visibility) const {
	if (p_max_layers <= 0 || (!p_visibility && _paint_component_has_target(p_layer, p_cell, p_composed))) {
		return true;
	}
	const int64_t edit_layer = height_edit_layers.get_selected_layer();
	const Dictionary raw_visibility = edit_layer == 0 ? visibility_base_vertices : Dictionary(visibility_edit_vertices.get(edit_layer, Dictionary()));
	const Dictionary &visibility = p_composed ? visibility_composed_vertices : raw_visibility;
	const bool includes_legacy = p_composed || edit_layer == 0 || edit_layer == paint_edit_layer_base;
	const int pitch = height_segments_per_cell;
	const Rect2i vertices(p_cell * pitch, Vector2i(pitch + 1, pitch + 1));
	const bool has_visibility = (includes_legacy && height_visibility.has(p_cell)) ||
			paint_blocks_have_channel(visibility, vertices, CrimsonTerrainVisibility::VERTEX_BLOCK_SIZE, 1, 0);
	if (p_visibility && has_visibility) {
		return true;
	}
	int count = has_visibility ? 1 : 0;
	if (count >= p_max_layers) {
		return false;
	}
	for (const String &key : get_paint_target_keys()) {
		count += _paint_component_has_target(StringName(key), p_cell, p_composed);
		if (count >= p_max_layers) {
			return false;
		}
	}
	return true;
}

HashSet<Vector2i> Terrain::_landscape_paint_overlapped_components(const Vector<Vector3> &p_points, real_t p_radius, bool p_preview) const {
	HashSet<Vector2i> result;
	const int pitch = get_paint_segments_per_cell();
	const real_t step = real_t(cell_size) / pitch;
	const real_t radius = _landscape_editor_local_radius(p_radius) / step;
	if (p_points.is_empty() || !Math::is_finite(radius) || radius <= 0.0) {
		return result;
	}
	const Vector2 extent(cell_count * pitch);
	const Vector2 span(radius, radius);
	const Vector2 edge_offset = p_preview ? Vector2(1, 1) : Vector2();
	constexpr int sampled_positions = 10;
	const int count = p_preview ? 1 : MIN(p_points.size(), sampled_positions);
	for (int i = 0; i < count; ++i) {
		const int at = p_preview ? p_points.size() - 1 : (count == 1 ? 0 : i * (p_points.size() - 1) / (count - 1));
		const Vector3 local = to_local(p_points[at]);
		const Vector2 position = Vector2(local.x, local.z) / step;
		const Vector2 first = (position - span).floor() - edge_offset;
		const Vector2 last = (position + span).ceil() - edge_offset;
		if (!position.is_finite() || first.x > extent.x || first.y > extent.y || last.x < 0.0 || last.y < 0.0) {
			continue;
		}
		const Vector2i low = Vector2i(first.clamp(Vector2(), extent)) / pitch;
		const Vector2i high = (Vector2i(last.clamp(Vector2(), extent)) / pitch).min(cell_count - Vector2i(1, 1));
		for (int y = low.y; y <= high.y; ++y) {
			for (int x = low.x; x <= high.x; ++x) {
				const Vector2i cell(x, y);
				if (is_editor_terrain_component_loaded(cell)) {
					result.insert(cell);
				}
			}
		}
	}
	return result;
}

bool Terrain::can_apply_editor_paint_at_hover(const Vector3 &p_world_hit, real_t p_radius, int p_layer, int p_restriction, int p_max_layers, bool p_composed, bool p_visibility) const {
	const StringName target = p_visibility ? SNAME("__landscape_visibility") : _editor_paint_target_key(p_layer);
	if (target.is_empty() || !can_edit_paint_targets()) {
		return false;
	}
	const bool uses_layer_cap = (p_restriction == 1 || p_restriction == 2) && p_max_layers > 0;
	if (p_restriction != 3 && !uses_layer_cap) {
		return true;
	}
	Vector<Vector3> positions;
	positions.push_back(p_world_hit);
	for (const Vector2i &cell : _landscape_paint_overlapped_components(positions, p_radius, true)) {
		const bool allowed = p_restriction == 3 ? is_paint_component_allowed(target, cell) : _paint_target_within_component_limit(target, cell, p_max_layers, p_composed, p_visibility);
		if (!allowed) {
			return false;
		}
	}
	return true;
}

bool Terrain::sample_editor_paint_target(Vector3 p_global_hit, int p_layer, uint8_t &r_target) const {
	const StringName key = _editor_paint_target_key(p_layer);
	if (!_has_height_data() || key.is_empty()) {
		return false;
	}
	const Vector3 local = is_inside_tree() ? to_local(p_global_hit) : get_transform().affine_inverse().xform(p_global_hit);
	if (!local.is_finite()) {
		return false;
	}
	const real_t pitch = real_t(cell_size) / get_paint_segments_per_cell();
	const Vector2 at = (Vector2(local.x, local.z) / pitch).clamp(Vector2(), Vector2(cell_count * get_paint_segments_per_cell()));
	const Vector2i corner(at.floor());
	// A first raw reference needs the source quad even when its shared vertex is pickable.
	if (!has_terrain_component(corner / get_paint_segments_per_cell())) {
		return false;
	}
	const auto read = [&](Vector2i p_sample) -> float {
		return to_weight(_sample_active_paint_edit_layer(key, Vector2(p_sample) / get_paint_segments_per_cell()) * MAX_WEIGHT);
	};
	// Interpolate the packed samples before truncating, rather than lerping normalized weights.
	const Vector2 fraction = at - Vector2(corner);
	const float first_row = Math::lerp(read(corner), read(corner + Vector2i(1, 0)), float(fraction.x));
	const float next_row = Math::lerp(read(corner + Vector2i(0, 1)), read(corner + Vector2i(1, 1)), float(fraction.x));
	r_target = uint8_t(Math::lerp(first_row, next_row, float(fraction.y)));
	return true;
}

void Terrain::flatten_editor_paint_target(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, int p_layer,
		real_t p_strength, real_t p_pressure, uint8_t p_target, int p_direction, int p_restriction, int p_max_layers) {
	if (p_direction < 0 || p_direction > 2) {
		return; // Terrace and Interval only apply to the heightmap.
	}
	const real_t strength = CrimsonLandscapeBrushSettings::apply_strength_gamma(CLAMP(p_strength, real_t(0.0), real_t(10.0))) * CLAMP(p_pressure, real_t(0.0), real_t(1.0));
	if (!Math::is_finite(strength) || strength <= 0.0) {
		return;
	}
	apply_editor_paint_operation(p_points, p_radius, p_falloff, p_layer,
			[&](const Vector2i &, uint8_t p_value, float p_weight) -> uint8_t {
				if ((p_direction == 1 && p_value >= p_target) || (p_direction == 2 && p_value <= p_target)) {
					return p_value;
				}
				const real_t next = Math::lerp(real_t(p_value), real_t(p_target), MIN(real_t(1.0), p_weight * strength));
				return uint8_t(p_value > p_target ? Math::floor(next) : Math::ceil(next));
			},
			p_restriction, p_max_layers);
}

void Terrain::smooth_editor_paint_target(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, int p_layer,
		real_t p_strength, real_t p_pressure, int p_filter_radius, bool p_detail, real_t p_detail_scale, int p_restriction, int p_max_layers) {
	const StringName key = _editor_paint_target_key(p_layer);
	const real_t strength = MIN(real_t(1.0), CrimsonLandscapeBrushSettings::apply_strength_gamma(CLAMP(p_strength, real_t(0.0), real_t(10.0))) * CLAMP(p_pressure, real_t(0.0), real_t(1.0)));
	if (key.is_empty() || strength <= 0.0 || !Math::is_finite(strength)) {
		return;
	}
	Rect2i bounds;
	Vector<float> brush;
	if (!_build_landscape_editor_brush(p_points, p_radius, p_falloff, bounds, brush, true, true, get_paint_segments_per_cell())) {
		return;
	}
	const int width = bounds.size.x;
	const int depth = bounds.size.y;
	const float *coverage = brush.ptr();
	const int pitch = get_paint_segments_per_cell();
	const int radius = CLAMP(p_filter_radius, 1, 31);
	Vector<float> input;
	ERR_FAIL_COND(input.resize(brush.size()) != OK);
	float *weights = input.ptrw();
	// On the independent power-of-two grid each brush sample addresses an
	// exact byte. Avoid per-texel dictionary lookup and bilinear sampling.
	if (paint_target_segments == pitch && pitch > 0 && (pitch & (pitch - 1)) == 0 &&
			material_slot(key) > 0 && legacy_paint_weights.is_empty() && fine_paint_weights.is_empty() &&
			Rect2i(Vector2i(), cell_count * pitch + Vector2i(1, 1)).encloses(bounds)) {
		const Dictionary targets = paint_edit_layer_base ? Dictionary(paint_edit_layer_maps.get(height_edit_layers.get_selected_layer(), Dictionary())) : paint_target_maps;
		const Dictionary blocks = targets.get(key, Dictionary());
		for (int y = 0; y < depth; ++y) {
			for (int x = 0; x < width;) {
				const Vector2i at = bounds.position + Vector2i(x, y);
				const int span = MIN(width - x, TARGET_BLOCK_SIDE - at.x % TARGET_BLOCK_SIDE);
				const PackedByteArray bytes = blocks.get(at / TARGET_BLOCK_SIDE, PackedByteArray());
				float *dst = weights + y * width + x;
				if (bytes.is_empty()) {
					std::fill_n(dst, span, 0.0f);
				} else {
					std::copy_n(bytes.ptr() + target_offset(at), span, dst);
				}
				x += span;
			}
		}
	} else {
		for (int y = 0; y < depth; ++y) {
			for (int x = 0; x < width; ++x) {
				const Vector2i at = bounds.position + Vector2i(x, y);
				weights[y * width + x] = to_weight(_sample_active_paint_edit_layer(key, Vector2(at) / pitch) * MAX_WEIGHT);
			}
		}
	}

	struct BrushRow {
		int first = -1;
		int last = -1;
		bool contiguous = true;
	};
	Vector<BrushRow> rows;
	Vector<int> sums;
	Vector<float> detail;
	if (p_detail) {
		if (!_filter_landscape_editor_detail(bounds, weights, width, p_detail_scale, detail)) {
			return;
		}
	} else {
		// A circular stroke covers one interval per row. Prefix sums let a
		// symmetric smoothing window read that interval in constant time.
		ERR_FAIL_COND(rows.resize(depth) != OK || sums.resize(int64_t(width + 1) * depth) != OK);
		for (int y = 0; y < depth; ++y) {
			BrushRow &row = rows.write[y];
			int *prefix = sums.ptrw() + y * (width + 1);
			prefix[0] = 0;
			for (int x = 0; x < width; ++x) {
				const int index = y * width + x;
				prefix[x + 1] = prefix[x] + int(weights[index]);
				if (coverage[index] > 0.0f) {
					if (row.first < 0) {
						row.first = x;
					} else if (x != row.last + 1) {
						row.contiguous = false;
					}
					row.last = x;
				}
			}
		}
	}
	HashMap<Vector2i, bool> allowed;
	HashMap<Vector2i, PaintAllowListOwner> allow_list;
	const Rect2i changed = _edit_paint_samples(key, bounds, [&](const Vector2i &p_position, uint8_t p_previous) -> uint8_t {
		const Vector2i local = p_position - bounds.position;
		const int index = local.y * width + local.x;
		if (coverage[index] <= 0.0f || !_has_component_at_sample(p_position, get_paint_segments_per_cell())) {
			return p_previous;
		}
		if (p_restriction != 0 && p_restriction != 3) {
			const Vector2i component = (p_position / get_paint_segments_per_cell()).min(cell_count - Vector2i(1, 1));
			bool *can_paint = allowed.getptr(component);
			if (!can_paint) {
				can_paint = &allowed.insert(component, _paint_target_can_edit_component(key, component, p_restriction, p_max_layers))->value;
			}
			if (!*can_paint) {
				return p_previous;
			}
		}
		real_t target;
		if (p_detail) {
			target = detail[index];
		} else {
			const int range_x = MIN(radius, MIN(local.x, width - local.x - 1));
			const int range_y = MIN(radius, MIN(local.y, depth - local.y - 1));
			int sum = 0;
			int count = 0;
			for (int y = -range_y; y <= range_y; ++y) {
				const BrushRow &a = rows[local.y + y];
				const BrushRow &b = rows[local.y - y];
				if (a.contiguous && b.contiguous) {
					const int extent = MIN(range_x, MIN(local.x - MAX(a.first, b.first), MIN(a.last, b.last) - local.x));
					if (extent >= 0) {
						const int *prefix = sums.ptr() + (local.y + y) * (width + 1) + local.x;
						sum += prefix[extent + 1] - prefix[-extent];
						count += 2 * extent + 1;
					}
					continue;
				}
				// Masked and patterned brushes can contain gaps. Keep the four
				// mirrored coverage checks for those rows.
				const int front = index + y * width;
				const int back = index - y * width;
				for (int x = -range_x; x <= range_x; ++x) {
					if (coverage[front + x] > 0.0f && coverage[front - x] > 0.0f && coverage[back + x] > 0.0f && coverage[back - x] > 0.0f) {
						sum += int(weights[front + x]);
						++count;
					}
				}
			}
			target = sum / count;
		}
		const real_t value = Math::lerp(real_t(p_previous), target, real_t(coverage[index]) * strength);
		const uint8_t edited = uint8_t(CLAMP(value, real_t(0.0), real_t(MAX_WEIGHT)));
		return p_restriction == 3 ? restrict_paint_allow_list_weight(*this, key, p_position, p_previous, edited, allow_list) : edited;
	});
	_refresh_paint_target_cells(changed);
}

void Terrain::begin_editor_paint_stroke() {
	editor_paint_stroke_active = true;
	paint_stroke_originals.clear();
	paint_stroke_gamma = CrimsonLandscapeBrushSettings::get_paint_strength_gamma();
	paint_stroke_startup_slowdown = CrimsonLandscapeBrushSettings::is_paint_startup_slowdown_enabled();
}

void Terrain::end_editor_paint_stroke() {
	editor_paint_stroke_active = false;
	paint_stroke_originals.clear();
	paint_stroke_startup_slowdown = false;
}
#endif

void Terrain::apply_editor_paint_tick(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_falloff, int p_layer,
		bool p_inverted, bool p_use_target_value, real_t p_target_value, real_t p_pressure, bool p_alternate, int p_exclusive_mode, int p_restriction, int p_max_layers, int p_allow_list_action) {
#ifdef TOOLS_ENABLED
	const bool restore_automatic = p_layer == -1;
	const StringName target = restore_automatic ? SNAME("base") : _editor_paint_target_key(p_layer);
	if (target.is_empty() || !can_edit_paint_targets()) {
		return;
	}
	const int cap = sculpt_session && !restore_automatic && !p_inverted ? int(sculpt_session->opacity * MAX_WEIGHT) : MAX_WEIGHT;
	if (cap == 0) {
		return;
	}
	const int pitch = get_paint_segments_per_cell();
	const bool component_brush = landscape_editor_brush.shape == SCULPT_BRUSH_COMPONENT;
	if (!restore_automatic && p_restriction == 3 && p_allow_list_action != 0) {
		// The Component brush has no allow-list overlap operation. Circle-derived brushes use the stamp footprint, independent of its raster mask.
		if (component_brush) {
			return;
		}
		Rect2i removed;
		for (const Vector2i &at : _landscape_paint_overlapped_components(p_points, p_radius, false)) {
			const bool was_allowed = is_paint_component_allowed(target, at);
			set_paint_component_allowed(target, at, p_allow_list_action > 0);
			if (was_allowed && p_allow_list_action < 0) {
				const Rect2i region(at * pitch, Vector2i(pitch + 1, pitch + 1));
				const Rect2i changed = _edit_paint_samples(target, region, [](const Vector2i &, uint8_t) -> uint8_t { return 0; });
				if (changed.has_area()) {
					removed = removed.has_area() ? removed.merge(changed) : changed;
				}
			}
		}
		_refresh_paint_target_cells(removed);
		return;
	}
	if (p_strength < 0.0 || p_pressure <= 0.0 || !Math::is_finite(p_strength) || !Math::is_finite(p_pressure) || !Math::is_finite(p_target_value)) {
		return;
	}
	const float strength = Math::pow(float(MIN(p_strength, real_t(10.0))), float(paint_stroke_gamma)) * float(MIN(p_pressure, real_t(1.0))) * MAX_WEIGHT;
	if (strength <= 0.0f) {
		return;
	}
	Rect2i bounds;
	Vector<float> brush;
	if (!_build_landscape_editor_brush(p_points, p_radius, p_falloff, bounds, brush, true, true, get_paint_segments_per_cell())) {
		return;
	}

	const bool exclusive = p_exclusive_mode == 2 || (p_exclusive_mode == 0 && p_alternate) || (p_exclusive_mode == 1 && !p_alternate);
	const StringName group = _paint_blend_group_key(target);
	Vector<StringName> affected;
	// Restore affects only this active edit layer. Explicit base hides the
	// generated result without destroying any underlying eraser masks.
	const bool kit = sculpt_session && editor_paint_stroke_active;
	const bool base_cover = kit && sculpt_session->cover_base;
	const StringName cut = kit ? sculpt_session->cut_key : StringName();
	if (restore_automatic || (base_cover && !p_inverted)) {
		for (const String &key : get_paint_target_keys()) {
			if (key != "base" && !is_deleted_paint_target(key)) {
				affected.push_back(StringName(key));
			}
		}
	}
	if (restore_automatic && kit) {
		for (const KeyValue<Variant, Variant> &entry : sculpt_session->paint_pass_sources) {
			if (_is_generated_cut(entry.key)) {
				affected.push_back(entry.key);
			}
		}
	} else if (base_cover) {
		affected.push_back(SNAME("__region_cut_base"));
	} else if (!restore_automatic) {
		if (p_layer != 0 || !kit) {
			affected.push_back(target);
		}
		if (p_inverted && !cut.is_empty() && _generated_source().is_valid()) {
			affected.push_back(cut);
		}
	}
	if (!restore_automatic && !base_cover && !p_inverted && exclusive && !group.is_empty()) {
		for (const String &key : get_paint_target_keys()) {
			const StringName peer(key);
			if (peer != target && !is_deleted_paint_target(peer) && _paint_blend_group_key(peer) == group) {
				affected.push_back(peer);
			}
		}
	}
	const float step = MAX(1.0f, strength);
	const int target_weight = int(CLAMP(p_target_value * MAX_WEIGHT, real_t(0.0), real_t(MAX_WEIGHT)));
	const float *coverage = brush.ptr();
	// In the Kit, each press adds up to Strength once per texel. Mouse
	// events may overlap arbitrarily, so only a stronger footprint can
	// increase the contribution. Other editor brushes keep their tick flow.
	const bool stroke_limited = sculpt_session && editor_paint_stroke_active;
	const bool inherits_legacy = paint_edit_layer_base == 0 || height_edit_layers.get_selected_layer() == paint_edit_layer_base;
	// Exclusive peers lose only incremental gains, including at full opacity.
	PackedByteArray additions;
	if (!restore_automatic && !base_cover && !p_inverted && (stroke_limited || cap < MAX_WEIGHT) && affected.size() > 1) {
		ERR_FAIL_COND(additions.resize_initialized(brush.size()) != OK);
	}
	uint8_t *gains = additions.ptrw();
	Rect2i dirty;
	for (const StringName &layer : affected) {
		const bool correction = _is_generated_cut(layer);
		// Subtraction only owns texels in the selected material's footprint.
		// A sweep over empty ground must not hide a future stamp there.
		PackedByteArray footprint;
		Vector2i extent;
		Vector2 step_uv;
		Vector2 origin_uv;
		if (correction && !restore_automatic && !base_cover) {
			const Ref<Resource> generated = _generated_source();
			const Array weights = generated->get_meta(SNAME("weights"), Array());
			const PackedStringArray paths = generated->get_meta(SNAME("surface_paths"), PackedStringArray());
			const Array materials = generated->get_meta(SNAME("materials"), Array());
			const Vector4 uv = generated->get_meta(SNAME("uv"), Vector4());
			for (int i = 0; i < MIN(weights.size(), materials.size()); ++i) {
				const Ref<Material> material = materials[i];
				const String path = i < paths.size() ? paths[i] : (material.is_valid() ? material->get_path() : String());
				const Ref<Image> image = weights[i];
				if (path == sculpt_session->paint_path && image.is_valid() && !image->is_empty()) {
					extent = image->get_size();
					footprint = image->get_data();
					step_uv = Vector2(uv.x, uv.y) * Vector2(extent) * cell_size / pitch;
					origin_uv = Vector2(uv.z, uv.w) * Vector2(extent) - Vector2(0.5, 0.5);
					break;
				}
			}
			if (footprint.is_empty()) {
				continue;
			}
		}
		const StringName permission_target = correction ? target : layer;
		const bool inverted = correction ? (restore_automatic || (base_cover && p_inverted)) :
				(restore_automatic || p_inverted || base_cover || layer != target);
		HashMap<Vector2i, PaintStrokeSample> *originals = !stroke_limited && paint_stroke_startup_slowdown && !p_use_target_value && !restore_automatic ? &paint_stroke_originals[layer] : nullptr;
		const bool use_source = stroke_limited && !(gains && inverted);
		const Dictionary pass_blocks = use_source ? Dictionary(sculpt_session->paint_pass_sources.get(layer, Dictionary())) : Dictionary();
		const int slot = material_slot(layer);
		const bool fallback = inherits_legacy && slot >= 0 && (slot == 0 || !legacy_paint_weights.is_empty() || !fine_paint_weights.is_empty());
		Vector2i cached_block(-1, -1);
		PackedByteArray initial_bytes;
		HashMap<Vector2i, bool> allowed;
		HashMap<Vector2i, PaintAllowListOwner> allow_list;
		const Rect2i changed = _edit_paint_samples(layer, bounds, [&](const Vector2i &p_position, uint8_t p_previous) -> uint8_t {
			const Vector2i local = p_position - bounds.position;
			const float weight = coverage[local.y * bounds.size.x + local.x];
			if (weight <= 0.0 || !_has_component_at_sample(p_position, get_paint_segments_per_cell())) {
				return p_previous;
			}
			if (!footprint.is_empty()) {
				const Vector2i last = extent - Vector2i(1, 1);
				const Vector2i a = Vector2i((Vector2(p_position) * step_uv + origin_uv).floor()).clamp(Vector2i(), last);
				const Vector2i b = (a + Vector2i(1, 1)).min(last);
				const uint8_t *pixels = footprint.ptr();
				if (!(pixels[a.y * extent.x + a.x] || pixels[a.y * extent.x + b.x] ||
							pixels[b.y * extent.x + a.x] || pixels[b.y * extent.x + b.x])) {
					return p_previous;
				}
			}
			int source = p_previous;
			if (use_source) {
				// _edit_paint_samples visits a block at a time. Avoid a hash
				// lookup per texel and keep memory bounded by authored blocks.
				const Vector2i block = p_position / TARGET_BLOCK_SIDE;
				if (block != cached_block) {
					cached_block = block;
					initial_bytes = pass_blocks.get(block, PackedByteArray());
				}
				if (!initial_bytes.is_empty()) {
					source = initial_bytes[target_offset(p_position)];
				} else {
					source = fallback ? to_weight(_sample_legacy_paint_target(Vector2(p_position) / pitch, slot) * MAX_WEIGHT) : 0;
				}
			} else if (originals) {
				PaintStrokeSample *sample = originals->getptr(p_position);
				if (!sample) {
					sample = &originals->insert(p_position, PaintStrokeSample{ 0.0f, p_previous })->value;
				}
				source = int(Math::lerp(float(sample->original), float(p_previous), MIN(sample->coverage * 0.05f, 1.0f)));
				sample->coverage = MIN(sample->coverage + weight, 20.0f);
			}
			if (p_restriction != 0 && p_restriction != 3) {
				const Vector2i owner = p_position / pitch;
				const Vector2i first = (owner - Vector2i(p_position.x % pitch == 0, p_position.y % pitch == 0)).max(Vector2i());
				const Vector2i last = owner.min(cell_count - Vector2i(1, 1));
				bool can_edit = false;
				for (int y = first.y; y <= last.y && !can_edit; ++y) {
					for (int x = first.x; x <= last.x && !can_edit; ++x) {
						const Vector2i component(x, y);
						bool *can_paint = allowed.getptr(component);
						if (!can_paint) {
							const bool editable = is_editor_terrain_component_loaded(component) && (correction || _paint_target_can_edit_component(permission_target, component, p_restriction, p_max_layers));
							can_paint = &allowed.insert(component, editable)->value;
						}
						can_edit = *can_paint;
					}
				}
				if (!can_edit) {
					return p_previous;
				}
			}
			const int index = local.y * bounds.size.x + local.x;
			uint8_t edited;
			if (!inverted && !correction && p_use_target_value) {
				const float amount = weight * strength / MAX_WEIGHT;
				const float value = Math::lerp(float(source), float(target_weight), amount);
				if (stroke_limited) {
					const int next = to_weight(value);
					edited = target_weight < source ? MIN(next, int(p_previous)) : MAX(MIN(next, cap), int(p_previous));
				} else {
					edited = uint8_t(CLAMP(value, 0.0f, float(MAX_WEIGHT)));
				}
			} else {
				const int delta = gains && inverted ? gains[index] : int(Math::round(weight * step));
				const int next = inverted ? MIN(source - delta, int(p_previous)) : MAX(MIN(source + delta, cap), int(p_previous));
				edited = uint8_t(CLAMP(next, 0, MAX_WEIGHT));
			}
			if (p_restriction == 3) {
				edited = restrict_paint_allow_list_weight(*this, permission_target, p_position, p_previous, edited, allow_list);
			}
			if (gains && !inverted) {
				gains[index] = MAX(0, int(edited) - p_previous);
			}
			return edited;
		});
		if (changed.has_area()) {
			if (correction && kit) {
				sculpt_session->edited_cuts.insert(layer);
			}
			dirty = dirty.has_area() ? dirty.merge(changed) : changed;
		}
	}
	_refresh_paint_target_cells(dirty);
#endif
}
