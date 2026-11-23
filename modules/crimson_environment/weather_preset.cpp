/**************************************************************************/
/*  weather_preset.cpp                                                    */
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

#include "weather_preset.h"

#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

namespace {
Color sample_color(const Ref<Gradient> &p_track, float p_phase, const Color &p_fallback) {
	if (p_track.is_null() || p_track->get_point_count() == 0) {
		return p_fallback;
	}
	return p_track->get_color_at_offset(p_phase);
}

real_t sample_value(const Ref<Curve> &p_track, real_t p_phase, real_t p_fallback) {
	if (p_track.is_null() || p_track->get_point_count() == 0) {
		return p_fallback;
	}
	const real_t time = Math::lerp(p_track->get_min_domain(), p_track->get_max_domain(), p_phase);
	const real_t value = p_track->sample(time);
	return Math::is_finite(value) ? MAX(value, real_t(0.0)) : p_fallback;
}
} // namespace

void WeatherPreset::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_sky_top", "track"), &WeatherPreset::set_sky_top);
	ClassDB::bind_method(D_METHOD("get_sky_top"), &WeatherPreset::get_sky_top);
	ClassDB::bind_method(D_METHOD("set_sky_horizon", "track"), &WeatherPreset::set_sky_horizon);
	ClassDB::bind_method(D_METHOD("get_sky_horizon"), &WeatherPreset::get_sky_horizon);
	ClassDB::bind_method(D_METHOD("set_sun_color", "track"), &WeatherPreset::set_sun_color);
	ClassDB::bind_method(D_METHOD("get_sun_color"), &WeatherPreset::get_sun_color);
	ClassDB::bind_method(D_METHOD("set_ambient_color", "track"), &WeatherPreset::set_ambient_color);
	ClassDB::bind_method(D_METHOD("get_ambient_color"), &WeatherPreset::get_ambient_color);
	ClassDB::bind_method(D_METHOD("set_fog_color", "track"), &WeatherPreset::set_fog_color);
	ClassDB::bind_method(D_METHOD("get_fog_color"), &WeatherPreset::get_fog_color);
	ClassDB::bind_method(D_METHOD("set_sun_energy", "track"), &WeatherPreset::set_sun_energy);
	ClassDB::bind_method(D_METHOD("get_sun_energy"), &WeatherPreset::get_sun_energy);
	ClassDB::bind_method(D_METHOD("set_ambient_energy", "track"), &WeatherPreset::set_ambient_energy);
	ClassDB::bind_method(D_METHOD("get_ambient_energy"), &WeatherPreset::get_ambient_energy);
	ClassDB::bind_method(D_METHOD("set_fog_density", "track"), &WeatherPreset::set_fog_density);
	ClassDB::bind_method(D_METHOD("get_fog_density"), &WeatherPreset::get_fog_density);

	ADD_GROUP("Sky", "sky_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sky_top", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sky_top", "get_sky_top");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sky_horizon", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sky_horizon", "get_sky_horizon");

	ADD_GROUP("Sun", "sun_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sun_color", "get_sun_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_energy", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_sun_energy", "get_sun_energy");

	ADD_GROUP("Ambient Light", "ambient_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "ambient_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_ambient_color", "get_ambient_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "ambient_energy", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_ambient_energy", "get_ambient_energy");

	ADD_GROUP("Fog", "fog_");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "fog_color", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_fog_color", "get_fog_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "fog_density", PROPERTY_HINT_RESOURCE_TYPE, "Curve"), "set_fog_density", "get_fog_density");
}

bool WeatherPreset::_uses_track(const Resource *p_track) const {
	return sky_top.ptr() == p_track || sky_horizon.ptr() == p_track || sun_color.ptr() == p_track ||
			ambient_color.ptr() == p_track || fog_color.ptr() == p_track ||
			sun_energy.ptr() == p_track || ambient_energy.ptr() == p_track || fog_density.ptr() == p_track;
}

template <typename Track>
void WeatherPreset::_set_track(Ref<Track> &r_track, const Ref<Track> &p_track) {
	if (r_track == p_track) {
		return;
	}

	// A track can be shared by several properties of this preset.
	const Callable relay = callable_mp(static_cast<Resource *>(this), &Resource::emit_changed);
	const Ref<Track> previous = r_track;
	const bool already_connected = p_track.is_valid() && _uses_track(p_track.ptr());
	r_track = p_track;
	if (previous.is_valid() && !_uses_track(previous.ptr())) {
		previous->disconnect_changed(relay);
	}
	if (r_track.is_valid() && !already_connected) {
		r_track->connect_changed(relay);
	}
	emit_changed();
}

void WeatherPreset::set_sky_top(const Ref<Gradient> &p_track) {
	_set_track(sky_top, p_track);
}

void WeatherPreset::set_sky_horizon(const Ref<Gradient> &p_track) {
	_set_track(sky_horizon, p_track);
}

void WeatherPreset::set_sun_color(const Ref<Gradient> &p_track) {
	_set_track(sun_color, p_track);
}

void WeatherPreset::set_ambient_color(const Ref<Gradient> &p_track) {
	_set_track(ambient_color, p_track);
}

void WeatherPreset::set_fog_color(const Ref<Gradient> &p_track) {
	_set_track(fog_color, p_track);
}

void WeatherPreset::set_sun_energy(const Ref<Curve> &p_track) {
	_set_track(sun_energy, p_track);
}

void WeatherPreset::set_ambient_energy(const Ref<Curve> &p_track) {
	_set_track(ambient_energy, p_track);
}

void WeatherPreset::set_fog_density(const Ref<Curve> &p_track) {
	_set_track(fog_density, p_track);
}

WeatherPreset::Sample WeatherPreset::sample(real_t p_day_phase) const {
	const real_t phase = Math::is_finite(p_day_phase) ? Math::fposmod(p_day_phase, real_t(1.0)) : real_t(0.0);
	const real_t sun_height = Math::sin((phase - 0.25) * Math::TAU);
	const real_t daylight = Math::smoothstep(real_t(-0.12), real_t(0.35), sun_height);
	const real_t twilight = 1.0 - Math::smoothstep(real_t(0.0), real_t(0.24), Math::abs(sun_height));
	const Color night_sky(0.014, 0.024, 0.055);
	const Color night_horizon(0.04, 0.055, 0.087);
	const Color night_ambient(0.28, 0.37, 0.52);
	const Color twilight_horizon(0.44, 0.26, 0.26);
	const Color twilight_sun(1.0, 0.61, 0.42);
	Sample value;
	const Color fallback_horizon = night_horizon.lerp(value.sky_horizon, daylight).lerp(twilight_horizon, twilight);
	value.sky_top = sample_color(sky_top, phase, night_sky.lerp(value.sky_top, daylight));
	value.sky_horizon = sample_color(sky_horizon, phase, fallback_horizon);
	value.sun_color = sample_color(sun_color, phase, value.sun_color.lerp(twilight_sun, twilight));
	value.ambient_color = sample_color(ambient_color, phase, night_ambient.lerp(value.ambient_color, daylight));
	value.fog_color = sample_color(fog_color, phase, fallback_horizon);
	value.sun_energy = sample_value(sun_energy, phase, MAX(real_t(0.0), sun_height));
	value.ambient_energy = sample_value(ambient_energy, phase, Math::lerp(real_t(0.09), value.ambient_energy, daylight));
	value.fog_density = sample_value(fog_density, phase, Math::lerp(real_t(0.0004), value.fog_density, daylight));
	return value;
}
