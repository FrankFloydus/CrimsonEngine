#include "weather_profile.hpp"

#include "weather_resources.hpp"

#include <godot_cpp/core/class_db.hpp>

#include <type_traits>

namespace dynamic_sky {
namespace {

constexpr const char *MODULE_SLOTS[] = {
	"clouds", "fog", "rain_module", "snow_module", "dust_module", "wind_module", "lightning",
};
constexpr const char *FRACTION_RANGE = "0.0,1.0,0.01";
constexpr const char *FLASH_RATE_RANGE = "0.0,12.0,0.1";

} // namespace

#define BIND_PROFILE_PROPERTY(m_type, m_name, m_hint, m_hint_string, m_usage) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyWeather::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyWeather::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string, m_usage), "set_" #m_name, "get_" #m_name)

#define BIND_PROFILE_MODULE(m_name, m_class) \
	BIND_PROFILE_PROPERTY(OBJECT, m_name, PROPERTY_HINT_RESOURCE_TYPE, #m_class, PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_ALWAYS_DUPLICATE)

#define BIND_PROFILE_LEGACY_FIELD(m_name, m_range) \
	BIND_PROFILE_PROPERTY(FLOAT, m_name, PROPERTY_HINT_RANGE, m_range, PROPERTY_USAGE_NONE)

void DynamicSkyWeather::_bind_methods() {
	ADD_GROUP("Base", "");
	BIND_PROFILE_PROPERTY(FLOAT, temperature_offset, PROPERTY_HINT_RANGE, String::utf8("-70.0,70.0,0.1,suffix:°C"), PROPERTY_USAGE_DEFAULT);
	ADD_GROUP("Modules", "");
	BIND_PROFILE_MODULE(clouds, DynamicSkyWeatherClouds);
	BIND_PROFILE_MODULE(fog, DynamicSkyWeatherFog);
	BIND_PROFILE_MODULE(rain_module, DynamicSkyWeatherRain);
	BIND_PROFILE_MODULE(snow_module, DynamicSkyWeatherSnow);
	BIND_PROFILE_MODULE(dust_module, DynamicSkyWeatherDust);
	BIND_PROFILE_MODULE(wind_module, DynamicSkyWeatherWind);
	BIND_PROFILE_MODULE(lightning, DynamicSkyWeatherLightning);
	ADD_GROUP("Audio", "");
	BIND_PROFILE_PROPERTY(OBJECT, audio_clips, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeatherAudioClips", PROPERTY_USAGE_DEFAULT);
	BIND_PROFILE_PROPERTY(OBJECT, thunder_sound, PROPERTY_HINT_RESOURCE_TYPE, "AudioStream", PROPERTY_USAGE_STORAGE);
	ADD_GROUP("Advanced", "");
	BIND_PROFILE_PROPERTY(OBJECT, sky_modifier, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyModifier", PROPERTY_USAGE_DEFAULT);
	ADD_GROUP("", "");
	BIND_PROFILE_PROPERTY(FLOAT, snow_coverage_without_module, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE);

	BIND_PROFILE_LEGACY_FIELD(cloud_coverage, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(daylight_cloud_transport, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(fog_density, "0.0,0.1,0.0001,or_greater");
	BIND_PROFILE_LEGACY_FIELD(fog_height_falloff, String::utf8("0.0,0.1,0.000001,or_greater,suffix:m⁻¹"));
	BIND_PROFILE_LEGACY_FIELD(fog_start_distance, "0.0,4000.0,0.01,or_greater,suffix:m");
	BIND_PROFILE_LEGACY_FIELD(fog_amount, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(rain, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(rain_dust_wash, "0.0,2.0,0.01");
	BIND_PROFILE_LEGACY_FIELD(snow, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(snow_coverage_limit, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(dust, FRACTION_RANGE);
	BIND_PROFILE_PROPERTY(VECTOR2, wind, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE);
	BIND_PROFILE_LEGACY_FIELD(gustiness, FRACTION_RANGE);
	BIND_PROFILE_LEGACY_FIELD(lightning_rate, FLASH_RATE_RANGE);
	BIND_PROFILE_LEGACY_FIELD(sheet_lightning_rate, FLASH_RATE_RANGE);

	ClassDB::bind_method(D_METHOD("sample"), &DynamicSkyWeather::sample);
}

#undef BIND_PROFILE_LEGACY_FIELD
#undef BIND_PROFILE_MODULE
#undef BIND_PROFILE_PROPERTY

bool DynamicSkyWeather::is_module_property(const StringName &p_name) {
	for (const char *name : MODULE_SLOTS) {
		if (p_name == StringName(name)) {
			return true;
		}
	}
	return false;
}

void DynamicSkyWeather::_validate_property(PropertyInfo &p_property) const {
	if ((is_module_property(p_property.name) || p_property.name == StringName("sky_modifier")) &&
			Ref<Resource>(get(p_property.name)).is_null()) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyWeather::set_temperature_offset(double p_value) {
	temperature_offset = CLAMP(p_value, -70.0, 70.0);
	emit_changed();
}

void DynamicSkyWeather::set_snow_coverage_without_module(double p_value) {
	snow_coverage_without_module = CLAMP(p_value, 0.0, 1.0);
	if (snow_module.is_null()) {
		emit_changed();
	}
}

void DynamicSkyWeather::watch_module(const Ref<Resource> &p_previous, const Ref<Resource> &p_next) {
	const Callable notify(this, "emit_changed");
	if (p_previous.is_valid()) {
		p_previous->disconnect("changed", notify);
	}
	if (p_next.is_valid()) {
		p_next->connect("changed", notify);
	}
}

#define DEFINE_PROFILE_MODULE_SETTER(m_class, m_name) \
	void DynamicSkyWeather::set_##m_name(const Ref<m_class> &p_value) { \
		if (m_name == p_value) { \
			return; \
		} \
		watch_module(m_name, p_value); \
		m_name = p_value; \
		notify_property_list_changed(); \
		emit_changed(); \
	}

DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherClouds, clouds)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherFog, fog)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherRain, rain_module)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherSnow, snow_module)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherDust, dust_module)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherWind, wind_module)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherLightning, lightning)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyWeatherAudioClips, audio_clips)
DEFINE_PROFILE_MODULE_SETTER(DynamicSkyModifier, sky_modifier)

#undef DEFINE_PROFILE_MODULE_SETTER

void DynamicSkyWeather::set_thunder_sound(const Ref<AudioStream> &p_value) {
	if (thunder_sound != p_value) {
		thunder_sound = p_value;
		emit_changed();
	}
}

template <class Channel>
void DynamicSkyWeather::set_channel_field(const Ref<Channel> &p_channel,
		void (DynamicSkyWeather::*p_assign)(const Ref<Channel> &), const StringName &p_field,
		const Variant &p_value, const Variant &p_fallback) {
	if (p_channel.is_valid()) {
		p_channel->set(p_field, p_value);
		return;
	}
	if (p_value != p_fallback) {
		Ref<Channel> channel;
		channel.instantiate();
		channel->set(p_field, p_value);
		if (channel->get(p_field) != p_fallback) {
			if constexpr (std::is_same_v<Channel, DynamicSkyWeatherSnow>) {
				channel->set_snow_coverage_limit(snow_coverage_without_module);
			}
			(this->*p_assign)(channel);
			return;
		}
	}
	emit_changed();
}

void DynamicSkyWeather::set_cloud_coverage(double p_value) {
	set_channel_field(clouds, &DynamicSkyWeather::set_clouds, "cloud_coverage", p_value);
}

void DynamicSkyWeather::set_daylight_cloud_transport(double p_value) {
	set_channel_field(clouds, &DynamicSkyWeather::set_clouds, "daylight_cloud_transport", p_value);
}

void DynamicSkyWeather::set_fog_density(double p_value) {
	set_channel_field(fog, &DynamicSkyWeather::set_fog, "fog_density", p_value);
}

void DynamicSkyWeather::set_fog_height_falloff(double p_value) {
	set_channel_field(fog, &DynamicSkyWeather::set_fog, "fog_height_falloff", p_value);
}

void DynamicSkyWeather::set_fog_start_distance(double p_value) {
	set_channel_field(fog, &DynamicSkyWeather::set_fog, "fog_start_distance", p_value);
}

void DynamicSkyWeather::set_fog_amount(double p_value) {
	set_channel_field(fog, &DynamicSkyWeather::set_fog, "fog_amount", p_value);
}

void DynamicSkyWeather::set_rain(double p_value) {
	set_channel_field(rain_module, &DynamicSkyWeather::set_rain_module, "rain", p_value);
}

void DynamicSkyWeather::set_rain_dust_wash(double p_value) {
	set_channel_field(rain_module, &DynamicSkyWeather::set_rain_module, "rain_dust_wash", p_value, 1.0);
}

void DynamicSkyWeather::set_snow(double p_value) {
	set_channel_field(snow_module, &DynamicSkyWeather::set_snow_module, "snow", p_value);
}

void DynamicSkyWeather::set_snow_coverage_limit(double p_value) {
	if (snow_module.is_valid()) {
		snow_module->set_snow_coverage_limit(p_value);
	} else {
		set_snow_coverage_without_module(p_value);
	}
}

void DynamicSkyWeather::set_dust(double p_value) {
	set_channel_field(dust_module, &DynamicSkyWeather::set_dust_module, "dust", p_value);
}

void DynamicSkyWeather::set_wind(const Vector2 &p_value) {
	set_channel_field(wind_module, &DynamicSkyWeather::set_wind_module, "wind", p_value, Vector2());
}

void DynamicSkyWeather::set_gustiness(double p_value) {
	set_channel_field(wind_module, &DynamicSkyWeather::set_wind_module, "gustiness", p_value);
}

void DynamicSkyWeather::set_lightning_rate(double p_value) {
	set_channel_field(lightning, &DynamicSkyWeather::set_lightning, "lightning_rate", p_value);
}

void DynamicSkyWeather::set_sheet_lightning_rate(double p_value) {
	set_channel_field(lightning, &DynamicSkyWeather::set_lightning, "sheet_lightning_rate", p_value);
}

TypedDictionary<StringName, Variant> DynamicSkyWeather::sample() {
	return SkyWeatherResourcesNative::weather_profile_channels(this);
}

void register_weather_profile_types() {
	ClassDB::register_class<DynamicSkyWeather>();
}

} // namespace dynamic_sky
