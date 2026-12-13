#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/fast_noise_lite.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/core/object.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyLightningMeshNative : public RefCounted {
	GDCLASS(SkyLightningMeshNative, RefCounted)
protected:
	static void _bind_methods();
public:
	static Ref<ArrayMesh> build(const Vector3 &p_cloud_origin, double p_radius, int p_fork_count, const Vector3 &p_view_position, const Ref<RandomNumberGenerator> &p_random, double p_cloud_arc);
};

class SkyCloudRaysNative : public RefCounted {
	GDCLASS(SkyCloudRaysNative, RefCounted)

	Ref<ShaderMaterial> material;
	Ref<FastNoiseLite> noise;
	bool supported = false;
	double age = 0.0;
	double lifetime = 0.0;
	double phase = 0.0;
	double cloud_top_m = 1000000.0;
	Vector2 wind;

protected:
	static void _bind_methods();
public:
	void ready(MeshInstance3D *p_owner);
	void begin(MeshInstance3D *p_owner, const Vector3 &p_cloud_position, double p_strike_duration, double p_noise_phase);
	void set_environment(MeshInstance3D *p_owner, double p_cloud_top_m, const Vector2 &p_wind);
	void set_effect_tint(const Vector3 &p_tint);
	void clear(MeshInstance3D *p_owner);
	void advance(MeshInstance3D *p_owner, double p_delta, const Ref<Curve> &p_default_envelope);
};

class SkyLightningNative : public RefCounted {
	GDCLASS(SkyLightningNative, RefCounted)

	Ref<RandomNumberGenerator> random;
	Ref<RandomNumberGenerator> envelope_random;
	ObjectID bolt_id;
	ObjectID impact_light_id;
	ObjectID glow_id;
	ObjectID rays_id;
	Ref<ShaderMaterial> material;
	Ref<ShaderMaterial> glow_material;
	bool auto_requested = false;
	bool sheet_requested = false;
	double elapsed = 0.0;
	bool hit_ground = false;
	double return_intensity = 0.0;
	double full_flash_intensity = 0.0;
	double active_return_duration = 1.975;
	double light_distance_scale = 1.0;
	double noise_phase = 0.0;
	Vector3 reported_position;
	Vector3 flash_position;
	Color impact_light_base_color;
	double visual_intensity_scale = 1.0;
	bool editor_preview = false;

	Node3D *get_observer(Node3D *p_owner) const;
	Vector3 distant_candidate(Node3D *p_owner, const Vector3 &p_view_position, const Vector3 &p_forward);
	void emit_sheet_flash(Node3D *p_owner, Vector3 p_candidate);
	void strike_in_clouds(Node3D *p_owner, const Vector3 &p_candidate, const Vector3 &p_forward, Node3D *p_view);
	void begin_channel(Node3D *p_owner, const Vector3 &p_start, const Vector3 &p_end, Node3D *p_view, double p_cloud_arc);
	void begin_return_stroke(Node3D *p_owner);
	void apply_return_stroke(Node3D *p_owner);
	void end_channel(Node3D *p_owner);
	void show_bolt(double p_progress, double p_brightness);

protected:
	static void _bind_methods();

public:
	SkyLightningNative();
	void ready(Node3D *p_owner);
	void advance(Node3D *p_owner, double p_delta);
	void physics_advance(Node3D *p_owner);
	void set_glow_environment(Node3D *p_owner, double p_sun_elevation, double p_cloud_base_m, double p_cloud_top_m, const Vector2 &p_wind, double p_intensity_scale);
	double get_intensity_scale(Node3D *p_owner, double p_sun_elevation, double p_ambient_brightness) const;
	void strike_near_observer(Node3D *p_owner, bool p_sheet_only);
	void copy_preview_settings_from(Node3D *p_owner, Node3D *p_source, const Array &p_fields);
	void preview_near_observer(Node3D *p_owner, Camera3D *p_view, bool p_sheet_only);
	void strike_at(Node3D *p_owner, const Vector3 &p_world_position);
	Vector3 get_flash_position() const { return flash_position; }
	double get_full_flash_intensity() const { return full_flash_intensity; }
	void clear_flash(Node3D *p_owner);
	void preview_setting_changed(Node3D *p_owner);
	void apply_light_appearance(Node3D *p_owner);
	void apply_effect_tint(Node3D *p_owner);
	void refresh_ray_intensity(Node3D *p_owner);
	void refresh_ray_envelope(Node3D *p_owner);
};

void register_lightning_types();

} // namespace dynamic_sky
