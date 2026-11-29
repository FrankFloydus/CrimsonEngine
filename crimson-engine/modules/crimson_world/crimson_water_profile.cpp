/**************************************************************************/
/*  crimson_water_profile.cpp                                             */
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

#include "crimson_water_profile.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

void CrimsonWaterProfile::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_shallow_color", "color"), &CrimsonWaterProfile::set_shallow_color);
	ClassDB::bind_method(D_METHOD("get_shallow_color"), &CrimsonWaterProfile::get_shallow_color);
	ClassDB::bind_method(D_METHOD("set_deep_color", "color"), &CrimsonWaterProfile::set_deep_color);
	ClassDB::bind_method(D_METHOD("get_deep_color"), &CrimsonWaterProfile::get_deep_color);
	ClassDB::bind_method(D_METHOD("set_reflection_tint", "color"), &CrimsonWaterProfile::set_reflection_tint);
	ClassDB::bind_method(D_METHOD("get_reflection_tint"), &CrimsonWaterProfile::get_reflection_tint);

	ClassDB::bind_method(D_METHOD("set_optical_fog_near", "value"), &CrimsonWaterProfile::set_optical_fog_near);
	ClassDB::bind_method(D_METHOD("get_optical_fog_near"), &CrimsonWaterProfile::get_optical_fog_near);
	ClassDB::bind_method(D_METHOD("set_optical_fog_far", "value"), &CrimsonWaterProfile::set_optical_fog_far);
	ClassDB::bind_method(D_METHOD("get_optical_fog_far"), &CrimsonWaterProfile::get_optical_fog_far);
	ClassDB::bind_method(D_METHOD("set_optical_fog_exponent", "value"), &CrimsonWaterProfile::set_optical_fog_exponent);
	ClassDB::bind_method(D_METHOD("get_optical_fog_exponent"), &CrimsonWaterProfile::get_optical_fog_exponent);

	ClassDB::bind_method(D_METHOD("set_reflectivity", "value"), &CrimsonWaterProfile::set_reflectivity);
	ClassDB::bind_method(D_METHOD("get_reflectivity"), &CrimsonWaterProfile::get_reflectivity);
	ClassDB::bind_method(D_METHOD("set_fresnel_f0", "value"), &CrimsonWaterProfile::set_fresnel_f0);
	ClassDB::bind_method(D_METHOD("get_fresnel_f0"), &CrimsonWaterProfile::get_fresnel_f0);
	ClassDB::bind_method(D_METHOD("set_reflection_normal_strength", "value"), &CrimsonWaterProfile::set_reflection_normal_strength);
	ClassDB::bind_method(D_METHOD("get_reflection_normal_strength"), &CrimsonWaterProfile::get_reflection_normal_strength);
	ClassDB::bind_method(D_METHOD("set_refraction_displacement", "value"), &CrimsonWaterProfile::set_refraction_displacement);
	ClassDB::bind_method(D_METHOD("get_refraction_displacement"), &CrimsonWaterProfile::get_refraction_displacement);

	ClassDB::bind_method(D_METHOD("set_reflection_depth_weight", "value"), &CrimsonWaterProfile::set_reflection_depth_weight);
	ClassDB::bind_method(D_METHOD("get_reflection_depth_weight"), &CrimsonWaterProfile::get_reflection_depth_weight);
	ClassDB::bind_method(D_METHOD("set_refraction_depth_weight", "value"), &CrimsonWaterProfile::set_refraction_depth_weight);
	ClassDB::bind_method(D_METHOD("get_refraction_depth_weight"), &CrimsonWaterProfile::get_refraction_depth_weight);
	ClassDB::bind_method(D_METHOD("set_normal_depth_weight", "value"), &CrimsonWaterProfile::set_normal_depth_weight);
	ClassDB::bind_method(D_METHOD("get_normal_depth_weight"), &CrimsonWaterProfile::get_normal_depth_weight);
	ClassDB::bind_method(D_METHOD("set_specular_depth_weight", "value"), &CrimsonWaterProfile::set_specular_depth_weight);
	ClassDB::bind_method(D_METHOD("get_specular_depth_weight"), &CrimsonWaterProfile::get_specular_depth_weight);

	ClassDB::bind_method(D_METHOD("set_sun_specular_power", "value"), &CrimsonWaterProfile::set_sun_specular_power);
	ClassDB::bind_method(D_METHOD("get_sun_specular_power"), &CrimsonWaterProfile::get_sun_specular_power);
	ClassDB::bind_method(D_METHOD("set_sun_specular_magnitude", "value"), &CrimsonWaterProfile::set_sun_specular_magnitude);
	ClassDB::bind_method(D_METHOD("get_sun_specular_magnitude"), &CrimsonWaterProfile::get_sun_specular_magnitude);
	ClassDB::bind_method(D_METHOD("set_sparkle_power", "value"), &CrimsonWaterProfile::set_sparkle_power);
	ClassDB::bind_method(D_METHOD("get_sparkle_power"), &CrimsonWaterProfile::get_sparkle_power);
	ClassDB::bind_method(D_METHOD("set_sparkle_magnitude", "value"), &CrimsonWaterProfile::set_sparkle_magnitude);
	ClassDB::bind_method(D_METHOD("get_sparkle_magnitude"), &CrimsonWaterProfile::get_sparkle_magnitude);

	ADD_GROUP("Color", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "shallow_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_shallow_color", "get_shallow_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "deep_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_deep_color", "get_deep_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "reflection_tint", PROPERTY_HINT_COLOR_NO_ALPHA), "set_reflection_tint", "get_reflection_tint");

	ADD_GROUP("Above-Water Optical Fog", "optical_fog_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "optical_fog_near", PROPERTY_HINT_RANGE, "-1000,1000,0.01,suffix:m"), "set_optical_fog_near", "get_optical_fog_near");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "optical_fog_far", PROPERTY_HINT_RANGE, "0,1000,0.01,suffix:m"), "set_optical_fog_far", "get_optical_fog_far");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "optical_fog_exponent", PROPERTY_HINT_RANGE, "0.1,8,0.01"), "set_optical_fog_exponent", "get_optical_fog_exponent");

	ADD_GROUP("Reflection and Refraction", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "reflectivity", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_reflectivity", "get_reflectivity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fresnel_f0", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_fresnel_f0", "get_fresnel_f0");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "reflection_normal_strength", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_reflection_normal_strength", "get_reflection_normal_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "refraction_displacement", PROPERTY_HINT_RANGE, "0,5,0.01,suffix:m"), "set_refraction_displacement", "get_refraction_displacement");

	ADD_GROUP("Depth Modulation", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "reflection_depth_weight", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_reflection_depth_weight", "get_reflection_depth_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "refraction_depth_weight", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_refraction_depth_weight", "get_refraction_depth_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "normal_depth_weight", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_normal_depth_weight", "get_normal_depth_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_depth_weight", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_specular_depth_weight", "get_specular_depth_weight");

	ADD_GROUP("Sun Highlights", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_specular_power", PROPERTY_HINT_RANGE, "1,8192,1"), "set_sun_specular_power", "get_sun_specular_power");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_specular_magnitude", PROPERTY_HINT_RANGE, "0,32,0.01"), "set_sun_specular_magnitude", "get_sun_specular_magnitude");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sparkle_power", PROPERTY_HINT_RANGE, "1,8192,1"), "set_sparkle_power", "get_sparkle_power");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sparkle_magnitude", PROPERTY_HINT_RANGE, "0,32,0.01"), "set_sparkle_magnitude", "get_sparkle_magnitude");
}

void CrimsonWaterProfile::_set_color(Color &r_color, const Color &p_color) {
	ERR_FAIL_COND(!Math::is_finite(p_color.r) || !Math::is_finite(p_color.g) || !Math::is_finite(p_color.b));

	const Color rgb(CLAMP(p_color.r, 0.0f, 1.0f), CLAMP(p_color.g, 0.0f, 1.0f), CLAMP(p_color.b, 0.0f, 1.0f));
	if (r_color == rgb) {
		return;
	}
	r_color = rgb;
	emit_changed();
}

void CrimsonWaterProfile::_set_scalar(real_t &r_value, real_t p_value, real_t p_min, real_t p_max) {
	ERR_FAIL_COND(!Math::is_finite(p_value));

	const real_t value = CLAMP(p_value, p_min, p_max);
	if (r_value == value) {
		return;
	}
	r_value = value;
	emit_changed();
}

void CrimsonWaterProfile::set_shallow_color(const Color &p_color) {
	_set_color(shallow_color, p_color);
}

void CrimsonWaterProfile::set_deep_color(const Color &p_color) {
	_set_color(deep_color, p_color);
}

void CrimsonWaterProfile::set_reflection_tint(const Color &p_color) {
	_set_color(reflection_tint, p_color);
}

void CrimsonWaterProfile::set_optical_fog_near(real_t p_value) {
	_set_scalar(optical_fog_near, p_value, -1000.0, 1000.0);
}

void CrimsonWaterProfile::set_optical_fog_far(real_t p_value) {
	_set_scalar(optical_fog_far, p_value, 0.0, 1000.0);
}

void CrimsonWaterProfile::set_optical_fog_exponent(real_t p_value) {
	_set_scalar(optical_fog_exponent, p_value, 0.1, 8.0);
}

void CrimsonWaterProfile::set_reflectivity(real_t p_value) {
	_set_scalar(reflectivity, p_value, 0.0, 1.0);
}

void CrimsonWaterProfile::set_fresnel_f0(real_t p_value) {
	_set_scalar(fresnel_f0, p_value, 0.0, 1.0);
}

void CrimsonWaterProfile::set_reflection_normal_strength(real_t p_value) {
	_set_scalar(reflection_normal_strength, p_value, 0.0, 2.0);
}

void CrimsonWaterProfile::set_refraction_displacement(real_t p_value) {
	_set_scalar(refraction_displacement, p_value, 0.0, 5.0);
}

void CrimsonWaterProfile::set_reflection_depth_weight(real_t p_value) {
	_set_scalar(reflection_depth_weight, p_value, 0.0, 1.0);
}

void CrimsonWaterProfile::set_refraction_depth_weight(real_t p_value) {
	_set_scalar(refraction_depth_weight, p_value, 0.0, 1.0);
}

void CrimsonWaterProfile::set_normal_depth_weight(real_t p_value) {
	_set_scalar(normal_depth_weight, p_value, 0.0, 1.0);
}

void CrimsonWaterProfile::set_specular_depth_weight(real_t p_value) {
	_set_scalar(specular_depth_weight, p_value, 0.0, 1.0);
}

void CrimsonWaterProfile::set_sun_specular_power(real_t p_value) {
	_set_scalar(sun_specular_power, p_value, 1.0, 8192.0);
}

void CrimsonWaterProfile::set_sun_specular_magnitude(real_t p_value) {
	_set_scalar(sun_specular_magnitude, p_value, 0.0, 32.0);
}

void CrimsonWaterProfile::set_sparkle_power(real_t p_value) {
	_set_scalar(sparkle_power, p_value, 1.0, 8192.0);
}

void CrimsonWaterProfile::set_sparkle_magnitude(real_t p_value) {
	_set_scalar(sparkle_magnitude, p_value, 0.0, 32.0);
}
