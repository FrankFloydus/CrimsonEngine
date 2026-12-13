/**************************************************************************/
/*  weather_material_3d.h                                                 */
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

class WeatherMaterial3D : public StandardMaterial3D {
	GDCLASS(WeatherMaterial3D, StandardMaterial3D);

	bool weather_enabled = true;
	Ref<Resource> snow_override;
	Ref<Resource> dust_override;
	Ref<Resource> wet_surface_override;
	Ref<Resource> puddles_override;
	Ref<Resource> time_of_day_style;
	Ref<Resource> authored_snow_projection;
	Vector4 foliage_wind;
	float foliage_wind_speed = 1.0f;

protected:
	static void _bind_methods();

public:
	void set_uv1_rotation(float p_angle);
	float get_uv1_rotation() const;

	void set_uv2_rotation(float p_angle);
	float get_uv2_rotation() const;

	void set_weather_enabled(bool p_enabled);
	bool is_weather_enabled() const;

	void set_snow_override(const Ref<Resource> &p_override);
	Ref<Resource> get_snow_override() const;

	void set_dust_override(const Ref<Resource> &p_override);
	Ref<Resource> get_dust_override() const;

	void set_wet_surface_override(const Ref<Resource> &p_override);
	Ref<Resource> get_wet_surface_override() const;

	void set_puddles_override(const Ref<Resource> &p_override);
	Ref<Resource> get_puddles_override() const;

	void set_time_of_day_style(const Ref<Resource> &p_style);
	Ref<Resource> get_time_of_day_style() const;

	void set_authored_snow_projection(const Ref<Resource> &p_projection);
	Ref<Resource> get_authored_snow_projection() const;

	void set_foliage_wind(const Vector4 &p_settings);
	Vector4 get_foliage_wind() const;

	void set_foliage_wind_speed(float p_speed);
	float get_foliage_wind_speed() const;

	Ref<Shader> make_weather_shader(const String &p_library_code, const String &p_fragment_code, const String &p_vertex_code = String()) const;
};
