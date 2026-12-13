#pragma once

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

#include <vector>

namespace dynamic_sky {

using namespace godot;

class SkyAstronomyNative : public Resource {
	GDCLASS(SkyAstronomyNative, Resource)

	int year = 2026;
	int month = 6;
	int day = 21;
	double longitude = 0.0;
	double utc_offset_hours = 0.0;

	Basis star_basis(double p_julian_date, double p_latitude, double p_north_rotation) const;

protected:
	static void _bind_methods();

public:
	void set_year(int64_t p_year);
	int get_year() const { return year; }
	void set_month(int64_t p_month);
	int get_month() const { return month; }
	void set_day(int64_t p_day);
	int get_day() const { return day; }
	void set_longitude(double p_longitude);
	double get_longitude() const { return longitude; }
	void set_utc_offset_hours(double p_offset);
	double get_utc_offset_hours() const { return utc_offset_hours; }

	// Returns local sun and moon directions, lunar phase, and the world-to-equatorial basis.
	TypedDictionary<StringName, Variant> sample(double p_hour, double p_latitude, double p_north_rotation, int64_t p_day_offset = 0) const;
	Dictionary get_civil_date(int64_t p_day_offset = 0) const;
	int64_t civil_midnight_unix() const;
};

class DynamicSkyAstronomy : public SkyAstronomyNative {
	GDCLASS(DynamicSkyAstronomy, SkyAstronomyNative)

protected:
	static void _bind_methods() {}
};

class DynamicSkyClockSettings : public Resource {
	GDCLASS(DynamicSkyClockSettings, Resource)

	bool enabled = false;
	double day_length_seconds = 1800.0;
	double night_length_seconds = 900.0;
	double dawn_hour = 6.0;
	double dusk_hour = 18.0;
	double time_speed = 1.0;

protected:
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	bool get_enabled() const { return enabled; }
	void set_day_length_seconds(double p_seconds);
	double get_day_length_seconds() const { return day_length_seconds; }
	void set_night_length_seconds(double p_seconds);
	double get_night_length_seconds() const { return night_length_seconds; }
	void set_dawn_hour(double p_hour);
	double get_dawn_hour() const { return dawn_hour; }
	void set_dusk_hour(double p_hour);
	double get_dusk_hour() const { return dusk_hour; }
	void set_time_speed(double p_speed);
	double get_time_speed() const { return time_speed; }
};

class SkyClockNative : public RefCounted {
	GDCLASS(SkyClockNative, RefCounted)

	Ref<SkyAstronomyNative> astronomy;
	int64_t local_origin_day = 0;
	bool has_local_origin = false;
	bool wall_clock_active = false;
	bool started = false;
	double previous_hour = 0.0;
	double furthest_hour = 0.0;

	int64_t origin_day(const Ref<SkyAstronomyNative> &p_astronomy);
	Dictionary event(const StringName &p_type, double p_absolute_hour);

protected:
	static void _bind_methods();

public:
	double advance_simulation(double p_absolute_hour, double p_delta, const Ref<DynamicSkyClockSettings> &p_settings) const;
	double simple_sun_hour(double p_hour, const Ref<DynamicSkyClockSettings> &p_settings) const;
	Dictionary system_sample(const Ref<SkyAstronomyNative> &p_astronomy, double p_unix_seconds, double p_local_offset_minutes);
	void reset(int64_t p_day_offset, double p_hour, const Ref<SkyAstronomyNative> &p_astronomy, bool p_wall_clock = false);
	// Reports clock crossings in forward order. Wall-clock jumps rebaseline without replay.
	TypedArray<Dictionary> advance(int64_t p_day_offset, double p_hour, const Callable &p_sun_height_at, bool p_wall_clock);
	Dictionary civil_date(int64_t p_day_offset = 0);
	bool get_day_offset_for_civil_date(int64_t p_year, int64_t p_month, int64_t p_day, int64_t &r_offset);
};

class SkyPlanetLightingNative : public RefCounted {
	GDCLASS(SkyPlanetLightingNative, RefCounted)

	TypedArray<Dictionary> sources;
	std::vector<ObjectID> lights;
	TypedDictionary<StringName, Variant> weather_parameters;
	Vector3 last_attenuation;
	bool dirty = true;

	void sync_lights(Node3D *p_rig);

protected:
	static void _bind_methods();

public:
	void set_sources(const TypedArray<Dictionary> &p_sources);
	TypedDictionary<StringName, Variant> apply(Node3D *p_rig, bool p_space_mode, double p_cloud_attenuation, double p_dust_attenuation);
	void clear();
};

class SkyCloudDaylightTransportNative : public RefCounted {
	GDCLASS(SkyCloudDaylightTransportNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static Vector3 sample(double p_sun_height);
};

void register_celestial_types();

} // namespace dynamic_sky
