#pragma once

#include "modifier.hpp"
#include "weather_profile.hpp"

namespace dynamic_sky {

class DynamicSkySnapshot : public Resource {
	GDCLASS(DynamicSkySnapshot, Resource)

	using WeatherProfile = Ref<DynamicSkyWeather>;
	using ModifierWeights = TypedDictionary<DynamicSkyModifier, double>;
	using ProfileWeights = TypedDictionary<DynamicSkyWeather, double>;

#define SNAPSHOT_PROPERTIES(m_property) \
	m_property(double, time_of_day, 14.0, FLOAT, PROPERTY_HINT_RANGE, "0.0,24.0,0.01,suffix:h", PROPERTY_USAGE_DEFAULT) \
	m_property(int64_t, day_offset, 0, INT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(double, day_length_seconds, 0.0, FLOAT, PROPERTY_HINT_RANGE, "0.0,3600.0,1.0,or_greater,suffix:s", PROPERTY_USAGE_DEFAULT) \
	m_property(bool, use_system_time, false, BOOL, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(Vector2, cloud_offset, Vector2(), VECTOR2, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(double, cloud_motion_seconds, 0.0, FLOAT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(Vector3, wisp_motion, Vector3(), VECTOR3, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE) \
	m_property(double, cloud_clock_hours, 0.0, FLOAT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(Vector3, cloud_startup_offsets, Vector3(), VECTOR3, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(double, wind_phase, 0.0, FLOAT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(double, wind_direction_elapsed_seconds, -1.0, FLOAT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE) \
	m_property(double, rainbow_moisture, 0.0, FLOAT, PROPERTY_HINT_RANGE, "0.0,2.0,0.01", PROPERTY_USAGE_DEFAULT) \
	m_property(int64_t, cloud_mode, 0, INT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(int64_t, color_mode, 0, INT, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_DEFAULT) \
	m_property(int64_t, volumetric_quality, 0, INT, PROPERTY_HINT_ENUM, "Balanced,High", PROPERTY_USAGE_DEFAULT) \
	m_property(WeatherProfile, current_weather, WeatherProfile(), OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_DEFAULT) \
	m_property(WeatherProfile, transition_from, WeatherProfile(), OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_DEFAULT) \
	m_property(WeatherProfile, transition_to, WeatherProfile(), OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_DEFAULT) \
	m_property(double, transition_elapsed, 0.0, FLOAT, PROPERTY_HINT_RANGE, "0.0,3600.0,0.01,or_greater,suffix:s", PROPERTY_USAGE_DEFAULT) \
	m_property(double, transition_seconds, 0.0, FLOAT, PROPERTY_HINT_RANGE, "0.0,3600.0,0.01,or_greater,suffix:s", PROPERTY_USAGE_DEFAULT) \
	m_property(ModifierWeights, current_modifier_weights, ModifierWeights(), DICTIONARY, PROPERTY_HINT_DICTIONARY_TYPE, "DynamicSkyModifier;float", PROPERTY_USAGE_STORAGE) \
	m_property(ModifierWeights, transition_from_modifier_weights, ModifierWeights(), DICTIONARY, PROPERTY_HINT_DICTIONARY_TYPE, "DynamicSkyModifier;float", PROPERTY_USAGE_STORAGE) \
	m_property(ProfileWeights, current_profile_weights, ProfileWeights(), DICTIONARY, PROPERTY_HINT_DICTIONARY_TYPE, "DynamicSkyWeather;float", PROPERTY_USAGE_STORAGE) \
	m_property(ProfileWeights, transition_from_profile_weights, ProfileWeights(), DICTIONARY, PROPERTY_HINT_DICTIONARY_TYPE, "DynamicSkyWeather;float", PROPERTY_USAGE_STORAGE) \
	m_property(WeatherProfile, transition_authored_profile, WeatherProfile(), OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather", PROPERTY_USAGE_STORAGE)

#define SNAPSHOT_FIELD(m_type, m_name, m_value, m_variant, m_hint, m_hint_string, m_usage) \
	m_type m_name = m_value;
	SNAPSHOT_PROPERTIES(SNAPSHOT_FIELD)
#undef SNAPSHOT_FIELD

protected:
	static void _bind_methods();

public:
#define SNAPSHOT_ACCESSORS(m_type, m_name, m_value, m_variant, m_hint, m_hint_string, m_usage) \
	void set_##m_name(const m_type &p_value) { m_name = p_value; } \
	m_type get_##m_name() const { return m_name; }
	SNAPSHOT_PROPERTIES(SNAPSHOT_ACCESSORS)
#undef SNAPSHOT_ACCESSORS
};

void register_weather_snapshot_types();

} // namespace dynamic_sky
