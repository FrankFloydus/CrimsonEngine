#include "airborne_lightning_settings.hpp"

#include "weather_resources.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

#define BIND_SETTING(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyDustFogLighting::_bind_methods() {
	ClassDB::bind_method(D_METHOD("sample_radiance", "sun_elevation", "moon_elevation", "sun_energy",
			"moon_energy", "dust_tint"), &DynamicSkyDustFogLighting::sample_radiance);

	BIND_SETTING(DynamicSkyDustFogLighting, OBJECT, solar_scattering, PROPERTY_HINT_RESOURCE_TYPE, "Gradient");
	BIND_SETTING(DynamicSkyDustFogLighting, OBJECT, lunar_scattering, PROPERTY_HINT_RESOURCE_TYPE, "Gradient");
	BIND_SETTING(DynamicSkyDustFogLighting, COLOR, night_ambient, PROPERTY_HINT_NONE, "");
}

Color DynamicSkyDustFogLighting::sample_radiance(double p_sun_elevation, double p_moon_elevation, double p_sun_energy,
		double p_moon_energy, const Color &p_dust_tint) {
	return SkyWeatherResourcesNative::dust_fog_radiance(this, p_sun_elevation, p_moon_elevation, p_sun_energy, p_moon_energy, p_dust_tint);
}

void DynamicSkyDustFogLighting::watch_gradient(const Ref<Gradient> &p_previous, const Ref<Gradient> &p_next) {
	const Callable changed = callable_mp(this, &DynamicSkyDustFogLighting::on_gradient_changed);
	if (p_previous.is_valid()) {
		p_previous->disconnect("changed", changed);
	}
	if (p_next.is_valid()) {
		p_next->connect("changed", changed, CONNECT_REFERENCE_COUNTED);
	}
}

void DynamicSkyDustFogLighting::on_gradient_changed() {
	emit_changed();
}

void DynamicSkyDustFogLighting::set_solar_scattering(const Ref<Gradient> &p_value) {
	if (solar_scattering == p_value) {
		return;
	}
	watch_gradient(solar_scattering, p_value);
	solar_scattering = p_value;
	emit_changed();
}

void DynamicSkyDustFogLighting::set_lunar_scattering(const Ref<Gradient> &p_value) {
	if (lunar_scattering == p_value) {
		return;
	}
	watch_gradient(lunar_scattering, p_value);
	lunar_scattering = p_value;
	emit_changed();
}

void DynamicSkyDustFogLighting::set_night_ambient(const Color &p_value) {
	night_ambient = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::_bind_methods() {
	BIND_ENUM_CONSTANT(VOLUMETRIC);
	BIND_ENUM_CONSTANT(POST_PROCESS);
	BIND_ENUM_CONSTANT(DISABLED);
	BIND_ENUM_CONSTANT(SOURCE_SNOW);
	BIND_ENUM_CONSTANT(SOURCE_SNOW_AND_DUST);

	BIND_SETTING(DynamicSkyWindFogSettings, INT, mode, PROPERTY_HINT_ENUM, "Volumetric,Post Process,Disabled,Source Snow,Source Snow and Dust");
	ADD_GROUP("Weather", "");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, intensity_scale, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, rain_amount, PROPERTY_HINT_RANGE, "0.0,1.0,0.001");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, storm_amount, PROPERTY_HINT_RANGE, "0.0,1.0,0.001");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, blizzard_amount, PROPERTY_HINT_RANGE, "0.0,1.0,0.001");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, dust_amount, PROPERTY_HINT_RANGE, "0.0,1.0,0.001");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, daylight_dust_scattering, PROPERTY_HINT_RANGE, "0.0,4.0,0.01");
	BIND_SETTING(DynamicSkyWindFogSettings, BOOL, calibrate_daylight_dust, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyWindFogSettings, OBJECT, dust_fog_lighting, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyDustFogLighting");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, dry_wind_amount, PROPERTY_HINT_RANGE, "0.0,1.0,0.001");
	ADD_GROUP("Ray Integration", "");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, trace_distance_meters, PROPERTY_HINT_RANGE, "2.0,40.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, sample_step_meters, PROPERTY_HINT_RANGE, "0.4,4.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, noise_scale_meters, PROPERTY_HINT_RANGE, "2.0,100.0,0.5,suffix:m");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, extinction_per_meter, PROPERTY_HINT_RANGE, "0.0,0.3,0.001");
	BIND_SETTING(DynamicSkyWindFogSettings, FLOAT, density_variation, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
}

void DynamicSkyWindFogSettings::_validate_property(PropertyInfo &p_property) const {
	const StringName &field = p_property.name;
	if ((mode != POST_PROCESS && (field == StringName("rain_amount") || field == StringName("storm_amount") ||
			field == StringName("blizzard_amount") || field == StringName("dry_wind_amount"))) ||
			(mode != POST_PROCESS && mode != SOURCE_SNOW_AND_DUST && field == StringName("dust_amount")) ||
			(mode != SOURCE_SNOW_AND_DUST && (field == StringName("calibrate_daylight_dust") ||
					field == StringName("daylight_dust_scattering") || field == StringName("dust_fog_lighting"))) ||
			((mode == VOLUMETRIC || mode == DISABLED) && (field == StringName("intensity_scale") ||
					field == StringName("trace_distance_meters") || field == StringName("sample_step_meters") ||
					field == StringName("noise_scale_meters") || field == StringName("extinction_per_meter") ||
					field == StringName("density_variation")))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyWindFogSettings::on_lighting_changed() {
	emit_changed();
}

void DynamicSkyWindFogSettings::set_mode(Mode p_value) {
	if (mode == p_value) {
		return;
	}
	mode = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyWindFogSettings::set_intensity_scale(double p_value) {
	if (intensity_scale == p_value) {
		return;
	}
	intensity_scale = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_rain_amount(double p_value) {
	if (rain_amount == p_value) {
		return;
	}
	rain_amount = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_storm_amount(double p_value) {
	if (storm_amount == p_value) {
		return;
	}
	storm_amount = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_blizzard_amount(double p_value) {
	if (blizzard_amount == p_value) {
		return;
	}
	blizzard_amount = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_dust_amount(double p_value) {
	if (dust_amount == p_value) {
		return;
	}
	dust_amount = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_daylight_dust_scattering(double p_value) {
	daylight_dust_scattering = Math::clamp(p_value, 0.0, 4.0);
	emit_changed();
}

void DynamicSkyWindFogSettings::set_calibrate_daylight_dust(bool p_value) {
	if (calibrate_daylight_dust == p_value) {
		return;
	}
	calibrate_daylight_dust = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_dust_fog_lighting(const Ref<DynamicSkyDustFogLighting> &p_value) {
	if (dust_fog_lighting == p_value) {
		return;
	}
	const Callable changed = callable_mp(this, &DynamicSkyWindFogSettings::on_lighting_changed);
	if (dust_fog_lighting.is_valid()) {
		dust_fog_lighting->disconnect("changed", changed);
	}
	dust_fog_lighting = p_value;
	if (dust_fog_lighting.is_valid()) {
		dust_fog_lighting->connect("changed", changed);
	}
	emit_changed();
}

void DynamicSkyWindFogSettings::set_dry_wind_amount(double p_value) {
	if (dry_wind_amount == p_value) {
		return;
	}
	dry_wind_amount = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_trace_distance_meters(double p_value) {
	if (trace_distance_meters == p_value) {
		return;
	}
	trace_distance_meters = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_sample_step_meters(double p_value) {
	if (sample_step_meters == p_value) {
		return;
	}
	sample_step_meters = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_noise_scale_meters(double p_value) {
	if (noise_scale_meters == p_value) {
		return;
	}
	noise_scale_meters = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_extinction_per_meter(double p_value) {
	if (extinction_per_meter == p_value) {
		return;
	}
	extinction_per_meter = p_value;
	emit_changed();
}

void DynamicSkyWindFogSettings::set_density_variation(double p_value) {
	if (density_variation == p_value) {
		return;
	}
	density_variation = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::_bind_methods() {
	ADD_GROUP("Weather Density", "");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, rain_density, PROPERTY_HINT_RANGE, "0.0,0.12,0.001");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, snow_density, PROPERTY_HINT_RANGE, "0.0,0.12,0.001");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_density, PROPERTY_HINT_RANGE, "0.0,0.16,0.001");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_ambient_scattering, PROPERTY_HINT_RANGE, "0.0,0.6,0.01");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dry_wind_density, PROPERTY_HINT_RANGE, "0.0,0.04,0.001");
	ADD_GROUP("Dust Particles", "");
	BIND_SETTING(DynamicSkyAirborneSettings, BOOL, dust_particles_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_particle_density_scale, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_particle_alpha, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, night_billow_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyAirborneSettings, COLOR, dust_particle_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_card_size, PROPERTY_HINT_RANGE, String::utf8("0.1,3.0,0.01,suffix:×"));
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_grain_size, PROPERTY_HINT_RANGE, String::utf8("0.1,3.0,0.01,suffix:×"));
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_wind_velocity, PROPERTY_HINT_RANGE, "0.0,28.0,0.1,suffix:m/s");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_velocity_randomization, PROPERTY_HINT_RANGE, String::utf8("0.0,2.0,0.01,suffix:×"));
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, dust_particle_time_scale, PROPERTY_HINT_RANGE, String::utf8("0.1,2.0,0.01,suffix:×"));
	ADD_GROUP("Shelter", "");
	BIND_SETTING(DynamicSkyAirborneSettings, INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, roof_probe_height, PROPERTY_HINT_RANGE, "0.0,40.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyAirborneSettings, FLOAT, ground_probe_depth, PROPERTY_HINT_RANGE, "0.0,100.0,1.0,suffix:m");
	ADD_GROUP("Weather Color", "");
	BIND_SETTING(DynamicSkyAirborneSettings, COLOR, rain_color, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyAirborneSettings, COLOR, snow_color, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyAirborneSettings, COLOR, dust_color, PROPERTY_HINT_NONE, "");
}

void DynamicSkyAirborneSettings::set_rain_density(double p_value) {
	if (rain_density == p_value) {
		return;
	}
	rain_density = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_snow_density(double p_value) {
	if (snow_density == p_value) {
		return;
	}
	snow_density = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_density(double p_value) {
	if (dust_density == p_value) {
		return;
	}
	dust_density = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_ambient_scattering(double p_value) {
	if (dust_ambient_scattering == p_value) {
		return;
	}
	dust_ambient_scattering = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dry_wind_density(double p_value) {
	if (dry_wind_density == p_value) {
		return;
	}
	dry_wind_density = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_particles_enabled(bool p_value) {
	if (dust_particles_enabled == p_value) {
		return;
	}
	dust_particles_enabled = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_particle_density_scale(double p_value) {
	const double value = Math::clamp(p_value, 0.0, 1.0);
	if (dust_particle_density_scale == value) {
		return;
	}
	dust_particle_density_scale = value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_particle_alpha(double p_value) {
	const double value = Math::clamp(p_value, 0.0, 1.0);
	if (dust_particle_alpha == value) {
		return;
	}
	dust_particle_alpha = value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_night_billow_opacity(double p_value) {
	const double value = Math::clamp(p_value, 0.0, 1.0);
	if (night_billow_opacity == value) {
		return;
	}
	night_billow_opacity = value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_particle_tint(const Color &p_value) {
	if (dust_particle_tint == p_value) {
		return;
	}
	dust_particle_tint = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_card_size(double p_value) {
	if (dust_card_size == p_value) {
		return;
	}
	dust_card_size = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_grain_size(double p_value) {
	if (dust_grain_size == p_value) {
		return;
	}
	dust_grain_size = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_wind_velocity(double p_value) {
	if (dust_wind_velocity == p_value) {
		return;
	}
	dust_wind_velocity = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_velocity_randomization(double p_value) {
	if (dust_velocity_randomization == p_value) {
		return;
	}
	dust_velocity_randomization = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_particle_time_scale(double p_value) {
	if (dust_particle_time_scale == p_value) {
		return;
	}
	dust_particle_time_scale = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_shelter_mask(int64_t p_value) {
	if (shelter_mask == p_value) {
		return;
	}
	shelter_mask = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_roof_probe_height(double p_value) {
	if (roof_probe_height == p_value) {
		return;
	}
	roof_probe_height = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_ground_probe_depth(double p_value) {
	if (ground_probe_depth == p_value) {
		return;
	}
	ground_probe_depth = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_rain_color(const Color &p_value) {
	if (rain_color == p_value) {
		return;
	}
	rain_color = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_snow_color(const Color &p_value) {
	if (snow_color == p_value) {
		return;
	}
	snow_color = p_value;
	emit_changed();
}

void DynamicSkyAirborneSettings::set_dust_color(const Color &p_value) {
	if (dust_color == p_value) {
		return;
	}
	dust_color = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::_bind_methods() {
	ADD_GROUP("Placement", "");
	BIND_SETTING(DynamicSkyLightningSettings, INT, ground_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, near_distance, PROPERTY_HINT_RANGE, "500.0,6000.0,10.0,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, far_distance, PROPERTY_HINT_RANGE, "500.0,6000.0,10.0,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, strike_angle, PROPERTY_HINT_RANGE, "0.0,180.0,1.0,degrees");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, ground_search_depth, PROPERTY_HINT_RANGE, "1.0,3000.0,1.0,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, cloud_to_cloud_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ADD_GROUP("Bolt", "");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, cloud_base_height, PROPERTY_HINT_RANGE, "250.0,4000.0,10.0,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, channel_depth, PROPERTY_HINT_RANGE, "30.0,650.0,5.0,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, bolt_radius, PROPERTY_HINT_RANGE, "0.1,15.0,0.05,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyLightningSettings, INT, branch_count, PROPERTY_HINT_RANGE, "0,8");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, intensity, PROPERTY_HINT_RANGE, "0.1,3.0,0.05");
	ADD_GROUP("Appearance", "");
	BIND_SETTING(DynamicSkyLightningSettings, COLOR, effect_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, daytime_flash_intensity, PROPERTY_HINT_RANGE, "0.0,5.0,0.05,or_greater");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, nighttime_flash_intensity, PROPERTY_HINT_RANGE, "0.0,5.0,0.05,or_greater");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, ambient_light_scale, PROPERTY_HINT_RANGE, "0.0,5.0,0.05,or_greater");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, flash_glow_intensity, PROPERTY_HINT_RANGE, "0.0,8.0,0.05,or_greater");
	ADD_GROUP("Scene Lighting", "");
	BIND_SETTING(DynamicSkyLightningSettings, BOOL, light_source_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyLightningSettings, COLOR, light_source_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, impact_light_energy, PROPERTY_HINT_RANGE, "0.0,32.0,0.1,or_greater");
	BIND_SETTING(DynamicSkyLightningSettings, BOOL, cast_shadows, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyLightningSettings, BOOL, sheet_cast_shadows, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Cloud Rays", "");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, cloud_ray_intensity, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater");
	BIND_SETTING(DynamicSkyLightningSettings, OBJECT, cloud_ray_envelope, PROPERTY_HINT_RESOURCE_TYPE, "Curve");
	ADD_GROUP("Timing", "");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, leader_duration, PROPERTY_HINT_RANGE, "0.0,0.2,0.005,suffix:s");
	BIND_SETTING(DynamicSkyLightningSettings, FLOAT, return_duration, PROPERTY_HINT_RANGE, "0.05,4.0,0.005,or_greater,suffix:s");
	ADD_GROUP("Editor Preview", "");
	BIND_SETTING(DynamicSkyLightningSettings, BOOL, preview_flashes, PROPERTY_HINT_NONE, "");
}

DynamicSkyLightningSettings::DynamicSkyLightningSettings() {
	set_local_to_scene(true);
}

void DynamicSkyLightningSettings::_validate_property(PropertyInfo &p_property) const {
	const StringName &field = p_property.name;
	if (!light_source_enabled && (field == StringName("light_source_tint") || field == StringName("cast_shadows") ||
			field == StringName("sheet_cast_shadows"))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyLightningSettings::set_ground_mask(int64_t p_value) {
	ground_mask = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_near_distance(double p_value) {
	near_distance = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_far_distance(double p_value) {
	far_distance = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_strike_angle(double p_value) {
	strike_angle = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_ground_search_depth(double p_value) {
	ground_search_depth = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_cloud_to_cloud_fraction(double p_value) {
	cloud_to_cloud_fraction = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_cloud_base_height(double p_value) {
	cloud_base_height = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_channel_depth(double p_value) {
	channel_depth = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_bolt_radius(double p_value) {
	bolt_radius = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_branch_count(int64_t p_value) {
	branch_count = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_intensity(double p_value) {
	intensity = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_effect_tint(const Color &p_value) {
	effect_tint = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_daytime_flash_intensity(double p_value) {
	daytime_flash_intensity = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyLightningSettings::set_nighttime_flash_intensity(double p_value) {
	nighttime_flash_intensity = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyLightningSettings::set_ambient_light_scale(double p_value) {
	ambient_light_scale = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyLightningSettings::set_flash_glow_intensity(double p_value) {
	flash_glow_intensity = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyLightningSettings::set_light_source_enabled(bool p_value) {
	light_source_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyLightningSettings::set_light_source_tint(const Color &p_value) {
	light_source_tint = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_impact_light_energy(double p_value) {
	impact_light_energy = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_cast_shadows(bool p_value) {
	cast_shadows = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_sheet_cast_shadows(bool p_value) {
	sheet_cast_shadows = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_cloud_ray_intensity(double p_value) {
	cloud_ray_intensity = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyLightningSettings::set_cloud_ray_envelope(const Ref<Curve> &p_value) {
	cloud_ray_envelope = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_leader_duration(double p_value) {
	leader_duration = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_return_duration(double p_value) {
	return_duration = p_value;
	emit_changed();
}

void DynamicSkyLightningSettings::set_preview_flashes(bool p_value) {
	preview_flashes = p_value;
	emit_changed();
}

void DynamicSkyParticleSettings::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_distance_range"), &DynamicSkyParticleSettings::get_distance_range);

	BIND_SETTING(DynamicSkyParticleSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyParticleSettings, FLOAT, maximum_distance, PROPERTY_HINT_RANGE, "0.0,100.0,0.1,or_greater,suffix:m");
	BIND_SETTING(DynamicSkyParticleSettings, FLOAT, fade_distance, PROPERTY_HINT_RANGE, "0.0,25.0,0.1,or_greater,suffix:m");
}

void DynamicSkyParticleSettings::_validate_property(PropertyInfo &p_property) const {
	const StringName &field = p_property.name;
	if ((field == StringName("maximum_distance") && !enabled) ||
			(field == StringName("fade_distance") && (!enabled || maximum_distance == 0.0))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

Vector2 DynamicSkyParticleSettings::get_distance_range() const {
	return SkyWeatherResourcesNative::particle_distance_range(maximum_distance, fade_distance);
}

void DynamicSkyParticleSettings::set_enabled(bool p_value) {
	enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyParticleSettings::set_maximum_distance(double p_value) {
	maximum_distance = Math::max(p_value, 0.0);
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyParticleSettings::set_fade_distance(double p_value) {
	fade_distance = Math::max(p_value, 0.0);
	emit_changed();
}

void register_airborne_lightning_settings_types() {
	ClassDB::register_class<DynamicSkyDustFogLighting>();
	ClassDB::register_class<DynamicSkyWindFogSettings>();
	ClassDB::register_class<DynamicSkyAirborneSettings>();
	ClassDB::register_class<DynamicSkyLightningSettings>();
	ClassDB::register_class<DynamicSkyParticleSettings>();
}

#undef BIND_SETTING

} // namespace dynamic_sky
