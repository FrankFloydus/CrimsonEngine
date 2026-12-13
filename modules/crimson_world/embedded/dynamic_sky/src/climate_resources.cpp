#include "climate_resources.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/core/object.hpp>

#include <algorithm>
#include <limits>
#include <vector>

namespace dynamic_sky {

namespace {

String resource_array_hint(const char *p_resource_class) {
	return String::num_int64(Variant::OBJECT) + "/" + String::num_int64(PROPERTY_HINT_RESOURCE_TYPE) + ":" + p_resource_class;
}

} // namespace

#define BIND_CLIMATE_PROPERTY(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyWeatherProbability::_bind_methods() {
	BIND_CLIMATE_PROPERTY(DynamicSkyWeatherProbability, OBJECT, weather, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather");
	BIND_CLIMATE_PROPERTY(DynamicSkyWeatherProbability, VECTOR4, seasonal_weights, PROPERTY_HINT_NONE, "");
	ClassDB::bind_method(D_METHOD("weight_for", "season"), &DynamicSkyWeatherProbability::weight_for);
}

double DynamicSkyWeatherProbability::weight_for(int64_t p_season) const {
	return SkyClimateNative::weather_probability_weight(seasonal_weights, p_season);
}

void DynamicSkyWeatherLibrary::_bind_methods() {
	BIND_CLIMATE_PROPERTY(DynamicSkyWeatherLibrary, ARRAY, presets, PROPERTY_HINT_TYPE_STRING, resource_array_hint("DynamicSkyWeather"));
}

void DynamicSkySeasonWeather::_bind_methods() {
	BIND_CLIMATE_PROPERTY(DynamicSkySeasonWeather, OBJECT, weather, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather");
	BIND_CLIMATE_PROPERTY(DynamicSkySeasonWeather, FLOAT, weight, PROPERTY_HINT_RANGE, "0,100,0.01,or_greater");
}

void DynamicSkySeasonWeather::set_weather(const Ref<DynamicSkyWeather> &p_value) {
	if (weather != p_value) {
		weather = p_value;
		emit_changed();
	}
}

void DynamicSkySeasonWeather::set_weight(double p_value) {
	const double nonnegative = Math::is_finite(p_value) ? MAX(p_value, 0.0) : 0.0;
	if (!Math::is_equal_approx(weight, nonnegative)) {
		weight = nonnegative;
		emit_changed();
	}
}

void DynamicSkyClimateMonth::_bind_methods() {
	BIND_CLIMATE_PROPERTY(DynamicSkyClimateMonth, PACKED_VECTOR2_ARRAY, temperature_ranges, PROPERTY_HINT_NONE, "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimateMonth, VECTOR3, temperature_weights, PROPERTY_HINT_NONE, "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimateMonth, ARRAY, weather, PROPERTY_HINT_TYPE_STRING, resource_array_hint("DynamicSkySeasonWeather"));
}

DynamicSkyClimateMonth::DynamicSkyClimateMonth() {
	temperature_ranges.append(Vector2(5, 9));
	temperature_ranges.append(Vector2(6, 12));
	temperature_ranges.append(Vector2(15, 21));
	temperature_ranges.append(Vector2(8, 15));
}

void DynamicSkyClimateMonth::set_temperature_ranges(const PackedVector2Array &p_ranges) {
	ERR_FAIL_COND_MSG(p_ranges.size() != 4, "Each month requires four temperature ranges for night, dawn, day, and dusk.");
	for (int index = 0; index < p_ranges.size(); ++index) {
		const Vector2 range = p_ranges[index];
		ERR_FAIL_COND_MSG(!range.is_finite() || range.x < -120.0 || range.y > 100.0 || range.x > range.y,
				"Monthly temperature ranges must be ordered and between -120 and 100 degrees Celsius.");
	}
	temperature_ranges = p_ranges;
	emit_changed();
}

void DynamicSkyClimateMonth::set_temperature_weights(const Vector3 &p_weights) {
	const Vector3 minimum = p_weights.min(Vector3());
	const Vector3 maximum = p_weights.max(Vector3(10000, 10000, 10000));
	ERR_FAIL_COND_MSG(!p_weights.is_finite() || minimum != Vector3() || maximum != Vector3(10000, 10000, 10000),
			"Monthly temperature weights must be between 0 and 10000.");
	temperature_weights = p_weights;
	emit_changed();
}

void DynamicSkyClimateMonth::set_weather(const TypedArray<DynamicSkySeasonWeather> &p_weather) {
	weather = p_weather.duplicate();
	emit_changed();
}

void DynamicSkyClimate::_bind_methods() {
	BIND_ENUM_CONSTANT(REAL_SECONDS);
	BIND_ENUM_CONSTANT(SIMULATED_HOUR);
	BIND_ENUM_CONSTANT(SIMULATED_DAY);
	BIND_ENUM_CONSTANT(SPRING);
	BIND_ENUM_CONSTANT(SUMMER);
	BIND_ENUM_CONSTANT(AUTUMN);
	BIND_ENUM_CONSTANT(WINTER);
	BIND_ENUM_CONSTANT(CALENDAR);
	BIND_ENUM_CONSTANT(CALENDAR_BLEND);
	BIND_ENUM_CONSTANT(MANUAL);

	ADD_GROUP("Weather Schedule", "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, BOOL, automatic_weather_enabled, PROPERTY_HINT_NONE, "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, INT, schedule, PROPERTY_HINT_ENUM, "Real Seconds:0,Simulated Hour:1,Simulated Day:2");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, FLOAT, minimum_interval, PROPERTY_HINT_RANGE, "1.0,3600.0,1.0,or_greater,suffix:s");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, FLOAT, maximum_interval, PROPERTY_HINT_RANGE, "1.0,3600.0,1.0,or_greater,suffix:s");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, FLOAT, blend_seconds, PROPERTY_HINT_RANGE, "0.0,120.0,0.1,or_greater,suffix:s");

	ADD_GROUP("Seasons", "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, INT, season_mode, PROPERTY_HINT_ENUM, "Calendar:0,Calendar Blend:1,Manual:2");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, INT, season, PROPERTY_HINT_ENUM, "Spring:0,Summer:1,Autumn:2,Winter:3");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, FLOAT, manual_season_blend, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, VECTOR4, seasonal_temperature_offsets, PROPERTY_HINT_NONE, "");

	ADD_GROUP("Seasonal Weather", "");
	const String weather_hint = resource_array_hint("DynamicSkySeasonWeather");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, ARRAY, spring_weather, PROPERTY_HINT_TYPE_STRING, weather_hint);
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, ARRAY, summer_weather, PROPERTY_HINT_TYPE_STRING, weather_hint);
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, ARRAY, autumn_weather, PROPERTY_HINT_TYPE_STRING, weather_hint);
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, ARRAY, winter_weather, PROPERTY_HINT_TYPE_STRING, weather_hint);
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, ARRAY, probabilities, PROPERTY_HINT_TYPE_STRING, resource_array_hint("DynamicSkyWeatherProbability"));
	ADD_GROUP("Monthly Forecast", "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, BOOL, monthly_forecast_enabled, PROPERTY_HINT_NONE, "");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, INT, monthly_forecast_seed, PROPERTY_HINT_RANGE, "0,2147483647,1");
	BIND_CLIMATE_PROPERTY(DynamicSkyClimate, ARRAY, forecast_months, PROPERTY_HINT_TYPE_STRING, resource_array_hint("DynamicSkyClimateMonth"));

	ClassDB::bind_method(D_METHOD("sample_interval", "random"), &DynamicSkyClimate::sample_interval);
	ClassDB::bind_method(D_METHOD("get_season_weights", "date", "hour", "latitude"), &DynamicSkyClimate::get_season_weights, DEFVAL(Dictionary()), DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_temperature_offset", "weights"), &DynamicSkyClimate::get_temperature_offset);
	ClassDB::bind_method(D_METHOD("sample_weather", "season_index", "random"), &DynamicSkyClimate::sample_weather);
	ClassDB::bind_method(D_METHOD("sample_weather_blended", "weights", "random"), &DynamicSkyClimate::sample_weather_blended);
	ClassDB::bind_method(D_METHOD("has_monthly_forecast"), &DynamicSkyClimate::has_monthly_forecast);
	ClassDB::bind_method(D_METHOD("get_monthly_temperature", "date", "hour"), &DynamicSkyClimate::get_monthly_temperature);
	ClassDB::bind_method(D_METHOD("get_monthly_weather", "date"), &DynamicSkyClimate::get_monthly_weather);
}

#undef BIND_CLIMATE_PROPERTY

void DynamicSkyClimate::set_monthly_forecast_enabled(bool p_enabled) {
	if (monthly_forecast_enabled != p_enabled) {
		monthly_forecast_enabled = p_enabled;
		emit_changed();
	}
}

void DynamicSkyClimate::set_monthly_forecast_seed(int64_t p_seed) {
	const int64_t next_seed = CLAMP(p_seed, int64_t(0), int64_t(2147483647));
	if (monthly_forecast_seed != next_seed) {
		monthly_forecast_seed = next_seed;
		emit_changed();
	}
}

void DynamicSkyClimate::set_forecast_months(const TypedArray<DynamicSkyClimateMonth> &p_months) {
	const Callable update = callable_mp(this, &DynamicSkyClimate::update_forecast_temperature);
	for (const Variant &item : forecast_months) {
		const Ref<DynamicSkyClimateMonth> month = item;
		if (month.is_valid() && month->is_connected("changed", update)) {
			month->disconnect("changed", update);
		}
	}
	forecast_months = p_months.duplicate();
	for (const Variant &item : forecast_months) {
		const Ref<DynamicSkyClimateMonth> month = item;
		if (month.is_valid() && !month->is_connected("changed", update)) {
			month->connect("changed", update);
		}
	}
	update_forecast_temperature();
}

void DynamicSkyClimate::update_forecast_temperature() {
	complete_forecast = forecast_months.size() == int(forecast_temperature.size());
	for (size_t index = 0; complete_forecast && index < forecast_temperature.size(); ++index) {
		const Ref<DynamicSkyClimateMonth> month = forecast_months[index];
		if (month.is_null()) {
			complete_forecast = false;
			break;
		}
		const PackedVector2Array ranges = month->get_temperature_ranges();
		const Vector3 weights = month->get_temperature_weights();
		for (size_t phase = 0; phase < forecast_temperature[index].size(); ++phase) {
			const Vector2 range = ranges[phase];
			forecast_temperature[index][phase] = { range.x, 0.5 * (range.x + range.y), range.y, { weights.x, weights.y, weights.z } };
		}
	}
	emit_changed();
}

double DynamicSkyClimate::get_monthly_temperature(const Dictionary &p_date, double p_hour) const {
	if (!has_monthly_forecast()) {
		return std::numeric_limits<double>::quiet_NaN();
	}
	return MonthlyForecast::sample_temperature(forecast_temperature, p_date, p_hour, monthly_forecast_seed);
}

Ref<DynamicSkyWeather> DynamicSkyClimate::get_monthly_weather(const Dictionary &p_date) const {
	const int64_t month_index = int64_t(p_date.get("month", 0)) - 1;
	if (!has_monthly_forecast() || month_index < 0 || month_index >= forecast_months.size()) {
		return {};
	}
	const Ref<DynamicSkyClimateMonth> month = forecast_months[month_index];
	const auto choices = month->get_weather();
	if (choices.is_empty()) {
		return {};
	}
	PackedFloat64Array weights;
	weights.resize(choices.size());
	for (int64_t index = 0; index < choices.size(); ++index) {
		const Ref<DynamicSkySeasonWeather> entry = choices[index];
		if (entry.is_valid() && entry->get_weather().is_valid()) {
			weights.set(index, entry->get_weight());
		}
	}
	const int chosen = MonthlyForecast::sample_weighted_index(weights, p_date, monthly_forecast_seed);
	if (chosen < 0) {
		return {};
	}
	const Ref<DynamicSkySeasonWeather> entry = choices[chosen];
	return entry->get_weather();
}

void DynamicSkyClimate::set_automatic_weather_enabled(bool p_value) {
	if (automatic_weather_enabled != p_value) {
		automatic_weather_enabled = p_value;
		notify_property_list_changed();
		emit_changed();
	}
}

void DynamicSkyClimate::set_season_mode(SeasonMode p_value) {
	if (season_mode != p_value) {
		season_mode = p_value;
		notify_property_list_changed();
		emit_changed();
	}
}

void DynamicSkyClimate::set_season(Season p_value) {
	if (season != p_value) {
		season = p_value;
		emit_changed();
	}
}

void DynamicSkyClimate::set_manual_season_blend(double p_value) {
	const double blend = Math::is_finite(p_value) ? CLAMP(p_value, 0.0, 1.0) : 0.0;
	if (!Math::is_equal_approx(manual_season_blend, blend)) {
		manual_season_blend = blend;
		emit_changed();
	}
}

void DynamicSkyClimate::set_seasonal_temperature_offsets(const Vector4 &p_value) {
	const Vector4 offsets = p_value.is_finite() ? p_value : Vector4();
	if (seasonal_temperature_offsets != offsets) {
		seasonal_temperature_offsets = offsets;
		emit_changed();
	}
}

void DynamicSkyClimate::set_weather_for_season(Season p_season, const SeasonWeather &p_value) {
	seasonal_weather[p_season] = p_value;
	emit_changed();
}

void DynamicSkyClimate::_validate_property(PropertyInfo &p_property) const {
	const StringName &name = p_property.name;
	if (!automatic_weather_enabled && (name == StringName("schedule") || name == StringName("minimum_interval") ||
			name == StringName("maximum_interval") || name == StringName("blend_seconds") || name == StringName("probabilities"))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
	if (name == StringName("manual_season_blend") && season_mode != MANUAL) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

double DynamicSkyClimate::sample_interval(const Ref<RandomNumberGenerator> &p_random) const {
	return SkyClimateNative::sample_interval(minimum_interval, maximum_interval, p_random);
}

Vector4 DynamicSkyClimate::get_season_weights(const Dictionary &p_date, double p_hour, double p_latitude) const {
	return SkyClimateNative::get_season_weights(season_mode, season, manual_season_blend, p_date, p_hour, p_latitude);
}

double DynamicSkyClimate::get_temperature_offset(const Vector4 &p_weights) const {
	return SkyClimateNative::get_temperature_offset(seasonal_temperature_offsets, p_weights);
}

Ref<DynamicSkyWeather> DynamicSkyClimate::sample_weather(int64_t p_season, const Ref<RandomNumberGenerator> &p_random) const {
	Vector4 weights;
	weights[std::clamp<int64_t>(p_season, SPRING, WINTER)] = 1.0;
	return sample_weather_blended(weights, p_random);
}

Ref<DynamicSkyWeather> DynamicSkyClimate::sample_weather_blended(const Vector4 &p_weights, const Ref<RandomNumberGenerator> &p_random) const {
	if (std::all_of(seasonal_weather.begin(), seasonal_weather.end(), [](const SeasonWeather &p_entries) { return p_entries.is_empty(); })) {
		return SkyClimateNative::sample_weather_blended(p_weights, probabilities, p_random);
	}
	ERR_FAIL_COND_V(p_random.is_null(), Ref<DynamicSkyWeather>());
	struct Candidate {
		Ref<DynamicSkyWeather> weather;
		double weight;
	};
	std::vector<Candidate> candidates;
	double total = 0.0;
	for (int season_index = SPRING; season_index <= WINTER; ++season_index) {
		const double season_weight = p_weights[season_index];
		if (season_weight <= 0.0 || !Math::is_finite(season_weight)) {
			continue;
		}
		const size_t begin = candidates.size();
		double season_total = 0.0;
		const auto add = [&](const Ref<DynamicSkyWeather> &p_weather, double p_weight) {
			if (p_weather.is_valid() && Math::is_finite(p_weight) && p_weight > 0.0) {
				candidates.push_back({ p_weather, p_weight });
				season_total += p_weight;
			}
		};
		for (const Variant &item : seasonal_weather[season_index]) {
			const Ref<DynamicSkySeasonWeather> entry = item;
			if (entry.is_valid()) {
				add(entry->get_weather(), entry->get_weight());
			}
		}
		if (season_total == 0.0) {
			for (const Variant &item : probabilities) {
				const Ref<DynamicSkyWeatherProbability> entry = item;
				if (entry.is_valid()) {
					add(entry->get_weather(), entry->weight_for(season_index));
				}
			}
		}
		if (season_total > 0.0) {
			for (size_t index = begin; index < candidates.size(); ++index) {
				candidates[index].weight = (candidates[index].weight / season_total) * season_weight;
			}
			total += season_weight;
		}
	}
	if (candidates.empty()) {
		return {};
	}
	double roll = p_random->randf() * total;
	for (const Candidate &candidate : candidates) {
		roll -= candidate.weight;
		if (roll <= 0.0) {
			return candidate.weather;
		}
	}
	return candidates.back().weather;
}

void register_climate_resource_types() {
	ClassDB::register_class<DynamicSkyWeatherProbability>();
	ClassDB::register_class<DynamicSkyWeatherLibrary>();
	ClassDB::register_class<DynamicSkySeasonWeather>();
	ClassDB::register_class<DynamicSkyClimateMonth>();
	ClassDB::register_class<DynamicSkyClimate>();
}

} // namespace dynamic_sky
