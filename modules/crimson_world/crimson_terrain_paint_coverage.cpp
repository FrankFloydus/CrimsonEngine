/**************************************************************************/
/*  crimson_terrain_paint_coverage.cpp                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "crimson_terrain.h"
#include "crimson_terrain_paint_projection.h"
#include "crimson_terrain_region_source.h"
#include "crimson_landscape_brush_settings.h"
#include "crimson_terrain_ground_material.h"
#include "streaming_world.h"

#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "core/templates/hash_map.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace {
constexpr int COARSE_BLOCK_SIDE = Terrain::SEGMENTS_PER_CELL;
constexpr int FINE_BLOCK_SIDE = 64;
constexpr int FINE_STEP = Terrain::PAINT_SEGMENTS_PER_CELL / Terrain::SEGMENTS_PER_CELL;
constexpr int MASK_SIDE = Terrain::PAINT_SEGMENTS_PER_CELL + 3;
constexpr int PAINT_CHANNELS = Terrain::PAINT_LAYER_COUNT - 1;
constexpr int MAX_WEIGHT = 255;

// Read only the saved mesh property. Never instantiate a gameplay scene while baking.
Ref<Image> saved_cell_mask(const String &p_path, int p_side) {
	if (!FileAccess::exists(p_path)) {
		return Ref<Image>();
	}
	const Ref<PackedScene> scene = ResourceLoader::load(p_path, "PackedScene", ResourceFormatLoader::CACHE_MODE_IGNORE);
	if (scene.is_null()) {
		return Ref<Image>();
	}
	const Ref<SceneState> state = scene->get_state();
	for (int node = 0; node < state->get_node_count(); ++node) {
		if (state->get_node_name(node) != SNAME("Terrain")) {
			continue;
		}
		for (int index = 0; index < state->get_node_property_count(node); ++index) {
			if (state->get_node_property_name(node, index) == SNAME("mesh")) {
				const Ref<Mesh> mesh = state->get_node_property_value(node, index);
				if (mesh.is_valid() && mesh->has_meta(SNAME("terrain_fine_paint_mask"))) {
					const Ref<Image> mask = mesh->get_meta(SNAME("terrain_fine_paint_mask"));
					if (mask.is_valid() && mask->get_format() == Image::FORMAT_RGB8 && mask->get_size() == Vector2i(p_side, p_side)) {
						return mask;
					}
				}
			}
		}
	}
	return Ref<Image>();
}

struct PaintSample {
	uint8_t weights[PAINT_CHANNELS] = {};
};

static_assert(sizeof(PaintSample) == PAINT_CHANNELS);
static_assert(Terrain::PAINT_SEGMENTS_PER_CELL % FINE_BLOCK_SIDE == 0);
static_assert(Terrain::PAINT_SEGMENTS_PER_CELL % Terrain::SEGMENTS_PER_CELL == 0);

int paint_offset(Vector2i p_in_block, int p_side) {
	return (p_in_block.y * p_side + p_in_block.x) * PAINT_CHANNELS;
}

int block_bytes(int p_side) {
	return p_side * p_side * PAINT_CHANNELS;
}

PackedByteArray get_block(const Dictionary &p_blocks, Vector2i p_block) {
	const Variant *value = p_blocks.getptr(p_block);
	if (value) {
		return *value;
	}
	return PackedByteArray();
}

PaintSample read_sample(const Dictionary &p_blocks, Vector2i p_sample, int p_side) {
	PaintSample sample;
	const PackedByteArray bytes = get_block(p_blocks, p_sample / p_side);
	if (bytes.size() == block_bytes(p_side)) {
		std::memcpy(sample.weights, bytes.ptr() + paint_offset(p_sample % p_side, p_side), PAINT_CHANNELS);
	}
	return sample;
}

// Match the diagonal used by the two triangles of each original height-grid quad.
PaintSample legacy_sample(const Dictionary &p_legacy, Vector2i p_coord, Vector2i p_coarse_limit) {
	if (p_legacy.is_empty()) {
		return PaintSample();
	}
	const Vector2i start = p_coord / FINE_STEP;
	const Vector2i part = p_coord % FINE_STEP;
	if (part == Vector2i()) {
		return read_sample(p_legacy, start, COARSE_BLOCK_SIDE);
	}
	const bool lower = part.x + part.y > FINE_STEP;
	const PaintSample corner = read_sample(p_legacy, (start + Vector2i(lower, lower)).min(p_coarse_limit), COARSE_BLOCK_SIDE);
	const PaintSample east = read_sample(p_legacy, (start + Vector2i(1, 0)).min(p_coarse_limit), COARSE_BLOCK_SIDE);
	const PaintSample south = read_sample(p_legacy, (start + Vector2i(0, 1)).min(p_coarse_limit), COARSE_BLOCK_SIDE);
	const int east_weight = lower ? FINE_STEP - part.y : part.x;
	const int south_weight = lower ? FINE_STEP - part.x : part.y;
	const int corner_weight = FINE_STEP - east_weight - south_weight;
	PaintSample sample;
	int sum = 0;
	int previous = 0;
	for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
		sum += corner.weights[channel] * corner_weight + east.weights[channel] * east_weight + south.weights[channel] * south_weight;
		const int rounded = (sum + FINE_STEP / 2) / FINE_STEP;
		sample.weights[channel] = rounded - previous;
		previous = rounded;
	}
	return sample;
}

PaintSample fine_sample(const Dictionary &p_fine, const Dictionary &p_legacy, Vector2i p_coord, Vector2i p_coarse_limit) {
	const PackedByteArray bytes = get_block(p_fine, p_coord / FINE_BLOCK_SIDE);
	if (bytes.size() != block_bytes(FINE_BLOCK_SIDE)) {
		return legacy_sample(p_legacy, p_coord, p_coarse_limit);
	}
	PaintSample sample;
	std::memcpy(sample.weights, bytes.ptr() + paint_offset(p_coord % FINE_BLOCK_SIDE, FINE_BLOCK_SIDE), PAINT_CHANNELS);
	return sample;
}

bool has_fine_paint_coverage(const Dictionary &p_fine, Vector2i p_mask_origin, Vector2i p_fine_limit) {
	if (p_fine.is_empty()) {
		return false;
	}
	const Vector2i first = p_mask_origin.max(Vector2i()) / FINE_BLOCK_SIDE;
	const Vector2i last = (p_mask_origin + Vector2i(MASK_SIDE - 1, MASK_SIDE - 1)).min(p_fine_limit) / FINE_BLOCK_SIDE;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			if (p_fine.has(Vector2i(x, z))) {
				return true;
			}
		}
	}
	return false;
}

real_t layer_weight(const PaintSample &p_sample, int p_layer) {
	if (p_layer > 0) {
		return real_t(p_sample.weights[p_layer - 1]) / MAX_WEIGHT;
	}
	int base = MAX_WEIGHT;
	for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
		base -= p_sample.weights[channel];
	}
	return real_t(base) / MAX_WEIGHT;
}

bool nonzero_paint(const PackedByteArray &p_bytes) {
	return std::any_of(p_bytes.begin(), p_bytes.end(), [](uint8_t p_weight) { return p_weight != 0; });
}

bool validate_paint_blocks(const Dictionary &p_blocks, Vector2i p_limit, int p_side, bool p_keep_empty, Dictionary &r_result, const Dictionary *p_validated = nullptr) {
	for (const KeyValue<Variant, Variant> &entry : p_blocks) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_BYTE_ARRAY) {
			return false;
		}
		const Vector2i block = entry.key;
		const PackedByteArray bytes = entry.value;
		if (block.x < 0 || block.y < 0 || block.x > p_limit.x / p_side || block.y > p_limit.y / p_side || bytes.size() != block_bytes(p_side)) {
			return false;
		}
		if (p_validated && get_block(*p_validated, block).ptr() == bytes.ptr()) {
			r_result[entry.key] = entry.value;
			continue;
		}
		const Vector2i max_local = p_limit - block * p_side;
		const uint8_t *sample = bytes.ptr();
		bool has_paint = false;
		for (int y = 0; y < p_side; ++y) {
			for (int x = 0; x < p_side; ++x, sample += PAINT_CHANNELS) {
				const int overlay = int(sample[0]) + sample[1] + sample[2];
				if (overlay > MAX_WEIGHT || (overlay > 0 && (x > max_local.x || y > max_local.y))) {
					return false;
				}
				has_paint |= overlay > 0;
			}
		}
		if (has_paint || p_keep_empty) {
			r_result[entry.key] = entry.value;
		}
	}
	return true;
}

Dictionary clip_paint_blocks(const Dictionary &p_blocks, Vector2i p_limit, int p_side, bool p_keep_empty) {
	const Rect2i bounds(Vector2i(), p_limit + Vector2i(1, 1));
	const Vector2i block_size(p_side, p_side);
	Dictionary clipped;
	for (const KeyValue<Variant, Variant> &entry : p_blocks) {
		const Vector2i block = entry.key;
		const Rect2i region(block * p_side, block_size);
		const Rect2i keep = bounds.intersection(region);
		if (!keep.has_area()) {
			continue;
		}
		if (keep == region) {
			clipped[entry.key] = entry.value;
			continue;
		}
		PackedByteArray bytes = entry.value;
		uint8_t *block_data = bytes.ptrw();
		for (int y = 0; y < p_side; ++y) {
			const int keep_width = y < keep.size.y ? keep.size.x : 0;
			std::memset(block_data + paint_offset(Vector2i(keep_width, y), p_side), 0, (p_side - keep_width) * PAINT_CHANNELS);
		}
		if (p_keep_empty || nonzero_paint(bytes)) {
			clipped[entry.key] = bytes;
		}
	}
	return clipped;
}

bool blend_paint_sample(uint8_t *r_sample, int p_layer, real_t p_amount, int p_target, bool p_inverted, bool p_use_target_value) {
	int weights[Terrain::PAINT_LAYER_COUNT] = {
		MAX_WEIGHT - int(r_sample[0]) - r_sample[1] - r_sample[2],
		r_sample[0],
		r_sample[1],
		r_sample[2],
	};
	const int current = weights[p_layer];
	int next = current;
	if (p_inverted) {
		next = MAX(0, current - int(Math::round(p_amount)));
	} else if (p_use_target_value) {
		next = int(CLAMP(Math::lerp(real_t(current), real_t(p_target), p_amount), real_t(0), real_t(MAX_WEIGHT)));
	} else {
		next += MAX(0, MIN(p_target - current, int(Math::round(p_amount))));
	}
	if (next == current) {
		return false;
	}
	const int remaining = MAX_WEIGHT - current;
	const int next_remaining = MAX_WEIGHT - next;
	if (remaining == 0) {
		// An emptied overlay reveals the automatic base when there is no other layer to normalize.
		if (p_layer == 0) {
			return false;
		}
		r_sample[p_layer - 1] = next;
		return true;
	}
	int unscaled_total = 0;
	int scaled_total = 0;
	// Round cumulative weights to keep exactly 255 units after quantization.
	for (int layer = 0; layer < Terrain::PAINT_LAYER_COUNT; ++layer) {
		if (layer == p_layer) {
			weights[layer] = next;
			continue;
		}
		unscaled_total += weights[layer];
		const int next_total = (unscaled_total * next_remaining + remaining / 2) / remaining;
		weights[layer] = next_total - scaled_total;
		scaled_total = next_total;
	}
	for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
		r_sample[channel] = weights[channel + 1];
	}
	return true;
}

PaintSample round_paint_weights(const real_t p_values[PAINT_CHANNELS]) {
	PaintSample sample;
	real_t total = 0.0;
	int previous = 0;
	for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
		total += p_values[channel];
		const int next = CLAMP(int(Math::round(total)), previous, MAX_WEIGHT);
		sample.weights[channel] = next - previous;
		previous = next;
	}
	return sample;
}

PackedByteArray make_fine_paint_block(const Dictionary &p_legacy, Vector2i p_start, Vector2i p_end, Vector2i p_coarse_limit) {
	PackedByteArray bytes;
	ERR_FAIL_COND_V(bytes.resize_initialized(block_bytes(FINE_BLOCK_SIDE)) != OK, PackedByteArray());
	if (!p_legacy.is_empty()) {
		uint8_t *pixels = bytes.ptrw();
		for (int y = p_start.y; y <= p_end.y; ++y) {
			for (int x = p_start.x; x <= p_end.x; ++x) {
				const Vector2i point(x, y);
				const PaintSample sample = legacy_sample(p_legacy, point, p_coarse_limit);
				std::memcpy(pixels + paint_offset(point - p_start, FINE_BLOCK_SIDE), sample.weights, PAINT_CHANNELS);
			}
		}
	}
	return bytes;
}

template <typename PaintOperation>
Rect2i edit_paint_area(Dictionary &r_fine, const Dictionary &p_legacy, const Rect2i &p_area, Vector2i p_coarse_limit, const PaintOperation &p_evaluate) {
	const Vector2i limit = p_coarse_limit * FINE_STEP;
	const Vector2i first = p_area.position;
	const Vector2i last = p_area.get_end() - Vector2i(1, 1);
	const Vector2i first_block = first / FINE_BLOCK_SIDE;
	const Vector2i last_block = last / FINE_BLOCK_SIDE;
	Vector2i changed_first = limit;
	Vector2i changed_last(-1, -1);
	for (int by = first_block.y; by <= last_block.y; ++by) {
		for (int bx = first_block.x; bx <= last_block.x; ++bx) {
			const Vector2i block(bx, by);
			const Vector2i start = block * FINE_BLOCK_SIDE;
			const Vector2i end = (start + Vector2i(FINE_BLOCK_SIDE - 1, FINE_BLOCK_SIDE - 1)).min(limit);
			const Vector2i from = first.max(start);
			const Vector2i to = last.min(end);
			PackedByteArray bytes = get_block(r_fine, block);
			uint8_t *destination = nullptr;
			for (int y = from.y; y <= to.y; ++y) {
				for (int x = from.x; x <= to.x; ++x) {
					const Vector2i point(x, y);
					const int offset = paint_offset(point - start, FINE_BLOCK_SIDE);
					PaintSample original;
					if (bytes.is_empty()) {
						original = legacy_sample(p_legacy, point, p_coarse_limit);
					} else {
						std::memcpy(original.weights, bytes.ptr() + offset, PAINT_CHANNELS);
					}
					const PaintSample next = p_evaluate(point, original);
					if (std::memcmp(next.weights, original.weights, PAINT_CHANNELS) == 0) {
						continue;
					}
					if (!destination) {
						if (bytes.is_empty()) {
							bytes = make_fine_paint_block(p_legacy, start, end, p_coarse_limit);
							ERR_CONTINUE(bytes.is_empty());
						}
						destination = bytes.ptrw();
					}
					std::memcpy(destination + offset, next.weights, PAINT_CHANNELS);
					changed_first = changed_first.min(point);
					changed_last = changed_last.max(point);
				}
			}
			if (destination) {
				if (!p_legacy.is_empty() || nonzero_paint(bytes)) {
					r_fine[block] = bytes;
				} else {
					r_fine.erase(block);
				}
			}
		}
	}
	return changed_last.x < 0 ? Rect2i() : Rect2i(changed_first, changed_last - changed_first + Vector2i(1, 1));
}
} // namespace

Dictionary Terrain::get_paint_weights() const {
	// Packed blocks are copy-on-write, so an undo snapshot shares untouched blocks.
	const Dictionary targets = _get_paint_target_state();
	if (fine_paint_weights.is_empty() && targets.is_empty()) {
		return paint_weights.duplicate();
	}
	Dictionary state;
	state[SNAME("coarse")] = paint_weights.duplicate();
	state[SNAME("fine")] = fine_paint_weights.duplicate();
	state[SNAME("legacy")] = legacy_paint_weights.duplicate();
	if (!targets.is_empty()) {
		state[SNAME("target_state")] = targets;
	}
	return state;
}

Dictionary Terrain::build_region_paint(int p_layer, const TypedArray<Dictionary> &p_rules) const {
	ERR_FAIL_COND_V(!_has_height_data() || p_layer < 1 || p_layer >= PAINT_LAYER_COUNT, Dictionary());
	struct RegionPaintRule {
		Vector2 height;
		Vector2 slope_gradient_squared;
		int opacity;
	};
	const auto gradient_squared = [](real_t p_angle) -> real_t {
		if (p_angle >= 90.0) {
			return std::numeric_limits<real_t>::infinity();
		}
		const real_t gradient = Math::tan(Math::deg_to_rad(p_angle));
		return gradient * gradient;
	};
	Vector<RegionPaintRule> rules;
	for (const Variant &entry : p_rules) {
		const Dictionary source = entry;
		const Variant slope_value = source.get(SNAME("slope"), Vector2(0, 90));
		const Variant height_value = source.get(SNAME("height"), Vector2(-1e9, 1e9));
		const Variant opacity_value = source.get(SNAME("opacity"), 1.0);
		ERR_FAIL_COND_V(slope_value.get_type() != Variant::VECTOR2 || height_value.get_type() != Variant::VECTOR2 || !opacity_value.is_num(), Dictionary());
		const Vector2 slope = slope_value;
		const Vector2 height = height_value;
		const real_t opacity = opacity_value;
		ERR_FAIL_COND_V(!slope.is_finite() || !height.is_finite() || !Math::is_finite(opacity) ||
				slope.x < 0.0 || slope.y > 90.0 || slope.x > slope.y || height.x > height.y, Dictionary());
		rules.push_back({ height, Vector2(gradient_squared(slope.x), gradient_squared(slope.y)),
				int(Math::round(CLAMP(opacity, real_t(0.0), real_t(1.0)) * MAX_WEIGHT)) });
	}
	if (rules.is_empty()) {
		return get_paint_weights();
	}
	const int channel = p_layer - 1;
	const Vector2i limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const real_t height_stride = real_t(height_segments_per_cell) / SEGMENTS_PER_CELL;
	const int width = _sample_width();
	const int depth = _sample_depth();
	const real_t sample_step = real_t(cell_size) / height_segments_per_cell;
	const float *samples = heights.ptr();
	Dictionary generated;
	for (int by = 0; by <= limit.y / COARSE_BLOCK_SIDE; ++by) {
		for (int bx = 0; bx <= limit.x / COARSE_BLOCK_SIDE; ++bx) {
			const Vector2i block(bx, by);
			const Vector2i start = block * COARSE_BLOCK_SIDE;
			const Vector2i end = (start + Vector2i(COARSE_BLOCK_SIDE - 1, COARSE_BLOCK_SIDE - 1)).min(limit);
			PackedByteArray bytes;
			ERR_FAIL_COND_V(bytes.resize_initialized(block_bytes(COARSE_BLOCK_SIDE)) != OK, Dictionary());
			uint8_t *pixels = bytes.ptrw();
			bool contains_paint = false;
			for (int z = start.y; z <= end.y; ++z) {
				const int height_z = int(Math::round(z * height_stride));
				const int north = MAX(height_z - 1, 0);
				const int south = MIN(height_z + 1, depth - 1);
				for (int x = start.x; x <= end.x; ++x) {
					const int height_x = int(Math::round(x * height_stride));
					const real_t height = samples[height_z * width + height_x];
					const int west = MAX(height_x - 1, 0);
					const int east = MIN(height_x + 1, width - 1);
					const real_t dx = (samples[height_z * width + east] - samples[height_z * width + west]) / ((east - west) * sample_step);
					const real_t dz = (samples[south * width + height_x] - samples[north * width + height_x]) / ((south - north) * sample_step);
					const real_t steepness = dx * dx + dz * dz;
					int coverage = 0;
					for (const RegionPaintRule &rule : rules) {
						if (height >= rule.height.x && height <= rule.height.y &&
								steepness >= rule.slope_gradient_squared.x && steepness <= rule.slope_gradient_squared.y) {
							coverage = MAX(coverage, rule.opacity);
						}
					}
					pixels[paint_offset(Vector2i(x, z) - start, COARSE_BLOCK_SIDE) + channel] = coverage;
					contains_paint |= coverage > 0;
				}
			}
			if (contains_paint) {
				generated[block] = bytes;
			}
		}
	}

	const auto add_coverage = [channel](uint8_t *r_sample, int p_opacity) {
		const int painted_other_layers = int(r_sample[0]) + r_sample[1] + r_sample[2] - r_sample[channel];
		const int coverage = ((MAX_WEIGHT - painted_other_layers) * p_opacity + MAX_WEIGHT / 2) / MAX_WEIGHT;
		r_sample[channel] = MAX(int(r_sample[channel]), coverage);
	};
	const auto merge_coarse = [&generated, &add_coverage, channel](const Dictionary &p_original) {
		Dictionary result = p_original.duplicate();
		for (const KeyValue<Variant, Variant> &entry : generated) {
			const Vector2i block = entry.key;
			const PackedByteArray addition = entry.value;
			PackedByteArray target = get_block(p_original, block);
			if (target.is_empty()) {
				result[block] = addition;
				continue;
			}
			uint8_t *target_samples = target.ptrw();
			const uint8_t *addition_samples = addition.ptr();
			for (int i = 0; i < block_bytes(COARSE_BLOCK_SIDE); i += PAINT_CHANNELS) {
				add_coverage(target_samples + i, addition_samples[i + channel]);
			}
			result[block] = target;
		}
		return result;
	};
	if (fine_paint_weights.is_empty() && paint_target_maps.is_empty() && paint_target_groups.is_empty() && paint_component_allow_list.is_empty()) {
		return merge_coarse(paint_weights);
	}

	// A fine block overrides all its coarse channels. Add the same generated
	// coverage there while keeping every other hand-painted channel intact.
	Dictionary fine = fine_paint_weights.duplicate();
	for (const KeyValue<Variant, Variant> &entry : fine_paint_weights) {
		const Vector2i block = entry.key;
		const Vector2i start = block * FINE_BLOCK_SIDE;
		const Vector2i end = (start + Vector2i(FINE_BLOCK_SIDE - 1, FINE_BLOCK_SIDE - 1)).min(limit * FINE_STEP);
		PackedByteArray target = entry.value;
		uint8_t *pixels = target.ptrw();
		for (int z = start.y; z <= end.y; ++z) {
			for (int x = start.x; x <= end.x; ++x) {
				const Vector2i sample(x, z);
				const int opacity = legacy_sample(generated, sample, limit).weights[channel];
				add_coverage(pixels + paint_offset(sample - start, FINE_BLOCK_SIDE), opacity);
			}
		}
		fine[block] = target;
	}
	Dictionary result;
	result[SNAME("coarse")] = merge_coarse(paint_weights);
	result[SNAME("fine")] = fine;
	result[SNAME("legacy")] = merge_coarse(legacy_paint_weights);
	const Dictionary targets = _get_paint_target_state();
	if (!targets.is_empty()) {
		result[SNAME("target_state")] = targets;
	}
	return result;
}

Error Terrain::_load_paint_weights(const Ref<Image> &p_heightfield) {
	const Dictionary stored = p_heightfield->get_meta(SNAME("terrain_paint_weights"), Dictionary());
	const Dictionary fine = p_heightfield->get_meta(SNAME("terrain_fine_paint_weights"), Dictionary());
	const Dictionary legacy = p_heightfield->get_meta(SNAME("terrain_legacy_paint_weights"), fine.is_empty() ? stored : Dictionary());
	const Dictionary targets = p_heightfield->get_meta(SNAME("terrain_paint_target_state"), Dictionary());
	const Dictionary shared_layers = p_heightfield->get_meta(SNAME("terrain_height_edit_layers"), Dictionary());
	const Dictionary edit_layers = shared_layers.get(SNAME("paint_edit_layers"), targets.get(SNAME("edit_layers"), Dictionary()));
	const Vector2i limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	Dictionary validated_coarse;
	Dictionary validated_fine;
	Dictionary validated_legacy;
	Dictionary validated_targets;
	Dictionary validated_groups;
	Dictionary validated_allow_list;
	int validated_segments = 0;
	ERR_FAIL_COND_V_MSG(!validate_paint_blocks(stored, limit, COARSE_BLOCK_SIDE, false, validated_coarse) ||
					!validate_paint_blocks(fine, limit * FINE_STEP, FINE_BLOCK_SIDE, true, validated_fine) ||
					!validate_paint_blocks(legacy, limit, COARSE_BLOCK_SIDE, false, validated_legacy) ||
					!_validate_paint_target_state(targets, validated_targets, validated_segments, validated_groups, validated_allow_list) ||
					!_set_paint_edit_layer_state(edit_layers), ERR_FILE_CORRUPT,
			"Terrain paint data has an invalid block.");
	paint_weights = validated_coarse;
	fine_paint_weights = validated_fine;
	legacy_paint_weights = validated_legacy;
	paint_target_maps = validated_targets;
	paint_target_segments = validated_segments;
	paint_target_groups = validated_groups;
	paint_component_allow_list = validated_allow_list;
	paint_target_state_dirty = false;
	_refresh_generated_cuts();
	return OK;
}

void Terrain::_clip_paint_weights() {
	const Vector2i limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	paint_weights = clip_paint_blocks(paint_weights, limit, COARSE_BLOCK_SIDE, false);
	legacy_paint_weights = clip_paint_blocks(legacy_paint_weights, limit, COARSE_BLOCK_SIDE, false);
	fine_paint_weights = clip_paint_blocks(fine_paint_weights, limit * FINE_STEP, FINE_BLOCK_SIDE, !legacy_paint_weights.is_empty());
	_clip_paint_target_maps();
}

void Terrain::_collect_painted_cells(const Rect2i &p_samples, HashSet<Vector2i> &r_cells) const {
	// A sample on a cell edge belongs to the meshes on both sides.
	const Vector2i first = (p_samples.position - Vector2i(1, 1)).max(Vector2i()) / SEGMENTS_PER_CELL;
	const Vector2i last = ((p_samples.get_end() - Vector2i(1, 1)) / SEGMENTS_PER_CELL).min(cell_count - Vector2i(1, 1));
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			r_cells.insert(Vector2i(x, z));
		}
	}
}

void Terrain::_update_painted_cells(const HashSet<Vector2i> &p_cells) {
	if (p_cells.is_empty()) {
		return;
	}
#ifdef TOOLS_ENABLED
	const bool already_queued = !pending_fine_paint_previews.is_empty();
	if (sculpt_session && editor_paint_stroke_active) {
		sculpt_session->paint_changed = true;
	}
#endif
	for (const Vector2i &cell : p_cells) {
		dirty_cells.insert(cell);
#ifdef TOOLS_ENABLED
		if (sculpt_session || preview_cells.has(cell)) {
			pending_fine_paint_previews.insert(cell);
		}
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
#endif
	}
#ifdef TOOLS_ENABLED
	if (!already_queued && !pending_fine_paint_previews.is_empty()) {
		callable_mp(this, &Terrain::_update_fine_paint_previews).call_deferred();
	}
#endif
	emit_signal(SNAME("terrain_edited"));
}

void Terrain::set_paint_weights(const Dictionary &p_weights) {
	ERR_FAIL_COND(!_has_height_data());
	const bool has_fine_state = p_weights.has(SNAME("fine"));
	const Dictionary coarse = has_fine_state ? Dictionary(p_weights.get(SNAME("coarse"), Dictionary())) : p_weights;
	const Dictionary fine = p_weights.get(SNAME("fine"), Dictionary());
	const Dictionary legacy = has_fine_state ? Dictionary(p_weights.get(SNAME("legacy"), Dictionary())) : coarse;
	const Dictionary target_state = p_weights.get(SNAME("target_state"), Dictionary());
	const Dictionary previous_edit_layers = _get_paint_edit_layer_state();
	const int previous_target_segments = paint_target_segments;
	const Vector2i limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);

	Dictionary next_coarse;
	Dictionary next_fine;
	Dictionary next_legacy;
	Dictionary next_targets;
	Dictionary next_groups;
	Dictionary next_allow_list;
	int next_segments = 0;
	ERR_FAIL_COND_MSG(!validate_paint_blocks(coarse, limit, COARSE_BLOCK_SIDE, false, next_coarse, &paint_weights) ||
					!validate_paint_blocks(fine, limit * FINE_STEP, FINE_BLOCK_SIDE, true, next_fine, &fine_paint_weights) ||
					!validate_paint_blocks(legacy, limit, COARSE_BLOCK_SIDE, false, next_legacy, &legacy_paint_weights) ||
					!_validate_paint_target_state(target_state, next_targets, next_segments, next_groups, next_allow_list) ||
					!_set_paint_edit_layer_state(target_state.get(SNAME("edit_layers"), Dictionary())),
			"Terrain paint data has an invalid block.");

	HashSet<Vector2i> changed;
	const auto mark_changes = [this, &changed](const Dictionary &p_old, const Dictionary &p_new, int p_side, int p_step) {
		const auto mark_block = [this, &changed, p_side, p_step](Vector2i p_block) {
			const Vector2i first = p_block * p_side / p_step;
			const int side = p_side / p_step;
			// Fine-mask border texels can affect the neighboring cell.
			_collect_painted_cells(Rect2i(first, Vector2i(side + 1, side + 1)), changed);
		};
		for (const KeyValue<Variant, Variant> &entry : p_new) {
			const Vector2i block = entry.key;
			const PackedByteArray bytes = entry.value;
			const PackedByteArray previous = get_block(p_old, block);
			if (previous.ptr() != bytes.ptr() && previous != bytes) {
				mark_block(block);
			}
		}
		for (const KeyValue<Variant, Variant> &entry : p_old) {
			if (!p_new.has(entry.key)) {
				mark_block(entry.key);
			}
		}
	};
	mark_changes(paint_weights, next_coarse, COARSE_BLOCK_SIDE, 1);
	mark_changes(fine_paint_weights, next_fine, FINE_BLOCK_SIDE, FINE_STEP);
	mark_changes(legacy_paint_weights, next_legacy, COARSE_BLOCK_SIDE, 1);
	const bool target_maps_changed = paint_target_maps != next_targets || previous_target_segments != next_segments;
	const bool target_rules_changed = paint_target_groups != next_groups || paint_component_allow_list != next_allow_list ||
			previous_edit_layers != _get_paint_edit_layer_state();
	if (target_maps_changed) {
		const auto mark_targets = [&](const Dictionary &p_targets, int p_segments) {
			const int segments = MAX(1, p_segments);
			for (const KeyValue<Variant, Variant> &target : p_targets) {
				const Dictionary blocks = target.value;
				for (const KeyValue<Variant, Variant> &block : blocks) {
					const Vector2i start = Vector2i(block.key) * FINE_BLOCK_SIDE * SEGMENTS_PER_CELL / segments;
					const int side = Math::ceil(real_t(FINE_BLOCK_SIDE * SEGMENTS_PER_CELL) / segments) + 1;
					_collect_painted_cells(Rect2i(start.max(Vector2i()), Vector2i(side, side)), changed);
				}
			}
		};
		mark_targets(paint_target_maps, previous_target_segments);
		mark_targets(next_targets, next_segments);
	}
	paint_weights = next_coarse;
	fine_paint_weights = next_fine;
	legacy_paint_weights = next_legacy;
	paint_target_maps = next_targets;
	paint_target_segments = next_segments;
	paint_target_groups = next_groups;
	paint_component_allow_list = next_allow_list;
	paint_target_state_dirty |= target_maps_changed || target_rules_changed;
	if (target_maps_changed) {
		_refresh_generated_cuts();
	}
	_update_painted_cells(changed);
	if (target_rules_changed) {
		emit_signal(SNAME("paint_layers_changed"));
	}
	if (changed.is_empty() && (target_maps_changed || target_rules_changed)) {
		emit_signal(SNAME("terrain_edited"));
	}
}

void Terrain::_update_coarse_paint(const Rect2i &p_changed_samples) {
	const Vector2i limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2i border(FINE_STEP / 2, FINE_STEP / 2);
	const Vector2i first = (p_changed_samples.position - border).max(Vector2i()) / FINE_STEP;
	const Vector2i last = ((p_changed_samples.get_end() + border) / FINE_STEP).min(limit);
	const Vector2i first_block = first / COARSE_BLOCK_SIDE;
	const Vector2i last_block = last / COARSE_BLOCK_SIDE;
	const Vector2i fine_limit = limit * FINE_STEP;
	const bool has_independent = _paint_targets_intersect(Rect2(Vector2(first * FINE_STEP) / PAINT_SEGMENTS_PER_CELL,
			Vector2((last - first) * FINE_STEP + Vector2i(FINE_STEP, FINE_STEP)) / PAINT_SEGMENTS_PER_CELL));
	for (int by = first_block.y; by <= last_block.y; ++by) {
		for (int bx = first_block.x; bx <= last_block.x; ++bx) {
			const Vector2i block(bx, by);
			const Vector2i start = block * COARSE_BLOCK_SIDE;
			const Vector2i end = (start + Vector2i(COARSE_BLOCK_SIDE - 1, COARSE_BLOCK_SIDE - 1)).min(last);
			const Vector2i from = start.max(first);
			PackedByteArray bytes = get_block(paint_weights, block);
			if (bytes.is_empty()) {
				ERR_CONTINUE(bytes.resize_initialized(block_bytes(COARSE_BLOCK_SIDE)) != OK);
			}
			uint8_t *block_pixels = bytes.ptrw();
			for (int z = from.y; z <= end.y; ++z) {
				for (int x = from.x; x <= end.x; ++x) {
					const Vector2i point(x, z);
					const Vector2i center = point * FINE_STEP;
					uint8_t *destination = block_pixels + paint_offset(point - start, COARSE_BLOCK_SIDE);
					if (has_independent) {
						const Color projected = _project_paint_targets(center);
						for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
							destination[channel] = uint8_t(Math::round(projected[channel] * MAX_WEIGHT));
						}
						continue;
					}
					int sum[PAINT_CHANNELS] = {};
					// Average coverage around the coarse vertex for overview and distant terrain.
					for (int dz = -FINE_STEP / 2; dz < FINE_STEP / 2; ++dz) {
						for (int dx = -FINE_STEP / 2; dx < FINE_STEP / 2; ++dx) {
							const Vector2i position = (center + Vector2i(dx, dz)).clamp(Vector2i(), fine_limit);
							const PaintSample sample = fine_sample(fine_paint_weights, legacy_paint_weights, position, limit);
							for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
								sum[channel] += sample.weights[channel];
							}
						}
					}
					constexpr int count = FINE_STEP * FINE_STEP;
					int total = 0;
					int previous = 0;
					for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
						total += sum[channel];
						const int rounded = (total + count / 2) / count;
						destination[channel] = rounded - previous;
						previous = rounded;
					}
				}
			}
			if (nonzero_paint(bytes)) {
				paint_weights[block] = bytes;
			} else {
				paint_weights.erase(block);
			}
		}
	}
}

void Terrain::apply_paint_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_opacity, int p_layer) {
	Vector<Vector3> points;
	points.push_back(p_global_hit);
	_apply_paint_brushes(points, p_radius, p_strength, p_falloff, p_layer, false, false, p_opacity, false, 1.0);
}

void Terrain::_apply_paint_brushes(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_falloff, int p_layer, bool p_inverted, bool p_use_target_value, real_t p_target_value, bool p_editor, real_t p_pressure) {
	ERR_FAIL_INDEX(p_layer, PAINT_LAYER_COUNT);
	if (!_has_height_data() || p_points.is_empty() || p_radius <= 0 || p_strength <= 0 || (!p_editor && p_target_value <= 0) ||
			p_pressure <= 0 || !Math::is_finite(p_radius) || !Math::is_finite(p_strength) || !Math::is_finite(p_falloff) ||
			!Math::is_finite(p_target_value) || !Math::is_finite(p_pressure)) {
		return;
	}
	const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
	if (!world.is_finite() || world.basis.determinant() == 0.0) {
		return;
	}
	const Transform3D to_terrain = world.affine_inverse();
	const bool independent = paint_resolution > 0;
	if (independent && !can_edit_paint_targets()) {
		return;
	}
	const int pitch = independent ? paint_resolution : PAINT_SEGMENTS_PER_CELL;
	const real_t samples_per_meter = real_t(pitch) / cell_size;
	real_t local_radius = p_radius;
	int stamp_count = p_points.size();
	bool newest_only = false;
	bool alpha_stamp = false;
#ifdef TOOLS_ENABLED
	if (p_editor) {
		local_radius = _landscape_editor_local_radius(p_radius);
		newest_only = _landscape_editor_uses_single_stamp();
		stamp_count = newest_only ? 1 : MIN(stamp_count, 10);
		alpha_stamp = landscape_editor_brush.shape == SCULPT_BRUSH_ALPHA;
	}
	const real_t height_grid_scale = real_t(height_segments_per_cell) / pitch;
#endif
	const real_t radius = local_radius * samples_per_meter;
	if (!Math::is_finite(radius) || radius <= 0) {
		return;
	}
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2i limit = cell_count * pitch;
	const real_t radius_squared = radius * radius;
	const Vector2 span(radius, radius);
	struct PaintStamp {
		Vector2 center;
		Vector2i from;
		Vector2i to;
		bool single_sample = false;
	};
	HashMap<Vector2i, Vector<PaintStamp>> stamps_by_block;
	for (int stamp_index = 0; stamp_index < stamp_count; ++stamp_index) {
		const int input_index = newest_only ? p_points.size() - 1 : (stamp_count > 1 ? stamp_index * (p_points.size() - 1) / (stamp_count - 1) : 0);
		const Vector3 &point = p_points[input_index];
		const Vector3 local = to_terrain.xform(point);
		const Vector2 center(local.x * samples_per_meter, local.z * samples_per_meter);
		if (!center.is_finite()) {
			continue;
		}
		const Vector2 clamped_center = center.clamp(Vector2(), Vector2(limit));
		const Vector2 outside_distance = (center - clamped_center).abs();
		if (alpha_stamp ? (outside_distance.x > radius || outside_distance.y > radius) : outside_distance.length_squared() > radius_squared) {
			continue;
		}
		const Vector2i nearest = clamped_center.round();
		const bool single_sample = !p_editor && center.distance_squared_to(Vector2(nearest)) > radius_squared;
		const Vector2i from = single_sample ? nearest : Vector2i((center - span).ceil().clamp(Vector2(), Vector2(limit)));
		const Vector2i to = single_sample ? nearest : Vector2i((center + span).floor().clamp(Vector2(), Vector2(limit)));
		const Vector2i first_block = from / FINE_BLOCK_SIDE;
		const Vector2i last_block = to / FINE_BLOCK_SIDE;
		for (int by = first_block.y; by <= last_block.y; ++by) {
			for (int bx = first_block.x; bx <= last_block.x; ++bx) {
				stamps_by_block[Vector2i(bx, by)].push_back({ center, from, to, single_sample });
			}
		}
	}
	// Shift always subtracts ordinary paint.
	const bool use_target = p_use_target_value && !p_inverted;
	const real_t strength = MIN(p_strength, p_editor ? real_t(10) : real_t(1));
	const real_t curved_strength = p_editor ? CrimsonLandscapeBrushSettings::apply_strength_gamma(strength) * MIN(p_pressure, real_t(1)) : strength;
	const real_t amount = use_target ? curved_strength : MAX(real_t(1), curved_strength * MAX_WEIGHT);
	const real_t target_weight = CLAMP(p_target_value * MAX_WEIGHT, p_editor ? real_t(0) : real_t(1), real_t(MAX_WEIGHT));
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	Vector2i changed_first = limit;
	Vector2i changed_last(-1, -1);
	for (const KeyValue<Vector2i, Vector<PaintStamp>> &entry : stamps_by_block) {
		const Vector2i block = entry.key;
		const Vector2i start = block * FINE_BLOCK_SIDE;
		const Vector2i end = (start + Vector2i(FINE_BLOCK_SIDE - 1, FINE_BLOCK_SIDE - 1)).min(limit);
		PackedByteArray bytes = get_block(fine_paint_weights, block);
		if (!independent && bytes.is_empty() && legacy_paint_weights.is_empty() && (p_layer == 0 || p_inverted)) {
			continue;
		}
		// Nearby pointer positions contribute the strongest coverage once per stroke tick.
		float coverage[FINE_BLOCK_SIDE * FINE_BLOCK_SIDE] = {};
		Vector2i block_first = end;
		Vector2i block_last = start;
		for (const PaintStamp &stamp : entry.value) {
			const Vector2i low = start.max(stamp.from);
			const Vector2i high = end.min(stamp.to);
			block_first = block_first.min(low);
			block_last = block_last.max(high);
			for (int y = low.y; y <= high.y; ++y) {
				for (int x = low.x; x <= high.x; ++x) {
					const Vector2i point(x, y);
					const real_t distance_squared = stamp.single_sample ? 0.0 : stamp.center.distance_squared_to(Vector2(point));
					if (!alpha_stamp && distance_squared > radius_squared) {
						continue;
					}
					const real_t distance = Math::sqrt(distance_squared) / radius;
					const real_t selected = p_editor ? _height_region_position_weight(Vector2(point) / samples_per_meter) : real_t(1);
					if (selected <= 0.0) {
						continue;
					}
					real_t stamp_weight = falloff > 0 ? _height_brush_falloff(distance, falloff) : real_t(1);
#ifdef TOOLS_ENABLED
					if (p_editor) {
						stamp_weight = _landscape_editor_stamp_weight(Vector2(point) * height_grid_scale, stamp.center * height_grid_scale, radius * height_grid_scale, falloff);
					}
#endif
					const float weight = selected * stamp_weight;
					float &alpha = coverage[(y - start.y) * FINE_BLOCK_SIDE + x - start.x];
					alpha = MAX(alpha, weight);
				}
			}
		}
		if (independent) {
			// Script brushes blend all three RGB weights together. Read the selected
			// edit layer into one temporary block and write the result back through
			// the same sparse targets as Kit strokes, without creating legacy maps.
			bytes = PackedByteArray();
			ERR_CONTINUE(bytes.resize_initialized(block_bytes(FINE_BLOCK_SIDE)) != OK);
		} else if (bytes.is_empty()) {
			bytes = make_fine_paint_block(legacy_paint_weights, start, end, coarse_limit);
			ERR_CONTINUE(bytes.is_empty());
		}
		uint8_t *block_pixels = bytes.ptrw();
		bool changed = false;
		for (int y = block_first.y; y <= block_last.y; ++y) {
			for (int x = block_first.x; x <= block_last.x; ++x) {
				const real_t alpha = coverage[(y - start.y) * FINE_BLOCK_SIDE + x - start.x];
				if (alpha <= 0) {
					continue;
				}
				const Vector2i point(x, y);
				uint8_t *pixel = block_pixels + paint_offset(point - start, FINE_BLOCK_SIDE);
				if (independent) {
					if (!_has_component_at_sample(point, pitch)) {
						continue;
					}
					const Vector2 at = Vector2(point) / pitch;
					real_t weights[PAINT_CHANNELS];
					real_t sum = 0.0;
					for (int c = 0; c < PAINT_CHANNELS; ++c) {
						weights[c] = _sample_active_paint_edit_layer(get_paint_target_key(c + 1), at);
						sum += weights[c];
					}
					for (real_t &weight : weights) {
						weight *= MAX_WEIGHT / MAX(real_t(1.0), sum);
					}
					const PaintSample previous = round_paint_weights(weights);
					std::memcpy(pixel, previous.weights, PAINT_CHANNELS);
				}
				const int target = p_editor ? (use_target ? int(target_weight) : MAX_WEIGHT) : int(Math::round(target_weight * (p_layer == 0 ? real_t(1) : alpha)));
				if (blend_paint_sample(pixel, p_layer, amount * alpha, target, p_inverted, use_target)) {
					changed = true;
					if (independent) {
						coverage[(y - start.y) * FINE_BLOCK_SIDE + x - start.x] = -1.0f;
					}
					changed_first = changed_first.min(point);
					changed_last = changed_last.max(point);
				}
			}
		}
		if (changed && independent) {
			const Rect2i area(block_first, block_last - block_first + Vector2i(1, 1));
			for (int c = 0; c < PAINT_CHANNELS; ++c) {
				(void)_edit_paint_samples(get_paint_target_key(c + 1), area, [&](const Vector2i &p_point, uint8_t p_previous) -> uint8_t {
					const Vector2i local = p_point - start;
					return coverage[local.y * FINE_BLOCK_SIDE + local.x] < 0.0f ? block_pixels[paint_offset(local, FINE_BLOCK_SIDE) + c] : p_previous;
				});
			}
		} else if (changed) {
			if (!legacy_paint_weights.is_empty() || nonzero_paint(bytes)) {
				fine_paint_weights[block] = bytes;
			} else {
				fine_paint_weights.erase(block);
			}
		}
	}
	if (changed_last.x >= 0) {
		const Rect2i dirty(changed_first, changed_last - changed_first + Vector2i(1, 1));
		if (independent) {
			_refresh_paint_target_cells(dirty);
		} else {
			_refresh_edited_paint_samples(dirty);
		}
	}
}

void Terrain::_refresh_edited_paint_samples(const Rect2i &p_changed_samples) {
	if (!p_changed_samples.has_area()) {
		return;
	}
	_update_coarse_paint(p_changed_samples);
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2i coarse_from = (p_changed_samples.position - Vector2i(FINE_STEP, FINE_STEP)).max(Vector2i()) / FINE_STEP;
	const Vector2i coarse_to = ((p_changed_samples.get_end() + Vector2i(FINE_STEP - 1, FINE_STEP - 1)) / FINE_STEP).min(coarse_limit);
	HashSet<Vector2i> changed;
	_collect_painted_cells(Rect2i(coarse_from, coarse_to - coarse_from + Vector2i(1, 1)), changed);
	_update_painted_cells(changed);
}

void Terrain::_copy_region_paint(const Rect2i &p_region, Dictionary &r_clip) const {
	const real_t scale = real_t(PAINT_SEGMENTS_PER_CELL) / height_segments_per_cell;
	const Vector2i first = (Vector2(p_region.position) * scale).floor();
	const Vector2i last = (Vector2(p_region.get_end() - Vector2i(1, 1)) * scale).ceil();
	const Rect2i source(first, last - first + Vector2i(1, 1));
	const auto copy_blocks = [&](const Dictionary &p_blocks, int p_samples_per_block) {
		Dictionary result;
		for (const KeyValue<Variant, Variant> &entry : p_blocks) {
			const Vector2i position = Vector2i(entry.key) * p_samples_per_block;
			if (source.intersects(Rect2i(position, Vector2i(p_samples_per_block + 1, p_samples_per_block + 1)))) {
				result[entry.key] = entry.value;
			}
		}
		return result;
	};
	r_clip["paint_source"] = source;
	r_clip["paint_step"] = real_t(cell_size) / PAINT_SEGMENTS_PER_CELL;
	r_clip["paint_source_limit"] = Vector2i(_paint_sample_width() - 1, _paint_sample_depth() - 1);
#ifdef TOOLS_ENABLED
	const bool resident_copy = r_clip.get("gizmo_source_residency", false);
	if (resident_copy) {
		Dictionary resident_cells;
		const int density = height_segments_per_cell;
		const Vector2i first_cell = (p_region.position - Vector2i(1, 1)).max(Vector2i()) / density;
		const Vector2i end_cell = (p_region.get_end() - Vector2i(1, 1)) / density + Vector2i(1, 1);
		for (int z = first_cell.y; z < end_cell.y; ++z) {
			for (int x = first_cell.x; x < end_cell.x; ++x) {
				const Vector2i cell(x, z);
				if (is_editor_terrain_component_loaded(cell)) {
					resident_cells[cell] = true;
				}
			}
		}
		r_clip["paint_source_resident_cells"] = resident_cells;
	}
#endif
	const bool layered = paint_edit_layer_base != 0 && height_edit_layers.is_enabled();
	if (!layered) {
		r_clip["paint_fine"] = copy_blocks(fine_paint_weights, FINE_BLOCK_SIDE);
		r_clip["paint_legacy"] = copy_blocks(legacy_paint_weights, COARSE_BLOCK_SIDE * FINE_STEP);
	}
	const bool gizmo_copy = r_clip.has("gizmo_source_size");
	const bool has_authored_paint = layered || !paint_target_maps.is_empty() || !fine_paint_weights.is_empty() || !legacy_paint_weights.is_empty();
	if (gizmo_copy || has_authored_paint) {
		Dictionary bytes_by_target;
		for (const String &name : get_paint_target_keys()) {
			const StringName target(name);
			PackedByteArray bytes;
			if (!has_authored_paint && !r_clip.has("gizmo_source_residency")) {
				// A present empty channel stores its default weight. An absent channel was never copied.
				bytes_by_target[target] = bytes;
				continue;
			}
			ERR_FAIL_COND(bytes.resize(p_region.get_area()) != OK);
			uint8_t *destination = bytes.ptrw();
			for (int z = 0; z < p_region.size.y; ++z) {
				for (int x = 0; x < p_region.size.x; ++x) {
					const Vector2i at = p_region.position + Vector2i(x, z);
#ifdef TOOLS_ENABLED
					if (resident_copy && !is_editor_terrain_height_sample_loaded(at)) {
						*destination++ = 0;
						continue;
					}
#endif
					*destination++ = uint8_t(Math::round(_sample_active_paint_edit_layer(target, Vector2(at) / height_segments_per_cell) * MAX_WEIGHT));
				}
			}
			bytes_by_target[target] = bytes;
		}
		r_clip["paint_target_pixels"] = bytes_by_target;
		r_clip["paint_target_size"] = p_region.size;
		r_clip["paint_target_step"] = real_t(cell_size) / height_segments_per_cell;
		r_clip["paint_target_origin"] = Vector2(p_region.position) * (real_t(cell_size) / height_segments_per_cell);
		r_clip["paint_has_independent_targets"] = layered || !paint_target_maps.is_empty();
	}
}

bool Terrain::_paste_region_paint(const Dictionary &p_clip, Vector2 p_center, real_t p_angle, real_t p_strength, real_t p_edge, const Vector2 &p_planar_scale, const RegionPasteBrush *p_brush) {
	const bool independent_changed = _paste_independent_region_paint(p_clip, p_center, p_angle, p_strength, p_edge, p_planar_scale, p_brush);
	if (paint_edit_layer_base != 0 && height_edit_layers.is_enabled()) {
		return independent_changed;
	}
	const Rect2i source = p_clip.get("paint_source", Rect2i());
	const real_t source_step = p_clip.get("paint_step", 0.0);
	const Vector2i source_limit = p_clip.get("paint_source_limit", Vector2i());
	constexpr int limit = MAX_CELLS_PER_AXIS * SEGMENTS_PER_CELL;
	if (!source.has_area() || !Math::is_finite(source_step) || source_step <= 0.0 ||
			source_limit.x < 0 || source_limit.y < 0 || source_limit.x > limit || source_limit.y > limit ||
			!Rect2i(Vector2i(), source_limit * FINE_STEP + Vector2i(1, 1)).encloses(source)) {
		return independent_changed;
	}
	const Dictionary fine = p_clip.get("paint_fine", Dictionary());
	const Dictionary legacy = p_clip.get("paint_legacy", Dictionary());
	const bool resident_copy = p_clip.get("gizmo_source_residency", false);
	const Dictionary resident_cells = p_clip.get("paint_source_resident_cells", Dictionary());
	const auto read_source_paint = [&](Vector2i p_at) -> PaintSample {
		if (resident_copy) {
			const Vector2i cell = p_at / PAINT_SEGMENTS_PER_CELL;
			const bool left = p_at.x % PAINT_SEGMENTS_PER_CELL == 0;
			const bool top = p_at.y % PAINT_SEGMENTS_PER_CELL == 0;
			if (!resident_cells.has(cell) && !(left && resident_cells.has(cell - Vector2i(1, 0))) &&
					!(top && resident_cells.has(cell - Vector2i(0, 1))) && !(left && top && resident_cells.has(cell - Vector2i(1, 1)))) {
				return PaintSample();
			}
		}
		return fine_sample(fine, legacy, p_at, source_limit);
	};
	if (fine.is_empty() && legacy.is_empty() && fine_paint_weights.is_empty() && legacy_paint_weights.is_empty()) {
		return independent_changed;
	}
	const PackedFloat32Array coverage = p_clip.get("coverage", PackedFloat32Array());
	const Vector2i coverage_size = p_clip.get("size", Vector2i());
	const Vector2i source_last = source.get_end() - Vector2i(1, 1);
	const Vector2 content_extent = Vector2(source.size - Vector2i(1, 1)) * (source_step * 0.5);
	if (!content_extent.is_finite()) {
		return independent_changed;
	}
	const real_t step = real_t(cell_size) / PAINT_SEGMENTS_PER_CELL;
	const bool gizmo = p_clip.has("gizmo_destination_bias");
	const bool ordinary_brush = p_brush && p_clip.has("gizmo_brush_footprint");
	const Vector2 bias = p_clip.get("gizmo_destination_bias", Vector2());
	const PackedByteArray mode_gate = p_clip.get("gizmo_mode_gate", PackedByteArray());
	const Rect2i gate_region = p_clip.get("gizmo_mode_gate_region", Rect2i());
	const real_t height_step = real_t(cell_size) / height_segments_per_cell;
	const Vector2 gizmo_size = p_clip.get("gizmo_source_size", content_extent * 2.0);
	const Vector2 gizmo_center = p_clip.get("gizmo_source_center", Vector2(source.position) * source_step + content_extent);
	const real_t gizmo_rotation = p_clip.get("gizmo_source_rotation", 0.0);
	const real_t source_height_step = p_clip.get("step", source_step);
	const Vector2 gizmo_half_content = (gizmo_size - Vector2(source_height_step, source_height_step)) * 0.5;
	const Vector2 extent = gizmo ? gizmo_size * p_planar_scale.abs() * 0.5 : content_extent.max(Vector2(step, step) * 0.5);
	const real_t cosine = Math::cos(p_angle);
	const real_t sine = Math::sin(p_angle);
	const Vector2 bounds = extent * Math::abs(cosine) + Vector2(extent.y, extent.x) * Math::abs(sine);
	const Rect2 footprint = ordinary_brush ? Rect2(p_clip["gizmo_brush_footprint"]) : Rect2();
	const Vector2 begin_world = ordinary_brush ? footprint.position : p_center - bounds;
	const Vector2 end_world = ordinary_brush ? footprint.get_end() : p_center + bounds;
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2 last_sample(coarse_limit * FINE_STEP);
	Vector2i first((begin_world / step).floor().clamp(Vector2(), last_sample));
	Vector2i last((end_world / step).ceil().clamp(Vector2(), last_sample));
	if (p_brush) {
		// Legacy paint can lie between height vertices, so include one brush sample of interpolation context.
		first = first.max((Vector2(p_brush->bounds.position - Vector2i(1, 1)) * (height_step / step)).floor());
		last = last.min((Vector2(p_brush->bounds.get_end()) * (height_step / step)).ceil());
		if (first.x > last.x || first.y > last.y) {
			return independent_changed;
		}
	}
	const Rect2i changed = edit_paint_area(fine_paint_weights, legacy_paint_weights, Rect2i(first, last - first + Vector2i(1, 1)), coarse_limit,
			[&](Vector2i p_sample, const PaintSample &p_before) -> PaintSample {
				const Vector2 local = Vector2(p_sample) * step;
				const Vector2i height_sample = (local / height_step).round();
				if (gizmo && !_has_component_at_sample(height_sample)) {
					return p_before;
				}
				if (!mode_gate.is_empty()) {
					const Vector2i gate_sample = height_sample - gate_region.position;
					if (!gate_region.has_point(height_sample) || mode_gate[gate_sample.y * gate_region.size.x + gate_sample.x] == 0) {
						return p_before;
					}
				}
				const Vector2 offset = local - p_center;
				const Vector2 rotated(offset.x * cosine + offset.y * sine, offset.y * cosine - offset.x * sine);
				if (gizmo && !ordinary_brush && (Math::abs(rotated.x) >= extent.x || Math::abs(rotated.y) >= extent.y)) {
					return p_before;
				}
				const real_t mask = _height_region_position_weight(local);
				const real_t falloff = ordinary_brush ? 1.0 : _region_paste_weight(rotated, extent, p_edge);
				const real_t brush_weight = p_brush ? p_brush->interpolate_weight(local / height_step) : 1.0;
				if (falloff <= 0.0 || mask <= 0.0 || brush_weight <= 0.0) {
					return p_before;
				}
				const real_t amount = MIN(real_t(1), p_strength * falloff * mask * brush_weight);
				if (ordinary_brush) {
					const Vector2 at = ((rotated + bias) * p_planar_scale.sign() + extent - bias) / (p_planar_scale.abs() * source_height_step);
					const Vector2i upper = at.floor();
					const Vector2 fraction = at - Vector2(upper);
					real_t selected[4][PAINT_CHANNELS];
					for (int corner = 0; corner < 4; ++corner) {
						const Vector2i vertex = upper + Vector2i(corner & 1, corner / 2);
						if (!Rect2i(Vector2i(), coverage_size).has_point(vertex)) {
							for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
								selected[corner][channel] = p_before.weights[channel];
							}
							continue;
						}
						const Vector2 source_offset = Vector2(vertex) * source_height_step - gizmo_half_content;
						const Vector2 raw = (gizmo_center + source_offset.rotated(gizmo_rotation)) / source_step;
						const Vector2 raw_position = raw.clamp(Vector2(source.position), Vector2(source_last));
						const Vector2i begin = raw_position.floor();
						const Vector2i end = (begin + Vector2i(1, 1)).min(source_last);
						const Vector2 raw_fraction = raw_position - Vector2(begin);
						const PaintSample samples[] = { read_source_paint(begin), read_source_paint(Vector2i(end.x, begin.y)),
							read_source_paint(Vector2i(begin.x, end.y)), read_source_paint(end) };
						const real_t ratio = coverage.is_empty() ? 1.0 : coverage[vertex.y * coverage_size.x + vertex.x];
						for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
							const real_t top = Math::lerp(real_t(samples[0].weights[channel]), real_t(samples[1].weights[channel]), raw_fraction.x);
							const real_t bottom = Math::lerp(real_t(samples[2].weights[channel]), real_t(samples[3].weights[channel]), raw_fraction.x);
							selected[corner][channel] = Math::lerp(real_t(p_before.weights[channel]), Math::lerp(top, bottom, raw_fraction.y), ratio);
						}
					}
					real_t result[PAINT_CHANNELS];
					for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
						const real_t top = Math::lerp(selected[0][channel], selected[1][channel], fraction.x);
						const real_t bottom = Math::lerp(selected[2][channel], selected[3][channel], fraction.x);
						const real_t target = Math::floor(Math::lerp(top, bottom, fraction.y));
						result[channel] = Math::floor(Math::lerp(real_t(p_before.weights[channel]), target, amount));
					}
					return round_paint_weights(result);
				}
				Vector2 source_position = rotated + content_extent;
				if (gizmo) {
					const Vector2 source_offset = ((rotated + bias) * p_planar_scale.sign() + extent - bias) / p_planar_scale.abs() - gizmo_half_content;
					source_position = gizmo_center + source_offset.rotated(gizmo_rotation) - Vector2(source.position) * source_step;
				}
				const Vector2 relative = (source_position / source_step).clamp(Vector2(), Vector2(source.size - Vector2i(1, 1)));
				const Vector2i left_top = Vector2i(relative.floor()) + source.position;
				const Vector2i right_bottom = (left_top + Vector2i(1, 1)).min(source_last);
				const Vector2 fraction = relative - relative.floor();
				const Vector2i points[4] = { left_top, Vector2i(right_bottom.x, left_top.y), Vector2i(left_top.x, right_bottom.y), right_bottom };
				PaintSample weights[4];
				real_t ratios[4];
				for (int corner = 0; corner < 4; ++corner) {
					const Vector2i point = points[corner];
					weights[corner] = read_source_paint(point);
					ratios[corner] = 1.0;
					if (!coverage.is_empty()) {
						const Vector2 position = gizmo ? (((Vector2(point) * source_step - gizmo_center).rotated(-gizmo_rotation)) + gizmo_half_content) / source_height_step :
								(Vector2(point - source.position) / Vector2((source.size - Vector2i(1, 1)).max(Vector2i(1, 1)))) * Vector2(coverage_size - Vector2i(1, 1));
						const Vector2i coverage_at = position.round();
						ratios[corner] = coverage_at.x >= 0 && coverage_at.y >= 0 && coverage_at.x < coverage_size.x && coverage_at.y < coverage_size.y ?
								coverage[coverage_at.y * coverage_size.x + coverage_at.x] : 0.0;
					}
				}
				real_t result[PAINT_CHANNELS];
				for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
					real_t selected[4];
					for (int corner = 0; corner < 4; ++corner) {
						selected[corner] = Math::lerp(real_t(p_before.weights[channel]), real_t(weights[corner].weights[channel]), ratios[corner]);
					}
					const real_t blended = Math::lerp(Math::lerp(selected[0], selected[1], fraction.x), Math::lerp(selected[2], selected[3], fraction.x), fraction.y);
					result[channel] = Math::lerp(real_t(p_before.weights[channel]), blended, amount);
				}
				return round_paint_weights(result);
			});
	_refresh_edited_paint_samples(changed);
	return changed.has_area() || independent_changed;
}

bool Terrain::_mirror_region_paint(const Rect2i &p_region, int p_direction, int p_smoothing, int p_plane_twice) {
	const bool layered = paint_edit_layer_base != 0 && height_edit_layers.is_enabled();
	if (!layered && fine_paint_weights.is_empty() && legacy_paint_weights.is_empty() && paint_target_maps.is_empty()) {
		return false;
	}
	const real_t scale = real_t(PAINT_SEGMENTS_PER_CELL) / height_segments_per_cell;
	const Vector2i source_first = (Vector2(p_region.position) * scale).round();
	const Vector2i source_last = (Vector2(p_region.get_end() - Vector2i(1, 1)) * scale).round();
	const Vector2i sum = source_first + source_last;
	const int axis = (p_direction % 4) / 2;
	const int across = 1 - axis;
	const bool forward = (p_direction & 1) == 0;
	const bool rotate = p_direction >= 4;
	const real_t plane_at_height = p_plane_twice * real_t(0.5);
	Vector2i first_height = p_region.position;
	Vector2i last_height = p_region.get_end() - Vector2i(1, 1);
	if (forward) {
		first_height[axis] = MAX(first_height[axis], int(Math::ceil(plane_at_height - p_smoothing)));
	} else {
		last_height[axis] = MIN(last_height[axis], int(Math::floor(plane_at_height + p_smoothing)));
	}
#ifdef TOOLS_ENABLED
	const bool resident_mirror = height_stroke_editor_brush &&
			(!hidden_overview_cells.is_empty() || !landscape_component_levels.is_empty() || !inactive_terrain_components.is_empty());
	Rect2i request = p_region;
	request.position[axis] = CLAMP(p_plane_twice - last_height[axis], p_region.position[axis], p_region.get_end()[axis] - 1);
	request.size[axis] = CLAMP(p_plane_twice - first_height[axis], p_region.position[axis], p_region.get_end()[axis] - 1) - request.position[axis] + 1;
	CrimsonTerrainRegionSource source_area(*this, resident_mirror ? request : Rect2i());
	const Rect2i resident_extent = source_area.get_source_height_read_extent();
	CrimsonTerrainRegionSource::BorderValues legacy_source_borders[PAINT_CHANNELS];
	if (resident_mirror && !resident_extent.has_area()) {
		return false;
	}
#endif
	Rect2i independent_changed;
	if (layered || !paint_target_maps.is_empty()) {
		const Rect2i region(first_height, last_height - first_height + Vector2i(1, 1));
		const Vector2i source_end = p_region.get_end() - Vector2i(1, 1);
		const Vector2i source_mid_twice = p_region.position + source_end;
		const real_t vertex_metres = real_t(cell_size) / height_segments_per_cell;
		const PackedStringArray targets = get_paint_target_keys();
		for (const String &target : targets) {
			const StringName key(target);
			if (!layered && !paint_target_maps.has(key)) {
				continue;
			}
#ifdef TOOLS_ENABLED
			PackedByteArray resident_weights;
			CrimsonTerrainRegionSource::BorderValues source_borders;
			if (resident_mirror) {
				ERR_CONTINUE(resident_weights.resize(resident_extent.get_area()) != OK);
				uint8_t *weights = resident_weights.ptrw();
				const Vector2i end = resident_extent.get_end();
				for (int z = resident_extent.position.y; z < end.y; ++z) {
					for (int x = resident_extent.position.x; x < end.x; ++x) {
						const Vector2i source_sample(x, z);
						*weights++ = is_editor_terrain_height_sample_loaded(source_sample) ?
								uint8_t(Math::round(_sample_active_paint_edit_layer(key, Vector2(source_sample) / height_segments_per_cell) * MAX_WEIGHT)) : 0;
					}
				}
			}
			const auto cached_weight = [&](Vector2i p_at) -> real_t {
				const Vector2i relative = p_at - resident_extent.position;
				return resident_weights[relative.y * resident_extent.size.x + relative.x];
			};
#endif
			const Rect2i changed_target = _edit_paint_target(key, region, [&](const Vector2i &p_position, uint8_t p_before) -> uint8_t {
				if (!_has_component_at_sample(p_position)) {
					return p_before;
				}
				Vector2i reflected = p_position;
				reflected[axis] = CLAMP(p_plane_twice - p_position[axis], p_region.position[axis], source_end[axis]);
				if (rotate) {
					reflected[across] = source_mid_twice[across] - p_position[across];
				}
				real_t source_weight;
#ifdef TOOLS_ENABLED
				if (resident_mirror) {
					if (!is_editor_terrain_height_sample_loaded(p_position) ||
							!source_area.sample(reflected, height_segments_per_cell, cached_weight, source_borders, source_weight)) {
						return p_before;
					}
				} else
#endif
				{
					source_weight = _sample_active_paint_edit_layer(key, Vector2(reflected) / height_segments_per_cell) * MAX_WEIGHT;
				}
				const real_t signed_distance = (p_position[axis] - plane_at_height) * (forward ? 1.0 : -1.0);
				const real_t ratio = real_t(0.5) + signed_distance / (real_t(2) * (p_smoothing + 1));
				const real_t feather = Math::abs(signed_distance) <= p_smoothing ? real_t(0.5) - real_t(0.5) * Math::cos(Math::PI * ratio) : real_t(1.0);
				if (height_stroke_editor_brush) {
					// Landscape Mirror interpolates packed bytes and converts the result directly to uint8.
					return uint8_t(Math::lerp(real_t(p_before), Math::round(source_weight), feather));
				}
				const real_t alpha = feather * _height_region_position_weight(Vector2(p_position) * vertex_metres);
				return uint8_t(Math::round(Math::lerp(real_t(p_before), source_weight, alpha)));
			});
			if (changed_target.has_area()) {
				independent_changed = independent_changed.has_area() ? independent_changed.merge(changed_target) : changed_target;
			}
		}
	}
	if (layered) {
		_refresh_paint_target_cells(independent_changed);
		return independent_changed.has_area();
	}
	const real_t seam = p_smoothing * scale;
	const real_t fine_plane_twice = p_plane_twice * scale;
	const real_t plane = fine_plane_twice * real_t(0.5);
	Vector2i first = source_first;
	Vector2i last = source_last;
	if (forward) {
		first[axis] = MAX(first[axis], int(Math::ceil(plane - seam)));
	} else {
		last[axis] = MIN(last[axis], int(Math::floor(plane + seam)));
	}
	const real_t step = real_t(cell_size) / PAINT_SEGMENTS_PER_CELL;
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Dictionary fine = fine_paint_weights.duplicate();
	const Rect2i changed = edit_paint_area(fine_paint_weights, legacy_paint_weights, Rect2i(first, last - first + Vector2i(1, 1)), coarse_limit,
			[&](Vector2i p_sample, const PaintSample &p_before) -> PaintSample {
				const real_t distance = (p_sample[axis] - plane) * (forward ? 1.0 : -1.0);
				const real_t ratio = real_t(0.5) + distance / (real_t(2) * (seam + scale));
				const real_t blend = Math::abs(distance) <= seam ? real_t(0.5) - real_t(0.5) * Math::cos(Math::PI * ratio) : real_t(1);
				const real_t amount = height_stroke_editor_brush ? blend : blend * _height_region_position_weight(Vector2(p_sample) * step);
				Vector2i reflected = p_sample;
				reflected[axis] = CLAMP(int(Math::round(fine_plane_twice - p_sample[axis])), source_first[axis], source_last[axis]);
				if (rotate) {
					reflected[across] = sum[across] - p_sample[across];
				}
				PaintSample source;
#ifdef TOOLS_ENABLED
				if (resident_mirror) {
					if (!_paint_sample_in_loaded_component(p_sample, PAINT_SEGMENTS_PER_CELL, true)) {
						return p_before;
					}
					for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
						const auto read_source = [&](Vector2i p_at) -> real_t {
							return fine_sample(fine, legacy_paint_weights, p_at, coarse_limit).weights[channel];
						};
						real_t weight;
						if (!source_area.sample(reflected, PAINT_SEGMENTS_PER_CELL, read_source, legacy_source_borders[channel], weight)) {
							return p_before;
						}
						source.weights[channel] = uint8_t(weight);
					}
				} else
#endif
				{
					source = fine_sample(fine, legacy_paint_weights, reflected, coarse_limit);
				}
				real_t result[PAINT_CHANNELS];
				for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
					result[channel] = Math::lerp(real_t(p_before.weights[channel]), real_t(source.weights[channel]), amount);
				}
				return round_paint_weights(result);
			});
	_refresh_edited_paint_samples(changed);
	_refresh_paint_target_cells(independent_changed);
	return changed.has_area() || independent_changed.has_area();
}

bool Terrain::has_paint_at_cell(Vector2i p_cell) const {
	return paint_weights.has(p_cell) || paint_weights.has(p_cell + Vector2i(1, 0)) ||
			paint_weights.has(p_cell + Vector2i(0, 1)) || paint_weights.has(p_cell + Vector2i(1, 1));
}

real_t Terrain::_sample_legacy_paint_target(const Vector2 &p_cell_position, int p_layer) const {
	if (p_layer < 0 || p_layer >= PAINT_LAYER_COUNT) {
		return 0.0;
	}
	if (fine_paint_weights.is_empty() && legacy_paint_weights.is_empty()) {
		return p_layer == 0 ? 1.0 : 0.0;
	}
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2 position = (p_cell_position * PAINT_SEGMENTS_PER_CELL).clamp(Vector2(), Vector2(coarse_limit * FINE_STEP));
	const Vector2i first = position.floor();
	const Vector2 fraction = position - Vector2(first);
	const real_t northwest = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, first, coarse_limit), p_layer);
	if (fraction == Vector2()) {
		return northwest;
	}
	const Vector2i last = (first + Vector2i(1, 1)).min(coarse_limit * FINE_STEP);
	const real_t northeast = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, Vector2i(last.x, first.y), coarse_limit), p_layer);
	const real_t southwest = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, Vector2i(first.x, last.y), coarse_limit), p_layer);
	const real_t southeast = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, last, coarse_limit), p_layer);
	return Math::lerp(Math::lerp(northwest, northeast, fraction.x), Math::lerp(southwest, southeast, fraction.x), fraction.y);
}

real_t Terrain::_sample_foliage_paint_layer(const Vector2 &p_local_xz, int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, PAINT_LAYER_COUNT, 0.0);
	if (!_has_height_data() || !p_local_xz.is_finite()) {
		return 0.0;
	}
	const Vector2 cell_position = p_local_xz / cell_size;
	if (cell_position.x < 0.0 || cell_position.y < 0.0 || cell_position.x > cell_count.x || cell_position.y > cell_count.y) {
		return 0.0;
	}
	if (!paint_target_maps.is_empty()) {
		return _sample_paint_target(get_paint_target_key(p_layer), cell_position);
	}

	// Sample authored layers before the ground shader adds automatic rock and mud.
	const Vector2i cell = Vector2i(cell_position.floor()).min(cell_count - Vector2i(1, 1));
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2i fine_limit = coarse_limit * FINE_STEP;
	const Vector2i mask_origin = cell * PAINT_SEGMENTS_PER_CELL - Vector2i(1, 1);
	if (has_fine_paint_coverage(fine_paint_weights, mask_origin, fine_limit)) {
		const Vector2 position = (cell_position * PAINT_SEGMENTS_PER_CELL).clamp(Vector2(), Vector2(fine_limit));
		const Vector2i first = position.floor();
		const Vector2i last = (first + Vector2i(1, 1)).min(fine_limit);
		const Vector2 fraction = position - Vector2(first);
		const real_t northwest = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, first, coarse_limit), p_layer);
		const real_t northeast = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, Vector2i(last.x, first.y), coarse_limit), p_layer);
		const real_t southwest = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, Vector2i(first.x, last.y), coarse_limit), p_layer);
		const real_t southeast = layer_weight(fine_sample(fine_paint_weights, legacy_paint_weights, last, coarse_limit), p_layer);
		return Math::lerp(Math::lerp(northwest, northeast, fraction.x), Math::lerp(southwest, southeast, fraction.x), fraction.y);
	}

	if (!has_paint_at_cell(cell)) {
		return p_layer == 0 ? 1.0 : 0.0;
	}
	const Vector2 position = (cell_position * SEGMENTS_PER_CELL).clamp(Vector2(), Vector2(coarse_limit));
	const Vector2i first = position.floor();
	const Vector2i last = (first + Vector2i(1, 1)).min(coarse_limit);
	const Vector2 fraction = position - Vector2(first);
	const bool lower = fraction.x + fraction.y > 1.0;
	const real_t corner = layer_weight(read_sample(paint_weights, lower ? last : first, COARSE_BLOCK_SIDE), p_layer);
	const real_t east = layer_weight(read_sample(paint_weights, Vector2i(last.x, first.y), COARSE_BLOCK_SIDE), p_layer);
	const real_t south = layer_weight(read_sample(paint_weights, Vector2i(first.x, last.y), COARSE_BLOCK_SIDE), p_layer);
	const real_t east_weight = lower ? 1.0 - fraction.y : fraction.x;
	const real_t south_weight = lower ? 1.0 - fraction.x : fraction.y;
	return corner * (1.0 - east_weight - south_weight) + east * east_weight + south * south_weight;
}

Color Terrain::get_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample) {
	if (p_sample.x < 0 || p_sample.y < 0) {
		return Color(0, 0, 0, 0);
	}
	const PaintSample sample = read_sample(p_weights, p_sample, COARSE_BLOCK_SIDE);
	return Color::from_rgba8(sample.weights[0], sample.weights[1], sample.weights[2], 0);
}

Color Terrain::_get_coarse_paint_color(const Vector2 &p_sample) const {
	const Vector2i first = p_sample.floor();
	const Vector2i limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2i last = (first + Vector2i(1, 1)).min(limit);
	const Vector2 fraction = p_sample - Vector2(first);
	if (fraction == Vector2()) {
		return get_paint_vertex_color(paint_weights, first);
	}
	const bool lower = fraction.x + fraction.y > 1;
	const real_t east = lower ? 1 - fraction.y : fraction.x;
	const real_t south = lower ? 1 - fraction.x : fraction.y;
	return get_paint_vertex_color(paint_weights, lower ? last : first) * (1 - east - south) +
			get_paint_vertex_color(paint_weights, Vector2i(last.x, first.y)) * east +
			get_paint_vertex_color(paint_weights, Vector2i(first.x, last.y)) * south;
}

Color Terrain::get_filtered_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample, int p_radius, Vector2i p_sample_limit) {
	if (p_weights.is_empty()) {
		return Color(0, 0, 0, 0);
	}
	if (p_radius <= 0) {
		return get_paint_vertex_color(p_weights, p_sample);
	}
	Color weighted(0, 0, 0, 0);
	for (int z = -1; z <= 1; ++z) {
		for (int x = -1; x <= 1; ++x) {
			const Vector2i sample = (p_sample + Vector2i(x, z) * p_radius).clamp(Vector2i(), p_sample_limit);
			weighted += get_paint_vertex_color(p_weights, sample) * float((2 - Math::abs(x)) * (2 - Math::abs(z)));
		}
	}
	return weighted / 16.0f;
}

Ref<Image> Terrain::_stitch_partition_paint(Vector2i p_cell, Ref<Image> p_mask) const {
	if (paint_resolution == 0 || (p_cell.x > 0 && p_cell.y > 0 && p_cell.x + 1 < cell_count.x && p_cell.y + 1 < cell_count.y)) {
		return p_mask;
	}
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	if (!world || !world->get_parent() || !world->has_meta(SNAME("cell_offset"))) {
		return p_mask;
	}
	const Node *level = world->get_parent();
	const Vector2i cell = Vector2i(world->get_meta(SNAME("cell_offset"))) + p_cell;
	const int pitch = paint_resolution;
	const int side = pitch + 3;
	const Vector2i one(1, 1);
	Ref<Image> published;
	bool checked_published = false;
	// Edges provide clamped corner samples at the world boundary. A diagonal
	// partition, if present, then supplies the exact corner instead.
	for (int axes = 1; axes <= 2; ++axes) {
		for (int i = 0; i < level->get_child_count(); ++i) {
			const StreamingWorld *other = Object::cast_to<StreamingWorld>(level->get_child(i));
			if (!other || other == world || !other->has_meta(SNAME("cell_offset")) || other->get_cell_size() != cell_size) {
				continue;
			}
			const Terrain *neighbor = other->get_heightfield_terrain();
			if (!neighbor || neighbor->paint_resolution != pitch || !neighbor->has_terrain()) {
				continue;
			}
			const Vector2i offset = other->get_meta(SNAME("cell_offset"));
			const Vector2i closest = cell.clamp(offset, offset + neighbor->cell_count - one);
			const Vector2i delta = closest - cell;
			if (Math::abs(delta.x) > 1 || Math::abs(delta.y) > 1 || Math::abs(delta.x) + Math::abs(delta.y) != axes ||
					!neighbor->has_terrain_component(closest - offset)) {
				continue;
			}
			const bool resident = neighbor->_has_height_data();
			if (!resident) {
				// Changing the interior of a region must not clamp away its old
				// gutters when a neighboring source is unloaded. No preview disk I/O.
				if (!terrain_save_in_progress) {
					continue;
				}
				if (!checked_published) {
					published = saved_cell_mask(get_cell_scene_path(p_cell), side);
					checked_published = true;
				}
				if (published.is_null()) {
					continue;
				}
			}
			const Vector2i start = (cell - offset) * pitch - one;
			const Vector2i limit = neighbor->cell_count * pitch;
			const Vector2i first(delta.x > 0 ? side - 1 : 0, delta.y > 0 ? side - 1 : 0);
			const Vector2i end(delta.x < 0 ? 1 : side, delta.y < 0 ? 1 : side);
			for (int z = first.y; z < end.y; ++z) {
				for (int x = first.x; x < end.x; ++x) {
					const Vector2i sample = (start + Vector2i(x, z)).clamp(Vector2i(), limit);
					const Color value = resident ? neighbor->_project_paint_targets(Vector2(sample) / pitch) : published->get_pixel(x, z);
					if (p_mask.is_null()) {
						if (value.r == 0 && value.g == 0 && value.b == 0) {
							continue;
						}
						p_mask = Image::create_empty(side, side, false, Image::FORMAT_RGB8);
						ERR_FAIL_COND_V(p_mask.is_null(), Ref<Image>());
						p_mask->fill(Color(0, 0, 0));
					}
					p_mask->set_pixel(x, z, value);
				}
			}
		}
	}
	return p_mask;
}

Ref<Image> Terrain::_make_fine_paint_mask(Vector2i p_cell, bool p_live_upload) const {
	const Vector2i origin = p_cell * PAINT_SEGMENTS_PER_CELL - Vector2i(1, 1);
	const Vector2i coarse_limit(_paint_sample_width() - 1, _paint_sample_depth() - 1);
	const Vector2i limit = coarse_limit * FINE_STEP;
	const bool has_independent = _paint_targets_intersect(Rect2(Vector2(p_cell) - Vector2(0.01, 0.01), Vector2(1.02, 1.02)));
	if (!has_independent && !has_fine_paint_coverage(fine_paint_weights, origin, limit)) {
		return _stitch_partition_paint(p_cell, Ref<Image>());
	}
	if (has_independent && (paint_resolution > 0 || !has_fine_paint_coverage(fine_paint_weights, origin, limit))) {
		const int pitch = get_paint_segments_per_cell();
		const int side = pitch + 3;
		const Vector2i start = p_cell * pitch - Vector2i(1, 1);
		const Vector2i last = cell_count * pitch;
		// RenderingDevice expands RGB8 to RGBA8 before every texture upload.
		// Write those four bytes directly for live edits. Bakes stay RGB8.
		const int stride = p_live_upload ? 4 : PAINT_CHANNELS;
		const Image::Format format = p_live_upload ? Image::FORMAT_RGBA8 : Image::FORMAT_RGB8;
		PackedByteArray projected_pixels;
		ERR_FAIL_COND_V(projected_pixels.resize_initialized(side * side * stride) != OK, Ref<Image>());
		uint8_t *projected_data = projected_pixels.ptrw();
		// Aligned targets need only one lookup per sparse block, including
		// when a saved palette explicitly specifies No Weight Blending.
		if (paint_resolution > 0 && paint_target_segments == pitch && legacy_paint_weights.is_empty() && fine_paint_weights.is_empty()) {
			const bool configured = !paint_target_groups.is_empty() || !paint_target_blend_modes.is_empty();
			const bool explicit_base = configured && paint_target_maps.has(get_paint_target_key(0));
			const int channel_count = explicit_base ? PAINT_LAYER_COUNT : PAINT_CHANNELS;
			Dictionary layers[PAINT_LAYER_COUNT];
			StringName groups[PAINT_LAYER_COUNT];
			for (int channel = 0; channel < channel_count; ++channel) {
				const StringName key = get_paint_target_key(channel == PAINT_CHANNELS ? 0 : channel + 1);
				if (channel != PAINT_CHANNELS && is_deleted_paint_target(key)) {
					continue;
				}
				layers[channel] = paint_target_maps.get(key, Dictionary());
				// Advanced groups have already been normalized by the edit stack.
				if (configured && (paint_edit_layer_base == 0 || get_paint_target_blend_mode(key) != PAINT_BLEND_ADVANCED)) {
					groups[channel] = _paint_blend_group_key(key);
				}
			}
			CrimsonTerrainPaintProjection projection;
			projection.set_groups(groups);
			// Split clamped world gutters into single rows/columns so they
			// repeat the adjacent boundary sample.
			for (int z = 0; z < side;) {
				const int world_z = start.y + z;
				const int row = CLAMP(world_z, 0, last.y);
				const int rows = row != world_z ? 1 : MIN(side - z, MIN(FINE_BLOCK_SIDE - row % FINE_BLOCK_SIDE, last.y - row + 1));
				for (int x = 0; x < side;) {
					const int world_x = start.x + x;
					const Vector2i point(CLAMP(world_x, 0, last.x), row);
					const Vector2i local = point % FINE_BLOCK_SIDE;
					const int span = point.x != world_x ? 1 : MIN(side - x, MIN(FINE_BLOCK_SIDE - local.x, last.x - point.x + 1));
					const uint8_t *channels[PAINT_LAYER_COUNT] = {};
					PackedByteArray blocks[PAINT_LAYER_COUNT];
					for (int c = 0; c < channel_count; ++c) {
						const Variant *entry = layers[c].getptr(point / FINE_BLOCK_SIDE);
						if (entry) {
							blocks[c] = *entry;
							channels[c] = blocks[c].ptr() + local.y * FINE_BLOCK_SIDE + local.x;
						}
					}
					if (!channels[0] && !channels[1] && !channels[2]) {
						x += span;
						continue;
					}
					for (int dz = 0; dz < rows; ++dz) {
						uint8_t *pixel = projected_data + ((z + dz) * side + x) * stride;
						const int offset = dz * FINE_BLOCK_SIDE;
						for (int i = offset; i < offset + span; ++i) {
							const int red = channels[0] ? channels[0][i] : 0;
							const int green = channels[1] ? channels[1][i] : 0;
							const int blue = channels[2] ? channels[2][i] : 0;
							if (configured) {
								// Missing blocks of an explicit base inherit full base coverage.
								const int base = channels[3] ? channels[3][i] : (explicit_base ? MAX_WEIGHT : 0);
								projection.write(pixel, red, green, blue, base);
								pixel += stride;
								continue;
							}
							// Preserve integer rounding for palettes without blend metadata.
							const int total = red + green + blue;
							if (total <= MAX_WEIGHT) {
								*pixel++ = red;
								*pixel++ = green;
								*pixel++ = blue;
							} else {
								const int first = (red * MAX_WEIGHT + total / 2) / total;
								const int second = ((red + green) * MAX_WEIGHT + total / 2) / total;
								*pixel++ = first;
								*pixel++ = second - first;
								*pixel++ = MAX_WEIGHT - second;
							}
							pixel += stride - PAINT_CHANNELS;
						}
					}
					x += span;
				}
				z += rows;
			}
			return _stitch_partition_paint(p_cell, Image::create_from_data(side, side, false, format, projected_pixels));
		}
		for (int z = 0; z < side; ++z) {
			for (int x = 0; x < side; ++x) {
				const Vector2i point = (start + Vector2i(x, z)).clamp(Vector2i(), last);
				const Color projected = _project_paint_targets(Vector2(point) / pitch);
				for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
					*projected_data++ = uint8_t(Math::round(projected[channel] * MAX_WEIGHT));
				}
				projected_data += stride - PAINT_CHANNELS;
			}
		}
		return _stitch_partition_paint(p_cell, Image::create_from_data(side, side, false, format, projected_pixels));
	}

	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize_initialized(MASK_SIDE * MASK_SIDE * PAINT_CHANNELS) != OK, Ref<Image>());
	uint8_t *destination = pixels.ptrw();
	for (int z = 0; z < MASK_SIDE; ++z) {
		const int row = CLAMP(origin.y + z, 0, limit.y);
		for (int x = 0; x < MASK_SIDE;) {
			const int world_x = origin.x + x;
			const Vector2i point(CLAMP(world_x, 0, limit.x), row);
			if (has_independent) {
				const Color projected = _project_paint_targets(point);
				for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
					*destination++ = uint8_t(Math::round(projected[channel] * MAX_WEIGHT));
				}
				++x;
				continue;
			}
			const Vector2i local = point % FINE_BLOCK_SIDE;
			const int span = point.x != world_x ? 1 : MIN(MASK_SIDE - x, MIN(FINE_BLOCK_SIDE - local.x, limit.x - point.x + 1));
			const PackedByteArray bytes = get_block(fine_paint_weights, point / FINE_BLOCK_SIDE);
			if (!bytes.is_empty()) {
				std::memcpy(destination, bytes.ptr() + paint_offset(local, FINE_BLOCK_SIDE), span * PAINT_CHANNELS);
			} else if (!legacy_paint_weights.is_empty()) {
				for (int offset = 0; offset < span; ++offset) {
					const PaintSample sample = legacy_sample(legacy_paint_weights, point + Vector2i(offset, 0), coarse_limit);
					std::memcpy(destination + offset * PAINT_CHANNELS, sample.weights, PAINT_CHANNELS);
				}
			}
			destination += span * PAINT_CHANNELS;
			x += span;
		}
	}
	return Image::create_from_data(MASK_SIDE, MASK_SIDE, false, Image::FORMAT_RGB8, pixels);
}

void Terrain::configure_fine_paint_material(const Ref<ShaderMaterial> &p_material, const Ref<Image> &p_mask, Vector2i p_cell, int p_cell_size) {
	ERR_FAIL_COND(p_material.is_null() || p_mask.is_null() || p_mask->get_width() < 4 || p_mask->get_width() != p_mask->get_height() ||
			(p_mask->get_format() != Image::FORMAT_RGB8 && p_mask->get_format() != Image::FORMAT_RGBA8) || p_cell_size < 1);
	Ref<ImageTexture> texture = p_material->get_shader_parameter(SNAME("fine_paint_mask"));
	const int side = p_mask->get_width();
	if (texture.is_valid() && texture->get_width() == side && texture->get_format() == p_mask->get_format()) {
		texture->update(p_mask);
	} else {
		texture = ImageTexture::create_from_image(p_mask);
	}
	const real_t scale = real_t(side - 3) / (real_t(side) * p_cell_size);
	const Vector2 offset = Vector2(1.5, 1.5) / side - Vector2(p_cell) * p_cell_size * scale;
	set_crimson_terrain_fine_paint_parameters(p_material, texture, Vector4(scale, scale, offset.x, offset.y));
}

#ifdef TOOLS_ENABLED
void Terrain::_set_preview_cell_ground_material(Vector2i p_cell, MeshInstance3D *p_preview, bool p_update_slope) const {
	const Ref<Image> mask = _make_fine_paint_mask(p_cell);
	Ref<ShaderMaterial> material = p_preview->get_material_override();
	if (material.is_null()) {
		material = _get_ground_material()->duplicate();
		p_preview->set_material_override(material);
		p_update_slope = true;
	}
	if (p_update_slope) {
		set_crimson_terrain_slope_mask(material, _make_auto_slope_mask(p_cell), p_cell, cell_size);
	}
	if (mask.is_valid()) {
		configure_fine_paint_material(material, mask, p_cell, cell_size);
	} else {
		material->set_shader_parameter(SNAME("fine_paint_enabled"), false);
		material->set_shader_parameter(SNAME("fine_paint_mask"), Variant());
	}
	configure_named_paint_material(material, Rect2i(p_cell, Vector2i(1, 1)), get_paint_segments_per_cell());
}

void Terrain::_update_fine_paint_previews() {
	StreamingWorld *world = sculpt_session ? Object::cast_to<StreamingWorld>(get_parent()) : nullptr;
	for (const Vector2i &cell : pending_fine_paint_previews) {
		if (world && has_terrain_component(cell)) {
			world->refresh_paint_cell(cell, _make_fine_paint_mask(cell, world->has_meta(SNAME("creation_kit_preview"))), paint_weights);
		}
		if (MeshInstance3D *const *preview = preview_cells.getptr(cell)) {
			_set_preview_cell_ground_material(cell, *preview, false);
			const Ref<ShaderMaterial> material = (*preview)->get_material_override();
			if (!bool(material->get_shader_parameter(SNAME("fine_paint_enabled")))) {
				(*preview)->set_mesh(_make_tile_mesh(cell));
			}
			if (landscape_visualization_mode != LandscapeVisualizationMode::SURFACE) {
				_apply_landscape_visualization(*preview, Rect2i(cell, Vector2i(1, 1)), height_segments_per_cell);
			}
		}
	}
	pending_fine_paint_previews.clear();
	if (world) {
		world->flush_terrain_edits();
	}
}

void Terrain::_refresh_fine_paint_materials() const {
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		const Ref<ShaderMaterial> material = entry.value->get_material_override();
		if (material.is_valid()) {
			configure_ground_material(material);
			configure_named_paint_material(material, Rect2i(entry.key, Vector2i(1, 1)), get_paint_segments_per_cell());
		}
	}
}
#endif
