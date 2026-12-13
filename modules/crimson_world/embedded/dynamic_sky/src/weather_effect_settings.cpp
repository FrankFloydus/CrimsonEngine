#include "weather_effect_settings.hpp"

#include "wind.hpp"

#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

#define BIND_SETTING(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyWindSettings::_bind_methods() {
	BIND_ENUM_CONSTANT(WEATHER);
	BIND_ENUM_CONSTANT(ANGLE);
	BIND_ENUM_CONSTANT(NODE);

	ClassDB::bind_method(D_METHOD("phase_speed"), &DynamicSkyWindSettings::phase_speed);
	ClassDB::bind_method(D_METHOD("sample_wind", "base_wind", "gustiness", "position", "phase", "rig", "direction_elapsed_seconds"),
			&DynamicSkyWindSettings::sample_wind, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("sample_wind_and_gust", "base_wind", "gustiness", "position", "phase", "rig", "direction_elapsed_seconds"),
			&DynamicSkyWindSettings::sample_wind_and_gust, DEFVAL(-1.0));

	ADD_GROUP("Direction", "");
	BIND_SETTING(DynamicSkyWindSettings, INT, direction_source, PROPERTY_HINT_ENUM, "Weather,Angle,Node");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, direction_degrees, PROPERTY_HINT_RANGE, "0.0,360.0,0.1,degrees");
	BIND_SETTING(DynamicSkyWindSettings, NODE_PATH, direction_node, PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D");
	BIND_SETTING(DynamicSkyWindSettings, BOOL, enable_direction_variation, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, maximum_direction_variation, PROPERTY_HINT_RANGE, "0.0,180.0,0.1,degrees");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, direction_variation_speed, PROPERTY_HINT_RANGE, "0.0,5.0,0.05,or_greater");
	ADD_GROUP("Shared Gust Field", "");
	BIND_SETTING(DynamicSkyWindSettings, BOOL, gusts_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, gust_period_seconds, PROPERTY_HINT_RANGE, "0.1,120.0,0.1,suffix:s");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, gust_intensity, PROPERTY_HINT_RANGE, "0.0,0.95,0.01");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, lateral_variation, PROPERTY_HINT_RANGE, "0.0,0.75,0.01");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, gust_wavelength_meters, PROPERTY_HINT_RANGE, "4.0,500.0,1.0,suffix:m");
	BIND_SETTING(DynamicSkyWindSettings, INT, gust_seed, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Directional Source", "");
	BIND_SETTING(DynamicSkyWindSettings, BOOL, directional_source_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, directional_source_speed_scale, PROPERTY_HINT_RANGE, "0.0,10.0,0.05,or_greater");
	BIND_SETTING(DynamicSkyWindSettings, FLOAT, directional_source_update_period, PROPERTY_HINT_RANGE, "0.0,4.0,0.05,or_greater,suffix:s");
}

void DynamicSkyWindSettings::_validate_property(PropertyInfo &p_property) const {
	const StringName &field = p_property.name;
	if ((field == StringName("direction_degrees") && direction_source != ANGLE) ||
			(field == StringName("direction_node") && direction_source != NODE) ||
			(!enable_direction_variation && (field == StringName("maximum_direction_variation") || field == StringName("direction_variation_speed"))) ||
			(!gusts_enabled && (field == StringName("gust_period_seconds") || field == StringName("gust_intensity") ||
				field == StringName("lateral_variation") || field == StringName("gust_wavelength_meters") || field == StringName("gust_seed"))) ||
			(!directional_source_enabled && (field == StringName("directional_source_speed_scale") || field == StringName("directional_source_update_period")))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

double DynamicSkyWindSettings::phase_speed() {
	return SkyWindNative::phase_speed(Ref<Resource>(this));
}

Vector3 DynamicSkyWindSettings::sample_wind(Vector2 p_base_wind, double p_gustiness, Vector3 p_position, double p_phase,
		Node3D *p_rig, double p_direction_elapsed_seconds) {
	return SkyWindNative::sample_wind(Ref<Resource>(this), p_base_wind, p_gustiness, p_position, p_phase, p_rig, p_direction_elapsed_seconds);
}

Vector4 DynamicSkyWindSettings::sample_wind_and_gust(Vector2 p_base_wind, double p_gustiness, Vector3 p_position, double p_phase,
		Node3D *p_rig, double p_direction_elapsed_seconds) {
	return SkyWindNative::sample_wind_and_gust(Ref<Resource>(this), p_base_wind, p_gustiness, p_position, p_phase, p_rig, p_direction_elapsed_seconds);
}

void DynamicSkyWindSettings::set_direction_source(DirectionSource p_value) {
	direction_source = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyWindSettings::set_direction_degrees(double p_value) {
	direction_degrees = Math::fposmod(p_value, 360.0);
	emit_changed();
}

void DynamicSkyWindSettings::set_direction_node(const NodePath &p_value) {
	direction_node = p_value;
	emit_changed();
}

void DynamicSkyWindSettings::set_enable_direction_variation(bool p_value) {
	enable_direction_variation = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyWindSettings::set_maximum_direction_variation(double p_value) {
	maximum_direction_variation = Math::clamp(p_value, 0.0, 180.0);
	emit_changed();
}

void DynamicSkyWindSettings::set_direction_variation_speed(double p_value) {
	direction_variation_speed = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyWindSettings::set_gusts_enabled(bool p_value) {
	gusts_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyWindSettings::set_gust_period_seconds(double p_value) {
	gust_period_seconds = Math::max(p_value, 0.1);
	emit_changed();
}

void DynamicSkyWindSettings::set_gust_intensity(double p_value) {
	gust_intensity = Math::clamp(p_value, 0.0, 0.95);
	emit_changed();
}

void DynamicSkyWindSettings::set_lateral_variation(double p_value) {
	lateral_variation = Math::clamp(p_value, 0.0, 0.75);
	emit_changed();
}

void DynamicSkyWindSettings::set_gust_wavelength_meters(double p_value) {
	gust_wavelength_meters = Math::max(p_value, 4.0);
	emit_changed();
}

void DynamicSkyWindSettings::set_gust_seed(int64_t p_value) {
	gust_seed = p_value;
	emit_changed();
}

void DynamicSkyWindSettings::set_directional_source_enabled(bool p_value) {
	directional_source_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyWindSettings::set_directional_source_speed_scale(double p_value) {
	directional_source_speed_scale = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyWindSettings::set_directional_source_update_period(double p_value) {
	directional_source_update_period = Math::max(p_value, 0.0);
	emit_changed();
}

void DynamicSkyWindShakeSettings::_bind_methods() {
	ADD_GROUP("Motion", "");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, start_wind_speed, PROPERTY_HINT_RANGE, "0.0,50.0,0.1,suffix:m/s");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, full_wind_speed, PROPERTY_HINT_RANGE, "0.1,70.0,0.1,suffix:m/s");
	BIND_SETTING(DynamicSkyWindShakeSettings, VECTOR2, maximum_offset_meters, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, frequency_hz, PROPERTY_HINT_RANGE, "0.2,12.0,0.1,suffix:Hz");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, response_rate, PROPERTY_HINT_RANGE, "0.5,25.0,0.1");
	ADD_GROUP("Shelter", "");
	BIND_SETTING(DynamicSkyWindShakeSettings, INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, upwind_probe_distance, PROPERTY_HINT_RANGE, "0.5,30.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, roof_probe_distance, PROPERTY_HINT_RANGE, "0.5,25.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyWindShakeSettings, FLOAT, shelter_sample_interval, PROPERTY_HINT_RANGE, "0.05,1.0,0.01,suffix:s");
}

void DynamicSkyWindShakeSettings::set_start_wind_speed(double p_value) {
	if (start_wind_speed == p_value) {
		return;
	}
	start_wind_speed = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_full_wind_speed(double p_value) {
	if (full_wind_speed == p_value) {
		return;
	}
	full_wind_speed = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_maximum_offset_meters(const Vector2 &p_value) {
	if (maximum_offset_meters == p_value) {
		return;
	}
	maximum_offset_meters = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_frequency_hz(double p_value) {
	if (frequency_hz == p_value) {
		return;
	}
	frequency_hz = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_response_rate(double p_value) {
	if (response_rate == p_value) {
		return;
	}
	response_rate = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_shelter_mask(int64_t p_value) {
	if (shelter_mask == p_value) {
		return;
	}
	shelter_mask = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_upwind_probe_distance(double p_value) {
	if (upwind_probe_distance == p_value) {
		return;
	}
	upwind_probe_distance = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_roof_probe_distance(double p_value) {
	if (roof_probe_distance == p_value) {
		return;
	}
	roof_probe_distance = p_value;
	emit_changed();
}

void DynamicSkyWindShakeSettings::set_shelter_sample_interval(double p_value) {
	if (shelter_sample_interval == p_value) {
		return;
	}
	shelter_sample_interval = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::_bind_methods() {
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Droplets", "");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, droplets_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, maximum_wetness, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, wetting_seconds, PROPERTY_HINT_RANGE, "0.1,120.0,0.1,suffix:s");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, drying_seconds, PROPERTY_HINT_RANGE, "0.1,300.0,0.1,suffix:s");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, droplet_scale, PROPERTY_HINT_RANGE, "0.25,3.0,0.05");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, droplet_refraction_pixels, PROPERTY_HINT_RANGE, "0.0,30.0,0.1");
	ADD_GROUP("Frost", "");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, frost_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_from_snow, PROPERTY_HINT_RANGE, "0.0,2.0,0.01,or_greater");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_manual, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_intensity, PROPERTY_HINT_RANGE, "0.0,2.0,0.01,or_greater");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_interior_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, freezing_seconds, PROPERTY_HINT_RANGE, "0.1,600.0,0.1,suffix:s");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, thawing_seconds, PROPERTY_HINT_RANGE, "0.1,600.0,0.1,suffix:s");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.005");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_scale, PROPERTY_HINT_RANGE, "0.25,12.0,0.05");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_refraction_pixels, PROPERTY_HINT_RANGE, "0.0,40.0,0.1");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_distortion_alpha, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, COLOR, frost_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_falloff_shape, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_falloff_exponent, PROPERTY_HINT_RANGE, "0.1,8.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_center_mask, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_edge_mask, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_scatter, PROPERTY_HINT_RANGE, "0.0,4.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, frost_sharpness, PROPERTY_HINT_RANGE, "1.0,24.0,0.1");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, frost_randomize_offset, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, OBJECT, frost_texture, PROPERTY_HINT_RESOURCE_TYPE, "Texture2D");
	ADD_GROUP("Heat", "");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, heat_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, heat_start_temperature, PROPERTY_HINT_RANGE, String::utf8("0.0,70.0,0.1,suffix:°C"));
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, heat_full_temperature, PROPERTY_HINT_RANGE, String::utf8("1.0,90.0,0.1,suffix:°C"));
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, heat_refraction_pixels, PROPERTY_HINT_RANGE, "0.0,12.0,0.1");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, heat_horizon_width, PROPERTY_HINT_RANGE, "0.04,0.5,0.01");
	ADD_GROUP("Shelter", "");
	BIND_SETTING(DynamicSkyScreenSettings, INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, roof_probe_height, PROPERTY_HINT_RANGE, "0.0,40.0,0.1,suffix:m");
	ADD_GROUP("Sun Shafts", "sun_shafts_");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, sun_shafts_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, sun_shafts_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, sun_shafts_max_brightness, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, sun_shafts_threshold, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, COLOR, sun_shafts_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	ADD_GROUP("Moon Shafts", "moon_shafts_");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, moon_shafts_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, moon_shafts_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, moon_shafts_max_brightness, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, moon_shafts_threshold, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, COLOR, moon_shafts_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	ADD_GROUP("Sun Lens Flare", "lens_flare_");
	BIND_SETTING(DynamicSkyScreenSettings, BOOL, lens_flare_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyScreenSettings, INT, lens_flare_style, PROPERTY_HINT_ENUM, "Chromatic,Anamorphic,Prime");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, lens_flare_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, lens_flare_threshold, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, FLOAT, lens_flare_scale, PROPERTY_HINT_RANGE, "0.25,3.0,0.01");
	BIND_SETTING(DynamicSkyScreenSettings, COLOR, lens_flare_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
}

DynamicSkyScreenSettings::DynamicSkyScreenSettings() {
	const String path = "res://addons/dynamic_sky/weather/screen/frost_crystals.png";
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (loader && loader->exists(path, "Texture2D")) {
		frost_texture = loader->load(path, "Texture2D");
	}
}

void DynamicSkyScreenSettings::_validate_property(PropertyInfo &p_property) const {
	const String field = p_property.name;
	if (!frost_enabled && field != "frost_enabled" &&
			(field.begins_with("frost_") || field == "freezing_seconds" || field == "thawing_seconds")) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
	if ((!sun_shafts_enabled && field.begins_with("sun_shafts_") && field != "sun_shafts_enabled") ||
			(!moon_shafts_enabled && field.begins_with("moon_shafts_") && field != "moon_shafts_enabled") ||
			(!lens_flare_enabled && field.begins_with("lens_flare_") && field != "lens_flare_enabled")) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyScreenSettings::set_enabled(bool p_value) {
	if (enabled == p_value) {
		return;
	}
	enabled = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_droplets_enabled(bool p_value) {
	if (droplets_enabled == p_value) {
		return;
	}
	droplets_enabled = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_maximum_wetness(double p_value) {
	if (maximum_wetness == p_value) {
		return;
	}
	maximum_wetness = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_wetting_seconds(double p_value) {
	if (wetting_seconds == p_value) {
		return;
	}
	wetting_seconds = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_drying_seconds(double p_value) {
	if (drying_seconds == p_value) {
		return;
	}
	drying_seconds = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_droplet_scale(double p_value) {
	if (droplet_scale == p_value) {
		return;
	}
	droplet_scale = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_droplet_refraction_pixels(double p_value) {
	if (droplet_refraction_pixels == p_value) {
		return;
	}
	droplet_refraction_pixels = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_enabled(bool p_value) {
	if (frost_enabled == p_value) {
		return;
	}
	frost_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_from_snow(double p_value) {
	frost_from_snow = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_manual(double p_value) {
	frost_manual = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_intensity(double p_value) {
	frost_intensity = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_interior_multiplier(double p_value) {
	frost_interior_multiplier = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_freezing_seconds(double p_value) {
	if (freezing_seconds == p_value) {
		return;
	}
	freezing_seconds = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_thawing_seconds(double p_value) {
	if (thawing_seconds == p_value) {
		return;
	}
	thawing_seconds = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_opacity(double p_value) {
	if (frost_opacity == p_value) {
		return;
	}
	frost_opacity = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_scale(double p_value) {
	if (frost_scale == p_value) {
		return;
	}
	frost_scale = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_refraction_pixels(double p_value) {
	if (frost_refraction_pixels == p_value) {
		return;
	}
	frost_refraction_pixels = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_distortion_alpha(double p_value) {
	frost_distortion_alpha = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_tint(const Color &p_value) {
	if (frost_tint == p_value) {
		return;
	}
	frost_tint = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_falloff_shape(double p_value) {
	frost_falloff_shape = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_falloff_exponent(double p_value) {
	frost_falloff_exponent = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_center_mask(double p_value) {
	frost_center_mask = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_edge_mask(double p_value) {
	frost_edge_mask = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_scatter(double p_value) {
	frost_scatter = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_sharpness(double p_value) {
	frost_sharpness = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_randomize_offset(bool p_value) {
	frost_randomize_offset = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_frost_texture(const Ref<Texture2D> &p_value) {
	if (frost_texture == p_value) {
		return;
	}
	frost_texture = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_heat_enabled(bool p_value) {
	if (heat_enabled == p_value) {
		return;
	}
	heat_enabled = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_heat_start_temperature(double p_value) {
	if (heat_start_temperature == p_value) {
		return;
	}
	heat_start_temperature = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_heat_full_temperature(double p_value) {
	if (heat_full_temperature == p_value) {
		return;
	}
	heat_full_temperature = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_heat_refraction_pixels(double p_value) {
	if (heat_refraction_pixels == p_value) {
		return;
	}
	heat_refraction_pixels = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_heat_horizon_width(double p_value) {
	if (heat_horizon_width == p_value) {
		return;
	}
	heat_horizon_width = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_sun_shafts_enabled(bool p_value) {
	if (sun_shafts_enabled == p_value) {
		return;
	}
	sun_shafts_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyScreenSettings::set_sun_shafts_strength(double p_value) {
	sun_shafts_strength = Math::clamp(p_value, 0.0, 2.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_sun_shafts_max_brightness(double p_value) {
	sun_shafts_max_brightness = Math::clamp(p_value, 0.0, 2.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_sun_shafts_threshold(double p_value) {
	sun_shafts_threshold = Math::clamp(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_sun_shafts_tint(const Color &p_value) {
	sun_shafts_tint = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_moon_shafts_enabled(bool p_value) {
	if (moon_shafts_enabled == p_value) {
		return;
	}
	moon_shafts_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyScreenSettings::set_moon_shafts_strength(double p_value) {
	moon_shafts_strength = Math::clamp(p_value, 0.0, 2.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_moon_shafts_max_brightness(double p_value) {
	moon_shafts_max_brightness = Math::clamp(p_value, 0.0, 2.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_moon_shafts_threshold(double p_value) {
	moon_shafts_threshold = Math::clamp(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_moon_shafts_tint(const Color &p_value) {
	moon_shafts_tint = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_lens_flare_enabled(bool p_value) {
	if (lens_flare_enabled == p_value) {
		return;
	}
	lens_flare_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyScreenSettings::set_lens_flare_style(int64_t p_value) {
	lens_flare_style = Math::clamp(p_value, int64_t(0), int64_t(2));
	emit_changed();
}

void DynamicSkyScreenSettings::set_lens_flare_strength(double p_value) {
	lens_flare_strength = Math::clamp(p_value, 0.0, 2.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_lens_flare_threshold(double p_value) {
	lens_flare_threshold = Math::clamp(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_lens_flare_scale(double p_value) {
	lens_flare_scale = Math::clamp(p_value, 0.25, 3.0);
	emit_changed();
}

void DynamicSkyScreenSettings::set_lens_flare_tint(const Color &p_value) {
	lens_flare_tint = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_shelter_mask(int64_t p_value) {
	if (shelter_mask == p_value) {
		return;
	}
	shelter_mask = p_value;
	emit_changed();
}

void DynamicSkyScreenSettings::set_roof_probe_height(double p_value) {
	if (roof_probe_height == p_value) {
		return;
	}
	roof_probe_height = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::_bind_methods() {
	BIND_SETTING(DynamicSkyWindDebrisSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Emission", "");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, start_wind_speed, PROPERTY_HINT_RANGE, "0.0,40.0,0.1,suffix:m/s");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, full_wind_speed, PROPERTY_HINT_RANGE, "1.0,60.0,0.1,suffix:m/s");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, emission_scale, PROPERTY_HINT_RANGE, String::utf8("0.0,3.0,0.01,suffix:×"));
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, wind_velocity_scale, PROPERTY_HINT_RANGE, String::utf8("0.0,2.0,0.01,suffix:×"));
	ADD_GROUP("Appearance", "");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, fragment_scale, PROPERTY_HINT_RANGE, String::utf8("0.1,3.0,0.01,suffix:×"));
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, fragment_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyWindDebrisSettings, OBJECT, leaf_mesh_override, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_SETTING(DynamicSkyWindDebrisSettings, OBJECT, needle_mesh_override, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_SETTING(DynamicSkyWindDebrisSettings, OBJECT, twig_mesh_override, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	ADD_GROUP("Collision", "");
	BIND_SETTING(DynamicSkyWindDebrisSettings, BOOL, surface_collision_enabled, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Shelter", "");
	BIND_SETTING(DynamicSkyWindDebrisSettings, INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, roof_probe_distance, PROPERTY_HINT_RANGE, "0.5,25.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, upwind_probe_distance, PROPERTY_HINT_RANGE, "0.5,25.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyWindDebrisSettings, FLOAT, shelter_sample_interval, PROPERTY_HINT_RANGE, "0.05,1.0,0.01,suffix:s");
}

void DynamicSkyWindDebrisSettings::set_enabled(bool p_value) {
	if (enabled == p_value) {
		return;
	}
	enabled = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_start_wind_speed(double p_value) {
	if (start_wind_speed == p_value) {
		return;
	}
	start_wind_speed = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_full_wind_speed(double p_value) {
	if (full_wind_speed == p_value) {
		return;
	}
	full_wind_speed = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_emission_scale(double p_value) {
	const double value = Math::clamp(p_value, 0.0, 3.0);
	if (emission_scale == value) {
		return;
	}
	emission_scale = value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_wind_velocity_scale(double p_value) {
	if (wind_velocity_scale == p_value) {
		return;
	}
	wind_velocity_scale = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_fragment_scale(double p_value) {
	if (fragment_scale == p_value) {
		return;
	}
	fragment_scale = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_fragment_opacity(double p_value) {
	if (fragment_opacity == p_value) {
		return;
	}
	fragment_opacity = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_leaf_mesh_override(const Ref<Mesh> &p_value) {
	if (leaf_mesh_override == p_value) {
		return;
	}
	leaf_mesh_override = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_needle_mesh_override(const Ref<Mesh> &p_value) {
	if (needle_mesh_override == p_value) {
		return;
	}
	needle_mesh_override = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_twig_mesh_override(const Ref<Mesh> &p_value) {
	if (twig_mesh_override == p_value) {
		return;
	}
	twig_mesh_override = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_surface_collision_enabled(bool p_value) {
	if (surface_collision_enabled == p_value) {
		return;
	}
	surface_collision_enabled = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_shelter_mask(int64_t p_value) {
	if (shelter_mask == p_value) {
		return;
	}
	shelter_mask = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_roof_probe_distance(double p_value) {
	if (roof_probe_distance == p_value) {
		return;
	}
	roof_probe_distance = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_upwind_probe_distance(double p_value) {
	if (upwind_probe_distance == p_value) {
		return;
	}
	upwind_probe_distance = p_value;
	emit_changed();
}

void DynamicSkyWindDebrisSettings::set_shelter_sample_interval(double p_value) {
	if (shelter_sample_interval == p_value) {
		return;
	}
	shelter_sample_interval = p_value;
	emit_changed();
}

void register_weather_effect_settings_types() {
	ClassDB::register_class<DynamicSkyWindSettings>();
	ClassDB::register_class<DynamicSkyWindShakeSettings>();
	ClassDB::register_class<DynamicSkyScreenSettings>();
	ClassDB::register_class<DynamicSkyWindDebrisSettings>();
}

#undef BIND_SETTING

} // namespace dynamic_sky
