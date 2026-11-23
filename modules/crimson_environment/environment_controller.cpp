/**************************************************************************/
/*  environment_controller.cpp                                            */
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

#include "environment_controller.h"

#include "crimson_sky.h"

#include "core/config/engine.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/world_environment.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/material.h"
#include "scene/resources/sky.h"
#include "servers/rendering/rendering_server.h"

#ifdef TOOLS_ENABLED
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#endif

namespace {
Ref<WeatherCloudLayer> get_cloud_layer(const TypedArray<WeatherCloudLayer> &p_layers, int p_index) {
	return p_index < p_layers.size() ? Ref<WeatherCloudLayer>(p_layers[p_index]) : Ref<WeatherCloudLayer>();
}

Color blend_radiance(const Color &p_a, const Color &p_b, real_t p_weight) {
	return p_a.srgb_to_linear().lerp(p_b.srgb_to_linear(), p_weight).linear_to_srgb();
}

struct TimePhaseBlend {
	real_t from;
	real_t to;
	real_t weight;
};

TimePhaseBlend get_time_phase_blend(double p_hour, const Vector4 &p_windows) {
	constexpr real_t night = 0.0;
	constexpr real_t dawn = 0.25;
	constexpr real_t day = 0.5;
	constexpr real_t dusk = 0.75;
	if (p_hour < p_windows.x || p_hour >= p_windows.w) {
		return { night, night, 0.0 };
	}
	if (p_hour >= p_windows.y && p_hour <= p_windows.z) {
		return { day, day, 0.0 };
	}
	const bool morning = p_hour < p_windows.y;
	const real_t start = morning ? p_windows.x : p_windows.z;
	const real_t end = morning ? p_windows.y : p_windows.w;
	const real_t progress = (p_hour - start) / (end - start);
	const real_t twilight = morning ? dawn : dusk;
	if (progress < 0.5) {
		return { morning ? night : day, twilight, 2.0f * progress };
	}
	return { twilight, morning ? day : night, 2.0f * progress - 1.0f };
}

real_t get_star_clock_visibility(double p_hour, const Vector4 &p_windows) {
	const double dawn_midpoint = (p_windows.x + p_windows.y) * 0.5;
	const double dusk_midpoint = (p_windows.z + p_windows.w) * 0.5;
	const double morning = CLAMP(Math::inverse_lerp(double(p_windows.x), dawn_midpoint, p_hour), 0.0, 1.0);
	const double evening = CLAMP(Math::inverse_lerp(dusk_midpoint, double(p_windows.w), p_hour), 0.0, 1.0);
	return 1.0 - morning + evening;
}

struct ClimateSolarState {
	Vector3 disc_direction;
	Vector3 key_direction;
	real_t visibility;
	real_t angular_radius;
	real_t occlusion_radius;
};

ClimateSolarState sample_climate_solar(double p_hour, const Vector4 &p_windows) {
	// The disk ramps are centered on the authored windows, before their
	// outer half-hour extension used by weather palettes.
	constexpr double color_extension = 0.5;
	constexpr double fade_half_width = 1.0;
	const double dawn_begin = MIN(double(p_windows.x) + color_extension, double(p_windows.y));
	const double dusk_end = MAX(double(p_windows.w) - color_extension, double(p_windows.z));
	const double dawn_midpoint = (dawn_begin + p_windows.y) * 0.5;
	const double dusk_midpoint = (p_windows.z + dusk_end) * 0.5;
	const double rise_start = dawn_midpoint - fade_half_width;
	const double set_end = dusk_midpoint + fade_half_width;
	constexpr double hours_per_day = 24.0;
	// Extreme custom windows can exceed a full day after adding their fade intervals.
	constexpr double minimum_return_hours = 0.001;
	const double authored_visible_hours = set_end - rise_start;
	const double visible_hours = authored_visible_hours < hours_per_day ? authored_visible_hours : hours_per_day - minimum_return_hours;
	const double elapsed = Math::fposmod(p_hour - rise_start, hours_per_day);
	const bool rising_to_setting = elapsed <= visible_hours;
	const double arc_progress = rising_to_setting ? elapsed / visible_hours : (elapsed - visible_hours) / (hours_per_day - visible_hours);
	const double travel = rising_to_setting ? arc_progress : 1.0 - arc_progress;
	const double rise = CLAMP(elapsed / (2.0 * fade_half_width), 0.0, 1.0);
	const double set = CLAMP((visible_hours - elapsed) / (2.0 * fade_half_width), 0.0, 1.0);

	constexpr real_t east_extreme = 400.0;
	constexpr real_t north_distance = 25.0;
	constexpr real_t key_height = 100.0;
	const real_t east = east_extreme * (1.0 - 2.0 * travel);
	const Vector3 disc_position(east, east_extreme - Math::abs(east), -north_distance);
	const Vector3 key_direction = Vector3(east, key_height, -north_distance).normalized();
	const real_t distance = disc_position.length();
	// The core occupies about 3.4% of the solar billboard's full width.
	constexpr real_t core_half_width = 425.0 * (17.5 / 512.0);
	constexpr real_t proxy_half_width = 17.0;
	return { disc_position / distance, key_direction, real_t(MIN(rise, set)), Math::atan(core_half_width / distance), Math::atan(proxy_half_width / distance) };
}

Vector3 get_lunar_direction(real_t p_angle_degrees, real_t p_orbit_tilt) {
	const real_t angle = Math::deg_to_rad(p_angle_degrees);
	const real_t tilt = Math::deg_to_rad(p_orbit_tilt);
	const real_t arc_radius = Math::cos(tilt);
	return Vector3(Math::sin(tilt), arc_radius * Math::sin(angle), -arc_radius * Math::cos(angle));
}

real_t get_lunar_visibility(real_t p_angle, real_t p_rise_begin, real_t p_set_end) {
	const real_t rise = Math::inverse_lerp(p_rise_begin, real_t(55.0), p_angle);
	const real_t set = Math::inverse_lerp(p_set_end, real_t(125.0), p_angle);
	return CLAMP(MIN(rise, set), 0.0, 1.0);
}

real_t get_lunar_mask_opacity(real_t p_angle, real_t p_rise_begin, real_t p_set_end, real_t p_star_clock) {
	constexpr real_t margin = 0.5;
	const real_t rise = (p_angle - p_rise_begin + margin) / margin;
	const real_t set = (p_set_end + margin - p_angle) / margin;
	return MIN(p_star_clock, CLAMP(MIN(rise, set), 0.0, 1.0));
}

WeatherPreset::Sample sample_weather_tracks(const Ref<WeatherPreset> &p_preset, const TimePhaseBlend &p_phase) {
	WeatherPreset::Sample a = p_preset->sample(p_phase.from);
	if (p_phase.weight <= 0.0) {
		return a;
	}
	const WeatherPreset::Sample b = p_preset->sample(p_phase.to);
	const real_t weight = p_phase.weight;
	a.sky_top = blend_radiance(a.sky_top, b.sky_top, weight);
	a.sky_lower = blend_radiance(a.sky_lower, b.sky_lower, weight);
	a.sky_horizon = blend_radiance(a.sky_horizon, b.sky_horizon, weight);
	a.sun_color = blend_radiance(a.sun_color, b.sun_color, weight);
	a.world_light_color = blend_radiance(a.world_light_color, b.world_light_color, weight);
	a.sun_disc_color = blend_radiance(a.sun_disc_color, b.sun_disc_color, weight);
	a.sun_glare_color = blend_radiance(a.sun_glare_color, b.sun_glare_color, weight);
	a.stars_color = blend_radiance(a.stars_color, b.stars_color, weight);
	a.moon_color = blend_radiance(a.moon_color, b.moon_color, weight);
	a.ambient_color = blend_radiance(a.ambient_color, b.ambient_color, weight);
	a.fog_color = blend_radiance(a.fog_color, b.fog_color, weight);
	a.fog_far_color = blend_radiance(a.fog_far_color, b.fog_far_color, weight);
	a.night_key_color = blend_radiance(a.night_key_color, b.night_key_color, weight);
	a.water_color_multiplier = blend_radiance(a.water_color_multiplier, b.water_color_multiplier, weight);
	a.sun_energy = Math::lerp(a.sun_energy, b.sun_energy, weight);
	a.sun_glare_strength = Math::lerp(a.sun_glare_strength, b.sun_glare_strength, weight);
	a.ambient_energy = Math::lerp(a.ambient_energy, b.ambient_energy, weight);
	a.fog_density = Math::lerp(a.fog_density, b.fog_density, weight);
	a.night_key_energy = Math::lerp(a.night_key_energy, b.night_key_energy, weight);
	a.image_space_contrast = Math::lerp(a.image_space_contrast, b.image_space_contrast, weight);
	a.image_space_exposure = Math::lerp(a.image_space_exposure, b.image_space_exposure, weight);
	for (int i = 0; i < 6; ++i) {
		a.ambient_directions[i] = blend_radiance(a.ambient_directions[i], b.ambient_directions[i], weight);
	}
	return a;
}

struct CloudPhaseSample {
	Color tint = Color(1, 1, 1);
	real_t opacity = 0.0;
};

CloudPhaseSample sample_cloud_tracks(const Ref<WeatherCloudLayer> &p_layer, const TimePhaseBlend &p_phase) {
	if (p_layer.is_null()) {
		return {};
	}
	CloudPhaseSample sample{ p_layer->sample_tint(p_phase.from), p_layer->sample_opacity(p_phase.from) };
	if (p_phase.weight > 0.0) {
		sample.tint = blend_radiance(sample.tint, p_layer->sample_tint(p_phase.to), p_phase.weight);
		sample.opacity = Math::lerp(sample.opacity, p_layer->sample_opacity(p_phase.to), p_phase.weight);
	}
	return sample;
}

CrimsonCloudTextureSource get_cloud_source(const Ref<WeatherCloudLayer> &p_layer) {
	if (p_layer.is_null()) {
		return {};
	}
	const Ref<Texture2D> texture = p_layer->get_texture();
	return { texture, p_layer->get_instance_id(), p_layer->get_texture_revision(), int(p_layer->get_pattern()), p_layer->get_use_texture_rgba() && texture.is_valid(), true };
}

Vector4 get_cloud_projection(const Ref<WeatherCloudLayer> &p_layer, int p_slot) {
	if (p_layer.is_null()) {
		return {};
	}
	const Vector2 legacy = p_slot == 1 ? Vector2(0.19, 0.29) : Vector2(0.34, 0.34);
	const Vector2 custom = p_layer->get_projection_scale();
	const Vector2 projection(custom.x > 0.0 ? custom.x : legacy.x, custom.y > 0.0 ? custom.y : legacy.y);
	const real_t legacy_rotation = p_slot == 1 && custom == Vector2() ? Math::atan2(real_t(0.56), real_t(0.83)) : 0.0;
	const real_t angle = legacy_rotation + Math::deg_to_rad(p_layer->get_rotation_degrees());
	return Vector4(projection.x * p_layer->get_scale(), projection.y * p_layer->get_scale(), Math::cos(angle), Math::sin(angle));
}

Vector2 resolve_fog_range(const Vector2 &p_range, real_t p_density) {
	if (p_range.y > 0.0) {
		return p_range;
	}
	return Vector2(0.0, 1.65 / MAX(p_density, real_t(0.000001)));
}

Vector4 sample_outdoor_fog(const Ref<WeatherPreset> &p_preset, real_t p_daylight) {
	const Vector4 day = p_preset->get_outdoor_fog_day();
	const Vector4 night = p_preset->get_outdoor_fog_night();
	if (day.y == 0.0) {
		return night;
	}
	if (night.y == 0.0) {
		return day;
	}
	return night.lerp(day, p_daylight);
}

Vector4 approximate_legacy_fog(const Ref<WeatherPreset> &p_preset, real_t p_density) {
	const Vector2 range = p_preset->get_fog_depth_range();
	if (range.y > 0.0) {
		return Vector4(range.x, range.y, 1.0, p_preset->get_fog_depth_opacity());
	}
	return Vector4(0.0, resolve_fog_range(range, p_density).y, 1.0, p_density > 0.0 ? 0.82 : 0.0);
}

real_t weather_fade_in(real_t p_progress, real_t p_start) {
	if (p_progress >= 1.0) {
		return 1.0;
	}
	return p_progress > p_start ? (p_progress - p_start) / (1.0 - p_start) : 0.0;
}
} // namespace

void EnvironmentController::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_world_environment_path", "path"), &EnvironmentController::set_world_environment_path);
	ClassDB::bind_method(D_METHOD("get_world_environment_path"), &EnvironmentController::get_world_environment_path);
	ClassDB::bind_method(D_METHOD("set_sun_path", "path"), &EnvironmentController::set_sun_path);
	ClassDB::bind_method(D_METHOD("get_sun_path"), &EnvironmentController::get_sun_path);
	ClassDB::bind_method(D_METHOD("set_weather_presets", "presets"), &EnvironmentController::set_weather_presets);
	ClassDB::bind_method(D_METHOD("get_weather_presets"), &EnvironmentController::get_weather_presets);
	ClassDB::bind_method(D_METHOD("set_initial_weather", "index"), &EnvironmentController::set_initial_weather);
	ClassDB::bind_method(D_METHOD("get_initial_weather"), &EnvironmentController::get_initial_weather);
	ClassDB::bind_method(D_METHOD("set_start_hour", "hour"), &EnvironmentController::set_start_hour);
	ClassDB::bind_method(D_METHOD("get_start_hour"), &EnvironmentController::get_start_hour);
	ClassDB::bind_method(D_METHOD("set_game_minutes_per_second", "rate"), &EnvironmentController::set_game_minutes_per_second);
	ClassDB::bind_method(D_METHOD("get_game_minutes_per_second"), &EnvironmentController::get_game_minutes_per_second);
	ClassDB::bind_method(D_METHOD("set_use_climate_phase_timing", "enabled"), &EnvironmentController::set_use_climate_phase_timing);
	ClassDB::bind_method(D_METHOD("get_use_climate_phase_timing"), &EnvironmentController::get_use_climate_phase_timing);
	ClassDB::bind_method(D_METHOD("set_climate_phase_hours", "hours"), &EnvironmentController::set_climate_phase_hours);
	ClassDB::bind_method(D_METHOD("get_climate_phase_hours"), &EnvironmentController::get_climate_phase_hours);
	ClassDB::bind_method(D_METHOD("set_sun_path_azimuth_degrees", "degrees"), &EnvironmentController::set_sun_path_azimuth_degrees);
	ClassDB::bind_method(D_METHOD("get_sun_path_azimuth_degrees"), &EnvironmentController::get_sun_path_azimuth_degrees);
	ClassDB::bind_method(D_METHOD("set_noon_sun_elevation_degrees", "degrees"), &EnvironmentController::set_noon_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("get_noon_sun_elevation_degrees"), &EnvironmentController::get_noon_sun_elevation_degrees);
	ClassDB::bind_method(D_METHOD("set_sunrise_hour", "hour"), &EnvironmentController::set_sunrise_hour);
	ClassDB::bind_method(D_METHOD("get_sunrise_hour"), &EnvironmentController::get_sunrise_hour);
	ClassDB::bind_method(D_METHOD("set_sunset_hour", "hour"), &EnvironmentController::set_sunset_hour);
	ClassDB::bind_method(D_METHOD("get_sunset_hour"), &EnvironmentController::get_sunset_hour);
	ClassDB::bind_method(D_METHOD("set_start_moon_phase", "phase"), &EnvironmentController::set_start_moon_phase);
	ClassDB::bind_method(D_METHOD("get_start_moon_phase"), &EnvironmentController::get_start_moon_phase);
	ClassDB::bind_method(D_METHOD("set_moon_cycle_days", "days"), &EnvironmentController::set_moon_cycle_days);
	ClassDB::bind_method(D_METHOD("get_moon_cycle_days"), &EnvironmentController::get_moon_cycle_days);
	ClassDB::bind_method(D_METHOD("set_second_moon_enabled", "enabled"), &EnvironmentController::set_second_moon_enabled);
	ClassDB::bind_method(D_METHOD("get_second_moon_enabled"), &EnvironmentController::get_second_moon_enabled);

	ClassDB::bind_method(D_METHOD("set_current_hour", "hour"), &EnvironmentController::set_current_hour);
	ClassDB::bind_method(D_METHOD("get_current_hour"), &EnvironmentController::get_current_hour);
	ClassDB::bind_method(D_METHOD("set_current_day", "day"), &EnvironmentController::set_current_day);
	ClassDB::bind_method(D_METHOD("get_current_day"), &EnvironmentController::get_current_day);
	ClassDB::bind_method(D_METHOD("set_weather", "index"), &EnvironmentController::set_weather);
	ClassDB::bind_method(D_METHOD("play_weather_transition", "from", "to", "seconds"), &EnvironmentController::play_weather_transition);
	ClassDB::bind_method(D_METHOD("get_weather_transition_progress"), &EnvironmentController::get_weather_transition_progress);
	ClassDB::bind_method(D_METHOD("is_weather_transition_playing"), &EnvironmentController::is_weather_transition_playing);

	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "world_environment_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "WorldEnvironment"), "set_world_environment_path", "get_world_environment_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "sun_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "DirectionalLight3D"), "set_sun_path", "get_sun_path");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "weather_presets", PROPERTY_HINT_ARRAY_TYPE, "WeatherPreset"), "set_weather_presets", "get_weather_presets");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "initial_weather", PROPERTY_HINT_RANGE, "0,16,1,or_greater"), "set_initial_weather", "get_initial_weather");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "start_hour", PROPERTY_HINT_RANGE, "0,23.99,0.01,suffix:h"), "set_start_hour", "get_start_hour");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "game_minutes_per_second", PROPERTY_HINT_RANGE, "0,60,0.01,or_greater"), "set_game_minutes_per_second", "get_game_minutes_per_second");
	ADD_GROUP("Climate", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_climate_phase_timing"), "set_use_climate_phase_timing", "get_use_climate_phase_timing");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "climate_phase_hours", PROPERTY_HINT_RANGE, "0,24,0.01,suffix:h"), "set_climate_phase_hours", "get_climate_phase_hours");
	ADD_GROUP("Sun", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_path_azimuth_degrees", PROPERTY_HINT_RANGE, "-180,180,0.1,suffix:°"), "set_sun_path_azimuth_degrees", "get_sun_path_azimuth_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "noon_sun_elevation_degrees", PROPERTY_HINT_RANGE, "1,89,0.1,suffix:°"), "set_noon_sun_elevation_degrees", "get_noon_sun_elevation_degrees");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sunrise_hour", PROPERTY_HINT_RANGE, "0,11.9,0.01,suffix:h"), "set_sunrise_hour", "get_sunrise_hour");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sunset_hour", PROPERTY_HINT_RANGE, "12.1,24,0.01,suffix:h"), "set_sunset_hour", "get_sunset_hour");
	ADD_GROUP("Moon", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "start_moon_phase", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_start_moon_phase", "get_start_moon_phase");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_cycle_days", PROPERTY_HINT_RANGE, "1,365,0.1,or_greater"), "set_moon_cycle_days", "get_moon_cycle_days");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "second_moon_enabled"), "set_second_moon_enabled", "get_second_moon_enabled");
	ADD_SIGNAL(MethodInfo("preview_settings_changed"));
}

void EnvironmentController::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name != "initial_weather") {
		return;
	}
	PackedStringArray choices;
	for (int i = 0; i < weather_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = weather_presets[i];
		if (preset.is_valid()) {
			String label = preset->get_name();
			if (label.is_empty()) {
				label = preset->get_path().get_file().get_basename();
			}
			if (label.is_empty()) {
				label = vformat(RTR("Weather %d"), i + 1);
			}
			choices.push_back(label.replace(",", " ").replace(":", " ") + ":" + itos(i));
		}
	}
	if (!choices.is_empty()) {
		p_property.hint = PROPERTY_HINT_ENUM;
		p_property.hint_string = String(",").join(choices);
	}
}

void EnvironmentController::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY: {
			if (!Engine::get_singleton()->is_editor_hint()) {
				_reset_state();
				_apply_state();
				callable_mp(this, &EnvironmentController::_publish_water_weather).call_deferred();
				set_process_internal(true);
			}
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			_tick(get_process_delta_time());
		} break;
		case NOTIFICATION_EXIT_TREE: {
			set_process_internal(false);
			_stop_rendering(true);
			preview_active = false;
			preview_clock_running = false;
		} break;
	}
}

bool EnvironmentController::_start_rendering() {
	const WorldEnvironment *environment_node = Object::cast_to<WorldEnvironment>(get_node_or_null(world_environment_path));
	DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(get_node_or_null(sun_path));
	if (!environment_node || !sun || !sun->is_inside_tree() || environment_node->get_environment().is_null()) {
		return false;
	}
	const Ref<World3D> world = get_viewport()->find_world_3d();
	if (world.is_null() || world->get_environment() != environment_node->get_environment()) {
		return false;
	}

	// Drive temporary rendering objects so scrubbing cannot save a light transform
	// or overwrite an Environment or Sky resource shared with another scene.
	authored_environment = world->get_environment();
	render_environment = authored_environment->duplicate();
	const Ref<Sky> authored_sky = authored_environment->get_sky();
	Ref<Sky> sky;
	if (authored_sky.is_valid()) {
		sky = authored_sky->duplicate();
	} else {
		sky.instantiate();
	}
	render_sky = create_crimson_sky_material();
	sky->set_material(render_sky);
	sky->set_process_mode(Sky::PROCESS_MODE_REALTIME);
	sky->set_radiance_size(Sky::RADIANCE_SIZE_256);
	render_environment->set_background(Environment::BG_SKY);
	render_environment->set_sky(sky);
	render_environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	render_environment->set_ambient_light_sky_contribution(0.0);
	render_environment->set_reflection_source(Environment::REFLECTION_SOURCE_SKY);
	// Weather fog shades the landscape. The authored horizon supplies its sky color.
	render_environment->set_fog_sky_affect(0.0);

	render_sun = Object::cast_to<DirectionalLight3D>(sun->duplicate(0));
	for (int i = render_sun->get_child_count() - 1; i >= 0; --i) {
		memdelete(render_sun->get_child(i));
	}
	render_sun->set_name(SNAME("EnvironmentSun"));
	add_child(render_sun, false, INTERNAL_MODE_BACK);
	authored_sun_id = sun->get_instance_id();
	RenderingServer::get_singleton()->instance_set_visible(sun->get_instance(), false);

	render_world = world;
	render_world->set_environment(render_environment);
	return true;
}

void EnvironmentController::_stop_rendering(bool p_exiting_tree) {
	weather_effects.reset(p_exiting_tree);
	sun_visibility.stop();
	glare_camera_id = ObjectID();
	glare_probe_active = false;
	glare_probe_radius = 0.0;
	glare_scale = 1.0f;

	if (render_world.is_valid()) {
		water_tint = Color(1, 1, 1);
		water_rain = 0.0;
		water_key_direction = Vector3();
		water_key_radiance = Color(0.0, 0.0, 0.0);
		water_solar_direction = Vector3();
		water_solar_radiance = Color(0.0, 0.0, 0.0);
		_publish_water_weather();
	}
	if (render_world.is_valid() && render_world->get_environment() == render_environment) {
		render_world->set_environment(authored_environment);
	}
	if (DirectionalLight3D *sun = ObjectDB::get_instance<DirectionalLight3D>(authored_sun_id)) {
		RenderingServer::get_singleton()->instance_set_visible(sun->get_instance(), sun->is_visible_in_tree());
	}
	if (render_sun) {
		render_sun->hide();
		if (!p_exiting_tree) {
			remove_child(render_sun);
		}
		render_sun->queue_free();
		render_sun = nullptr;
	}
	authored_sun_id = ObjectID();
	cloud_textures.clear();
	render_sky.unref();
	render_environment.unref();
	authored_environment.unref();
	render_world.unref();
}

void EnvironmentController::_reset_state() {
	current_hour = start_hour;
	current_day = 0;
	precipitation_wind_profile.unref();
	for (Vector2 &offset : cloud_offsets) {
		offset = Vector2();
	}
	weather_to = initial_weather;
	if (!_valid_weather(weather_to)) {
		for (int i = 0; i < weather_presets.size(); ++i) {
			if (_valid_weather(i)) {
				weather_to = i;
				break;
			}
		}
	}
	weather_from = weather_to;
	transition_progress = 1.0;
	transition_seconds = 0.0;
	state_dirty = true;
}

bool EnvironmentController::_valid_weather(int p_index) const {
	return p_index >= 0 && p_index < weather_presets.size() && Ref<WeatherPreset>(weather_presets[p_index]).is_valid();
}

real_t EnvironmentController::_get_solar_angle() const {
	if (current_hour >= sunrise_hour && current_hour < sunset_hour) {
		return Math::PI * (current_hour - sunrise_hour) / (sunset_hour - sunrise_hour);
	}
	const double elapsed = Math::fposmod(current_hour - sunset_hour, 24.0);
	return Math::PI + Math::PI * elapsed / (24.0 + sunrise_hour - sunset_hour);
}

Vector3 EnvironmentController::_orbit_direction(real_t p_angle) const {
	const real_t elevation = Math::deg_to_rad(noon_sun_elevation_degrees);
	const Vector3 noon(0.0, Math::sin(elevation), -Math::cos(elevation));
	const Vector3 east(1.0, 0.0, 0.0);
	const Basis orientation(Vector3(0, 1, 0), Math::deg_to_rad(sun_path_azimuth_degrees));
	return orientation.xform(east * Math::cos(p_angle) + noon * Math::sin(p_angle));
}

void EnvironmentController::_publish_water_weather() {
	if (render_world.is_valid() && is_inside_tree()) {
		const StringName group = vformat("_crimson_water_%d", render_world->get_scenario().get_id());
		get_tree()->call_group(group, SNAME("set_water_weather_tint"), water_tint);
		get_tree()->call_group(group, SNAME("set_water_weather_rain"), water_rain);
		get_tree()->call_group(group, SNAME("set_water_reflection_sky"), water_sky_top, water_sky_horizon, water_sky_lower);
		get_tree()->call_group(group, SNAME("set_water_reflection_key"), water_key_direction, water_key_radiance);
		get_tree()->call_group(group, SNAME("set_water_solar_light"), water_solar_direction, water_solar_radiance);
	}
}

bool EnvironmentController::_advance_clouds(double p_delta) {
	if (!_valid_weather(weather_from) || !_valid_weather(weather_to)) {
		return false;
	}
	const Ref<WeatherPreset> from = weather_presets[weather_from];
	const Ref<WeatherPreset> to = weather_presets[weather_to];
	const TypedArray<WeatherCloudLayer> from_layers = from->get_cloud_layers();
	const TypedArray<WeatherCloudLayer> to_layers = to->get_cloud_layers();
	bool changed = false;
	const int layer_count = MIN(MAX(from_layers.size(), to_layers.size()), CrimsonSkyState::MAX_CLOUD_LAYERS);
	for (int i = 0; i < layer_count; ++i) {
		const Ref<WeatherCloudLayer> from_layer = get_cloud_layer(from_layers, i);
		const Ref<WeatherCloudLayer> to_layer = get_cloud_layer(to_layers, i);
		const Vector2 wind_a = from_layer.is_valid() ? from_layer->get_wind() : Vector2();
		const Vector2 wind_b = to_layer.is_valid() ? to_layer->get_wind() : Vector2();
		const Vector2 motion = wind_a.lerp(wind_b, transition_progress) * p_delta;
		if (motion != Vector2()) {
			cloud_offsets[i] = (cloud_offsets[i] + motion).posmod(1.0);
			changed = true;
		}
	}
	return changed;
}

Vector2 EnvironmentController::_get_precipitation_wind(const Ref<WeatherPreset> &p_from, const Ref<WeatherPreset> &p_to, real_t p_weight) {
	const Vector2 from = p_from->get_precipitation_wind();
	const Vector2 to = p_to->get_precipitation_wind();
	if (!p_to->is_precipitation_using_incoming_wind_direction()) {
		precipitation_wind_profile.unref();
		return from.lerp(to, p_weight);
	}
	if (precipitation_wind_profile != p_to) {
		precipitation_wind_profile = p_to;
		// Favor the nominal heading by choosing the closest of four samples.
		precipitation_wind_direction_sample = precipitation_wind_random.random(-1.0f, 1.0f);
		for (int i = 1; i < 4; ++i) {
			const real_t sample = precipitation_wind_random.random(-1.0f, 1.0f);
			if (Math::abs(sample) < Math::abs(precipitation_wind_direction_sample)) {
				precipitation_wind_direction_sample = sample;
			}
		}
	}
	const real_t direction_offset = Math::deg_to_rad(p_to->get_precipitation_wind_direction_variation()) * precipitation_wind_direction_sample;
	const Vector2 heading = to.is_zero_approx() ? from : to;
	return heading.normalized().rotated(direction_offset) * Math::lerp(from.length(), to.length(), p_weight);
}

Camera3D *EnvironmentController::_get_render_camera() const {
	Camera3D *camera = get_viewport()->get_camera_3d();
#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_editor_hint()) {
		Node3DEditor *editor = Node3DEditor::get_singleton();
		Node3DEditorViewport *editor_viewport = editor && editor->is_visible_in_tree() ? editor->get_last_used_viewport() : nullptr;
		camera = editor_viewport ? editor_viewport->get_camera_3d() : nullptr;
	}
#endif
	return camera && camera->is_inside_tree() && camera->get_world_3d() == render_world ? camera : nullptr;
}

void EnvironmentController::_update_sun_glare(double p_delta) {
	if (render_sky.is_null()) {
		return;
	}
	RenderingServer *rs = RenderingServer::get_singleton();
	Camera3D *camera = glare_probe_radius > 0.0 && rs && CrimsonSunVisibility::is_supported() ? _get_render_camera() : nullptr;
	if (camera && (camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL ||
						  (!rs->get_rendering_device() && camera->get_viewport()->is_using_xr()))) {
		camera = nullptr;
	}
	const RID target = camera ? rs->viewport_get_render_target(camera->get_viewport()->get_viewport_rid()) : RID();
	const ObjectID camera_id = target.is_valid() ? camera->get_instance_id() : ObjectID();
	if (glare_camera_id != camera_id) {
		sun_visibility.stop();
		glare_probe_active = false;
		glare_camera_id = camera_id;
	}
	const float previous_scale = glare_scale;
	if (target.is_valid()) {
		sun_visibility.update(render_world, target, glare_direction, glare_probe_radius, true);
		const bool active = sun_visibility.can_sample(camera->get_compositor());
		if (active && !glare_probe_active) {
			glare_scale = 0.0f;
		}
		glare_probe_active = active;
		if (active) {
			const float visible = sun_visibility.get_visible_fraction();
			if (visible >= 0.0f) {
				const float desired = visible * visible;
				const float rate = float(4.0 * p_delta);
				if (desired >= 0.25f) {
					glare_scale = MIN(desired, glare_scale + rate);
				} else {
					glare_scale -= rate;
					if (glare_scale < 0.25f) {
						glare_scale = 0.0f;
					}
				}
			}
		} else {
			glare_scale = 1.0f;
		}
	} else {
		glare_scale = 1.0f;
	}
	if (glare_scale != previous_scale) {
		render_sky->set_shader_parameter(SNAME("sun_glare_scale"), glare_scale);
	}
}

bool EnvironmentController::_update_weather_effects(double p_delta) {
	if (render_world.is_null() || !_valid_weather(weather_from) || !_valid_weather(weather_to)) {
		return false;
	}
	const bool editor_mode = Engine::get_singleton()->is_editor_hint();
	Camera3D *camera = _get_render_camera();
	const Ref<WeatherPreset> from = weather_presets[weather_from];
	const Ref<WeatherPreset> to = weather_presets[weather_to];
	const real_t weight = transition_progress;
	const real_t precipitation_out = from == to ? 0.0 : weather_fade_in(1.0 - weight, 1.0 - from->get_precipitation_fade_out_end());
	const real_t precipitation_in = from == to ? 1.0 : weather_fade_in(weight, to->get_precipitation_fade_in_start());
	const bool rain_from = from->get_rain_intensity() > 0.0;
	const bool rain_to = to->get_rain_intensity() > 0.0;
	// Surface impacts use a narrower weather window than falling particles.
	constexpr real_t water_fade_offset = 0.2;
	real_t next_water_rain = 0.0;
	if (rain_from && rain_to) {
		next_water_rain = 1.0;
	} else if (rain_to) {
		next_water_rain = weather_fade_in(weight, MIN(real_t(1.0), to->get_precipitation_fade_in_start() + water_fade_offset));
	} else if (rain_from) {
		next_water_rain = weather_fade_in(1.0 - weight, MIN(real_t(1.0), 1.0 - from->get_precipitation_fade_out_end() + water_fade_offset));
	}
	if (water_rain != next_water_rain) {
		water_rain = next_water_rain;
		_publish_water_weather();
	}
	// The incoming weather supplies the shared shelter direction when it has precipitation.
	const bool incoming_is_wet = rain_to || to->get_snow_intensity() > 0.0;
	const Ref<WeatherPreset> &shelter_weather = incoming_is_wet ? to : from;
	const bool shelter_uses_snow = shelter_weather->get_snow_intensity() > shelter_weather->get_rain_intensity();
	const real_t shelter_fall_speed = shelter_uses_snow ? shelter_weather->get_snow_fall_speed() : shelter_weather->get_rain_fall_speed();
	const real_t outgoing_rain = from->get_rain_intensity() * precipitation_out;
	const real_t incoming_rain = to->get_rain_intensity() * precipitation_in;
	const real_t outgoing_snow = from->get_snow_intensity() * precipitation_out;
	const real_t incoming_snow = to->get_snow_intensity() * precipitation_in;
	const real_t rain = incoming_rain + outgoing_rain;
	const real_t snow = incoming_snow + outgoing_snow;
	const real_t rain_fall_speed = rain > 0.0 ? Math::lerp(from->get_rain_fall_speed(), to->get_rain_fall_speed(), incoming_rain / rain) : to->get_rain_fall_speed();
	const real_t snow_fall_speed = snow > 0.0 ? Math::lerp(from->get_snow_fall_speed(), to->get_snow_fall_speed(), incoming_snow / snow) : to->get_snow_fall_speed();
	const real_t sun_height = _orbit_direction(_get_solar_angle()).y;
	const real_t daylight = Math::smoothstep(real_t(-0.22), real_t(0.24), sun_height);
	const real_t before = weather_effects.get_lightning_energy();
	weather_effects.update(this, camera, rain, snow,
			Math::lerp(from->get_thunder_intensity(), to->get_thunder_intensity(), weight),
			_get_precipitation_wind(from, to, weight), rain_fall_speed, snow_fall_speed, shelter_fall_speed,
			p_delta, !editor_mode, Math::lerp(real_t(0.38), real_t(1.0), daylight));
	return !Math::is_equal_approx(before, weather_effects.get_lightning_energy());
}

void EnvironmentController::_apply_state() {
	state_dirty = false;
	if (!is_inside_tree() || (Engine::get_singleton()->is_editor_hint() && !preview_active) || !_valid_weather(weather_from) || !_valid_weather(weather_to)) {
		return;
	}
	if (render_environment.is_null() && !_start_rendering()) {
		return;
	}
	_update_weather_effects(0.0);

	const Ref<WeatherPreset> from = weather_presets[weather_from];
	const Ref<WeatherPreset> to = weather_presets[weather_to];
	const real_t continuous_phase = current_hour / 24.0;
	const TimePhaseBlend climate_phase = get_time_phase_blend(current_hour, climate_phase_hours);
	const TimePhaseBlend phase = use_climate_phase_timing ? climate_phase : TimePhaseBlend{ continuous_phase, continuous_phase, 0.0 };
	const WeatherPreset::Sample a = sample_weather_tracks(from, phase);
	const WeatherPreset::Sample b = from == to ? a : sample_weather_tracks(to, phase);
	const real_t weight = transition_progress;

	const real_t solar_angle = _get_solar_angle();
	const Vector3 sun_direction = _orbit_direction(solar_angle);
	const real_t solar_daylight = Math::smoothstep(real_t(-0.08), real_t(0.23), sun_direction.y);
	// Palette times and the direction of the sun are independent.
	const real_t climate_daylight = 1.0f - 2.0f * Math::lerp(Math::abs(climate_phase.from - 0.5f), Math::abs(climate_phase.to - 0.5f), climate_phase.weight);
	const real_t daylight = use_climate_phase_timing ? climate_daylight : solar_daylight;
	const real_t night = 1.0 - daylight;
	const float sun_energy = Math::lerp(a.sun_energy, b.sun_energy, weight);
	const Vector2 fog_range_a = from->get_fog_depth_range();
	const Vector2 fog_range_b = to->get_fog_depth_range();
	const bool depth_fog = (fog_range_a.y > 0.0 && weight < 1.0) || (fog_range_b.y > 0.0 && weight > 0.0);
	const Vector4 outdoor_a = sample_outdoor_fog(from, climate_daylight);
	const Vector4 outdoor_b = from == to ? outdoor_a : sample_outdoor_fog(to, climate_daylight);
	const bool outdoor_fog = (outdoor_a.y > 0.0 && weight < 1.0) || (outdoor_b.y > 0.0 && weight > 0.0);
	const Environment::FogMode fog_mode = outdoor_fog ? Environment::FOG_MODE_OUTDOOR : (depth_fog ? Environment::FOG_MODE_DEPTH : Environment::FOG_MODE_EXPONENTIAL);
	if (render_environment->get_fog_mode() != fog_mode) {
		render_environment->set_fog_mode(fog_mode);
	}
	float fog_density = Math::lerp(a.fog_density, b.fog_density, weight);
	if (outdoor_fog) {
		// Use the native curve for both profiles during a mixed-mode transition.
		Vector4 fog;
		if (weight <= 0.0) {
			fog = outdoor_a;
		} else if (weight >= 1.0) {
			fog = outdoor_b;
		} else {
			const Vector4 fog_a = outdoor_a.y > 0.0 ? outdoor_a : approximate_legacy_fog(from, a.fog_density);
			const Vector4 fog_b = outdoor_b.y > 0.0 ? outdoor_b : approximate_legacy_fog(to, b.fog_density);
			fog = fog_a.lerp(fog_b, weight);
		}
		render_environment->set_fog_depth_end(fog.y);
		render_environment->set_fog_depth_begin(fog.x);
		render_environment->set_fog_depth_curve(fog.z);
		render_environment->set_fog_far_color(blend_radiance(a.fog_far_color, b.fog_far_color, weight));
		fog_density = fog.w;
	} else if (depth_fog) {
		const Vector2 range = resolve_fog_range(fog_range_a, a.fog_density).lerp(resolve_fog_range(fog_range_b, b.fog_density), weight);
		const float opacity_a = fog_range_a.y > 0.0 ? from->get_fog_depth_opacity() : (a.fog_density > 0.0 ? 0.82f : 0.0f);
		const float opacity_b = fog_range_b.y > 0.0 ? to->get_fog_depth_opacity() : (b.fog_density > 0.0 ? 0.82f : 0.0f);
		render_environment->set_fog_depth_begin(range.x);
		render_environment->set_fog_depth_end(range.y);
		render_environment->set_fog_depth_curve(1.0);
		fog_density = Math::lerp(opacity_a, opacity_b, weight);
	}
	render_environment->set_ambient_light_color(blend_radiance(a.ambient_color, b.ambient_color, weight));
	render_environment->set_ambient_light_energy(Math::lerp(a.ambient_energy, b.ambient_energy, weight) * Math::lerp(1.25f, 1.0f, daylight));
	PackedColorArray directional_ambient;
	directional_ambient.resize(6);
	for (int i = 0; i < 6; ++i) {
		Color radiance = a.ambient_directions[i].srgb_to_linear().lerp(b.ambient_directions[i].srgb_to_linear(), weight) * Math::lerp(1.25f, 1.0f, daylight);
		radiance.a = 1.0f;
		directional_ambient.set(i, radiance.linear_to_srgb());
	}
	render_environment->set_ambient_directional_colors(directional_ambient);
	render_environment->set_fog_light_color(blend_radiance(a.fog_color, b.fog_color, weight));
	render_environment->set_fog_density(fog_density);
	render_environment->set_fog_enabled(fog_density > 0.0f);

	const Basis celestial_orientation(Vector3(0, 1, 0), Math::deg_to_rad(sun_path_azimuth_degrees));
	const ClimateSolarState climate_solar = use_climate_phase_timing ? sample_climate_solar(current_hour, climate_phase_hours) : ClimateSolarState{};
	Vector3 key_direction;
	if (use_climate_phase_timing) {
		key_direction = celestial_orientation.xform(climate_solar.key_direction);
	} else {
		const real_t key_angle = solar_angle <= Math::PI ? solar_angle : Math::TAU - solar_angle;
		key_direction = _orbit_direction(key_angle);
		key_direction.y = MAX(key_direction.y, real_t(0.12));
	}
	const Color sun_color = blend_radiance(a.sun_color, b.sun_color, weight);
	const float lightning = weather_effects.get_lightning_energy();
	const Color lightning_color(0.78, 0.85, 1.0);
	const float lightning_weight = MIN(lightning, 1.0f);
	const bool authored_from = use_climate_phase_timing && from->get_world_light_color().is_valid();
	const bool authored_to = use_climate_phase_timing && to->get_world_light_color().is_valid();
	Color key_color;
	float key_energy;
	if ((authored_from && weight < 1.0) || (authored_to && weight > 0.0)) {
		const auto endpoint_radiance = [night](const WeatherPreset::Sample &p_weather, bool p_authored) {
			if (p_authored) {
				return p_weather.world_light_color.srgb_to_linear();
			}
			return p_weather.sun_color.srgb_to_linear().lerp(p_weather.night_key_color.srgb_to_linear(), night) *
					MAX(p_weather.sun_energy, p_weather.night_key_energy * night);
		};
		Color radiance = endpoint_radiance(a, authored_from).lerp(endpoint_radiance(b, authored_to), weight);
		radiance += lightning_color.srgb_to_linear() * lightning;
		key_energy = MAX(0.0f, MAX(radiance.r, MAX(radiance.g, radiance.b)));
		key_color = key_energy > 0.0f ? (radiance / key_energy).linear_to_srgb() : Color(0, 0, 0);
		key_color.a = 1.0f;
	} else {
		const Color night_color = blend_radiance(a.night_key_color, b.night_key_color, weight);
		const float night_energy = Math::lerp(a.night_key_energy, b.night_key_energy, weight);
		key_color = blend_radiance(blend_radiance(sun_color, night_color, night), lightning_color, lightning_weight);
		key_energy = MAX(sun_energy, night_energy * night) + lightning;
	}
	render_sun->set_global_basis(Basis::looking_at(-key_direction));
	render_sun->set_color(key_color);
	render_sun->set_param(Light3D::PARAM_ENERGY, key_energy);

	// The original scene grade is retained as the daylight target. A strong
	// display-space contrast clips the darkest materials to black at night.
	const float authored_contrast = authored_environment->get_adjustment_contrast();
	const float default_contrast = Math::lerp(MIN(1.0f, authored_contrast), authored_contrast, daylight);
	const float contrast_a = a.image_space_contrast >= 0 ? a.image_space_contrast : default_contrast;
	const float contrast_b = b.image_space_contrast >= 0 ? b.image_space_contrast : default_contrast;
	render_environment->set_adjustment_contrast(Math::lerp(contrast_a, contrast_b, weight));
	render_environment->set_adjustment_enabled(authored_environment->is_adjustment_enabled() || a.image_space_contrast >= 0 || b.image_space_contrast >= 0);
	render_environment->set_tonemap_exposure(authored_environment->get_tonemap_exposure() * Math::lerp(a.image_space_exposure, b.image_space_exposure, weight));

	CrimsonSkyState sky;
	sky.sky_top = blend_radiance(blend_radiance(a.sky_top, b.sky_top, weight), lightning_color, lightning_weight * 0.42f);
	sky.sky_lower = blend_radiance(blend_radiance(a.sky_lower, b.sky_lower, weight), lightning_color, lightning_weight * 0.53f);
	sky.sky_horizon = blend_radiance(blend_radiance(a.sky_horizon, b.sky_horizon, weight), lightning_color, lightning_weight * 0.65f);
	const float from_layered_atmosphere = from->get_sky_lower().is_valid() ? 1.0f : 0.0f;
	const float to_layered_atmosphere = to->get_sky_lower().is_valid() ? 1.0f : 0.0f;
	sky.layered_atmosphere = use_climate_phase_timing ? 1.0f : Math::lerp(from_layered_atmosphere, to_layered_atmosphere, float(weight));
	sky.sun_direction = sun_direction;
	sky.sun_disc_direction = sun_direction;
	sky.sun_color = sun_color;
	sky.sun_energy = sun_energy;
	sky.use_celestial_timing = use_climate_phase_timing;
	sky.sun_disc_color = blend_radiance(a.sun_disc_color, b.sun_disc_color, weight);
	sky.sun_glare_color = blend_radiance(a.sun_glare_color, b.sun_glare_color, weight);
	sky.sun_disc_visibility = Math::smoothstep(real_t(-0.009), real_t(0.009), sun_direction.y);
	glare_probe_radius = 0.0;
	if (use_climate_phase_timing) {
		sky.sun_disc_direction = celestial_orientation.xform(climate_solar.disc_direction);
		sky.sun_disc_visibility = climate_solar.visibility;
		sky.sun_disc_radius = climate_solar.angular_radius;
		glare_probe_radius = climate_solar.occlusion_radius;
	}
	sky.sun_glare_strength = Math::lerp(a.sun_glare_strength, b.sun_glare_strength, weight) * sky.sun_disc_visibility;
	glare_direction = Basis::from_euler(render_environment->get_sky_rotation()).xform(sky.sun_disc_direction);
	if (sky.sun_glare_strength <= 0.0f || (sky.sun_glare_color.r <= 0.0f && sky.sun_glare_color.g <= 0.0f && sky.sun_glare_color.b <= 0.0f)) {
		glare_probe_radius = 0.0;
	}
	sky.stars_color = blend_radiance(a.stars_color, b.stars_color, weight);
	const real_t geometric_star_visibility = 1.0 - Math::smoothstep(real_t(-0.28), real_t(-0.04), sun_direction.y);
	const real_t star_clock = use_climate_phase_timing ? get_star_clock_visibility(current_hour, climate_phase_hours) : geometric_star_visibility;
	const double elapsed_days = current_day + current_hour / 24.0;
	sky.moon_phase = Math::fposmod(start_moon_phase + elapsed_days / moon_cycle_days, 1.0);
	sky.moon_direction = _orbit_direction(solar_angle - Math::TAU * sky.moon_phase);
	sky.moon_color = blend_radiance(a.moon_color, b.moon_color, weight);
	sky.moon_visibility = 1.0 - 0.82 * solar_daylight;
	sky.second_moon_phase = Math::fposmod(start_moon_phase + 0.18 + elapsed_days / (moon_cycle_days * 1.36), 1.0);
	sky.second_moon_direction = Basis(Vector3(0, 1, 0), -0.24).xform(_orbit_direction(solar_angle - Math::TAU * sky.second_moon_phase));
	sky.second_moon_visibility = sky.moon_visibility;
	if (use_climate_phase_timing) {
		const double moon_age = Math::fposmod(start_moon_phase + current_day / moon_cycle_days, 1.0);
		sky.moon_phase = Math::floor(moon_age * 8.0) / 8.0;
		sky.second_moon_phase = sky.moon_phase;
		const real_t primary_angle = Math::fposmod(90.0 + current_hour * 15.0, 360.0);
		const real_t secondary_angle = Math::fposmod(90.0 + elapsed_days * 24.0 * 18.0, 360.0);
		sky.moon_direction = celestial_orientation.xform(get_lunar_direction(primary_angle, 35.0));
		sky.second_moon_direction = celestial_orientation.xform(get_lunar_direction(secondary_angle, 50.0));
		sky.moon_visibility = get_lunar_visibility(primary_angle, 45.0, 135.0);
		sky.second_moon_visibility = get_lunar_visibility(secondary_angle, 40.0, 140.0);
		sky.second_moon_color = sky.moon_color;
		// The silhouette covers 252 of the 256 texels across a quad at distance 512.
		constexpr real_t aperture_ratio = 252.0 / 256.0;
		constexpr real_t quad_distance = 512.0;
		sky.moon_angular_radius = Math::atan(94.0 * aperture_ratio / quad_distance);
		sky.second_moon_angular_radius = Math::atan(40.0 * aperture_ratio / quad_distance);
		const bool has_lunar_tint = sky.moon_color.r > 0.0 || sky.moon_color.g > 0.0 || sky.moon_color.b > 0.0;
		if (has_lunar_tint) {
			sky.lunar_mask_opacity = Vector2(get_lunar_mask_opacity(primary_angle, 45.0, 135.0, star_clock),
					second_moon_enabled ? get_lunar_mask_opacity(secondary_angle, 40.0, 140.0, star_clock) : 0.0);
		}
	}
	sky.second_moon_visibility = second_moon_enabled ? sky.second_moon_visibility : 0.0;
	sky.stars_visibility = star_clock * Math::lerp(from->get_stars_visibility(), to->get_stars_visibility(), weight);
	// Climate mode turns the dome once every four game days. Sampling uses the inverse rotation.
	sky.star_rotation = use_climate_phase_timing
			? -Math::TAU * Math::fposmod(elapsed_days / 4.0, 1.0)
			: Math::TAU * Math::fposmod(elapsed_days * 1.002738, 1.0);

	const TypedArray<WeatherCloudLayer> from_layers = from->get_cloud_layers();
	const TypedArray<WeatherCloudLayer> to_layers = to->get_cloud_layers();
	sky.cloud_transition = weight;
	const int layer_count = MIN(MAX(from_layers.size(), to_layers.size()), CrimsonSkyState::MAX_CLOUD_LAYERS);
	for (int i = 0; i < layer_count; ++i) {
		const Ref<WeatherCloudLayer> from_layer = get_cloud_layer(from_layers, i);
		const Ref<WeatherCloudLayer> to_layer = get_cloud_layer(to_layers, i);
		if (from_layer.is_null() && to_layer.is_null()) {
			continue;
		}
		sky.cloud_layer_count = i + 1;
		CrimsonSkyState::CloudLayer &layer = sky.cloud_layers[i];
		layer.from_texture = get_cloud_source(from_layer);
		layer.to_texture = get_cloud_source(to_layer);
		layer.from_coverage = from_layer.is_valid() ? from_layer->get_coverage() : 0.0f;
		layer.to_coverage = to_layer.is_valid() ? to_layer->get_coverage() : 0.0f;
		const CloudPhaseSample cloud_a = sample_cloud_tracks(from_layer.is_valid() ? from_layer : to_layer, phase);
		const CloudPhaseSample cloud_b = from_layer == to_layer || to_layer.is_null() ? cloud_a : sample_cloud_tracks(to_layer, phase);
		layer.tint = blend_radiance(cloud_a.tint, cloud_b.tint, weight);
		layer.opacity = Math::lerp(cloud_a.opacity, cloud_b.opacity, weight);
		layer.offset = cloud_offsets[i];
		layer.from_projection = get_cloud_projection(from_layer, i);
		layer.to_projection = get_cloud_projection(to_layer, i);
		layer.from_band = from_layer.is_valid() ? from_layer->get_horizon_band() : Vector2();
		layer.to_band = to_layer.is_valid() ? to_layer->get_horizon_band() : Vector2();
	}
	update_crimson_sky_material(render_sky, sky, cloud_textures);

	const Color next_water_tint = blend_radiance(a.water_color_multiplier, b.water_color_multiplier, weight);
	const Vector3 next_water_key_direction = key_direction.normalized();
	Color next_water_key_radiance = render_sun->get_color().srgb_to_linear() * render_sun->get_param(Light3D::PARAM_ENERGY);
	next_water_key_radiance.a = 1.0f;
	// Surface highlights follow the actual weather-filtered sun, separately from the world lighting key.
	const Vector3 next_water_solar_direction = glare_direction.normalized();
	Color next_water_solar_radiance = sun_color.srgb_to_linear() * (5.0f * CLAMP(sky.sun_glare_strength, 0.0f, 1.0f));
	next_water_solar_radiance.a = 1.0f;
	if (next_water_tint != water_tint || sky.sky_top != water_sky_top || sky.sky_horizon != water_sky_horizon ||
			sky.sky_lower != water_sky_lower || next_water_key_direction != water_key_direction || next_water_key_radiance != water_key_radiance ||
			next_water_solar_direction != water_solar_direction || next_water_solar_radiance != water_solar_radiance) {
		water_tint = next_water_tint;
		water_sky_top = sky.sky_top;
		water_sky_horizon = sky.sky_horizon;
		water_sky_lower = sky.sky_lower;
		water_key_direction = next_water_key_direction;
		water_key_radiance = next_water_key_radiance;
		water_solar_direction = next_water_solar_direction;
		water_solar_radiance = next_water_solar_radiance;
		_publish_water_weather();
	}
}

void EnvironmentController::_tick(double p_delta) {
	const bool clock_running = !Engine::get_singleton()->is_editor_hint() || preview_clock_running;
	if (clock_running && game_minutes_per_second > 0.0) {
		const double advanced_hour = current_hour + p_delta * (game_minutes_per_second / 60.0);
		const double elapsed_days = Math::floor(advanced_hour / 24.0);
		constexpr int64_t MAX_CALENDAR_DAY = 1000000000;
		current_day += int64_t(MIN(elapsed_days, double(MAX_CALENDAR_DAY - current_day)));
		current_hour = Math::fposmod(advanced_hour, 24.0);
		state_dirty = true;
	}
	if (transition_seconds > 0.0) {
		transition_progress = MIN(transition_progress + p_delta / transition_seconds, 1.0);
		if (transition_progress >= 1.0) {
			transition_seconds = 0.0;
		}
		state_dirty = true;
	}
	if (render_world.is_valid() && render_world->get_environment() != render_environment) {
		_stop_rendering();
		state_dirty = true;
	}
	state_dirty |= _advance_clouds(p_delta);
	state_dirty |= _update_weather_effects(p_delta);
	if (state_dirty) {
		_apply_state();
	}
	_update_sun_glare(p_delta);
}

void EnvironmentController::_set_weather_pair(int p_from, int p_to, double p_progress, double p_duration) {
	if (!_valid_weather(p_from) || !_valid_weather(p_to) || !Math::is_finite(p_progress) || !Math::is_finite(p_duration)) {
		return;
	}
	weather_from = p_from;
	weather_to = p_to;
	transition_progress = CLAMP(p_progress, 0.0, 1.0);
	transition_seconds = MAX(p_duration, 0.0);
	_apply_state();
}

void EnvironmentController::set_world_environment_path(const NodePath &p_path) {
	if (p_path != world_environment_path) {
		_stop_rendering();
		world_environment_path = p_path;
		state_dirty = true;
		update_configuration_warnings();
	}
}

void EnvironmentController::set_sun_path(const NodePath &p_path) {
	if (p_path != sun_path) {
		_stop_rendering();
		sun_path = p_path;
		state_dirty = true;
		update_configuration_warnings();
	}
}

void EnvironmentController::_on_preset_changed() {
	state_dirty = true;
}

void EnvironmentController::set_weather_presets(const TypedArray<WeatherPreset> &p_presets) {
	const Callable changed = callable_mp(this, &EnvironmentController::_on_preset_changed);
	for (int i = 0; i < weather_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = weather_presets[i];
		if (preset.is_valid() && preset->is_connected(CoreStringName(changed), changed)) {
			preset->disconnect(CoreStringName(changed), changed);
		}
	}
	weather_presets = p_presets;
	for (int i = 0; i < weather_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = weather_presets[i];
		if (preset.is_valid() && !preset->is_connected(CoreStringName(changed), changed)) {
			preset->connect(CoreStringName(changed), changed);
		}
	}
	if (!_valid_weather(weather_from) || !_valid_weather(weather_to)) {
		const double hour = current_hour;
		_reset_state();
		current_hour = hour;
	}
	if (!_valid_weather(weather_from)) {
		_stop_rendering();
	}
	state_dirty = true;
	update_configuration_warnings();
	notify_property_list_changed();
	emit_signal(SNAME("preview_settings_changed"));
}

void EnvironmentController::set_initial_weather(int p_index) {
	initial_weather = MAX(p_index, 0);
	update_configuration_warnings();
	emit_signal(SNAME("preview_settings_changed"));
}

void EnvironmentController::set_start_hour(double p_hour) {
	ERR_FAIL_COND(!Math::is_finite(p_hour));
	start_hour = Math::fposmod(p_hour, 24.0);
}

void EnvironmentController::set_game_minutes_per_second(double p_rate) {
	ERR_FAIL_COND(!Math::is_finite(p_rate) || p_rate < 0.0);
	game_minutes_per_second = p_rate;
}

void EnvironmentController::set_use_climate_phase_timing(bool p_enabled) {
	use_climate_phase_timing = p_enabled;
	state_dirty = true;
}

void EnvironmentController::set_climate_phase_hours(const Vector4 &p_hours) {
	ERR_FAIL_COND_MSG(!p_hours.is_finite() || p_hours.x < 0.0 || p_hours.w > 24.0 || p_hours.x >= p_hours.y || p_hours.y >= p_hours.z || p_hours.z >= p_hours.w,
			"Climate phase hours must be ordered from dawn start to dusk end, within 0 to 24 hours.");
	climate_phase_hours = p_hours;
	state_dirty = true;
}

void EnvironmentController::set_sun_path_azimuth_degrees(double p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	sun_path_azimuth_degrees = p_degrees;
	state_dirty = true;
}

void EnvironmentController::set_noon_sun_elevation_degrees(double p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	noon_sun_elevation_degrees = CLAMP(p_degrees, 1.0, 89.0);
	state_dirty = true;
}

void EnvironmentController::set_sunrise_hour(double p_hour) {
	ERR_FAIL_COND(!Math::is_finite(p_hour));
	sunrise_hour = CLAMP(p_hour, 0.01, 11.9);
	state_dirty = true;
}

void EnvironmentController::set_sunset_hour(double p_hour) {
	ERR_FAIL_COND(!Math::is_finite(p_hour));
	sunset_hour = CLAMP(p_hour, 12.1, 23.99);
	state_dirty = true;
}

void EnvironmentController::set_start_moon_phase(double p_phase) {
	ERR_FAIL_COND(!Math::is_finite(p_phase));
	start_moon_phase = Math::fposmod(p_phase, 1.0);
	state_dirty = true;
}

void EnvironmentController::set_moon_cycle_days(double p_days) {
	ERR_FAIL_COND(!Math::is_finite(p_days));
	moon_cycle_days = MAX(p_days, 1.0);
	state_dirty = true;
}

void EnvironmentController::set_second_moon_enabled(bool p_enabled) {
	second_moon_enabled = p_enabled;
	state_dirty = true;
}

void EnvironmentController::set_current_hour(double p_hour) {
	ERR_FAIL_COND(!Math::is_finite(p_hour));
	current_hour = Math::fposmod(p_hour, 24.0);
	_apply_state();
}

void EnvironmentController::set_current_day(int64_t p_day) {
	current_day = CLAMP(p_day, int64_t(0), int64_t(1000000000));
	_apply_state();
}

void EnvironmentController::set_weather(int p_index) {
	_set_weather_pair(p_index, p_index, 1.0, 0.0);
}

void EnvironmentController::play_weather_transition(int p_from, int p_to, double p_seconds) {
	_set_weather_pair(p_from, p_to, p_seconds > 0.0 ? 0.0 : 1.0, p_seconds);
}

void EnvironmentController::begin_preview() {
	if (preview_active || !is_inside_tree() || !Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	preview_active = true;
	preview_clock_running = false;
	_reset_state();
	_apply_state();
	set_process_internal(true);
}

void EnvironmentController::clear_preview() {
	if (!preview_active) {
		return;
	}
	preview_active = false;
	preview_clock_running = false;
	set_process_internal(false);
	_reset_state();
	_stop_rendering();
}

void EnvironmentController::set_preview_hour(double p_hour) {
	begin_preview();
	set_current_hour(p_hour);
}

void EnvironmentController::set_preview_clock_running(bool p_running) {
	begin_preview();
	preview_clock_running = p_running;
}

void EnvironmentController::set_preview_weather(int p_index) {
	begin_preview();
	set_weather(p_index);
}

void EnvironmentController::play_preview_weather_transition(int p_from, int p_to, double p_seconds) {
	begin_preview();
	play_weather_transition(p_from, p_to, p_seconds);
}

void EnvironmentController::scrub_preview_weather_transition(int p_from, int p_to, double p_progress) {
	begin_preview();
	_set_weather_pair(p_from, p_to, p_progress, 0.0);
}

PackedStringArray EnvironmentController::get_configuration_warnings() const {
	PackedStringArray warnings = Node::get_configuration_warnings();
	if (is_inside_tree()) {
		const WorldEnvironment *environment_node = Object::cast_to<WorldEnvironment>(get_node_or_null(world_environment_path));
		if (!environment_node || environment_node->get_environment().is_null()) {
			warnings.push_back(RTR("Assign a WorldEnvironment node with an Environment resource."));
		}
		if (!Object::cast_to<DirectionalLight3D>(get_node_or_null(sun_path))) {
			warnings.push_back(RTR("Assign a DirectionalLight3D node to use as the sun."));
		}
	}
	if (!_valid_weather(initial_weather)) {
		warnings.push_back(RTR("Add a WeatherPreset and select its index as Initial Weather."));
	}
	return warnings;
}
