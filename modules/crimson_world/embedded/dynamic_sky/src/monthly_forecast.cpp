#include "monthly_forecast.hpp"

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace dynamic_sky {

namespace {

constexpr std::array<int, 12> DAYS_IN_MONTH{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
constexpr std::array<double, 4> PHASE_HOURS{ 2.0, 6.0, 14.0, 20.0 };
constexpr double HOURS_PER_DAY = 24.0;
constexpr uint64_t TEMPERATURE_STREAM = 0x80eab5d126928f9b;
constexpr uint64_t WEATHER_STREAM = 0x56031be8f9b1328d;

int month_length(int64_t p_year, int p_month) {
	const bool leap_year = p_year % 4 == 0 && (p_year % 100 != 0 || p_year % 400 == 0);
	return DAYS_IN_MONTH[p_month - 1] + int(p_month == 2 && leap_year);
}

bool valid_date(MonthlyForecast::Date p_date) {
	return p_date.year != std::numeric_limits<int64_t>::min() && p_date.year != std::numeric_limits<int64_t>::max() &&
			p_date.month >= 1 && p_date.month <= int(DAYS_IN_MONTH.size()) && p_date.day >= 1 &&
			p_date.day <= month_length(p_date.year, p_date.month);
}

MonthlyForecast::Date unpack_date(const godot::Dictionary &p_date) {
	const godot::Variant year = p_date.get("year", godot::Variant());
	const godot::Variant month = p_date.get("month", godot::Variant());
	const godot::Variant day = p_date.get("day", godot::Variant());
	if (year.get_type() != godot::Variant::INT || month.get_type() != godot::Variant::INT || day.get_type() != godot::Variant::INT ||
			int64_t(month) < 1 || int64_t(month) > 12 || int64_t(day) < 1 || int64_t(day) > 31) {
		return {};
	}
	return { int64_t(year), int(month), int(day) };
}

MonthlyForecast::Date previous_day(MonthlyForecast::Date p_date) {
	if (--p_date.day == 0) {
		if (--p_date.month == 0) {
			p_date.month = 12;
			--p_date.year;
		}
		p_date.day = month_length(p_date.year, p_date.month);
	}
	return p_date;
}

MonthlyForecast::Date next_day(MonthlyForecast::Date p_date) {
	if (++p_date.day > month_length(p_date.year, p_date.month)) {
		p_date.day = 1;
		if (++p_date.month > int(DAYS_IN_MONTH.size())) {
			p_date.month = 1;
			++p_date.year;
		}
	}
	return p_date;
}

// SplitMix64's mixer gives a reproducible daily draw without shared RNG state.
uint64_t mix_bits(uint64_t p_value) {
	p_value = (p_value ^ (p_value >> 30)) * 0xbf58476d1ce4e5b9ull;
	p_value = (p_value ^ (p_value >> 27)) * 0x94d049bb133111ebull;
	return p_value ^ (p_value >> 31);
}

double daily_sample(MonthlyForecast::Date p_date, uint64_t p_seed, uint64_t p_stream) {
	const uint64_t civil_date = mix_bits(uint64_t(p_date.year) + 0x9e3779b97f4a7c15ull) ^ uint64_t(p_date.month * 32 + p_date.day);
	return double(mix_bits(p_seed ^ p_stream ^ civil_date) >> 11) * 0x1.0p-53;
}

double positive_weight(double p_weight) {
	return std::isfinite(p_weight) && p_weight > 0.0 ? p_weight : 0.0;
}

double largest_weight(const double *p_weights, std::size_t p_count) {
	double largest = 0.0;
	for (std::size_t i = 0; i < p_count; ++i) {
		largest = std::max(largest, positive_weight(p_weights[i]));
	}
	return largest;
}

double interpolate(double p_from, double p_to, double p_fraction) {
	return (1.0 - p_fraction) * p_from + p_fraction * p_to;
}

double phase_temperature(const MonthlyForecast::Months &p_months, MonthlyForecast::Date p_date, std::size_t p_phase, double p_unit_sample) {
	const MonthlyForecast::Phase &phase = p_months[p_date.month - 1][p_phase];
	const double percentile = MonthlyForecast::get_weighted_percentile(phase.weights, p_unit_sample);
	if (percentile < 0.5) {
		return interpolate(phase.low, phase.mid, percentile * 2.0);
	}
	return interpolate(phase.mid, phase.high, (percentile - 0.5) * 2.0);
}

double smooth_interpolation(double p_from, double p_to, double p_offset, double p_duration) {
	const double fraction = p_offset / p_duration;
	return interpolate(p_from, p_to, fraction * fraction * (3.0 - 2.0 * fraction));
}

} // namespace

double MonthlyForecast::get_weighted_percentile(const std::array<double, 3> &p_weights, double p_unit_sample) {
	const double largest = largest_weight(p_weights.data(), p_weights.size());
	if (largest == 0.0 || !std::isfinite(p_unit_sample)) {
		return 0.5;
	}
	const std::array<double, 3> scaled{
		positive_weight(p_weights[0]) / largest,
		positive_weight(p_weights[1]) / largest,
		positive_weight(p_weights[2]) / largest,
	};
	double draw = std::clamp(p_unit_sample, 0.0, std::nextafter(1.0, 0.0)) * (scaled[0] + scaled[1] + scaled[2]);
	std::size_t last_band = 0;
	for (std::size_t i = 0; i < scaled.size(); ++i) {
		if (scaled[i] > 0.0) {
			last_band = i;
			if (draw < scaled[i]) {
				return (double(i) + draw / scaled[i]) / double(scaled.size());
			}
			draw -= scaled[i];
		}
	}
	return double(last_band + 1) / double(scaled.size());
}

double MonthlyForecast::sample_temperature(const Months &p_months, Date p_date, double p_hour, uint64_t p_seed) {
	if (!valid_date(p_date) || !std::isfinite(p_hour) || p_hour < 0.0 || p_hour > HOURS_PER_DAY) {
		return std::numeric_limits<double>::quiet_NaN();
	}

	const double draw = daily_sample(p_date, p_seed, TEMPERATURE_STREAM);
	const double overnight_duration = HOURS_PER_DAY - PHASE_HOURS.back() + PHASE_HOURS.front();
	if (p_hour < PHASE_HOURS.front()) {
		const Date yesterday = previous_day(p_date);
		const double from = phase_temperature(p_months, yesterday, PHASE_HOURS.size() - 1, daily_sample(yesterday, p_seed, TEMPERATURE_STREAM));
		const double to = phase_temperature(p_months, p_date, 0, draw);
		return smooth_interpolation(from, to, p_hour + HOURS_PER_DAY - PHASE_HOURS.back(), overnight_duration);
	}
	for (std::size_t i = 1; i < PHASE_HOURS.size(); ++i) {
		if (p_hour < PHASE_HOURS[i]) {
			const double from = phase_temperature(p_months, p_date, i - 1, draw);
			const double to = phase_temperature(p_months, p_date, i, draw);
			return smooth_interpolation(from, to, p_hour - PHASE_HOURS[i - 1], PHASE_HOURS[i] - PHASE_HOURS[i - 1]);
		}
	}

	const Date tomorrow = next_day(p_date);
	const double from = phase_temperature(p_months, p_date, PHASE_HOURS.size() - 1, draw);
	const double to = phase_temperature(p_months, tomorrow, 0, daily_sample(tomorrow, p_seed, TEMPERATURE_STREAM));
	return smooth_interpolation(from, to, p_hour - PHASE_HOURS.back(), overnight_duration);
}

double MonthlyForecast::sample_temperature(const Months &p_months, const godot::Dictionary &p_date, double p_hour, uint64_t p_seed) {
	return sample_temperature(p_months, unpack_date(p_date), p_hour, p_seed);
}

int MonthlyForecast::sample_weighted_index(const double *p_weights, std::size_t p_count, Date p_date, uint64_t p_seed) {
	if (p_weights == nullptr || p_count == 0 || p_count > std::size_t(std::numeric_limits<int>::max()) || !valid_date(p_date)) {
		return -1;
	}
	const double largest = largest_weight(p_weights, p_count);
	if (largest == 0.0) {
		return -1;
	}
	// Scale by the largest weight so arbitrary finite relative weights cannot overflow.
	double total = 0.0;
	for (std::size_t i = 0; i < p_count; ++i) {
		total += positive_weight(p_weights[i]) / largest;
	}
	double draw = daily_sample(p_date, p_seed, WEATHER_STREAM) * total;
	int last_index = -1;
	for (std::size_t i = 0; i < p_count; ++i) {
		const double weight = positive_weight(p_weights[i]) / largest;
		if (weight > 0.0) {
			last_index = int(i);
			if (draw < weight) {
				return last_index;
			}
			draw -= weight;
		}
	}
	return last_index;
}

int MonthlyForecast::sample_weighted_index(const godot::PackedFloat64Array &p_weights, const godot::Dictionary &p_date, uint64_t p_seed) {
	return sample_weighted_index(p_weights.ptr(), std::size_t(p_weights.size()), unpack_date(p_date), p_seed);
}

} // namespace dynamic_sky
