/**************************************************************************/
/*  crimson_region_scanline.h                                           */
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

#pragma once

#include "core/variant/variant.h"

#include <algorithm>

namespace CrimsonRegionScanline {
constexpr int MAX_INTERVALS = 1024;
constexpr double EDGE_EPSILON = 1e-6;

struct Axis {
	double start;
	double pitch;
	int count;

	Axis(double p_start, double p_length, int p_count = 0) :
			start(p_start) {
		count = p_count ? p_count : 1 + int(Math::ceil(MIN(p_length, double(MAX_INTERVALS))));
		pitch = p_length / (count - 1);
	}

	int first(double p_min) const {
		return int(CLAMP(Math::ceil((p_min - start - EDGE_EPSILON) / pitch), 0.0, double(count)));
	}

	int last(double p_max) const {
		return int(CLAMP(Math::floor((p_max - start + EDGE_EPSILON) / pitch), -1.0, double(count - 1)));
	}

	double position(int p_index) const { return start + p_index * pitch; }
};

// Merge one polygon into a row with squared distances. Interior samples are zero. Only test
// distances within the strip of each segment that can reach this scanline.
inline void rasterize_row(const PackedVector2Array &p_polygon, double p_falloff, const Axis &p_x, double p_z, int p_left, int p_right, double *r_distance, double *r_crossings) {
	const double radius = MAX(EDGE_EPSILON, p_falloff);
	const Vector2 *points = p_polygon.ptr();
	int crossings = 0;
	for (int i = 0, prev = p_polygon.size() - 1; i < p_polygon.size(); prev = i++) {
		const Vector2 &a = points[prev];
		const Vector2 &b = points[i];
		if (p_z < MIN(a.y, b.y) - radius || p_z > MAX(a.y, b.y) + radius) {
			continue;
		}
		const double dx = double(b.x) - a.x;
		const double dz = double(b.y) - a.y;
		const double z = p_z - a.y;
		double x0 = a.x;
		double x1 = b.x;
		if (dz != 0.0) {
			// Use half-open edges so a shared vertex toggles parity only once.
			if ((a.y > p_z) != (b.y > p_z)) {
				r_crossings[crossings++] = a.x + dx * (z / dz);
			}
			x0 = a.x + dx * CLAMP((z - radius) / dz, 0.0, 1.0);
			x1 = a.x + dx * CLAMP((z + radius) / dz, 0.0, 1.0);
		}
		const int left = MAX(p_left, p_x.first(MIN(x0, x1) - radius));
		const int right = MIN(p_right, p_x.last(MAX(x0, x1) + radius));
		const double length_sq = dx * dx + dz * dz;
		if (length_sq == 0.0 || left > right) {
			continue;
		}
		const double inverse = 1.0 / length_sq;
		for (int x = left; x <= right; ++x) {
			const double relative = p_x.position(x) - a.x;
			const double t = CLAMP((relative * dx + z * dz) * inverse, 0.0, 1.0);
			const double ex = relative - dx * t;
			const double ez = z - dz * t;
			const double distance = ex * ex + ez * ez;
			if (distance <= radius * radius && (r_distance[x] < 0.0 || distance < r_distance[x])) {
				r_distance[x] = distance;
			}
		}
	}
	std::sort(r_crossings, r_crossings + crossings);
	for (int i = 0; i + 1 < crossings; i += 2) {
		const int left = MAX(p_left, p_x.first(r_crossings[i]));
		const int right = MIN(p_right, p_x.last(r_crossings[i + 1]));
		if (left <= right) {
			std::fill(r_distance + left, r_distance + right + 1, 0.0);
		}
	}
}

// Quantize against the remaining opacity. The sum of the premultiplied
// layers plus the unassigned base is exactly 255 at every sample.
inline int contribution(int p_remaining, double p_distance_sq, double p_falloff) {
	if (p_distance_sq > 0 && p_falloff > 0) {
		const double fade = Math::smoothstep(0.0, 1.0, Math::sqrt(p_distance_sq) / p_falloff);
		return int(Math::round((1.0 - fade) * p_remaining));
	}
	return p_remaining;
}
} // namespace CrimsonRegionScanline
