#pragma once

#include "airborne.hpp"
#include "airborne_lightning_settings.hpp"
#include "lightning.hpp"

namespace dynamic_sky {

using namespace godot;

class DynamicSkyLightning : public Node3D {
	GDCLASS(DynamicSkyLightning, Node3D)

	Ref<SkyLightningNative> native;
	Array preview_fields;
	ObjectID observer_id;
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
	double impact_light_energy = 5.0;
	double flash_glow_intensity = 2.0;
	double leader_duration = 0.045;
	double return_duration = NOMINAL_FLASH_DURATION;
	double cloud_ray_intensity = 1.0;
	Ref<Curve> cloud_ray_envelope;
	Color effect_tint = Color(1.0, 1.0, 1.0);
	bool light_source_enabled = true;
	Color light_source_tint = Color(1.0, 1.0, 1.0);
	bool cast_shadows = true;
	bool sheet_cast_shadows = false;
	bool preview_flashes = false;
	double daytime_flash_intensity = 1.0;
	double nighttime_flash_intensity = 1.0;
	double ambient_light_scale = 0.0;

protected:
	static void _bind_methods();

public:
	static constexpr double NOMINAL_FLASH_DURATION = 1.975;

	DynamicSkyLightning();
	void _ready() override;
	void _process(double p_delta) override;
	void _physics_process(double p_delta) override;
	void set_glow_environment(double p_sun_elevation, double p_cloud_base_m, double p_cloud_top_m = 1000000.0,
			const Vector2 &p_wind = Vector2(), double p_intensity_scale = 1.0);
	double get_intensity_scale(double p_sun_elevation, double p_ambient_brightness = 0.0);
	void strike_near_observer(bool p_sheet_only = false);
	void copy_preview_settings_from(DynamicSkyLightning *p_source);
	void preview_near_observer(Camera3D *p_view, bool p_sheet_only = false);
	void strike_at(const Vector3 &p_world_position);
	Vector3 get_flash_position() const;
	double get_full_flash_intensity() const;
	void clear_flash();

	void set_observer(Node3D *p_value);
	Node3D *get_observer() const;
	void set_ground_mask(int64_t p_value) { ground_mask = p_value; }
	int64_t get_ground_mask() const { return ground_mask; }
	void set_near_distance(double p_value) { near_distance = p_value; }
	double get_near_distance() const { return near_distance; }
	void set_far_distance(double p_value) { far_distance = p_value; }
	double get_far_distance() const { return far_distance; }
	void set_strike_angle(double p_value) { strike_angle = p_value; }
	double get_strike_angle() const { return strike_angle; }
	void set_ground_search_depth(double p_value) { ground_search_depth = p_value; }
	double get_ground_search_depth() const { return ground_search_depth; }
	void set_cloud_to_cloud_fraction(double p_value) { cloud_to_cloud_fraction = p_value; }
	double get_cloud_to_cloud_fraction() const { return cloud_to_cloud_fraction; }
	void set_cloud_base_height(double p_value) { cloud_base_height = p_value; }
	double get_cloud_base_height() const { return cloud_base_height; }
	void set_channel_depth(double p_value) { channel_depth = p_value; }
	double get_channel_depth() const { return channel_depth; }
	void set_bolt_radius(double p_value) { bolt_radius = p_value; }
	double get_bolt_radius() const { return bolt_radius; }
	void set_branch_count(int64_t p_value) { branch_count = p_value; }
	int64_t get_branch_count() const { return branch_count; }
	void set_intensity(double p_value) { intensity = p_value; }
	double get_intensity() const { return intensity; }
	void set_impact_light_energy(double p_value) { impact_light_energy = p_value; }
	double get_impact_light_energy() const { return impact_light_energy; }
	void set_flash_glow_intensity(double p_value) { flash_glow_intensity = p_value; }
	double get_flash_glow_intensity() const { return flash_glow_intensity; }
	void set_leader_duration(double p_value) { leader_duration = p_value; }
	double get_leader_duration() const { return leader_duration; }
	void set_return_duration(double p_value) { return_duration = p_value; }
	double get_return_duration() const { return return_duration; }
	void set_cloud_ray_intensity(double p_value);
	double get_cloud_ray_intensity() const { return cloud_ray_intensity; }
	void set_cloud_ray_envelope(const Ref<Curve> &p_value);
	Ref<Curve> get_cloud_ray_envelope() const { return cloud_ray_envelope; }
	void set_effect_tint(const Color &p_value);
	Color get_effect_tint() const { return effect_tint; }
	void set_light_source_enabled(bool p_value) { light_source_enabled = p_value; }
	bool get_light_source_enabled() const { return light_source_enabled; }
	void set_light_source_tint(const Color &p_value);
	Color get_light_source_tint() const { return light_source_tint; }
	void set_cast_shadows(bool p_value);
	bool get_cast_shadows() const { return cast_shadows; }
	void set_sheet_cast_shadows(bool p_value) { sheet_cast_shadows = p_value; }
	bool get_sheet_cast_shadows() const { return sheet_cast_shadows; }
	void set_preview_flashes(bool p_value);
	bool get_preview_flashes() const { return preview_flashes; }
	void set_daytime_flash_intensity(double p_value) { daytime_flash_intensity = p_value; }
	double get_daytime_flash_intensity() const { return daytime_flash_intensity; }
	void set_nighttime_flash_intensity(double p_value) { nighttime_flash_intensity = p_value; }
	double get_nighttime_flash_intensity() const { return nighttime_flash_intensity; }
	void set_ambient_light_scale(double p_value) { ambient_light_scale = p_value; }
	double get_ambient_light_scale() const { return ambient_light_scale; }
};

class DynamicSkyLightningCloudRays : public MeshInstance3D {
	GDCLASS(DynamicSkyLightningCloudRays, MeshInstance3D)

	Ref<SkyCloudRaysNative> native;
	Ref<Curve> default_envelope;
	double intensity = 1.0;
	Ref<Curve> envelope;
	bool editor_preview = false;

protected:
	static void _bind_methods();

public:
	DynamicSkyLightningCloudRays();
	void _ready() override;
	void _process(double p_delta) override;
	void begin(const Vector3 &p_cloud_position, double p_strike_duration, double p_noise_phase);
	void set_environment(double p_cloud_top_m, const Vector2 &p_wind);
	void set_effect_tint(const Vector3 &p_tint);
	void clear();

	void set_intensity(double p_value);
	double get_intensity() const { return intensity; }
	void set_envelope(const Ref<Curve> &p_value) { envelope = p_value; }
	Ref<Curve> get_envelope() const { return envelope; }
	void set_editor_preview(bool p_value) { editor_preview = p_value; }
	bool get_editor_preview() const { return editor_preview; }
};

class DynamicSkyAirborneWeather : public SkyAirborneNative {
	GDCLASS(DynamicSkyAirborneWeather, SkyAirborneNative)

	Ref<DynamicSkyWindFogSettings> wind_fog_settings;
	double rain_density = 0.019;
	double snow_density = 0.033;
	double dust_density = 0.052;
	double dust_ambient_scattering = 0.26;
	double dry_wind_density = 0.008;
	int64_t shelter_mask = 1;
	double roof_probe_height = 12.0;
	double ground_probe_depth = 35.0;
	Color rain_color = Color(0.76, 0.82, 0.88);
	Color snow_color = Color(0.84, 0.88, 0.93);
	Color dust_color = Color(0.67, 0.56, 0.43);
	bool dust_particles_enabled = true;
	Color dust_particle_tint = Color(1.0, 1.0, 1.0);
	double dust_card_size = 1.0;
	double dust_grain_size = 1.0;
	double dust_wind_velocity = 14.0;
	double dust_velocity_randomization = 1.0;
	double dust_particle_time_scale = 1.0;
	double dust_particle_alpha = 0.60;
	double night_billow_opacity = 0.35;
	bool editor_preview = false;
	bool particles_visible = true;

protected:
	static void _bind_methods();

public:
	void copy_visual_settings_from(const DynamicSkyAirborneWeather &p_source);

	void set_wind_fog_settings(const Ref<DynamicSkyWindFogSettings> &p_value) { wind_fog_settings = p_value; }
	Ref<DynamicSkyWindFogSettings> get_wind_fog_settings() const { return wind_fog_settings; }
	void set_rain_density(double p_value) { rain_density = p_value; }
	double get_rain_density() const { return rain_density; }
	void set_snow_density(double p_value) { snow_density = p_value; }
	double get_snow_density() const { return snow_density; }
	void set_dust_density(double p_value) { dust_density = p_value; }
	double get_dust_density() const { return dust_density; }
	void set_dust_ambient_scattering(double p_value) { dust_ambient_scattering = p_value; }
	double get_dust_ambient_scattering() const { return dust_ambient_scattering; }
	void set_dry_wind_density(double p_value) { dry_wind_density = p_value; }
	double get_dry_wind_density() const { return dry_wind_density; }
	void set_shelter_mask(int64_t p_value) { shelter_mask = p_value; }
	int64_t get_shelter_mask() const { return shelter_mask; }
	void set_roof_probe_height(double p_value) { roof_probe_height = p_value; }
	double get_roof_probe_height() const { return roof_probe_height; }
	void set_ground_probe_depth(double p_value) { ground_probe_depth = p_value; }
	double get_ground_probe_depth() const { return ground_probe_depth; }
	void set_rain_color(const Color &p_value) { rain_color = p_value; }
	Color get_rain_color() const { return rain_color; }
	void set_snow_color(const Color &p_value) { snow_color = p_value; }
	Color get_snow_color() const { return snow_color; }
	void set_dust_color(const Color &p_value) { dust_color = p_value; }
	Color get_dust_color() const { return dust_color; }
	void set_dust_particles_enabled(bool p_value) { dust_particles_enabled = p_value; }
	bool get_dust_particles_enabled() const { return dust_particles_enabled; }
	void set_dust_particle_tint(const Color &p_value) { dust_particle_tint = p_value; }
	Color get_dust_particle_tint() const { return dust_particle_tint; }
	void set_dust_card_size(double p_value) { dust_card_size = p_value; }
	double get_dust_card_size() const { return dust_card_size; }
	void set_dust_grain_size(double p_value) { dust_grain_size = p_value; }
	double get_dust_grain_size() const { return dust_grain_size; }
	void set_dust_wind_velocity(double p_value) { dust_wind_velocity = p_value; }
	double get_dust_wind_velocity() const { return dust_wind_velocity; }
	void set_dust_velocity_randomization(double p_value) { dust_velocity_randomization = p_value; }
	double get_dust_velocity_randomization() const { return dust_velocity_randomization; }
	void set_dust_particle_time_scale(double p_value) { dust_particle_time_scale = p_value; }
	double get_dust_particle_time_scale() const { return dust_particle_time_scale; }
	void set_dust_particle_alpha(double p_value) { dust_particle_alpha = p_value; }
	double get_dust_particle_alpha() const { return dust_particle_alpha; }
	void set_night_billow_opacity(double p_value) { night_billow_opacity = p_value; }
	double get_night_billow_opacity() const { return night_billow_opacity; }
	void set_dust_particle_density_scale(double p_value);
	double get_dust_particle_density_scale() const;
	void set_editor_preview(bool p_value) { editor_preview = p_value; }
	bool get_editor_preview() const { return editor_preview; }
	void set_particles_visible(bool p_value) { particles_visible = p_value; }
	bool get_particles_visible() const { return particles_visible; }
};

void register_airborne_lightning_nodes_types();

} // namespace dynamic_sky
