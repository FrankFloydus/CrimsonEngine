#include "weather_state.hpp"

#include "spatial_weather.hpp"

#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

DynamicSkyWeatherZone *get_region(ObjectID p_id) {
	auto *zone = Object::cast_to<DynamicSkyWeatherZone>(ObjectDB::get_instance(p_id));
	return zone && zone->is_inside_tree() && !Object::cast_to<DynamicSkyRadialStorm>(zone) ? zone : nullptr;
}

bool should_change_weather(const DynamicSkyClimate &p_climate, const Ref<RandomNumberGenerator> &p_random,
		double p_delta, double p_hour, double p_step, double &r_remaining) {
	switch (p_climate.get_schedule()) {
		case DynamicSkyClimate::REAL_SECONDS:
			if (p_delta <= 0.0) {
				return false;
			}
			if (r_remaining <= 0.0) {
				r_remaining = p_climate.sample_interval(p_random);
			}
			r_remaining -= p_delta;
			return r_remaining <= 0.0;
		case DynamicSkyClimate::SIMULATED_HOUR:
			return std::floor(p_hour) != std::floor(p_hour + p_step);
		case DynamicSkyClimate::SIMULATED_DAY:
			return std::floor(p_hour / 24.0) != std::floor((p_hour + p_step) / 24.0);
	}
	return false;
}

} // namespace

int64_t SkyWeatherStateNative::calendar_date_key(const Dictionary &p_date) {
	if (p_date.is_empty()) {
		return 0;
	}
	return int64_t(p_date.get("year", 0)) * 512 + int64_t(p_date.get("month", 0)) * 32 + int64_t(p_date.get("day", 0));
}

bool SkyWeatherStateNative::has_regional_climates() const {
	for (ObjectID id : zone_ids) {
		const DynamicSkyWeatherZone *zone = get_region(id);
		if (zone && zone->get_enabled() && zone->get_climate().is_valid()) {
			return true;
		}
	}
	return !regional_climates.empty();
}

void SkyWeatherStateNative::advance_zone_climates(double p_delta, double p_hour, double p_step, const Dictionary &p_date,
		double p_latitude, const Dictionary &p_forecast_date, double p_legacy_temperature, double p_global_seasonal_offset,
		double p_global_monthly_temperature, bool p_editor) {
	for (auto it = regional_climates.begin(); it != regional_climates.end();) {
		const DynamicSkyWeatherZone *zone = get_region(ObjectID(it->first));
		if (!zone || !zone->get_enabled() || zone->get_climate().is_null()) {
			it = regional_climates.erase(it);
		} else {
			++it;
		}
	}
	const double civil_hour = Math::fposmod(p_hour + p_step, 24.0);
	const int64_t forecast_day = calendar_date_key(p_forecast_date);
	for (ObjectID zone_id : zone_ids) {
		const DynamicSkyWeatherZone *zone = get_region(zone_id);
		const Ref<DynamicSkyClimate> climate = zone && zone->get_enabled() ? zone->get_climate() : Ref<DynamicSkyClimate>();
		if (climate.is_null()) {
			continue;
		}
		RegionalSimulation &simulation = regional_climates[uint64_t(zone_id)];
		const bool automatic = climate->get_automatic_weather_enabled();
		const bool changed_climate = simulation.climate != Ref<Resource>(climate) || simulation.automatic != automatic;
		if (changed_climate) {
			simulation = RegionalSimulation();
			simulation.climate = climate;
			simulation.automatic = automatic;
			simulation.random.instantiate();
		}
		const Vector4 weights = climate->get_season_weights(p_date, civil_hour, p_latitude);
		const bool has_forecast = climate->has_monthly_forecast();
		const double monthly = has_forecast ? climate->get_monthly_temperature(p_forecast_date, civil_hour) : Math::NaN;
		simulation.monthly_temperature = std::isfinite(monthly);
		const double seasonal = climate->get_temperature_offset(weights);
		if (simulation.monthly_temperature || global_monthly_temperature) {
			const double local_clear = simulation.monthly_temperature ? monthly : p_legacy_temperature + seasonal;
			const double global_clear = global_monthly_temperature ? p_global_monthly_temperature : p_legacy_temperature + p_global_seasonal_offset;
			simulation.temperature_offset = local_clear - global_clear;
		} else {
			simulation.temperature_offset = seasonal - p_global_seasonal_offset;
		}
		if (!automatic) {
			continue;
		}
		if (simulation.weather.is_valid() && !p_editor) {
			simulation.weather->advance_native(p_delta);
		}
		Ref<Resource> profile;
		bool return_to_legacy = false;
		if (has_forecast && forecast_day != 0) {
			if (changed_climate || simulation.monthly_day != forecast_day) {
				const Ref<Resource> previous = simulation.monthly_weather;
				simulation.monthly_day = forecast_day;
				simulation.monthly_weather = climate->get_monthly_weather(p_forecast_date);
				profile = simulation.monthly_weather;
				return_to_legacy = previous.is_valid() && profile.is_null();
			} else if (simulation.monthly_weather.is_valid()) {
				continue;
			}
		} else if (simulation.monthly_weather.is_valid()) {
			return_to_legacy = true;
			simulation.monthly_day = 0;
			simulation.monthly_weather.unref();
		}
		if (profile.is_null()) {
			const bool scheduled = !p_editor && should_change_weather(*climate.ptr(), simulation.random, p_delta, p_hour, Math::max(p_step, 0.0),
					simulation.schedule_remaining);
			if (!changed_climate && !scheduled && !p_editor && !return_to_legacy) {
				continue;
			}
			if (p_editor) {
				simulation.random->set_seed(uint64_t(zone_id));
			}
			profile = climate->sample_weather_blended(weights, simulation.random);
		}
		if (profile.is_null()) {
			simulation.weather.unref();
			continue;
		}
		if (simulation.weather.is_null()) {
			simulation.weather.instantiate();
		}
		if (simulation.monthly_weather.is_valid() && simulation.weather->get_current_profile() == profile) {
			continue;
		}
		if (changed_climate || p_editor || ((simulation.monthly_weather.is_valid() || return_to_legacy) && (p_delta <= 0.0 || p_step < 0.0)) || simulation.weather->get_current().is_empty() || climate->get_blend_seconds() <= 0.0) {
			simulation.weather->apply(profile);
		} else {
			simulation.weather->blend_to(profile, climate->get_blend_seconds());
		}
	}
}

void SkyWeatherStateNative::capture_starting_conditions() {
	if (starting_weather.is_empty()) {
		starting_weather = current.duplicate();
	}
	for (auto it = starting_zone_weather.begin(); it != starting_zone_weather.end();) {
		if (!get_region(ObjectID(it->first))) {
			it = starting_zone_weather.erase(it);
		} else {
			++it;
		}
	}
	for (ObjectID id : zone_ids) {
		const DynamicSkyWeatherZone *zone = get_region(id);
		if (!zone || starting_zone_weather.find(uint64_t(id)) != starting_zone_weather.end()) {
			continue;
		}
		const auto simulation = regional_climates.find(uint64_t(id));
		if (simulation != regional_climates.end() && simulation->second.weather.is_valid()) {
			starting_zone_weather.emplace(uint64_t(id), simulation->second.weather->get_current().duplicate());
		} else {
			const Ref<DynamicSkyWeather> profile = zone->get_weather();
			starting_zone_weather.emplace(uint64_t(id), profile.is_valid() ? profile->sample() : Channels());
		}
	}
}

void SkyWeatherStateNative::reset_starting_conditions() {
	starting_weather = Channels();
	starting_zone_weather.clear();
	regional_climates.clear();
}

SkyWeatherStateNative::Channels SkyWeatherStateNative::sample_starting_at(Vector3 p_position) const {
	return sample_at_internal(p_position, false, false, true, true);
}

} // namespace dynamic_sky
