#pragma once

#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/vector4.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyWindSettings : public Resource {
	GDCLASS(DynamicSkyWindSettings, Resource)

public:
	enum DirectionSource { WEATHER, ANGLE, NODE };

private:
	DirectionSource direction_source = WEATHER;
	double direction_degrees = 0.0;
	NodePath direction_node;
	bool enable_direction_variation = false;
	double maximum_direction_variation = 60.0;
	double direction_variation_speed = 1.0;
	bool gusts_enabled = true;
	double gust_period_seconds = 2.0;
	double gust_intensity = 0.45;
	double lateral_variation = 0.13;
	double gust_wavelength_meters = 72.0;
	int64_t gust_seed = 8179;
	bool directional_source_enabled = true;
	double directional_source_speed_scale = 1.0;
	double directional_source_update_period = 0.0;

protected:
	static void _bind_methods();

public:
	void _validate_property(PropertyInfo &p_property) const;

	void set_direction_source(DirectionSource p_value);
	DirectionSource get_direction_source() const { return direction_source; }
	void set_direction_degrees(double p_value);
	double get_direction_degrees() const { return direction_degrees; }
	void set_direction_node(const NodePath &p_value);
	NodePath get_direction_node() const { return direction_node; }
	void set_enable_direction_variation(bool p_value);
	bool get_enable_direction_variation() const { return enable_direction_variation; }
	void set_maximum_direction_variation(double p_value);
	double get_maximum_direction_variation() const { return maximum_direction_variation; }
	void set_direction_variation_speed(double p_value);
	double get_direction_variation_speed() const { return direction_variation_speed; }
	void set_gusts_enabled(bool p_value);
	bool get_gusts_enabled() const { return gusts_enabled; }
	void set_gust_period_seconds(double p_value);
	double get_gust_period_seconds() const { return gust_period_seconds; }
	void set_gust_intensity(double p_value);
	double get_gust_intensity() const { return gust_intensity; }
	void set_lateral_variation(double p_value);
	double get_lateral_variation() const { return lateral_variation; }
	void set_gust_wavelength_meters(double p_value);
	double get_gust_wavelength_meters() const { return gust_wavelength_meters; }
	void set_gust_seed(int64_t p_value);
	int64_t get_gust_seed() const { return gust_seed; }
	void set_directional_source_enabled(bool p_value);
	bool get_directional_source_enabled() const { return directional_source_enabled; }
	void set_directional_source_speed_scale(double p_value);
	double get_directional_source_speed_scale() const { return directional_source_speed_scale; }
	void set_directional_source_update_period(double p_value);
	double get_directional_source_update_period() const { return directional_source_update_period; }

	double phase_speed();
	Vector3 sample_wind(Vector2 p_base_wind, double p_gustiness, Vector3 p_position, double p_phase,
			Node3D *p_rig, double p_direction_elapsed_seconds = -1.0);
	Vector4 sample_wind_and_gust(Vector2 p_base_wind, double p_gustiness, Vector3 p_position, double p_phase,
			Node3D *p_rig, double p_direction_elapsed_seconds = -1.0);
};

class DynamicSkyWindShakeSettings : public Resource {
	GDCLASS(DynamicSkyWindShakeSettings, Resource)

	double start_wind_speed = 8.0;
	double full_wind_speed = 24.0;
	Vector2 maximum_offset_meters = Vector2(0.025, 0.017);
	double frequency_hz = 2.3;
	double response_rate = 7.0;
	int64_t shelter_mask = 1;
	double upwind_probe_distance = 7.0;
	double roof_probe_distance = 9.0;
	double shelter_sample_interval = 0.13;

protected:
	static void _bind_methods();

public:
	void set_start_wind_speed(double p_value);
	double get_start_wind_speed() const { return start_wind_speed; }
	void set_full_wind_speed(double p_value);
	double get_full_wind_speed() const { return full_wind_speed; }
	void set_maximum_offset_meters(const Vector2 &p_value);
	Vector2 get_maximum_offset_meters() const { return maximum_offset_meters; }
	void set_frequency_hz(double p_value);
	double get_frequency_hz() const { return frequency_hz; }
	void set_response_rate(double p_value);
	double get_response_rate() const { return response_rate; }
	void set_shelter_mask(int64_t p_value);
	int64_t get_shelter_mask() const { return shelter_mask; }
	void set_upwind_probe_distance(double p_value);
	double get_upwind_probe_distance() const { return upwind_probe_distance; }
	void set_roof_probe_distance(double p_value);
	double get_roof_probe_distance() const { return roof_probe_distance; }
	void set_shelter_sample_interval(double p_value);
	double get_shelter_sample_interval() const { return shelter_sample_interval; }
};

class DynamicSkyScreenSettings : public Resource {
	GDCLASS(DynamicSkyScreenSettings, Resource)

	bool enabled = true;
	bool droplets_enabled = true;
	double maximum_wetness = 0.76;
	double wetting_seconds = 3.8;
	double drying_seconds = 17.0;
	double droplet_scale = 1.0;
	double droplet_refraction_pixels = 9.0;
	bool frost_enabled = false;
	double frost_from_snow = 1.0;
	double frost_manual = 0.0;
	double frost_intensity = 1.0;
	double frost_interior_multiplier = 0.0;
	double freezing_seconds = 8.0;
	double thawing_seconds = 12.0;
	double frost_opacity = 0.175;
	double frost_scale = 3.0;
	double frost_refraction_pixels = 12.0;
	double frost_distortion_alpha = 0.85;
	Color frost_tint = Color(0.751819, 0.779023, 0.794025);
	double frost_falloff_shape = 0.5;
	double frost_falloff_exponent = 1.35;
	double frost_center_mask = 0.0;
	double frost_edge_mask = 1.0;
	double frost_scatter = 2.0;
	double frost_sharpness = 12.0;
	bool frost_randomize_offset = true;
	Ref<Texture2D> frost_texture;
	bool heat_enabled = true;
	double heat_start_temperature = 29.0;
	double heat_full_temperature = 43.0;
	double heat_refraction_pixels = 2.6;
	double heat_horizon_width = 0.24;
	bool sun_shafts_enabled = false;
	double sun_shafts_strength = 0.30;
	double sun_shafts_max_brightness = 0.35;
	double sun_shafts_threshold = 0.75;
	Color sun_shafts_tint = Color(1.0, 1.0, 1.0);
	bool moon_shafts_enabled = false;
	double moon_shafts_strength = 0.40;
	double moon_shafts_max_brightness = 0.15;
	double moon_shafts_threshold = 0.15;
	Color moon_shafts_tint = Color(1.0, 1.0, 1.0);
	bool lens_flare_enabled = false;
	int64_t lens_flare_style = 0;
	double lens_flare_strength = 0.30;
	double lens_flare_threshold = 0.95;
	double lens_flare_scale = 1.0;
	Color lens_flare_tint = Color(1.0, 0.79, 0.56);
	int64_t shelter_mask = 1;
	double roof_probe_height = 12.0;

protected:
	static void _bind_methods();

public:
	DynamicSkyScreenSettings();

	void _validate_property(PropertyInfo &p_property) const;

	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_droplets_enabled(bool p_value);
	bool get_droplets_enabled() const { return droplets_enabled; }
	void set_maximum_wetness(double p_value);
	double get_maximum_wetness() const { return maximum_wetness; }
	void set_wetting_seconds(double p_value);
	double get_wetting_seconds() const { return wetting_seconds; }
	void set_drying_seconds(double p_value);
	double get_drying_seconds() const { return drying_seconds; }
	void set_droplet_scale(double p_value);
	double get_droplet_scale() const { return droplet_scale; }
	void set_droplet_refraction_pixels(double p_value);
	double get_droplet_refraction_pixels() const { return droplet_refraction_pixels; }
	void set_frost_enabled(bool p_value);
	bool get_frost_enabled() const { return frost_enabled; }
	void set_frost_from_snow(double p_value);
	double get_frost_from_snow() const { return frost_from_snow; }
	void set_frost_manual(double p_value);
	double get_frost_manual() const { return frost_manual; }
	void set_frost_intensity(double p_value);
	double get_frost_intensity() const { return frost_intensity; }
	void set_frost_interior_multiplier(double p_value);
	double get_frost_interior_multiplier() const { return frost_interior_multiplier; }
	void set_freezing_seconds(double p_value);
	double get_freezing_seconds() const { return freezing_seconds; }
	void set_thawing_seconds(double p_value);
	double get_thawing_seconds() const { return thawing_seconds; }
	void set_frost_opacity(double p_value);
	double get_frost_opacity() const { return frost_opacity; }
	void set_frost_scale(double p_value);
	double get_frost_scale() const { return frost_scale; }
	void set_frost_refraction_pixels(double p_value);
	double get_frost_refraction_pixels() const { return frost_refraction_pixels; }
	void set_frost_distortion_alpha(double p_value);
	double get_frost_distortion_alpha() const { return frost_distortion_alpha; }
	void set_frost_tint(const Color &p_value);
	Color get_frost_tint() const { return frost_tint; }
	void set_frost_falloff_shape(double p_value);
	double get_frost_falloff_shape() const { return frost_falloff_shape; }
	void set_frost_falloff_exponent(double p_value);
	double get_frost_falloff_exponent() const { return frost_falloff_exponent; }
	void set_frost_center_mask(double p_value);
	double get_frost_center_mask() const { return frost_center_mask; }
	void set_frost_edge_mask(double p_value);
	double get_frost_edge_mask() const { return frost_edge_mask; }
	void set_frost_scatter(double p_value);
	double get_frost_scatter() const { return frost_scatter; }
	void set_frost_sharpness(double p_value);
	double get_frost_sharpness() const { return frost_sharpness; }
	void set_frost_randomize_offset(bool p_value);
	bool get_frost_randomize_offset() const { return frost_randomize_offset; }
	void set_frost_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_frost_texture() const { return frost_texture; }
	void set_heat_enabled(bool p_value);
	bool get_heat_enabled() const { return heat_enabled; }
	void set_heat_start_temperature(double p_value);
	double get_heat_start_temperature() const { return heat_start_temperature; }
	void set_heat_full_temperature(double p_value);
	double get_heat_full_temperature() const { return heat_full_temperature; }
	void set_heat_refraction_pixels(double p_value);
	double get_heat_refraction_pixels() const { return heat_refraction_pixels; }
	void set_heat_horizon_width(double p_value);
	double get_heat_horizon_width() const { return heat_horizon_width; }
	void set_sun_shafts_enabled(bool p_value);
	bool get_sun_shafts_enabled() const { return sun_shafts_enabled; }
	void set_sun_shafts_strength(double p_value);
	double get_sun_shafts_strength() const { return sun_shafts_strength; }
	void set_sun_shafts_max_brightness(double p_value);
	double get_sun_shafts_max_brightness() const { return sun_shafts_max_brightness; }
	void set_sun_shafts_threshold(double p_value);
	double get_sun_shafts_threshold() const { return sun_shafts_threshold; }
	void set_sun_shafts_tint(const Color &p_value);
	Color get_sun_shafts_tint() const { return sun_shafts_tint; }
	void set_moon_shafts_enabled(bool p_value);
	bool get_moon_shafts_enabled() const { return moon_shafts_enabled; }
	void set_moon_shafts_strength(double p_value);
	double get_moon_shafts_strength() const { return moon_shafts_strength; }
	void set_moon_shafts_max_brightness(double p_value);
	double get_moon_shafts_max_brightness() const { return moon_shafts_max_brightness; }
	void set_moon_shafts_threshold(double p_value);
	double get_moon_shafts_threshold() const { return moon_shafts_threshold; }
	void set_moon_shafts_tint(const Color &p_value);
	Color get_moon_shafts_tint() const { return moon_shafts_tint; }
	void set_lens_flare_enabled(bool p_value);
	bool get_lens_flare_enabled() const { return lens_flare_enabled; }
	void set_lens_flare_style(int64_t p_value);
	int64_t get_lens_flare_style() const { return lens_flare_style; }
	void set_lens_flare_strength(double p_value);
	double get_lens_flare_strength() const { return lens_flare_strength; }
	void set_lens_flare_threshold(double p_value);
	double get_lens_flare_threshold() const { return lens_flare_threshold; }
	void set_lens_flare_scale(double p_value);
	double get_lens_flare_scale() const { return lens_flare_scale; }
	void set_lens_flare_tint(const Color &p_value);
	Color get_lens_flare_tint() const { return lens_flare_tint; }
	void set_shelter_mask(int64_t p_value);
	int64_t get_shelter_mask() const { return shelter_mask; }
	void set_roof_probe_height(double p_value);
	double get_roof_probe_height() const { return roof_probe_height; }
};

class DynamicSkyWindDebrisSettings : public Resource {
	GDCLASS(DynamicSkyWindDebrisSettings, Resource)

	bool enabled = false;
	double start_wind_speed = 7.5;
	double full_wind_speed = 16.5;
	double emission_scale = 1.0;
	double wind_velocity_scale = 1.0;
	double fragment_scale = 1.0;
	double fragment_opacity = 1.0;
	Ref<Mesh> leaf_mesh_override;
	Ref<Mesh> needle_mesh_override;
	Ref<Mesh> twig_mesh_override;
	bool surface_collision_enabled = true;
	int64_t shelter_mask = 1;
	double roof_probe_distance = 9.0;
	double upwind_probe_distance = 6.0;
	double shelter_sample_interval = 0.13;

protected:
	static void _bind_methods();

public:
	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_start_wind_speed(double p_value);
	double get_start_wind_speed() const { return start_wind_speed; }
	void set_full_wind_speed(double p_value);
	double get_full_wind_speed() const { return full_wind_speed; }
	void set_emission_scale(double p_value);
	double get_emission_scale() const { return emission_scale; }
	void set_wind_velocity_scale(double p_value);
	double get_wind_velocity_scale() const { return wind_velocity_scale; }
	void set_fragment_scale(double p_value);
	double get_fragment_scale() const { return fragment_scale; }
	void set_fragment_opacity(double p_value);
	double get_fragment_opacity() const { return fragment_opacity; }
	void set_leaf_mesh_override(const Ref<Mesh> &p_value);
	Ref<Mesh> get_leaf_mesh_override() const { return leaf_mesh_override; }
	void set_needle_mesh_override(const Ref<Mesh> &p_value);
	Ref<Mesh> get_needle_mesh_override() const { return needle_mesh_override; }
	void set_twig_mesh_override(const Ref<Mesh> &p_value);
	Ref<Mesh> get_twig_mesh_override() const { return twig_mesh_override; }
	void set_surface_collision_enabled(bool p_value);
	bool get_surface_collision_enabled() const { return surface_collision_enabled; }
	void set_shelter_mask(int64_t p_value);
	int64_t get_shelter_mask() const { return shelter_mask; }
	void set_roof_probe_distance(double p_value);
	double get_roof_probe_distance() const { return roof_probe_distance; }
	void set_upwind_probe_distance(double p_value);
	double get_upwind_probe_distance() const { return upwind_probe_distance; }
	void set_shelter_sample_interval(double p_value);
	double get_shelter_sample_interval() const { return shelter_sample_interval; }
};

void register_weather_effect_settings_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyWindSettings::DirectionSource);
