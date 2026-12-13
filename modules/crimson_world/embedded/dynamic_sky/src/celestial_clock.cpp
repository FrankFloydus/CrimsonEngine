#include "celestial.hpp"

#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr double HOURS_PER_DAY = 24.0;
constexpr int64_t SECONDS_PER_DAY = 86400;
constexpr double SUN_SAMPLE_HOURS = 1.0 / 12.0;
constexpr double MAX_WALL_STEP_HOURS = 1.0 / 12.0;
constexpr double HOUR_EPSILON = 0.00000001;
constexpr int ROOT_ITERATIONS = 18;
constexpr std::array<int, 12> MONTH_DAYS{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

int64_t simulation_origin_day() {
	static const int64_t epoch = Time::get_singleton()->get_unix_time_from_datetime_string("0000-01-01") / SECONDS_PER_DAY;
	return epoch;
}

Dictionary date_at_day(int64_t p_civil_day) {
	const Dictionary date = Time::get_singleton()->get_date_dict_from_unix_time(p_civil_day * SECONDS_PER_DAY);
	Dictionary result;
	result[StringName("year")] = date["year"];
	result[StringName("month")] = date["month"];
	result[StringName("day")] = date["day"];
	return result;
}

double sun_crossing(double p_start, double p_end, double p_start_height, const Callable &p_sample) {
	for (int iteration = 0; iteration < ROOT_ITERATIONS; ++iteration) {
		const double middle = (p_start + p_end) * 0.5;
		const double middle_height = p_sample.call(middle);
		if ((middle_height >= 0.0) == (p_start_height >= 0.0)) {
			p_start = middle;
		} else {
			p_end = middle;
		}
	}
	return (p_start + p_end) * 0.5;
}

} // namespace

void DynamicSkyClockSettings::_bind_methods() {
#define BIND_CLOCK_SETTING(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyClockSettings::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyClockSettings::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

	constexpr const char *DURATION_RANGE = "0,3600,1,or_greater,suffix:s";
	constexpr const char *HOUR_RANGE = "0,24,0.01,suffix:h";
	BIND_CLOCK_SETTING(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_CLOCK_SETTING(FLOAT, day_length_seconds, PROPERTY_HINT_RANGE, DURATION_RANGE);
	BIND_CLOCK_SETTING(FLOAT, night_length_seconds, PROPERTY_HINT_RANGE, DURATION_RANGE);
	BIND_CLOCK_SETTING(FLOAT, dawn_hour, PROPERTY_HINT_RANGE, HOUR_RANGE);
	BIND_CLOCK_SETTING(FLOAT, dusk_hour, PROPERTY_HINT_RANGE, HOUR_RANGE);
	BIND_CLOCK_SETTING(FLOAT, time_speed, PROPERTY_HINT_RANGE, String::utf8("0,20,0.01,or_greater,suffix:×"));

#undef BIND_CLOCK_SETTING
}

void DynamicSkyClockSettings::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	emit_changed();
}

void DynamicSkyClockSettings::set_day_length_seconds(double p_seconds) {
	day_length_seconds = std::isfinite(p_seconds) ? std::max(p_seconds, 0.0) : 0.0;
	emit_changed();
}

void DynamicSkyClockSettings::set_night_length_seconds(double p_seconds) {
	night_length_seconds = std::isfinite(p_seconds) ? std::max(p_seconds, 0.0) : 0.0;
	emit_changed();
}

void DynamicSkyClockSettings::set_dawn_hour(double p_hour) {
	dawn_hour = std::isfinite(p_hour) ? std::clamp(p_hour, 0.0, HOURS_PER_DAY) : 6.0;
	emit_changed();
}

void DynamicSkyClockSettings::set_dusk_hour(double p_hour) {
	dusk_hour = std::isfinite(p_hour) ? std::clamp(p_hour, 0.0, HOURS_PER_DAY) : 18.0;
	emit_changed();
}

void DynamicSkyClockSettings::set_time_speed(double p_speed) {
	time_speed = std::isfinite(p_speed) ? std::max(p_speed, 0.0) : 1.0;
	emit_changed();
}

void SkyClockNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("advance_simulation", "absolute_hour", "delta", "settings"), &SkyClockNative::advance_simulation);
	ClassDB::bind_method(D_METHOD("simple_sun_hour", "hour", "settings"), &SkyClockNative::simple_sun_hour);
	ClassDB::bind_method(D_METHOD("system_sample", "astronomy", "unix_seconds", "local_offset_minutes"), &SkyClockNative::system_sample, DEFVAL(Variant()), DEFVAL(Math::NaN), DEFVAL(Math::NaN));
	ClassDB::bind_method(D_METHOD("reset", "day_offset", "hour", "astronomy", "wall_clock"), &SkyClockNative::reset, DEFVAL(Variant()), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("advance", "day_offset", "hour", "sun_height_at", "wall_clock"), &SkyClockNative::advance, DEFVAL(Callable()), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("civil_date", "day_offset"), &SkyClockNative::civil_date, DEFVAL(0));
}

double SkyClockNative::advance_simulation(double p_absolute_hour, double p_delta, const Ref<DynamicSkyClockSettings> &p_settings) const {
	if (p_settings.is_null() || !p_settings->get_enabled() || !std::isfinite(p_absolute_hour)) {
		return p_absolute_hour;
	}
	const double elapsed_seconds = p_delta * p_settings->get_time_speed();
	const double dawn_hour = p_settings->get_dawn_hour();
	const double day_hours = Math::fposmod(p_settings->get_dusk_hour() - dawn_hour, HOURS_PER_DAY);
	if (elapsed_seconds <= 0.0 || !std::isfinite(elapsed_seconds) || day_hours == 0.0) {
		return p_absolute_hour;
	}
	const double night_hours = HOURS_PER_DAY - day_hours;
	const double phase = Math::fposmod(p_absolute_hour - dawn_hour, HOURS_PER_DAY);
	const double cycle_start = p_absolute_hour - phase;
	const double day_seconds = p_settings->get_day_length_seconds();
	const double night_seconds = p_settings->get_night_length_seconds();

	if (day_seconds == 0.0 || night_seconds == 0.0) {
		// A zero-duration phase holds the time when the clock reaches its boundary.
		const bool is_day = phase < day_hours;
		const double duration = is_day ? day_seconds : night_seconds;
		if (duration == 0.0) {
			return p_absolute_hour;
		}
		const double span = is_day ? day_hours : night_hours;
		const double phase_end = is_day ? day_hours : HOURS_PER_DAY;
		return cycle_start + std::min(phase + elapsed_seconds / duration * span, phase_end);
	}

	const double seconds_from_dawn = phase < day_hours
			? phase / day_hours * day_seconds
			: day_seconds + (phase - day_hours) / night_hours * night_seconds;
	const double cycle_seconds = day_seconds + night_seconds;
	const double next_seconds = seconds_from_dawn + elapsed_seconds;
	if (!std::isfinite(next_seconds) || !std::isfinite(cycle_seconds)) {
		return p_absolute_hour;
	}
	const double cycles = std::floor(next_seconds / cycle_seconds);
	const double cycle_phase = Math::fposmod(next_seconds, cycle_seconds);
	const double next_hour = cycle_phase < day_seconds
			? cycle_phase / day_seconds * day_hours
			: day_hours + (cycle_phase - day_seconds) / night_seconds * night_hours;
	return std::max(p_absolute_hour, cycle_start + cycles * HOURS_PER_DAY + next_hour);
}

double SkyClockNative::simple_sun_hour(double p_hour, const Ref<DynamicSkyClockSettings> &p_settings) const {
	const double civil_hour = Math::fposmod(p_hour, HOURS_PER_DAY);
	if (p_settings.is_null() || !p_settings->get_enabled()) {
		return civil_hour;
	}
	const double dawn_hour = p_settings->get_dawn_hour();
	const double day_hours = Math::fposmod(p_settings->get_dusk_hour() - dawn_hour, HOURS_PER_DAY);
	if (day_hours == 0.0) {
		return civil_hour;
	}
	const double phase = Math::fposmod(civil_hour - dawn_hour, HOURS_PER_DAY);
	if (phase < day_hours) {
		return 6.0 + phase / day_hours * 12.0;
	}
	return Math::fposmod(18.0 + (phase - day_hours) / (HOURS_PER_DAY - day_hours) * 12.0, HOURS_PER_DAY);
}

Dictionary SkyClockNative::system_sample(const Ref<SkyAstronomyNative> &p_astronomy, double p_unix_seconds, double p_local_offset_minutes) {
	Time *time = Time::get_singleton();
	if (std::isnan(p_unix_seconds)) {
		p_unix_seconds = time->get_unix_time_from_system();
	}
	double offset_minutes = p_local_offset_minutes;
	if (p_astronomy.is_valid()) {
		offset_minutes = p_astronomy->get_utc_offset_hours() * 60.0;
	} else if (std::isnan(offset_minutes)) {
		offset_minutes = time->get_time_zone_from_system()["bias"];
	}
	const double civil_seconds = p_unix_seconds + offset_minutes * 60.0;
	if (!std::isfinite(civil_seconds) || std::abs(civil_seconds) >= double(INT64_MAX)) {
		return {};
	}
	const int64_t civil_day = int64_t(std::floor(civil_seconds / SECONDS_PER_DAY));
	if (p_astronomy.is_null() && !has_local_origin) {
		local_origin_day = civil_day;
		has_local_origin = true;
	}
	Dictionary result;
	result[StringName("hour")] = (civil_seconds - double(civil_day) * SECONDS_PER_DAY) / 3600.0;
	const int64_t wall_origin = p_astronomy.is_valid() ? origin_day(p_astronomy) : local_origin_day;
	result[StringName("day_offset")] = civil_day - wall_origin;
	result[StringName("date")] = date_at_day(civil_day);
	return result;
}

void SkyClockNative::reset(int64_t p_day_offset, double p_hour, const Ref<SkyAstronomyNative> &p_astronomy, bool p_wall_clock) {
	astronomy = p_astronomy;
	wall_clock_active = p_wall_clock;
	origin_day(astronomy);
	previous_hour = double(p_day_offset) * HOURS_PER_DAY + p_hour;
	furthest_hour = previous_hour;
	started = std::isfinite(previous_hour);
}

TypedArray<Dictionary> SkyClockNative::advance(int64_t p_day_offset, double p_hour, const Callable &p_sun_height_at, bool p_wall_clock) {
	TypedArray<Dictionary> events;
	const double current_hour = double(p_day_offset) * HOURS_PER_DAY + p_hour;
	if (!std::isfinite(current_hour)) {
		return events;
	}
	if (!started) {
		reset(p_day_offset, p_hour, astronomy, p_wall_clock);
		return events;
	}
	const double elapsed = current_hour - previous_hour;
	previous_hour = current_hour;
	if (elapsed <= 0.0) {
		return events;
	}
	double cursor = furthest_hour;
	furthest_hour = std::max(furthest_hour, current_hour);
	if (cursor >= current_hour || (p_wall_clock && elapsed > MAX_WALL_STEP_HOURS)) {
		return events;
	}

	const bool sample_sun = p_sun_height_at.is_valid();
	double sun_height = sample_sun ? double(p_sun_height_at.call(cursor)) : Math::NaN;
	while (cursor < current_hour) {
		const double next_boundary = (std::floor(cursor / SUN_SAMPLE_HOURS) + 1.0) * SUN_SAMPLE_HOURS;
		const double next_sample = std::min(current_hour, std::max(next_boundary, cursor + HOUR_EPSILON));
		if (next_sample <= cursor) {
			break;
		}
		if (sample_sun) {
			const double next_height = p_sun_height_at.call(next_sample);
			if (std::isfinite(sun_height) && std::isfinite(next_height)) {
				if (sun_height < 0.0 && next_height >= 0.0) {
					events.append(event("sunrise", sun_crossing(cursor, next_sample, sun_height, p_sun_height_at)));
				} else if (sun_height > 0.0 && next_height <= 0.0) {
					events.append(event("sunset", sun_crossing(cursor, next_sample, sun_height, p_sun_height_at)));
				}
			}
			sun_height = next_height;
		}
		const double boundary_hour = std::floor(next_sample + HOUR_EPSILON);
		if (boundary_hour > std::floor(cursor + HOUR_EPSILON)) {
			if (Math::fposmod(boundary_hour, HOURS_PER_DAY) == 0.0) {
				events.append(event("midnight", boundary_hour));
				events.append(event("date_changed", boundary_hour));
			}
			events.append(event("hourly", boundary_hour));
		}
		cursor = next_sample;
	}
	return events;
}

Dictionary SkyClockNative::civil_date(int64_t p_day_offset) {
	return date_at_day(origin_day(astronomy) + p_day_offset);
}

bool SkyClockNative::get_day_offset_for_civil_date(int64_t p_year, int64_t p_month, int64_t p_day, int64_t &r_offset) {
	if (p_year < 0 || p_year > 9999 || p_month < 1 || p_month > 12 || p_day < 1) {
		return false;
	}
	const bool leap = p_year % 4 == 0 && (p_year % 100 != 0 || p_year % 400 == 0);
	if (p_day > MONTH_DAYS[p_month - 1] + (p_month == 2 && leap ? 1 : 0)) {
		return false;
	}
	Dictionary date;
	date["year"] = p_year;
	date["month"] = p_month;
	date["day"] = p_day;
	const int64_t civil_day = Time::get_singleton()->get_unix_time_from_datetime_dict(date) / SECONDS_PER_DAY;
	r_offset = civil_day - origin_day(astronomy);
	return true;
}

Dictionary SkyClockNative::event(const StringName &p_type, double p_absolute_hour) {
	const int64_t day_offset = int64_t(std::floor(p_absolute_hour / HOURS_PER_DAY));
	Dictionary result;
	result[StringName("type")] = p_type;
	result[StringName("absolute_hour")] = p_absolute_hour;
	result[StringName("hour")] = Math::fposmod(p_absolute_hour, HOURS_PER_DAY);
	result[StringName("day_offset")] = day_offset;
	result[StringName("date")] = civil_date(day_offset);
	return result;
}

int64_t SkyClockNative::origin_day(const Ref<SkyAstronomyNative> &p_astronomy) {
	if (p_astronomy.is_valid()) {
		return p_astronomy->civil_midnight_unix() / SECONDS_PER_DAY;
	}
	if (!wall_clock_active) {
		return simulation_origin_day();
	}
	if (!has_local_origin) {
		Time *time = Time::get_singleton();
		local_origin_day = time->get_unix_time_from_datetime_dict(time->get_date_dict_from_system()) / SECONDS_PER_DAY;
		has_local_origin = true;
	}
	return local_origin_day;
}

} // namespace dynamic_sky
