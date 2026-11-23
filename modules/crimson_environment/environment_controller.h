/**************************************************************************/
/*  environment_controller.h                                              */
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

#include "crimson_sky.h"
#include "crimson_sun_visibility.h"
#include "crimson_weather_effects.h"
#include "weather_preset.h"

#include "core/math/vector4.h"
#include "core/variant/typed_array.h"
#include "scene/main/node.h"

class Camera3D;
class DirectionalLight3D;
class Environment;
class ShaderMaterial;
class World3D;

class EnvironmentController : public Node {
	GDCLASS(EnvironmentController, Node);

	NodePath world_environment_path;
	NodePath sun_path;
	TypedArray<WeatherPreset> weather_presets;
	int initial_weather = 0;
	double start_hour = 12.0;
	double game_minutes_per_second = 1.0;
	bool use_climate_phase_timing = false;
	Vector4 climate_phase_hours = Vector4(5.0, 10.0, 16.0, 21.0);
	double sun_path_azimuth_degrees = -45.0;
	double noon_sun_elevation_degrees = 55.0;
	double sunrise_hour = 6.0;
	double sunset_hour = 18.0;
	double start_moon_phase = 0.5;
	double moon_cycle_days = 24.0;
	bool second_moon_enabled = false;

	Ref<World3D> render_world;
	Ref<Environment> authored_environment;
	Ref<Environment> render_environment;
	Ref<ShaderMaterial> render_sky;
	DirectionalLight3D *render_sun = nullptr;
	ObjectID authored_sun_id;
	Color water_tint = Color(1, 1, 1);
	Color water_sky_top;
	Color water_sky_horizon;
	Color water_sky_lower;
	Vector3 water_key_direction;
	Color water_key_radiance = Color(0.0, 0.0, 0.0);
	Vector3 water_solar_direction;
	Color water_solar_radiance = Color(0.0, 0.0, 0.0);
	real_t water_rain = 0.0;
	Vector2 cloud_offsets[CrimsonSkyState::MAX_CLOUD_LAYERS];
	CrimsonCloudTextures cloud_textures;
	CrimsonSunVisibility sun_visibility;
	ObjectID glare_camera_id;
	Vector3 glare_direction;
	real_t glare_probe_radius = 0.0;
	float glare_scale = 1.0f;
	bool glare_probe_active = false;
	CrimsonWeatherEffects weather_effects;
	RandomPCG precipitation_wind_random{ 0x7145e1ca };
	Ref<WeatherPreset> precipitation_wind_profile;
	real_t precipitation_wind_direction_sample = 0.0;

	double current_hour = 12.0;
	int64_t current_day = 0;
	int weather_from = 0;
	int weather_to = 0;
	double transition_progress = 1.0;
	double transition_seconds = 0.0;
	bool preview_active = false;
	bool preview_clock_running = false;
	bool state_dirty = false;

	bool _start_rendering();
	void _stop_rendering(bool p_exiting_tree = false);
	void _reset_state();
	void _apply_state();
	void _publish_water_weather();
	Camera3D *_get_render_camera() const;
	void _update_sun_glare(double p_delta);
	real_t _get_solar_angle() const;
	Vector3 _orbit_direction(real_t p_angle) const;
	bool _advance_clouds(double p_delta);
	Vector2 _get_precipitation_wind(const Ref<WeatherPreset> &p_from, const Ref<WeatherPreset> &p_to, real_t p_weight);
	bool _update_weather_effects(double p_delta);
	void _tick(double p_delta);
	void _on_preset_changed();
	void _set_weather_pair(int p_from, int p_to, double p_progress, double p_duration);
	bool _valid_weather(int p_index) const;

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_world_environment_path(const NodePath &p_path);
	NodePath get_world_environment_path() const { return world_environment_path; }
	void set_sun_path(const NodePath &p_path);
	NodePath get_sun_path() const { return sun_path; }
	void set_weather_presets(const TypedArray<WeatherPreset> &p_presets);
	TypedArray<WeatherPreset> get_weather_presets() const { return weather_presets; }
	void set_initial_weather(int p_index);
	int get_initial_weather() const { return initial_weather; }
	void set_start_hour(double p_hour);
	double get_start_hour() const { return start_hour; }
	void set_game_minutes_per_second(double p_rate);
	double get_game_minutes_per_second() const { return game_minutes_per_second; }
	void set_use_climate_phase_timing(bool p_enabled);
	bool get_use_climate_phase_timing() const { return use_climate_phase_timing; }
	void set_climate_phase_hours(const Vector4 &p_hours);
	Vector4 get_climate_phase_hours() const { return climate_phase_hours; }
	void set_sun_path_azimuth_degrees(double p_degrees);
	double get_sun_path_azimuth_degrees() const { return sun_path_azimuth_degrees; }
	void set_noon_sun_elevation_degrees(double p_degrees);
	double get_noon_sun_elevation_degrees() const { return noon_sun_elevation_degrees; }
	void set_sunrise_hour(double p_hour);
	double get_sunrise_hour() const { return sunrise_hour; }
	void set_sunset_hour(double p_hour);
	double get_sunset_hour() const { return sunset_hour; }
	void set_start_moon_phase(double p_phase);
	double get_start_moon_phase() const { return start_moon_phase; }
	void set_moon_cycle_days(double p_days);
	double get_moon_cycle_days() const { return moon_cycle_days; }
	void set_second_moon_enabled(bool p_enabled);
	bool get_second_moon_enabled() const { return second_moon_enabled; }

	void set_current_hour(double p_hour);
	double get_current_hour() const { return current_hour; }
	void set_current_day(int64_t p_day);
	int64_t get_current_day() const { return current_day; }
	void set_weather(int p_index);
	void play_weather_transition(int p_from, int p_to, double p_seconds);
	double get_weather_transition_progress() const { return transition_progress; }
	bool is_weather_transition_playing() const { return transition_seconds > 0.0; }

	void begin_preview();
	void clear_preview();
	void set_preview_hour(double p_hour);
	void set_preview_clock_running(bool p_running);
	bool get_preview_clock_running() const { return preview_clock_running; }
	void set_preview_weather(int p_index);
	void play_preview_weather_transition(int p_from, int p_to, double p_seconds);
	void scrub_preview_weather_transition(int p_from, int p_to, double p_progress);

	PackedStringArray get_configuration_warnings() const override;
};
