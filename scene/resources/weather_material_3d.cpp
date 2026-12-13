/**************************************************************************/
/*  weather_material_3d.cpp                                               */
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

#include "weather_material_3d.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

void WeatherMaterial3D::set_uv1_rotation(float p_angle) {
	_set_uv_rotation(0, p_angle);
}

float WeatherMaterial3D::get_uv1_rotation() const {
	return _get_uv_rotation(0);
}

void WeatherMaterial3D::set_uv2_rotation(float p_angle) {
	_set_uv_rotation(1, p_angle);
}

float WeatherMaterial3D::get_uv2_rotation() const {
	return _get_uv_rotation(1);
}

void WeatherMaterial3D::set_weather_enabled(bool p_enabled) {
	if (weather_enabled != p_enabled) {
		weather_enabled = p_enabled;
		emit_changed();
	}
}

bool WeatherMaterial3D::is_weather_enabled() const {
	return weather_enabled;
}

void WeatherMaterial3D::set_snow_override(const Ref<Resource> &p_override) {
	if (snow_override != p_override) {
		snow_override = p_override;
		emit_changed();
	}
}

Ref<Resource> WeatherMaterial3D::get_snow_override() const {
	return snow_override;
}

void WeatherMaterial3D::set_dust_override(const Ref<Resource> &p_override) {
	if (dust_override != p_override) {
		dust_override = p_override;
		emit_changed();
	}
}

Ref<Resource> WeatherMaterial3D::get_dust_override() const {
	return dust_override;
}

void WeatherMaterial3D::set_wet_surface_override(const Ref<Resource> &p_override) {
	if (wet_surface_override != p_override) {
		wet_surface_override = p_override;
		emit_changed();
	}
}

Ref<Resource> WeatherMaterial3D::get_wet_surface_override() const {
	return wet_surface_override;
}

void WeatherMaterial3D::set_puddles_override(const Ref<Resource> &p_override) {
	if (puddles_override != p_override) {
		puddles_override = p_override;
		emit_changed();
	}
}

Ref<Resource> WeatherMaterial3D::get_puddles_override() const {
	return puddles_override;
}

void WeatherMaterial3D::set_time_of_day_style(const Ref<Resource> &p_style) {
	if (time_of_day_style != p_style) {
		time_of_day_style = p_style;
		emit_changed();
	}
}

Ref<Resource> WeatherMaterial3D::get_time_of_day_style() const {
	return time_of_day_style;
}

void WeatherMaterial3D::set_authored_snow_projection(const Ref<Resource> &p_projection) {
	ERR_FAIL_COND(p_projection.is_valid() && !p_projection->is_class(SNAME("SnowProjection")));
	if (authored_snow_projection != p_projection) {
		const Callable changed = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
		if (authored_snow_projection.is_valid()) {
			authored_snow_projection->disconnect_changed(changed);
		}
		authored_snow_projection = p_projection;
		if (authored_snow_projection.is_valid()) {
			authored_snow_projection->connect_changed(changed);
		}
		emit_changed();
	}
}

Ref<Resource> WeatherMaterial3D::get_authored_snow_projection() const {
	return authored_snow_projection;
}

void WeatherMaterial3D::set_foliage_wind(const Vector4 &p_settings) {
	ERR_FAIL_COND(!p_settings.is_finite());
	const Vector4 next(p_settings.x, p_settings.y, MAX(0.0, p_settings.z), CLAMP(p_settings.w, 0.0, 1.0));
	if (foliage_wind != next) {
		foliage_wind = next;
		emit_changed();
	}
}

Vector4 WeatherMaterial3D::get_foliage_wind() const {
	return foliage_wind;
}

void WeatherMaterial3D::set_foliage_wind_speed(float p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed));
	const float next = MAX(0.0f, p_speed);
	if (foliage_wind_speed != next) {
		foliage_wind_speed = next;
		emit_changed();
	}
}

float WeatherMaterial3D::get_foliage_wind_speed() const {
	return foliage_wind_speed;
}

Ref<Shader> WeatherMaterial3D::make_weather_shader(const String &p_library_code, const String &p_fragment_code, const String &p_vertex_code) const {
	const RID source_shader = get_shader_rid();
	if (!source_shader.is_valid()) {
		return Ref<Shader>();
	}

	const String source_code = RenderingServer::get_singleton()->shader_get_code(source_shader);
	if (source_code.is_empty()) {
		return Ref<Shader>();
	}

	const String fragment_signature = "\nvoid fragment() {";
	const int fragment_start = source_code.find(fragment_signature);
	ERR_FAIL_COND_V_MSG(fragment_start < 0, Ref<Shader>(), "The generated material shader is missing its fragment function.");

	int depth = 1;
	int fragment_end = fragment_start + fragment_signature.length();
	for (; fragment_end < source_code.length(); fragment_end++) {
		const char32_t character = source_code[fragment_end];
		if (character == '{') {
			depth++;
		} else if (character == '}' && --depth == 0) {
			break;
		}
	}
	ERR_FAIL_COND_V_MSG(depth != 0, Ref<Shader>(), "The generated material shader has an incomplete fragment function.");

	int library_start = fragment_start;
	int vertex_body = fragment_start;
	if (!p_vertex_code.is_empty()) {
		const String vertex_signature = "\nvoid vertex() {";
		library_start = source_code.find(vertex_signature);
		ERR_FAIL_COND_V_MSG(library_start < 0 || library_start >= fragment_start, Ref<Shader>(), "The generated material shader is missing its vertex function.");
		vertex_body = library_start + vertex_signature.length();
	}
	const String weather_code = source_code.substr(0, library_start) + "\n" + p_library_code + "\n" +
			source_code.substr(library_start, vertex_body - library_start) + p_vertex_code + "\n" +
			source_code.substr(vertex_body, fragment_end - vertex_body) + "\n" + p_fragment_code + "\n" + source_code.substr(fragment_end);
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(weather_code);
	return shader;
}

void WeatherMaterial3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_uv1_rotation", "angle"), &WeatherMaterial3D::set_uv1_rotation);
	ClassDB::bind_method(D_METHOD("get_uv1_rotation"), &WeatherMaterial3D::get_uv1_rotation);

	ClassDB::bind_method(D_METHOD("set_uv2_rotation", "angle"), &WeatherMaterial3D::set_uv2_rotation);
	ClassDB::bind_method(D_METHOD("get_uv2_rotation"), &WeatherMaterial3D::get_uv2_rotation);

	ClassDB::bind_method(D_METHOD("set_weather_enabled", "enabled"), &WeatherMaterial3D::set_weather_enabled);
	ClassDB::bind_method(D_METHOD("is_weather_enabled"), &WeatherMaterial3D::is_weather_enabled);

	ClassDB::bind_method(D_METHOD("set_snow_override", "override"), &WeatherMaterial3D::set_snow_override);
	ClassDB::bind_method(D_METHOD("get_snow_override"), &WeatherMaterial3D::get_snow_override);

	ClassDB::bind_method(D_METHOD("set_dust_override", "override"), &WeatherMaterial3D::set_dust_override);
	ClassDB::bind_method(D_METHOD("get_dust_override"), &WeatherMaterial3D::get_dust_override);

	ClassDB::bind_method(D_METHOD("set_wet_surface_override", "override"), &WeatherMaterial3D::set_wet_surface_override);
	ClassDB::bind_method(D_METHOD("get_wet_surface_override"), &WeatherMaterial3D::get_wet_surface_override);

	ClassDB::bind_method(D_METHOD("set_puddles_override", "override"), &WeatherMaterial3D::set_puddles_override);
	ClassDB::bind_method(D_METHOD("get_puddles_override"), &WeatherMaterial3D::get_puddles_override);

	ClassDB::bind_method(D_METHOD("set_time_of_day_style", "style"), &WeatherMaterial3D::set_time_of_day_style);
	ClassDB::bind_method(D_METHOD("get_time_of_day_style"), &WeatherMaterial3D::get_time_of_day_style);

	ClassDB::bind_method(D_METHOD("set_authored_snow_projection", "projection"), &WeatherMaterial3D::set_authored_snow_projection);
	ClassDB::bind_method(D_METHOD("get_authored_snow_projection"), &WeatherMaterial3D::get_authored_snow_projection);
	ClassDB::bind_method(D_METHOD("set_foliage_wind", "settings"), &WeatherMaterial3D::set_foliage_wind);
	ClassDB::bind_method(D_METHOD("get_foliage_wind"), &WeatherMaterial3D::get_foliage_wind);
	ClassDB::bind_method(D_METHOD("set_foliage_wind_speed", "speed"), &WeatherMaterial3D::set_foliage_wind_speed);
	ClassDB::bind_method(D_METHOD("get_foliage_wind_speed"), &WeatherMaterial3D::get_foliage_wind_speed);

	ClassDB::bind_method(D_METHOD("make_weather_shader", "library_code", "fragment_code", "vertex_code"), &WeatherMaterial3D::make_weather_shader, DEFVAL(String()));

	ADD_GROUP("UV Rotation", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "uv1_rotation", PROPERTY_HINT_RANGE, "-360,360,0.1,or_less,or_greater,radians_as_degrees"), "set_uv1_rotation", "get_uv1_rotation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "uv2_rotation", PROPERTY_HINT_RANGE, "-360,360,0.1,or_less,or_greater,radians_as_degrees"), "set_uv2_rotation", "get_uv2_rotation");

	ADD_GROUP("Weather", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "weather_enabled"), "set_weather_enabled", "is_weather_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "snow_override", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySurfaceDeposit"), "set_snow_override", "get_snow_override");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "dust_override", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySurfaceDeposit"), "set_dust_override", "get_dust_override");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "wet_surface_override", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWetSurfaceDeposit"), "set_wet_surface_override", "get_wet_surface_override");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "puddles_override", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyPuddleDeposit"), "set_puddles_override", "get_puddles_override");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "time_of_day_style", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyMaterialTimeStyle"), "set_time_of_day_style", "get_time_of_day_style");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "authored_snow_projection", PROPERTY_HINT_RESOURCE_TYPE, "SnowProjection"), "set_authored_snow_projection", "get_authored_snow_projection");

	ADD_GROUP("Foliage Wind", "foliage_");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "foliage_wind"), "set_foliage_wind", "get_foliage_wind");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "foliage_wind_speed", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater"), "set_foliage_wind_speed", "get_foliage_wind_speed");
}
