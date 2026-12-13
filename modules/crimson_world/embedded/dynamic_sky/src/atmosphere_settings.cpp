#include "atmosphere_settings.hpp"

#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

#define BIND_ATMOSPHERE_SETTING(m_class, m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)

void DynamicSkyVolumetricFogSettings::_bind_methods() {
#define FOG(m_type, m_name, m_hint, m_text) BIND_ATMOSPHERE_SETTING(DynamicSkyVolumetricFogSettings, m_type, m_name, m_hint, m_text)
	FOG(BOOL, enabled, PROPERTY_HINT_NONE, "");
	FOG(FLOAT, distance, PROPERTY_HINT_RANGE, "1,512,1,or_greater,suffix:m");
	ADD_GROUP("Density", "");
	FOG(FLOAT, minimum_density, PROPERTY_HINT_RANGE, "0,0.2,0.0001,or_greater");
	FOG(FLOAT, weather_density_multiplier, PROPERTY_HINT_RANGE, "0,10,0.05,or_greater");
	FOG(FLOAT, rain_density, PROPERTY_HINT_RANGE, "0,0.2,0.0001,or_greater");
	FOG(FLOAT, snow_density, PROPERTY_HINT_RANGE, "0,0.2,0.0001,or_greater");
	FOG(FLOAT, dust_density, PROPERTY_HINT_RANGE, "0,0.2,0.0001,or_greater");
	ADD_GROUP("Light and Color", "");
	FOG(COLOR, day_albedo, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	FOG(COLOR, twilight_albedo, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	FOG(COLOR, night_albedo, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	FOG(FLOAT, anisotropy, PROPERTY_HINT_RANGE, "-0.9,0.9,0.01");
	FOG(FLOAT, sky_affect, PROPERTY_HINT_RANGE, "0,1,0.01");
	FOG(FLOAT, sun_scattering, PROPERTY_HINT_RANGE, "0,8,0.01,or_greater");
	FOG(FLOAT, moon_scattering, PROPERTY_HINT_RANGE, "0,8,0.01,or_greater");
	ADD_GROUP("World Noise", "");
	FOG(FLOAT, noise_strength, PROPERTY_HINT_RANGE, "0,1,0.01");
	FOG(FLOAT, noise_scale, PROPERTY_HINT_RANGE, "0.1,128,0.1,or_greater,suffix:m");
	FOG(FLOAT, noise_speed, PROPERTY_HINT_RANGE, "0,16,0.05,or_greater,suffix:m/s");
	FOG(FLOAT, noise_distance, PROPERTY_HINT_RANGE, "1,512,1,or_greater,suffix:m");
	FOG(INT, noise_octaves, PROPERTY_HINT_RANGE, "1,4,1");
	FOG(VECTOR3, noise_offset, PROPERTY_HINT_NONE, "");
#undef FOG
}

void DynamicSkyInteriorAdjustments::_bind_methods() {
#define INTERIOR(m_type, m_name, m_hint, m_text) BIND_ATMOSPHERE_SETTING(DynamicSkyInteriorAdjustments, m_type, m_name, m_hint, m_text)
	INTERIOR(BOOL, enabled, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Interior Detection", "");
	INTERIOR(INT, collision_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	INTERIOR(FLOAT, probe_distance, PROPERTY_HINT_RANGE, "1,128,1,or_greater,suffix:m");
	INTERIOR(FLOAT, probe_interval, PROPERTY_HINT_RANGE, "0.05,5,0.05,or_greater,suffix:s");
	INTERIOR(FLOAT, blend_seconds, PROPERTY_HINT_RANGE, "0,5,0.05,or_greater,suffix:s");
	ADD_GROUP("Fog and Exposure", "");
	INTERIOR(FLOAT, fog_start_offset, PROPERTY_HINT_RANGE, "0,256,1,or_greater,suffix:m");
	INTERIOR(FLOAT, fog_density_multiplier, PROPERTY_HINT_RANGE, "0,4,0.01,or_greater");
	INTERIOR(FLOAT, exposure_bias, PROPERTY_HINT_RANGE, "-12,12,0.05,suffix:EV");
	ADD_GROUP("Lighting", "");
	INTERIOR(FLOAT, ambient_multiplier, PROPERTY_HINT_RANGE, "0,4,0.01,or_greater");
	INTERIOR(FLOAT, sun_multiplier, PROPERTY_HINT_RANGE, "0,4,0.01,or_greater");
	INTERIOR(FLOAT, moon_multiplier, PROPERTY_HINT_RANGE, "0,4,0.01,or_greater");
	INTERIOR(FLOAT, sun_scattering_offset, PROPERTY_HINT_RANGE, "-8,8,0.01");
	INTERIOR(FLOAT, moon_scattering_offset, PROPERTY_HINT_RANGE, "-8,8,0.01");
#undef INTERIOR
}

#undef BIND_ATMOSPHERE_SETTING

void register_atmosphere_settings_types() {
	ClassDB::register_class<DynamicSkyVolumetricFogSettings>();
	ClassDB::register_class<DynamicSkyInteriorAdjustments>();
}

} // namespace dynamic_sky
