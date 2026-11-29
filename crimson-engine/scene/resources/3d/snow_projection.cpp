/**************************************************************************/
/*  snow_projection.cpp                                                   */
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

#include "snow_projection.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"

void SnowProjection::set_direction(Vector3 p_value) {
	if (!p_value.is_finite() || p_value.is_zero_approx()) {
		p_value = Vector3(0, 1, 0);
	}
	direction = p_value;
	emit_changed();
}

void SnowProjection::set_coverage(float p_value) {
	coverage = Math::is_finite(p_value) ? CLAMP(p_value, 0.0f, 1.0f) : 0.0f;
	emit_changed();
}

void SnowProjection::set_maximum_slope_degrees(float p_value) {
	maximum_slope_degrees = Math::is_finite(p_value) ? CLAMP(p_value, 0.0f, 120.0f) : 70.0f;
	emit_changed();
}

void SnowProjection::set_edge_softness(float p_value) {
	edge_softness = Math::is_finite(p_value) ? CLAMP(p_value, 0.001f, 0.5f) : 0.1f;
	emit_changed();
}

void SnowProjection::set_base_fade_metres(float p_value) {
	base_fade_metres = Math::is_finite(p_value) ? MAX(p_value, 0.0f) : 0.0f;
	emit_changed();
}

void SnowProjection::set_noise_texture(const Ref<Texture2D> &p_value) {
	noise_texture = p_value;
	emit_changed();
}

void SnowProjection::set_noise_repeat_metres(float p_value) {
	noise_repeat_metres = Math::is_finite(p_value) ? MAX(p_value, 0.01f) : 8.0f;
	emit_changed();
}

void SnowProjection::set_noise_strength(float p_value) {
	noise_strength = Math::is_finite(p_value) ? CLAMP(p_value, 0.0f, 1.0f) : 0.25f;
	emit_changed();
}

void SnowProjection::set_albedo_color(Color p_value) {
	albedo_color = p_value;
	emit_changed();
}

void SnowProjection::set_albedo_texture(const Ref<Texture2D> &p_value) {
	albedo_texture = p_value;
	emit_changed();
}

void SnowProjection::set_texture_repeat_metres(float p_value) {
	texture_repeat_metres = Math::is_finite(p_value) ? MAX(p_value, 0.01f) : 24.0f;
	emit_changed();
}

void SnowProjection::set_normal_texture(const Ref<Texture2D> &p_value) {
	normal_texture = p_value;
	emit_changed();
}

void SnowProjection::set_normal_strength(float p_value) {
	normal_strength = Math::is_finite(p_value) ? CLAMP(p_value, 0.0f, 4.0f) : 0.65f;
	emit_changed();
}

void SnowProjection::set_detail_normal_texture(const Ref<Texture2D> &p_value) {
	detail_normal_texture = p_value;
	emit_changed();
}

void SnowProjection::set_detail_repeat_metres(float p_value) {
	detail_repeat_metres = Math::is_finite(p_value) ? MAX(p_value, 0.01f) : 3.0f;
	emit_changed();
}

void SnowProjection::set_detail_normal_strength(float p_value) {
	detail_normal_strength = Math::is_finite(p_value) ? CLAMP(p_value, 0.0f, 4.0f) : 0.25f;
	emit_changed();
}

void SnowProjection::set_specular_color(Color p_value) {
	specular_color = p_value;
	emit_changed();
}

void SnowProjection::set_specular_strength(float p_value) {
	specular_strength = Math::is_finite(p_value) ? MAX(p_value, 0.0f) : 0.12f;
	emit_changed();
}

void SnowProjection::set_specular_exponent(float p_value) {
	specular_exponent = Math::is_finite(p_value) ? CLAMP(p_value, 1.0f, 510.0f) : 30.0f;
	emit_changed();
}

void SnowProjection::set_gloss_texture(const Ref<Texture2D> &p_value) {
	gloss_texture = p_value;
	emit_changed();
}

void SnowProjection::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_direction", "value"), &SnowProjection::set_direction);
	ClassDB::bind_method(D_METHOD("get_direction"), &SnowProjection::get_direction);
	ClassDB::bind_method(D_METHOD("set_coverage", "value"), &SnowProjection::set_coverage);
	ClassDB::bind_method(D_METHOD("get_coverage"), &SnowProjection::get_coverage);
	ClassDB::bind_method(D_METHOD("set_maximum_slope_degrees", "value"), &SnowProjection::set_maximum_slope_degrees);
	ClassDB::bind_method(D_METHOD("get_maximum_slope_degrees"), &SnowProjection::get_maximum_slope_degrees);
	ClassDB::bind_method(D_METHOD("set_edge_softness", "value"), &SnowProjection::set_edge_softness);
	ClassDB::bind_method(D_METHOD("get_edge_softness"), &SnowProjection::get_edge_softness);
	ClassDB::bind_method(D_METHOD("set_base_fade_metres", "value"), &SnowProjection::set_base_fade_metres);
	ClassDB::bind_method(D_METHOD("get_base_fade_metres"), &SnowProjection::get_base_fade_metres);
	ClassDB::bind_method(D_METHOD("set_noise_texture", "texture"), &SnowProjection::set_noise_texture);
	ClassDB::bind_method(D_METHOD("get_noise_texture"), &SnowProjection::get_noise_texture);
	ClassDB::bind_method(D_METHOD("set_noise_repeat_metres", "value"), &SnowProjection::set_noise_repeat_metres);
	ClassDB::bind_method(D_METHOD("get_noise_repeat_metres"), &SnowProjection::get_noise_repeat_metres);
	ClassDB::bind_method(D_METHOD("set_noise_strength", "value"), &SnowProjection::set_noise_strength);
	ClassDB::bind_method(D_METHOD("get_noise_strength"), &SnowProjection::get_noise_strength);
	ClassDB::bind_method(D_METHOD("set_albedo_color", "value"), &SnowProjection::set_albedo_color);
	ClassDB::bind_method(D_METHOD("get_albedo_color"), &SnowProjection::get_albedo_color);
	ClassDB::bind_method(D_METHOD("set_albedo_texture", "texture"), &SnowProjection::set_albedo_texture);
	ClassDB::bind_method(D_METHOD("get_albedo_texture"), &SnowProjection::get_albedo_texture);
	ClassDB::bind_method(D_METHOD("set_texture_repeat_metres", "value"), &SnowProjection::set_texture_repeat_metres);
	ClassDB::bind_method(D_METHOD("get_texture_repeat_metres"), &SnowProjection::get_texture_repeat_metres);
	ClassDB::bind_method(D_METHOD("set_normal_texture", "texture"), &SnowProjection::set_normal_texture);
	ClassDB::bind_method(D_METHOD("get_normal_texture"), &SnowProjection::get_normal_texture);
	ClassDB::bind_method(D_METHOD("set_normal_strength", "value"), &SnowProjection::set_normal_strength);
	ClassDB::bind_method(D_METHOD("get_normal_strength"), &SnowProjection::get_normal_strength);
	ClassDB::bind_method(D_METHOD("set_detail_normal_texture", "texture"), &SnowProjection::set_detail_normal_texture);
	ClassDB::bind_method(D_METHOD("get_detail_normal_texture"), &SnowProjection::get_detail_normal_texture);
	ClassDB::bind_method(D_METHOD("set_detail_repeat_metres", "value"), &SnowProjection::set_detail_repeat_metres);
	ClassDB::bind_method(D_METHOD("get_detail_repeat_metres"), &SnowProjection::get_detail_repeat_metres);
	ClassDB::bind_method(D_METHOD("set_detail_normal_strength", "value"), &SnowProjection::set_detail_normal_strength);
	ClassDB::bind_method(D_METHOD("get_detail_normal_strength"), &SnowProjection::get_detail_normal_strength);
	ClassDB::bind_method(D_METHOD("set_specular_color", "value"), &SnowProjection::set_specular_color);
	ClassDB::bind_method(D_METHOD("get_specular_color"), &SnowProjection::get_specular_color);
	ClassDB::bind_method(D_METHOD("set_specular_strength", "value"), &SnowProjection::set_specular_strength);
	ClassDB::bind_method(D_METHOD("get_specular_strength"), &SnowProjection::get_specular_strength);
	ClassDB::bind_method(D_METHOD("set_specular_exponent", "value"), &SnowProjection::set_specular_exponent);
	ClassDB::bind_method(D_METHOD("get_specular_exponent"), &SnowProjection::get_specular_exponent);
	ClassDB::bind_method(D_METHOD("set_gloss_texture", "texture"), &SnowProjection::set_gloss_texture);
	ClassDB::bind_method(D_METHOD("get_gloss_texture"), &SnowProjection::get_gloss_texture);

	ADD_GROUP("Coverage", "");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "direction"), "set_direction", "get_direction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coverage", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_coverage", "get_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "maximum_slope_degrees", PROPERTY_HINT_RANGE, "0.0,120.0,0.1,degrees"), "set_maximum_slope_degrees", "get_maximum_slope_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "edge_softness", PROPERTY_HINT_RANGE, "0.001,0.5,0.001"), "set_edge_softness", "get_edge_softness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "base_fade_metres", PROPERTY_HINT_RANGE, "0.0,1000.0,0.1,or_greater,suffix:m"), "set_base_fade_metres", "get_base_fade_metres");

	ADD_GROUP("Noise", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "noise_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_noise_texture", "get_noise_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "noise_repeat_metres", PROPERTY_HINT_RANGE, "0.01,500.0,0.01,or_greater,suffix:m"), "set_noise_repeat_metres", "get_noise_repeat_metres");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "noise_strength", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_noise_strength", "get_noise_strength");

	ADD_GROUP("Surface", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "albedo_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_albedo_color", "get_albedo_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "albedo_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_albedo_texture", "get_albedo_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "texture_repeat_metres", PROPERTY_HINT_RANGE, "0.01,500.0,0.01,or_greater,suffix:m"), "set_texture_repeat_metres", "get_texture_repeat_metres");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "normal_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_normal_texture", "get_normal_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "normal_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.01"), "set_normal_strength", "get_normal_strength");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "detail_normal_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_detail_normal_texture", "get_detail_normal_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "detail_repeat_metres", PROPERTY_HINT_RANGE, "0.01,500.0,0.01,or_greater,suffix:m"), "set_detail_repeat_metres", "get_detail_repeat_metres");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "detail_normal_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.01"), "set_detail_normal_strength", "get_detail_normal_strength");

	ADD_GROUP("Specular", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "specular_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_specular_color", "get_specular_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,or_greater"), "set_specular_strength", "get_specular_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_exponent", PROPERTY_HINT_RANGE, "1.0,510.0,0.1"), "set_specular_exponent", "get_specular_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "gloss_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_gloss_texture", "get_gloss_texture");
}
