/**************************************************************************/
/*  test_region_conditions.h                                            */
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
#include "tests/test_macros.h"

namespace TestRegionConditions {
static Dictionary compile_conditions(const Array &p_terms) {
	const Dictionary rule{ { "conditions", p_terms } };
	const Dictionary row{ { "textures", Array{ rule } } };
	return CrimsonRegionConditionPlan::prepare({ row }, 0, 0, false, {}, {}, {});
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation places numeric falloff on either side of the threshold") {
	Dictionary limit{ { "function", "GetTerrainHeight" }, { "op", "<=" }, { "value", 0 }, { "falloff", 0.5 }, { "falloff_mode", "inside" } };
	const Ref<CrimsonRegionConditionPlan> inside = compile_conditions({ limit })["plan"];
	REQUIRE(inside.is_valid());
	CHECK(inside->has_inside_falloff());
	const double expected[] = { 1.0, 0.84375, 0.5, 0.15625, 0.0 };
	for (int i = 0; i < 5; ++i) {
		const double height = -0.5 + i * 0.125;
		CHECK(inside->selected(0, {}, height, 0) == expected[i]);
		CHECK(inside->sample({}, height, 0, -1) == (i == 4 ? -1.0 : expected[i]));
	}
	limit["falloff_mode"] = "outside";
	const Ref<CrimsonRegionConditionPlan> outside = compile_conditions({ limit })["plan"];
	REQUIRE(outside.is_valid());
	CHECK(outside->sample({}, 0, 0, -1) == 1.0);
	CHECK(outside->sample({}, 0.25, 0, -1) == 0.5);
	CHECK(outside->sample({}, 0.5, 0, -1) < 0);
	limit["not"] = true;
	const Ref<CrimsonRegionConditionPlan> reversed = compile_conditions({ limit })["plan"];
	REQUIRE(reversed.is_valid());
	CHECK(reversed->sample({}, -0.25, 0, -1) == 0.5);
	limit["falloff_mode"] = "invalid";
	CHECK_FALSE(bool(compile_conditions({ limit })["ok"]));
	limit.erase("falloff_mode");
	limit["falloff"] = -0.1;
	CHECK_FALSE(bool(compile_conditions({ limit })["ok"]));
	limit["falloff"] = Math::INF;
	CHECK_FALSE(bool(compile_conditions({ limit })["ok"]));
	limit["falloff"] = 1;
	limit["op"] = "==";
	CHECK_FALSE(bool(compile_conditions({ limit })["ok"]));
}

TEST_CASE("[CrimsonWorld][Terrain] Region generation retains fractional factors through condition groups") {
	Dictionary height{ { "function", "GetTerrainHeight" }, { "op", "between" }, { "value", 0 }, { "high", 3 }, { "falloff", 1 } };
	Dictionary slope{ { "function", "GetSlope" }, { "op", ">=" }, { "value", 10 }, { "falloff", 4 } };
	Dictionary group{ { "group", "all" }, { "items", Array{ height, slope } } };
	const Ref<CrimsonRegionConditionPlan> all = compile_conditions({ group })["plan"];
	REQUIRE(all.is_valid());
	CHECK(all->sample({}, 0, 10, -1) == 0.25);
	CHECK(all->sample({}, 3, 10, -1) == 0.25);
	CHECK(all->sample({}, 1.5, 10, -1) == 0.5);
	CHECK(all->sample({}, 4, 10, -1) < 0);
	group["group"] = "any";
	group["not"] = true;
	const Ref<CrimsonRegionConditionPlan> any = compile_conditions({ group })["plan"];
	REQUIRE(any.is_valid());
	CHECK(any->sample({}, 0, 10, -1) == 0.5);
	CHECK(any->sample({}, 0, 11, -1) == 0.15625);
	CHECK(any->sample({}, 1, 10, -1) < 0);
}
} // namespace TestRegionConditions
#endif
