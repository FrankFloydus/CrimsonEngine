#pragma once

#include "climate.hpp"
#include "monthly_forecast.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/variant/typed_array.hpp>

#include <array>

namespace dynamic_sky {

class DynamicSkyWeatherProbability : public Resource {
	GDCLASS(DynamicSkyWeatherProbability, Resource)

	Ref<DynamicSkyWeather> weather;
	Vector4 seasonal_weights = Vector4(1, 1, 1, 1);

protected:
	static void _bind_methods();

public:
	void set_weather(const Ref<DynamicSkyWeather> &p_value) { weather = p_value; }
	Ref<DynamicSkyWeather> get_weather() const { return weather; }
	void set_seasonal_weights(const Vector4 &p_value) { seasonal_weights = p_value; }
	Vector4 get_seasonal_weights() const { return seasonal_weights; }
	double weight_for(int64_t p_season) const;
};

class DynamicSkyWeatherLibrary : public Resource {
	GDCLASS(DynamicSkyWeatherLibrary, Resource)

	TypedArray<DynamicSkyWeather> presets;

protected:
	static void _bind_methods();

public:
	void set_presets(const TypedArray<DynamicSkyWeather> &p_presets) { presets = p_presets; }
	TypedArray<DynamicSkyWeather> get_presets() const { return presets; }
};

class DynamicSkySeasonWeather : public Resource {
	GDCLASS(DynamicSkySeasonWeather, Resource)

	Ref<DynamicSkyWeather> weather;
	double weight = 1.0;

protected:
	static void _bind_methods();

public:
	void set_weather(const Ref<DynamicSkyWeather> &p_value);
	Ref<DynamicSkyWeather> get_weather() const { return weather; }
	void set_weight(double p_value);
	double get_weight() const { return weight; }
};

class DynamicSkyClimateMonth : public Resource {
	GDCLASS(DynamicSkyClimateMonth, Resource)

	PackedVector2Array temperature_ranges;
	Vector3 temperature_weights = Vector3(1, 3, 1);
	TypedArray<DynamicSkySeasonWeather> weather;

protected:
	static void _bind_methods();

public:
	DynamicSkyClimateMonth();
	void set_temperature_ranges(const PackedVector2Array &p_ranges);
	PackedVector2Array get_temperature_ranges() const { return temperature_ranges; }
	void set_temperature_weights(const Vector3 &p_weights);
	Vector3 get_temperature_weights() const { return temperature_weights; }
	void set_weather(const TypedArray<DynamicSkySeasonWeather> &p_weather);
	TypedArray<DynamicSkySeasonWeather> get_weather() const { return weather; }
};

class DynamicSkyClimate : public Resource {
	GDCLASS(DynamicSkyClimate, Resource)

public:
	enum Schedule { REAL_SECONDS, SIMULATED_HOUR, SIMULATED_DAY };
	enum Season { SPRING, SUMMER, AUTUMN, WINTER };
	enum SeasonMode { CALENDAR, CALENDAR_BLEND, MANUAL };

private:
	bool automatic_weather_enabled = true;
	Schedule schedule = REAL_SECONDS;
	double minimum_interval = 50.0;
	double maximum_interval = 110.0;
	double blend_seconds = 9.0;
	SeasonMode season_mode = CALENDAR;
	Season season = SUMMER;
	double manual_season_blend = 0.0;
	Vector4 seasonal_temperature_offsets;
	TypedArray<DynamicSkyWeatherProbability> probabilities;
	using SeasonWeather = TypedArray<DynamicSkySeasonWeather>;
	std::array<SeasonWeather, 4> seasonal_weather;
	bool monthly_forecast_enabled = false;
	int64_t monthly_forecast_seed = 0;
	TypedArray<DynamicSkyClimateMonth> forecast_months;
	MonthlyForecast::Months forecast_temperature;
	bool complete_forecast = false;

	void set_weather_for_season(Season p_season, const SeasonWeather &p_value);
	void update_forecast_temperature();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_monthly_forecast_enabled(bool p_enabled);
	bool get_monthly_forecast_enabled() const { return monthly_forecast_enabled; }
	void set_monthly_forecast_seed(int64_t p_seed);
	int64_t get_monthly_forecast_seed() const { return monthly_forecast_seed; }
	void set_forecast_months(const TypedArray<DynamicSkyClimateMonth> &p_months);
	TypedArray<DynamicSkyClimateMonth> get_forecast_months() const { return forecast_months; }
	bool has_monthly_forecast() const { return monthly_forecast_enabled && complete_forecast; }
	double get_monthly_temperature(const Dictionary &p_date, double p_hour) const;
	Ref<DynamicSkyWeather> get_monthly_weather(const Dictionary &p_date) const;

	void set_automatic_weather_enabled(bool p_value);
	bool get_automatic_weather_enabled() const { return automatic_weather_enabled; }
	void set_schedule(Schedule p_value) { schedule = p_value; }
	Schedule get_schedule() const { return schedule; }
	void set_minimum_interval(double p_value) { minimum_interval = p_value; }
	double get_minimum_interval() const { return minimum_interval; }
	void set_maximum_interval(double p_value) { maximum_interval = p_value; }
	double get_maximum_interval() const { return maximum_interval; }
	void set_blend_seconds(double p_value) { blend_seconds = p_value; }
	double get_blend_seconds() const { return blend_seconds; }
	void set_season_mode(SeasonMode p_value);
	SeasonMode get_season_mode() const { return season_mode; }
	void set_season(Season p_value);
	Season get_season() const { return season; }
	void set_manual_season_blend(double p_value);
	double get_manual_season_blend() const { return manual_season_blend; }
	void set_seasonal_temperature_offsets(const Vector4 &p_value);
	Vector4 get_seasonal_temperature_offsets() const { return seasonal_temperature_offsets; }
	void set_probabilities(const TypedArray<DynamicSkyWeatherProbability> &p_value) { probabilities = p_value; }
	TypedArray<DynamicSkyWeatherProbability> get_probabilities() const { return probabilities; }
	void set_spring_weather(const SeasonWeather &p_value) { set_weather_for_season(SPRING, p_value); }
	SeasonWeather get_spring_weather() const { return seasonal_weather[SPRING]; }
	void set_summer_weather(const SeasonWeather &p_value) { set_weather_for_season(SUMMER, p_value); }
	SeasonWeather get_summer_weather() const { return seasonal_weather[SUMMER]; }
	void set_autumn_weather(const SeasonWeather &p_value) { set_weather_for_season(AUTUMN, p_value); }
	SeasonWeather get_autumn_weather() const { return seasonal_weather[AUTUMN]; }
	void set_winter_weather(const SeasonWeather &p_value) { set_weather_for_season(WINTER, p_value); }
	SeasonWeather get_winter_weather() const { return seasonal_weather[WINTER]; }

	double sample_interval(const Ref<RandomNumberGenerator> &p_random) const;
	Vector4 get_season_weights(const Dictionary &p_date = {}, double p_hour = 0.0, double p_latitude = 0.0) const;
	double get_temperature_offset(const Vector4 &p_weights) const;
	Ref<DynamicSkyWeather> sample_weather(int64_t p_season, const Ref<RandomNumberGenerator> &p_random) const;
	Ref<DynamicSkyWeather> sample_weather_blended(const Vector4 &p_weights, const Ref<RandomNumberGenerator> &p_random) const;
};

void register_climate_resource_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyClimate::Schedule)
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyClimate::Season)
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyClimate::SeasonMode)
