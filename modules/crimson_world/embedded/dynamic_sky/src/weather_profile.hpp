#pragma once

#include "audio_settings.hpp"
#include "modifier.hpp"
#include "weather_channels.hpp"

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

namespace dynamic_sky {

class DynamicSkyWeather : public Resource {
	GDCLASS(DynamicSkyWeather, Resource)

	double temperature_offset = 0.0;
	double snow_coverage_without_module = 1.0;
	Ref<DynamicSkyWeatherClouds> clouds;
	Ref<DynamicSkyWeatherFog> fog;
	Ref<DynamicSkyWeatherRain> rain_module;
	Ref<DynamicSkyWeatherSnow> snow_module;
	Ref<DynamicSkyWeatherDust> dust_module;
	Ref<DynamicSkyWeatherWind> wind_module;
	Ref<DynamicSkyWeatherLightning> lightning;
	Ref<DynamicSkyWeatherAudioClips> audio_clips;
	Ref<AudioStream> thunder_sound;
	Ref<DynamicSkyModifier> sky_modifier;

	void watch_module(const Ref<Resource> &p_previous, const Ref<Resource> &p_next);

	template <class Channel>
	void set_channel_field(const Ref<Channel> &p_channel, void (DynamicSkyWeather::*p_assign)(const Ref<Channel> &),
			const StringName &p_field, const Variant &p_value, const Variant &p_fallback = 0.0);

protected:
	static void _bind_methods();
	static bool is_module_property(const StringName &p_name);
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_temperature_offset(double p_value);
	double get_temperature_offset() const { return temperature_offset; }
	void set_snow_coverage_without_module(double p_value);
	double get_snow_coverage_without_module() const { return snow_coverage_without_module; }

	void set_clouds(const Ref<DynamicSkyWeatherClouds> &p_value);
	Ref<DynamicSkyWeatherClouds> get_clouds() const { return clouds; }
	void set_fog(const Ref<DynamicSkyWeatherFog> &p_value);
	Ref<DynamicSkyWeatherFog> get_fog() const { return fog; }
	void set_rain_module(const Ref<DynamicSkyWeatherRain> &p_value);
	Ref<DynamicSkyWeatherRain> get_rain_module() const { return rain_module; }
	void set_snow_module(const Ref<DynamicSkyWeatherSnow> &p_value);
	Ref<DynamicSkyWeatherSnow> get_snow_module() const { return snow_module; }
	void set_dust_module(const Ref<DynamicSkyWeatherDust> &p_value);
	Ref<DynamicSkyWeatherDust> get_dust_module() const { return dust_module; }
	void set_wind_module(const Ref<DynamicSkyWeatherWind> &p_value);
	Ref<DynamicSkyWeatherWind> get_wind_module() const { return wind_module; }
	void set_lightning(const Ref<DynamicSkyWeatherLightning> &p_value);
	Ref<DynamicSkyWeatherLightning> get_lightning() const { return lightning; }
	void set_audio_clips(const Ref<DynamicSkyWeatherAudioClips> &p_value);
	Ref<DynamicSkyWeatherAudioClips> get_audio_clips() const { return audio_clips; }
	void set_thunder_sound(const Ref<AudioStream> &p_value);
	Ref<AudioStream> get_thunder_sound() const { return thunder_sound; }
	void set_sky_modifier(const Ref<DynamicSkyModifier> &p_value);
	Ref<DynamicSkyModifier> get_sky_modifier() const { return sky_modifier; }

	void set_cloud_coverage(double p_value);
	double get_cloud_coverage() const { return clouds.is_valid() ? clouds->get_cloud_coverage() : 0.0; }
	void set_daylight_cloud_transport(double p_value);
	double get_daylight_cloud_transport() const { return clouds.is_valid() ? clouds->get_daylight_cloud_transport() : 0.0; }
	void set_fog_density(double p_value);
	double get_fog_density() const { return fog.is_valid() ? fog->get_fog_density() : 0.0; }
	void set_fog_height_falloff(double p_value);
	double get_fog_height_falloff() const { return fog.is_valid() ? fog->get_fog_height_falloff() : 0.0; }
	void set_fog_start_distance(double p_value);
	double get_fog_start_distance() const { return fog.is_valid() ? fog->get_fog_start_distance() : 0.0; }
	void set_fog_amount(double p_value);
	double get_fog_amount() const { return fog.is_valid() ? fog->get_fog_amount() : 0.0; }
	void set_rain(double p_value);
	double get_rain() const { return rain_module.is_valid() ? rain_module->get_rain() : 0.0; }
	void set_rain_dust_wash(double p_value);
	double get_rain_dust_wash() const { return rain_module.is_valid() ? rain_module->get_rain_dust_wash() : 1.0; }
	void set_snow(double p_value);
	double get_snow() const { return snow_module.is_valid() ? snow_module->get_snow() : 0.0; }
	void set_snow_coverage_limit(double p_value);
	double get_snow_coverage_limit() const { return snow_module.is_valid() ? snow_module->get_snow_coverage_limit() : snow_coverage_without_module; }
	void set_dust(double p_value);
	double get_dust() const { return dust_module.is_valid() ? dust_module->get_dust() : 0.0; }
	void set_wind(const Vector2 &p_value);
	Vector2 get_wind() const { return wind_module.is_valid() ? wind_module->get_wind() : Vector2(); }
	void set_gustiness(double p_value);
	double get_gustiness() const { return wind_module.is_valid() ? wind_module->get_gustiness() : 0.0; }
	void set_lightning_rate(double p_value);
	double get_lightning_rate() const { return lightning.is_valid() ? lightning->get_lightning_rate() : 0.0; }
	void set_sheet_lightning_rate(double p_value);
	double get_sheet_lightning_rate() const { return lightning.is_valid() ? lightning->get_sheet_lightning_rate() : 0.0; }

	TypedDictionary<StringName, Variant> sample();
};

void register_weather_profile_types();

} // namespace dynamic_sky
