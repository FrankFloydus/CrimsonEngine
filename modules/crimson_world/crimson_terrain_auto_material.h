/**************************************************************************/
/*  crimson_terrain_auto_material.h                                       */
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

#include "core/io/resource.h"
#include "core/math/vector2.h"
#include "scene/resources/material.h"

class TerrainAutoMaterial : public Resource {
	GDCLASS(TerrainAutoMaterial, Resource);

	Ref<BaseMaterial3D> base_material;
	Ref<BaseMaterial3D> rock_material;
	Ref<BaseMaterial3D> mud_material;
	Ref<BaseMaterial3D> ground_cover_material;
	Ref<BaseMaterial3D> soil_material;
	Ref<BaseMaterial3D> scree_material;
	Ref<BaseMaterial3D> rock_b_material;
	Ref<BaseMaterial3D> snow_material;

	Vector2 slope_degrees = Vector2(30, 45);
	bool rock_elevation_enabled = false;
	Vector2 rock_elevation = Vector2(14, 18);
	real_t shore_height = 1.5;
	real_t ground_cover_amount = 0.45;
	real_t pattern_scale = 85.0;
	real_t transition_breakup = 0.55;
	real_t macro_variation = 0.28;
	Vector2 far_blend = Vector2(42, 180);
	real_t height_blend = 0.55;
	Dictionary details;

	void _set_material(Ref<BaseMaterial3D> &r_slot, const Ref<BaseMaterial3D> &p_material);
	void _set_scalar(real_t &r_setting, real_t p_value, real_t p_min, real_t p_max);

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	TerrainAutoMaterial();

	void set_base_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_base_material() const { return base_material; }
	void set_rock_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_rock_material() const { return rock_material; }
	void set_mud_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_mud_material() const { return mud_material; }
	void set_ground_cover_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_ground_cover_material() const { return ground_cover_material; }
	void set_soil_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_soil_material() const { return soil_material; }
	void set_scree_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_scree_material() const { return scree_material; }
	void set_rock_b_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_rock_b_material() const { return rock_b_material; }
	void set_snow_material(const Ref<BaseMaterial3D> &p_material);
	Ref<BaseMaterial3D> get_snow_material() const { return snow_material; }

	void set_slope_degrees(Vector2 p_degrees);
	Vector2 get_slope_degrees() const { return slope_degrees; }
	void set_rock_elevation_enabled(bool p_enabled);
	bool is_rock_elevation_enabled() const { return rock_elevation_enabled; }
	void set_rock_elevation(Vector2 p_elevation);
	Vector2 get_rock_elevation() const { return rock_elevation; }
	void set_shore_height(real_t p_height);
	real_t get_shore_height() const { return shore_height; }

	void set_ground_cover_amount(real_t p_amount);
	real_t get_ground_cover_amount() const { return ground_cover_amount; }
	void set_pattern_scale(real_t p_scale);
	real_t get_pattern_scale() const { return pattern_scale; }
	void set_transition_breakup(real_t p_amount);
	real_t get_transition_breakup() const { return transition_breakup; }
	void set_macro_variation(real_t p_amount);
	real_t get_macro_variation() const { return macro_variation; }
	void set_far_blend(Vector2 p_distances);
	Vector2 get_far_blend() const { return far_blend; }
	void set_height_blend(real_t p_amount);
	real_t get_height_blend() const { return height_blend; }
	void set_details(const Dictionary &p_details);
	Dictionary get_details() const { return details.duplicate(); }
};

#ifdef TOOLS_ENABLED
void register_crimson_terrain_auto_material_inspector();
#endif
