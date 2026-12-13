/**************************************************************************/
/*  test_region_generation.h                                            */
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
#include "../streaming_world.h"

#include "core/io/image.h"
#include "tests/test_macros.h"

namespace TestRegionGeneration {
static Array rectangle(int p_left, int p_right) {
	return { Array{ p_left, -64 }, Array{ p_right, -64 }, Array{ p_right, 64 }, Array{ p_left, 64 } };
}

static Dictionary texture(const String &p_name, int p_parent = -1, int p_density = 100) {
	Dictionary rule;
	rule["material"] = p_name;
	rule["parent"] = p_parent;
	rule["density"] = p_density;
	return rule;
}

static Dictionary region(const Array &p_textures) {
	Dictionary row;
	row["id"] = "biome";
	row["points"] = rectangle(-64, 64);
	row["textures"] = p_textures;
	return row;
}

static Dictionary flat(const Array &p_records, const Rect2 &p_bounds = Rect2(0, 0, 10, 2), Vector2i p_resolution = Vector2i(21, 5)) {
	return StreamingWorld::generate_region_textures(p_records, p_bounds, { 0, 0, 0, 0 }, Vector2i(2, 2), p_resolution);
}

static Ref<Image> channel(const Dictionary &p_result, const String &p_material) {
	const PackedStringArray paths = p_result["paths"];
	const Array weights = p_result["weights"];
	const int index = paths.find(p_material);
	if (index < 0 || index >= weights.size()) {
		return Ref<Image>();
	}
	return weights[index];
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation unites areas and quantizes overlapping priorities") {
	Dictionary upper = region({ texture("ash") });
	upper["priority"] = 1;
	upper["points"] = rectangle(-2, 2);
	upper["areas"] = Array{ rectangle(-2, 2), rectangle(8, 9) };
	upper["falloff"] = 2.0;
	const Dictionary lower = region({ texture("sand") });
	const Dictionary result = flat({ upper, lower });
	REQUIRE(bool(result["ok"]));
	const Ref<Image> a = channel(result, "ash");
	const Ref<Image> b = channel(result, "sand");
	REQUIRE(a.is_valid());
	REQUIRE(b.is_valid());
	REQUIRE(a->get_format() == Image::FORMAT_R8);
	CHECK(a->get_size() == Vector2i(21, 5));
	const Vector4 uv = result["uv"];
	CHECK(Math::is_equal_approx(uv.x * 10 + uv.z, real_t(20.5 / 21)));
	CHECK(Math::is_equal_approx(uv.y * 2 + uv.w, real_t(4.5 / 5)));
	CHECK(a->get_pixel(6, 2).get_r8() == 128);
	CHECK(b->get_pixel(6, 2).get_r8() == 127);
	CHECK(a->get_pixel(10, 2).get_r8() == 0);
	CHECK(a->get_pixel(16, 2).get_r8() == 255);
	for (int i = 0; i < a->get_data().size(); ++i) {
		CHECK(a->ptr()[i] + b->ptr()[i] == 255);
	}
	upper["priority"] = 0;
	CHECK(channel(flat({ upper, lower }), "ash").is_null());
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation respects parent shares and physical slope and height ranges") {
	Dictionary trail = texture("trail", 0);
	trail["slope_max"] = 0;
	Dictionary rock = texture("rock");
	rock["slope_min"] = 25;
	Dictionary snow = texture("snow", 2);
	snow["height_min"] = 2;
	const Dictionary row = region({ texture("sand", -1, 25), trail, rock, snow });
	const Dictionary result = StreamingWorld::generate_region_textures({ row }, Rect2(0, 0, 4, 2),
			{ 0, 0, 2, 0, 0, 2 }, Vector2i(3, 2), Vector2i(9, 3));
	REQUIRE(bool(result["ok"]));
	const Ref<Image> a = channel(result, "trail");
	const Ref<Image> b = channel(result, "sand");
	const Ref<Image> c = channel(result, "rock");
	const Ref<Image> d = channel(result, "snow");
	REQUIRE(a.is_valid());
	REQUIRE(b.is_valid());
	REQUIRE(c.is_valid());
	REQUIRE(d.is_valid());
	CHECK(a->get_pixel(0, 1).get_r8() == 255);
	CHECK(b->get_pixel(2, 1).get_r8() == 255);
	CHECK(c->get_pixel(4, 1).get_r8() == 255);
	CHECK(d->get_pixel(8, 1).get_r8() == 255);
	CHECK(c->get_pixel(8, 1).get_r8() == 0);
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation samples deterministic clustered patches across partitions") {
	Dictionary grit = texture("grit", 0, 45);
	grit["clustering"] = 30;
	Dictionary row = region({ texture("sand"), grit });
	row["seed"] = -412;
	const Rect2 extent(-32, -16, 64, 32);
	const Vector2i resolution(129, 65);
	const Ref<Image> whole = channel(flat({ row }, extent, resolution), "grit");
	const Ref<Image> left = channel(flat({ row }, Rect2(-32, -16, 32, 32), Vector2i(65, 65)), "grit");
	const Ref<Image> right = channel(flat({ row }, Rect2(0, -16, 32, 32), Vector2i(65, 65)), "grit");
	REQUIRE(whole.is_valid());
	REQUIRE(left.is_valid());
	REQUIRE(right.is_valid());
	CHECK(whole->get_region(Rect2i(0, 0, 65, 65))->get_data() == left->get_data());
	CHECK(whole->get_region(Rect2i(64, 0, 65, 65))->get_data() == right->get_data());
	row["seed"] = 1234;
	const Ref<Image> other = channel(flat({ row }, extent, resolution), "grit");
	REQUIRE(other.is_valid());
	CHECK(whole->get_data() != other->get_data());
	grit["clustering"] = 10;
	const Ref<Image> fine = channel(flat({ row }, extent, resolution), "grit");
	REQUIRE(fine.is_valid());
	CHECK(fine->get_data() != other->get_data());
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation uses neighbour heights at the shared edge") {
	Dictionary rock = texture("rock");
	rock["slope_min"] = 44;
	rock["slope_max"] = 46;
	const Array rows = { region({ rock }) };
	PackedFloat32Array left, right;
	for (int i = 0; i < 4; ++i) {
		left.append_array({ 0, 0, 0, 0, 2 });
		right.append_array({ 0, 0, 2, 4, 6 });
	}
	const Vector2i size(3, 2);
	const Ref<Image> a = channel(StreamingWorld::generate_region_textures(rows, Rect2(-2, 0, 2, 1), left, size, size), "rock");
	const Ref<Image> b = channel(StreamingWorld::generate_region_textures(rows, Rect2(0, 0, 2, 1), right, size, size), "rock");
	REQUIRE(a.is_valid());
	REQUIRE(b.is_valid());
	CHECK(a->get_pixel(2, 1).get_r8() == 255);
	CHECK(a->get_pixel(2, 1) == b->get_pixel(0, 1));
	CHECK(a->get_pixel(1, 1).get_r8() == 0);
	CHECK(b->get_pixel(1, 1).get_r8() == 0);
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation handles empty coverage and rejects inconsistent data") {
	Dictionary disabled = region({ texture("off") });
	disabled["terrain_enabled"] = false;
	const Dictionary empty = flat({ disabled, region({ texture("zero", -1, 0) }) });
	CHECK(bool(empty["ok"]));
	CHECK(Array(empty["weights"]).is_empty());
	CHECK(PackedStringArray(empty["paths"]).is_empty());
	CHECK_FALSE(bool(flat({ region({ texture("cycle", 0) }) })["ok"]));
	CHECK_FALSE(bool(StreamingWorld::generate_region_textures({}, Rect2(0, 0, 1, 1), { 0, 0, 0 }, Vector2i(2, 2), Vector2i(2, 2))["ok"]));
	CHECK_FALSE(bool(flat({}, Rect2(0, 0, 1, 1), Vector2i(1, 2))["ok"]));
	CHECK_FALSE(bool(flat({}, Rect2())["ok"]));
}
} // namespace TestRegionGeneration
#endif
