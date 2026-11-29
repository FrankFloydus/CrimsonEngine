/**************************************************************************/
/*  legacy_specular_material_3d.h                                         */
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

#include "scene/resources/3d/snow_projection.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

class LegacySpecularMaterial3D : public Material {
	GDCLASS(LegacySpecularMaterial3D, Material);

	enum ShaderVariant {
		SHADER_ALPHA_SCISSOR = 1 << 0,
		SHADER_TWO_SIDED = 1 << 1,
		SHADER_MOUNTAIN_SNOW_OVERLAY = 1 << 2,
		SHADER_WIND = 1 << 3,
		SHADER_SNOW_PROJECTION = 1 << 4,
		SHADER_SNOW_LIGHTING = 1 << 5,
		SHADER_PALE_IN_BLIZZARD = 1 << 6,
		SHADER_VARIANT_COUNT = 1 << 7,
	};

	static constexpr float WIND_AMPLITUDE_LIMIT = 3.0f;

	static Mutex shader_mutex;
	static RID shaders[SHADER_VARIANT_COUNT];
	RID _get_shared_shader() const;
	void _update_shader();
	void _snow_projection_changed();

	Color albedo_color = Color(1, 1, 1, 1);
	Ref<Texture2D> albedo_texture;
	float albedo_desaturation = 0.0f;

	bool alpha_scissor_enabled = false;
	float alpha_scissor_threshold = 0.5f;
	bool two_sided = false;
	bool vertex_color_use_as_albedo = false;

	bool normal_enabled = false;
	Ref<Texture2D> normal_texture;
	float normal_scale = 1.0f;

	Vector3 uv1_scale = Vector3(1, 1, 1);
	Vector3 uv1_offset = Vector3();
	bool uv1_triplanar = false;
	float uv1_triplanar_sharpness = 1.0f;

	bool specular_enabled = true;
	Color specular_color = Color(1, 1, 1, 1);
	float specular_strength = 1.0f;
	float specular_exponent = 30.0f;
	Ref<Texture2D> gloss_texture;
	bool gloss_from_normal_alpha = false;
	Ref<Texture2D> shininess_texture;
	float shininess_texture_min = 4.0f;
	float shininess_texture_max = 256.0f;

	bool mountain_enabled = false;
	bool mountain_snow_overlay_enabled = false;
	float mountain_snow_amount = 1.0f;
	float mountain_rock_roughness = 0.83f;
	Ref<Texture2D> mountain_rock_roughness_texture;
	Color mountain_snow_albedo_color = Color(1, 1, 1, 1);
	Ref<Texture2D> mountain_snow_albedo_texture;
	float mountain_snow_repeat_metres = 2.8f;
	Ref<Texture2D> mountain_snow_normal_texture;
	float mountain_snow_normal_scale = 0.65f;
	float mountain_snow_roughness = 0.94f;
	Ref<Texture2D> mountain_snow_roughness_texture;

	Ref<SnowProjection> snow_projection;
	bool snow_surface = false;
	bool snow_mask_from_albedo_alpha = false;
	bool pale_in_blizzard = false;

	bool emission_enabled = false;
	Color emission_color = Color(1, 1, 1, 1);
	Ref<Texture2D> emission_texture;
	float emission_energy = 1.0f;

	bool foliage_soft_lighting_enabled = false;
	Ref<Texture2D> foliage_soft_lighting_mask;
	float foliage_soft_lighting_rolloff = 0.2f;

	bool wind_enabled = false;
	float wind_strength = 0.05f;
	float wind_plant_height = 1.0f;
	float wind_root_height = 0.0f;
	float wind_speed = 1.0f;

	bool wet_waterline_enabled = false;
	float wet_reach = 0.46f;
	float wet_darkening = 0.73f;
	Color wet_specular_color = Color(0.737255f, 0.780392f, 0.792157f, 1.0f);
	float wet_specular_strength = 2.25f;
	float wet_specular_exponent = 142.0f;
	float wet_shininess_texture_min = 4.0f;
	float wet_shininess_texture_max = 256.0f;
	bool wet_use_mineral_mask = false;

	bool moss_enabled = false;

	void _set_parameter(const StringName &p_name, const Variant &p_value);

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;
	virtual bool _can_do_next_pass() const override { return true; }
	virtual bool _can_use_render_priority() const override { return true; }

public:
	void set_albedo_color(Color p_value);
	Color get_albedo_color() const { return albedo_color; }
	void set_albedo_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_albedo_texture() const { return albedo_texture; }
	void set_albedo_desaturation(float p_value);
	float get_albedo_desaturation() const { return albedo_desaturation; }

	void set_alpha_scissor_enabled(bool p_value);
	bool is_alpha_scissor_enabled() const { return alpha_scissor_enabled; }
	void set_alpha_scissor_threshold(float p_value);
	float get_alpha_scissor_threshold() const { return alpha_scissor_threshold; }
	void set_two_sided(bool p_value);
	bool is_two_sided() const { return two_sided; }
	void set_vertex_color_use_as_albedo(bool p_value);
	bool is_vertex_color_used_as_albedo() const { return vertex_color_use_as_albedo; }

	void set_normal_enabled(bool p_value);
	bool is_normal_enabled() const { return normal_enabled; }
	void set_normal_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_normal_texture() const { return normal_texture; }
	void set_normal_scale(float p_value);
	float get_normal_scale() const { return normal_scale; }

	void set_uv1_scale(Vector3 p_value);
	Vector3 get_uv1_scale() const { return uv1_scale; }
	void set_uv1_offset(Vector3 p_value);
	Vector3 get_uv1_offset() const { return uv1_offset; }
	void set_uv1_triplanar(bool p_value);
	bool is_uv1_triplanar() const { return uv1_triplanar; }
	void set_uv1_triplanar_sharpness(float p_value);
	float get_uv1_triplanar_sharpness() const { return uv1_triplanar_sharpness; }

	void set_specular_enabled(bool p_value);
	bool is_specular_enabled() const { return specular_enabled; }
	void set_specular_color(Color p_value);
	Color get_specular_color() const { return specular_color; }
	void set_specular_strength(float p_value);
	float get_specular_strength() const { return specular_strength; }
	void set_specular_exponent(float p_value);
	float get_specular_exponent() const { return specular_exponent; }
	void set_gloss_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_gloss_texture() const { return gloss_texture; }
	void set_gloss_from_normal_alpha(bool p_value);
	bool is_gloss_from_normal_alpha() const { return gloss_from_normal_alpha; }
	void set_shininess_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_shininess_texture() const { return shininess_texture; }
	void set_shininess_texture_min(float p_value);
	float get_shininess_texture_min() const { return shininess_texture_min; }
	void set_shininess_texture_max(float p_value);
	float get_shininess_texture_max() const { return shininess_texture_max; }

	void set_mountain_enabled(bool p_value);
	bool is_mountain_enabled() const { return mountain_enabled; }
	void set_mountain_snow_overlay_enabled(bool p_value);
	bool is_mountain_snow_overlay_enabled() const { return mountain_snow_overlay_enabled; }
	void set_mountain_snow_amount(float p_value);
	float get_mountain_snow_amount() const { return mountain_snow_amount; }
	void set_mountain_rock_roughness(float p_value);
	float get_mountain_rock_roughness() const { return mountain_rock_roughness; }
	void set_mountain_rock_roughness_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_mountain_rock_roughness_texture() const { return mountain_rock_roughness_texture; }
	void set_mountain_snow_albedo_color(Color p_value);
	Color get_mountain_snow_albedo_color() const { return mountain_snow_albedo_color; }
	void set_mountain_snow_albedo_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_mountain_snow_albedo_texture() const { return mountain_snow_albedo_texture; }
	void set_mountain_snow_repeat_metres(float p_value);
	float get_mountain_snow_repeat_metres() const { return mountain_snow_repeat_metres; }
	void set_mountain_snow_normal_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_mountain_snow_normal_texture() const { return mountain_snow_normal_texture; }
	void set_mountain_snow_normal_scale(float p_value);
	float get_mountain_snow_normal_scale() const { return mountain_snow_normal_scale; }
	void set_mountain_snow_roughness(float p_value);
	float get_mountain_snow_roughness() const { return mountain_snow_roughness; }
	void set_mountain_snow_roughness_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_mountain_snow_roughness_texture() const { return mountain_snow_roughness_texture; }

	void set_snow_projection(const Ref<SnowProjection> &p_value);
	Ref<SnowProjection> get_snow_projection() const { return snow_projection; }
	void set_snow_surface(bool p_value);
	bool is_snow_surface() const { return snow_surface; }
	void set_snow_mask_from_albedo_alpha(bool p_value);
	bool is_snow_mask_from_albedo_alpha() const { return snow_mask_from_albedo_alpha; }
	void set_pale_in_blizzard(bool p_enabled);
	bool is_pale_in_blizzard() const { return pale_in_blizzard; }

	void set_emission_enabled(bool p_value);
	bool is_emission_enabled() const { return emission_enabled; }
	void set_emission_color(Color p_value);
	Color get_emission_color() const { return emission_color; }
	void set_emission_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_emission_texture() const { return emission_texture; }
	void set_emission_energy(float p_value);
	float get_emission_energy() const { return emission_energy; }

	void set_foliage_soft_lighting_enabled(bool p_value);
	bool is_foliage_soft_lighting_enabled() const { return foliage_soft_lighting_enabled; }
	void set_foliage_soft_lighting_mask(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_foliage_soft_lighting_mask() const { return foliage_soft_lighting_mask; }
	void set_foliage_soft_lighting_rolloff(float p_value);
	float get_foliage_soft_lighting_rolloff() const { return foliage_soft_lighting_rolloff; }

	void set_wind_enabled(bool p_value);
	bool is_wind_enabled() const { return wind_enabled; }
	void set_wind_strength(float p_value);
	float get_wind_strength() const { return wind_strength; }
	void set_wind_plant_height(float p_value);
	float get_wind_plant_height() const { return wind_plant_height; }
	void set_wind_root_height(float p_value);
	float get_wind_root_height() const { return wind_root_height; }
	void set_wind_speed(float p_value);
	float get_wind_speed() const { return wind_speed; }
	// Maximum world displacement at unit scale along the plant axis.
	float get_wind_cull_margin() const { return wind_enabled ? WIND_AMPLITUDE_LIMIT * wind_strength * wind_plant_height : 0.0f; }

	void set_wet_waterline_enabled(bool p_value);
	bool is_wet_waterline_enabled() const { return wet_waterline_enabled; }
	void set_wet_reach(float p_value);
	float get_wet_reach() const { return wet_reach; }
	void set_wet_darkening(float p_value);
	float get_wet_darkening() const { return wet_darkening; }
	void set_wet_specular_color(Color p_value);
	Color get_wet_specular_color() const { return wet_specular_color; }
	void set_wet_specular_strength(float p_value);
	float get_wet_specular_strength() const { return wet_specular_strength; }
	void set_wet_specular_exponent(float p_value);
	float get_wet_specular_exponent() const { return wet_specular_exponent; }
	void set_wet_shininess_texture_min(float p_value);
	float get_wet_shininess_texture_min() const { return wet_shininess_texture_min; }
	void set_wet_shininess_texture_max(float p_value);
	float get_wet_shininess_texture_max() const { return wet_shininess_texture_max; }
	void set_wet_use_mineral_mask(bool p_value);
	bool is_wet_use_mineral_mask() const { return wet_use_mineral_mask; }

	void set_moss_enabled(bool p_value);
	bool is_moss_enabled() const { return moss_enabled; }

	virtual RID get_shader_rid() const override;
	virtual Shader::Mode get_shader_mode() const override { return Shader::MODE_SPATIAL; }

	static void cleanup_shader();

	LegacySpecularMaterial3D();
};
