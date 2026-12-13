#include "sky_rig.hpp"

#include "celestial.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/math.hpp>

#include <cmath>

namespace dynamic_sky {

namespace {

constexpr double OBSERVER_SAMPLE_INTERVAL = 0.2;
constexpr double MINIMUM_TEMPERATURE_CHANGE = 0.5;
constexpr double SYNODIC_MONTH_HOURS = 29.53059 * 24.0;

} // namespace

int64_t SkyRigNative::get_time_of_day_minutes() const {
	const double hour = get("time_of_day");
	return std::isfinite(hour) ? int64_t(std::floor(Math::fposmod(hour, 24.0) * 60.0)) : 0;
}

Dictionary SkyRigNative::get_civil_date() const {
	SkyClockNative *clock = get_sky_clock();
	return clock ? clock->civil_date(get_calendar_day_offset()) : Dictionary();
}

bool SkyRigNative::set_calendar_date(int64_t p_year, int64_t p_month, int64_t p_day) {
	SkyClockNative *clock = get_sky_clock();
	int64_t offset = 0;
	if (!clock || bool(get("use_system_time")) || !clock->get_day_offset_for_civil_date(p_year, p_month, p_day, offset)) {
		return false;
	}
	if (offset != get_calendar_day_offset()) {
		set_calendar_day_offset(offset);
		if (is_node_ready() && !Engine::get_singleton()->is_editor_hint()) {
			emit_signal("civil_date_changed", get_civil_date());
		}
	}
	return true;
}

double SkyRigNative::get_simple_lunar_phase() const {
	const double hour = absolute_hour();
	return std::isfinite(hour) ? Math::fposmod(hour, SYNODIC_MONTH_HOURS) / SYNODIC_MONTH_HOURS : 0.0;
}

void SkyRigNative::refresh_kit_weather_profile(const Ref<Resource> &p_profile) {
	SkyWeatherStateNative *weather = get_weather_simulation();
	if (!weather || p_profile.is_null()) {
		return;
	}
	bool affected = weather->refresh_kit_profile(p_profile, p_profile);
	if (p_profile == Ref<Resource>(get("start_weather"))) {
		const Ref<Resource> previous_override = get("_resolved_start_weather");
		set("_resolved_start_weather", Variant());
		if (previous_override.is_valid()) {
			const Ref<Resource> replacement = call("_starting_profile");
			if (replacement.is_valid() && weather->refresh_kit_profile(previous_override, replacement)) {
				affected = true;
			}
		}
	}
	if (!affected) {
		return;
	}
	set("_preview_material_refresh", 0.0);
	refresh_view_weather();
	apply_sky();
	apply_weather_effects(0.0);
}

TypedDictionary<StringName, Variant> SkyRigNative::get_weather_snapshot_at(Vector3 p_position) {
	const Dictionary conditions = get_weather_at(p_position);
	const SkyWeatherStateNative *weather = get_weather_simulation();
	Dictionary profile_weights = weather ? weather->get_profile_weights_at(p_position) : Dictionary();
	if (profile_weights.is_empty()) {
		const Ref<DynamicSkyWeather> fallback = call("_starting_profile");
		if (fallback.is_valid()) {
			profile_weights[fallback] = 1.0;
		}
	}
	Ref<DynamicSkyWeather> profile;
	double maximum_weight = 0.0;
	for (const Variant &key : profile_weights.keys()) {
		const double weight = profile_weights[key];
		if (weight > maximum_weight) {
			maximum_weight = weight;
			profile = key;
		}
	}
	TypedDictionary<StringName, Variant> result;
	result[StringName("conditions")] = conditions;
	result[StringName("temperature_celsius")] = get_clear_temperature() + double(conditions.get(StringName("temperature_offset"), 0.0));
	result[StringName("profile")] = profile;
	result[StringName("profile_weights")] = profile_weights;
	return result;
}

void SkyRigNative::update_gameplay_observers(double p_delta) {
	static const StringName minute_signal("civil_minute_changed");
	static const StringName weather_signal("local_weather_changed");
	static const StringName temperature_signal("local_temperature_changed");
	if (has_connections(minute_signal)) {
		const int64_t minute = get_time_of_day_minutes();
		const int64_t day = get_calendar_day_offset();
		if (minute != gameplay_observed_minute || day != gameplay_observed_day) {
			gameplay_observed_minute = minute;
			gameplay_observed_day = day;
			emit_signal(minute_signal, minute, day);
		}
	} else {
		gameplay_observed_minute = -1;
	}

	const bool observe_weather = has_connections(weather_signal);
	const bool observe_temperature = has_connections(temperature_signal);
	if (!observe_weather) {
		gameplay_weather_initialized = false;
		gameplay_observed_weather.unref();
	}
	if (!observe_temperature) {
		gameplay_temperature_initialized = false;
	}
	if (!observe_weather && !observe_temperature) {
		gameplay_observer_remaining = 0.0;
		return;
	}
	gameplay_observer_remaining -= p_delta;
	if (gameplay_observer_remaining > 0.0) {
		return;
	}
	gameplay_observer_remaining = OBSERVER_SAMPLE_INTERVAL;
	const auto *camera = weather_camera();
	const auto *weather = get_weather_simulation();
	if (!weather || !camera) {
		gameplay_observed_camera = ObjectID();
		return;
	}
	const ObjectID camera_id(camera->get_instance_id());
	const bool changed_camera = gameplay_observed_camera != camera_id;
	gameplay_observed_camera = camera_id;
	if (observe_weather) {
		const Ref<Resource> profile = weather->get_dominant_profile_at(camera->get_global_position());
		if (profile != gameplay_observed_weather || changed_camera || !gameplay_weather_initialized) {
			gameplay_weather_initialized = true;
			gameplay_observed_weather = profile;
			emit_signal(weather_signal, profile);
		}
	}
	if (observe_temperature) {
		const double celsius = get_clear_temperature() + double(weather->get_view().get(StringName("temperature_offset"), 0.0));
		if (changed_camera || !gameplay_temperature_initialized || std::abs(celsius - gameplay_observed_temperature) >= MINIMUM_TEMPERATURE_CHANGE) {
			gameplay_temperature_initialized = true;
			gameplay_observed_temperature = celsius;
			emit_signal(temperature_signal, celsius);
		}
	}
}

} // namespace dynamic_sky
