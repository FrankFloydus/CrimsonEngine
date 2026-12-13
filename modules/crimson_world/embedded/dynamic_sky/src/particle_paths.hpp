#pragma once

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <vector>

namespace dynamic_sky {

class SkyParticlePathBuffer : public godot::RefCounted {
	GDCLASS(SkyParticlePathBuffer, godot::RefCounted)

protected:
	godot::Ref<godot::Image> image;
	godot::Ref<godot::ImageTexture> texture;
	godot::Ref<godot::RandomNumberGenerator> random;
	godot::Ref<godot::PhysicsRayQueryParameters3D> query;
	int next_path = 0;
	double request_budget = 0.0;

	static void _bind_methods();
	void allocate(int count, int rows);
	void clear_paths();

public:
	SkyParticlePathBuffer();
	godot::Ref<godot::ImageTexture> get_texture() const;
};

class SkyRainContactCache : public SkyParticlePathBuffer {
	GDCLASS(SkyRainContactCache, SkyParticlePathBuffer)

	godot::Ref<godot::Resource> settings;
	godot::Vector3 previous_position;
	godot::Vector3 previous_forward = godot::Vector3(0, 0, -1);
	double wind_velocity_scale = 1.0;
	double velocity_randomization = 1.0;
	bool have_previous_view = false;

protected:
	static void _bind_methods();

public:
	void configure(const godot::Ref<godot::Resource> &next_settings);
	void clear();
	void update(double delta, const godot::Ref<godot::World3D> &world, const godot::Transform3D &view, godot::Vector2 wind);
};

class SkySnowPathCache : public SkyParticlePathBuffer {
	GDCLASS(SkySnowPathCache, SkyParticlePathBuffer)

	struct Path {
		int index;
		godot::Vector3 start;
		godot::Vector3 end;
		godot::Vector3 normal;
		double lifetime;
		bool valid;
		bool contact;
	};

	godot::Ref<godot::Resource> settings;
	std::vector<Path> pending;

protected:
	static void _bind_methods();

public:
	void initialize(const godot::Ref<godot::Resource> &next_settings);
	void update(double delta, const godot::Ref<godot::World3D> &world, godot::Vector3 origin, godot::Vector3 forward,
			godot::Vector3 general_velocity, double randomness, bool collision_enabled, double motion_multiplier = 1.0,
			bool contact_enabled = true);
};

class SkyDustPathCache : public SkyParticlePathBuffer {
	GDCLASS(SkyDustPathCache, SkyParticlePathBuffer)

	int path_count = 0;

protected:
	static void _bind_methods();

public:
	SkyDustPathCache();
	int get_path_count() const;
	void reset();
	void update(double delta, godot::PhysicsDirectSpaceState3D *space, godot::Vector3 origin, godot::Vector3 forward,
			godot::Vector3 general_velocity, double randomness, uint32_t collision_mask, const godot::TypedArray<godot::RID> &excluded);
};

void register_particle_path_types();

} // namespace dynamic_sky
