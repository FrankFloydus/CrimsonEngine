#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/vector2.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyWeatherClouds : public Resource {
	GDCLASS(DynamicSkyWeatherClouds, Resource)

	double cloud_coverage = 0.0;
	double daylight_cloud_transport = 0.0;

protected:
	static void _bind_methods();

public:
	void set_cloud_coverage(double p_value);
	double get_cloud_coverage() const { return cloud_coverage; }
	void set_daylight_cloud_transport(double p_value);
	double get_daylight_cloud_transport() const { return daylight_cloud_transport; }
};

class DynamicSkyWeatherFog : public Resource {
	GDCLASS(DynamicSkyWeatherFog, Resource)

	double fog_density = 0.0;
	double fog_height_falloff = 0.0;
	double fog_start_distance = 0.0;
	double fog_amount = 0.0;

protected:
	static void _bind_methods();

public:
	void set_fog_density(double p_value);
	double get_fog_density() const { return fog_density; }
	void set_fog_height_falloff(double p_value);
	double get_fog_height_falloff() const { return fog_height_falloff; }
	void set_fog_start_distance(double p_value);
	double get_fog_start_distance() const { return fog_start_distance; }
	void set_fog_amount(double p_value);
	double get_fog_amount() const { return fog_amount; }
};

class DynamicSkyWeatherRain : public Resource {
	GDCLASS(DynamicSkyWeatherRain, Resource)

	double rain = 0.0;
	double rain_dust_wash = 1.0;

protected:
	static void _bind_methods();

public:
	void set_rain(double p_value);
	double get_rain() const { return rain; }
	void set_rain_dust_wash(double p_value);
	double get_rain_dust_wash() const { return rain_dust_wash; }
};

class DynamicSkyWeatherSnow : public Resource {
	GDCLASS(DynamicSkyWeatherSnow, Resource)

	double snow = 0.0;
	double snow_coverage_limit = 1.0;

protected:
	static void _bind_methods();

public:
	void set_snow(double p_value);
	double get_snow() const { return snow; }
	void set_snow_coverage_limit(double p_value);
	double get_snow_coverage_limit() const { return snow_coverage_limit; }
};

class DynamicSkyWeatherDust : public Resource {
	GDCLASS(DynamicSkyWeatherDust, Resource)

	double dust = 0.0;

protected:
	static void _bind_methods();

public:
	void set_dust(double p_value);
	double get_dust() const { return dust; }
};

class DynamicSkyWeatherWind : public Resource {
	GDCLASS(DynamicSkyWeatherWind, Resource)

	Vector2 wind;
	double gustiness = 0.0;

protected:
	static void _bind_methods();

public:
	void set_wind(const Vector2 &p_value);
	Vector2 get_wind() const { return wind; }
	void set_gustiness(double p_value);
	double get_gustiness() const { return gustiness; }
};

class DynamicSkyWeatherLightning : public Resource {
	GDCLASS(DynamicSkyWeatherLightning, Resource)

	double lightning_rate = 0.0;
	double sheet_lightning_rate = 0.0;

protected:
	static void _bind_methods();

public:
	void set_lightning_rate(double p_value);
	double get_lightning_rate() const { return lightning_rate; }
	void set_sheet_lightning_rate(double p_value);
	double get_sheet_lightning_rate() const { return sheet_lightning_rate; }
};

void register_weather_channel_types();

} // namespace dynamic_sky
