#include "crimson_terrain.h"

#include "crimson_terrain_visibility.h"

#ifdef TOOLS_ENABLED
#include "crimson_terrain_region_source.h"
#include <type_traits>
#endif

#include "core/config/engine.h"
#include "core/io/image.h"

namespace {

using namespace CrimsonTerrainVisibility;

constexpr Vector2i block_extent(VERTEX_BLOCK_SIZE, VERTEX_BLOCK_SIZE);

void merge_visibility_layer(Dictionary &r_composed, const Dictionary &p_layer, const Dictionary &p_script) {
	for (const KeyValue<Variant, Variant> &entry : p_layer) {
		const PackedByteArray authored = entry.value;
		PackedByteArray merged = r_composed.get(entry.key, PackedByteArray());
		if (merged.is_empty()) {
			r_composed[entry.key] = authored;
			continue;
		}
		uint8_t *destination = merged.ptrw();
		const uint8_t *source = authored.ptr();
		for (int i = 0; i < VERTEX_BLOCK_VALUES; ++i) {
			destination[i] = MIN(255, int(destination[i]) + source[i]);
		}
		r_composed[entry.key] = merged;
	}
	for (const KeyValue<Variant, Variant> &entry : p_script) {
		const PackedInt32Array values = entry.value;
		PackedByteArray merged = r_composed.get(entry.key, PackedByteArray());
		if (merged.is_empty()) {
			ERR_CONTINUE(merged.resize_initialized(VERTEX_BLOCK_VALUES) != OK);
		}
		uint8_t *destination = merged.ptrw();
		const int32_t *source = values.ptr();
		for (int i = 0; i < VERTEX_BLOCK_VALUES; ++i) {
			destination[i] = CLAMP(int64_t(destination[i]) + source[i], int64_t(0), int64_t(255));
		}
		if (merged.count(0) == VERTEX_BLOCK_VALUES) {
			r_composed.erase(entry.key);
		} else {
			r_composed[entry.key] = merged;
		}
	}
}

template <typename PackedArray>
Dictionary remap_visibility_blocks(const Dictionary &p_source, const Rect2i &p_source_grid, Vector2i p_destination_size, Vector2i p_offset, bool p_resample, bool p_pad_edges, const CrimsonTerrainRegionSource *p_retile_source, int p_density) {
	const Rect2i destination_grid(Vector2i(), p_destination_size);
	// Only visit destination blocks that can sample nonempty source blocks.
	const Vector2 scale(real_t(MAX(1, p_source_grid.size.x - 1)) / MAX(1, p_destination_size.x - 1),
			real_t(MAX(1, p_source_grid.size.y - 1)) / MAX(1, p_destination_size.y - 1));
	HashSet<Vector2i> candidates;
	const auto add_footprint = [&](const Rect2i &p_source_samples) {
		const Rect2i source = p_source_grid.intersection(p_source_samples);
		if (!source.has_area()) {
			return;
		}
		const Vector2i local = source.position - p_source_grid.position;
		Rect2i destination(local + p_offset, source.size);
		if (p_resample) {
			const Vector2i first((Vector2(local - Vector2i(1, 1)) / scale).floor());
			const Vector2i end((Vector2(local + source.size + Vector2i(1, 1)) / scale).ceil());
			destination = Rect2i(first, end - first);
		} else if (p_pad_edges) {
			Vector2i first = destination.position;
			Vector2i end = destination.get_end();
			for (int axis = 0; axis < 2; axis++) {
				if (local[axis] == 0) {
					first[axis] = 0;
				}
				if (local[axis] + source.size[axis] == p_source_grid.size[axis]) {
					end[axis] = p_destination_size[axis];
				}
			}
			destination = Rect2i(first, end - first);
		}
		destination = destination.intersection(destination_grid);
		if (!destination.has_area()) {
			return;
		}
		const Vector2i first = destination.position / VERTEX_BLOCK_SIZE;
		const Vector2i last = (destination.get_end() - Vector2i(1, 1)) / VERTEX_BLOCK_SIZE;
		for (int z = first.y; z <= last.y; ++z) {
			for (int x = first.x; x <= last.x; ++x) {
				candidates.insert(Vector2i(x, z));
			}
		}
	};
	for (const KeyValue<Variant, Variant> &entry : p_source) {
		add_footprint(Rect2i(Vector2i(entry.key) * VERTEX_BLOCK_SIZE, block_extent));
	}
#ifdef TOOLS_ENABLED
	CrimsonTerrainRegionSource::BorderValues donor_borders;
	if (!p_source.is_empty() && p_retile_source) {
		const Vector2i component_extent(p_density + 1, p_density + 1);
		for (const Vector2i &cell : p_retile_source->get_absent_cells()) {
			add_footprint(Rect2i(cell * p_density, component_extent));
		}
	}
#endif
	const auto read_value = [&](Vector2i p_sample) -> int32_t {
		const Variant *bucket = p_source.getptr(p_sample / VERTEX_BLOCK_SIZE);
		if (!bucket) {
			return 0;
		}
		const PackedArray data = *bucket;
		const Vector2i index = p_sample % VERTEX_BLOCK_SIZE;
		return data[index.y * VERTEX_BLOCK_SIZE + index.x];
	};
	Dictionary output;
	for (const Vector2i &block : candidates) {
		const Vector2i origin = block * VERTEX_BLOCK_SIZE;
		const Rect2i clip = destination_grid.intersection(Rect2i(origin, block_extent));
		PackedArray values;
		for (int z = 0; z < clip.size.y; ++z) {
			for (int x = 0; x < clip.size.x; ++x) {
				const Vector2i target = origin + Vector2i(x, z);
				Vector2i source = p_source_grid.position + (p_resample ? Vector2i((Vector2(target) * scale).round()) : target - p_offset);
				if (p_pad_edges) {
					source = source.clamp(p_source_grid.position, p_source_grid.get_end() - Vector2i(1, 1));
				}
				if (!p_source_grid.has_point(source)) {
					continue;
				}
				int32_t value;
#ifdef TOOLS_ENABLED
				if (p_retile_source) {
					if constexpr (std::is_same_v<PackedArray, PackedByteArray>) {
						real_t weight = 0.0;
						p_retile_source->sample(source, p_density, read_value, donor_borders, weight);
						value = int32_t(weight);
					} else {
						value = p_retile_source->is_source_sample(source, p_density) ? read_value(source) : 0;
					}
				} else
#endif
				{
					value = read_value(source);
				}
				if (value != 0) {
					if (values.is_empty()) {
						ERR_FAIL_COND_V(values.resize_initialized(VERTEX_BLOCK_VALUES) != OK, Dictionary());
					}
					values.set(z * VERTEX_BLOCK_SIZE + x, value);
				}
			}
		}
		if (!values.is_empty()) {
			output[block] = values;
		}
	}
	return output;
}

} // namespace

Dictionary Terrain::_compose_visibility_vertices(int64_t p_below_layer) const {
	Dictionary composed = visibility_base_vertices.duplicate();
	for (const Variant &item : height_edit_layers.get_layers()) {
		const Dictionary layer = item;
		const int64_t id = layer[SNAME("id")];
		if (id == p_below_layer) {
			break;
		}
		if (bool(layer[SNAME("visible")])) {
			merge_visibility_layer(composed, visibility_edit_vertices.get(id, Dictionary()), visibility_script_deltas.get(id, Dictionary()));
		}
	}
	return composed;
}

Dictionary Terrain::_get_visibility_pre_script_vertices(int64_t p_id) const {
	Dictionary composed = _compose_visibility_vertices(p_id);
	merge_visibility_layer(composed, visibility_edit_vertices.get(p_id, Dictionary()), Dictionary());
	return composed;
}

Dictionary Terrain::get_visibility_edit_layer_state() const {
	if (visibility_base_vertices.is_empty() && visibility_edit_vertices.is_empty() && visibility_script_deltas.is_empty()) {
		return Dictionary();
	}
	Dictionary state;
	state[SNAME("version")] = VERTEX_FORMAT_VERSION;
	state[SNAME("sample_size")] = Vector2i(_sample_width(), _sample_depth());
	state[SNAME("base")] = visibility_base_vertices.duplicate();
	state[SNAME("layers")] = visibility_edit_vertices.duplicate(true);
	state[SNAME("script_deltas")] = visibility_script_deltas.duplicate(true);
	return state;
}

Dictionary Terrain::build_visibility_grid_state(Vector2i p_size, Vector2i p_offset, bool p_resample, Rect2i p_source_bounds, const CrimsonTerrainRegionSource *p_retile_source) const {
	Dictionary state = get_visibility_edit_layer_state();
	if (state.is_empty() || p_size.x < 1 || p_size.y < 1) {
		return Dictionary();
	}
	const bool explicit_bounds = p_source_bounds.has_area();
	const Rect2i source = explicit_bounds ? p_source_bounds : Rect2i(Vector2i(), state[SNAME("sample_size")]);
	state[SNAME("sample_size")] = p_size;
	state[SNAME("base")] = remap_visibility_blocks<PackedByteArray>(visibility_base_vertices, source, p_size, p_offset, p_resample, explicit_bounds, p_retile_source, height_segments_per_cell);
	Dictionary authored;
	for (const KeyValue<Variant, Variant> &entry : visibility_edit_vertices) {
		const Dictionary mapped = remap_visibility_blocks<PackedByteArray>(entry.value, source, p_size, p_offset, p_resample, explicit_bounds, p_retile_source, height_segments_per_cell);
		if (!mapped.is_empty()) {
			authored[entry.key] = mapped;
		}
	}
	Dictionary scripts;
	for (const KeyValue<Variant, Variant> &entry : visibility_script_deltas) {
		const Dictionary mapped = remap_visibility_blocks<PackedInt32Array>(entry.value, source, p_size, p_offset, p_resample, explicit_bounds, p_retile_source, height_segments_per_cell);
		if (!mapped.is_empty()) {
			scripts[entry.key] = mapped;
		}
	}
	state[SNAME("layers")] = authored;
	state[SNAME("script_deltas")] = scripts;
	return state;
}

void Terrain::_deserialize_visibility_edit_layer_state(const Dictionary &p_state) {
	visibility_base_vertices.clear();
	visibility_edit_vertices.clear();
	visibility_script_deltas.clear();
	const Vector2i size(_sample_width(), _sample_depth());
	if (int(p_state.get(SNAME("version"), 0)) != VERTEX_FORMAT_VERSION || Vector2i(p_state.get(SNAME("sample_size"), Vector2i())) != size) {
		return;
	}
	visibility_base_vertices = sanitize_vertices(p_state.get(SNAME("base"), Dictionary()), size);
	const Dictionary layers = p_state.get(SNAME("layers"), Dictionary());
	for (const KeyValue<Variant, Variant> &entry : layers) {
		if (entry.key.get_type() == Variant::INT && entry.value.get_type() == Variant::DICTIONARY && height_edit_layers.has_layer(entry.key)) {
			const Dictionary values = sanitize_vertices(entry.value, size);
			if (!values.is_empty()) {
				visibility_edit_vertices[entry.key] = values;
			}
		}
	}
	const Rect2i block_grid(Vector2i(), (size + (block_extent - Vector2i(1, 1))) / VERTEX_BLOCK_SIZE);
	const Dictionary scripts = p_state.get(SNAME("script_deltas"), Dictionary());
	for (const KeyValue<Variant, Variant> &entry : scripts) {
		if (entry.key.get_type() != Variant::INT || entry.value.get_type() != Variant::DICTIONARY || !height_edit_layers.has_layer(entry.key)) {
			continue;
		}
		const Dictionary source = entry.value;
		Dictionary values;
		for (const KeyValue<Variant, Variant> &block : source) {
			if (block.key.get_type() != Variant::VECTOR2I || block.value.get_type() != Variant::PACKED_INT32_ARRAY || !block_grid.has_point(block.key)) {
				continue;
			}
			const PackedInt32Array deltas = block.value;
			if (deltas.size() == VERTEX_BLOCK_VALUES) {
				values[block.key] = deltas;
			}
		}
		if (!values.is_empty()) {
			visibility_script_deltas[entry.key] = values;
		}
	}
}

void Terrain::set_visibility_edit_layer_state(const Dictionary &p_state) {
	bool can_restore = _can_change_height_edit_layers();
#ifdef TOOLS_ENABLED
	// Kit undo, redo and cancellation restore the same authored layers outside
	// the Godot editor. Do not enable general layer editing in a running game.
	can_restore |= sculpt_session && !height_stroke_active && !editor_paint_stroke_active && !terrain_save_in_progress;
#endif
	if (!can_restore) {
		return;
	}
	const Vector2i size(_sample_width(), _sample_depth());
	if (!p_state.is_empty() && (int(p_state.get(SNAME("version"), 0)) != VERTEX_FORMAT_VERSION || Vector2i(p_state.get(SNAME("sample_size"), Vector2i())) != size)) {
		return;
	}
	const Dictionary previous = get_visibility_edit_layer_state();
	_deserialize_visibility_edit_layer_state(p_state);
	if (get_visibility_edit_layer_state() != previous) {
		_visibility_authoring_changed();
	}
}

#ifdef TOOLS_ENABLED
bool Terrain::can_clear_active_visibility_layer() const {
	const int64_t selected = get_active_height_edit_layer();
	return can_edit_paint_targets() && (selected == 0 || selected != get_landscape_spline_height_layer());
}

bool Terrain::clear_active_visibility_layer() {
	if (!_can_change_height_edit_layers() || !can_clear_active_visibility_layer()) {
		return false;
	}
	const int64_t id = get_active_height_edit_layer();
	const bool original_layer = id == 0 || id == paint_edit_layer_base;
	const Dictionary authored = id == 0 ? visibility_base_vertices : Dictionary(visibility_edit_vertices.get(id, Dictionary()));
	if (authored.is_empty() && (!original_layer || (visibility_base_vertices.is_empty() && height_visibility.is_empty()))) {
		return false;
	}

	HashSet<Vector2i> components;
	for (int y = 0; y < cell_count.y; ++y) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, y);
			const NodePath owner = landscape_component_levels.get(cell, NodePath());
			if (has_terrain_component(cell) && !hidden_overview_cells.has(cell) && (owner.is_empty() || get_node_or_null(owner))) {
				components.insert(cell);
			}
		}
	}

	const auto remaining_vertices = [&](const Dictionary &p_source) -> Dictionary {
		if (components.size() == cell_count.x * cell_count.y) {
			return Dictionary();
		}
		const int pitch = height_segments_per_cell;
		Dictionary remaining;
		for (const KeyValue<Variant, Variant> &entry : p_source) {
			const Vector2i origin = Vector2i(entry.key) * VERTEX_BLOCK_SIZE;
			PackedByteArray values = entry.value;
			for (int i = 0; i < values.size(); ++i) {
				if (values[i] == 0) {
					continue;
				}
				const Vector2i sample = origin + Vector2i(i % VERTEX_BLOCK_SIZE, i / VERTEX_BLOCK_SIZE);
				const Vector2i owner = sample / pitch;
				const Vector2i first = owner - Vector2i(sample.x % pitch == 0, sample.y % pitch == 0);
				bool clear = false;
				for (int y = first.y; y <= owner.y && !clear; ++y) {
					for (int x = first.x; x <= owner.x && !clear; ++x) {
						clear = components.has(Vector2i(x, y));
					}
				}
				if (clear) {
					values.set(i, 0);
				}
			}
			if (values.count(0) != VERTEX_BLOCK_VALUES) {
				remaining[entry.key] = values;
			}
		}
		return remaining;
	};

	bool changed = false;
	if (original_layer) {
		const Dictionary base = remaining_vertices(visibility_base_vertices);
		changed = base != visibility_base_vertices;
		visibility_base_vertices = base;
	}
	if (id > 0) {
		const Dictionary remaining = remaining_vertices(authored);
		if (remaining != authored) {
			changed = true;
			if (remaining.is_empty()) {
				visibility_edit_vertices.erase(id);
			} else {
				visibility_edit_vertices[id] = remaining;
			}
		}
	}
	if (changed) {
		_visibility_authoring_changed();
	}
	if (original_layer && !height_visibility.is_empty()) {
		Dictionary legacy;
		for (const KeyValue<Variant, Variant> &entry : height_visibility) {
			if (!components.has(entry.key)) {
				legacy[entry.key] = entry.value;
			}
		}
		if (legacy != height_visibility) {
			set_height_visibility(legacy);
			changed = true;
		}
	}
	return changed;
}
#endif

bool Terrain::_refresh_visibility_edit_layers() {
	Dictionary composed = _compose_visibility_vertices();
	if (composed == visibility_composed_vertices) {
		return false;
	}
	uint8_t changed[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	const auto mark = [&](const Dictionary &p_before, const Dictionary &p_after) {
		for (const KeyValue<Variant, Variant> &entry : p_before) {
			if (p_after.get(entry.key, Variant()) == entry.value) {
				continue;
			}
			const Vector2i first_vertex = Vector2i(entry.key) * VERTEX_BLOCK_SIZE;
			const Vector2i first = (first_vertex - Vector2i(1, 1)).max(Vector2i()) / height_segments_per_cell;
			const Vector2i last = ((first_vertex + block_extent - Vector2i(1, 1)) / height_segments_per_cell).min(cell_count - Vector2i(1, 1));
			for (int z = first.y; z <= last.y; ++z) {
				for (int x = first.x; x <= last.x; ++x) {
					changed[z * cell_count.x + x] = 1;
				}
			}
		}
	};
	mark(visibility_composed_vertices, composed);
	mark(composed, visibility_composed_vertices);
	visibility_composed_vertices = composed;
	_update_changed_height_cells(changed);
	return true;
}

void Terrain::_visibility_authoring_changed() {
	height_edit_layers_dirty = true;
	if (!_refresh_visibility_edit_layers()) {
		// Higher brushes still need to reread lower data hidden by the final composite.
		emit_signal(SNAME("terrain_edited"));
	}
}

Ref<Image> Terrain::get_visibility_edit_layer_input(int64_t p_id) const {
	if (!_has_height_data() || !height_edit_layers.has_layer(p_id)) {
		return Ref<Image>();
	}
	const Vector2i size(_sample_width(), _sample_depth());
	if (int64_t(size.x) * size.y > Image::MAX_PIXELS) {
		return Ref<Image>();
	}
	const PackedByteArray data = read_vertices(_get_visibility_pre_script_vertices(p_id), Rect2i(Vector2i(), size));
	return data.is_empty() ? Ref<Image>() : Image::create_from_data(size.x, size.y, false, Image::FORMAT_L8, data);
}

Error Terrain::write_visibility_edit_layer_surface(int64_t p_id, const Ref<Image> &p_surface) {
	if (!_can_change_height_edit_layers()) {
		return ERR_BUSY;
	}
	bool editable = false;
	for (const Variant &record : height_edit_layers.get_layers()) {
		const Dictionary layer = record;
		if (int64_t(layer[SNAME("id")]) == p_id) {
			editable = !bool(layer[SNAME("locked")]);
			break;
		}
	}
	if (!editable) {
		return ERR_UNAUTHORIZED;
	}
	const Vector2i size(_sample_width(), _sample_depth());
	if (p_surface.is_null() || p_surface->is_empty() || p_surface->get_size() != size ||
			p_surface->get_format() != Image::FORMAT_L8 || p_surface->has_mipmaps()) {
		return ERR_INVALID_PARAMETER;
	}
	const PackedByteArray result = p_surface->get_data();
	const PackedByteArray prior = read_vertices(_get_visibility_pre_script_vertices(p_id), Rect2i(Vector2i(), size));
	if (prior.is_empty()) {
		return ERR_OUT_OF_MEMORY;
	}
	const uint8_t *target = result.ptr();
	const uint8_t *base = prior.ptr();
	Dictionary output;
	for (int start_z = 0; start_z < size.y; start_z += VERTEX_BLOCK_SIZE) {
		for (int start_x = 0; start_x < size.x; start_x += VERTEX_BLOCK_SIZE) {
			PackedInt32Array deltas;
			for (int z = 0; z < MIN(VERTEX_BLOCK_SIZE, size.y - start_z); ++z) {
				for (int x = 0; x < MIN(VERTEX_BLOCK_SIZE, size.x - start_x); ++x) {
					const int index = (start_z + z) * size.x + start_x + x;
					if (target[index] != base[index]) {
						if (deltas.is_empty() && deltas.resize_initialized(VERTEX_BLOCK_VALUES) != OK) {
							return ERR_OUT_OF_MEMORY;
						}
						deltas.set(z * VERTEX_BLOCK_SIZE + x, int(target[index]) - base[index]);
					}
				}
			}
			if (!deltas.is_empty()) {
				output[Vector2i(start_x, start_z) / VERTEX_BLOCK_SIZE] = deltas;
			}
		}
	}
	if (output == Dictionary(visibility_script_deltas.get(p_id, Dictionary()))) {
		return OK;
	}
	if (output.is_empty()) {
		visibility_script_deltas.erase(p_id);
	} else {
		visibility_script_deltas[p_id] = output;
	}
	_visibility_authoring_changed();
	return OK;
}

void Terrain::_apply_native_height_visibility(const Vector<Vector3> &p_points, real_t p_radius, bool p_hide, real_t p_falloff) {
#ifdef TOOLS_ENABLED
	const int64_t id = get_active_height_edit_layer();
	const bool kit_stroke = sculpt_session && sculpt_session->auxiliary_active && sculpt_session->tool == SNAME("visibility") && !terrain_save_in_progress;
	if ((!kit_stroke && !_can_change_height_edit_layers()) || (id > 0 && !_is_paint_edit_layer_editable(id)) || p_points.is_empty() || !Math::is_finite(p_radius) ||
			p_radius <= 0.0 || !Math::is_finite(p_falloff)) {
		return;
	}
	const Transform3D transform = is_inside_tree() ? get_global_transform() : get_transform();
	if (!transform.is_finite() || transform.basis.determinant() == 0.0) {
		return;
	}
	const Transform3D inverse = transform.affine_inverse();
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t radius = _landscape_editor_local_radius(p_radius) / step;
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	if (!Math::is_finite(radius) || radius <= 0.0) {
		return;
	}
	Dictionary authored = id > 0 ? Dictionary(visibility_edit_vertices.get(id, Dictionary())).duplicate() : visibility_base_vertices.duplicate();
	const Vector2 limit(_sample_width() - 1, _sample_depth() - 1);
	const bool newest_only = _landscape_editor_uses_single_stamp();
	const int stamps = newest_only ? 1 : MIN(p_points.size(), 10);
	bool changed = false;
	for (int stamp = 0; stamp < stamps; ++stamp) {
		const int input = newest_only ? p_points.size() - 1 : (stamps > 1 ? stamp * (p_points.size() - 1) / (stamps - 1) : 0);
		const Vector3 hit = inverse.xform(p_points[input]);
		const Vector2 center = Vector2(hit.x, hit.z) / step;
		if (!center.is_finite()) {
			continue;
		}
		const Vector2 span(radius, radius);
		const Vector2i first = Vector2i((center - span).ceil().clamp(Vector2(), limit));
		const Vector2i last = Vector2i((center + span).floor().clamp(Vector2(), limit));
		const Rect2i brush(first, last - first + Vector2i(1, 1));
		for (int z = first.y / VERTEX_BLOCK_SIZE; z <= last.y / VERTEX_BLOCK_SIZE; ++z) {
			for (int x = first.x / VERTEX_BLOCK_SIZE; x <= last.x / VERTEX_BLOCK_SIZE; ++x) {
				const Vector2i block(x, z);
				const Vector2i origin = block * VERTEX_BLOCK_SIZE;
				PackedByteArray storage = authored.get(block, PackedByteArray());
				if (storage.is_empty()) {
					if (!p_hide) {
						continue;
					}
					ERR_CONTINUE(storage.resize_initialized(VERTEX_BLOCK_VALUES) != OK);
				}
				const Rect2i area = Rect2i(origin, block_extent).intersection(brush);
				uint8_t *destination = nullptr;
				for (int sample_z = area.position.y; sample_z < area.get_end().y; ++sample_z) {
					for (int sample_x = area.position.x; sample_x < area.get_end().x; ++sample_x) {
						const Vector2i sample(sample_x, sample_z);
						if (!_has_component_at_sample(sample) || _height_region_sample_weight(sample) <= 0.0 ||
								_landscape_editor_stamp_weight(Vector2(sample), center, radius, falloff) <= 0.0) {
							continue;
						}
						const int index = (sample_z - origin.y) * VERTEX_BLOCK_SIZE + sample_x - origin.x;
						const uint8_t value = p_hide ? 255 : 0;
						if (storage[index] != value) {
							if (!destination) {
								destination = storage.ptrw();
							}
							destination[index] = value;
						}
					}
				}
				if (destination) {
					changed = true;
					if (!p_hide && storage.count(0) == VERTEX_BLOCK_VALUES) {
						authored.erase(block);
					} else {
						authored[block] = storage;
					}
				}
			}
		}
	}
	if (changed) {
		if (id == 0) {
			visibility_base_vertices = authored;
		} else if (authored.is_empty()) {
			visibility_edit_vertices.erase(id);
		} else {
			visibility_edit_vertices[id] = authored;
		}
		_visibility_authoring_changed();
	}
	const Array layers = height_edit_layers.get_layers();
	const int64_t base_id = layers.is_empty() ? 0 : int64_t(Dictionary(layers[0])[SNAME("id")]);
	if (!p_hide && id == base_id && !height_visibility.is_empty()) {
		_apply_height_visibility_disks(p_points, p_radius, false, true, p_falloff);
	}
#endif
}
