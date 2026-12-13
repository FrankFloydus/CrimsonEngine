#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace dynamic_sky {

class SkyPrecipitationNative : public godot::Node3D {
	GDCLASS(SkyPrecipitationNative, godot::Node3D)

	double rain = 0.0;
	double snow = 0.0;
	double dust = 0.0;
	godot::Vector2 wind;
	double solar_elevation = -1.0;
	bool observer_active = true;
	bool previous_visibility = true;
	godot::ObjectID camera_override;
	bool surface_collision_enabled = true;
	bool enable_snow_contact = false;
	bool editor_preview = false;

	bool has_precipitation() const;
	void update_particles();
	void update_collision_field(bool enabled);

protected:
	static void _bind_methods();

public:
	void _enter_tree() override;
	void _ready() override;
	void _process(double delta) override;
	void set_camera_override(godot::Camera3D *p_camera);
	godot::Camera3D *get_camera_override() const;
	void set_surface_collision_enabled(bool p_enabled) { surface_collision_enabled = p_enabled; }
	bool get_surface_collision_enabled() const { return surface_collision_enabled; }
	void set_enable_snow_contact(bool p_enabled);
	bool get_enable_snow_contact() const { return enable_snow_contact; }
	void set_editor_preview(bool p_enabled) { editor_preview = p_enabled; }
	bool get_editor_preview() const { return editor_preview; }
	void set_observer_active(bool active);
	void apply_weather(double next_rain, double next_snow, godot::Vector2 next_wind, double next_dust = 0.0, double next_elevation = -1.0);
	void follow_camera(double delta = 0.0);
	godot::Camera3D *get_effect_camera() const;
	void set_rain_contact_receivers(const godot::TypedArray<godot::MeshInstance3D> &receivers);
};

} // namespace dynamic_sky
