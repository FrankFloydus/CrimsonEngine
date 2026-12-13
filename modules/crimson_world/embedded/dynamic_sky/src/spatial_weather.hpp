#pragma once

#include "climate_resources.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/path3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/shape3d.hpp>
#include <godot_cpp/core/object.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyWeatherZoneNative : public RefCounted {
	GDCLASS(SkyWeatherZoneNative, RefCounted)

	bool footprint_dirty = true;
	Transform3D footprint_transform;
	PackedVector2Array footprint;
	Rect2 footprint_bounds;

	void bake_footprint(const Ref<Curve3D> &curve, const Transform3D &relative_transform);
	bool has_crossing_edges() const;
	double distance_outside_spline(Node3D *zone, Path3D *path, const Vector2 &height_range, double falloff, const Vector3 &local_position);

protected:
	static void _bind_methods();

public:
	void invalidate_footprint();
	bool update_footprint(Node3D *zone, Path3D *path);
	double sample(Node3D *zone, int mode, const Ref<Shape3D> &region, Path3D *path, const Vector2 &height_range,
			double falloff, const Vector3 &world_position);
};

class SkyRadialStormNative : public RefCounted {
	GDCLASS(SkyRadialStormNative, RefCounted)

	double fade_speed = 0.0;
	Vector3 move_start;
	Vector3 move_end;
	double move_elapsed = 0.0;
	double move_seconds = 0.0;
	double scheduled_fade_out = -1.0;
	double fade_out_delay = 0.0;

	void begin_fade_out(Node3D *storm, double seconds);
	void advance_fade(Node3D *storm, double delta);

protected:
	static void _bind_methods();

public:
	void update_processing(Node3D *storm) const;
	void advance(Node3D *storm, double delta);
	void fade_in(Node3D *storm, double seconds);
	void fade_out(Node3D *storm, double seconds);
	void move_over_time(Node3D *storm, const Vector3 &world_target, double seconds, double fade_out_seconds);
	void cancel(Node3D *storm);

	static Vector3 get_material_state(const Ref<Resource> &weather, bool use_custom, const Vector3 &custom);
	static double get_full_weather_radius(double radius, double inner_fraction);
	static double get_effective_alpha(Node3D *storm, bool enabled, const Ref<Resource> &weather, double radius, double alpha);
	static double get_weather_weight(const Vector3 &center, const Vector3 &world_position, double radius, double inner_fraction, double alpha);
	static double get_precipitation_weight(double weight, const Dictionary &from, const Dictionary &target);
	static double get_visual_alpha(double alpha);
	static double get_thunder_strength(const Ref<Resource> &weather);
};

class DynamicSkyWeatherZone : public Node3D {
	GDCLASS(DynamicSkyWeatherZone, Node3D)

public:
	enum RegionMode {
		SHAPE,
		SPLINE,
	};

private:
	Ref<SkyWeatherZoneNative> spatial_zone;
	Ref<DynamicSkyWeather> weather;
	Ref<DynamicSkyClimate> climate;
	Ref<Shape3D> region;
	ObjectID spline_path_id;
	RegionMode region_mode = SHAPE;
	Vector2 spline_height_range = Vector2(-6, 6);
	double falloff = 20.0;
	int64_t priority = 0;
	bool enabled = true;

	void invalidate_footprint();

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	DynamicSkyWeatherZone();

	void set_weather(const Ref<DynamicSkyWeather> &p_value) { weather = p_value; }
	Ref<DynamicSkyWeather> get_weather() const { return weather; }
	void set_climate(const Ref<DynamicSkyClimate> &p_value);
	Ref<DynamicSkyClimate> get_climate() const { return climate; }
	void set_region_mode(RegionMode p_mode);
	RegionMode get_region_mode() const { return region_mode; }
	void set_region(const Ref<Shape3D> &p_value);
	Ref<Shape3D> get_region() const { return region; }
	void set_spline_path(Path3D *p_path);
	Path3D *get_spline_path() const;
	void set_spline_height_range(const Vector2 &p_range);
	Vector2 get_spline_height_range() const { return spline_height_range; }
	void set_falloff(double p_value) { falloff = p_value; }
	double get_falloff() const { return falloff; }
	void set_priority(int64_t p_value) { priority = p_value; }
	int64_t get_priority() const { return priority; }
	void set_enabled(bool p_value) { enabled = p_value; }
	bool get_enabled() const { return enabled; }

	PackedStringArray _get_configuration_warnings() const override;
	virtual double get_weather_weight(const Vector3 &p_world_position) const;
};

class DynamicSkyRadialStorm : public DynamicSkyWeatherZone {
	GDCLASS(DynamicSkyRadialStorm, DynamicSkyWeatherZone)

	Ref<SkyRadialStormNative> animation;
	Ref<AudioStream> thunder_stream;
	double outer_radius = 4000.0;
	double inner_radius_fraction = 0.4;
	double storm_alpha = 1.0;
	bool distant_visuals_enabled = true;
	double distant_fog_strength = 1.0;
	double distant_fade_range = 20000.0;
	double distant_fog_scale = 1.0;
	double distant_fog_motion = 1.0;
	double obscured_lightning_rate = 0.7;
	double obscured_lightning_intensity = 1.0;
	bool thunder_enabled = true;
	double thunder_range = 25000.0;
	double thunder_gain = 0.4;
	bool apply_material_state = true;
	bool use_custom_material_state = false;
	Vector3 material_state = Vector3(1, 0, 0);

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	DynamicSkyRadialStorm();

	void set_outer_radius(double p_value);
	double get_outer_radius() const { return outer_radius; }
	void set_inner_radius_fraction(double p_value);
	double get_inner_radius_fraction() const { return inner_radius_fraction; }
	void set_storm_alpha(double p_value);
	double get_storm_alpha() const { return storm_alpha; }
	void set_distant_visuals_enabled(bool p_value) { distant_visuals_enabled = p_value; }
	bool get_distant_visuals_enabled() const { return distant_visuals_enabled; }
	void set_distant_fog_strength(double p_value) { distant_fog_strength = p_value; }
	double get_distant_fog_strength() const { return distant_fog_strength; }
	void set_distant_fade_range(double p_value) { distant_fade_range = p_value; }
	double get_distant_fade_range() const { return distant_fade_range; }
	void set_distant_fog_scale(double p_value) { distant_fog_scale = p_value; }
	double get_distant_fog_scale() const { return distant_fog_scale; }
	void set_distant_fog_motion(double p_value) { distant_fog_motion = p_value; }
	double get_distant_fog_motion() const { return distant_fog_motion; }
	void set_obscured_lightning_rate(double p_value) { obscured_lightning_rate = p_value; }
	double get_obscured_lightning_rate() const { return obscured_lightning_rate; }
	void set_obscured_lightning_intensity(double p_value) { obscured_lightning_intensity = p_value; }
	double get_obscured_lightning_intensity() const { return obscured_lightning_intensity; }
	void set_thunder_enabled(bool p_value) { thunder_enabled = p_value; }
	bool get_thunder_enabled() const { return thunder_enabled; }
	void set_thunder_stream(const Ref<AudioStream> &p_value) { thunder_stream = p_value; }
	Ref<AudioStream> get_thunder_stream() const { return thunder_stream; }
	void set_thunder_range(double p_value) { thunder_range = p_value; }
	double get_thunder_range() const { return thunder_range; }
	void set_thunder_gain(double p_value) { thunder_gain = p_value; }
	double get_thunder_gain() const { return thunder_gain; }
	void set_apply_material_state(bool p_value) { apply_material_state = p_value; }
	bool get_apply_material_state() const { return apply_material_state; }
	void set_use_custom_material_state(bool p_value);
	bool get_use_custom_material_state() const { return use_custom_material_state; }
	void set_material_state(const Vector3 &p_value);
	Vector3 get_authored_material_state() const { return material_state; }

	PackedStringArray _get_configuration_warnings() const override;
	Vector3 get_material_state() const;
	double get_full_weather_radius() const;
	double get_effective_alpha() const;
	double get_weather_weight(const Vector3 &p_world_position) const override;
	double get_precipitation_weight(double p_weight, const Dictionary &p_from, const Dictionary &p_target) const;
	double get_visual_alpha() const;
	double get_thunder_strength() const;
	bool trigger_obscured_flash_at(const Vector3 &p_world_position, double p_strength = 1.0);
	void fade_in(double p_seconds);
	void fade_out(double p_seconds);
	void move_over_time(const Vector3 &p_target, double p_seconds, double p_fade_out_seconds = -1.0);
	void cancel_animation();
};

class SkyRadialRayNative : public RefCounted {
	GDCLASS(SkyRadialRayNative, RefCounted)

	ObjectID sky_id;
	Ref<RandomNumberGenerator> random;
	double motion_seconds = 0.0;
	Vector2 wind_offset;
	Vector3 center;
	double visibility = 0.0;
	Vector3 flash_offset;
	double flash_age = Math::INF;
	double flash_duration = 1.0;
	double flash_strength = 0.0;
	double flash_radius = 1000.0;
	double next_flash = 1.0;
	double flash_budget = 0.0;

	Node3D *resolve_sky(MeshInstance3D *visual);
	static Vector3 shaft_tint(Node3D *sky, const Ref<Resource> &profile);
	double flash_envelope() const;
	void deactivate(MeshInstance3D *visual);

protected:
	static void _bind_methods();

public:
	void initialize(MeshInstance3D *visual);
	void advance(MeshInstance3D *visual, double delta);
	bool flash_at(MeshInstance3D *visual, const Vector3 &world_position, double strength);
};

class DynamicSkyRadialStormRayVisual : public MeshInstance3D {
	GDCLASS(DynamicSkyRadialStormRayVisual, MeshInstance3D)

	Ref<SkyRadialRayNative> renderer;

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	DynamicSkyRadialStormRayVisual();
	bool flash_at(const Vector3 &p_world_position, double p_strength);
};

void register_spatial_weather_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyWeatherZone::RegionMode)
