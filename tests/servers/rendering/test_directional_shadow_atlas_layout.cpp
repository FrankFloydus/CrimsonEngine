/**************************************************************************/
/*  test_directional_shadow_atlas_layout.cpp                              */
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

#include "servers/rendering/renderer_rd/storage_rd/directional_shadow_atlas_layout.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(test_directional_shadow_atlas_layout)

namespace TestDirectionalShadowAtlasLayout {

TEST_CASE("[Rendering] Directional shadow priority tiles cover both lights without overlap") {
	const Rect2i atlas(0, 0, 4096, 4096);
	const Rect2i upper_half(0, 0, 4096, 2048);
	const Rect2i lower_half(0, 2048, 4096, 2048);
	Rect2i tiles[8];
	int tile_count = 0;
	int total_area = 0;

	for (int light = 0; light < 2; light++) {
		for (int split = 0; split < 4; split++) {
			const Rect2i tile = DirectionalShadowAtlasLayout::get_priority_tile(light, split);
			const int tile_size = split == 0 ? 2048 : 1024;
			CHECK(tile.size == Size2i(tile_size, tile_size));
			CHECK(atlas.encloses(tile));
			CHECK((split == 0 ? upper_half : lower_half).encloses(tile));
			for (int previous = 0; previous < tile_count; previous++) {
				CHECK_FALSE(tiles[previous].intersects(tile));
			}
			tiles[tile_count++] = tile;
			total_area += tile.get_area();
		}
	}
	CHECK(tile_count == 8);
	CHECK(total_area == atlas.get_area() * 7 / 8);
}

TEST_CASE("[Rendering] Directional shadow priority tiles require a valid light and split") {
	CHECK_FALSE(DirectionalShadowAtlasLayout::get_priority_tile(-1, 0).has_area());
	CHECK_FALSE(DirectionalShadowAtlasLayout::get_priority_tile(2, 0).has_area());
	CHECK_FALSE(DirectionalShadowAtlasLayout::get_priority_tile(0, -1).has_area());
	CHECK_FALSE(DirectionalShadowAtlasLayout::get_priority_tile(1, 4).has_area());
}

} // namespace TestDirectionalShadowAtlasLayout
