/**************************************************************************/
/*  crimson_region_conditions.h                                         */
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
#include "core/math/math_funcs.h"
#include "core/object/ref_counted.h"

namespace CrimsonRegionFalloff {
enum Mode { INSIDE, CENTERED, OUTSIDE };

bool parse_mode(const Variant &p_value, Mode &r_mode);

// Signed distance is positive on the eligible side of the threshold.
// Callers handle zero widths to preserve strict and inclusive comparisons.
inline double ramp(double p_distance, double p_width, Mode p_mode) {
	const double offset = p_mode == INSIDE ? 0.0 : (p_mode == CENTERED ? 0.5 : 1.0);
	return Math::smoothstep(0.0, 1.0, offset + p_distance / p_width);
}
} // namespace CrimsonRegionFalloff

// Build catalogs by value so adding another consumer never changes a
// worker's evaluation context or installs mutable process-wide state.
class CrimsonRegionConditionRegistry {
	Vector<PackedStringArray> contexts;

public:
	CrimsonRegionConditionRegistry();
	bool register_context(const String &p_name, const PackedStringArray &p_getters);
	Array catalog() const;
};

// Compiled once for a worker. No scene nodes, mutable dictionaries, Image
// access or resource lookup in the sampling loop. Values use world metres.
class CrimsonRegionConditionPlan : public RefCounted {
	GDCLASS(CrimsonRegionConditionPlan, RefCounted);

	struct Data;
	Data *data = nullptr;

protected:
	static void _bind_methods();

public:
	static Array catalog();
	static Dictionary prepare(const Array &p_rows, int p_region, int p_rule, bool p_objects, const Rect2 &p_bounds, const Dictionary &p_masks, const Dictionary &p_sources);

	// -1 denotes a failed condition. Zero is a valid (zero weight) point.
	double sample(Vector2 p_point, double p_height, double p_slope, double p_parent_distance) const;
	PackedFloat32Array sample_batch(const PackedVector2Array &p_points, const PackedFloat32Array &p_heights, const PackedFloat32Array &p_slopes, const PackedFloat32Array &p_parent_distances) const;
	PackedVector2Array preview_batch(const PackedVector2Array &p_points, const PackedFloat32Array &p_heights, const PackedFloat32Array &p_slopes, const PackedFloat32Array &p_parent_distances, int p_term) const;
	Dictionary visual_guide(int p_term, const PackedFloat32Array &p_heights, Vector2i p_size) const;
	Dictionary inspect(Vector2 p_point, double p_height, double p_slope, double p_parent_distance) const;
	bool needs_slope() const;
	bool has_inside_falloff() const;
	double selected(int p_term, Vector2 p_point, double p_height, double p_slope) const;

	~CrimsonRegionConditionPlan();
};
#endif
