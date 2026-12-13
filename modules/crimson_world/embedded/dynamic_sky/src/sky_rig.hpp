#pragma once

#include "weather_state.hpp"
#include "wind.hpp"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/vector3i.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

#include <memory>

namespace godot {
class DirectionalLight3D;
}

namespace dynamic_sky {

class SkyClockNative;
class DynamicSkyAstronomy;
class DynamicSkyClockSettings;
class SkyRadialStormSchedulerNative;
class CardinalAudioOcclusion;
class DynamicSkyInteriorAdjustments;
class DynamicSkyVolumetricFogSettings;

class SkyRigNative : public godot::Node3D {
	GDCLASS(SkyRigNative, godot::Node3D)

protected:
	enum CloudMode { VOLUMETRIC = 0, STATIC = 1, CLEAR = 2, DYNAMIC_2D = 3, SPACE = 4 };

	SkyWeatherStateNative *get_weather_simulation() const;
	godot::Ref<godot::Resource> get_wind_settings() const;
	bool space_mode();
	int64_t cloud_mode();
	int64_t color_mode();
	void set_cloud_mode(int64_t mode);
	void set_color_mode(int64_t mode);
	void set_volumetric_quality(int64_t quality);
	void set_weather(const godot::Ref<godot::Resource> &profile, double seconds = 0.0);
	godot::TypedDictionary<godot::StringName, godot::Variant> get_weather_state();
	godot::TypedDictionary<godot::StringName, godot::Variant> get_weather_at(godot::Vector3 position);
	double get_temperature_at(godot::Vector3 position);
	int64_t get_time_of_day_minutes() const;
	godot::Dictionary get_civil_date() const;
	bool set_calendar_date(int64_t p_year, int64_t p_month, int64_t p_day);
	godot::TypedDictionary<godot::StringName, godot::Variant> get_weather_snapshot_at(godot::Vector3 p_position);
	void update_gameplay_observers(double p_delta);
	int64_t gameplay_observed_day = 0;
	int64_t gameplay_observed_minute = -1;
	double gameplay_observer_remaining = 0.0;
	double weather_audio_sample_remaining = 0.0;
	bool gameplay_weather_initialized = false;
	bool gameplay_temperature_initialized = false;
	double gameplay_observed_temperature = 0.0;
	godot::ObjectID gameplay_observed_camera;
	godot::Ref<godot::Resource> gameplay_observed_weather;
	godot::Vector4 get_season_weights();
	godot::Ref<godot::Resource> capture_native_state();
	bool restore_state(const godot::Ref<godot::Resource> &snapshot);
	int64_t get_calendar_day_offset() const;
	void set_calendar_day_offset(int64_t day);
	godot::Vector3 base_sun_direction();
	godot::Vector3 simple_sun_direction(double hour);
	godot::Dictionary get_astronomy_sample();
	godot::Vector3 resolve_sun_direction(godot::Vector3 direction);
	godot::Vector3 get_sun_direction();
	godot::Vector3 get_moon_direction();
	double get_simple_lunar_phase() const;
	double get_moon_phase();
	double get_clear_temperature();
	SkyClockNative *get_sky_clock() const;
	SkyRadialStormSchedulerNative *get_radial_storm_scheduler() const;
	godot::Ref<DynamicSkyAstronomy> get_native_astronomy() const;
	godot::Ref<DynamicSkyClockSettings> get_native_clock_settings() const;
	godot::Dictionary sample_system_clock();
	void reset_sky_clock();
	void synchronize_system_time();
	double absolute_hour() const;
	bool uses_separate_day_night_schedule() const;
	double clock_speed() const;
	double next_clock_hour(double current_hour, double delta);
	double sun_height_at(double hour);
	void dispatch_clock_events(const godot::Array &events);
	godot::Dictionary civil_date_at(double p_absolute_hour);
	void synchronize_monthly_schedule();
	double legacy_diurnal_temperature(double p_sun_height);
	godot::Ref<godot::Resource> advance_climate(double delta, double clock_step, SkyWeatherStateNative &weather);
	void advance_regional_weather(SkyWeatherStateNative &r_weather, double p_delta, double p_clock_step);
	godot::Dictionary forecast_calendar_date;
	godot::Vector3i forecast_calendar_origin;
	int64_t forecast_calendar_day = 0;
	bool forecast_calendar_wall_clock = false;
	uint64_t scheduled_monthly_climate = 0;
	int64_t scheduled_civil_date = 0;
	godot::Ref<godot::Resource> scheduled_monthly_weather;
	godot::Vector4 season_weights_at(double hour);
	void spawn_scheduled_radial_storm(double next_hour);
	godot::Ref<godot::PackedScene> scheduled_radial_storm_scene;
	godot::Ref<godot::Environment> height_fog_environment;
	godot::Ref<godot::Environment> volumetric_weather_environment;
	godot::Ref<godot::Environment> interior_ambient_environment;
	std::shared_ptr<CardinalAudioOcclusion> interior_probe;
	godot::ObjectID interior_camera;
	godot::ObjectID fog_noise_volume;
	godot::ObjectID fog_sun;
	godot::ObjectID fog_moon;
	double unadjusted_sun_fog = 1.0;
	double unadjusted_moon_fog = 1.0;
	double interior_sample_remaining = 0.0;
	double interior_target = 0.0;
	double interior_weight = 0.0;
	void update_interior(godot::Camera3D *p_camera, double p_delta);
	void clear_interior();
	double get_interior_weight() const { return interior_weight; }
	godot::Ref<DynamicSkyInteriorAdjustments> active_interior_settings() const;
	godot::Ref<DynamicSkyVolumetricFogSettings> active_volumetric_fog_settings();
	void apply_authored_volumetric_fog(godot::Camera3D *p_camera, double p_sun_elevation);
	void restore_authored_volumetric_fog();
	void apply_atmospheric_lighting(godot::DirectionalLight3D *p_sun, godot::DirectionalLight3D *p_moon,
			const godot::Ref<godot::Environment> &p_environment);
	void restore_atmospheric_lighting();
	godot::ObjectID underwater_fog_environment;
	bool underwater_fog_enabled = false;
	godot::Camera3D *weather_camera() const;
	godot::Ref<godot::Resource> effective_wind_fog_settings() const;
	void trigger_lightning();
	void trigger_lightning_at(godot::Vector3 position);
	void on_lightning_struck(godot::Vector3 position, double intensity);
	void advance_lightning(double delta, godot::Camera3D *editor_camera = nullptr);
	void apply_weather_height_fog();
	void restore_authored_height_fog();
	double rainbow_target() const;
	void advance_rainbow(double delta);
	void apply_rainbow(godot::Camera3D *camera);
	double night_storm_weight(double rain, double elevation);
	godot::Vector2 update_camera_weather_exposure(godot::Camera3D *camera, double rain, double dust, double elevation, double delta);
	void apply_airborne_weather(godot::Node3D *airborne, double rain, double snow, double dust, godot::Vector2 wind,
			double delta, double sun_elevation, godot::Camera3D *camera, bool collision_enabled);
	void apply_underwater_fog_mask(bool underwater, bool fog_updated = false);
	bool weather_particles_enabled() const;
	void synchronize_particle_draw_distance();
	void apply_particle_draw_distance(godot::Node *effect);
	void update_editor_weather_preview(godot::Camera3D *camera, double delta, godot::Node *scene_root);
	void end_editor_weather_preview();
	void synchronize_preview_effect_settings();
	void update_preview_wind_debris(godot::Camera3D *camera, godot::Vector2 wind, double delta);
	void update_preview_lightning(godot::Camera3D *camera, double delta);
	void clear_preview_lightning();
	void free_preview_node(const godot::StringName &property);
	void apply_preview_surfaces(godot::Node *scene_root, double delta);
	void refresh_editor_sky_authoring();
	void refresh_editor_material_parameters();
	void enter_rig(const godot::Dictionary &bindings, const godot::Array &scalar_fields);
	void initialize_rig();
	godot::Ref<godot::Resource> apply_play_environment();
	bool play_time_locked = false;
	bool play_weather_locked = false;
	bool play_capture_observer = false;
	void exit_rig();
	void capture_scene_environment();
	void apply_effect_authoring(const godot::Dictionary &bindings);
	void apply_configuration(const godot::Array &references);
	void sync_environment_resources();
	void apply_authored_render_modes();
	godot::Ref<godot::Resource> resolve_starting_profile(const godot::Ref<godot::Resource> &fallback);
	void start_weather_changed();
	void celestial_changed();
	void redraw_authored_sky();
	void clock_settings_changed();
	void cloud_authoring_changed();
	void refresh_cloud_startup_offsets();
	void planets_changed();
	void update_planet_parameters(godot::Vector3 sun, godot::Vector3 moon);
	double get_authored_sky_number(const godot::StringName &parameter, double fallback) const;
	void apply_authored_sky_parameters(godot::Vector3 sun, double coverage, const godot::Dictionary &lighting);
	void restore_authored_sky_parameters();
	void rainbow_settings_changed();
	double get_wind_phase() const;
	double get_wind_direction_elapsed() const;
	godot::Vector3 get_observer_point();
	godot::Vector4 get_view_wind_sample();
	godot::Vector2 get_observer_wind();
	void advance_cloud_motion(double delta);
	void refresh_view_weather(double p_delta = 0.0, double p_clock_step = 0.0);
	void update_sky(bool refresh_weather);
	void apply_radial_cloud_field();
	double get_cloud_layer_value(const godot::StringName &name, double fallback) const;
	bool uses_radial_cloud_field();
	void set_sky_parameter(const godot::StringName &name, const godot::Variant &value);
	void apply_weather_effects(double delta);
	void apply_sky();
	void update_cloud_projector(godot::Camera3D *camera, double delta);
	double daylight_dust_weight(double dust, double elevation);
	double moonlit_dust_weight(double dust, double sun_elevation);
	double apply_distance_fog(godot::Environment *environment, const godot::Dictionary &view, bool space,
			double cloud_coverage, double dust, double elevation, double daylight_dust, double moonlit_dust,
			godot::Color dust_fog_color_linear, double dust_fog_weight, double broken_bank_weight);
	void apply_horizon_fog(godot::Environment *environment, double strength);

protected:
	static void _bind_methods();

public:
	void _process(double delta) override;
	void refresh_kit_weather_profile(const godot::Ref<godot::Resource> &p_profile);
	godot::Vector3 get_wind_at(godot::Vector3 position);
	godot::Vector3 get_directional_wind_at(godot::Vector3 position);
};

} // namespace dynamic_sky
