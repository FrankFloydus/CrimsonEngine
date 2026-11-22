/**************************************************************************/
/*  crimson_terrain_paint.cpp                                             */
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
#include "crimson_terrain_ground_material.h"

#include "core/io/image.h"
#include "core/object/class_db.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr int PAINT_BLOCK_SIDE = CrimsonTerrain::SEGMENTS_PER_CELL;
constexpr int PAINT_CHANNELS = CrimsonTerrain::PAINT_LAYER_COUNT - 1;
constexpr int PAINT_BLOCK_BYTES = PAINT_BLOCK_SIDE * PAINT_BLOCK_SIDE * PAINT_CHANNELS;
constexpr int MAX_WEIGHT = 255;

int paint_sample_offset(Vector2i p_in_block) {
	return (p_in_block.y * PAINT_BLOCK_SIDE + p_in_block.x) * PAINT_CHANNELS;
}

bool valid_paint_block(Vector2i p_block, const PackedByteArray &p_bytes, Vector2i p_limit, bool &r_has_paint) {
	r_has_paint = false;
	if (p_block.x < 0 || p_block.y < 0 || p_block.x > p_limit.x / PAINT_BLOCK_SIDE || p_block.y > p_limit.y / PAINT_BLOCK_SIDE || p_bytes.size() != PAINT_BLOCK_BYTES) {
		return false;
	}
	const Vector2i block_start = p_block * PAINT_BLOCK_SIDE;
	const uint8_t *sample = p_bytes.ptr();
	for (int y = 0; y < PAINT_BLOCK_SIDE; ++y) {
		for (int x = 0; x < PAINT_BLOCK_SIDE; ++x, sample += PAINT_CHANNELS) {
			const int overlay = int(sample[0]) + sample[1] + sample[2];
			if (overlay == 0) {
				continue;
			}
			if (overlay > MAX_WEIGHT || block_start.x + x > p_limit.x || block_start.y + y > p_limit.y) {
				return false;
			}
			r_has_paint = true;
		}
	}
	return true;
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

void CrimsonTerrain::_bind_terrain_paint_methods() {
	ClassDB::bind_method(D_METHOD("get_paint_weights"), &CrimsonTerrain::get_paint_weights);
	ClassDB::bind_method(D_METHOD("set_paint_weights", "weights"), &CrimsonTerrain::set_paint_weights);
	ClassDB::bind_method(D_METHOD("apply_paint_brush", "global_hit", "radius", "strength", "falloff", "opacity", "layer"), &CrimsonTerrain::apply_paint_brush);
	ClassDB::bind_method(D_METHOD("get_paint_layer_texture", "layer"), &CrimsonTerrain::get_paint_layer_texture);
	ClassDB::bind_method(D_METHOD("set_paint_layer_texture", "layer", "texture"), &CrimsonTerrain::set_paint_layer_texture);
	ClassDB::bind_method(D_METHOD("_get_paint_layer_textures"), &CrimsonTerrain::_get_paint_layer_textures);
	ClassDB::bind_method(D_METHOD("_set_paint_layer_textures", "textures"), &CrimsonTerrain::_set_paint_layer_textures);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "paint_layer_textures", PROPERTY_HINT_ARRAY_TYPE, "Texture2D", PROPERTY_USAGE_STORAGE), "_set_paint_layer_textures", "_get_paint_layer_textures");
	ADD_SIGNAL(MethodInfo("paint_layers_changed"));
}

Dictionary CrimsonTerrain::get_paint_weights() const {
	// The dictionary must be copied for undo, but packed blocks are copy-on-write.
	return paint_weights.duplicate();
}

void CrimsonTerrain::_load_paint_weights(const Ref<Image> &p_heightfield) {
	const Dictionary stored = p_heightfield->get_meta(SNAME("terrain_paint_weights"), Dictionary());
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);
	Dictionary validated;
	for (const KeyValue<Variant, Variant> &entry : stored) {
		ERR_FAIL_COND_MSG(entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_BYTE_ARRAY, "Terrain paint data has an invalid block.");
		bool has_paint = false;
		ERR_FAIL_COND_MSG(!valid_paint_block(entry.key, entry.value, limit, has_paint), "Terrain paint data has an invalid block.");
		if (has_paint) {
			validated[entry.key] = entry.value;
		}
	}
	paint_weights = validated;
}

void CrimsonTerrain::_clip_paint_weights() {
	const Rect2i bounds(Vector2i(), Vector2i(_sample_width(), _sample_depth()));
	Dictionary clipped;
	for (const KeyValue<Variant, Variant> &entry : paint_weights) {
		const Vector2i block = entry.key;
		const Rect2i full_region(block * PAINT_BLOCK_SIDE, Vector2i(PAINT_BLOCK_SIDE, PAINT_BLOCK_SIDE));
		const Rect2i keep = bounds.intersection(full_region);
		if (!keep.has_area()) {
			continue;
		}
		if (keep == full_region) {
			clipped[entry.key] = entry.value;
			continue;
		}
		PackedByteArray bytes = entry.value;
		uint8_t *block_data = bytes.ptrw();
		for (int y = 0; y < PAINT_BLOCK_SIDE; ++y) {
			const int keep_width = y < keep.size.y ? keep.size.x : 0;
			std::memset(block_data + paint_sample_offset(Vector2i(keep_width, y)), 0, (PAINT_BLOCK_SIDE - keep_width) * PAINT_CHANNELS);
		}
		if (std::any_of(bytes.begin(), bytes.end(), [](uint8_t p_weight) { return p_weight != 0; })) {
			clipped[entry.key] = bytes;
		}
	}
	paint_weights = clipped;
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
	for (const Vector2i &cell : p_cells) {
		dirty_cells.insert(cell);
		if (preview_cells.has(cell)) {
			_refresh_preview_cell(cell);
		}
#ifdef TOOLS_ENABLED
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
#endif
	}
	emit_signal(SNAME("terrain_edited"));
}

void CrimsonTerrain::set_paint_weights(const Dictionary &p_weights) {
	ERR_FAIL_COND(!_has_height_data());
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);
	const Vector2i block_size(PAINT_BLOCK_SIDE, PAINT_BLOCK_SIDE);
	HashSet<Vector2i> changed;
	Dictionary next;
	for (const KeyValue<Variant, Variant> &entry : p_weights) {
		ERR_FAIL_COND(entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_BYTE_ARRAY);
		const Vector2i block = entry.key;
		const PackedByteArray bytes = entry.value;
		if (const Variant *previous = paint_weights.getptr(block)) {
			const PackedByteArray previous_bytes = *previous;
			if (previous_bytes.ptr() == bytes.ptr() || previous_bytes == bytes) {
				next[block] = entry.value;
				continue;
			}
		}
		bool has_paint = false;
		ERR_FAIL_COND(!valid_paint_block(block, bytes, limit, has_paint));
		if (has_paint) {
			next[block] = entry.value;
			_collect_painted_cells(Rect2i(block * PAINT_BLOCK_SIDE, block_size), changed);
		}
	}
	for (const KeyValue<Variant, Variant> &entry : paint_weights) {
		if (!next.has(entry.key)) {
			const Vector2i block = entry.key;
			_collect_painted_cells(Rect2i(block * PAINT_BLOCK_SIDE, block_size), changed);
		}
	}
	paint_weights = next;
	_update_painted_cells(changed);
}

void CrimsonTerrain::apply_paint_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_opacity, int p_layer) {
	ERR_FAIL_INDEX(p_layer, PAINT_LAYER_COUNT);
	if (!_has_height_data() || p_radius <= 0 || p_strength <= 0 || p_opacity <= 0 ||
			!Math::is_finite(p_radius) || !Math::is_finite(p_strength) || !Math::is_finite(p_falloff) || !Math::is_finite(p_opacity)) {
		return;
	}
	const Vector3 local = to_local(p_global_hit);
	if (!local.is_finite()) {
		return;
	}
	const real_t samples_per_meter = real_t(SEGMENTS_PER_CELL) / cell_size;
	const Vector2 center(local.x * samples_per_meter, local.z * samples_per_meter);
	const real_t radius = p_radius * samples_per_meter;
	if (!center.is_finite() || !Math::is_finite(radius) || radius <= 0) {
		return;
	}
	const Vector2i limit(_sample_width() - 1, _sample_depth() - 1);
	bool single_sample;
	const Rect2i bounds = _get_brush_samples(center, radius, single_sample);
	const Vector2i first = bounds.position;
	const Vector2i last = bounds.get_end() - Vector2i(1, 1);
	const Vector2i first_block = first / PAINT_BLOCK_SIDE;
	const Vector2i last_block = last / PAINT_BLOCK_SIDE;
	// Paint weights are stored as bytes. A positive setting can lay down one
	// representable level at the brush center.
	const real_t opacity = CLAMP(p_opacity * MAX_WEIGHT, real_t(1), real_t(MAX_WEIGHT));
	const real_t amount = CLAMP(p_strength * MAX_WEIGHT, real_t(1), real_t(MAX_WEIGHT));
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	const real_t radius_squared = radius * radius;
	Vector2i changed_first = limit;
	Vector2i changed_last(-1, -1);
	for (int by = first_block.y; by <= last_block.y; ++by) {
		for (int bx = first_block.x; bx <= last_block.x; ++bx) {
			const Vector2i block(bx, by);
			const Vector2i start = block * PAINT_BLOCK_SIDE;
			const Vector2i min_sample = start.max(first);
			const Vector2i max_sample = (start + Vector2i(PAINT_BLOCK_SIDE - 1, PAINT_BLOCK_SIDE - 1)).min(last);
			PackedByteArray bytes = paint_weights.get(block, PackedByteArray());
			if (bytes.is_empty()) {
				ERR_CONTINUE(bytes.resize_initialized(PAINT_BLOCK_BYTES) != OK);
			}
			uint8_t *block_data = bytes.ptrw();
			bool block_changed = false;
			for (int y = min_sample.y; y <= max_sample.y; ++y) {
				for (int x = min_sample.x; x <= max_sample.x; ++x) {
					const Vector2i sample(x, y);
					const real_t distance_squared = single_sample ? 0.0 : center.distance_squared_to(Vector2(sample));
					if (distance_squared > radius_squared) {
						continue;
					}
					const real_t coverage = falloff > 0 ? Math::smoothstep(real_t(0), falloff, 1 - Math::sqrt(distance_squared) / radius) : real_t(1);
					const int dab_weight = Math::round(amount * coverage);
					const int target = Math::round(opacity * coverage);
					if (paint_sample(block_data + paint_sample_offset(sample - start), p_layer, dab_weight, target)) {
						block_changed = true;
						changed_first = changed_first.min(sample);
						changed_last = changed_last.max(sample);
					}
				}
			}
			if (block_changed) {
				if (std::any_of(bytes.begin(), bytes.end(), [](uint8_t p_weight) { return p_weight != 0; })) {
					paint_weights[block] = bytes;
				} else {
					paint_weights.erase(block);
				}
			}
		}
	}
	if (changed_last.x >= 0) {
		HashSet<Vector2i> changed;
		_collect_painted_cells(Rect2i(changed_first, changed_last - changed_first + Vector2i(1, 1)), changed);
		_update_painted_cells(changed);
	}
}

bool CrimsonTerrain::has_paint_at_cell(Vector2i p_cell) const {
	return paint_weights.has(p_cell) || paint_weights.has(p_cell + Vector2i(1, 0)) ||
			paint_weights.has(p_cell + Vector2i(0, 1)) || paint_weights.has(p_cell + Vector2i(1, 1));
}

Color CrimsonTerrain::get_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample) {
	const Variant *stored = p_weights.getptr(p_sample / PAINT_BLOCK_SIDE);
	if (!stored || p_sample.x < 0 || p_sample.y < 0) {
		return Color(0, 0, 0, 0);
	}
	const PackedByteArray bytes = *stored;
	if (bytes.size() != PAINT_BLOCK_BYTES) {
		return Color(0, 0, 0, 0);
	}
	const uint8_t *sample = bytes.ptr() + paint_sample_offset(p_sample % PAINT_BLOCK_SIDE);
	return Color::from_rgba8(sample[0], sample[1], sample[2], 0);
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

TypedArray<Texture2D> CrimsonTerrain::_get_paint_layer_textures() const {
	return paint_layer_textures.duplicate();
}

void CrimsonTerrain::_set_paint_layer_textures(const TypedArray<Texture2D> &p_textures) {
	ERR_FAIL_COND(p_textures.size() > PAINT_LAYER_COUNT);
	if (paint_layer_textures == p_textures) {
		return;
	}
	paint_layer_textures = p_textures.duplicate();
	if (preview_material.is_valid()) {
		set_crimson_terrain_ground_paint_palette(preview_material, paint_layer_textures);
	}
	emit_signal(SNAME("paint_layers_changed"));
}

Ref<Texture2D> CrimsonTerrain::get_paint_layer_texture(int p_layer) const {
	ERR_FAIL_INDEX_V(p_layer, PAINT_LAYER_COUNT, Ref<Texture2D>());
	return p_layer < paint_layer_textures.size() ? Ref<Texture2D>(paint_layer_textures[p_layer]) : Ref<Texture2D>();
}

#ifdef TOOLS_ENABLED
Ref<Texture2D> CrimsonTerrain::get_paint_layer_preview_texture(int p_layer) const {
	const Ref<Texture2D> texture = get_paint_layer_texture(p_layer);
	if (p_layer == 0 && texture.is_null()) {
		return _get_ground_material()->get_shader_parameter(SNAME("soil_albedo"));
	}
	return texture;
}
#endif

void CrimsonTerrain::set_paint_layer_texture(int p_layer, const Ref<Texture2D> &p_texture) {
	ERR_FAIL_INDEX(p_layer, PAINT_LAYER_COUNT);
	if (get_paint_layer_texture(p_layer) == p_texture) {
		return;
	}
	TypedArray<Texture2D> next = paint_layer_textures.duplicate();
	ERR_FAIL_COND(next.resize(PAINT_LAYER_COUNT) != OK);
	next[p_layer] = p_texture;
	while (!next.is_empty() && Ref<Texture2D>(next[next.size() - 1]).is_null()) {
		next.pop_back();
	}
	paint_palette_dirty = true;
	_set_paint_layer_textures(next);
	emit_signal(SNAME("terrain_edited"));
}
