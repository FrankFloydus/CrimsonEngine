#include "sky_rig.hpp"

#include "audio.hpp"
#include "surface_resources.hpp"
#include "surface_weather.hpp"
#include "celestial.hpp"
#include "radial.hpp"
#include "exposure.hpp"
#include "live_weather.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <cmath>
#include <limits>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double WISP_MORPH_DISTANCE_KM = 0.233;
constexpr int MAX_RADIAL_CLOUD_CELLS = 8;
constexpr double WEATHER_AUDIO_SAMPLE_INTERVAL = 0.125;

template <typename Class>
Class *as_object(const Variant &value) {
	return Object::cast_to<Class>(static_cast<Object *>(value));
}

} // namespace

void SkyRigNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_wind_at", "world_position"), &SkyRigNative::get_wind_at);
	ClassDB::bind_method(D_METHOD("get_directional_wind_at", "world_position"), &SkyRigNative::get_directional_wind_at);
	ClassDB::bind_method(D_METHOD("_get_observer_wind"), &SkyRigNative::get_observer_wind);
	ClassDB::bind_method(D_METHOD("_get_view_wind_sample"), &SkyRigNative::get_view_wind_sample);
	ClassDB::bind_method(D_METHOD("_advance_cloud_motion", "delta"), &SkyRigNative::advance_cloud_motion);
	ClassDB::bind_method(D_METHOD("_refresh_view_weather", "delta", "clock_step"), &SkyRigNative::refresh_view_weather, DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("_apply_radial_cloud_field"), &SkyRigNative::apply_radial_cloud_field);
	ClassDB::bind_method(D_METHOD("_get_cloud_layer_value", "parameter", "fallback"), &SkyRigNative::get_cloud_layer_value);
	ClassDB::bind_method(D_METHOD("_uses_radial_cloud_field"), &SkyRigNative::uses_radial_cloud_field);
	ClassDB::bind_method(D_METHOD("_set_sky_parameter", "parameter", "value"), &SkyRigNative::set_sky_parameter);
	ClassDB::bind_method(D_METHOD("_apply_weather_effects", "delta"), &SkyRigNative::apply_weather_effects);
	ClassDB::bind_method(D_METHOD("_apply_sky"), &SkyRigNative::apply_sky);
	ClassDB::bind_method(D_METHOD("_update_cloud_projector", "camera", "delta"), &SkyRigNative::update_cloud_projector);
	ClassDB::bind_method(D_METHOD("_daylight_dust_weight", "dust", "elevation"), &SkyRigNative::daylight_dust_weight);
	ClassDB::bind_method(D_METHOD("_moonlit_dust_weight", "dust", "sun_elevation"), &SkyRigNative::moonlit_dust_weight);
	ClassDB::bind_method(D_METHOD("set_weather", "profile", "seconds"), &SkyRigNative::set_weather, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_weather_state"), &SkyRigNative::get_weather_state);
	ClassDB::bind_method(D_METHOD("get_weather_at", "world_position"), &SkyRigNative::get_weather_at);
	ClassDB::bind_method(D_METHOD("get_temperature_at", "world_position"), &SkyRigNative::get_temperature_at);
	ClassDB::bind_method(D_METHOD("get_time_of_day_minutes"), &SkyRigNative::get_time_of_day_minutes);
	ClassDB::bind_method(D_METHOD("get_civil_date"), &SkyRigNative::get_civil_date);
	ClassDB::bind_method(D_METHOD("set_calendar_date", "year", "month", "day"), &SkyRigNative::set_calendar_date);
	ClassDB::bind_method(D_METHOD("get_weather_snapshot_at", "world_position"), &SkyRigNative::get_weather_snapshot_at);
	ADD_SIGNAL(MethodInfo("civil_minute_changed", PropertyInfo(Variant::INT, "minute_of_day"), PropertyInfo(Variant::INT, "day_offset")));
	ADD_SIGNAL(MethodInfo("local_weather_changed", PropertyInfo(Variant::OBJECT, "profile", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather")));
	ADD_SIGNAL(MethodInfo("local_temperature_changed", PropertyInfo(Variant::FLOAT, "celsius")));
	ClassDB::bind_method(D_METHOD("get_season_weights"), &SkyRigNative::get_season_weights);
	ClassDB::bind_method(D_METHOD("set_cloud_mode", "mode"), &SkyRigNative::set_cloud_mode);
	ClassDB::bind_method(D_METHOD("get_cloud_mode"), &SkyRigNative::cloud_mode);
	ClassDB::bind_method(D_METHOD("set_color_mode", "mode"), &SkyRigNative::set_color_mode);
	ClassDB::bind_method(D_METHOD("get_color_mode"), &SkyRigNative::color_mode);
	ClassDB::bind_method(D_METHOD("set_volumetric_quality", "quality"), &SkyRigNative::set_volumetric_quality);
	ClassDB::bind_method(D_METHOD("is_space_mode"), &SkyRigNative::space_mode);
	ClassDB::bind_method(D_METHOD("capture_native_state"), &SkyRigNative::capture_native_state);
	ClassDB::bind_method(D_METHOD("restore_state", "snapshot"), &SkyRigNative::restore_state);
	ClassDB::bind_method(D_METHOD("get_calendar_day_offset"), &SkyRigNative::get_calendar_day_offset);
	ClassDB::bind_method(D_METHOD("set_calendar_day_offset", "day_offset"), &SkyRigNative::set_calendar_day_offset);
	ClassDB::bind_method(D_METHOD("get_sun_direction"), &SkyRigNative::get_sun_direction);
	ClassDB::bind_method(D_METHOD("get_moon_direction"), &SkyRigNative::get_moon_direction);
	ClassDB::bind_method(D_METHOD("get_moon_phase"), &SkyRigNative::get_moon_phase);
	ClassDB::bind_method(D_METHOD("_get_moon_phase"), &SkyRigNative::get_moon_phase);
	ClassDB::bind_method(D_METHOD("_get_clear_temperature"), &SkyRigNative::get_clear_temperature);
	ClassDB::bind_method(D_METHOD("_synchronize_system_time"), &SkyRigNative::synchronize_system_time);
	ClassDB::bind_method(D_METHOD("_absolute_hour"), &SkyRigNative::absolute_hour);
	ClassDB::bind_method(D_METHOD("_uses_separate_day_night_schedule"), &SkyRigNative::uses_separate_day_night_schedule);
	ClassDB::bind_method(D_METHOD("_clock_speed"), &SkyRigNative::clock_speed);
	ClassDB::bind_method(D_METHOD("_sun_height_at", "absolute_hour"), &SkyRigNative::sun_height_at);
	ClassDB::bind_method(D_METHOD("trigger_lightning"), &SkyRigNative::trigger_lightning);
	ClassDB::bind_method(D_METHOD("trigger_lightning_at", "world_position"), &SkyRigNative::trigger_lightning_at);
	ClassDB::bind_method(D_METHOD("_on_lightning_struck", "world_position", "intensity"), &SkyRigNative::on_lightning_struck);
	ClassDB::bind_method(D_METHOD("_advance_lightning", "delta", "editor_camera"), &SkyRigNative::advance_lightning, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("_restore_authored_height_fog"), &SkyRigNative::restore_authored_height_fog);
	ClassDB::bind_method(D_METHOD("get_interior_weight"), &SkyRigNative::get_interior_weight);
	ClassDB::bind_method(D_METHOD("_apply_underwater_fog_mask", "underwater", "fog_updated"), &SkyRigNative::apply_underwater_fog_mask, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("_weather_particles_enabled"), &SkyRigNative::weather_particles_enabled);
	ClassDB::bind_method(D_METHOD("_sync_particle_draw_distance"), &SkyRigNative::synchronize_particle_draw_distance);
	ClassDB::bind_method(D_METHOD("_apply_particle_draw_distance", "effect"), &SkyRigNative::apply_particle_draw_distance);
	ClassDB::bind_method(D_METHOD("_get_weather_camera"), &SkyRigNative::weather_camera);
	ClassDB::bind_method(D_METHOD("_update_camera_weather_exposure", "camera", "rain", "dust", "sun_elevation", "delta"),
			&SkyRigNative::update_camera_weather_exposure);
	ClassDB::bind_method(D_METHOD("_apply_airborne_weather", "airborne", "rain", "snow", "dust", "wind", "delta", "sun_elevation",
			"camera", "collision_enabled"), &SkyRigNative::apply_airborne_weather);
	ClassDB::bind_method(D_METHOD("update_editor_weather_preview", "camera", "delta", "scene_root"),
			&SkyRigNative::update_editor_weather_preview, DEFVAL(Variant()));
	ClassDB::bind_method(D_METHOD("end_editor_weather_preview"), &SkyRigNative::end_editor_weather_preview);
	ClassDB::bind_method(D_METHOD("_sync_preview_effect_settings"), &SkyRigNative::synchronize_preview_effect_settings);
	ClassDB::bind_method(D_METHOD("refresh_editor_sky_authoring"), &SkyRigNative::refresh_editor_sky_authoring);
	ClassDB::bind_method(D_METHOD("_enter_native_rig", "bindings", "scalar_fields"), &SkyRigNative::enter_rig);
	ClassDB::bind_method(D_METHOD("_initialize_native_rig"), &SkyRigNative::initialize_rig);
	ClassDB::bind_method(D_METHOD("_exit_native_rig"), &SkyRigNative::exit_rig);
	ClassDB::bind_method(D_METHOD("_capture_scene_environment"), &SkyRigNative::capture_scene_environment);
	ClassDB::bind_method(D_METHOD("_native_effect_authoring", "bindings"), &SkyRigNative::apply_effect_authoring);
	ClassDB::bind_method(D_METHOD("_native_apply_configuration", "references"), &SkyRigNative::apply_configuration);
	ClassDB::bind_method(D_METHOD("_sync_environment_resources"), &SkyRigNative::sync_environment_resources);
	ClassDB::bind_method(D_METHOD("_apply_authored_render_modes"), &SkyRigNative::apply_authored_render_modes);
	ClassDB::bind_method(D_METHOD("_resolve_starting_profile", "fallback"), &SkyRigNative::resolve_starting_profile);
	ClassDB::bind_method(D_METHOD("_start_weather_changed"), &SkyRigNative::start_weather_changed);
	ClassDB::bind_method(D_METHOD("_celestial_changed"), &SkyRigNative::celestial_changed);
	ClassDB::bind_method(D_METHOD("_redraw_authored_sky"), &SkyRigNative::redraw_authored_sky);
	ClassDB::bind_method(D_METHOD("_clock_settings_changed"), &SkyRigNative::clock_settings_changed);
	ClassDB::bind_method(D_METHOD("_cloud_authoring_changed"), &SkyRigNative::cloud_authoring_changed);
	ClassDB::bind_method(D_METHOD("_planets_changed"), &SkyRigNative::planets_changed);
	ClassDB::bind_method(D_METHOD("_rainbow_settings_changed"), &SkyRigNative::rainbow_settings_changed);
}

SkyWeatherStateNative *SkyRigNative::get_weather_simulation() const {
	return as_object<SkyWeatherStateNative>(get("_weather"));
}

Ref<Resource> SkyRigNative::get_wind_settings() const {
	return get("wind_settings");
}

double SkyRigNative::get_wind_phase() const {
	return get("_wind_phase");
}

double SkyRigNative::get_wind_direction_elapsed() const {
	return get("_wind_direction_elapsed");
}

void SkyRigNative::_process(double delta) {
	if (Engine::get_singleton()->is_editor_hint()) {
		if (bool(get("use_system_time"))) {
			synchronize_system_time();
		}
		return;
	}
	SkyWeatherStateNative *weather = get_weather_simulation();
	if (!weather) {
		return;
	}
	const Ref<Resource> wind = get_wind_settings();
	if (wind.is_valid()) {
		set("_wind_phase", get_wind_phase() + delta * SkyWindNative::phase_speed(wind));
		set("_wind_direction_elapsed", get_wind_direction_elapsed() + delta);
	}
	const double previous_hour = absolute_hour();
	double next_hour = play_time_locked ? previous_hour : next_clock_hour(previous_hour, delta);
	const bool system_time = !play_time_locked && bool(get("use_system_time"));
	auto *clock = get_sky_clock();
	if (system_time && clock) {
		const Dictionary wall_time = sample_system_clock();
		if (!wall_time.is_empty()) {
			next_hour = double(wall_time[StringName("day_offset")]) * 24.0 + double(wall_time[StringName("hour")]);
		}
	}
	const double calendar_step = next_hour - previous_hour;
	const double clock_step = Math::max(calendar_step, 0.0);
	Ref<Resource> completed_profile;
	if (!play_weather_locked) {
		weather->advance_play_preset(delta);
		completed_profile = advance_climate(delta, calendar_step, *weather);
		if (completed_profile.is_null()) {
			completed_profile = weather->advance_native(delta);
		}
		auto *scheduler = get_radial_storm_scheduler();
		if (scheduler && scheduler->advance(delta, get("radial_storm_spawning"))) {
			spawn_scheduled_radial_storm(next_hour);
		}
	}
	refresh_view_weather(delta, calendar_step);
	update_interior(weather_camera(), delta);
	advance_rainbow(delta);
	advance_cloud_motion(delta);
	set("_flash_remaining", Math::max(double(get("_flash_remaining")) - delta, 0.0));
	advance_lightning(delta);

	// Effects and sky consume the same observer sample after the climate and zones advance.
	if (clock_step > 0.0 || system_time) {
		const int64_t day = int64_t(std::floor(next_hour / 24.0));
		const double local_hour = Math::fposmod(next_hour, 24.0);
		set("_advancing_clock", true);
		set("_calendar_day_offset", day);
		set("time_of_day", local_hour);
		set("_advancing_clock", false);
		update_sky(false);
		if (clock) {
			dispatch_clock_events(clock->advance(day, local_hour, Callable(this, "_sun_height_at"), system_time));
		}
	} else {
		update_sky(false);
	}
	update_cloud_projector(get_viewport()->get_camera_3d(), delta);
	apply_weather_effects(delta);
	if (completed_profile.is_valid()) {
		emit_signal("weather_transition_finished", completed_profile);
	}
	update_gameplay_observers(delta);
}

Vector3 SkyRigNative::get_wind_at(Vector3 position) {
	if (space_mode()) {
		return {};
	}
	const SkyWeatherStateNative *weather = get_weather_simulation();
	Dictionary conditions = weather ? Dictionary(weather->sample_at(position, false, false, false)) : Dictionary();
	if (conditions.is_empty()) {
		const Ref<Resource> profile = call("_starting_profile");
		if (profile.is_null()) {
			return {};
		}
		conditions = profile->call("sample");
	}
	const Vector2 base_wind = conditions[StringName("wind")];
	const Ref<Resource> settings = get_wind_settings();
	if (settings.is_valid()) {
		return SkyWindNative::sample_wind(settings, base_wind, conditions[StringName("gustiness")], position,
				get_wind_phase(), this, get_wind_direction_elapsed());
	}
	return Vector3(base_wind.x, 0.0, base_wind.y);
}

Vector3 SkyRigNative::get_directional_wind_at(Vector3 position) {
	const Ref<Resource> settings = get_wind_settings();
	if (settings.is_null()) {
		return get_wind_at(position);
	}
	if (!bool(settings->get("directional_source_enabled"))) {
		return {};
	}
	return get_wind_at(position) * double(settings->get("directional_source_speed_scale"));
}

Vector3 SkyRigNative::get_observer_point() {
	const auto *camera = weather_camera();
	return camera ? camera->get_global_position() : get_global_position();
}

Vector2 SkyRigNative::get_observer_wind() {
	const Vector3 velocity = get_wind_at(get_observer_point());
	return Vector2(velocity.x, velocity.z);
}

Vector4 SkyRigNative::get_view_wind_sample() {
	if (space_mode()) {
		return Vector4(0.0, 0.0, 0.0, 1.0);
	}
	const Dictionary conditions = get("_view_weather");
	const Vector2 base_wind = conditions.get(StringName("wind"), Vector2());
	const Ref<Resource> settings = get_wind_settings();
	if (settings.is_valid()) {
		return SkyWindNative::sample_wind_and_gust(settings, base_wind, conditions.get(StringName("gustiness"), 0.0), get_observer_point(),
				get_wind_phase(), this, get_wind_direction_elapsed());
	}
	return Vector4(base_wind.x, 0.0, base_wind.y, 1.0);
}

void SkyRigNative::advance_cloud_motion(double delta) {
	const double motion_delta = delta * clock_speed();
	Vector2 wind = get_observer_wind();
	Object *settings = get("cloud_settings");
	if (settings) {
		wind = settings->call("get_motion_wind", wind);
	}
	// Advect the pattern downwind by sampling upstream.
	const Vector2 travel = wind * (double(get("cloud_drift_scale")) * motion_delta);
	set("_cloud_offset_x", double(get("_cloud_offset_x")) - travel.x);
	set("_cloud_offset_z", double(get("_cloud_offset_z")) - travel.y);
	set("_cloud_motion_seconds", double(get("_cloud_motion_seconds")) + motion_delta);
	if (travel != Vector2()) {
		const Vector2 upstream = -Vector2(wind.y, wind.x).normalized();
		const Vector3 wisp_motion = get("_wisp_motion");
		const double phase = Math::fposmod(wisp_motion.z + travel.length() / WISP_MORPH_DISTANCE_KM, 1.0);
		set("_wisp_motion", Vector3(upstream.x, upstream.y, phase));
	}
}

void SkyRigNative::refresh_view_weather(double p_delta, double p_clock_step) {
	sync_environment_resources();
	SkyWeatherStateNative *weather = get_weather_simulation();
	if (!weather) {
		return;
	}
	auto *camera = weather_camera();
	weather->collect_zones(get_world_3d(), get_tree());
	if (!play_weather_locked || play_capture_observer) {
		advance_regional_weather(*weather, play_weather_locked ? 0.0 : p_delta, play_weather_locked ? 0.0 : p_clock_step);
	}
	if (play_capture_observer && camera && p_delta > 0.0) {
		weather->lock_play_weather_at(camera->get_global_position());
		play_capture_observer = false;
	}
	if (!Engine::get_singleton()->is_editor_hint()) {
		weather->capture_starting_conditions();
	}
	weather->refresh_collected_view(camera, uses_radial_cloud_field());
	set("_view_weather", weather->get_view());
	const bool was_underwater = get("_observer_underwater");
	const bool space = space_mode();
	set("_observer_underwater", false);
	set("_airborne_exposure", space ? 0.0 : 1.0);
	set("_thunder_exposure", 1.0);
	const uint64_t camera_id = camera ? camera->get_instance_id() : 0;
	const uint64_t previous_camera_id = get("_exposure_camera_id");
	if (camera_id != previous_camera_id) {
		set("_wet_on_emerge_pending", false);
	}
	auto *exposure_owner = as_object<DynamicSkyWeatherExposure>(get("_exposure"));
	const auto *exposure = exposure_owner ? exposure_owner->get_observer_state() : nullptr;
	if (exposure && camera) {
		const double base = get_cloud_layer_value("cloud_base_km", 0.60);
		const double thickness = get_cloud_layer_value("cloud_thickness_km", 0.70);
		const int64_t mode = cloud_mode();
		const Vector3 observer = camera->get_global_position();
		const Vector3 origin = get_global_position();
		const double suppression = exposure->get_above_cloud_suppression(observer, origin, base, thickness, mode, space);
		const bool underwater = !space && exposure->is_underwater_at(exposure_owner, observer);
		set("_view_weather", exposure->filter_observer_channels(weather->get_view(), suppression, underwater, space));
		set("_observer_underwater", underwater);
		set("_airborne_exposure", space || underwater ? 0.0 : 1.0 - suppression);
		const Object *settings = get("exposure_settings");
		if (settings) {
			set("_thunder_exposure", Math::lerp(1.0, Math::clamp(double(settings->get("thunder_multiplier")), 0.0, 1.0), suppression));
		}
		if (underwater) {
			set("_thunder_exposure", 0.0);
			set("_wet_on_emerge_pending", false);
		} else if (!Engine::get_singleton()->is_editor_hint() && camera_id == previous_camera_id) {
			const bool pending = get("_wet_on_emerge_pending");
			set("_wet_on_emerge_pending", pending || exposure->should_wet_on_emerge(exposure_owner, was_underwater, false));
		}
	}
	set("_exposure_camera_id", camera_id);
}

bool SkyRigNative::uses_radial_cloud_field() {
	return cloud_mode() == VOLUMETRIC && !space_mode();
}

void SkyRigNative::apply_radial_cloud_field() {
	const auto *weather = get_weather_simulation();
	const Array storms = weather ? weather->get_native_radial_storms() : Array();
	auto *material = as_object<ShaderMaterial>(get("_sky_material"));
	if (!material) {
		return;
	}
	if (!uses_radial_cloud_field() || storms.is_empty()) {
		if (material->get_shader_parameter("radial_cloud_cell_count").get_type() != Variant::NIL) {
			set_sky_parameter("radial_cloud_cell_count", 0);
		}
		return;
	}
	PackedVector4Array cells;
	PackedVector4Array values;
	for (int64_t index = storms.size() - 1; index >= 0; --index) {
		auto *storm = as_object<Node3D>(storms[index]);
		if (!storm) {
			continue;
		}
		const Vector3 center = (storm->get_global_position() - get_global_position()) * 0.001;
		const Object *profile = storm->get("weather");
		const double coverage = profile ? double(profile->get("cloud_coverage")) : std::numeric_limits<double>::quiet_NaN();
		if (!center.is_finite() || !std::isfinite(coverage)) {
			continue;
		}
		cells.push_back(Vector4(center.x, center.z, double(storm->get("outer_radius")) * 0.001, double(storm->call("get_full_weather_radius")) * 0.001));
		values.push_back(Vector4(Math::clamp(coverage, 0.0, 1.0), double(storm->call("get_effective_alpha")), 0.0, 0.0));
		if (cells.size() == MAX_RADIAL_CLOUD_CELLS) {
			break;
		}
	}
	// Apply the reserved highest-priority slots in the physical sampler's order.
	cells.reverse();
	values.reverse();
	const int64_t count = cells.size();
	cells.resize(MAX_RADIAL_CLOUD_CELLS);
	values.resize(MAX_RADIAL_CLOUD_CELLS);
	set_sky_parameter("radial_cloud_cells", cells);
	set_sky_parameter("radial_cloud_cell_values", values);
	set_sky_parameter("radial_cloud_cell_count", count);
}

double SkyRigNative::get_cloud_layer_value(const StringName &name, double fallback) const {
	const auto *material = as_object<ShaderMaterial>(get("_sky_material"));
	if (!material) {
		return fallback;
	}
	Variant value = material->get_shader_parameter(name);
	const Ref<Shader> shader = material->get_shader();
	if (value.get_type() == Variant::NIL && shader.is_valid()) {
		value = RenderingServer::get_singleton()->shader_get_parameter_default(shader->get_rid(), name);
	}
	return value.get_type() == Variant::FLOAT || value.get_type() == Variant::INT ? double(value) : fallback;
}

void SkyRigNative::set_sky_parameter(const StringName &name, const Variant &value) {
	auto *material = as_object<ShaderMaterial>(get("_sky_material"));
	if (material && material->get_shader_parameter(name) != value) {
		material->set_shader_parameter(name, value);
	}
}

void SkyRigNative::apply_weather_effects(double delta) {
	const auto *weather = get_weather_simulation();
	if (Engine::get_singleton()->is_editor_hint() || !weather || weather->get_current().is_empty()) {
		return;
	}
	const Dictionary view = get("_view_weather");
	const bool space = space_mode();
	const bool underwater = get("_observer_underwater");
	const double rain = space ? 0.0 : double(view[StringName("rain")]);
	const double snow = space ? 0.0 : double(view[StringName("snow")]);
	const double dust = space ? 0.0 : double(view[StringName("dust")]);
	const Vector4 wind_sample = get_view_wind_sample();
	const Vector2 wind(wind_sample.x, wind_sample.z);
	const Vector3 sun_direction = get_sun_direction();
	const double sun_elevation = sun_direction.y;
	const bool particles = weather_particles_enabled();
	Object *precipitation = get("_precipitation");
	const Object *exposure_settings = get("exposure_settings");
	if (precipitation) {
		precipitation->call("set_observer_active", !space && !underwater && particles);
		precipitation->call("apply_weather", rain, snow, wind, dust, sun_elevation);
	}
	Object *audio = get("_audio");
	if (audio) {
		weather_audio_sample_remaining -= delta;
		if (delta == 0.0 || weather_audio_sample_remaining <= 0.0) {
			weather_audio_sample_remaining = WEATHER_AUDIO_SAMPLE_INTERVAL;
			if (auto *native_audio = Object::cast_to<SkyWeatherAudioNative>(audio)) {
				const Camera3D *camera = weather_camera();
				const Ref<Resource> authored = camera ? weather->get_dominant_profile_at(camera->get_global_position()) : weather->get_current_profile();
				const Ref<DynamicSkyWeather> profile = SkyLiveWeatherNative::preview_profile(authored);
				native_audio->set_weather_clips(profile.is_valid() ? profile->get_audio_clips() : Ref<DynamicSkyWeatherAudioClips>());
				native_audio->set_sound_layer_profiles(space ? Dictionary() : weather->get_profile_weights_at(camera ? camera->get_global_position() : get_global_position()));
			}
		}
		const bool muffle = underwater && exposure_settings && bool(exposure_settings->get("force_underwater_audio_occlusion"));
		audio->call("set_underwater", muffle);
		const Vector2 base_wind = space ? Vector2() : Vector2(view[StringName("wind")]);
		Vector2 mean_wind = base_wind;
		const Ref<Resource> settings = get_wind_settings();
		if (settings.is_valid()) {
			const Vector3 steady = SkyWindNative::sample_wind(settings, base_wind, 0.0, get_global_position(), get_wind_phase(), this, get_wind_direction_elapsed());
			mean_wind = Vector2(steady.x, steady.z);
		}
		audio->call("apply_weather", rain, snow, dust, wind, SkyWeatherStateNative::source_wind_strength(base_wind), wind_sample.w, mean_wind);
	}
	auto *airborne = as_object<Node3D>(get("_airborne"));
	if (airborne) {
		auto *effect_camera = precipitation ? as_object<Camera3D>(precipitation->call("get_effect_camera")) : nullptr;
		const bool collision = precipitation && bool(precipitation->get("surface_collision_enabled"));
		apply_airborne_weather(airborne, rain, snow, dust, wind, delta, sun_elevation, effect_camera, collision);
	}
	apply_underwater_fog_mask(underwater, airborne != nullptr);
	auto *environment = as_object<Environment>(get("_environment"));
	if (space && environment) {
		environment->set_volumetric_fog_enabled(false);
	}
	apply_authored_volumetric_fog(weather_camera(), sun_elevation);
	const Vector2 night_grade = update_camera_weather_exposure(get_viewport()->get_camera_3d(), rain, dust, sun_elevation, delta);
	Object *wind_debris = get("_wind_debris");
	if (wind_debris) {
		const double exposure = particles ? double(get("_airborne_exposure")) : 0.0;
		wind_debris->call("apply_weather", wind, view[StringName("gustiness")], delta, exposure);
	}
	const double temperature = get_clear_temperature();
	Object *screen = get("_screen_weather");
	if (screen) {
		const bool screen_active = !space && !(underwater && exposure_settings && bool(exposure_settings->get("suppress_screen_underwater")));
		if (screen_active && bool(get("_wet_on_emerge_pending"))) {
			screen->call("wet_on_emerge");
		}
		screen->call("apply_weather", rain, snow, dust, wind, temperature + double(view[StringName("temperature_offset")]),
				delta, screen_active, night_grade);
	}
	set("_wet_on_emerge_pending", false);
	const bool preserve_radial_cloud_coverage = uses_radial_cloud_field();
	Object *materials = get("_material_weather");
	if (materials) {
		materials->call("apply", get("_weather"), delta, temperature, get("material_weather_settings"), !space,
				preserve_radial_cloud_coverage, get("time_of_day"), sun_elevation);
	}
	const Object *rain_settings = get("rain_settings");
	if (precipitation && rain_settings && double(rain_settings->get("contact_normal_strength")) > 0.0) {
		TypedArray<MeshInstance3D> receivers;
		if (materials && rain > 0.0 && !underwater) {
			receivers = Array(materials->call("get_rain_contact_receivers"));
		}
		precipitation->call("set_rain_contact_receivers", receivers);
	}
	if (space) {
		return;
	}
	const Ref<World3D> world = get_world_3d();
	const Ref<DynamicSkyMaterialWeatherSettings> coating_settings = get("material_weather_settings");
	const Array surfaces = get_tree()->get_nodes_in_group("dynamic_sky_surfaces");
	for (const Variant &entry : surfaces) {
		Object *surface = entry;
		if (!surface || surface->call("get_surface_world") != Variant(world)) {
			continue;
		}
		const Vector3 position = surface->call("get_surface_position");
		if (coating_settings.is_valid() && coating_settings->get_startup_coating_mode() != 0) {
			if (auto *native = Object::cast_to<DynamicSkySurface>(surface); native && native->needs_starting_coating()) {
				native->seed_starting_coating(*coating_settings.ptr(), weather->sample_starting_at(position));
			}
		}
		const Dictionary local = weather->sample_at(position, preserve_radial_cloud_coverage, true, false);
		Dictionary accumulation = local;
		Vector2 surface_inputs = local.get(StringName("surface_precipitation"), Vector2(-1.0, -1.0));
		if (materials && bool(materials->call("uses_radial_coating", surface->call("get_surface_geometry")))) {
			accumulation = weather->sample_at(position, preserve_radial_cloud_coverage, true, true);
			surface_inputs = accumulation.get(StringName("surface_precipitation"),
					Vector2(accumulation[StringName("rain")], accumulation[StringName("snow")]));
		}
		surface->call("apply_weather", local[StringName("rain")], accumulation[StringName("snow")], accumulation[StringName("dust")],
				delta, temperature + double(accumulation[StringName("temperature_offset")]), accumulation[StringName("snow_coverage_limit")],
				surface_inputs, accumulation.get(StringName("rain_dust_wash"), 1.0));
	}
}

} // namespace dynamic_sky
