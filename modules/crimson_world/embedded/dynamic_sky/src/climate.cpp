#include "climate.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace dynamic_sky {

namespace {

enum SeasonMode {
	CALENDAR,
	CALENDAR_BLEND,
	MANUAL,
};

constexpr std::array<int, 12> DAYS_IN_MONTH{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
constexpr double MONTHS_PER_SEASON = 3.0;
constexpr double SPRING_MIDPOINT_MONTH = 3.5;

Vector4 weights_at(double p_phase) {
	const double floor_phase = std::floor(p_phase);
	const int season_start = int(Math::fposmod(floor_phase, 4.0));
	const double fraction = p_phase - floor_phase;
	Vector4 weights;
	weights[season_start] = 1.0 - fraction;
	weights[(season_start + 1) % 4] = fraction;
	return weights;
}

double profile_weight(const Ref<Resource> &p_entry, const Vector4 &p_weights) {
	double weight = 0.0;
	for (int index = 0; index < 4; ++index) {
		if (p_weights[index] > 0.0) {
			weight += double(p_weights[index]) * double(p_entry->call("weight_for", index));
		}
	}
	return weight;
}

} // namespace

void SkyClimateNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("weather_probability_weight", "seasonal_weights", "season"), &SkyClimateNative::weather_probability_weight);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("sample_interval", "minimum", "maximum", "random"), &SkyClimateNative::sample_interval);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_season_weights", "mode", "season", "manual_blend", "date", "hour", "latitude"), &SkyClimateNative::get_season_weights);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_temperature_offset", "offsets", "weights"), &SkyClimateNative::get_temperature_offset);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("sample_weather", "season", "probabilities", "random"), &SkyClimateNative::sample_weather);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("sample_weather_blended", "weights", "probabilities", "random"), &SkyClimateNative::sample_weather_blended);
}

double SkyClimateNative::weather_probability_weight(const Vector4 &p_weights, int64_t p_season) {
	return std::max(double(p_weights[std::clamp<int64_t>(p_season, 0, 3)]), 0.0);
}

double SkyClimateNative::sample_interval(double p_minimum, double p_maximum, const Ref<RandomNumberGenerator> &p_random) {
	const double low = std::max(p_minimum, 1.0);
	ERR_FAIL_COND_V(p_random.is_null(), low);
	return p_random->randf_range(low, std::max(p_maximum, low));
}

Vector4 SkyClimateNative::get_season_weights(int p_mode, int p_season, double p_manual_blend, const Dictionary &p_date, double p_hour, double p_latitude) {
	if (p_mode == MANUAL) {
		return weights_at(double(p_season) + p_manual_blend);
	}
	const int64_t month = p_date.get("month", 0);
	if (month < 1 || month > int64_t(DAYS_IN_MONTH.size())) {
		return weights_at(p_season);
	}
	const double hemisphere_offset = p_latitude < 0.0 ? 2.0 : 0.0;
	if (p_mode == CALENDAR) {
		const double calendar_season = std::floor(double(month % 12) / MONTHS_PER_SEASON) - 1.0;
		return weights_at(calendar_season + hemisphere_offset);
	}
	const int64_t year = p_date.get("year", 2000);
	int days = DAYS_IN_MONTH[month - 1];
	if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) {
		++days;
	}
	const int64_t day = std::clamp<int64_t>(p_date.get("day", 1), 1, days);
	const double day_progress = std::isfinite(p_hour) ? std::clamp(p_hour / 24.0, 0.0, 1.0) : 0.0;
	const double fractional_month = double(month - 1) + (double(day - 1) + day_progress) / days;
	const double phase = (fractional_month - SPRING_MIDPOINT_MONTH) / MONTHS_PER_SEASON;
	return weights_at(phase + hemisphere_offset);
}

double SkyClimateNative::get_temperature_offset(const Vector4 &p_offsets, const Vector4 &p_weights) {
	return p_offsets.dot(p_weights);
}

Ref<Resource> SkyClimateNative::sample_weather(int64_t p_season, const Array &p_probabilities, const Ref<RandomNumberGenerator> &p_random) {
	return sample_weather_blended(weights_at(std::clamp<int64_t>(p_season, 0, 3)), p_probabilities, p_random);
}

Ref<Resource> SkyClimateNative::sample_weather_blended(const Vector4 &p_weights, const Array &p_probabilities, const Ref<RandomNumberGenerator> &p_random) {
	ERR_FAIL_COND_V(p_random.is_null(), Ref<Resource>());
	struct Candidate {
		Ref<Resource> weather;
		double weight = 0.0;
	};
	std::vector<Candidate> candidates;
	candidates.reserve(p_probabilities.size());
	double total = 0.0;
	for (int64_t index = 0; index < p_probabilities.size(); ++index) {
		const Ref<Resource> entry = p_probabilities[index];
		if (entry.is_null()) {
			continue;
		}
		const Ref<Resource> weather = entry->get("weather");
		if (weather.is_null()) {
			continue;
		}
		const double weight = profile_weight(entry, p_weights);
		if (weight == 0.0) {
			continue;
		}
		candidates.push_back({ weather, weight });
		total += weight;
	}
	if (candidates.empty() || total <= 0.0) {
		return {};
	}
	double remaining = p_random->randf() * total;
	for (const Candidate &candidate : candidates) {
		remaining -= candidate.weight;
		if (remaining <= 0.0) {
			return candidate.weather;
		}
	}
	return candidates.back().weather;
}

void register_climate_types() {
	ClassDB::register_class<SkyClimateNative>();
}

} // namespace dynamic_sky
