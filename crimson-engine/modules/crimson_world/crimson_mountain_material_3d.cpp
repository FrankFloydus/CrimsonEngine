/**************************************************************************/
/*  crimson_mountain_material_3d.cpp                                       */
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

#include "crimson_mountain_material_3d.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

Mutex CrimsonMountainMaterial3D::shader_mutex;
RID CrimsonMountainMaterial3D::shader;

RID CrimsonMountainMaterial3D::_get_shared_shader() {
	MutexLock lock(shader_mutex);
	if (shader.is_null()) {
		RenderingServer *rendering_server = RenderingServer::get_singleton();
		shader = rendering_server->shader_create();
		rendering_server->shader_set_code(shader, R"(
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform vec4 rock_base_color : source_color = vec4(0.416, 0.408, 0.392, 1.0);
uniform sampler2D rock_albedo_texture : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_roughness_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool has_rock_albedo_texture = false;
uniform bool has_rock_normal_texture = false;
uniform bool has_rock_roughness_texture = false;
uniform float rock_repeat_metres = 8.1;
uniform float rock_normal_scale = 1.0;
uniform float rock_roughness = 0.83;

uniform bool snow_enabled = true;
uniform vec4 snow_base_color : source_color = vec4(0.9, 0.925, 0.95, 1.0);
uniform sampler2D snow_albedo_texture : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D snow_normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D snow_roughness_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool has_snow_albedo_texture = false;
uniform bool has_snow_normal_texture = false;
uniform bool has_snow_roughness_texture = false;
uniform float snow_repeat_metres = 2.8;
uniform float snow_normal_scale = 0.65;
uniform float snow_roughness = 0.94;

varying vec3 position_metres;
varying vec3 projection_normal;

struct LayerProjection {
	vec2 x;
	vec2 y;
	vec2 z;
	vec3 weights;
	vec3 axis_sign;
};

vec3 axis_lengths(mat3 basis) {
	return max(vec3(length(basis[0]), length(basis[1]), length(basis[2])), vec3(0.0001));
}

void vertex() {
	vec3 scale = axis_lengths(mat3(MODEL_MATRIX));
	position_metres = VERTEX * scale;
	projection_normal = NORMAL / scale;
}

LayerProjection project_layer(vec3 n, float repeat_metres, float sharpness) {
	LayerProjection layer;
	layer.axis_sign = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), n));
	vec3 position = position_metres / repeat_metres;
	layer.x = vec2(-position.z * layer.axis_sign.x, position.y);
	layer.y = vec2(position.x * layer.axis_sign.y, -position.z);
	layer.z = vec2(position.x * layer.axis_sign.z, position.y);
	layer.weights = pow(abs(n), vec3(sharpness));
	layer.weights /= max(dot(layer.weights, vec3(1.0)), 0.00001);
	return layer;
}

vec3 sample_layer(sampler2D map, LayerProjection layer) {
	return texture(map, layer.x).rgb * layer.weights.x
			+ texture(map, layer.y).rgb * layer.weights.y
			+ texture(map, layer.z).rgb * layer.weights.z;
}

vec3 normal_relief(sampler2D map, LayerProjection layer) {
	vec2 x = texture(map, layer.x).rg * 2.0 - 1.0;
	vec2 y = texture(map, layer.y).rg * 2.0 - 1.0;
	vec2 z = texture(map, layer.z).rg * 2.0 - 1.0;
	return vec3(0.0, x.y, -x.x * layer.axis_sign.x) * layer.weights.x
			+ vec3(y.x * layer.axis_sign.y, 0.0, -y.y) * layer.weights.y
			+ vec3(z.x * layer.axis_sign.z, z.y, 0.0) * layer.weights.z;
}

void fragment() {
	vec3 n = normalize(projection_normal);
	float snow_cover = snow_enabled ? clamp(COLOR.r, 0.0, 1.0) : 0.0;
	LayerProjection rock = project_layer(n, rock_repeat_metres, 4.0);
	LayerProjection snow = project_layer(n, snow_repeat_metres, 5.0);
	vec3 rock_color = has_rock_albedo_texture ? sample_layer(rock_albedo_texture, rock) : rock_base_color.rgb;
	vec3 snow_color = has_snow_albedo_texture ? sample_layer(snow_albedo_texture, snow) : snow_base_color.rgb;
	float rock_matte = has_rock_roughness_texture ? sample_layer(rock_roughness_texture, rock).g : rock_roughness;
	float snow_matte = has_snow_roughness_texture ? sample_layer(snow_roughness_texture, snow).g : snow_roughness;
	ALBEDO = mix(rock_color, snow_color, snow_cover);
	ROUGHNESS = mix(rock_matte, snow_matte, snow_cover);
	METALLIC = 0.0;

	if (has_rock_normal_texture || has_snow_normal_texture) {
		vec3 rock_relief = has_rock_normal_texture ? normal_relief(rock_normal_texture, rock) * rock_normal_scale : vec3(0.0);
		vec3 snow_relief = has_snow_normal_texture ? normal_relief(snow_normal_texture, snow) * snow_normal_scale : vec3(0.0);
		vec3 relief = mix(rock_relief, snow_relief, snow_cover);
		relief -= n * dot(n, relief);
		mat3 model_to_view = mat3(VIEW_MATRIX * MODEL_MATRIX);
		NORMAL = normalize(model_to_view * ((n + relief) / axis_lengths(model_to_view)));
	}
}
)");
	}
	return shader;
}

void CrimsonMountainMaterial3D::cleanup_shader() {
	MutexLock lock(shader_mutex);
	if (shader.is_valid()) {
		RenderingServer::get_singleton()->free_rid(shader);
		shader = RID();
	}
}

CrimsonMountainMaterial3D::CrimsonMountainMaterial3D() {
	RenderingServer *rendering_server = RenderingServer::get_singleton();
	_set_material(rendering_server->material_create());
	rendering_server->material_set_shader(_get_material(), _get_shared_shader());
}

RID CrimsonMountainMaterial3D::get_shader_rid() const {
	return _get_shared_shader();
}

void CrimsonMountainMaterial3D::_set_parameter(const StringName &p_name, const Variant &p_value) {
	RenderingServer::get_singleton()->material_set_param(_get_material(), p_name, p_value);
}

void CrimsonMountainMaterial3D::_set_texture(const StringName &p_name, const StringName &p_presence_name, Ref<Texture2D> &r_slot, const Ref<Texture2D> &p_texture) {
	r_slot = p_texture;
	_set_parameter(p_name, r_slot.is_valid() ? Variant(r_slot->get_rid()) : Variant());
	_set_parameter(p_presence_name, r_slot.is_valid());
	emit_changed();
}

void CrimsonMountainMaterial3D::set_snow_enabled(bool p_value) {
	snow_enabled = p_value;
	_set_parameter(SNAME("snow_enabled"), snow_enabled);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_rock_base_color(Color p_value) {
	rock_base_color = p_value;
	_set_parameter(SNAME("rock_base_color"), rock_base_color);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_rock_albedo_texture(const Ref<Texture2D> &p_value) {
	_set_texture(SNAME("rock_albedo_texture"), SNAME("has_rock_albedo_texture"), rock_albedo_texture, p_value);
}

void CrimsonMountainMaterial3D::set_rock_normal_texture(const Ref<Texture2D> &p_value) {
	_set_texture(SNAME("rock_normal_texture"), SNAME("has_rock_normal_texture"), rock_normal_texture, p_value);
}

void CrimsonMountainMaterial3D::set_rock_roughness_texture(const Ref<Texture2D> &p_value) {
	_set_texture(SNAME("rock_roughness_texture"), SNAME("has_rock_roughness_texture"), rock_roughness_texture, p_value);
}

void CrimsonMountainMaterial3D::set_rock_repeat_metres(float p_value) {
	rock_repeat_metres = MAX(p_value, 0.1f);
	_set_parameter(SNAME("rock_repeat_metres"), rock_repeat_metres);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_rock_normal_scale(float p_value) {
	rock_normal_scale = CLAMP(p_value, 0.0f, 4.0f);
	_set_parameter(SNAME("rock_normal_scale"), rock_normal_scale);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_rock_roughness(float p_value) {
	rock_roughness = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("rock_roughness"), rock_roughness);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_snow_base_color(Color p_value) {
	snow_base_color = p_value;
	_set_parameter(SNAME("snow_base_color"), snow_base_color);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_snow_albedo_texture(const Ref<Texture2D> &p_value) {
	_set_texture(SNAME("snow_albedo_texture"), SNAME("has_snow_albedo_texture"), snow_albedo_texture, p_value);
}

void CrimsonMountainMaterial3D::set_snow_normal_texture(const Ref<Texture2D> &p_value) {
	_set_texture(SNAME("snow_normal_texture"), SNAME("has_snow_normal_texture"), snow_normal_texture, p_value);
}

void CrimsonMountainMaterial3D::set_snow_roughness_texture(const Ref<Texture2D> &p_value) {
	_set_texture(SNAME("snow_roughness_texture"), SNAME("has_snow_roughness_texture"), snow_roughness_texture, p_value);
}

void CrimsonMountainMaterial3D::set_snow_repeat_metres(float p_value) {
	snow_repeat_metres = MAX(p_value, 0.1f);
	_set_parameter(SNAME("snow_repeat_metres"), snow_repeat_metres);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_snow_normal_scale(float p_value) {
	snow_normal_scale = CLAMP(p_value, 0.0f, 4.0f);
	_set_parameter(SNAME("snow_normal_scale"), snow_normal_scale);
	emit_changed();
}

void CrimsonMountainMaterial3D::set_snow_roughness(float p_value) {
	snow_roughness = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("snow_roughness"), snow_roughness);
	emit_changed();
}

void CrimsonMountainMaterial3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_snow_enabled", "value"), &CrimsonMountainMaterial3D::set_snow_enabled);
	ClassDB::bind_method(D_METHOD("is_snow_enabled"), &CrimsonMountainMaterial3D::is_snow_enabled);
	ClassDB::bind_method(D_METHOD("set_rock_base_color", "value"), &CrimsonMountainMaterial3D::set_rock_base_color);
	ClassDB::bind_method(D_METHOD("get_rock_base_color"), &CrimsonMountainMaterial3D::get_rock_base_color);
	ClassDB::bind_method(D_METHOD("set_rock_albedo_texture", "value"), &CrimsonMountainMaterial3D::set_rock_albedo_texture);
	ClassDB::bind_method(D_METHOD("get_rock_albedo_texture"), &CrimsonMountainMaterial3D::get_rock_albedo_texture);
	ClassDB::bind_method(D_METHOD("set_rock_normal_texture", "value"), &CrimsonMountainMaterial3D::set_rock_normal_texture);
	ClassDB::bind_method(D_METHOD("get_rock_normal_texture"), &CrimsonMountainMaterial3D::get_rock_normal_texture);
	ClassDB::bind_method(D_METHOD("set_rock_roughness_texture", "value"), &CrimsonMountainMaterial3D::set_rock_roughness_texture);
	ClassDB::bind_method(D_METHOD("get_rock_roughness_texture"), &CrimsonMountainMaterial3D::get_rock_roughness_texture);
	ClassDB::bind_method(D_METHOD("set_rock_repeat_metres", "value"), &CrimsonMountainMaterial3D::set_rock_repeat_metres);
	ClassDB::bind_method(D_METHOD("get_rock_repeat_metres"), &CrimsonMountainMaterial3D::get_rock_repeat_metres);
	ClassDB::bind_method(D_METHOD("set_rock_normal_scale", "value"), &CrimsonMountainMaterial3D::set_rock_normal_scale);
	ClassDB::bind_method(D_METHOD("get_rock_normal_scale"), &CrimsonMountainMaterial3D::get_rock_normal_scale);
	ClassDB::bind_method(D_METHOD("set_rock_roughness", "value"), &CrimsonMountainMaterial3D::set_rock_roughness);
	ClassDB::bind_method(D_METHOD("get_rock_roughness"), &CrimsonMountainMaterial3D::get_rock_roughness);

	ClassDB::bind_method(D_METHOD("set_snow_base_color", "value"), &CrimsonMountainMaterial3D::set_snow_base_color);
	ClassDB::bind_method(D_METHOD("get_snow_base_color"), &CrimsonMountainMaterial3D::get_snow_base_color);
	ClassDB::bind_method(D_METHOD("set_snow_albedo_texture", "value"), &CrimsonMountainMaterial3D::set_snow_albedo_texture);
	ClassDB::bind_method(D_METHOD("get_snow_albedo_texture"), &CrimsonMountainMaterial3D::get_snow_albedo_texture);
	ClassDB::bind_method(D_METHOD("set_snow_normal_texture", "value"), &CrimsonMountainMaterial3D::set_snow_normal_texture);
	ClassDB::bind_method(D_METHOD("get_snow_normal_texture"), &CrimsonMountainMaterial3D::get_snow_normal_texture);
	ClassDB::bind_method(D_METHOD("set_snow_roughness_texture", "value"), &CrimsonMountainMaterial3D::set_snow_roughness_texture);
	ClassDB::bind_method(D_METHOD("get_snow_roughness_texture"), &CrimsonMountainMaterial3D::get_snow_roughness_texture);
	ClassDB::bind_method(D_METHOD("set_snow_repeat_metres", "value"), &CrimsonMountainMaterial3D::set_snow_repeat_metres);
	ClassDB::bind_method(D_METHOD("get_snow_repeat_metres"), &CrimsonMountainMaterial3D::get_snow_repeat_metres);
	ClassDB::bind_method(D_METHOD("set_snow_normal_scale", "value"), &CrimsonMountainMaterial3D::set_snow_normal_scale);
	ClassDB::bind_method(D_METHOD("get_snow_normal_scale"), &CrimsonMountainMaterial3D::get_snow_normal_scale);
	ClassDB::bind_method(D_METHOD("set_snow_roughness", "value"), &CrimsonMountainMaterial3D::set_snow_roughness);
	ClassDB::bind_method(D_METHOD("get_snow_roughness"), &CrimsonMountainMaterial3D::get_snow_roughness);

	ADD_GROUP("Rock", "rock_");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "rock_base_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_rock_base_color", "get_rock_base_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "rock_albedo_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_rock_albedo_texture", "get_rock_albedo_texture");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "rock_normal_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_rock_normal_texture", "get_rock_normal_texture");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "rock_roughness_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_rock_roughness_texture", "get_rock_roughness_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rock_repeat_metres", PROPERTY_HINT_RANGE, "0.1,500.0,0.1,or_greater"), "set_rock_repeat_metres", "get_rock_repeat_metres");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rock_normal_scale", PROPERTY_HINT_RANGE, "0.0,4.0,0.01"), "set_rock_normal_scale", "get_rock_normal_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rock_roughness", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_rock_roughness", "get_rock_roughness");

	ADD_GROUP("Snow", "snow_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "snow_enabled"), "set_snow_enabled", "is_snow_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "snow_base_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_snow_base_color", "get_snow_base_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "snow_albedo_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_snow_albedo_texture", "get_snow_albedo_texture");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "snow_normal_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_snow_normal_texture", "get_snow_normal_texture");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "snow_roughness_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_snow_roughness_texture", "get_snow_roughness_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_repeat_metres", PROPERTY_HINT_RANGE, "0.1,500.0,0.1,or_greater"), "set_snow_repeat_metres", "get_snow_repeat_metres");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_normal_scale", PROPERTY_HINT_RANGE, "0.0,4.0,0.01"), "set_snow_normal_scale", "get_snow_normal_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_roughness", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_snow_roughness", "get_snow_roughness");
}
