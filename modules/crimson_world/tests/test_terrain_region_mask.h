/**************************************************************************/
/*  test_terrain_region_mask.h                                            */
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

#include "../crimson_terrain_region_mask.h"
#ifdef TOOLS_ENABLED
#include "../streaming_world.h"
#endif

#include "core/math/geometry_2d.h"
#include "tests/test_macros.h"

namespace TestTerrainRegionMask {

static Dictionary region(const Ref<TerrainAutoMaterial> &p_profile, const PackedVector2Array &p_polygon, double p_falloff, int p_priority = 0) {
	Dictionary row;
	row["profile"] = p_profile;
	row["polygon"] = p_polygon;
	row["falloff"] = p_falloff;
	row["priority"] = p_priority;
	return row;
}

static PackedVector2Array box(int p_left, int p_top, int p_right, int p_bottom) {
	return { Vector2(p_left, p_top), Vector2(p_right, p_top), Vector2(p_right, p_bottom), Vector2(p_left, p_bottom) };
}

TEST_CASE("[CrimsonWorld][Terrain] Region weights share edge samples across partitions") {
	Ref<TerrainAutoMaterial> profile;
	profile.instantiate();
	Array records;
	records.push_back(region(profile, box(-6, -2, 2, 2), 2));
	Vector<Ref<TerrainAutoMaterial>> profiles;
	Vector4 uv;
	const Vector<Ref<Image>> left = rasterize_crimson_region_weights(records, Rect2(-8, -4, 8, 8), profiles, uv);
	const Vector<Ref<Image>> right = rasterize_crimson_region_weights(records, Rect2(0, -4, 8, 8), profiles, uv);
	REQUIRE(left.size() == 1);
	REQUIRE(right.size() == 1);
	CHECK(Math::is_equal_approx(uv.z, real_t(0.5 / 9)));
	CHECK(Math::is_equal_approx(uv.x * 8 + uv.z, real_t(8.5 / 9)));
	const PackedByteArray a = left[0]->get_data();
	const PackedByteArray b = right[0]->get_data();
	REQUIRE(a.size() == 81);
	REQUIRE(b.size() == 81);
	for (int z = 0; z < 9; ++z) {
		CHECK(a[z * 9 + 8] == b[z * 9]);
	}
	CHECK(b[4 * 9 + 2] == 255);
	CHECK(b[4 * 9 + 3] == 128);
	CHECK(b[4 * 9 + 4] == 0);
	CHECK(b[7 * 9 + 3] < 128);
	CHECK(b[7 * 9 + 3] > 0);
}

TEST_CASE("[CrimsonWorld][Terrain] Overlapping regions conserve weights and reuse profile layers") {
	Ref<TerrainAutoMaterial> main;
	Ref<TerrainAutoMaterial> upper;
	Ref<TerrainAutoMaterial> lower;
	Ref<TerrainAutoMaterial> hidden;
	main.instantiate();
	upper.instantiate();
	lower.instantiate();
	hidden.instantiate();
	Array records;
	records.push_back(region(main, box(0, -1, 3, 5), 4, 7));
	records.push_back(region(lower, box(0, -1, 7, 5), 0, 0));
	records.push_back(region(hidden, box(0, -1, 1, 5), 0, -1));
	records.push_back(region(upper, box(0, -1, 1, 5), 0, 7));
	records.push_back(region(main, box(8, -1, 9, 5), 0, 7));
	Vector<Ref<TerrainAutoMaterial>> profiles;
	Vector4 uv;
	const Vector<Ref<Image>> layers = rasterize_crimson_region_weights(records, Rect2(0, 0, 10, 4), profiles, uv);
	REQUIRE(layers.size() == 3);
	REQUIRE(profiles.has(main));
	REQUIRE(profiles.has(lower));
	REQUIRE(profiles.has(upper));
	const PackedByteArray a = layers[profiles.find(main)]->get_data();
	const PackedByteArray b = layers[profiles.find(lower)]->get_data();
	const PackedByteArray c = layers[profiles.find(upper)]->get_data();
	for (int i = 0; i < a.size(); ++i) {
		CHECK(a[i] + b[i] + c[i] == ((i % 11 == 10) ? 0 : 255));
	}
	CHECK(c[1] == 255);
	CHECK(a[2] == 255);
	CHECK(a[5] == 128);
	CHECK(b[5] == 127);
	CHECK(a[8] == 255);
}

TEST_CASE("[CrimsonWorld][Terrain] Concave terrain masks match world distance to polygon segments") {
	Ref<TerrainAutoMaterial> profile;
	profile.instantiate();
	const PackedVector2Array polygon = { Vector2(0, 0), Vector2(8, 0), Vector2(8, 2), Vector2(4, 2), Vector2(2, 6), Vector2(0, 6) };
	Array records;
	records.push_back(region(profile, polygon, 2));
	Vector<Ref<TerrainAutoMaterial>> profiles;
	Vector4 uv;
	const Vector<Ref<Image>> layers = rasterize_crimson_region_weights(records, Rect2(-3, -3, 14, 12), profiles, uv);
	REQUIRE(layers.size() == 1);
	const PackedByteArray bytes = layers[0]->get_data();
	for (int z = 0; z < 13; ++z) {
		for (int x = 0; x < 15; ++x) {
			const Vector2 sample(x - 3, z - 3);
			real_t distance = Geometry2D::is_point_in_polygon(sample, polygon) ? 0 : 2;
			for (int i = 0; i < polygon.size(); ++i) {
				const Vector2 closest = Geometry2D::get_closest_point_to_segment(sample, polygon[i], polygon[(i + 1) % polygon.size()]);
				distance = MIN(distance, sample.distance_to(closest));
			}
			const int expected = int(Math::round(255.0 * (1.0 - Math::smoothstep(0.0, 2.0, double(distance)))));
			CHECK(Math::abs(int(bytes[z * 15 + x]) - expected) <= 1);
		}
	}
	// A bounding-box overlap alone must not allocate a texture layer.
	records[0] = region(profile, polygon, 0);
	CHECK(rasterize_crimson_region_weights(records, Rect2(5, 3, 2, 2), profiles, uv).is_empty());
	CHECK(profiles.is_empty());
	const Vector<Ref<Image>> wide = rasterize_crimson_region_weights(records, Rect2(0, 0, 2048, 8), profiles, uv);
	REQUIRE(wide.size() == 1);
	CHECK(wide[0]->get_width() == 1025);
	CHECK(wide[0]->get_height() == 9);
}
#ifdef TOOLS_ENABLED
TEST_CASE("[CrimsonWorld][Terrain] Kit region overlay matches material masks across partitions") {
	Ref<TerrainAutoMaterial> sand;
	Ref<TerrainAutoMaterial> snow;
	sand.instantiate();
	snow.instantiate();
	Dictionary lower = region(sand, box(0, -1, 4, 3), 0);
	Dictionary upper = region(snow, box(0, -1, 2, 3), 2, 1);
	lower["color"] = Color(0, 0, 1, 0.25);
	upper["color"] = Color(1, 0, 0, 0.5);
	Array records;
	records.push_back(lower);
	records.push_back(upper);
	const Dictionary left = StreamingWorld::rasterize_kit_regions(records, Rect2(0, 0, 3, 2));
	const Dictionary right = StreamingWorld::rasterize_kit_regions(records, Rect2(3, 0, 3, 2));
	const Ref<Image> a = left["image"];
	const Ref<Image> b = right["image"];
	REQUIRE(a.is_valid());
	REQUIRE(b.is_valid());
	REQUIRE(a->get_format() == Image::FORMAT_RGBA8);
	CHECK(a->get_pixel(2, 1).to_rgba32() == 0xff000080U);
	CHECK(a->get_pixel(3, 1) == b->get_pixel(0, 1));
	CHECK(b->get_pixel(0, 1).to_rgba32() == 0xaa005560U);
	CHECK(b->get_pixel(1, 1).to_rgba32() == 0x0000ff40U);
	CHECK(b->get_pixel(2, 1).to_rgba32() == 0U);
	const Array profiles = right["profiles"];
	const Array weights = right["weights"];
	REQUIRE(profiles.size() == 2);
	REQUIRE(weights.size() == 2);
	CHECK(Ref<TerrainAutoMaterial>(profiles[0]) == snow);
	CHECK(Ref<TerrainAutoMaterial>(profiles[1]) == sand);
	const Ref<Image> top = weights[0];
	const Ref<Image> bottom = weights[1];
	CHECK(top->get_pixel(0, 1).get_r8() == 128);
	CHECK(bottom->get_pixel(0, 1).get_r8() == 127);
	const Vector4 uv = right["uv"];
	CHECK(Math::is_equal_approx(uv.x * 3 + uv.z, real_t(3.5 / 4)));
	const Dictionary empty = StreamingWorld::rasterize_kit_regions(records, Rect2(10, 0, 3, 2));
	CHECK(empty["image"].get_type() == Variant::NIL);
	CHECK(Array(empty["weights"]).is_empty());
	CHECK(Array(empty["profiles"]).is_empty());
}

TEST_CASE("[CrimsonWorld][Terrain] Kit contours follow region identity, priority and width across partitions") {
	Ref<TerrainAutoMaterial> a;
	Ref<TerrainAutoMaterial> b;
	a.instantiate();
	b.instantiate();
	Dictionary left = region(a, box(-4, -4, 4, 120), 0);
	Dictionary right = region(b, box(4, -4, 12, 120), 0);
	for (Dictionary row : { left, right }) {
		row["color"] = Color(0, 0, 1, 0.0);
		row["border_width"] = 0.75;
		row["group"] = "coast";
	}
	Array records;
	records.push_back(left);
	records.push_back(right);
	const Rect2 bounds(0, 0, 8, 8);
	CHECK(StreamingWorld::rasterize_kit_regions(records, bounds)["image"].get_type() == Variant::NIL);
	right["group"] = "snow";
	const Ref<Image> line = StreamingWorld::rasterize_kit_regions(records, bounds)["image"];
	REQUIRE(line.is_valid());
	CHECK(line->get_pixel(4, 4).a > 0.9f);
	CHECK(line->get_pixel(2, 4).a == 0.0f);
	left["border_width"] = 4.0;
	right["border_width"] = 4.0;
	const Ref<Image> wide = StreamingWorld::rasterize_kit_regions(records, bounds)["image"];
	REQUIRE(wide.is_valid());
	CHECK(wide->get_pixel(2, 4).a > 0.9f);
	const Ref<Image> first = StreamingWorld::rasterize_kit_regions(records, Rect2(0, 0, 4, 8))["image"];
	const Ref<Image> second = StreamingWorld::rasterize_kit_regions(records, Rect2(4, 0, 4, 8))["image"];
	REQUIRE(first.is_valid());
	REQUIRE(second.is_valid());
	CHECK(first->get_pixel(4, 4) == second->get_pixel(0, 4));
	// A fully hidden area must not show through the covering polygon.
	right["priority"] = 2;
	right["polygon"] = box(-4, -4, 12, 12);
	CHECK(StreamingWorld::rasterize_kit_regions(records, bounds)["image"].get_type() == Variant::NIL);
	// A soft transition still has one boundary at the authored edge.
	right["polygon"] = box(4, -4, 12, 12);
	right["falloff"] = 4.0;
	left["border_width"] = 0.75;
	right["border_width"] = 0.75;
	const Ref<Image> soft = StreamingWorld::rasterize_kit_regions(records, bounds)["image"];
	REQUIRE(soft.is_valid());
	CHECK(soft->get_pixel(4, 4).a > 0.9f);
	CHECK(soft->get_pixel(2, 4).a == 0.0f);
}
#endif
} // namespace TestTerrainRegionMask
