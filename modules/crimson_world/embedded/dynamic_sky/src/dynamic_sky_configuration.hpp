#pragma once

#include "airborne_lightning_settings.hpp"
#include "atmosphere_settings.hpp"
#include "audio_settings.hpp"
#include "celestial.hpp"
#include "celestial_resources.hpp"
#include "climate_resources.hpp"
#include "cloud_settings.hpp"
#include "exposure.hpp"
#include "precipitation_settings.hpp"
#include "radial.hpp"
#include "rainbow_settings.hpp"
#include "rendering_helpers.hpp"
#include "start_weather_overrides.hpp"
#include "surface_resources.hpp"
#include "weather_effect_settings.hpp"

#include <godot_cpp/classes/environment.hpp>

namespace dynamic_sky {

class DynamicSkyConfiguration : public Resource {
	GDCLASS(DynamicSkyConfiguration, Resource)

public:
	using ResourceRef = Ref<Resource>;
	using WeatherProfile = Ref<DynamicSkyWeather>;
	using StartWeatherOverrides = Ref<DynamicSkyStartWeatherOverrides>;
	using WeatherPresets = TypedArray<DynamicSkyWeather>;
	using ClimateSettings = Ref<DynamicSkyClimate>;
	using EnvironmentRef = Ref<Environment>;
	using Planets = TypedArray<DynamicSkyPlanet>;

private:
#define CONFIG_GROUP(m_name)
#define CONFIG_SUBGROUP(m_name)
#define CONFIG_FIELD(m_type, m_name, m_default, m_variant, m_hint, m_hint_string, m_usage) \
	m_type m_name = m_default;
#include "dynamic_sky_configuration_fields.inc"
#undef CONFIG_FIELD
#undef CONFIG_SUBGROUP
#undef CONFIG_GROUP

	void child_changed();
	void watch_resource(const ResourceRef &p_previous, const ResourceRef &p_next);

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
#define CONFIG_GROUP(m_name)
#define CONFIG_SUBGROUP(m_name)
#define CONFIG_FIELD(m_type, m_name, m_default, m_variant, m_hint, m_hint_string, m_usage) \
	void set_##m_name(const m_type &p_value); \
	m_type get_##m_name() const { return m_name; }
#include "dynamic_sky_configuration_fields.inc"
#undef CONFIG_FIELD
#undef CONFIG_SUBGROUP
#undef CONFIG_GROUP

	TypedDictionary<StringName, Variant> get_scalar_values();
};

void register_dynamic_sky_configuration_types();

} // namespace dynamic_sky
