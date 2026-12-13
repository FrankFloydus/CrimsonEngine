#pragma once

#include "particle_paths.hpp"
#include "precipitation_settings.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>

namespace dynamic_sky {

class SkySnowfallNative : public godot::Node3D {
	GDCLASS(SkySnowfallNative, godot::Node3D)

	godot::Ref<DynamicSkySnowSettings> authored_settings;
	bool editor_preview = false;
	double intensity = 0.0;
	godot::Vector2 wind;
	double solar_elevation = -1.0;
	bool active = false;
	bool contact_enabled = false;
	bool collision_enabled = true;
	godot::ObjectID camera_override;
	godot::Ref<SkySnowPathCache> cache;
	godot::Ref<godot::Resource> cached_settings;
	int cached_path_count = 0;
	double minimum_view_distance = 0.45;
	godot::Vector3 previous_camera_position;
	godot::Vector3 previous_camera_forward = godot::Vector3(0, 0, -1);
	bool camera_initialized = false;
	double camera_spawn_multiplier = 1.0;
	bool was_emitting = false;
	double drain_seconds = 0.0;
	bool render_after_dof_applied = false;

	void apply_render_after_dof(godot::GPUParticles3D *particles, bool enabled);
	void apply_daytime_blizzard_visibility(godot::GPUParticles3D *particles, const godot::Ref<godot::Resource> &settings);
	void update_emission(godot::GPUParticles3D *particles, godot::GPUParticles3D *contact, const godot::Ref<godot::Resource> &settings);
	void update_flake_ambient(godot::GPUParticles3D *particles, godot::Camera3D *camera);

protected:
	static void _bind_methods();

public:
	SkySnowfallNative();
	void _ready() override;
	void _physics_process(double delta) override;
	void set_settings(const godot::Ref<DynamicSkySnowSettings> &p_settings);
	godot::Ref<DynamicSkySnowSettings> get_settings() const { return authored_settings; }
	void set_editor_preview(bool p_enabled) { editor_preview = p_enabled; }
	bool get_editor_preview() const { return editor_preview; }
	void refresh_settings();
	void apply_snow(double next_intensity, godot::Vector2 next_wind, bool next_active, bool next_contact_enabled,
			bool surface_collision_enabled, godot::Camera3D *camera, double next_solar_elevation);
};

} // namespace dynamic_sky
