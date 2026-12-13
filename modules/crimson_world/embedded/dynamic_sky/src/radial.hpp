#pragma once

#include "climate_resources.hpp"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/core/object.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyRadialStormSpawning : public Resource {
	GDCLASS(DynamicSkyRadialStormSpawning, Resource)

public:
	enum SeasonMode {
		RIG_DATE,
		MANUAL,
	};

private:
	bool enabled = false;
	int64_t random_seed = -1;
	Vector2 wait_seconds = Vector2(1000, 2000);
	double first_wait_multiplier = 0.5;
	Vector2 travel_distances = Vector2(25000, 25000);
	double direction_variation = 60.0;
	double route_offset = 0.0;
	Vector2 lifetime_seconds = Vector2(500, 700);
	double fade_fraction = 0.2;
	double outer_radius = 13000.0;
	double inner_radius_fraction = 0.3;
	SeasonMode season_mode = RIG_DATE;
	double manual_season = 0.0;
	int64_t season_day_offset = 0;
	bool meteorological_seasons = true;
	TypedArray<DynamicSkyWeatherProbability> probabilities;

protected:
	static void _bind_methods();

public:
	void set_enabled(bool p_value) { enabled = p_value; }
	bool get_enabled() const { return enabled; }
	void set_random_seed(int64_t p_value) { random_seed = p_value; }
	int64_t get_random_seed() const { return random_seed; }
	void set_wait_seconds(const Vector2 &p_value) { wait_seconds = p_value; }
	Vector2 get_wait_seconds() const { return wait_seconds; }
	void set_first_wait_multiplier(double p_value) { first_wait_multiplier = p_value; }
	double get_first_wait_multiplier() const { return first_wait_multiplier; }
	void set_travel_distances(const Vector2 &p_value) { travel_distances = p_value; }
	Vector2 get_travel_distances() const { return travel_distances; }
	void set_direction_variation(double p_value) { direction_variation = p_value; }
	double get_direction_variation() const { return direction_variation; }
	void set_route_offset(double p_value) { route_offset = p_value; }
	double get_route_offset() const { return route_offset; }
	void set_lifetime_seconds(const Vector2 &p_value) { lifetime_seconds = p_value; }
	Vector2 get_lifetime_seconds() const { return lifetime_seconds; }
	void set_fade_fraction(double p_value) { fade_fraction = p_value; }
	double get_fade_fraction() const { return fade_fraction; }
	void set_outer_radius(double p_value) { outer_radius = p_value; }
	double get_outer_radius() const { return outer_radius; }
	void set_inner_radius_fraction(double p_value) { inner_radius_fraction = p_value; }
	double get_inner_radius_fraction() const { return inner_radius_fraction; }
	void set_season_mode(SeasonMode p_value) { season_mode = p_value; }
	SeasonMode get_season_mode() const { return season_mode; }
	void set_manual_season(double p_value) { manual_season = p_value; }
	double get_manual_season() const { return manual_season; }
	void set_season_day_offset(int64_t p_value) { season_day_offset = p_value; }
	int64_t get_season_day_offset() const { return season_day_offset; }
	void set_meteorological_seasons(bool p_value) { meteorological_seasons = p_value; }
	bool get_meteorological_seasons() const { return meteorological_seasons; }
	void set_probabilities(const TypedArray<DynamicSkyWeatherProbability> &p_value) { probabilities = p_value; }
	TypedArray<DynamicSkyWeatherProbability> get_probabilities() const { return probabilities; }
};

class SkyRadialStormSchedulerNative : public RefCounted {
	GDCLASS(SkyRadialStormSchedulerNative, RefCounted)

	Ref<Resource> settings;
	int64_t configured_seed = 0;
	uint32_t random_state = 0;
	double remaining = 0.0;
	ObjectID active_storm;

	Ref<Resource> sample_weather(const Array &p_probabilities, int p_season);
	double sample_range(const Vector2 &p_limits);
	double random_fraction();

protected:
	static void _bind_methods();

public:
	void stop();
	bool advance(double p_delta, const Ref<Resource> &p_settings);
	Node3D *spawn(Node3D *p_rig, const Vector3 &p_control_point, const Vector2 &p_downwind, int p_season, const Ref<PackedScene> &p_scene);
	static int get_season(const Ref<Resource> &p_settings, const Dictionary &p_date, double p_hour, double p_latitude);
};

void register_radial_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyRadialStormSpawning::SeasonMode)
