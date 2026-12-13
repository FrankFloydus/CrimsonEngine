#include "dynamic_sky_configuration.hpp"

#include "sky_configuration.hpp"

#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {
namespace {

constexpr const char *FACTORY_WEATHER_PATH = "res://addons/dynamic_sky/configuration/factory_weather.tres";
constexpr const char *DEFAULT_WEATHER_LIBRARY_PATH = "res://addons/dynamic_sky/presets/weather_library.tres";

String resource_array_hint(const char *p_resource_class) {
	return String::num_int64(Variant::OBJECT) + "/" + String::num_int64(PROPERTY_HINT_RESOURCE_TYPE) + ":" + p_resource_class;
}

Ref<Resource> load_resource(const String &p_path) {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	return loader && loader->exists(p_path) ? loader->load(p_path) : Ref<Resource>();
}

} // namespace

void DynamicSkyConfiguration::_bind_methods() {
#define CONFIG_GROUP(m_name) ADD_GROUP(m_name, "");
#define CONFIG_SUBGROUP(m_name) ADD_SUBGROUP(m_name, "");
#define CONFIG_FIELD(m_type, m_name, m_default, m_variant, m_hint, m_hint_string, m_usage) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyConfiguration::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyConfiguration::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_variant, #m_name, m_hint, m_hint_string, m_usage), "set_" #m_name, "get_" #m_name);
#include "dynamic_sky_configuration_fields.inc"
#undef CONFIG_FIELD
#undef CONFIG_SUBGROUP
#undef CONFIG_GROUP

	ClassDB::bind_method(D_METHOD("get_scalar_values"), &DynamicSkyConfiguration::get_scalar_values);
	ClassDB::bind_method(D_METHOD("_child_changed"), &DynamicSkyConfiguration::child_changed);
}

void DynamicSkyConfiguration::_notification(int p_what) {
	if (p_what != NOTIFICATION_POSTINITIALIZE) {
		return;
	}
	const Ref<DynamicSkyWeatherLibrary> library = load_resource(DEFAULT_WEATHER_LIBRARY_PATH);
	if (library.is_valid()) {
		weather_presets = library->get_presets().duplicate();
	}
	const WeatherProfile factory_weather = load_resource(FACTORY_WEATHER_PATH);
	if (factory_weather.is_valid()) {
		set_start_weather(factory_weather->duplicate(true));
	}
}

void DynamicSkyConfiguration::_validate_property(PropertyInfo &p_property) const {
	if (SkyConfigurationNative::should_hide_property(this, p_property.name)) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

TypedDictionary<StringName, Variant> DynamicSkyConfiguration::get_scalar_values() {
	return SkyConfigurationNative::get_scalar_values(Ref<Resource>(this));
}

void DynamicSkyConfiguration::watch_resource(const ResourceRef &p_previous, const ResourceRef &p_next) {
	SkyConfigurationNative::watch_resource(p_previous, p_next, Callable(this, "_child_changed"));
}

void DynamicSkyConfiguration::child_changed() {
	notify_property_list_changed();
	emit_changed();
}

#define CONFIG_SET_SCALAR(m_type, m_name, m_expression) \
	void DynamicSkyConfiguration::set_##m_name(const m_type &p_value) { \
		m_name = m_expression; \
		emit_changed(); \
	}

CONFIG_SET_SCALAR(double, time_of_day, Math::fposmod(p_value, 24.0))
CONFIG_SET_SCALAR(double, day_length_seconds, MAX(p_value, 0.0))
CONFIG_SET_SCALAR(double, latitude, CLAMP(p_value, -89.0, 89.0))
CONFIG_SET_SCALAR(double, north_rotation, p_value)
CONFIG_SET_SCALAR(bool, wind_shake_enabled, p_value)
CONFIG_SET_SCALAR(bool, precipitation_surface_collision, p_value)
CONFIG_SET_SCALAR(bool, snow_contact_enabled, p_value)
CONFIG_SET_SCALAR(double, cloud_drift_scale, MAX(p_value, 0.0))
CONFIG_SET_SCALAR(int64_t, cloud_mode, CLAMP(p_value, -1, 4))
CONFIG_SET_SCALAR(int64_t, color_mode, CLAMP(p_value, -1, 1))
CONFIG_SET_SCALAR(double, day_temperature, p_value)
CONFIG_SET_SCALAR(double, night_temperature, p_value)
CONFIG_SET_SCALAR(double, sun_energy, MAX(p_value, 0.0))
CONFIG_SET_SCALAR(double, moon_energy, MAX(p_value, 0.0))
CONFIG_SET_SCALAR(Color, daylight_color, p_value)
CONFIG_SET_SCALAR(Color, moon_light_color, p_value)
CONFIG_SET_SCALAR(Color, sunset_light_color, p_value)
CONFIG_SET_SCALAR(bool, drive_height_fog_from_weather, p_value)
CONFIG_SET_SCALAR(Color, day_fog_color, p_value)
CONFIG_SET_SCALAR(Color, night_fog_color, p_value)
CONFIG_SET_SCALAR(Color, overcast_fog_color, p_value)
CONFIG_SET_SCALAR(Color, dust_fog_color, p_value)
CONFIG_SET_SCALAR(double, lightning_energy, MAX(p_value, 0.0))
CONFIG_SET_SCALAR(double, lightning_duration, MAX(p_value, 0.05))
CONFIG_SET_SCALAR(int64_t, volumetric_quality, CLAMP(p_value, -1, 1))
CONFIG_SET_SCALAR(Ref<DynamicSkyRadialStormSpawning>, radial_storm_spawning, p_value)
CONFIG_SET_SCALAR(EnvironmentRef, environment, p_value)

#undef CONFIG_SET_SCALAR

#define CONFIG_SET_WATCHED(m_type, m_name) \
	void DynamicSkyConfiguration::set_##m_name(const m_type &p_value) { \
		watch_resource(m_name, p_value); \
		m_name = p_value; \
		emit_changed(); \
	}

CONFIG_SET_WATCHED(WeatherProfile, start_weather)
CONFIG_SET_WATCHED(StartWeatherOverrides, start_weather_overrides)
CONFIG_SET_WATCHED(ClimateSettings, climate)
CONFIG_SET_WATCHED(Ref<DynamicSkyParticleSettings>, particle_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyWindSettings>, wind_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyWindFogSettings>, wind_fog_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyAirborneSettings>, airborne_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyWindShakeSettings>, wind_shake_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyWindDebrisSettings>, wind_debris_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyRainSettings>, rain_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkySnowSettings>, snow_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyWeatherAudioSettings>, weather_audio_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyLightningSettings>, lightning_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyMaterialWeatherSettings>, material_weather_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyCloudShadowSettings>, cloud_shadow_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyCloudSettings>, cloud_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyCelestialSettings>, celestial_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyLookSettings>, look_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyRainbowSettings>, rainbow_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyExposureSettings>, exposure_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyVolumetricFogSettings>, volumetric_fog_settings)
CONFIG_SET_WATCHED(Ref<DynamicSkyInteriorAdjustments>, interior_adjustments)
CONFIG_SET_WATCHED(Ref<DynamicSkyScreenSettings>, screen_settings)

#undef CONFIG_SET_WATCHED

void DynamicSkyConfiguration::set_clock_settings(const Ref<DynamicSkyClockSettings> &p_value) {
	watch_resource(clock_settings, p_value);
	clock_settings = p_value;
	child_changed();
}

void DynamicSkyConfiguration::set_astronomy(const Ref<DynamicSkyAstronomy> &p_value) {
	watch_resource(astronomy, p_value);
	astronomy = p_value;
	child_changed();
}

void DynamicSkyConfiguration::set_use_system_time(const bool &p_value) {
	use_system_time = p_value;
	child_changed();
}

void DynamicSkyConfiguration::set_override_start_weather(const bool &p_value) {
	override_start_weather = p_value;
	if (p_value && start_weather_overrides.is_null()) {
		StartWeatherOverrides settings;
		settings.instantiate();
		settings->initialize_from(start_weather.is_valid() ? start_weather : WeatherProfile(load_resource(FACTORY_WEATHER_PATH)));
		set_start_weather_overrides(settings);
	}
	child_changed();
}

void DynamicSkyConfiguration::set_weather_presets(const WeatherPresets &p_value) {
	weather_presets = p_value;
	child_changed();
}

void DynamicSkyConfiguration::set_additional_planets(const Planets &p_value) {
	for (int index = 0; index < additional_planets.size(); ++index) {
		watch_resource(additional_planets[index], ResourceRef());
	}
	additional_planets = p_value.duplicate();
	for (int index = 0; index < additional_planets.size(); ++index) {
		watch_resource(ResourceRef(), additional_planets[index]);
	}
	emit_changed();
}

void register_dynamic_sky_configuration_types() {
	ClassDB::register_class<DynamicSkyConfiguration>();
}

} // namespace dynamic_sky
