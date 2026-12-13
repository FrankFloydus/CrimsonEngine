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
#include "../crimson_region_conditions.h"
#include "../directional_material.h"
#include "test_region_conditions.h"
#include "../crimson_region_generation.h"
#include "../streaming_world.h"

#include "core/io/image.h"
#include "tests/test_macros.h"

namespace TestRegionGeneration {
TEST_CASE("[CrimsonWorld][DirectionalMaterial] Projection preserves shared bases and uses texture set scale") {
	Ref<StandardMaterial3D> surface;
	surface.instantiate();
	surface->set_uv1_scale(Vector3(0.5, 0.5, 0.5));
	surface->set_albedo(Color(0.25, 0.5, 0.75));
	Ref<DirectionalMaterial> projection;
	projection.instantiate();
	projection->use_texture_set(surface);
	CHECK(projection->get_albedo_color() == surface->get_albedo());
	CHECK(projection->get_texture_repeat_metres() == 2.0f);
	Ref<WeatherMaterial3D> base;
	base.instantiate();
	const Ref<WeatherMaterial3D> coated = projection->project_onto(base);
	CHECK(coated != base);
	CHECK(coated->get_authored_snow_projection().ptr() == projection.ptr());
	CHECK(coated->is_weather_enabled());
	CHECK(base->is_weather_enabled());
	CHECK(base->get_authored_snow_projection().is_null());
	base->set_weather_enabled(false);
	CHECK_FALSE(projection->project_onto(base)->is_weather_enabled());
}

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

TEST_CASE("[CrimsonWorld][Terrain] Region generation softens the snow and ice threshold without changing clustered shares at zero width") {
	const double expected[] = { 1.0, 0.84375, 0.5, 0.15625, 0.0 };
	for (int density : { 30, 100 }) {
		Dictionary ice = texture("ice", 0, density);
		ice["clustering"] = 65;
		ice["slope_max"] = 8;
		Dictionary row = region({ texture("snow"), ice });
		row["seed"] = 72;
		const Rect2 extent(-32, -16, 64, 32);
		const Vector2i resolution(65, 33);
		const Ref<Image> baseline = channel(flat({ row }, extent, resolution), "ice");
		REQUIRE(baseline.is_valid());
		for (int i = 0; i < 5; ++i) {
			const float rise = float(64 * Math::tan(Math::deg_to_rad(6.0 + i)));
			const auto generate = [&]() {
				return StreamingWorld::generate_region_textures({ row }, extent, { 0, rise, 0, rise }, Vector2i(2, 2), resolution);
			};
			ice["slope_falloff"] = 0.0;
			const Ref<Image> hard = channel(generate(), "ice");
			if (i <= 2) {
				REQUIRE(hard.is_valid());
				CHECK(hard->get_data() == baseline->get_data());
			} else {
				CHECK(hard.is_null());
			}
			ice["slope_falloff"] = 4.0;
			const Dictionary soft = generate();
			REQUIRE(bool(soft["ok"]));
			const Ref<Image> snow = channel(soft, "snow");
			const Ref<Image> weight = channel(soft, "ice");
			for (int j = 0; j < resolution.x * resolution.y; ++j) {
				const int amount = weight.is_valid() ? weight->ptr()[j] : 0;
				CHECK(Math::abs(amount - baseline->ptr()[j] * expected[i]) <= (density == 100 ? 0.501 : 1.0));
				CHECK(amount + (snow.is_valid() ? snow->ptr()[j] : 0) == 255);
			}
		}
	}
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation conserves parent and sibling shares at overlapping elevation limits") {
	Dictionary rock = texture("rock");
	rock["height_min"] = 0.0;
	rock["height_falloff"] = 4.0;
	rock["slope_falloff"] = 4.0; // 0 and 90 degrees are open.
	Dictionary moss = texture("moss", 1);
	moss["height_max"] = 0.0;
	moss["height_falloff"] = 4.0;
	Dictionary ice = moss.duplicate();
	ice["material"] = "ice";
	ice["height_min"] = 0.0;
	const Dictionary row = region({ texture("sand"), rock, moss, ice });
	const Dictionary result = flat({ row });
	REQUIRE(bool(result["ok"]));
	for (const String &path : PackedStringArray{ "sand", "rock", "moss", "ice" }) {
		const Ref<Image> image = channel(result, path);
		REQUIRE(image.is_valid());
		CHECK(image->ptr()[0] == (path == "sand" ? 127 : path == "ice" ? 64 : 32));
	}
	ice["slope_falloff"] = -0.5;
	CHECK_FALSE(bool(flat({ row })["ok"]));
	ice["slope_falloff"] = 0.0;
	rock["height_falloff"] = Math::NaN;
	CHECK_FALSE(bool(flat({ row })["ok"]));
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

TEST_CASE("[CrimsonWorld][Terrain] Region generation places independent height and slope ramps inside, centered or outside") {
	Dictionary rule = texture("ice", 0);
	rule["height_max"] = 0;
	rule["height_falloff"] = 0.5;
	const Array rows = { region({ texture("snow"), rule }) };
	auto mask = [&]() {
		return StreamingWorld::generate_region_textures(rows, Rect2(0, 0, 1, 1),
				{ -0.5, 0.5, -0.5, 0.5 }, Vector2i(2, 2), Vector2i(9, 3));
	};
	const Ref<Image> centered = channel(mask(), "ice");
	REQUIRE(centered.is_valid());
	CHECK(centered->get_pixel(4, 1).get_r8() == 128);
	rule["height_falloff_mode"] = "inside";
	const Ref<Image> inside = channel(mask(), "ice");
	REQUIRE(inside.is_valid());
	CHECK(inside->get_pixel(0, 1).get_r8() == 255);
	CHECK(inside->get_pixel(2, 1).get_r8() == 128);
	CHECK(inside->get_pixel(4, 1).get_r8() == 0);
	rule["height_falloff_mode"] = "outside";
	const Ref<Image> outside = channel(mask(), "ice");
	REQUIRE(outside.is_valid());
	CHECK(outside->get_pixel(4, 1).get_r8() == 255);
	CHECK(outside->get_pixel(6, 1).get_r8() == 128);
	CHECK(outside->get_pixel(8, 1).get_r8() == 0);
	rule["slope_max"] = 45;
	rule["slope_falloff"] = 10;
	rule["slope_falloff_mode"] = "inside";
	CHECK(channel(mask(), "ice").is_null());
	rule["slope_falloff_mode"] = "outside";
	CHECK(channel(mask(), "ice")->get_pixel(4, 1).get_r8() == 255);
	rule["slope_falloff_mode"] = "unknown";
	CHECK_FALSE(bool(mask()["ok"]));
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation softens only the selected share across a partition boundary") {
	Dictionary rule = texture("ice", 0);
	rule["height_max"] = 0;
	rule["edge_softness"] = 1.0;
	const Array rows = { region({ texture("snow"), rule }) };
	auto generate_half = [&](int p_start, int p_intervals) {
		PackedFloat32Array heights;
		for (int z = -2; z <= 3; z++) {
			for (int x = -2; x <= 4; x++) {
				heights.push_back(p_start + x);
			}
		}
		return StreamingWorld::generate_region_textures(rows, Rect2(p_start, 0, 2, 1),
				heights, Vector2i(3, 2), Vector2i(p_intervals + 1, 3), 2);
	};
	const Dictionary left = generate_half(-2, 8);
	const Dictionary right = generate_half(0, 4);
	const Ref<Image> ice = channel(left, "ice");
	const Ref<Image> snow = channel(left, "snow");
	const Ref<Image> other = channel(right, "ice");
	REQUIRE(ice.is_valid());
	REQUIRE(snow.is_valid());
	REQUIRE(other.is_valid());
	CHECK(ice->get_pixel(8, 1) == other->get_pixel(0, 1));
	CHECK(ice->get_pixel(8, 1).get_r8() > 0);
	CHECK(ice->get_pixel(8, 1).get_r8() < 255);
	for (int x = 0; x <= 8; x++) {
		CHECK(ice->get_pixel(x, 1).get_r8() + snow->get_pixel(x, 1).get_r8() == 255);
	}
	rule["height_falloff_mode"] = "inside";
	rule["height_falloff"] = 0.5;
	CHECK(channel(generate_half(0, 4), "ice").is_null());
	const Ref<Image> inside = channel(generate_half(-2, 32), "ice");
	REQUIRE(inside.is_valid());
	CHECK(inside->get_pixel(31, 1).get_r8() <= 11);
	CHECK(inside->get_pixel(32, 1).get_r8() == 0);
	rule["edge_softness"] = -1;
	CHECK_FALSE(bool(generate_half(0, 4)["ok"]));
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

TEST_CASE("[CrimsonWorld][Terrain] Region generation diagnostic slope is reversible before material aggregation") {
	Dictionary child = texture("sand", 0);
	Dictionary threshold{ { "function", "GetSlope" }, { "op", "<=" }, { "value", 15.0 } };
	child["conditions"] = Array{ threshold };
	Dictionary row = region({ texture("sand"), child });
	row["_inspect_texture"] = 1;
	row["_inspect_term"] = 0;
	const auto ramp = [&]() {
		return StreamingWorld::generate_region_textures({ row }, Rect2(-2, 0, 4, 2), { 0, 2, 0, 2 }, Vector2i(2, 2), Vector2i(9, 3));
	};
	const Dictionary a = ramp();
	REQUIRE(bool(a["ok"]));
	const Dictionary first = a["diagnostic"];
	const Ref<Image> rejected = first["selected"];
	const Ref<Image> available = first["available"];
	REQUIRE(rejected.is_valid());
	CHECK(rejected->get_pixel(4, 1).get_r8() == 0);
	CHECK(available->get_pixel(4, 1).get_r8() == 255);
	threshold["value"] = 35.0;
	const Dictionary b = ramp();
	const Dictionary second = b["diagnostic"];
	const Ref<Image> accepted = second["result"];
	CHECK(accepted->get_pixel(4, 1).get_r8() == 255);
	CHECK(channel(a, "sand")->get_data() == channel(b, "sand")->get_data());
	threshold["value"] = 15.0;
	const Dictionary third = ramp()["diagnostic"];
	const Ref<Image> restored = third["selected"];
	CHECK(rejected->get_data() == restored->get_data());
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation shares typed geometry and rejects invalid groups and contexts") {
	const Array descriptors = CrimsonRegionConditionPlan::catalog();
	REQUIRE(descriptors.size() == 9);
	int geometry = 0;
	for (const Dictionary descriptor : descriptors) {
		const Array contexts = descriptor["contexts"];
		CHECK(contexts.has("Terrain Generation"));
		geometry += contexts.has("World Geometry");
	}
	CHECK(geometry == 5);
	Dictionary steep{ { "function", "GetSlope" }, { "op", ">" }, { "value", 25 } };
	Dictionary disabled{ { "function", "GetTerrainHeight" }, { "op", "<" }, { "value", 200 }, { "enabled", false } };
	Dictionary group{ { "group", "any" }, { "not", true }, { "items", Array{ steep, disabled } } };
	Dictionary rule = texture("grass");
	rule["conditions"] = Array{ group };
	const Array rows = { region({ rule }) };
	const Dictionary compiled = CrimsonRegionConditionPlan::prepare(rows, 0, 0, false, {}, {}, {});
	REQUIRE(bool(compiled["ok"]));
	const Ref<CrimsonRegionConditionPlan> plan = compiled["plan"];
	CHECK(plan->sample({}, -10, 25, -1) == 1.0);
	CHECK(plan->sample({}, -10, 26, -1) < 0);
	steep["enabled"] = false;
	CHECK(channel(flat(rows), "grass").is_valid());
	group["items"] = Array();
	CHECK_FALSE(bool(flat(rows)["ok"]));
	group["items"] = Array{ Dictionary{ { "function", "GetDistanceToParent" }, { "op", "<" }, { "value", 4 } } };
	CHECK_FALSE(bool(flat(rows)["ok"]));
	CHECK(plan->sample({}, -10, 26, -1) < 0);
}

TEST_CASE("[CrimsonWorld][Terrain] Visual guides sample the saved height grid and both contour levels") {
	Dictionary rule = texture("grass");
	rule["conditions"] = Array{ Dictionary{ { "function", "GetTerrainHeight" }, { "op", "between" }, { "value", 2 }, { "high", 6 } } };
	const Dictionary compiled = CrimsonRegionConditionPlan::prepare({ region({ rule }) }, 0, 0, false, Rect2(-8, 0, 8, 8), {}, {});
	REQUIRE(bool(compiled["ok"]));
	const Ref<CrimsonRegionConditionPlan> plan = compiled["plan"];
	const Dictionary guide = plan->visual_guide(0, { 0, 8, 0, 8 }, Vector2i(2, 2));
	const PackedFloat32Array start = guide["start_lines"];
	const PackedFloat32Array end = guide["end_lines"];
	REQUIRE(start.size() == 64 * 4);
	REQUIRE(end.size() == start.size());
	CHECK(start[0] == -6);
	CHECK(end[0] == -2);
	CHECK(PackedFloat32Array(guide["samples"])[32] == 4);
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation resolves merged boundaries corners and influence factors") {
	Dictionary curve{ { "function", "GetDistanceToRegionBoundary" }, { "low", 2 }, { "high", 10 }, { "descending", true } };
	Dictionary rule = texture("grass");
	rule["influences"] = Array{ curve };
	Dictionary row = region({ rule });
	row["points"] = PackedVector2Array{ Vector2(0, 0), Vector2(10, 0), Vector2(12, 0), Vector2(12, 20), Vector2(0, 20) };
	row["areas"] = Array{ PackedVector2Array{ Vector2(8, 0), Vector2(8, 20), Vector2(20, 20), Vector2(20, 0) } };
	const auto compile = [&]() {
		return CrimsonRegionConditionPlan::prepare({ row }, 0, 0, false, {}, {}, {});
	};
	const Dictionary prepared = compile();
	REQUIRE(bool(prepared["ok"]));
	const Ref<CrimsonRegionConditionPlan> plan = prepared["plan"];
	CHECK(plan->sample(Vector2(2, 10), 0, 0, -1) == 1.0);
	CHECK(plan->sample(Vector2(6, 10), 0, 0, -1) == 0.5);
	CHECK(plan->sample(Vector2(10, 10), 0, 0, -1) == 0.0);
	curve["strength"] = 0.5;
	curve["curve"] = "smooth";
	const Ref<CrimsonRegionConditionPlan> half = compile()["plan"];
	CHECK(half->sample(Vector2(6, 10), 0, 0, -1) == 0.75);
	CHECK(half->sample(Vector2(10, 10), 0, 0, -1) == 0.5);
	curve["function"] = "GetDistanceToRegionCorner";
	const Ref<CrimsonRegionConditionPlan> corner = compile()["plan"];
	const Dictionary guide = corner->visual_guide(0, {}, {});
	CHECK(PackedFloat32Array(guide["refs"]).size() == 16);
	const PackedFloat32Array perimeter = guide["outline"];
	REQUIRE(perimeter.size() >= 16);
	for (int i = 0; i < perimeter.size(); i += 4) {
		const float x = (perimeter[i] + perimeter[i + 2]) * 0.5f;
		const float z = (perimeter[i + 1] + perimeter[i + 3]) * 0.5f;
		CHECK((x == 0 || x == 20 || z == 0 || z == 20));
	}
	CHECK(double(guide["low"]) == 2.0);
	CHECK(double(guide["high"]) == 10.0);
	CHECK(corner->visual_guide(1, {}, {}).is_empty());
	CHECK(corner->sample(Vector2(10, 0), 0, 0, -1) == 0.5);
	CHECK(corner->sample(Vector2(20, 0), 0, 0, -1) == 1.0);
	curve["args"] = Dictionary{ { "corner", Array{ 0.0, 0.0 } } };
	curve["strength"] = 1.0;
	curve["high"] = 20;
	const Ref<CrimsonRegionConditionPlan> fixed = compile()["plan"];
	REQUIRE(fixed.is_valid());
	CHECK(Array(fixed->visual_guide(0, {}, {})["origin"]).size() == 2);
	double previous = 1;
	for (int x = 0; x <= 20; ++x) {
		const double value = fixed->sample(Vector2(x, 0), 0, 0, -1);
		CHECK(value <= previous);
		previous = value;
	}
	CHECK(previous == 0.0);
	curve["args"] = Dictionary{ { "corner", Array{ 8, 0 } } };
	CHECK_FALSE(bool(compile()["ok"]));
	curve["high"] = 1;
	CHECK_FALSE(bool(compile()["ok"]));
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation indexes resolved sources and treats missing neighbours separately") {
	Dictionary args{ { "source", "tree" }, { "radius", 5 } };
	Dictionary nearby{ { "function", "GetDistanceToObject" }, { "args", args }, { "op", "<=" }, { "value", 5 } };
	Dictionary first{ { "rule_id", "tree" } };
	Dictionary second{ { "rule_id", "flower" }, { "conditions", Array{ nearby } } };
	Dictionary row{ { "objects", Array{ first, second } } };
	PackedVector2Array positions{ Vector2(-2, 0), Vector2(2, 0) };
	for (int i = 0; i < 32; ++i) {
		positions.push_back(Vector2(80 + i, 12));
	}
	const Dictionary sources{ { "tree", positions } };
	const auto compile = [&]() {
		return CrimsonRegionConditionPlan::prepare({ row }, 0, 1, true, Rect2(-10, -10, 20, 20), {}, sources);
	};
	const Dictionary compiled = compile();
	REQUIRE(bool(compiled["ok"]));
	const Ref<CrimsonRegionConditionPlan> plan = compiled["plan"];
	CHECK(PackedFloat32Array(plan->visual_guide(0, {}, {})["refs"]).size() == 8);
	const PackedFloat32Array result = plan->sample_batch({ Vector2(-7, 0), Vector2(7, 0), Vector2(8, 0) }, { 0, 0, 0 }, { 0, 0, 0 }, {});
	REQUIRE(result.size() == 3);
	CHECK(result[0] == 1);
	CHECK(result[1] == 1);
	CHECK(result[2] == -1);
	const Array details = plan->inspect(Vector2(8, 0), 0, 0, -1)["terms"];
	REQUIRE(details.size() == 1);
	const Dictionary item = details[0];
	CHECK_FALSE(bool(item["match"]));
	CHECK(item["raw"].get_type() == Variant::NIL);
	args["source"] = "flower";
	CHECK_FALSE(bool(compile()["ok"]));
	args["source"] = "removed";
	CHECK_FALSE(bool(compile()["ok"]));
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation applies patches at full density and preserves parent coverage") {
	Dictionary child = texture("grass", 0);
	Dictionary distribution{ { "mode", "patches" }, { "scale", 4.0 }, { "strength", 1.0 } };
	child["distribution"] = distribution;
	const Array rows = { region({ texture("base"), child }) };
	const Dictionary output = flat(rows, Rect2(-32, -32, 64, 64), Vector2i(65, 65));
	const Ref<Image> base = channel(output, "base");
	const Ref<Image> grass = channel(output, "grass");
	REQUIRE(base.is_valid());
	REQUIRE(grass.is_valid());
	for (int i = 0; i < 65 * 65; ++i) {
		CHECK(base->ptr()[i] + grass->ptr()[i] == 255);
	}
	const Ref<Image> left = channel(flat(rows, Rect2(-32, -32, 32, 64), Vector2i(33, 65)), "grass");
	REQUIRE(left.is_valid());
	for (int i = 0; i < 65; ++i) {
		CHECK(left->ptr()[i * 33 + 32] == grass->ptr()[i * 65 + 32]);
	}
	distribution["strength"] = 0.0;
	CHECK(channel(flat(rows), "base").is_null());
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation registers an independent consumer and isolates preview terms in batches") {
	CrimsonRegionConditionRegistry registry;
	CHECK_FALSE(registry.register_context("Survey", { "GetSlope", "Unknown" }));
	CHECK(registry.register_context("Survey", { "GetSlope", "GetTerrainHeight" }));
	CHECK_FALSE(registry.register_context("Survey", { "GetSlope" }));
	int registered = 0;
	for (const Dictionary descriptor : registry.catalog()) {
		registered += Array(descriptor["contexts"]).has("Survey");
	}
	CHECK(registered == 2);
	for (const Dictionary descriptor : CrimsonRegionConditionPlan::catalog()) {
		CHECK_FALSE(Array(descriptor["contexts"]).has("Survey"));
	}

	Dictionary condition{ { "function", "GetSlope" }, { "op", "<=" }, { "value", 15 } };
	Dictionary influence{ { "function", "GetDistanceToParent" }, { "low", 2 }, { "high", 10 }, { "descending", true } };
	Dictionary child{ { "parent", 0 }, { "conditions", Array{ condition } }, { "influences", Array{ influence } } };
	Dictionary row{ { "objects", Array{ Dictionary(), child } } };
	const Dictionary compiled = CrimsonRegionConditionPlan::prepare({ row }, 0, 1, true, {}, {}, {});
	REQUIRE(bool(compiled["ok"]));
	const Ref<CrimsonRegionConditionPlan> plan = compiled["plan"];
	const PackedVector2Array points{ Vector2(), Vector2(1, 0), Vector2(2, 0) };
	const PackedVector2Array preview = plan->preview_batch(points, { 0, 0, 0 }, { 15, 16, 15 }, { 2, 6, 10 }, 1);
	REQUIRE(preview.size() == 3);
	CHECK(preview[0] == Vector2(1, 1));
	CHECK(preview[1] == Vector2(-1, 0.5));
	CHECK(preview[2] == Vector2(0, 0));
	CHECK(plan->sample({}, 0, 15, -1) == -1);
	CHECK(plan->preview_batch(points, {}, {}, {}, -2).is_empty());
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation snapshots generated masks and rejects invalid values") {
	const Ref<Image> image = Image::create_from_data(2, 2, false, Image::FORMAT_R8, { 0, 255, 0, 255 });
	const Dictionary masks{ { "sand", image } };
	Dictionary condition{ { "function", "GetLandscapeTextureWeight" }, { "args", Dictionary{ { "texture", "sand" } } }, { "op", ">=" }, { "value", 0.5 } };
	Dictionary rule{ { "conditions", Array{ condition } } };
	const Dictionary row{ { "objects", Array{ rule } } };
	const auto compile = [&]() {
		return CrimsonRegionConditionPlan::prepare({ row }, 0, 0, true, Rect2(-2, -2, 4, 4), masks, {});
	};
	const Dictionary compiled = compile();
	REQUIRE(bool(compiled["ok"]));
	const Ref<CrimsonRegionConditionPlan> plan = compiled["plan"];
	image->fill(Color(0, 0, 0));
	CHECK(plan->sample(Vector2(), 0, 0, 0) == 1.0);
	CHECK(plan->sample(Vector2(-1, 0), 0, 0, 0) == -1.0);
	condition["value"] = 50;
	CHECK_FALSE(bool(compile()["ok"]));
	condition["value"] = Math::NaN;
	CHECK_FALSE(bool(compile()["ok"]));
	condition["value"] = "0.5";
	CHECK_FALSE(bool(compile()["ok"]));
}

TEST_CASE("[CrimsonWorld][Terrain] Joint footprints include both samples of a shared edge") {
	const Vector2i size(65, 65);
	PackedByteArray west;
	for (int side = 0; side < 2; side++) {
		const int edge = side == 0 ? 64 : 0;
		const Rect2 bounds(side == 0 ? -16 : 0, 0, 16, 16);
		Dictionary stamp{ { "index", 0 }, { "center", Vector2(0.25 * edge, 8) }, { "radius", 2 },
			{ "first", Vector2i(MAX(0, edge - 8), 24) }, { "last", Vector2i(MIN(64, edge + 8), 40) } };
		CHECK_FALSE(bool(paint_crimson_region_footprints(Array{ stamp }, bounds, size, Array(), 1)["ok"]));
		stamp["shared_border"] = true;
		Dictionary result = paint_crimson_region_footprints(Array{ stamp }, bounds, size, Array(), 1);
		REQUIRE(bool(result["ok"]));
		REQUIRE(result.has("weights"));
		Ref<Image> mask = Array(result["weights"])[0];
		REQUIRE(mask.is_valid());
		const PackedByteArray pixels = mask->get_data();
		CHECK(pixels[32 * 65 + edge] == 255);
		if (side == 0) {
			west = pixels;
		} else {
			for (int z = 0; z < 65; z++) {
				CHECK(west[z * 65 + 64] == pixels[z * 65]);
			}
		}
	}
}
} // namespace TestRegionGeneration
#endif
