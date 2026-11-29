#include "crimson_terrain_height_layers.h"

#include "core/math/math_funcs.h"

namespace {
constexpr float HEIGHT_UNITS_PER_METRE = 128.0f;
constexpr float HEIGHT_BIAS = 32768.0f;
constexpr float HEIGHT_MAX = 65535.0f;
constexpr float MIN_HEIGHT = -HEIGHT_BIAS / HEIGHT_UNITS_PER_METRE;
constexpr float MAX_HEIGHT = (HEIGHT_MAX - HEIGHT_BIAS) / HEIGHT_UNITS_PER_METRE;

float pack_height(float p_height) {
	return (Math::round(CLAMP(p_height * HEIGHT_UNITS_PER_METRE + HEIGHT_BIAS, 0.0f, HEIGHT_MAX)) - HEIGHT_BIAS) / HEIGHT_UNITS_PER_METRE;
}

float merge_packed_height(float p_height) {
	const float input = CLAMP(p_height * HEIGHT_UNITS_PER_METRE + HEIGHT_BIAS, 0.0f, HEIGHT_MAX);
	const int lower = int(input);
	const float fraction = input - lower;
	const int rounded = lower + int(fraction > 0.5f || (fraction == 0.5f && (lower & 1)));
	return (rounded - HEIGHT_BIAS) / HEIGHT_UNITS_PER_METRE;
}

float merge_height(float p_below, float p_source, float p_alpha, int32_t p_pixel_blend, CrimsonTerrainHeightLayers::BlendMode p_blend) {
	if (p_blend == CrimsonTerrainHeightLayers::ADDITIVE) {
		if (p_source == 0.0f || p_alpha == 0.0f) {
			return p_below;
		}
		if (p_below == 0.0f && p_alpha == 1.0f) {
			return p_source;
		}
	}
	const float below_packed = merge_packed_height(p_below);
	const float source_packed = merge_packed_height(p_source);
	if (p_blend == CrimsonTerrainHeightLayers::ADDITIVE) {
		// The authored floating-point offsets can predate this stack.
		// Preserve that precision and range for imported terrain elevations.
		if (p_below < MIN_HEIGHT || p_below > MAX_HEIGHT || p_source < MIN_HEIGHT || p_source > MAX_HEIGHT) {
			return p_below + p_alpha * p_source;
		}
		const float packed_blend = below_packed + p_alpha * source_packed;
		const float packed_result = merge_packed_height(packed_blend);
		if (packed_blend < MIN_HEIGHT || packed_blend > MAX_HEIGHT) {
			return packed_result;
		}
		return packed_result + (p_below - below_packed) + (p_source - source_packed) * p_alpha;
	}

	const int flags = p_pixel_blend & 3;
	const float alpha = float(p_pixel_blend >> 2) / 16383.0f;
	if (p_blend == CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND) {
		const float target = p_alpha * source_packed + alpha * below_packed;
		return (((flags & 1) && target < below_packed) || ((flags & 2) && target > below_packed)) ? merge_packed_height(target) : p_below;
	}
	const float weight = alpha * p_alpha;
	switch (flags) {
		case 0: return merge_packed_height(below_packed + source_packed * weight);
		case 1: return merge_packed_height(Math::lerp(below_packed, MIN(below_packed, source_packed), weight));
		case 2: return merge_packed_height(Math::lerp(below_packed, MAX(below_packed, source_packed), weight));
		default: return merge_packed_height(Math::lerp(below_packed, source_packed, weight));
	}
}

bool has_finite_heights(const PackedFloat32Array &p_heights) {
	for (const float height : p_heights) {
		if (!Math::is_finite(height)) {
			return false;
		}
	}
	return true;
}
} // namespace

int CrimsonTerrainHeightLayers::_find(int64_t p_id) const {
	for (int i = 0; i < layers.size(); ++i) {
		if (layers[i].id == p_id) {
			return i;
		}
	}
	return -1;
}

Rect2i CrimsonTerrainHeightLayers::_block_bounds(Vector2i p_block) const {
	if (p_block.x < 0 || p_block.y < 0 || p_block.x > (sample_size.x - 1) / BLOCK_SIZE || p_block.y > (sample_size.y - 1) / BLOCK_SIZE) {
		return Rect2i();
	}
	return Rect2i(p_block * BLOCK_SIZE, Vector2i(BLOCK_SIZE, BLOCK_SIZE)).intersection(Rect2i(Vector2i(), sample_size));
}

bool CrimsonTerrainHeightLayers::_contains(Rect2i p_rect) const {
	return p_rect.has_area() && p_rect.position.x >= 0 && p_rect.position.y >= 0 &&
			p_rect.position.x <= sample_size.x - p_rect.size.x && p_rect.position.y <= sample_size.y - p_rect.size.y;
}

bool CrimsonTerrainHeightLayers::initialize(Vector2i p_sample_size, const PackedFloat32Array &p_imported) {
	const int64_t area = int64_t(p_sample_size.x) * p_sample_size.y;
	if (p_sample_size.x <= 0 || p_sample_size.y <= 0 || area > INT32_MAX || p_imported.size() != area || !has_finite_heights(p_imported)) {
		return false;
	}
	sample_size = p_sample_size;
	layers.clear();
	next_id = 1;
	selected_id = add_layer("Layer");
	layers.write[0].imported = p_imported;
	return true;
}

int64_t CrimsonTerrainHeightLayers::add_layer(const String &p_name, BlendMode p_mode) {
	if (sample_size.x <= 0 || next_id == INT64_MAX || p_mode < ADDITIVE || p_mode > LEGACY_ALPHA_BLEND ||
			(p_mode == LEGACY_ALPHA_BLEND && get_layer_by_blend(p_mode) != 0)) {
		return 0;
	}
	const String desired = p_name.strip_edges();
	String candidate = desired.is_empty() ? String("Layer") : desired;
	const String stem = candidate;
	for (int suffix = 1; ; ++suffix) {
		bool duplicate = false;
		for (const Layer &layer : layers) {
			duplicate |= layer.name.nocasecmp_to(candidate) == 0;
		}
		if (!duplicate) {
			break;
		}
		candidate = stem + " " + itos(suffix);
	}
	Layer layer;
	layer.id = next_id++;
	layer.name = candidate;
	layer.blend = p_mode;
	layers.push_back(layer);
	return layer.id;
}

bool CrimsonTerrainHeightLayers::remove_layer(int64_t p_id) {
	const int index = _find(p_id);
	if (index < 0 || layers.size() == 1 || layers[index].locked) {
		return false;
	}
	layers.remove_at(index);
	if (selected_id == p_id) {
		selected_id = layers[MIN(index, int(layers.size()) - 1)].id;
	}
	return true;
}

bool CrimsonTerrainHeightLayers::move_layer(int64_t p_id, int p_destination) {
	const int index = _find(p_id);
	if (index < 0 || p_destination < 0 || p_destination >= layers.size() || index == p_destination) {
		return false;
	}
	const Layer layer = layers[index];
	layers.remove_at(index);
	layers.insert(p_destination, layer);
	return true;
}

bool CrimsonTerrainHeightLayers::select_layer(int64_t p_id) {
	if (_find(p_id) < 0) {
		return false;
	}
	selected_id = p_id;
	return true;
}

bool CrimsonTerrainHeightLayers::set_layer_name(int64_t p_id, const String &p_name) {
	const int index = _find(p_id);
	const String name = p_name.strip_edges();
	if (index < 0 || layers[index].locked || name.is_empty()) {
		return false;
	}
	for (const Layer &layer : layers) {
		if (layer.id != p_id && layer.name.nocasecmp_to(name) == 0) {
			return false;
		}
	}
	layers.write[index].name = name;
	return true;
}

bool CrimsonTerrainHeightLayers::set_layer_alpha(int64_t p_id, float p_alpha) {
	const int index = _find(p_id);
	if (index < 0 || layers[index].locked || layers[index].blend == LEGACY_ALPHA_BLEND || !Math::is_finite(p_alpha)) {
		return false;
	}
	layers.write[index].alpha = CLAMP(p_alpha, -1.0f, 1.0f);
	return true;
}

bool CrimsonTerrainHeightLayers::set_layer_visible(int64_t p_id, bool p_visible) {
	const int index = _find(p_id);
	if (index < 0) {
		return false;
	}
	layers.write[index].visible = p_visible;
	return true;
}

bool CrimsonTerrainHeightLayers::set_layer_locked(int64_t p_id, bool p_locked) {
	const int index = _find(p_id);
	if (index < 0) {
		return false;
	}
	layers.write[index].locked = p_locked;
	return true;
}

bool CrimsonTerrainHeightLayers::is_editable(int64_t p_id) const {
	const int index = _find(p_id);
	return index >= 0 && layers[index].visible && !layers[index].locked && layers[index].blend == ADDITIVE;
}

int64_t CrimsonTerrainHeightLayers::get_layer_by_blend(BlendMode p_mode) const {
	for (const Layer &layer : layers) {
		if (layer.blend == p_mode) {
			return layer.id;
		}
	}
	return 0;
}

Array CrimsonTerrainHeightLayers::get_layers() const {
	Array result;
	for (const Layer &layer : layers) {
		Dictionary properties;
		properties["id"] = layer.id;
		properties["name"] = layer.name;
		properties["visible"] = layer.visible;
		properties["locked"] = layer.locked;
		properties["alpha"] = layer.alpha;
		properties["blend"] = int(layer.blend);
		result.push_back(properties);
	}
	return result;
}

PackedFloat32Array CrimsonTerrainHeightLayers::_read(Rect2i p_rect, int p_layer_index, bool p_compose) const {
	PackedFloat32Array result;
	if (!_contains(p_rect) || result.resize(int64_t(p_rect.size.x) * p_rect.size.y) != OK) {
		return result;
	}
	result.fill(0.0f);
	float *out = result.ptrw();
	const Vector2i first_block = p_rect.position / BLOCK_SIZE;
	const Vector2i last_block = (p_rect.get_end() - Vector2i(1, 1)) / BLOCK_SIZE;
	for (int layer_index = p_compose ? 0 : p_layer_index; layer_index <= p_layer_index; ++layer_index) {
		const Layer &layer = layers[layer_index];
		if (p_compose && (!layer.visible || (layer.alpha == 0.0f && layer.blend != LEGACY_ALPHA_BLEND))) {
			continue;
		}
		for (int by = first_block.y; by <= last_block.y; ++by) {
			for (int bx = first_block.x; bx <= last_block.x; ++bx) {
				const Vector2i key(bx, by);
				const Block *block = layer.blocks.getptr(key);
				if (!block && layer.imported.is_empty()) {
					continue;
				}
				const Rect2i bounds = _block_bounds(key);
				const Rect2i write = p_rect.intersection(bounds);
				const Vector2i end = write.get_end();
				for (int y = write.position.y; y < end.y; ++y) {
					for (int x = write.position.x; x < end.x; ++x) {
						const int to = (y - p_rect.position.y) * p_rect.size.x + x - p_rect.position.x;
						const int from = (y - bounds.position.y) * bounds.size.x + x - bounds.position.x;
						const float height = block ? block->heights[from] : layer.imported[y * sample_size.x + x];
						const int32_t alpha = block && !block->alpha_and_flags.is_empty() ? block->alpha_and_flags[from] : 0;
						out[to] = p_compose ? merge_height(out[to], height, layer.alpha, alpha, layer.blend) : height;
					}
				}
			}
		}
	}
	return result;
}

PackedFloat32Array CrimsonTerrainHeightLayers::read_layer(int64_t p_id, Rect2i p_rect) const {
	const int index = _find(p_id);
	return index < 0 ? PackedFloat32Array() : _read(p_rect, index, false);
}

PackedFloat32Array CrimsonTerrainHeightLayers::compose(Rect2i p_rect, int64_t p_through_layer) const {
	const int index = p_through_layer == 0 ? int(layers.size()) - 1 : _find(p_through_layer);
	return index < 0 ? PackedFloat32Array() : _read(p_rect, index, true);
}

PackedFloat32Array CrimsonTerrainHeightLayers::compose_below(Rect2i p_rect, int64_t p_id) const {
	const int index = _find(p_id);
	return index < 0 ? PackedFloat32Array() : _read(p_rect, index - 1, true);
}

bool CrimsonTerrainHeightLayers::write_layer(int64_t p_id, Rect2i p_rect, const PackedFloat32Array &p_heights, bool p_combined, bool p_topology) {
	const int index = _find(p_id);
	if (index < 0 || layers[index].blend != ADDITIVE ||
			(!p_topology && (!layers[index].visible || layers[index].locked)) ||
			!_contains(p_rect) || p_heights.size() != int64_t(p_rect.size.x) * p_rect.size.y || !has_finite_heights(p_heights)) {
		return false;
	}
	Layer &layer = layers.write[index];
	const PackedFloat32Array below = p_combined && index > 0 ? _read(p_rect, index - 1, true) : PackedFloat32Array();
	if (p_combined && index > 0 && below.size() != p_heights.size()) {
		return false;
	}
	const float alpha = layer.alpha != 0.0f ? layer.alpha : 1.0f;
	const Vector2i first_block = p_rect.position / BLOCK_SIZE;
	const Vector2i last_block = (p_rect.get_end() - Vector2i(1, 1)) / BLOCK_SIZE;
	HashMap<Vector2i, Block> updated;
	for (int by = first_block.y; by <= last_block.y; ++by) {
		for (int bx = first_block.x; bx <= last_block.x; ++bx) {
			const Vector2i key(bx, by);
			const Rect2i bounds = _block_bounds(key);
			const Block *existing = layer.blocks.getptr(key);
			Block block;
			if (existing) {
				block = *existing;
			} else {
				block.heights = read_layer(p_id, bounds);
				if (block.heights.size() != bounds.get_area()) {
					return false;
				}
			}
			const Rect2i write = p_rect.intersection(bounds);
			const Vector2i end = write.get_end();
			float *out = block.heights.ptrw();
			bool changed = false;
			for (int y = write.position.y; y < end.y; ++y) {
				for (int x = write.position.x; x < end.x; ++x) {
					const int to = (y - bounds.position.y) * bounds.size.x + x - bounds.position.x;
					const int from = (y - p_rect.position.y) * p_rect.size.x + x - p_rect.position.x;
					const float height = p_heights[from];
					const float lower_height = below.is_empty() ? 0.0f : below[from];
					if (!p_combined || merge_height(lower_height, out[to], layer.alpha, 0, ADDITIVE) != height) {
						const float value = p_combined ? pack_height((height - lower_height) / alpha) : height;
						changed |= value != out[to];
						out[to] = value;
					}
				}
			}
			if (changed) {
				updated.insert(key, block);
			}
		}
	}
	for (const KeyValue<Vector2i, Block> &entry : updated) {
		layer.blocks.insert(entry.key, entry.value);
	}
	return true;
}

bool CrimsonTerrainHeightLayers::restore_layer_block(int64_t p_id, Vector2i p_block, const PackedFloat32Array &p_heights) {
	const int index = _find(p_id);
	const Rect2i bounds = _block_bounds(p_block);
	if (index < 0 || layers[index].blend != ADDITIVE || !bounds.has_area() || p_heights.size() != bounds.get_area() || !has_finite_heights(p_heights)) {
		return false;
	}
	layers.write[index].blocks.insert(p_block, { p_heights, PackedInt32Array() });
	return true;
}

Error CrimsonTerrainHeightLayers::write_alpha_surface(int64_t p_id, const PackedFloat32Array &p_absolute_surface, bool &r_changed) {
	r_changed = false;
	const int index = _find(p_id);
	if (index < 0 || layers[index].blend != ALPHA_BLEND || layers[index].locked) {
		return ERR_UNAUTHORIZED;
	}
	if (p_absolute_surface.size() != int64_t(sample_size.x) * sample_size.y || !has_finite_heights(p_absolute_surface)) {
		return ERR_INVALID_PARAMETER;
	}
	HashMap<Vector2i, Block> blocks;
	const Vector2i last = (sample_size - Vector2i(1, 1)) / BLOCK_SIZE;
	const Layer &previous_layer = layers[index];
	r_changed = previous_layer.blocks.size() != (last.x + 1) * (last.y + 1);
	for (int by = 0; by <= last.y; ++by) {
		for (int bx = 0; bx <= last.x; ++bx) {
			const Vector2i key(bx, by);
			const Rect2i bounds = _block_bounds(key);
			Block block;
			if (block.heights.resize(bounds.get_area()) != OK || block.alpha_and_flags.resize(bounds.get_area()) != OK) {
				return ERR_OUT_OF_MEMORY;
			}
			float *out = block.heights.ptrw();
			for (int y = 0; y < bounds.size.y; ++y) {
				const float *row = p_absolute_surface.ptr() + (bounds.position.y + y) * sample_size.x + bounds.position.x;
				for (int x = 0; x < bounds.size.x; ++x) {
					*out++ = row[x];
				}
			}
			block.alpha_and_flags.fill(65535);
			const Block *previous = previous_layer.blocks.getptr(key);
			r_changed |= !previous || previous->heights != block.heights || previous->alpha_and_flags != block.alpha_and_flags;
			blocks.insert(key, block);
		}
	}
	if (r_changed) {
		layers.write[index].blocks = std::move(blocks);
	}
	return OK;
}

Error CrimsonTerrainHeightLayers::replace_legacy_alpha_blocks(int64_t p_id, const Dictionary &p_blocks, bool &r_changed) {
	r_changed = false;
	const int index = _find(p_id);
	if (index < 0 || layers[index].blend != LEGACY_ALPHA_BLEND || layers[index].locked) {
		return ERR_UNAUTHORIZED;
	}
	const Layer &previous_layer = layers[index];
	HashMap<Vector2i, Block> blocks;
	bool changed = previous_layer.blocks.size() != p_blocks.size();
	for (const KeyValue<Variant, Variant> &entry : p_blocks) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::DICTIONARY) {
			return ERR_INVALID_DATA;
		}
		const Vector2i key = entry.key;
		const Rect2i bounds = _block_bounds(key);
		const Dictionary data = entry.value;
		Block block;
		block.heights = data.get("heights", PackedFloat32Array());
		block.alpha_and_flags = data.get("alpha_and_flags", PackedInt32Array());
		if (!bounds.has_area() || block.heights.size() != bounds.get_area() || block.alpha_and_flags.size() != bounds.get_area() || !has_finite_heights(block.heights)) {
			return ERR_INVALID_DATA;
		}
		for (const int32_t alpha : block.alpha_and_flags) {
			if (alpha < 0 || alpha > 65535) {
				return ERR_INVALID_DATA;
			}
		}
		const Block *previous = previous_layer.blocks.getptr(key);
		changed |= !previous || previous->heights != block.heights || previous->alpha_and_flags != block.alpha_and_flags;
		blocks.insert(key, block);
	}
	if (changed) {
		layers.write[index].blocks = std::move(blocks);
		r_changed = true;
	}
	return OK;
}

Error CrimsonTerrainHeightLayers::remap(Vector2i p_size, const std::function<PackedFloat32Array(const PackedFloat32Array &)> &p_heights, const std::function<Vector2i(Vector2i)> &p_alpha_sample) {
	const int64_t area = int64_t(p_size.x) * p_size.y;
	if (!is_enabled() || p_size.x <= 0 || p_size.y <= 0 || area > INT32_MAX) {
		return ERR_INVALID_PARAMETER;
	}
	const Rect2i old_grid(Vector2i(), sample_size);
	CrimsonTerrainHeightLayers candidate = *this;
	candidate.sample_size = p_size;
	const Vector2i last = (p_size - Vector2i(1, 1)) / BLOCK_SIZE;
	for (int i = 0; i < layers.size(); ++i) {
		const Layer &source_layer = layers[i];
		Layer &target_layer = candidate.layers.write[i];
		if (source_layer.blocks.is_empty() && source_layer.imported.is_empty()) {
			continue;
		}
		const PackedFloat32Array source = read_layer(source_layer.id, old_grid);
		if (source.size() != old_grid.get_area()) {
			return ERR_OUT_OF_MEMORY;
		}
		const PackedFloat32Array transformed = p_heights(source);
		if (transformed.size() != area || !has_finite_heights(transformed)) {
			return ERR_CANT_CREATE;
		}
		target_layer.blocks.clear();
		if (!source_layer.imported.is_empty()) {
			target_layer.imported = transformed;
			continue;
		}
		const bool masked = source_layer.blend != ADDITIVE;
		for (int by = 0; by <= last.y; ++by) {
			for (int bx = 0; bx <= last.x; ++bx) {
				const Vector2i key(bx, by);
				const Rect2i bounds = candidate._block_bounds(key);
				Block block;
				if (block.heights.resize(bounds.get_area()) != OK || (masked && block.alpha_and_flags.resize(bounds.get_area()) != OK)) {
					return ERR_OUT_OF_MEMORY;
				}
				float *values = block.heights.ptrw();
				int32_t *flags = masked ? block.alpha_and_flags.ptrw() : nullptr;
				bool used = false;
				for (int y = 0; y < bounds.size.y; ++y) {
					for (int x = 0; x < bounds.size.x; ++x) {
						const Vector2i at = bounds.position + Vector2i(x, y);
						const float height = transformed[at.y * p_size.x + at.x];
						*values++ = height;
						used |= height != 0.0f;
						if (flags) {
							int32_t packed = 0;
							const Vector2i previous = p_alpha_sample(at);
							if (old_grid.has_point(previous)) {
								const Vector2i previous_key = previous / BLOCK_SIZE;
								const Block *previous_block = source_layer.blocks.getptr(previous_key);
								if (previous_block) {
									const Rect2i previous_bounds = _block_bounds(previous_key);
									const Vector2i pixel = previous - previous_bounds.position;
									packed = previous_block->alpha_and_flags[pixel.y * previous_bounds.size.x + pixel.x];
								}
							}
							*flags++ = packed;
							used |= packed != 0;
						}
					}
				}
				if (used) {
					target_layer.blocks.insert(key, block);
				}
			}
		}
	}
	*this = std::move(candidate);
	return OK;
}

Dictionary CrimsonTerrainHeightLayers::serialize() const {
	Dictionary state;
	if (!is_enabled()) {
		return state;
	}
	Array records = get_layers();
	for (int i = 0; i < layers.size(); ++i) {
		Dictionary record = records[i];
		const Layer &layer = layers[i];
		record["imported"] = layer.imported;
		Dictionary patches;
		for (const KeyValue<Vector2i, Block> &entry : layer.blocks) {
			Dictionary patch;
			patch["heights"] = entry.value.heights;
			patch["alpha_and_flags"] = entry.value.alpha_and_flags;
			patches[entry.key] = patch;
		}
		record["blocks"] = patches;
	}
	state["version"] = 1;
	state["sample_size"] = sample_size;
	state["selected"] = selected_id;
	state["next_id"] = next_id;
	state["layers"] = records;
	return state;
}

bool CrimsonTerrainHeightLayers::deserialize(const Dictionary &p_state, Vector2i p_expected_size) {
	if (int(p_state.get("version", 0)) != 1 || Vector2i(p_state.get("sample_size", Vector2i())) != p_expected_size ||
			p_expected_size.x <= 0 || p_expected_size.y <= 0 || int64_t(p_expected_size.x) * p_expected_size.y > INT32_MAX ||
			p_state.get("layers", Variant()).get_type() != Variant::ARRAY) {
		return false;
	}
	CrimsonTerrainHeightLayers candidate;
	candidate.sample_size = p_expected_size;
	const Array records = p_state["layers"];
	for (const Variant &stored : records) {
		if (stored.get_type() != Variant::DICTIONARY) {
			return false;
		}
		const Dictionary record = stored;
		const int64_t id = record.get("id", int64_t(0));
		const int mode = record.get("blend", -1);
		const float alpha = record.get("alpha", 0.0f);
		if (id <= 0 || id == INT64_MAX || candidate._find(id) >= 0 || mode < ADDITIVE || mode > LEGACY_ALPHA_BLEND ||
				!Math::is_finite(alpha) || alpha < -1.0f || alpha > 1.0f) {
			return false;
		}
		Layer layer;
		layer.id = id;
		layer.name = record.get("name", String());
		layer.alpha = alpha;
		layer.visible = record.get("visible", true);
		layer.locked = record.get("locked", false);
		layer.blend = BlendMode(mode);
		layer.imported = record.get("imported", PackedFloat32Array());
		if (layer.name.is_empty() || (!layer.imported.is_empty() &&
				(mode != ADDITIVE || layer.imported.size() != int64_t(p_expected_size.x) * p_expected_size.y || !has_finite_heights(layer.imported)))) {
			return false;
		}
		const Dictionary patches = record.get("blocks", Dictionary());
		for (const KeyValue<Variant, Variant> &entry : patches) {
			if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::DICTIONARY) {
				return false;
			}
			const Vector2i key = entry.key;
			const Rect2i bounds = candidate._block_bounds(key);
			const Dictionary patch = entry.value;
			Block block;
			block.heights = patch.get("heights", PackedFloat32Array());
			block.alpha_and_flags = patch.get("alpha_and_flags", PackedInt32Array());
			if (!bounds.has_area() || block.heights.size() != bounds.get_area() || !has_finite_heights(block.heights) ||
					(mode == ADDITIVE ? !block.alpha_and_flags.is_empty() : block.alpha_and_flags.size() != block.heights.size())) {
				return false;
			}
			for (const int32_t packed : block.alpha_and_flags) {
				if (packed < 0 || packed > 65535) {
					return false;
				}
			}
			layer.blocks.insert(key, block);
		}
		candidate.layers.push_back(layer);
		candidate.next_id = MAX(candidate.next_id, id + 1);
	}
	candidate.selected_id = p_state.get("selected", int64_t(0));
	candidate.next_id = MAX(candidate.next_id, int64_t(p_state.get("next_id", int64_t(1))));
	if (candidate._find(candidate.selected_id) < 0) {
		return false;
	}
	*this = candidate;
	return true;
}
