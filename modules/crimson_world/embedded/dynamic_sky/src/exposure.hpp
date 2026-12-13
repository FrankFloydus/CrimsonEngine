#pragma once

#include <godot_cpp/classes/area3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/camera_attributes_practical.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/shape3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyWeatherExposureNative : public RefCounted {
	GDCLASS(SkyWeatherExposureNative, RefCounted)

	Ref<Resource> settings;
	double runtime_seconds = 0.0;
	ObjectID cloud_interior_volume;
	ObjectID exposure_camera;
	Ref<CameraAttributesPractical> exposure_camera_template;
	Ref<CameraAttributesPractical> exposure_camera_attributes;
	bool night_storm_camera = false;
	double flash_hold_remaining = 0.0;
	Ref<Environment> bias_environment;

	bool enabled() const;
	void clear_camera_exposure();
	void hide_cloud_interior();

protected:
	static void _bind_methods();

public:
	void set_settings(const Ref<Resource> &p_settings) { settings = p_settings; }
	void reset_runtime() { runtime_seconds = 0.0; }
	void advance(double p_delta) { runtime_seconds += p_delta; }
	void clear_observer();
	double get_night_storm_weight(double p_rain, double p_sun_height) const;
	void update_camera_exposure(Camera3D *p_camera, double p_dust, double p_sun_height, double p_storm_weight, double p_delta,
			double p_cloud_coverage, double p_fog_amount, double p_interior_bias = 0.0);
	void update_exposure_bias(const Ref<Environment> &p_environment, double p_dust, double p_sun_height, double p_cloud_coverage,
			double p_fog_amount, double p_interior_bias = 0.0);
	void clear_exposure_bias();
	void hold_night_storm_exposure();
	Vector2 get_night_storm_grade(Camera3D *p_camera, double p_weight) const;
	TypedDictionary<StringName, Variant> filter_view(Node3D *p_owner, const TypedDictionary<StringName, Variant> &p_weather, const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) const;
	TypedDictionary<StringName, Variant> filter_observer_channels(const TypedDictionary<StringName, Variant> &p_weather, double p_suppression, bool p_underwater, bool p_space_mode) const;
	double get_above_cloud_suppression(const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) const;
	double get_water_level_at(Node3D *p_owner, const Vector3 &p_world_position) const;
	bool is_underwater_at(Node3D *p_owner, const Vector3 &p_world_position) const;
	double get_airborne_exposure(Node3D *p_owner, const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode) const;
	bool should_wet_on_emerge(Node3D *p_owner, bool p_was_underwater, bool p_now_underwater) const;
	void update_cloud_interior(Node3D *p_owner, Camera3D *p_camera, const Ref<ShaderMaterial> &p_sky_material,
			const Ref<Environment> &p_environment, const Vector3 &p_rig_origin, bool p_volumetric_view, const Ref<Shader> &p_fog_shader, double p_fog_length = 0.0);
	static double calculate_bias(const Ref<Resource> &p_settings, double p_sun_elevation, double p_cloud_coverage, double p_fog_amount, double p_dust);
	static void enter_water_region(Node3D *p_owner);
	static void update_water_region(Node3D *p_owner, const Ref<Shape3D> &p_shape);
	static PackedStringArray water_region_warnings(Node3D *p_owner, const Ref<Shape3D> &p_shape);
	static double water_region_level(Node3D *p_owner, const Ref<Shape3D> &p_shape, bool p_enabled, const Vector3 &p_world_position);
};

class DynamicSkyNightStormSettings : public Resource {
	GDCLASS(DynamicSkyNightStormSettings, Resource)

	Ref<CameraAttributesPractical> camera_attributes;
	double moon_irradiance = 0.13;
	double sky_irradiance = 0.13;
	double shadow_grade_strength = 1.0;
	double shadow_toe_end = 0.33;
	double flash_hold_seconds = 0.0;

protected:
	static void _bind_methods();

public:
	void set_camera_attributes(const Ref<CameraAttributesPractical> &p_value) { camera_attributes = p_value; }
	Ref<CameraAttributesPractical> get_camera_attributes() const { return camera_attributes; }
	void set_moon_irradiance(double p_value) { moon_irradiance = p_value; }
	double get_moon_irradiance() const { return moon_irradiance; }
	void set_sky_irradiance(double p_value) { sky_irradiance = p_value; }
	double get_sky_irradiance() const { return sky_irradiance; }
	void set_shadow_grade_strength(double p_value) { shadow_grade_strength = p_value; }
	double get_shadow_grade_strength() const { return shadow_grade_strength; }
	void set_shadow_toe_end(double p_value) { shadow_toe_end = p_value; }
	double get_shadow_toe_end() const { return shadow_toe_end; }
	void set_flash_hold_seconds(double p_value) { flash_hold_seconds = p_value; }
	double get_flash_hold_seconds() const { return flash_hold_seconds; }
};

class DynamicSkyExposureSettings : public Resource {
	GDCLASS(DynamicSkyExposureSettings, Resource)

	Ref<CameraAttributesPractical> dust_night_exposure;
	Ref<DynamicSkyNightStormSettings> night_storm;
	bool enabled = true;
	double cloud_interior_fog_strength = 0.06;
	double exposure_bias_day = 0.0;
	double exposure_bias_dusk = 0.0;
	double exposure_bias_night = 0.0;
	double exposure_bias_cloudy = 0.0;
	double exposure_bias_foggy = 0.0;
	double exposure_bias_dusty = 0.0;
	bool above_clouds_enabled = true;
	double suppression_start = 0.10;
	double suppression_end = 0.65;
	double rain_multiplier = 0.0;
	double snow_multiplier = 0.0;
	double dust_multiplier = 0.0;
	double fog_multiplier = 0.0;
	double thunder_multiplier = 0.0;
	double wind_multiplier = 0.5;
	bool global_water_enabled = false;
	double global_water_level = 0.0;
	bool local_water_regions_enabled = true;
	bool suppress_screen_underwater = true;
	bool force_underwater_audio_occlusion = true;
	bool wet_screen_on_emerge = true;
	double emerging_runtime_delay_seconds = 1.0;

protected:
	static void _bind_methods();

public:
	void set_enabled(bool p_value) { enabled = p_value; }
	bool get_enabled() const { return enabled; }
	void set_cloud_interior_fog_strength(double p_value) { cloud_interior_fog_strength = p_value; }
	double get_cloud_interior_fog_strength() const { return cloud_interior_fog_strength; }
	void set_exposure_bias_day(double p_value);
	double get_exposure_bias_day() const { return exposure_bias_day; }
	void set_exposure_bias_dusk(double p_value);
	double get_exposure_bias_dusk() const { return exposure_bias_dusk; }
	void set_exposure_bias_night(double p_value);
	double get_exposure_bias_night() const { return exposure_bias_night; }
	void set_exposure_bias_cloudy(double p_value);
	double get_exposure_bias_cloudy() const { return exposure_bias_cloudy; }
	void set_exposure_bias_foggy(double p_value);
	double get_exposure_bias_foggy() const { return exposure_bias_foggy; }
	void set_exposure_bias_dusty(double p_value);
	double get_exposure_bias_dusty() const { return exposure_bias_dusty; }
	void set_dust_night_exposure(const Ref<CameraAttributesPractical> &p_value) { dust_night_exposure = p_value; }
	Ref<CameraAttributesPractical> get_dust_night_exposure() const { return dust_night_exposure; }
	void set_night_storm(const Ref<DynamicSkyNightStormSettings> &p_value) { night_storm = p_value; }
	Ref<DynamicSkyNightStormSettings> get_night_storm() const { return night_storm; }
	void set_above_clouds_enabled(bool p_value) { above_clouds_enabled = p_value; }
	bool get_above_clouds_enabled() const { return above_clouds_enabled; }
	void set_suppression_start(double p_value) { suppression_start = p_value; }
	double get_suppression_start() const { return suppression_start; }
	void set_suppression_end(double p_value) { suppression_end = p_value; }
	double get_suppression_end() const { return suppression_end; }
	void set_rain_multiplier(double p_value) { rain_multiplier = p_value; }
	double get_rain_multiplier() const { return rain_multiplier; }
	void set_snow_multiplier(double p_value) { snow_multiplier = p_value; }
	double get_snow_multiplier() const { return snow_multiplier; }
	void set_dust_multiplier(double p_value) { dust_multiplier = p_value; }
	double get_dust_multiplier() const { return dust_multiplier; }
	void set_fog_multiplier(double p_value) { fog_multiplier = p_value; }
	double get_fog_multiplier() const { return fog_multiplier; }
	void set_thunder_multiplier(double p_value) { thunder_multiplier = p_value; }
	double get_thunder_multiplier() const { return thunder_multiplier; }
	void set_wind_multiplier(double p_value) { wind_multiplier = p_value; }
	double get_wind_multiplier() const { return wind_multiplier; }
	void set_global_water_enabled(bool p_value) { global_water_enabled = p_value; }
	bool get_global_water_enabled() const { return global_water_enabled; }
	void set_global_water_level(double p_value) { global_water_level = p_value; }
	double get_global_water_level() const { return global_water_level; }
	void set_local_water_regions_enabled(bool p_value) { local_water_regions_enabled = p_value; }
	bool get_local_water_regions_enabled() const { return local_water_regions_enabled; }
	void set_suppress_screen_underwater(bool p_value) { suppress_screen_underwater = p_value; }
	bool get_suppress_screen_underwater() const { return suppress_screen_underwater; }
	void set_force_underwater_audio_occlusion(bool p_value) { force_underwater_audio_occlusion = p_value; }
	bool get_force_underwater_audio_occlusion() const { return force_underwater_audio_occlusion; }
	void set_wet_screen_on_emerge(bool p_value) { wet_screen_on_emerge = p_value; }
	bool get_wet_screen_on_emerge() const { return wet_screen_on_emerge; }
	void set_emerging_runtime_delay_seconds(double p_value) { emerging_runtime_delay_seconds = p_value; }
	double get_emerging_runtime_delay_seconds() const { return emerging_runtime_delay_seconds; }
	double get_exposure_bias(double p_sun_elevation, double p_cloud_coverage, double p_fog_amount, double p_dust);
};

class DynamicSkyWeatherExposure : public Node3D {
	GDCLASS(DynamicSkyWeatherExposure, Node3D)

	Ref<SkyWeatherExposureNative> observer_state;
	Ref<DynamicSkyExposureSettings> settings;
	Ref<Shader> cloud_interior_shader;
	using WeatherChannels = TypedDictionary<StringName, Variant>;

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	DynamicSkyWeatherExposure();

	void set_settings(const Ref<DynamicSkyExposureSettings> &p_value);
	Ref<DynamicSkyExposureSettings> get_settings() const { return settings; }
	const SkyWeatherExposureNative *get_observer_state() const { return observer_state.ptr(); }

	void clear_observer() { observer_state->clear_observer(); }
	double get_night_storm_weight(double p_rain, double p_sun_height) const { return observer_state->get_night_storm_weight(p_rain, p_sun_height); }
	void update_camera_exposure(Camera3D *p_camera, double p_dust, double p_sun_height, double p_storm_weight, double p_delta,
			double p_cloud_coverage = 0.0, double p_fog_amount = 0.0, double p_interior_bias = 0.0);
	void update_exposure_bias(const Ref<Environment> &p_environment, double p_dust, double p_sun_elevation, double p_cloud_coverage, double p_fog_amount);
	void clear_exposure_bias() { observer_state->clear_exposure_bias(); }
	void update_dust_exposure(Camera3D *p_camera, double p_dust, double p_sun_height);
	void hold_night_storm_exposure() { observer_state->hold_night_storm_exposure(); }
	Vector2 get_night_storm_grade(Camera3D *p_camera, double p_weight) const { return observer_state->get_night_storm_grade(p_camera, p_weight); }
	WeatherChannels filter_view(const WeatherChannels &p_weather, const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode = false);
	double get_above_cloud_suppression(const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode = false) const;
	double get_water_level_at(const Vector3 &p_world_position) { return observer_state->get_water_level_at(this, p_world_position); }
	bool is_underwater_at(const Vector3 &p_world_position) { return observer_state->is_underwater_at(this, p_world_position); }
	double get_airborne_exposure(const Vector3 &p_observer, const Vector3 &p_rig_origin, double p_cloud_base_km, double p_cloud_thickness_km, int p_cloud_mode, bool p_space_mode = false);
	bool should_wet_on_emerge(bool p_was_underwater, bool p_now_underwater) { return observer_state->should_wet_on_emerge(this, p_was_underwater, p_now_underwater); }
	void update_cloud_interior(Camera3D *p_camera, const Ref<ShaderMaterial> &p_sky_material, const Ref<Environment> &p_environment,
			const Vector3 &p_rig_origin, bool p_volumetric_view, double p_fog_length = 0.0);
};

class DynamicSkyWaterRegion : public Area3D {
	GDCLASS(DynamicSkyWaterRegion, Area3D)

	Ref<Shape3D> region;
	bool enabled = true;

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	void set_enabled(bool p_value) { enabled = p_value; }
	bool get_enabled() const { return enabled; }
	void set_region(const Ref<Shape3D> &p_value);
	Ref<Shape3D> get_region() const { return region; }
	double get_water_level_at(const Vector3 &p_world_position);
	PackedStringArray _get_configuration_warnings() const override;
};

void register_exposure_types();

} // namespace dynamic_sky
