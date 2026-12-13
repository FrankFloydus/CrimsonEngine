/**************************************************************************/
/*  test_terrain_paint_projection.h                                       */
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

#include "../crimson_terrain_paint_projection.h"

#include "core/math/vector3.h"
#include "core/math/vector4.h"
#include "tests/test_macros.h"

namespace TestTerrainPaintProjection {

// Scalar four-slot projection with no legacy/fine coverage. The legacy base
// sample is one, so even a fully painted base contributes no extra weight.
static void project_scalar(uint8_t *r_rgb, const StringName *p_groups, const int *p_sample) {
	const Vector4 source(real_t(p_sample[0]) / 255, real_t(p_sample[1]) / 255, real_t(p_sample[2]) / 255, real_t(p_sample[3]) / 255);
	Vector4 weights = source;
	for (int slot = 0; slot < 4; ++slot) {
		if (p_groups[slot].is_empty()) {
			continue;
		}
		real_t sum = 0.0;
		for (int other = 0; other < 4; ++other) {
			if (p_groups[other] == p_groups[slot]) {
				sum += source[other];
			}
		}
		if (sum > 0.0) {
			weights[slot] /= p_groups[slot] == SNAME("legacy") ? sum : MAX(real_t(1.0), sum);
		}
	}

	Vector3 overlays(weights.x, weights.y, weights.z);
	const real_t total = overlays.x + overlays.y + overlays.z;
	overlays /= MAX(real_t(1.0), total);
	const auto quantize = [](real_t p_value) -> int {
		return int(CLAMP(Math::round(p_value * 255), real_t(0), real_t(255)));
	};
	const int first = quantize(overlays.x);
	const int second = quantize(overlays.x + overlays.y);
	const int third = quantize(overlays.x + overlays.y + overlays.z);
	r_rgb[0] = first;
	r_rgb[1] = second - first;
	r_rgb[2] = third - second;
}

TEST_CASE("[CrimsonWorld][Terrain] Sparse paint projection matches scalar cumulative rounding") {
	const StringName legacy = SNAME("legacy");
	const StringName a = SNAME("advanced:ground");
	const StringName b = SNAME("advanced:rocks");
	const StringName none;
	StringName groups[][4] = {
		{ none, none, none, none }, // Explicit No Weight metadata.
		{ legacy, none, none, none },
		{ legacy, legacy, legacy, none },
		{ legacy, legacy, legacy, legacy },
		{ a, a, none, a },
		{ a, a, a, a },
		{ legacy, a, legacy, a },
		{ a, b, b, a },
		{ none, legacy, a, legacy },
	};
	const int samples[][4] = {
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 255 },
		{ 64, 0, 0, 0 },
		{ 64, 0, 0, 255 },
		{ 0, 1, 0, 17 },
		{ 0, 0, 254, 1 },
		{ 1, 1, 1, 1 },
		{ 3, 255, 48, 0 }, // Floating-point half tie differs from integer division.
		{ 48, 255, 3, 255 },
		{ 85, 85, 85, 0 },
		{ 127, 128, 1, 254 },
		{ 237, 61, 93, 179 },
		{ 255, 255, 255, 255 },
	};

	int group_index = 0;
	for (auto &group : groups) {
		CrimsonTerrainPaintProjection projection;
		projection.set_groups(group);
		for (const auto &sample : samples) {
			uint8_t expected[3] = {};
			uint8_t rgb[3] = {};
			project_scalar(expected, group, sample);
			projection.write(rgb, sample[0], sample[1], sample[2], sample[3]);
			for (int channel = 0; channel < 3; ++channel) {
				CHECK_MESSAGE(int(rgb[channel]) == int(expected[channel]), "Group set ", group_index, ", RGBW ", sample[0], ", ", sample[1], ", ", sample[2], ", ", sample[3], ", channel ", channel);
			}
		}
		++group_index;
	}
}

TEST_CASE("[CrimsonWorld][Terrain] Legacy paint distinguishes absent base from missing base block") {
	StringName groups[4] = { SNAME("legacy"), StringName(), StringName(), SNAME("legacy") };
	CrimsonTerrainPaintProjection projection;
	projection.set_groups(groups);
	uint8_t rgb[3] = {};
	projection.write(rgb, 64, 0, 0, 0); // No base map or a stored zero.
	CHECK(rgb[0] == 255);
	projection.write(rgb, 64, 0, 0, 255); // Base map exists but this block is missing.
	CHECK(rgb[0] == 51);
	projection.write(rgb, 64, 0, 0, 192);
	CHECK(rgb[0] == 64);
}

} // namespace TestTerrainPaintProjection
