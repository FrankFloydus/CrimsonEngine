/**************************************************************************/
/*  snow_projection.h                                                     */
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

#include "scene/resources/texture.h"

class SnowProjection : public Resource {
	GDCLASS(SnowProjection, Resource);

	Vector3 direction = Vector3(0, 1, 0);
	float coverage = 0.5f;
	float maximum_slope_degrees = 70.0f;
	float edge_softness = 0.1f;
	float base_fade_metres = 0.0f;

	Ref<Texture2D> noise_texture;
	float noise_repeat_metres = 8.0f;
	float noise_strength = 0.25f;

	Color albedo_color = Color(0.73, 0.75, 0.77, 1.0);
	Ref<Texture2D> albedo_texture;
	float texture_repeat_metres = 24.0f;
	Ref<Texture2D> normal_texture;
	float normal_strength = 0.65f;
	Ref<Texture2D> detail_normal_texture;
	float detail_repeat_metres = 3.0f;
	float detail_normal_strength = 0.25f;

	Color specular_color = Color(1, 1, 1, 1);
	float specular_strength = 0.12f;
	float specular_exponent = 30.0f;
	Ref<Texture2D> gloss_texture;

protected:
	static void _bind_methods();

public:
	void set_direction(Vector3 p_value);
	Vector3 get_direction() const { return direction; }
	void set_coverage(float p_value);
	float get_coverage() const { return coverage; }
	void set_maximum_slope_degrees(float p_value);
	float get_maximum_slope_degrees() const { return maximum_slope_degrees; }
	void set_edge_softness(float p_value);
	float get_edge_softness() const { return edge_softness; }
	void set_base_fade_metres(float p_value);
	float get_base_fade_metres() const { return base_fade_metres; }

	void set_noise_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_noise_texture() const { return noise_texture; }
	void set_noise_repeat_metres(float p_value);
	float get_noise_repeat_metres() const { return noise_repeat_metres; }
	void set_noise_strength(float p_value);
	float get_noise_strength() const { return noise_strength; }

	void set_albedo_color(Color p_value);
	Color get_albedo_color() const { return albedo_color; }
	void set_albedo_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_albedo_texture() const { return albedo_texture; }
	void set_texture_repeat_metres(float p_value);
	float get_texture_repeat_metres() const { return texture_repeat_metres; }
	void set_normal_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_normal_texture() const { return normal_texture; }
	void set_normal_strength(float p_value);
	float get_normal_strength() const { return normal_strength; }
	void set_detail_normal_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_detail_normal_texture() const { return detail_normal_texture; }
	void set_detail_repeat_metres(float p_value);
	float get_detail_repeat_metres() const { return detail_repeat_metres; }
	void set_detail_normal_strength(float p_value);
	float get_detail_normal_strength() const { return detail_normal_strength; }

	void set_specular_color(Color p_value);
	Color get_specular_color() const { return specular_color; }
	void set_specular_strength(float p_value);
	float get_specular_strength() const { return specular_strength; }
	void set_specular_exponent(float p_value);
	float get_specular_exponent() const { return specular_exponent; }
	void set_gloss_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_gloss_texture() const { return gloss_texture; }
};
