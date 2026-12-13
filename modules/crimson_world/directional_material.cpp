/**************************************************************************/
/*  directional_material.cpp                                              */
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

#include "directional_material.h"

#include "crimson_weather_material.h"
#include "core/object/class_db.h"

void DirectionalMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("use_texture_set", "surface"), &DirectionalMaterial::use_texture_set);
	ClassDB::bind_method(D_METHOD("project_onto", "base"), &DirectionalMaterial::project_onto);
}

void DirectionalMaterial::use_texture_set(const Ref<BaseMaterial3D> &p_surface) {
	ERR_FAIL_COND(p_surface.is_null());
	set_albedo_color(p_surface->get_albedo());
	set_albedo_texture(p_surface->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
	set_normal_texture(p_surface->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING) ? p_surface->get_texture(BaseMaterial3D::TEXTURE_NORMAL) : Ref<Texture2D>());
	set_normal_strength(p_surface->get_normal_scale());
	set_roughness(p_surface->get_roughness());
	set_specular(p_surface->get_specular());
	const bool orm = Object::cast_to<ORMMaterial3D>(p_surface.ptr()) != nullptr;
	set_roughness_texture(p_surface->get_texture(orm ? BaseMaterial3D::TEXTURE_ORM : BaseMaterial3D::TEXTURE_ROUGHNESS));
	set_meta(SNAME("_directional_roughness_channel"), int(orm ? BaseMaterial3D::TEXTURE_CHANNEL_GREEN : p_surface->get_roughness_texture_channel()));
	const real_t scale = Math::abs(p_surface->get_uv1_scale().x);
	set_texture_repeat_metres(scale > CMP_EPSILON ? 1.0 / scale : 1.0);
}

Ref<WeatherMaterial3D> DirectionalMaterial::project_onto(const Ref<BaseMaterial3D> &p_base) {
	Ref<WeatherMaterial3D> result = crimson_copy_weather_material(p_base);
	result->set_weather_enabled(false);
	result->set_authored_snow_projection(Ref<Resource>(this));
	return result;
}
