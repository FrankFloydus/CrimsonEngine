#include "weather_channels.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

namespace {

constexpr const char *FRACTION_RANGE = "0.0,1.0,0.01";
constexpr const char *FLASH_RATE_RANGE = "0.0,12.0,0.1";

} // namespace

#define BIND_CHANNEL_PROPERTY(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyWeatherClouds::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherClouds, FLOAT, cloud_coverage, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherClouds, FLOAT, daylight_cloud_transport, PROPERTY_HINT_RANGE, FRACTION_RANGE);
}

void DynamicSkyWeatherClouds::set_cloud_coverage(double p_value) {
	cloud_coverage = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherClouds::set_daylight_cloud_transport(double p_value) {
	daylight_cloud_transport = Math::is_finite(p_value) ? CLAMP(p_value, 0.0, 1.0) : 0.0;
	emit_changed();
}

void DynamicSkyWeatherFog::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherFog, FLOAT, fog_density, PROPERTY_HINT_RANGE, "0.0,0.1,0.0001,or_greater");
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherFog, FLOAT, fog_height_falloff, PROPERTY_HINT_RANGE, String::utf8("0.0,0.1,0.000001,or_greater,suffix:m⁻¹"));
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherFog, FLOAT, fog_start_distance, PROPERTY_HINT_RANGE, "0.0,4000.0,0.01,or_greater,suffix:m");
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherFog, FLOAT, fog_amount, PROPERTY_HINT_RANGE, FRACTION_RANGE);
}

void DynamicSkyWeatherFog::set_fog_density(double p_value) {
	fog_density = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyWeatherFog::set_fog_height_falloff(double p_value) {
	fog_height_falloff = Math::is_finite(p_value) ? MAX(p_value, 0.0) : 0.0;
	emit_changed();
}

void DynamicSkyWeatherFog::set_fog_start_distance(double p_value) {
	fog_start_distance = Math::is_finite(p_value) ? MAX(p_value, 0.0) : 0.0;
	emit_changed();
}

void DynamicSkyWeatherFog::set_fog_amount(double p_value) {
	fog_amount = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherRain::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherRain, FLOAT, rain, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	ADD_GROUP("Surface Interaction", "rain_");
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherRain, FLOAT, rain_dust_wash, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
}

void DynamicSkyWeatherRain::set_rain(double p_value) {
	rain = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherRain::set_rain_dust_wash(double p_value) {
	rain_dust_wash = Math::is_finite(p_value) ? CLAMP(p_value, 0.0, 2.0) : 1.0;
	emit_changed();
}

void DynamicSkyWeatherSnow::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherSnow, FLOAT, snow, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherSnow, FLOAT, snow_coverage_limit, PROPERTY_HINT_RANGE, FRACTION_RANGE);
}

void DynamicSkyWeatherSnow::set_snow(double p_value) {
	snow = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherSnow::set_snow_coverage_limit(double p_value) {
	snow_coverage_limit = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherDust::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherDust, FLOAT, dust, PROPERTY_HINT_RANGE, FRACTION_RANGE);
}

void DynamicSkyWeatherDust::set_dust(double p_value) {
	dust = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherWind::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherWind, VECTOR2, wind, PROPERTY_HINT_NONE, "");
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherWind, FLOAT, gustiness, PROPERTY_HINT_RANGE, FRACTION_RANGE);
}

void DynamicSkyWeatherWind::set_wind(const Vector2 &p_value) {
	wind = p_value;
	emit_changed();
}

void DynamicSkyWeatherWind::set_gustiness(double p_value) {
	gustiness = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyWeatherLightning::_bind_methods() {
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherLightning, FLOAT, lightning_rate, PROPERTY_HINT_RANGE, FLASH_RATE_RANGE);
	BIND_CHANNEL_PROPERTY(DynamicSkyWeatherLightning, FLOAT, sheet_lightning_rate, PROPERTY_HINT_RANGE, FLASH_RATE_RANGE);
}

void DynamicSkyWeatherLightning::set_lightning_rate(double p_value) {
	lightning_rate = CLAMP(p_value, 0.0, 12.0);
	emit_changed();
}

void DynamicSkyWeatherLightning::set_sheet_lightning_rate(double p_value) {
	sheet_lightning_rate = CLAMP(p_value, 0.0, 12.0);
	emit_changed();
}

#undef BIND_CHANNEL_PROPERTY

void register_weather_channel_types() {
	ClassDB::register_class<DynamicSkyWeatherClouds>();
	ClassDB::register_class<DynamicSkyWeatherFog>();
	ClassDB::register_class<DynamicSkyWeatherRain>();
	ClassDB::register_class<DynamicSkyWeatherSnow>();
	ClassDB::register_class<DynamicSkyWeatherDust>();
	ClassDB::register_class<DynamicSkyWeatherWind>();
	ClassDB::register_class<DynamicSkyWeatherLightning>();
}

} // namespace dynamic_sky
