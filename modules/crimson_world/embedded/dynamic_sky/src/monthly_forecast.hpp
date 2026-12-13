#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace godot {
class Dictionary;
class PackedFloat64Array;
} // namespace godot

namespace dynamic_sky {

class MonthlyForecast {
public:
	struct Date {
		int64_t year = 0;
		int month = 0;
		int day = 0;
	};

	struct Phase {
		double low = 0.0;
		double mid = 0.0;
		double high = 0.0;
		std::array<double, 3> weights{ 1.0, 1.0, 1.0 };
	};

	// Civil-time anchors at 02:00, 06:00, 14:00, and 20:00, in that order.
	using Month = std::array<Phase, 4>;
	using Months = std::array<Month, 12>;

	// Maps a uniform sample into the low, middle, and high percentile bands.
	static double get_weighted_percentile(const std::array<double, 3> &p_weights, double p_unit_sample);
	static double sample_temperature(const Months &p_months, Date p_date, double p_hour, uint64_t p_seed);
	static double sample_temperature(const Months &p_months, const godot::Dictionary &p_date, double p_hour, uint64_t p_seed);
	static int sample_weighted_index(const double *p_weights, std::size_t p_count, Date p_date, uint64_t p_seed);
	static int sample_weighted_index(const godot::PackedFloat64Array &p_weights, const godot::Dictionary &p_date, uint64_t p_seed);
};

} // namespace dynamic_sky
