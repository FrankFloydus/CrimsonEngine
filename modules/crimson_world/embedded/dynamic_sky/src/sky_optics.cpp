#include "rendering_helpers.hpp"
#include "cloud_settings.hpp"
#include "rainbow_settings.hpp"
#include "celestial_resources.hpp"

#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

namespace {

double overcast_weight(double p_coverage) {
	return Math::smoothstep(0.55, 1.0, p_coverage);
}

double night_brightness(const Ref<Resource> &p_settings, double p_coverage) {
	return Math::max(0.0, double(p_settings->get("night_brightness")) +
			double(p_settings->get("extra_cloudy_night_brightness")) * overcast_weight(p_coverage));
}

Color adjust_saturation(const Color &p_color, double p_amount) {
	const double luma = p_color.get_luminance();
	const Color saturated = Color(luma, luma, luma, p_color.a).lerp(p_color, p_amount);
	return Color(Math::max(0.0f, saturated.r), Math::max(0.0f, saturated.g), Math::max(0.0f, saturated.b), p_color.a);
}

} // namespace

void DynamicSkyLookSettings::_bind_methods() {
#define BIND_SKY_LOOK(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyLookSettings::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyLookSettings::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

	constexpr const char *BRIGHTNESS_RANGE = "0,4,0.01,or_greater";
	constexpr const char *FRACTION_RANGE = "0,1,0.01";
	ADD_GROUP("Sky", "");
	BIND_SKY_LOOK(FLOAT, sky_intensity, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, sky_contrast, PROPERTY_HINT_RANGE, "0.25,3,0.01");
	BIND_SKY_LOOK(FLOAT, saturation, PROPERTY_HINT_RANGE, "0,2,0.01");
	ADD_GROUP("Skylight", "");
	BIND_SKY_LOOK(FLOAT, skylight_energy, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(BOOL, override_lower_hemisphere, PROPERTY_HINT_NONE, "");
	BIND_SKY_LOOK(COLOR, lower_hemisphere_color, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	ADD_GROUP("Night", "");
	BIND_SKY_LOOK(FLOAT, night_brightness, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, night_lighting_scale, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, extra_cloudy_night_brightness, PROPERTY_HINT_RANGE, "-1,4,0.01");
	BIND_SKY_LOOK(COLOR, night_sky_horizon, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SKY_LOOK(COLOR, night_sky_zenith, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SKY_LOOK(FLOAT, night_sky_glow, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, night_sky_glow_lighting, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	ADD_GROUP("Fog", "");
	BIND_SKY_LOOK(FLOAT, fog_brightness, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, overcast_fog_brightness_day, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, overcast_fog_brightness_night, PROPERTY_HINT_RANGE, BRIGHTNESS_RANGE);
	BIND_SKY_LOOK(FLOAT, fog_desaturation, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	BIND_SKY_LOOK(FLOAT, overcast_fog_desaturation, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	BIND_SKY_LOOK(OBJECT, ambient_fog_tint_by_hour, PROPERTY_HINT_RESOURCE_TYPE, "Gradient");

	ClassDB::bind_method(D_METHOD("get_shader_parameters", "cloud_coverage"), &DynamicSkyLookSettings::get_shader_parameters);
	ClassDB::bind_method(D_METHOD("get_lighting_brightness", "sun_elevation", "cloud_coverage"), &DynamicSkyLookSettings::get_lighting_brightness);
	ClassDB::bind_method(D_METHOD("get_lighting_color", "color"), &DynamicSkyLookSettings::get_lighting_color);
	ClassDB::bind_method(D_METHOD("adjust_fog_color", "color", "time_of_day", "sun_elevation", "cloud_coverage", "fog_amount"),
			&DynamicSkyLookSettings::adjust_fog_color, DEFVAL(0.0));

#undef BIND_SKY_LOOK
}

void DynamicSkyLookSettings::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == StringName("lower_hemisphere_color") && !override_lower_hemisphere) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

#define DEFINE_SKY_LOOK_SETTER(m_name, m_value) \
	void DynamicSkyLookSettings::set_##m_name(double p_value) { \
		m_name = m_value; \
		emit_changed(); \
	}

DEFINE_SKY_LOOK_SETTER(sky_intensity, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(sky_contrast, CLAMP(p_value, 0.25, 3.0))
DEFINE_SKY_LOOK_SETTER(saturation, CLAMP(p_value, 0.0, 2.0))
DEFINE_SKY_LOOK_SETTER(skylight_energy, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(night_brightness, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(night_lighting_scale, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(extra_cloudy_night_brightness, CLAMP(p_value, -1.0, 4.0))
DEFINE_SKY_LOOK_SETTER(night_sky_glow, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(night_sky_glow_lighting, CLAMP(p_value, 0.0, 1.0))
DEFINE_SKY_LOOK_SETTER(fog_brightness, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(overcast_fog_brightness_day, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(overcast_fog_brightness_night, MAX(p_value, 0.0))
DEFINE_SKY_LOOK_SETTER(fog_desaturation, CLAMP(p_value, 0.0, 1.0))
DEFINE_SKY_LOOK_SETTER(overcast_fog_desaturation, CLAMP(p_value, 0.0, 1.0))

#undef DEFINE_SKY_LOOK_SETTER

void DynamicSkyLookSettings::set_override_lower_hemisphere(bool p_value) {
	override_lower_hemisphere = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyLookSettings::set_lower_hemisphere_color(const Color &p_value) {
	lower_hemisphere_color = p_value;
	emit_changed();
}

void DynamicSkyLookSettings::set_night_sky_horizon(const Color &p_value) {
	night_sky_horizon = p_value;
	emit_changed();
}

void DynamicSkyLookSettings::set_night_sky_zenith(const Color &p_value) {
	night_sky_zenith = p_value;
	emit_changed();
}

void DynamicSkyLookSettings::set_ambient_fog_tint_by_hour(const Ref<Gradient> &p_value) {
	if (ambient_fog_tint_by_hour == p_value) {
		return;
	}
	const Callable on_change(this, "emit_changed");
	if (ambient_fog_tint_by_hour.is_valid()) {
		ambient_fog_tint_by_hour->disconnect("changed", on_change);
	}
	ambient_fog_tint_by_hour = p_value;
	if (ambient_fog_tint_by_hour.is_valid()) {
		ambient_fog_tint_by_hour->connect("changed", on_change);
	}
	emit_changed();
}

SkyParameters DynamicSkyLookSettings::get_shader_parameters(double p_coverage) {
	return SkyLookNative::get_shader_parameters(Ref<Resource>(this), p_coverage);
}

double DynamicSkyLookSettings::get_lighting_brightness(double p_elevation, double p_coverage) {
	return SkyLookNative::get_lighting_brightness(Ref<Resource>(this), p_elevation, p_coverage);
}

Color DynamicSkyLookSettings::get_lighting_color(const Color &p_color) {
	return SkyLookNative::get_lighting_color(Ref<Resource>(this), p_color);
}

Color DynamicSkyLookSettings::adjust_fog_color(const Color &p_color, double p_hour, double p_elevation, double p_coverage, double p_fog) {
	return SkyLookNative::adjust_fog_color(Ref<Resource>(this), p_color, p_hour, p_elevation, p_coverage, p_fog);
}

void SkyLookNative::_bind_methods() {
	ClassDB::bind_static_method("SkyLookNative", D_METHOD("get_shader_parameters", "settings", "cloud_coverage"), &SkyLookNative::get_shader_parameters);
	ClassDB::bind_static_method("SkyLookNative", D_METHOD("get_lighting_brightness", "settings", "sun_elevation", "cloud_coverage"), &SkyLookNative::get_lighting_brightness);
	ClassDB::bind_static_method("SkyLookNative", D_METHOD("get_lighting_color", "settings", "color"), &SkyLookNative::get_lighting_color);
	ClassDB::bind_static_method("SkyLookNative", D_METHOD("adjust_fog_color", "settings", "color", "time_of_day", "sun_elevation", "cloud_coverage", "fog_amount"), &SkyLookNative::adjust_fog_color);
}

SkyParameters SkyLookNative::get_shader_parameters(const Ref<Resource> &p_settings, double p_coverage) {
	Color lower = p_settings->get("lower_hemisphere_color");
	lower.a = bool(p_settings->get("override_lower_hemisphere")) ? 1.0 : 0.0;
	SkyParameters result;
	result[StringName("sky_look_intensity")] = p_settings->get("sky_intensity");
	result[StringName("sky_look_contrast")] = p_settings->get("sky_contrast");
	result[StringName("sky_look_saturation")] = p_settings->get("saturation");
	result[StringName("sky_look_night_brightness")] = night_brightness(p_settings, p_coverage);
	result[StringName("sky_look_night_lighting_scale")] = p_settings->get("night_lighting_scale");
	result[StringName("sky_look_night_horizon")] = p_settings->get("night_sky_horizon");
	result[StringName("sky_look_night_zenith")] = p_settings->get("night_sky_zenith");
	result[StringName("sky_look_night_glow")] = p_settings->get("night_sky_glow");
	result[StringName("sky_look_night_glow_lighting")] = p_settings->get("night_sky_glow_lighting");
	result[StringName("sky_look_skylight_energy")] = p_settings->get("skylight_energy");
	result[StringName("sky_look_lower_hemisphere")] = lower;
	return result;
}

double SkyLookNative::get_lighting_brightness(const Ref<Resource> &p_settings, double p_elevation, double p_coverage) {
	const double night = 1.0 - Math::smoothstep(-0.18, 0.12, p_elevation);
	return Math::lerp(1.0, night_brightness(p_settings, p_coverage) * double(p_settings->get("night_lighting_scale")), night);
}

Color SkyLookNative::get_lighting_color(const Ref<Resource> &p_settings, const Color &p_color) {
	const double saturation = p_settings->get("saturation");
	return saturation == 1.0 ? p_color : adjust_saturation(p_color.srgb_to_linear(), saturation).linear_to_srgb();
}

Color SkyLookNative::adjust_fog_color(const Ref<Resource> &p_settings, const Color &p_color, double p_hour,
		double p_elevation, double p_coverage, double p_fog) {
	const double overcast = overcast_weight(p_coverage);
	const double daylight = Math::smoothstep(-0.15, 0.27, p_elevation);
	const double overcast_brightness = Math::lerp(double(p_settings->get("overcast_fog_brightness_night")),
			double(p_settings->get("overcast_fog_brightness_day")), daylight);
	const double brightness = double(p_settings->get("fog_brightness")) * Math::lerp(1.0, overcast_brightness, overcast);
	const double fog_saturation = (1.0 - double(p_settings->get("fog_desaturation")) * Math::clamp(p_fog, 0.0, 1.0)) *
			(1.0 - double(p_settings->get("overcast_fog_desaturation")) * overcast);
	const Ref<Gradient> tint = p_settings->get("ambient_fog_tint_by_hour");
	if (brightness == 1.0 && fog_saturation == 1.0 && tint.is_null()) {
		return p_color;
	}
	Color linear = p_color.srgb_to_linear();
	if (tint.is_valid()) {
		linear *= tint->sample(Math::fposmod(p_hour, 24.0) / 24.0).srgb_to_linear();
	}
	linear = adjust_saturation(linear, fog_saturation) * brightness;
	linear.a = p_color.a;
	return linear.linear_to_srgb();
}

void SkyRainbowNative::_bind_methods() {
	ClassDB::bind_static_method("SkyRainbowNative", D_METHOD("weather_target", "settings", "rain", "fog_amount"), &SkyRainbowNative::weather_target);
	ClassDB::bind_static_method("SkyRainbowNative", D_METHOD("advance_strength", "settings", "current", "target", "delta"), &SkyRainbowNative::advance_strength);
	ClassDB::bind_static_method("SkyRainbowNative", D_METHOD("cloud_transmission", "cloud_coverage", "volumetric"), &SkyRainbowNative::cloud_transmission);
	ClassDB::bind_static_method("SkyRainbowNative", D_METHOD("apply_to", "settings", "material", "moisture", "sun_intensity_ratio",
		"cloud_visibility", "above_clouds", "underwater", "space_mode"), &SkyRainbowNative::apply_to);
}

double SkyRainbowNative::weather_target(const Ref<Resource> &p_settings, double p_rain, double p_fog) {
	if (!bool(p_settings->get("enabled"))) {
		return 0.0;
	}
	const double rain = Math::clamp((p_rain - 0.004) / 0.396, 0.0, 1.0) * double(p_settings->get("strength_from_rain"));
	const double fog = Math::clamp((p_fog - 0.3) / 0.4, 0.0, 1.0) * double(p_settings->get("strength_from_fog"));
	return Math::max(double(p_settings->get("strength_in_any_weather")), rain + fog);
}

double SkyRainbowNative::advance_strength(const Ref<Resource> &p_settings, double p_current, double p_target, double p_delta) {
	if (!bool(p_settings->get("enabled"))) {
		return 0.0;
	}
	double speed = 1.0;
	if (p_target < p_current) {
		const double persistence = p_settings->get("persistence_seconds");
		if (persistence <= 0.0) {
			return Math::max(0.0, p_target);
		}
		speed = 1.0 / persistence;
	}
	return Math::move_toward(p_current, Math::max(p_target, 0.0), Math::max(p_delta, 0.0) * speed);
}

double SkyRainbowNative::cloud_transmission(double p_coverage, bool p_volumetric) {
	double density = Math::clamp(p_coverage, 0.0, 1.0) * 3.0;
	if (p_volumetric) {
		const double clear_bias = Math::lerp(0.2, 0.0, Math::clamp(density / 0.2, 0.0, 1.0));
		density = Math::clamp((density - clear_bias) * 1.15, -0.2, 3.0);
	}
	return 1.0 - Math::clamp((density - 1.4) * 2.0, 0.0, 1.0);
}

void SkyRainbowNative::apply_to(const Ref<Resource> &p_settings, const Ref<ShaderMaterial> &p_material, double p_moisture,
		double p_sun_ratio, double p_cloud_visibility, double p_above_clouds, double p_underwater, bool p_space) {
	if (p_material.is_null()) {
		return;
	}
	const double exposure = (1.0 - Math::clamp(p_above_clouds, 0.0, 1.0) * double(p_settings->get("mask_above_clouds"))) *
			(1.0 - Math::clamp(p_underwater, 0.0, 1.0) * double(p_settings->get("mask_below_water")));
	// Authored clear-noon Sun energy 5 and rainbow divisor 20 give the 0.25 factor.
	const double strength = Math::max(p_moisture, 0.0) * double(p_settings->get("max_strength")) * Math::max(p_sun_ratio, 0.0) * 0.25;
	p_material->set_shader_parameter("rainbow_enabled", bool(p_settings->get("enabled")) && !p_space);
	p_material->set_shader_parameter("rainbow_strength", strength);
	p_material->set_shader_parameter("rainbow_cloud_transmission", Math::clamp(p_cloud_visibility, 0.0, 1.0));
	p_material->set_shader_parameter("rainbow_exposure", exposure);
	p_material->set_shader_parameter("rainbow_primary_angle_degrees", p_settings->get("primary_angle_degrees"));
	p_material->set_shader_parameter("rainbow_primary_width_degrees", p_settings->get("primary_width_degrees"));
	p_material->set_shader_parameter("rainbow_secondary_strength", p_settings->get("secondary_strength"));
	p_material->set_shader_parameter("rainbow_secondary_angle_degrees", p_settings->get("secondary_angle_degrees"));
	p_material->set_shader_parameter("rainbow_secondary_width_degrees", p_settings->get("secondary_width_degrees"));
}

void register_rendering_helper_types() {
	ClassDB::register_class<DynamicSkyCloudShadowSettings>();
	ClassDB::register_class<DynamicSkyLookSettings>();
	ClassDB::register_class<DynamicSkyCelestialSettings>();
	ClassDB::register_class<DynamicSkyPlanet>();
	register_cloud_settings_types();
	ClassDB::register_class<SkyLookNative>();
	register_rainbow_settings_types();
	ClassDB::register_class<SkyCelestialSettingsNative>();
	ClassDB::register_class<SkyPlanetResolverNative>();
	ClassDB::register_class<SkyEditorMaterialNative>();
	ClassDB::register_class<DynamicSkyCloudShadows>();
}

} // namespace dynamic_sky
