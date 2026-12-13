#pragma once

#include <godot_cpp/classes/path3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <vector>

namespace dynamic_sky {

class SkyRainRunoffNative : public godot::RefCounted {
	GDCLASS(SkyRainRunoffNative, godot::RefCounted)

	struct Impact {
		double time;
		godot::Transform3D transform;
	};

	godot::ObjectID sky_id;
	godot::ObjectID drops_id;
	godot::ObjectID splashes_id;
	godot::Ref<godot::RandomNumberGenerator> random;
	double weather_sample_left = 0.0;
	double rain = 0.0;
	double runoff = 0.0;
	double wetness = 0.0;
	double spawn_credit = 0.0;
	std::vector<godot::Vector3> samples;
	std::vector<godot::Color> contacts;
	double path_length = 0.0;
	bool cache_dirty = true;
	godot::Transform3D cached_transform;
	uint32_t cached_collision_mask = 0;
	double cached_fall_distance = 0.0;
	double cached_collision_head_start = 0.0;
	double elapsed = 0.0;
	godot::Vector3 fall_settings;
	std::vector<Impact> pending_impacts;

	void update_runoff(godot::Path3D *p_owner, double p_delta);
	godot::Vector3 sample_drop_origin(double p_along, size_t p_nearest) const;
	void schedule_impact(godot::Vector3 p_origin, godot::Color p_contact, double p_lifetime);
	void emit_due_impacts();
	double get_water_level_at(godot::Vector3 p_point) const;
	void rebuild_sample_points(godot::Path3D *p_owner);
	void sample_contacts(godot::Path3D *p_owner);

protected:
	static void _bind_methods();

public:
	void setup(godot::Path3D *p_owner);
	void advance(godot::Path3D *p_owner, double p_delta);
	void invalidate_cache() { cache_dirty = true; }
	void set_sprite_scale(double p_scale);
};

class DynamicSkyRainRunoff : public godot::Path3D {
	GDCLASS(DynamicSkyRainRunoff, godot::Path3D)

	godot::Ref<SkyRainRunoffNative> driver;
	godot::ObjectID sky_override;
	godot::ObjectID wet_surface;
	double drop_rate_per_meter = 9.0;
	double wet_drop_rate_per_meter = 0.0;
	double drop_sprite_scale = 1.0;
	double splash_frequency = 0.74;
	double drain_seconds = 2.5;
	int64_t collision_mask = 1;
	double maximum_fall_distance = 9.0;
	double collision_head_start = 0.025;
	double cull_distance = 30.0;

	void invalidate_cache();

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _physics_process(double p_delta) override;
	godot::PackedStringArray _get_configuration_warnings() const override;
	void set_sky_override(godot::Node3D *p_sky);
	godot::Node3D *get_sky_override() const;
	void set_wet_surface(godot::Node *p_surface);
	godot::Node *get_wet_surface() const;
	void set_drop_sprite_scale(double p_scale);
	double get_drop_sprite_scale() const { return drop_sprite_scale; }
	void set_drop_rate_per_meter(double p_value) { drop_rate_per_meter = p_value; }
	double get_drop_rate_per_meter() const { return drop_rate_per_meter; }
	void set_wet_drop_rate_per_meter(double p_value) { wet_drop_rate_per_meter = p_value; }
	double get_wet_drop_rate_per_meter() const { return wet_drop_rate_per_meter; }
	void set_splash_frequency(double p_value) { splash_frequency = p_value; }
	double get_splash_frequency() const { return splash_frequency; }
	void set_drain_seconds(double p_value) { drain_seconds = p_value; }
	double get_drain_seconds() const { return drain_seconds; }
	void set_collision_mask(int64_t p_value) { collision_mask = p_value; }
	int64_t get_collision_mask() const { return collision_mask; }
	void set_maximum_fall_distance(double p_value) { maximum_fall_distance = p_value; }
	double get_maximum_fall_distance() const { return maximum_fall_distance; }
	void set_collision_head_start(double p_value) { collision_head_start = p_value; }
	double get_collision_head_start() const { return collision_head_start; }
	void set_cull_distance(double p_value) { cull_distance = p_value; }
	double get_cull_distance() const { return cull_distance; }
};

void register_rain_runoff_types();

} // namespace dynamic_sky
