#pragma once

#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/resource.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyDustFogLighting : public Resource {
	GDCLASS(DynamicSkyDustFogLighting, Resource)

	Ref<Gradient> solar_scattering;
	Ref<Gradient> lunar_scattering;
	Color night_ambient = Color(0.0, 0.0, 0.0);

	void watch_gradient(const Ref<Gradient> &p_previous, const Ref<Gradient> &p_next);
	void on_gradient_changed();

protected:
	static void _bind_methods();

public:
	void set_solar_scattering(const Ref<Gradient> &p_value);
	Ref<Gradient> get_solar_scattering() const { return solar_scattering; }
	void set_lunar_scattering(const Ref<Gradient> &p_value);
	Ref<Gradient> get_lunar_scattering() const { return lunar_scattering; }
	void set_night_ambient(const Color &p_value);
	Color get_night_ambient() const { return night_ambient; }

	Color sample_radiance(double p_sun_elevation, double p_moon_elevation, double p_sun_energy,
			double p_moon_energy, const Color &p_dust_tint);
};

class DynamicSkyWindFogSettings : public Resource {
	GDCLASS(DynamicSkyWindFogSettings, Resource)

public:
	enum Mode {
		VOLUMETRIC,
		POST_PROCESS,
		DISABLED,
		SOURCE_SNOW,
		SOURCE_SNOW_AND_DUST,
	};

private:
	Mode mode = VOLUMETRIC;
	double intensity_scale = 1.0;
	double rain_amount = 0.1372;
	double storm_amount = 0.3967;
	double blizzard_amount = 0.56;
	double dust_amount = 0.70;
	double daylight_dust_scattering = 1.55;
	bool calibrate_daylight_dust = false;
	Ref<DynamicSkyDustFogLighting> dust_fog_lighting;
	double dry_wind_amount = 0.09;
	double trace_distance_meters = 18.0;
	double sample_step_meters = 1.2;
	double noise_scale_meters = 20.0;
	double extinction_per_meter = 0.12;
	double density_variation = 0.83;

	void on_lighting_changed();

protected:
	static void _bind_methods();

public:
	void _validate_property(PropertyInfo &p_property) const;

	void set_mode(Mode p_value);
	Mode get_mode() const { return mode; }
	void set_intensity_scale(double p_value);
	double get_intensity_scale() const { return intensity_scale; }
	void set_rain_amount(double p_value);
	double get_rain_amount() const { return rain_amount; }
	void set_storm_amount(double p_value);
	double get_storm_amount() const { return storm_amount; }
	void set_blizzard_amount(double p_value);
	double get_blizzard_amount() const { return blizzard_amount; }
	void set_dust_amount(double p_value);
	double get_dust_amount() const { return dust_amount; }
	void set_daylight_dust_scattering(double p_value);
	double get_daylight_dust_scattering() const { return daylight_dust_scattering; }
	void set_calibrate_daylight_dust(bool p_value);
	bool get_calibrate_daylight_dust() const { return calibrate_daylight_dust; }
	void set_dust_fog_lighting(const Ref<DynamicSkyDustFogLighting> &p_value);
	Ref<DynamicSkyDustFogLighting> get_dust_fog_lighting() const { return dust_fog_lighting; }
	void set_dry_wind_amount(double p_value);
	double get_dry_wind_amount() const { return dry_wind_amount; }
	void set_trace_distance_meters(double p_value);
	double get_trace_distance_meters() const { return trace_distance_meters; }
	void set_sample_step_meters(double p_value);
	double get_sample_step_meters() const { return sample_step_meters; }
	void set_noise_scale_meters(double p_value);
	double get_noise_scale_meters() const { return noise_scale_meters; }
	void set_extinction_per_meter(double p_value);
	double get_extinction_per_meter() const { return extinction_per_meter; }
	void set_density_variation(double p_value);
	double get_density_variation() const { return density_variation; }
};

class DynamicSkyAirborneSettings : public Resource {
	GDCLASS(DynamicSkyAirborneSettings, Resource)

	double rain_density = 0.019;
	double snow_density = 0.033;
	double dust_density = 0.052;
	double dust_ambient_scattering = 0.26;
	double dry_wind_density = 0.008;
	bool dust_particles_enabled = true;
	double dust_particle_density_scale = 1.0;
	double dust_particle_alpha = 0.60;
	double night_billow_opacity = 0.35;
	Color dust_particle_tint = Color(1.0, 1.0, 1.0);
	double dust_card_size = 1.0;
	double dust_grain_size = 1.0;
	double dust_wind_velocity = 14.0;
	double dust_velocity_randomization = 1.0;
	double dust_particle_time_scale = 1.0;
	int64_t shelter_mask = 1;
	double roof_probe_height = 12.0;
	double ground_probe_depth = 35.0;
	Color rain_color = Color(0.76, 0.82, 0.88);
	Color snow_color = Color(0.84, 0.88, 0.93);
	Color dust_color = Color(0.67, 0.56, 0.43);

protected:
	static void _bind_methods();

public:
	void set_rain_density(double p_value);
	double get_rain_density() const { return rain_density; }
	void set_snow_density(double p_value);
	double get_snow_density() const { return snow_density; }
	void set_dust_density(double p_value);
	double get_dust_density() const { return dust_density; }
	void set_dust_ambient_scattering(double p_value);
	double get_dust_ambient_scattering() const { return dust_ambient_scattering; }
	void set_dry_wind_density(double p_value);
	double get_dry_wind_density() const { return dry_wind_density; }
	void set_dust_particles_enabled(bool p_value);
	bool get_dust_particles_enabled() const { return dust_particles_enabled; }
	void set_dust_particle_density_scale(double p_value);
	double get_dust_particle_density_scale() const { return dust_particle_density_scale; }
	void set_dust_particle_alpha(double p_value);
	double get_dust_particle_alpha() const { return dust_particle_alpha; }
	void set_night_billow_opacity(double p_value);
	double get_night_billow_opacity() const { return night_billow_opacity; }
	void set_dust_particle_tint(const Color &p_value);
	Color get_dust_particle_tint() const { return dust_particle_tint; }
	void set_dust_card_size(double p_value);
	double get_dust_card_size() const { return dust_card_size; }
	void set_dust_grain_size(double p_value);
	double get_dust_grain_size() const { return dust_grain_size; }
	void set_dust_wind_velocity(double p_value);
	double get_dust_wind_velocity() const { return dust_wind_velocity; }
	void set_dust_velocity_randomization(double p_value);
	double get_dust_velocity_randomization() const { return dust_velocity_randomization; }
	void set_dust_particle_time_scale(double p_value);
	double get_dust_particle_time_scale() const { return dust_particle_time_scale; }
	void set_shelter_mask(int64_t p_value);
	int64_t get_shelter_mask() const { return shelter_mask; }
	void set_roof_probe_height(double p_value);
	double get_roof_probe_height() const { return roof_probe_height; }
	void set_ground_probe_depth(double p_value);
	double get_ground_probe_depth() const { return ground_probe_depth; }
	void set_rain_color(const Color &p_value);
	Color get_rain_color() const { return rain_color; }
	void set_snow_color(const Color &p_value);
	Color get_snow_color() const { return snow_color; }
	void set_dust_color(const Color &p_value);
	Color get_dust_color() const { return dust_color; }
};

class DynamicSkyLightningSettings : public Resource {
	GDCLASS(DynamicSkyLightningSettings, Resource)

	int64_t ground_mask = 1;
	double near_distance = 1400.0;
	double far_distance = 3000.0;
	double strike_angle = 16.0;
	double ground_search_depth = 1600.0;
	double cloud_to_cloud_fraction = 0.66;
	double cloud_base_height = 650.0;
	double channel_depth = 190.0;
	double bolt_radius = 6.5;
	int64_t branch_count = 3;
	double intensity = 1.0;
	Color effect_tint = Color(1.0, 1.0, 1.0);
	double daytime_flash_intensity = 1.0;
	double nighttime_flash_intensity = 1.0;
	double ambient_light_scale = 0.0;
	double flash_glow_intensity = 2.0;
	bool light_source_enabled = true;
	Color light_source_tint = Color(1.0, 1.0, 1.0);
	double impact_light_energy = 5.0;
	bool cast_shadows = true;
	bool sheet_cast_shadows = false;
	double cloud_ray_intensity = 1.0;
	Ref<Curve> cloud_ray_envelope;
	double leader_duration = 0.045;
	double return_duration = 1.975;
	bool preview_flashes = false;

protected:
	static void _bind_methods();

public:
	DynamicSkyLightningSettings();

	void _validate_property(PropertyInfo &p_property) const;

	void set_ground_mask(int64_t p_value);
	int64_t get_ground_mask() const { return ground_mask; }
	void set_near_distance(double p_value);
	double get_near_distance() const { return near_distance; }
	void set_far_distance(double p_value);
	double get_far_distance() const { return far_distance; }
	void set_strike_angle(double p_value);
	double get_strike_angle() const { return strike_angle; }
	void set_ground_search_depth(double p_value);
	double get_ground_search_depth() const { return ground_search_depth; }
	void set_cloud_to_cloud_fraction(double p_value);
	double get_cloud_to_cloud_fraction() const { return cloud_to_cloud_fraction; }
	void set_cloud_base_height(double p_value);
	double get_cloud_base_height() const { return cloud_base_height; }
	void set_channel_depth(double p_value);
	double get_channel_depth() const { return channel_depth; }
	void set_bolt_radius(double p_value);
	double get_bolt_radius() const { return bolt_radius; }
	void set_branch_count(int64_t p_value);
	int64_t get_branch_count() const { return branch_count; }
	void set_intensity(double p_value);
	double get_intensity() const { return intensity; }
	void set_effect_tint(const Color &p_value);
	Color get_effect_tint() const { return effect_tint; }
	void set_daytime_flash_intensity(double p_value);
	double get_daytime_flash_intensity() const { return daytime_flash_intensity; }
	void set_nighttime_flash_intensity(double p_value);
	double get_nighttime_flash_intensity() const { return nighttime_flash_intensity; }
	void set_ambient_light_scale(double p_value);
	double get_ambient_light_scale() const { return ambient_light_scale; }
	void set_flash_glow_intensity(double p_value);
	double get_flash_glow_intensity() const { return flash_glow_intensity; }
	void set_light_source_enabled(bool p_value);
	bool get_light_source_enabled() const { return light_source_enabled; }
	void set_light_source_tint(const Color &p_value);
	Color get_light_source_tint() const { return light_source_tint; }
	void set_impact_light_energy(double p_value);
	double get_impact_light_energy() const { return impact_light_energy; }
	void set_cast_shadows(bool p_value);
	bool get_cast_shadows() const { return cast_shadows; }
	void set_sheet_cast_shadows(bool p_value);
	bool get_sheet_cast_shadows() const { return sheet_cast_shadows; }
	void set_cloud_ray_intensity(double p_value);
	double get_cloud_ray_intensity() const { return cloud_ray_intensity; }
	void set_cloud_ray_envelope(const Ref<Curve> &p_value);
	Ref<Curve> get_cloud_ray_envelope() const { return cloud_ray_envelope; }
	void set_leader_duration(double p_value);
	double get_leader_duration() const { return leader_duration; }
	void set_return_duration(double p_value);
	double get_return_duration() const { return return_duration; }
	void set_preview_flashes(bool p_value);
	bool get_preview_flashes() const { return preview_flashes; }
};

class DynamicSkyParticleSettings : public Resource {
	GDCLASS(DynamicSkyParticleSettings, Resource)

	bool enabled = true;
	double maximum_distance = 0.0;
	double fade_distance = 3.0;

protected:
	static void _bind_methods();

public:
	void _validate_property(PropertyInfo &p_property) const;

	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_maximum_distance(double p_value);
	double get_maximum_distance() const { return maximum_distance; }
	void set_fade_distance(double p_value);
	double get_fade_distance() const { return fade_distance; }

	Vector2 get_distance_range() const;
};

void register_airborne_lightning_settings_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyWindFogSettings::Mode);
