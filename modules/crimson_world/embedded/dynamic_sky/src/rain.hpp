#pragma once

#include "particle_paths.hpp"
#include "precipitation_settings.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/shader_material.hpp>

namespace dynamic_sky {

class SkyRainNative : public godot::GPUParticles3D {
	GDCLASS(SkyRainNative, godot::GPUParticles3D)

	godot::Ref<DynamicSkyRainSettings> authored_settings;
	bool editor_preview = false;
	double intensity = -1.0;
	godot::Vector2 wind;
	bool active = false;
	godot::ObjectID view_camera;
	godot::Transform3D view_transform;
	godot::Vector3 camera_motion;
	bool surface_collision_enabled = true;
	bool camera_biased_fall = false;
	bool fall_observer_initialized = false;
	godot::Vector3 fall_observer_position;
	godot::Vector3 fall_observer_forward;
	godot::Ref<SkyRainContactCache> contact_cache;
	godot::ObjectID contact_normal_field;
	godot::Array contact_receivers;
	bool falling_drop_contacts = false;
	godot::Vector2 contact_forward = godot::Vector2(0, -1);
	double contact_water_plane = -1e20;
	godot::PackedVector4Array contact_water_regions;
	godot::Ref<godot::QuadMesh> near_mesh;
	godot::Ref<godot::QuadMesh> middle_mesh;
	godot::Ref<godot::QuadMesh> distant_mesh;
	godot::NodePath authored_sub_emitter;

	struct FallDefaults {
		int amount = 0;
		double lifetime = 0.0;
		godot::AABB bounds;
		double width = 0.0;
		godot::Variant depth_range;
	} near_defaults;

	godot::GPUParticles3D *middle() const;
	godot::GPUParticles3D *distant() const;
	godot::GPUParticles3D *spray() const;
	godot::GPUParticles3D *splashes() const;
	godot::Camera3D *get_observer() const;
	void update_layers(const godot::Ref<godot::Resource> &settings);
	void apply_layer_settings(godot::GPUParticles3D *layer, const godot::Ref<godot::QuadMesh> &mesh,
			const godot::Ref<godot::Resource> &settings, const godot::Ref<godot::Resource> &authored,
			bool contacts_enabled, bool apply_fall_shape = true, double splash_frequency = 1.0);
	void apply_fall_volume_settings(const godot::Ref<godot::Resource> &settings);
	void update_fall_observer(godot::Camera3D *camera);
	void configure_contact_search(godot::GPUParticles3D *splash, const godot::Ref<godot::ShaderMaterial> &material,
			const godot::Ref<godot::Resource> &settings);
	void update_camera_motion(godot::Camera3D *camera, double delta, bool visible_rain);
	void set_camera_motion(godot::Vector3 value);
	void update_contact_normal_field(godot::Camera3D *camera, bool visible_rain, const godot::Ref<godot::Resource> &settings);
	void update_contact_view(godot::Camera3D *camera, const godot::Ref<godot::Resource> &settings);
	void sync_contact_water(godot::Vector3 center, const godot::Ref<godot::Resource> &settings);
	bool surface_contacts_visible(const godot::Ref<godot::Resource> &settings) const;
	void update_falling_drop_contact_source(godot::GPUParticles3D *splash, bool emitting, bool visible,
			const godot::Ref<godot::Resource> &settings);
	void apply_layer(godot::GPUParticles3D *layer, double storm, bool enabled, bool should_simulate);

protected:
	static void _bind_methods();

public:
	SkyRainNative();
	void _ready() override;
	void _physics_process(double delta) override;
	void set_settings(const godot::Ref<DynamicSkyRainSettings> &p_settings);
	godot::Ref<DynamicSkyRainSettings> get_settings() const { return authored_settings; }
	void set_editor_preview(bool p_enabled) { editor_preview = p_enabled; }
	bool get_editor_preview() const { return editor_preview; }
	void refresh_settings();
	void apply_rain(double next_intensity, godot::Vector2 next_wind, bool next_active, godot::Camera3D *camera,
			double delta, bool collision_enabled);
	void set_contact_receivers(const godot::Array &receivers);
};

} // namespace dynamic_sky
