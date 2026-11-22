/**************************************************************************/
/*  crimson_terrain_sculpt.cpp                                             */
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

#include "core/templates/hashfuncs.h"

namespace {
real_t noise_corner(Vector2i p_corner) {
	const uint32_t hash = hash_fmix32(uint32_t(p_corner.x) * 0xa78832f3U ^ uint32_t(p_corner.y) * 0x81f31d6bU);
	return real_t(hash & 0xffffU) * (real_t(2.0) / 65535.0) - real_t(1.0);
}

real_t ridge_noise(const Vector2 &p_location) {
	const Vector2 corner = p_location.floor();
	const Vector2 fraction = p_location - corner;
	const Vector2 blend = fraction * fraction * (Vector2(3, 3) - fraction * 2.0);
	const Vector2i grid(corner);
	const real_t top = Math::lerp(noise_corner(grid), noise_corner(grid + Vector2i(1, 0)), blend.x);
	const real_t bottom = Math::lerp(noise_corner(grid + Vector2i(0, 1)), noise_corner(grid + Vector2i(1, 1)), blend.x);
	return Math::lerp(top, bottom, blend.y);
}

struct RidgePoint {
	Vector2 position;
	real_t distance = 0.0;
	real_t crest = 1.0;
};
} // namespace

real_t CrimsonTerrain::_height_brush_falloff(real_t p_distance, real_t p_falloff) {
	if (p_distance >= 1.0) {
		return 0.0;
	}
	return p_falloff <= 0.0 ? real_t(1.0) : Math::smoothstep(real_t(0.0), p_falloff, real_t(1.0) - p_distance);
}

void CrimsonTerrain::smooth_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff) {
	if (!_has_height_data() || !p_global_hit.is_finite() || !Math::is_finite(p_radius) || p_radius <= 0.0 ||
			!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_falloff)) {
		return;
	}

	const real_t step = real_t(cell_size) / SEGMENTS_PER_CELL;
	const Vector3 local_hit = to_local(p_global_hit);
	const Vector2 center(local_hit.x / step, local_hit.z / step);
	const real_t sample_radius = p_radius / step;
	if (!center.is_finite() || sample_radius <= 0.0) {
		return;
	}

	bool single_sample = false;
	const Rect2i bounds = _get_brush_samples(center, sample_radius, single_sample);
	const Vector2i end = bounds.get_end();
	const int width = _sample_width();
	const int depth = _sample_depth();
	const int neighborhood = MAX(1, int(MIN(sample_radius * real_t(0.12), real_t(MIN(width, depth) / 8))));
	const real_t strength = MIN(p_strength, real_t(1.0));
	const real_t falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));

	// Compute every average from the pre-dab surface. Buffer only the affected rectangle.
	Vector<float> smoothed;
	ERR_FAIL_COND(smoothed.resize(bounds.size.x * bounds.size.y) != OK);
	float *result = smoothed.ptrw();
	const float *samples = heights.ptr();
	Vector2i first(width, depth);
	Vector2i last(-1, -1);
	for (int z = bounds.position.y; z < end.y; ++z) {
		const int up = MAX(0, z - neighborhood) * width;
		const int middle = z * width;
		const int down = MIN(depth - 1, z + neighborhood) * width;
		for (int x = bounds.position.x; x < end.x; ++x) {
			const int target = (z - bounds.position.y) * bounds.size.x + x - bounds.position.x;
			const float original = samples[middle + x];
			const real_t weight = single_sample ? real_t(1.0) : _height_brush_falloff(center.distance_to(Vector2(x, z)) / sample_radius, falloff);
			result[target] = original;
			if (weight <= 0) {
				continue;
			}

			const int left = MAX(0, x - neighborhood);
			const int right = MIN(width - 1, x + neighborhood);
			const real_t corners = (real_t(samples[up + left]) + samples[up + right] + samples[down + left] + samples[down + right]) * real_t(0.0625);
			const real_t sides = (real_t(samples[up + x]) + samples[middle + left] + samples[middle + right] + samples[down + x]) * real_t(0.125);
			const real_t average = corners + sides + real_t(original) * real_t(0.25);
			const float height = Math::lerp(real_t(original), average, strength * weight);
			if (Math::is_finite(height) && height != original) {
				result[target] = height;
				first = first.min(Vector2i(x, z));
				last = last.max(Vector2i(x, z));
			}
		}
	}
	if (last.x < 0) {
		return;
	}

	float *destination = heights.ptrw();
	for (int z = first.y; z <= last.y; ++z) {
		const int source_row = (z - bounds.position.y) * bounds.size.x - bounds.position.x;
		for (int x = first.x; x <= last.x; ++x) {
			destination[z * width + x] = result[source_row + x];
		}
	}
	_update_changed_samples(first, last);
}

void CrimsonTerrain::apply_mountain_ridge(const Vector<Vector3> &p_global_points, real_t p_width, real_t p_rise) {
	if (!_has_height_data() || p_global_points.is_empty() || !Math::is_finite(p_width) || p_width <= 0.0 ||
			!Math::is_finite(p_rise) || p_rise <= 0.0) {
		return;
	}

	const real_t step = real_t(cell_size) / SEGMENTS_PER_CELL;
	const real_t radius = p_width * real_t(0.5) / step;
	if (radius <= 0.0 || !Math::is_finite(radius)) {
		return;
	}

	const real_t noise_scale = real_t(1.0) / MAX(radius, real_t(4.0));
	const real_t spacing = MAX(real_t(0.5), radius * real_t(0.04));
	const real_t spacing_squared = spacing * spacing;
	Vector<RidgePoint> points;
	Vector2 path_min;
	Vector2 path_max;
	for (const Vector3 &world_point : p_global_points) {
		const Vector3 local = to_local(world_point);
		const Vector2 position(local.x / step, local.z / step);
		if (!position.is_finite()) {
			return;
		}
		if (points.is_empty()) {
			points.push_back({ position, 0.0, 1.0 });
			path_min = position;
			path_max = position;
			continue;
		}

		const RidgePoint &previous = points[points.size() - 1];
		const real_t distance_squared = position.distance_squared_to(previous.position);
		if (distance_squared <= spacing_squared) {
			continue;
		}
		const real_t distance = previous.distance + Math::sqrt(distance_squared);
		const real_t crest = real_t(0.91) + real_t(0.09) * ridge_noise(position * (noise_scale * 1.7));
		points.push_back({ position, distance, crest });
		path_min = path_min.min(position);
		path_max = path_max.max(position);
	}

	const int width = _sample_width();
	const int depth = _sample_depth();
	const Vector2 limit(width - 1, depth - 1);
	const Vector2 peak = points[0].position;
	const Vector2 nearest = peak.round();
	if (points.size() == 1 && peak == peak.clamp(Vector2(), limit) && peak.distance_to(nearest) >= radius) {
		const Vector2i sample(nearest);
		const int index = sample.y * width + sample.x;
		const float new_height = real_t(heights[index]) + p_rise;
		if (Math::is_finite(new_height) && new_height != heights[index]) {
			heights.write[index] = new_height;
			_update_changed_samples(sample, sample);
		}
		return;
	}

	const Vector2 padding(radius, radius);
	const Vector2i bounds_start((path_min - padding).floor().clamp(Vector2(), limit));
	const Vector2i bounds_end((path_max + padding).ceil().clamp(Vector2(), limit));
	const int row_width = bounds_end.x - bounds_start.x + 1;
	const int rows = bounds_end.y - bounds_start.y + 1;
	Vector<float> profile;
	ERR_FAIL_COND(profile.resize(row_width * rows) != OK);
	profile.fill(0.0);
	float *profile_data = profile.ptrw();

	const real_t length = points[points.size() - 1].distance;
	const real_t tip_length = MIN(radius, length / real_t(3.0));
	const bool elongated = length > radius;
	const real_t radius_squared = radius * radius;
	const int segments = MAX(1, points.size() - 1);
	for (int index = 0; index < segments; ++index) {
		const RidgePoint &from = points[index];
		const RidgePoint &to = points[MIN(index + 1, points.size() - 1)];
		const Vector2 delta = to.position - from.position;
		const real_t squared_length = delta.length_squared();
		const real_t inverse_squared_length = squared_length > 0.0 ? real_t(1.0) / squared_length : real_t(0.0);
		const Vector2i start((from.position.min(to.position) - padding).floor().clamp(Vector2(), limit));
		const Vector2i end((from.position.max(to.position) + padding).ceil().clamp(Vector2(), limit));
		for (int z = start.y; z <= end.y; ++z) {
			const int row = (z - bounds_start.y) * row_width - bounds_start.x;
			for (int x = start.x; x <= end.x; ++x) {
				const Vector2 offset = Vector2(x, z) - from.position;
				const real_t along = CLAMP(offset.dot(delta) * inverse_squared_length, real_t(0.0), real_t(1.0));
				const real_t across_squared = (offset - delta * along).length_squared();
				if (across_squared >= radius_squared) {
					continue;
				}

				const real_t distance = Math::lerp(from.distance, to.distance, along);
				const real_t tip = elongated ? Math::smoothstep(real_t(0.0), tip_length, MIN(distance, length - distance)) : real_t(1.0);
				const real_t local_radius = radius * (real_t(0.72) + real_t(0.28) * tip);
				const real_t remaining = real_t(1.0) - Math::sqrt(across_squared) / local_radius;
				if (remaining <= 0.0) {
					continue;
				}

				// Square the falloff for a sharp crest and a gentle toe at the footprint edge.
				const real_t shape = remaining * remaining * (real_t(1.65) - real_t(0.65) * remaining);
				const real_t crest = Math::lerp(from.crest, to.crest, along) * (real_t(0.55) + real_t(0.45) * tip);
				profile_data[row + x] = MAX(profile_data[row + x], float(shape * crest));
			}
		}
	}

	float *samples = heights.ptrw();
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
	for (int z = bounds_start.y; z <= bounds_end.y; ++z) {
		const int row = (z - bounds_start.y) * row_width - bounds_start.x;
		for (int x = bounds_start.x; x <= bounds_end.x; ++x) {
			const real_t shape = profile_data[row + x];
			if (shape <= 0.0) {
				continue;
			}

			const Vector2 at = Vector2(x, z) * noise_scale;
			const real_t slope = (real_t(1.0) - shape) * Math::smoothstep(real_t(0.0), real_t(0.3), shape);
			const real_t gullies = real_t(1.0) - Math::smoothstep(real_t(0.0), real_t(0.32), Math::abs(ridge_noise(at * 5.5 + Vector2(11, 19))));
			const real_t ledges = ridge_noise(at * 2.1 + Vector2(31, 13));
			const real_t detail = real_t(1.0) + slope * (real_t(0.20) * ledges - real_t(0.34) * gullies);
			const int index = z * width + x;
			const float height = real_t(samples[index]) + p_rise * shape * detail;
			if (Math::is_finite(height) && height != samples[index]) {
				samples[index] = height;
				_mark_height_sample_cells(Vector2i(x, z), changed_cells);
				changed = true;
			}
		}
	}
	if (changed) {
		_update_changed_height_cells(changed_cells);
	}
}
