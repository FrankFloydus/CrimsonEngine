#pragma once

#include "particle_paths.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>

namespace dynamic_sky {

class SkySourceDustNative : public godot::Node3D {
	GDCLASS(SkySourceDustNative, godot::Node3D)

	godot::Ref<SkyDustPathCache> cache;
	godot::ObjectID camera_id;
	godot::Vector3 camera_position;
	godot::Vector3 forward = godot::Vector3(0, 0, -1);
	godot::Vector3 origin;
	godot::Vector3 velocity;
	double randomness = 0.0;
	uint32_t collision_mask = 0;
	godot::TypedArray<godot::RID> excluded;
	int bound_paths = 0;
	bool roof_mask = false;
	double density_scale = 1.0;

	void reset_observer(godot::Camera3D *camera);
	void set_emitting(bool active);

protected:
	static void _bind_methods();

public:
	void set_density_scale(double p_value) { density_scale = p_value; }
	double get_density_scale() const { return density_scale; }
	void _ready() override;
	void _physics_process(double delta) override;
	void apply_dust(double dust, godot::Vector2 wind, godot::Camera3D *camera, double shelter, double sun_elevation,
			godot::Color ambient_radiance, double nominal_wind_speed, uint32_t mask, double particle_alpha,
			double night_billow_opacity, godot::Color tint, godot::Vector2 sprite_sizes, double wind_velocity,
			double velocity_randomization, double time_scale);
	void bind_roof(const godot::Transform3D &box_from_world, godot::Vector3 half_size);
	void stop();
};

class SkySandstormNative : public godot::Node3D {
	GDCLASS(SkySandstormNative, godot::Node3D)

	godot::Vector2 last_wind;
	double last_exposure = -1.0;
	bool uses_surface_collision = false;
	double density_scale = 1.0;

protected:
	static void _bind_methods();

public:
	void set_density_scale(double p_value) { density_scale = p_value; }
	double get_density_scale() const { return density_scale; }
	void apply_dust(double dust, godot::Vector2 wind, godot::Camera3D *camera, double ground_height, double shelter,
			double sun_elevation, bool surface_collision, godot::Color ambient_radiance, double particle_alpha,
			double night_billow_opacity, godot::Color tint, godot::Vector2 sprite_sizes, double randomness, double time_scale);
};

class DynamicSkySandstormParticles : public SkySandstormNative {
	GDCLASS(DynamicSkySandstormParticles, SkySandstormNative)

protected:
	static void _bind_methods() {}
};

void register_dust_types();

} // namespace dynamic_sky
