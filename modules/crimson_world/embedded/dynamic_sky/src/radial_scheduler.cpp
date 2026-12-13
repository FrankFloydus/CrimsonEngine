#include "radial.hpp"

#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr double MINIMUM_WAIT = 0.1;
constexpr int64_t SECONDS_PER_DAY = 86400;
constexpr double GREGORIAN_WINTER_SOLSTICE_OFFSET = -11.0;

int64_t year_start(int64_t p_year) {
	Dictionary date;
	date["year"] = p_year;
	date["month"] = 1;
	date["day"] = 1;
	return Time::get_singleton()->get_unix_time_from_datetime_dict(date);
}

} // namespace

void DynamicSkyRadialStormSpawning::_bind_methods() {
#define BIND_SPAWNING_PROPERTY(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyRadialStormSpawning::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyRadialStormSpawning::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

	BIND_SPAWNING_PROPERTY(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_SPAWNING_PROPERTY(INT, random_seed, PROPERTY_HINT_RANGE, "-1,2147483647,1,or_greater");
	BIND_SPAWNING_PROPERTY(VECTOR2, wait_seconds, PROPERTY_HINT_NONE, "");
	BIND_SPAWNING_PROPERTY(FLOAT, first_wait_multiplier, PROPERTY_HINT_RANGE, "0.0,1.0,0.01,or_greater");

	ADD_GROUP("Travel", "");
	BIND_SPAWNING_PROPERTY(VECTOR2, travel_distances, PROPERTY_HINT_NONE, "");
	BIND_SPAWNING_PROPERTY(FLOAT, direction_variation, PROPERTY_HINT_RANGE, "0.0,360.0,0.1,degrees");
	BIND_SPAWNING_PROPERTY(FLOAT, route_offset, PROPERTY_HINT_RANGE, "0.0,25000.0,1.0,or_greater,suffix:m");
	BIND_SPAWNING_PROPERTY(VECTOR2, lifetime_seconds, PROPERTY_HINT_NONE, "");
	BIND_SPAWNING_PROPERTY(FLOAT, fade_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");

	ADD_GROUP("Footprint", "");
	BIND_SPAWNING_PROPERTY(FLOAT, outer_radius, PROPERTY_HINT_RANGE, "0.01,40000.0,1.0,or_greater,suffix:m");
	BIND_SPAWNING_PROPERTY(FLOAT, inner_radius_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");

	ADD_GROUP("Season", "");
	BIND_SPAWNING_PROPERTY(INT, season_mode, PROPERTY_HINT_ENUM, "Rig Date,Manual");
	BIND_SPAWNING_PROPERTY(FLOAT, manual_season, PROPERTY_HINT_RANGE, "0.0,4.0,0.01");
	BIND_SPAWNING_PROPERTY(INT, season_day_offset, PROPERTY_HINT_NONE, "");
	BIND_SPAWNING_PROPERTY(BOOL, meteorological_seasons, PROPERTY_HINT_NONE, "");
	BIND_SPAWNING_PROPERTY(ARRAY, probabilities, PROPERTY_HINT_ARRAY_TYPE, "DynamicSkyWeatherProbability");

#undef BIND_SPAWNING_PROPERTY

	BIND_ENUM_CONSTANT(RIG_DATE);
	BIND_ENUM_CONSTANT(MANUAL);
}

void SkyRadialStormSchedulerNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("stop"), &SkyRadialStormSchedulerNative::stop);
	ClassDB::bind_method(D_METHOD("advance", "delta", "settings"), &SkyRadialStormSchedulerNative::advance);
	ClassDB::bind_method(D_METHOD("_spawn", "rig", "control_point", "downwind", "season", "scene"), &SkyRadialStormSchedulerNative::spawn);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_season", "settings", "date", "hour", "latitude"), &SkyRadialStormSchedulerNative::get_season);
}

void SkyRadialStormSchedulerNative::stop() {
	settings.unref();
	remaining = 0.0;
}

bool SkyRadialStormSchedulerNative::advance(double p_delta, const Ref<Resource> &p_settings) {
	if (p_settings.is_null() || !bool(p_settings->get("enabled"))) {
		stop();
		return false;
	}
	const int64_t next_seed = p_settings->get("random_seed");
	if (settings != p_settings || configured_seed != next_seed) {
		settings = p_settings;
		configured_seed = next_seed;
		random_state = uint32_t(configured_seed >= 0 ? configured_seed : UtilityFunctions::randi_range(0, 10000));
		remaining = std::max(MINIMUM_WAIT, sample_range(settings->get("wait_seconds")) * std::max(double(settings->get("first_wait_multiplier")), 0.0));
	}
	remaining = std::max(remaining - p_delta, 0.0);
	Node *storm = Object::cast_to<Node>(ObjectDB::get_instance(active_storm));
	return remaining <= 0.000001 && (storm == nullptr || storm->is_queued_for_deletion());
}

Node3D *SkyRadialStormSchedulerNative::spawn(Node3D *p_rig, const Vector3 &p_control_point, const Vector2 &p_downwind, int p_season, const Ref<PackedScene> &p_scene) {
	if (settings.is_null() || !p_rig || p_scene.is_null()) {
		return nullptr;
	}

	// Unreal +Z yaw becomes negative Godot Y yaw under the comparison coordinate conversion.
	const Vector2 direction = p_downwind.is_zero_approx() ? Vector2(0, 1) : p_downwind.normalized();
	const double heading_variation = Math::deg_to_rad((random_fraction() - 0.5) * double(settings->get("direction_variation")));
	const Vector3 up(0, 1, 0);
	const Vector3 upwind = Vector3(-direction.x, 0.0, -direction.y).rotated(up, -heading_variation);
	const double azimuth = random_fraction() * Math::TAU;
	const Vector3 offset = Vector3(0, 0, -1).rotated(up, -azimuth) * std::max(double(settings->get("route_offset")), 0.0);
	const Vector3 origin = p_control_point + offset;
	const double lifetime = std::max(MINIMUM_WAIT, sample_range(settings->get("lifetime_seconds")));
	const Ref<Resource> profile = sample_weather(settings->get("probabilities"), p_season);
	remaining = std::max(MINIMUM_WAIT, lifetime + sample_range(settings->get("wait_seconds")));
	if (profile.is_null()) {
		return nullptr;
	}

	Node *instance = p_scene->instantiate();
	Node3D *storm = Object::cast_to<Node3D>(instance);
	if (storm == nullptr || !storm->has_method("move_over_time") || !storm->has_method("fade_in")) {
		if (instance != nullptr) {
			memdelete(instance);
		}
		return nullptr;
	}
	const double fade = lifetime * std::clamp(double(settings->get("fade_fraction")), 0.0, 1.0) * 0.5;
	const Vector2 travel_distances = settings->get("travel_distances");
	storm->set("weather", profile);
	storm->set("outer_radius", std::max(double(settings->get("outer_radius")), 0.01));
	storm->set("inner_radius_fraction", settings->get("inner_radius_fraction"));
	storm->set("storm_alpha", fade > 0.0 ? 0.0 : 1.0);
	storm->set_as_top_level(true);
	storm->set_position(origin + upwind * std::max(travel_distances.x, real_t(0.0)));
	p_rig->add_child(storm);
	const Vector3 end = origin - upwind * std::max(travel_distances.y, real_t(0.0));
	storm->call("fade_in", fade);
	storm->call("move_over_time", end, lifetime, fade);
	active_storm = ObjectID(storm->get_instance_id());
	return storm;
}

int SkyRadialStormSchedulerNative::get_season(const Ref<Resource> &p_settings, const Dictionary &p_date, double p_hour, double p_latitude) {
	if (p_settings.is_null()) {
		return 0;
	}
	double phase = p_settings->get("manual_season");
	if (int(p_settings->get("season_mode")) == DynamicSkyRadialStormSpawning::RIG_DATE && p_date.has("year")) {
		const int64_t year = p_date["year"];
		const int64_t start = year_start(year);
		const double days_in_year = double(year_start(year + 1) - start) / SECONDS_PER_DAY;
		const double day = double(Time::get_singleton()->get_unix_time_from_datetime_dict(p_date) - start) / SECONDS_PER_DAY;
		const double meteorological_shift = bool(p_settings->get("meteorological_seasons")) ? days_in_year / 18.0 : 0.0;
		const double offset = double(p_settings->get("season_day_offset")) + 1.0 - GREGORIAN_WINTER_SOLSTICE_OFFSET;
		const double hemisphere = p_latitude > 0.0 ? 3.0 : 5.0;
		phase = (day + p_hour / 24.0 + offset + meteorological_shift) / (days_in_year / 4.0) + 3.5 + hemisphere;
	}
	return std::isfinite(phase) ? int(Math::fposmod(std::round(phase), 4.0)) : 0;
}

Ref<Resource> SkyRadialStormSchedulerNative::sample_weather(const Array &p_probabilities, int p_season) {
	double total = 0.0;
	for (int64_t index = 0; index < p_probabilities.size(); ++index) {
		const Ref<Resource> entry = p_probabilities[index];
		if (entry.is_valid() && Ref<Resource>(entry->get("weather")).is_valid()) {
			total += double(entry->call("weight_for", p_season));
		}
	}
	double weight_remaining = random_fraction() * total;
	for (int64_t index = 0; index < p_probabilities.size(); ++index) {
		const Ref<Resource> entry = p_probabilities[index];
		if (entry.is_null()) {
			continue;
		}
		const Ref<Resource> weather = entry->get("weather");
		if (weather.is_null()) {
			continue;
		}
		const double weight = entry->call("weight_for", p_season);
		if (weight <= 0.0) {
			continue;
		}
		weight_remaining -= weight;
		if (weight_remaining <= 0.0) {
			return weather;
		}
	}
	return {};
}

double SkyRadialStormSchedulerNative::sample_range(const Vector2 &p_limits) {
	const double low = std::max(double(std::min(p_limits.x, p_limits.y)), 0.0);
	const double high = std::max(double(std::max(p_limits.x, p_limits.y)), 0.0);
	return Math::lerp(low, high, random_fraction());
}

double SkyRadialStormSchedulerNative::random_fraction() {
	// Unsigned overflow matches the 32-bit stream and high 23 fraction bits of FRandomStream.
	random_state = random_state * 196314165u + 907633515u;
	return double(random_state >> 9) / 8388608.0;
}

void register_radial_types() {
	ClassDB::register_class<DynamicSkyRadialStormSpawning>();
	ClassDB::register_class<SkyRadialStormSchedulerNative>();
}

} // namespace dynamic_sky
