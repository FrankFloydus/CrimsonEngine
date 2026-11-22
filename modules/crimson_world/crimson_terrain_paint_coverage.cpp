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

#include "core/io/image.h"
#include "core/object/callable_mp.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr int COARSE_BLOCK_SIDE = CrimsonTerrain::SEGMENTS_PER_CELL;
constexpr int FINE_BLOCK_SIDE = 64;
constexpr int FINE_STEP = CrimsonTerrain::PAINT_SEGMENTS_PER_CELL / CrimsonTerrain::SEGMENTS_PER_CELL;
constexpr int MASK_SIDE = CrimsonTerrain::PAINT_SEGMENTS_PER_CELL + 3;
constexpr int PAINT_CHANNELS = CrimsonTerrain::PAINT_LAYER_COUNT - 1;
constexpr int MAX_WEIGHT = 255;

struct PaintSample {
	uint8_t weights[PAINT_CHANNELS] = {};
};

static_assert(sizeof(PaintSample) == PAINT_CHANNELS);
static_assert(CrimsonTerrain::PAINT_SEGMENTS_PER_CELL % FINE_BLOCK_SIDE == 0);
static_assert(CrimsonTerrain::PAINT_SEGMENTS_PER_CELL % CrimsonTerrain::SEGMENTS_PER_CELL == 0);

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
	if (bytes.is_empty()) {
		return legacy_sample(p_legacy, p_coord, p_coarse_limit);
	}
	PaintSample sample;
	std::memcpy(sample.weights, bytes.ptr() + paint_offset(p_coord % FINE_BLOCK_SIDE, FINE_BLOCK_SIDE), PAINT_CHANNELS);
	return sample;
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

bool paint_sample(uint8_t *r_sample, int p_layer, int p_amount, int p_target) {
	int weights[CrimsonTerrain::PAINT_LAYER_COUNT] = {
		MAX_WEIGHT - int(r_sample[0]) - r_sample[1] - r_sample[2],
		r_sample[0],
		r_sample[1],
		r_sample[2],
	};
	const int current = weights[p_layer];
	const int increase = MIN(p_target - current, p_amount);
	if (increase <= 0) {
		return false;
	}
	const int remaining = MAX_WEIGHT - current;
	const int next_remaining = remaining - increase;
	int unscaled_total = 0;
	int scaled_total = 0;
	// Round cumulative weights to keep exactly 255 units after quantization.
	for (int layer = 0; layer < CrimsonTerrain::PAINT_LAYER_COUNT; ++layer) {
		if (layer == p_layer) {
			weights[layer] += increase;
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
} // namespace

Dictionary CrimsonTerrain::get_paint_weights() const {
	// Packed blocks are copy-on-write, so an undo snapshot shares untouched blocks.
	if (fine_paint_weights.is_empty()) {
		return paint_weights.duplicate();
	}
	Dictionary state;
	state[SNAME("coarse")] = paint_weights.duplicate();
	state[SNAME("fine")] = fine_paint_weights.duplicate();
	state[SNAME("legacy")] = legacy_paint_weights.duplicate();
	return state;
}

void CrimsonTerrain::_load_paint_weights(const Ref<Image> &p_heightfield) {
	const Dictionary stored = p_heightfield->get_meta(SNAME("terrain_paint_weights"), Dictionary());
	const Dictionary fine = p_heightfield->get_meta(SNAME("terrain_fine_paint_weights"), Dictionary());
	const Dictionary legacy = p_heightfield->get_meta(SNAME("terrain_legacy_paint_weights"), fine.is_empty() ? stored : Dictionary());
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);
	Dictionary validated_coarse;
	Dictionary validated_fine;
	Dictionary validated_legacy;
	ERR_FAIL_COND_MSG(!validate_paint_blocks(stored, limit, COARSE_BLOCK_SIDE, false, validated_coarse) ||
					!validate_paint_blocks(fine, limit * FINE_STEP, FINE_BLOCK_SIDE, true, validated_fine) ||
					!validate_paint_blocks(legacy, limit, COARSE_BLOCK_SIDE, false, validated_legacy),
			"Terrain paint data has an invalid block.");
	paint_weights = validated_coarse;
	fine_paint_weights = validated_fine;
	legacy_paint_weights = validated_legacy;
}

void CrimsonTerrain::_clip_paint_weights() {
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);
	paint_weights = clip_paint_blocks(paint_weights, limit, COARSE_BLOCK_SIDE, false);
	legacy_paint_weights = clip_paint_blocks(legacy_paint_weights, limit, COARSE_BLOCK_SIDE, false);
	fine_paint_weights = clip_paint_blocks(fine_paint_weights, limit * FINE_STEP, FINE_BLOCK_SIDE, !legacy_paint_weights.is_empty());
}

void CrimsonTerrain::_collect_painted_cells(const Rect2i &p_samples, HashSet<Vector2i> &r_cells) const {
	// A sample on a cell edge belongs to the meshes on both sides.
	const Vector2i first = (p_samples.position - Vector2i(1, 1)).max(Vector2i()) / SEGMENTS_PER_CELL;
	const Vector2i last = ((p_samples.get_end() - Vector2i(1, 1)) / SEGMENTS_PER_CELL).min(cell_count - Vector2i(1, 1));
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			r_cells.insert(Vector2i(x, z));
		}
	}
}

void CrimsonTerrain::_update_painted_cells(const HashSet<Vector2i> &p_cells) {
	if (p_cells.is_empty()) {
		return;
	}
#ifdef TOOLS_ENABLED
	const bool already_queued = !pending_fine_paint_previews.is_empty();
#endif
	for (const Vector2i &cell : p_cells) {
		dirty_cells.insert(cell);
#ifdef TOOLS_ENABLED
		if (preview_cells.has(cell)) {
			pending_fine_paint_previews.insert(cell);
		}
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
#endif
	}
#ifdef TOOLS_ENABLED
	if (!already_queued && !pending_fine_paint_previews.is_empty()) {
		callable_mp(this, &CrimsonTerrain::_update_fine_paint_previews).call_deferred();
	}
#endif
	emit_signal(SNAME("terrain_edited"));
}

void CrimsonTerrain::set_paint_weights(const Dictionary &p_weights) {
	ERR_FAIL_COND(!_has_height_data());
	const bool has_fine_state = p_weights.has(SNAME("fine"));
	const Dictionary coarse = has_fine_state ? Dictionary(p_weights.get(SNAME("coarse"), Dictionary())) : p_weights;
	const Dictionary fine = p_weights.get(SNAME("fine"), Dictionary());
	const Dictionary legacy = has_fine_state ? Dictionary(p_weights.get(SNAME("legacy"), Dictionary())) : coarse;
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);

	Dictionary next_coarse;
	Dictionary next_fine;
	Dictionary next_legacy;
	ERR_FAIL_COND_MSG(!validate_paint_blocks(coarse, limit, COARSE_BLOCK_SIDE, false, next_coarse, &paint_weights) ||
					!validate_paint_blocks(fine, limit * FINE_STEP, FINE_BLOCK_SIDE, true, next_fine, &fine_paint_weights) ||
					!validate_paint_blocks(legacy, limit, COARSE_BLOCK_SIDE, false, next_legacy, &legacy_paint_weights),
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
	paint_weights = next_coarse;
	fine_paint_weights = next_fine;
	legacy_paint_weights = next_legacy;
	_update_painted_cells(changed);
}

void CrimsonTerrain::_update_coarse_paint(const Rect2i &p_changed_samples) {
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);
	const Vector2i border(FINE_STEP / 2, FINE_STEP / 2);
	const Vector2i first = (p_changed_samples.position - border).max(Vector2i()) / FINE_STEP;
	const Vector2i last = ((p_changed_samples.get_end() + border) / FINE_STEP).min(limit);
	const Vector2i first_block = first / COARSE_BLOCK_SIDE;
	const Vector2i last_block = last / COARSE_BLOCK_SIDE;
	const Vector2i fine_limit = limit * FINE_STEP;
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
					int sum[PAINT_CHANNELS] = {};
					// Average coverage around the coarse vertex for overview and distant terrain.
					for (int dz = -FINE_STEP / 2; dz < FINE_STEP / 2; ++dz) {
						for (int dx = -FINE_STEP / 2; dx < FINE_STEP / 2; ++dx) {
							const PaintSample sample = fine_sample(fine_paint_weights, legacy_paint_weights, (center + Vector2i(dx, dz)).clamp(Vector2i(), fine_limit), limit);
							for (int channel = 0; channel < PAINT_CHANNELS; ++channel) {
								sum[channel] += sample.weights[channel];
							}
						}
					}
					uint8_t *destination = block_pixels + paint_offset(point - start, COARSE_BLOCK_SIDE);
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

void CrimsonTerrain::apply_paint_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_opacity, int p_layer) {
	ERR_FAIL_INDEX(p_layer, PAINT_LAYER_COUNT);
	if (!_has_height_data() || p_radius <= 0 || p_strength <= 0 || p_opacity <= 0 ||
			!Math::is_finite(p_radius) || !Math::is_finite(p_strength) || !Math::is_finite(p_falloff) || !Math::is_finite(p_opacity)) {
		return;
	}
	const Vector3 local = to_local(p_global_hit);
	const real_t samples_per_meter = real_t(PAINT_SEGMENTS_PER_CELL) / cell_size;
	const Vector2 center(local.x * samples_per_meter, local.z * samples_per_meter);
	const real_t radius = p_radius * samples_per_meter;
	if (!center.is_finite() || !Math::is_finite(radius) || radius <= 0) {
		return;
	}

	const Vector2i coarse_limit(_sample_width() - 1, _sample_depth() - 1);
	const Vector2i limit = coarse_limit * FINE_STEP;
	const Vector2 clamped_center = center.clamp(Vector2(), Vector2(limit));
	if (clamped_center.distance_squared_to(center) > radius * radius) {
		return;
	}
	const Vector2i first = clamped_center.round();
	const Vector2i min_sample = (center - Vector2(radius, radius)).ceil().clamp(Vector2(), Vector2(limit));
	const Vector2i max_sample = (center + Vector2(radius, radius)).floor().clamp(Vector2(), Vector2(limit));
	const bool single_sample = center.distance_to(Vector2(first)) > radius;
	const Vector2i from = single_sample ? first : min_sample;
	const Vector2i to = single_sample ? first : max_sample;
	const real_t opacity = CLAMP(p_opacity * MAX_WEIGHT, real_t(1), real_t(MAX_WEIGHT));
	const real_t amount = CLAMP(p_strength * MAX_WEIGHT, real_t(1), real_t(MAX_WEIGHT));
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	const real_t radius_squared = radius * radius;
	Vector2i changed_first = limit;
	Vector2i changed_last(-1, -1);
	const Vector2i first_block = from / FINE_BLOCK_SIDE;
	const Vector2i last_block = to / FINE_BLOCK_SIDE;
	for (int by = first_block.y; by <= last_block.y; ++by) {
		for (int bx = first_block.x; bx <= last_block.x; ++bx) {
			const Vector2i block(bx, by);
			const Vector2i start = block * FINE_BLOCK_SIDE;
			const Vector2i low = start.max(from);
			const Vector2i high = (start + Vector2i(FINE_BLOCK_SIDE - 1, FINE_BLOCK_SIDE - 1)).min(to);
			PackedByteArray bytes = get_block(fine_paint_weights, block);
			if (bytes.is_empty()) {
				if (p_layer == 0 && legacy_paint_weights.is_empty()) {
					continue;
				}
				ERR_CONTINUE(bytes.resize_initialized(block_bytes(FINE_BLOCK_SIDE)) != OK);
				if (!legacy_paint_weights.is_empty()) {
					uint8_t *block_pixels = bytes.ptrw();
					const Vector2i end = (start + Vector2i(FINE_BLOCK_SIDE - 1, FINE_BLOCK_SIDE - 1)).min(limit);
					for (int y = start.y; y <= end.y; ++y) {
						for (int x = start.x; x <= end.x; ++x) {
							const Vector2i point(x, y);
							const PaintSample sample = legacy_sample(legacy_paint_weights, point, coarse_limit);
							std::memcpy(block_pixels + paint_offset(point - start, FINE_BLOCK_SIDE), sample.weights, PAINT_CHANNELS);
						}
					}
				}
			}
			uint8_t *block_pixels = bytes.ptrw();
			bool changed = false;
			for (int y = low.y; y <= high.y; ++y) {
				for (int x = low.x; x <= high.x; ++x) {
					const Vector2i point(x, y);
					const real_t distance_squared = single_sample ? 0.0 : center.distance_squared_to(Vector2(point));
					if (distance_squared > radius_squared) {
						continue;
					}
					const real_t coverage = falloff > 0 ? Math::smoothstep(real_t(0), falloff, 1 - Math::sqrt(distance_squared) / radius) : real_t(1);
					// Restore targets the automatic base and fades by reducing brush strength.
					const int target = Math::round(opacity * (p_layer == 0 ? real_t(1) : coverage));
					if (paint_sample(block_pixels + paint_offset(point - start, FINE_BLOCK_SIDE), p_layer, Math::round(amount * coverage), target)) {
						changed = true;
						changed_first = changed_first.min(point);
						changed_last = changed_last.max(point);
					}
				}
			}
			if (changed) {
				if (!legacy_paint_weights.is_empty() || nonzero_paint(bytes)) {
					fine_paint_weights[block] = bytes;
				} else {
					fine_paint_weights.erase(block);
				}
			}
		}
	}
	if (changed_last.x >= 0) {
		const Rect2i changed_samples(changed_first, changed_last - changed_first + Vector2i(1, 1));
		_update_coarse_paint(changed_samples);
		HashSet<Vector2i> changed;
		const Vector2i coarse_from = (changed_first - Vector2i(FINE_STEP, FINE_STEP)).max(Vector2i()) / FINE_STEP;
		const Vector2i coarse_to = ((changed_last + Vector2i(FINE_STEP, FINE_STEP)) / FINE_STEP).min(coarse_limit);
		_collect_painted_cells(Rect2i(coarse_from, coarse_to - coarse_from + Vector2i(1, 1)), changed);
		_update_painted_cells(changed);
	}
}

bool CrimsonTerrain::has_paint_at_cell(Vector2i p_cell) const {
	return paint_weights.has(p_cell) || paint_weights.has(p_cell + Vector2i(1, 0)) ||
			paint_weights.has(p_cell + Vector2i(0, 1)) || paint_weights.has(p_cell + Vector2i(1, 1));
}

Color CrimsonTerrain::get_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample) {
	if (p_sample.x < 0 || p_sample.y < 0) {
		return Color(0, 0, 0, 0);
	}
	const PaintSample sample = read_sample(p_weights, p_sample, COARSE_BLOCK_SIDE);
	return Color::from_rgba8(sample.weights[0], sample.weights[1], sample.weights[2], 0);
}

Color CrimsonTerrain::get_filtered_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample, int p_radius, Vector2i p_sample_limit) {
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

Ref<Image> CrimsonTerrain::_make_fine_paint_mask(Vector2i p_cell) const {
	if (fine_paint_weights.is_empty()) {
		return Ref<Image>();
	}
	const Vector2i origin = p_cell * PAINT_SEGMENTS_PER_CELL - Vector2i(1, 1);
	const Vector2i coarse_limit(_sample_width() - 1, _sample_depth() - 1);
	const Vector2i limit = coarse_limit * FINE_STEP;
	const Vector2i first = origin.max(Vector2i()) / FINE_BLOCK_SIDE;
	const Vector2i last = (origin + Vector2i(MASK_SIDE - 1, MASK_SIDE - 1)).min(limit) / FINE_BLOCK_SIDE;
	bool has_fine = false;
	for (int z = first.y; z <= last.y && !has_fine; ++z) {
		for (int x = first.x; x <= last.x && !has_fine; ++x) {
			has_fine = fine_paint_weights.has(Vector2i(x, z));
		}
	}
	if (!has_fine) {
		return Ref<Image>();
	}

	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize_initialized(MASK_SIDE * MASK_SIDE * PAINT_CHANNELS) != OK, Ref<Image>());
	uint8_t *destination = pixels.ptrw();
	for (int z = 0; z < MASK_SIDE; ++z) {
		const int row = CLAMP(origin.y + z, 0, limit.y);
		for (int x = 0; x < MASK_SIDE;) {
			const int world_x = origin.x + x;
			const Vector2i point(CLAMP(world_x, 0, limit.x), row);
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

void CrimsonTerrain::configure_fine_paint_material(const Ref<ShaderMaterial> &p_material, const Ref<Image> &p_mask, Vector2i p_cell, int p_cell_size) {
	ERR_FAIL_COND(p_material.is_null() || p_mask.is_null() || p_mask->get_width() != MASK_SIDE || p_mask->get_height() != MASK_SIDE ||
			p_mask->get_format() != Image::FORMAT_RGB8 || p_cell_size < 1);
	Ref<ImageTexture> texture = p_material->get_shader_parameter(SNAME("fine_paint_mask"));
	if (texture.is_valid()) {
		texture->update(p_mask);
	} else {
		texture = ImageTexture::create_from_image(p_mask);
		p_material->set_shader_parameter(SNAME("fine_paint_mask"), texture);
	}
	const real_t scale = real_t(PAINT_SEGMENTS_PER_CELL) / (real_t(MASK_SIDE) * p_cell_size);
	const Vector2 offset = Vector2(1.5, 1.5) / MASK_SIDE - Vector2(p_cell) * p_cell_size * scale;
	p_material->set_shader_parameter(SNAME("fine_paint_uv"), Vector4(scale, scale, offset.x, offset.y));
	p_material->set_shader_parameter(SNAME("fine_paint_enabled"), true);
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::_set_preview_cell_paint_material(Vector2i p_cell, MeshInstance3D *p_preview) const {
	const Ref<Image> mask = _make_fine_paint_mask(p_cell);
	if (mask.is_null()) {
		p_preview->set_material_override(Ref<Material>());
		return;
	}
	Ref<ShaderMaterial> material = p_preview->get_material_override();
	if (material.is_null()) {
		material = _get_ground_material()->duplicate();
		p_preview->set_material_override(material);
	}
	configure_fine_paint_material(material, mask, p_cell, cell_size);
}

void CrimsonTerrain::_update_fine_paint_previews() {
	for (const Vector2i &cell : pending_fine_paint_previews) {
		if (MeshInstance3D *const *preview = preview_cells.getptr(cell)) {
			_set_preview_cell_paint_material(cell, *preview);
			if ((*preview)->get_material_override().is_null()) {
				(*preview)->set_mesh(_make_tile_mesh(cell));
			}
		}
	}
	pending_fine_paint_previews.clear();
}

void CrimsonTerrain::_refresh_fine_paint_materials() const {
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		const Ref<ShaderMaterial> material = entry.value->get_material_override();
		if (material.is_valid()) {
			configure_ground_material(material);
		}
	}
}
#endif
