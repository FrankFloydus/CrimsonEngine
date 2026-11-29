/**************************************************************************/
/*  crimson_mountain_material_3d.h                                         */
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

#include "scene/resources/material.h"
#include "scene/resources/texture.h"

class CrimsonMountainMaterial3D : public Material {
	GDCLASS(CrimsonMountainMaterial3D, Material);

	static Mutex shader_mutex;
	static RID shader;
	static RID _get_shared_shader();

	bool snow_enabled = true;
	Color rock_base_color = Color(0.416f, 0.408f, 0.392f, 1.0f);
	Ref<Texture2D> rock_albedo_texture;
	Ref<Texture2D> rock_normal_texture;
	Ref<Texture2D> rock_roughness_texture;
	float rock_repeat_metres = 8.1f;
	float rock_normal_scale = 1.0f;
	float rock_roughness = 0.83f;

	Color snow_base_color = Color(0.9f, 0.925f, 0.95f, 1.0f);
	Ref<Texture2D> snow_albedo_texture;
	Ref<Texture2D> snow_normal_texture;
	Ref<Texture2D> snow_roughness_texture;
	float snow_repeat_metres = 2.8f;
	float snow_normal_scale = 0.65f;
	float snow_roughness = 0.94f;

	void _set_parameter(const StringName &p_name, const Variant &p_value);
	void _set_texture(const StringName &p_name, const StringName &p_presence_name, Ref<Texture2D> &r_slot, const Ref<Texture2D> &p_texture);

protected:
	static void _bind_methods();
	virtual bool _can_do_next_pass() const override { return true; }

public:
	void set_snow_enabled(bool p_value);
	bool is_snow_enabled() const { return snow_enabled; }

	void set_rock_base_color(Color p_value);
	Color get_rock_base_color() const { return rock_base_color; }
	void set_rock_albedo_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_rock_albedo_texture() const { return rock_albedo_texture; }
	void set_rock_normal_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_rock_normal_texture() const { return rock_normal_texture; }
	void set_rock_roughness_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_rock_roughness_texture() const { return rock_roughness_texture; }
	void set_rock_repeat_metres(float p_value);
	float get_rock_repeat_metres() const { return rock_repeat_metres; }
	void set_rock_normal_scale(float p_value);
	float get_rock_normal_scale() const { return rock_normal_scale; }
	void set_rock_roughness(float p_value);
	float get_rock_roughness() const { return rock_roughness; }

	void set_snow_base_color(Color p_value);
	Color get_snow_base_color() const { return snow_base_color; }
	void set_snow_albedo_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_snow_albedo_texture() const { return snow_albedo_texture; }
	void set_snow_normal_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_snow_normal_texture() const { return snow_normal_texture; }
	void set_snow_roughness_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_snow_roughness_texture() const { return snow_roughness_texture; }
	void set_snow_repeat_metres(float p_value);
	float get_snow_repeat_metres() const { return snow_repeat_metres; }
	void set_snow_normal_scale(float p_value);
	float get_snow_normal_scale() const { return snow_normal_scale; }
	void set_snow_roughness(float p_value);
	float get_snow_roughness() const { return snow_roughness; }

	virtual RID get_shader_rid() const override;
	virtual Shader::Mode get_shader_mode() const override { return Shader::MODE_SPATIAL; }

	static void cleanup_shader();
	CrimsonMountainMaterial3D();
};
