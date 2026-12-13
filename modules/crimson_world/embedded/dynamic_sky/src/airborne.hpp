#pragma once

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_shape_query_parameters3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>

namespace dynamic_sky {

class SkyAirborneRoofNative : public godot::RefCounted {
	GDCLASS(SkyAirborneRoofNative, godot::RefCounted)

	godot::Ref<godot::BoxShape3D> shape;
	godot::Ref<godot::PhysicsShapeQueryParameters3D> query;

protected:
	static void _bind_methods();

public:
	SkyAirborneRoofNative();
	godot::Dictionary decode_roof(godot::Vector3 observer, const godot::Dictionary &hit) const;
	godot::Dictionary find_nearby_roof(godot::PhysicsDirectSpaceState3D *space, godot::Vector3 observer,
			double span, double probe_height, uint32_t mask, const godot::TypedArray<godot::RID> &excluded);
};

class SkyAirborneNative : public godot::Node3D {
	GDCLASS(SkyAirborneNative, godot::Node3D)

	godot::Ref<godot::Environment> environment;
	godot::Ref<godot::ShaderMaterial> source_fog_material;
	godot::Ref<godot::ShaderMaterial> post_process_material;
	godot::Ref<SkyAirborneRoofNative> roof_probe;
	godot::ObjectID camera_id;
	godot::Vector2 wind_travel;
	godot::Vector2 post_process_travel;
	godot::Vector3 source_fog_travel;
	godot::Vector3 source_roof_half_size;
	godot::Transform3D source_roof_from_world;
	double ground_height = 0.0;
	double ground_target = 0.0;
	double shelter = 0.0;
	double shelter_target = 0.0;
	double probe_time = 0.0;
	bool authored_fog_enabled = false;
	bool roof_active = false;
	bool source_roof_replaces_scalar = false;

	bool is_preview() const;
	void restore_fog();
	void bind_source_roof(const godot::Dictionary &box, bool replace_scalar);
	void update_source_fog_motion(const godot::Ref<godot::Resource> &settings, godot::Vector2 direction,
			double wind_fraction, double gust_gain, double snow, double delta);
	void update_post_process(const godot::Ref<godot::Resource> &settings, godot::Camera3D *camera,
			godot::Vector2 wind, double amount, double delta, bool source, double radiance_scale);

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _exit_tree() override;
	void _physics_process(double delta) override;
	void bind_environment(const godot::Ref<godot::Environment> &next_environment);
	bool get_authored_volumetric_fog_enabled() const;
	void apply_weather(double rain, double snow, double dust, godot::Vector2 wind, double delta,
			double sun_elevation, godot::Camera3D *camera_override, bool use_surface_collision, double exposure,
			double fog_amount, double nominal_wind_speed, double dust_fog_radiance_scale);
	static double source_wind_fraction(double speed);
};

void register_airborne_types();

} // namespace dynamic_sky
