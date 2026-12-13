/**************************************************************************/
/*  test_terrain_live_slope.h                                             */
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
#include "../crimson_terrain.h"

#include "core/io/image.h"
#include "tests/test_macros.h"

namespace TestTerrainLiveSlope {

TEST_CASE("[CrimsonWorld][Terrain] Live slope updates match fresh masks at cell seams") {
	for (const int pitch : { 63, 127, 254, 255, 510 }) {
		const int size = 125;
		const Vector2i grid(2 * pitch + 1, 2 * pitch + 1);
		PackedFloat32Array heights;
		heights.resize(grid.x * grid.y);
		heights.fill(17.0f);
		PackedFloat32Array seed;
		seed.resize(heights.size());
		seed.fill(-9.0f);
		CrimsonTerrainLiveSlopes live;
		const auto verify = [&](Vector2i p_cell) {
			// The negative seed forces every source sample through the full
			// filter on the next update. Actual samples are always positive.
			CrimsonTerrainLiveSlopes fresh;
			fresh.update(p_cell, pitch, size, seed, grid);
			const Ref<Image> expected = fresh.update(p_cell, pitch, size, heights, grid);
			const Ref<Image> actual = live.update(p_cell, pitch, size, heights, grid);
			REQUIRE(actual.is_valid());
			REQUIRE(expected.is_valid());
			CHECK(actual->get_data() == expected->get_data());
			CHECK(live.update(p_cell, pitch, size, heights, grid) == actual);
		};
		for (int i = 0; i < 4; ++i) {
			verify(Vector2i(i % 2, i / 2));
		}
		// One contact can reach all four cells and the far side of the
		// slope filter can depend on a sample across the shared edge.
		heights.write[pitch * grid.x + pitch] = 20.0f;
		heights.write[(pitch - 2) * grid.x + pitch + 1] = 14.0f;
		for (int i = 0; i < 4; ++i) {
			verify(Vector2i(i % 2, i / 2));
		}
		const int tap = MAX(1, int(Math::round(double(pitch) / size)));
		heights.write[(pitch / 2) * grid.x + pitch + tap + 1] = 4.0f;
		verify(Vector2i());
		const PackedFloat32Array before = heights;
		heights.write[0] = 26.0f;
		heights.write[(pitch / 3) * grid.x + pitch / 3] = 12.0f;
		verify(Vector2i());
		heights = before;
		verify(Vector2i());
		heights.fill(17.0f);
		verify(Vector2i(1, 1));
	}
}
} // namespace TestTerrainLiveSlope
#endif // TOOLS_ENABLED
