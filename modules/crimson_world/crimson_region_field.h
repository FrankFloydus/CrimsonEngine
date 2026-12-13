/**************************************************************************/
/*  crimson_region_field.h                                              */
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

#ifdef TOOLS_ENABLED
#include "core/math/vector2i.h"

namespace CrimsonRegionField {
struct TerrainSample {
	double height = 0.0;
	double grade_squared = 0.0;
};

struct HeightField {
	const float *heights;
	int width, depth;
	int padding;
	double samples_per_metre_x, samples_per_metre_z;

	double sample(double p_x, double p_z) const {
		const int x = int(p_x);
		const int z = int(p_z);
		const int next = MIN(x + 1, width - 1);
		const float *a = heights + z * width;
		const float *b = heights + MIN(z + 1, depth - 1) * width;
		const double front = Math::lerp(double(a[x]), double(a[next]), p_x - x);
		const double back = Math::lerp(double(b[x]), double(b[next]), p_x - x);
		return Math::lerp(front, back, p_z - z);
	}

	TerrainSample evaluate(int p_x, int p_z, Vector2i p_resolution, bool p_slope) const {
		const double x = padding + double(p_x) * (width - 1 - padding * 2) / (p_resolution.x - 1);
		const double z = padding + double(p_z) * (depth - 1 - padding * 2) / (p_resolution.y - 1);
		return at(x, z, p_slope);
	}

	TerrainSample at(double x, double z, bool p_slope) const {
		TerrainSample result;
		result.height = sample(x, z);
		if (p_slope) {
			// Differentiate in metres on the source heightfield, independently
			// of the chosen paint resolution. Only outer world edges need a
			// one-sided derivative when the caller provides a neighbour halo.
			const double left = MAX(0.0, x - 1.0);
			const double right = MIN(double(width - 1), x + 1.0);
			const double top = MAX(0.0, z - 1.0);
			const double bottom = MIN(double(depth - 1), z + 1.0);
			const double dx = (sample(right, z) - sample(left, z)) * samples_per_metre_x / (right - left);
			const double dz = (sample(x, bottom) - sample(x, top)) * samples_per_metre_z / (bottom - top);
			result.grade_squared = dx * dx + dz * dz;
		}
		return result;
	}
};

} // namespace CrimsonRegionField
#endif
