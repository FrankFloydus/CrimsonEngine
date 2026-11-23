/**************************************************************************/
/*  weather_preset.h                                                      */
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
#include "scene/resources/curve.h"
#include "scene/resources/gradient.h"

class WeatherPreset : public Resource {
	GDCLASS(WeatherPreset, Resource);

	Ref<Gradient> sky_top;
	Ref<Gradient> sky_horizon;
	Ref<Gradient> sun_color;
	Ref<Gradient> ambient_color;
	Ref<Gradient> fog_color;
	Ref<Curve> sun_energy;
	Ref<Curve> ambient_energy;
	Ref<Curve> fog_density;

	bool _uses_track(const Resource *p_track) const;
	template <typename Track>
	void _set_track(Ref<Track> &r_track, const Ref<Track> &p_track);

protected:
	static void _bind_methods();

public:
	struct Sample {
		Color sky_top = Color(0.26, 0.52, 0.85);
		Color sky_horizon = Color(0.60, 0.74, 0.87);
		Color sun_color = Color(1.0, 0.95, 0.86);
		Color ambient_color = Color(0.75, 0.81, 0.90);
		Color fog_color = Color(0.60, 0.74, 0.87);
		real_t sun_energy = 0.0;
		real_t ambient_energy = 0.35;
		real_t fog_density = 0.00025;
	};

	void set_sky_top(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sky_top() const { return sky_top; }
	void set_sky_horizon(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sky_horizon() const { return sky_horizon; }
	void set_sun_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_sun_color() const { return sun_color; }
	void set_ambient_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_ambient_color() const { return ambient_color; }
	void set_fog_color(const Ref<Gradient> &p_track);
	Ref<Gradient> get_fog_color() const { return fog_color; }

	void set_sun_energy(const Ref<Curve> &p_track);
	Ref<Curve> get_sun_energy() const { return sun_energy; }
	void set_ambient_energy(const Ref<Curve> &p_track);
	Ref<Curve> get_ambient_energy() const { return ambient_energy; }
	void set_fog_density(const Ref<Curve> &p_track);
	Ref<Curve> get_fog_density() const { return fog_density; }

	// Day phase 0 is midnight and 0.5 is noon.
	Sample sample(real_t p_day_phase) const;
};
