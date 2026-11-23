/**************************************************************************/
/*  crimson_water_profile.h                                               */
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
#include "core/math/color.h"

class CrimsonWaterProfile : public Resource {
	GDCLASS(CrimsonWaterProfile, Resource);

	Color shallow_color = Color(0.328, 0.478, 0.413);
	Color deep_color = Color(0.122, 0.234, 0.246);
	Color reflection_tint = Color(0.82, 0.91, 0.95);

	real_t optical_fog_near = 0.08;
	real_t optical_fog_far = 2.25;
	real_t optical_fog_exponent = 2.65;

	real_t reflectivity = 0.80;
	real_t fresnel_f0 = 0.09;
	real_t reflection_normal_strength = 0.76;
	real_t refraction_displacement = 0.50;

	real_t reflection_depth_weight = 0.35;
	real_t refraction_depth_weight = 0.85;
	real_t normal_depth_weight = 0.20;
	real_t specular_depth_weight = 0.75;

	real_t sun_specular_power = 1050.0;
	real_t sun_specular_magnitude = 2.4;
	real_t sparkle_power = 850.0;
	real_t sparkle_magnitude = 0.35;

	void _set_color(Color &r_color, const Color &p_color);
	void _set_scalar(real_t &r_value, real_t p_value, real_t p_min, real_t p_max);

protected:
	static void _bind_methods();

public:
	void set_shallow_color(const Color &p_color);
	Color get_shallow_color() const { return shallow_color; }
	void set_deep_color(const Color &p_color);
	Color get_deep_color() const { return deep_color; }
	void set_reflection_tint(const Color &p_color);
	Color get_reflection_tint() const { return reflection_tint; }

	void set_optical_fog_near(real_t p_value);
	real_t get_optical_fog_near() const { return optical_fog_near; }
	void set_optical_fog_far(real_t p_value);
	real_t get_optical_fog_far() const { return optical_fog_far; }
	void set_optical_fog_exponent(real_t p_value);
	real_t get_optical_fog_exponent() const { return optical_fog_exponent; }

	void set_reflectivity(real_t p_value);
	real_t get_reflectivity() const { return reflectivity; }
	void set_fresnel_f0(real_t p_value);
	real_t get_fresnel_f0() const { return fresnel_f0; }
	void set_reflection_normal_strength(real_t p_value);
	real_t get_reflection_normal_strength() const { return reflection_normal_strength; }
	void set_refraction_displacement(real_t p_value);
	real_t get_refraction_displacement() const { return refraction_displacement; }

	void set_reflection_depth_weight(real_t p_value);
	real_t get_reflection_depth_weight() const { return reflection_depth_weight; }
	void set_refraction_depth_weight(real_t p_value);
	real_t get_refraction_depth_weight() const { return refraction_depth_weight; }
	void set_normal_depth_weight(real_t p_value);
	real_t get_normal_depth_weight() const { return normal_depth_weight; }
	void set_specular_depth_weight(real_t p_value);
	real_t get_specular_depth_weight() const { return specular_depth_weight; }

	void set_sun_specular_power(real_t p_value);
	real_t get_sun_specular_power() const { return sun_specular_power; }
	void set_sun_specular_magnitude(real_t p_value);
	real_t get_sun_specular_magnitude() const { return sun_specular_magnitude; }
	void set_sparkle_power(real_t p_value);
	real_t get_sparkle_power() const { return sparkle_power; }
	void set_sparkle_magnitude(real_t p_value);
	real_t get_sparkle_magnitude() const { return sparkle_magnitude; }
};
