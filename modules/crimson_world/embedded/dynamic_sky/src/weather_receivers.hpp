#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/marker3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <array>

#include "weather_effect_settings.hpp"

namespace dynamic_sky {

namespace receiver {

inline godot::ObjectID id(const godot::Object *p_object) {
	return p_object ? godot::ObjectID(p_object->get_instance_id()) : godot::ObjectID();
}

template <typename T>
T *object(godot::ObjectID p_id) {
	return godot::Object::cast_to<T>(godot::ObjectDB::get_instance(p_id));
}

godot::Camera3D *camera_override(godot::Node *p_owner);
godot::Camera3D *viewport_camera(godot::Node *p_owner);
godot::TypedArray<godot::RID> camera_exclusions(godot::Camera3D *p_camera);
bool blocked(godot::Node3D *p_context, godot::Vector3 p_from, godot::Vector3 p_to, uint32_t p_mask,
		const godot::TypedArray<godot::RID> &p_excluded, bool p_hit_from_inside);
void write_shader(const godot::Ref<godot::ShaderMaterial> &p_material, const godot::StringName &p_key, const godot::Variant &p_value);

} // namespace receiver

class SkyWindSourceNative : public godot::RefCounted {
	GDCLASS(SkyWindSourceNative, godot::RefCounted)

protected:
	static void _bind_methods();

public:
	static godot::Node3D *resolve(godot::Node3D *p_context, godot::Object *p_explicit, godot::Object *p_cached);
};

class SkyFoliageWindNative : public godot::RefCounted {
	GDCLASS(SkyFoliageWindNative, godot::RefCounted)

	godot::ObjectID sky_id;
	godot::Vector3 applied_velocity;
	godot::Vector4 applied_settings;
	double sample_remaining = 0.0;

protected:
	static void _bind_methods();

public:
	void advance(godot::Node3D *p_owner, double p_delta);
	void clear(godot::Node3D *p_owner);
};

class SkyRigidBodyWindNative : public godot::RefCounted {
	GDCLASS(SkyRigidBodyWindNative, godot::RefCounted)

	godot::ObjectID sky_id;

protected:
	static void _bind_methods();

public:
	void advance(godot::Node3D *p_owner, double p_delta);
};

class SkyWindShakeNative : public godot::RefCounted {
	GDCLASS(SkyWindShakeNative, godot::RefCounted)

	godot::ObjectID sky_id;
	godot::ObjectID camera_id;
	godot::Vector2 applied_offset;
	double strength = 0.0;
	double target_strength = 0.0;
	double openness = 1.0;
	double probe_remaining = 0.0;
	double time = 0.0;

	void remove_offset();

protected:
	static void _bind_methods();

public:
	void sample(godot::Node3D *p_owner, double p_delta);
	void advance(godot::Node3D *p_owner, double p_delta);
	void reset();
};

class SkyWindDebrisNative : public godot::RefCounted {
	GDCLASS(SkyWindDebrisNative, godot::RefCounted)

	godot::ObjectID field_id;
	godot::ObjectID camera_id;
	std::array<godot::ObjectID, 3> layers;
	std::array<godot::Variant, 3> authored_meshes;
	std::array<int, 3> authored_amounts{};
	godot::Vector2 wind;
	double gustiness = 0.0;
	double strength = 0.0;
	double openness = 1.0;
	double target_openness = 1.0;
	double probe_remaining = 0.0;
	double linger = 0.0;
	double max_lifetime = 0.0;

	static bool is_active_context(godot::Node *p_owner);
	static godot::Camera3D *get_camera(godot::Node3D *p_owner);
	double sample_exposure(godot::Node3D *p_owner, godot::Camera3D *p_camera) const;
	void update_collision_field(godot::Node3D *p_owner, bool p_active);

protected:
	static void _bind_methods();

public:
	void setup(godot::Node3D *p_owner);
	void enabled_changed(godot::Node3D *p_owner);
	void update_capacity(godot::Node3D *p_owner);
	void update_meshes(godot::Node3D *p_owner);
	void hide_debris(godot::Node3D *p_owner);
	void apply_weather(godot::Node3D *p_owner, godot::Vector2 p_wind, double p_gustiness, double p_exposure);
	void advance(godot::Node3D *p_owner, double p_delta);
	void copy_visual_settings(godot::Node3D *p_owner, godot::Node3D *p_source, const godot::Ref<SkyWindDebrisNative> &p_native_source);
};

class SkyScreenWeatherNative : public godot::RefCounted {
	GDCLASS(SkyScreenWeatherNative, godot::RefCounted)

	godot::ObjectID copy_id;
	godot::ObjectID effect_id;
	godot::ObjectID camera_id;
	godot::Ref<godot::ShaderMaterial> material;
	double wetness = 0.0;
	double frost = 0.0;
	godot::Vector2 frost_texture_offset;
	double heat = 0.0;
	double exposure = 1.0;
	double exposure_target = 1.0;
	double probe_elapsed = 0.0;
	godot::Vector2 travel;

	void advance_frost(const godot::Ref<godot::Resource> &p_settings, double p_snow, double p_delta);
	void advance_lens(godot::Camera3D *p_camera, godot::Vector2 p_wind, double p_delta);
	void set_copy_enabled(bool p_enabled);
	void write_night_grade(godot::Node *p_owner, godot::Vector2 p_grade);
	void write_material(godot::Node *p_owner, godot::Camera3D *p_camera, const godot::Ref<godot::Resource> &p_settings, godot::Vector2 p_grade);

protected:
	static void _bind_methods();

public:
	void setup(godot::Node *p_owner);
	void apply_weather(godot::Node *p_owner, double p_rain, double p_snow, double p_dust, godot::Vector2 p_wind,
			double p_temperature, double p_delta, bool p_active, godot::Vector2 p_night_grade);
	void sample_shelter(godot::Node *p_owner, double p_delta);
	void reset(godot::Node *p_owner);
	void wet_on_emerge(godot::Node *p_owner);
	bool write_optics(godot::Node *p_owner, godot::Camera3D *p_camera, const godot::Ref<DynamicSkyScreenSettings> &p_settings);
	void show_optics_preview(godot::Node *p_owner, godot::Camera3D *p_camera, const godot::Ref<DynamicSkyScreenSettings> &p_settings);
	godot::Vector4 get_lens_state() const;
};

class DynamicSkyFoliageWind : public godot::Node3D {
	GDCLASS(DynamicSkyFoliageWind, godot::Node3D)

	godot::Ref<SkyFoliageWindNative> driver;
	godot::ObjectID sky_rig;
	double root_height = 0.0;
	double flexible_height = 2.0;
	double bend_per_wind_speed = 0.018;
	double flutter = 0.25;

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _process(double p_delta) override;
	void _exit_tree() override;
	godot::PackedStringArray _get_configuration_warnings() const override;

	void set_sky_rig(godot::Node3D *p_sky) { sky_rig = receiver::id(p_sky); }
	godot::Node3D *get_sky_rig() const { return receiver::object<godot::Node3D>(sky_rig); }
	void set_root_height(double p_value) { root_height = p_value; }
	double get_root_height() const { return root_height; }
	void set_flexible_height(double p_value) { flexible_height = p_value; }
	double get_flexible_height() const { return flexible_height; }
	void set_bend_per_wind_speed(double p_value) { bend_per_wind_speed = p_value; }
	double get_bend_per_wind_speed() const { return bend_per_wind_speed; }
	void set_flutter(double p_value) { flutter = p_value; }
	double get_flutter() const { return flutter; }
};

class DynamicSkyRigidBodyWind : public godot::Marker3D {
	GDCLASS(DynamicSkyRigidBodyWind, godot::Marker3D)

	godot::Ref<SkyRigidBodyWindNative> driver;
	godot::ObjectID sky_rig;
	double exposed_area = 0.24;
	double drag_coefficient = 1.05;
	double exposure = 1.0;
	uint32_t shelter_mask = 0;
	double shelter_distance = 12.0;

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _physics_process(double p_delta) override;
	godot::PackedStringArray _get_configuration_warnings() const override;

	void set_sky_rig(godot::Node3D *p_sky) { sky_rig = receiver::id(p_sky); }
	godot::Node3D *get_sky_rig() const { return receiver::object<godot::Node3D>(sky_rig); }
	void set_exposed_area(double p_value) { exposed_area = p_value; }
	double get_exposed_area() const { return exposed_area; }
	void set_drag_coefficient(double p_value) { drag_coefficient = p_value; }
	double get_drag_coefficient() const { return drag_coefficient; }
	void set_exposure(double p_value) { exposure = p_value; }
	double get_exposure() const { return exposure; }
	void set_shelter_mask(uint32_t p_value) { shelter_mask = p_value; }
	uint32_t get_shelter_mask() const { return shelter_mask; }
	void set_shelter_distance(double p_value) { shelter_distance = p_value; }
	double get_shelter_distance() const { return shelter_distance; }
};

class DynamicSkyWindCameraShake : public godot::Node3D {
	GDCLASS(DynamicSkyWindCameraShake, godot::Node3D)

	godot::Ref<SkyWindShakeNative> driver;
	godot::Ref<DynamicSkyWindShakeSettings> settings;
	godot::ObjectID camera_override;
	godot::ObjectID sky_rig;
	bool enabled = false;

	void update_processing();
	void reset_motion();

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _physics_process(double p_delta) override;
	void _process(double p_delta) override;
	void _exit_tree() override;
	godot::PackedStringArray _get_configuration_warnings() const override;

	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_camera_override(godot::Camera3D *p_camera) { camera_override = receiver::id(p_camera); }
	godot::Camera3D *get_camera_override() const { return receiver::object<godot::Camera3D>(camera_override); }
	void set_sky_rig(godot::Node3D *p_sky) { sky_rig = receiver::id(p_sky); }
	godot::Node3D *get_sky_rig() const { return receiver::object<godot::Node3D>(sky_rig); }
	void set_settings(const godot::Ref<DynamicSkyWindShakeSettings> &p_value);
	godot::Ref<DynamicSkyWindShakeSettings> get_settings() const { return settings; }
};

class DynamicSkyWindDebris : public godot::Node3D {
	GDCLASS(DynamicSkyWindDebris, godot::Node3D)

	godot::Ref<SkyWindDebrisNative> driver;
	godot::ObjectID camera_override;
	bool enabled = false;
	double start_wind_speed = 7.5;
	double full_wind_speed = 16.5;
	uint32_t shelter_mask = 1;
	double roof_probe_distance = 9.0;
	double upwind_probe_distance = 6.0;
	double shelter_sample_interval = 0.13;
	double emission_scale = 1.0;
	double wind_velocity_scale = 1.0;
	double fragment_scale = 1.0;
	double fragment_opacity = 1.0;
	godot::Ref<godot::Mesh> leaf_mesh_override;
	godot::Ref<godot::Mesh> needle_mesh_override;
	godot::Ref<godot::Mesh> twig_mesh_override;
	bool surface_collision_enabled = true;
	bool editor_preview = false;

	void set_mesh_override(godot::Ref<godot::Mesh> &r_slot, const godot::Ref<godot::Mesh> &p_value);

protected:
	static void _bind_methods();

public:
	DynamicSkyWindDebris();
	void _ready() override;
	void _physics_process(double p_delta) override;
	void apply_weather(godot::Vector2 p_wind, double p_gustiness, double p_delta, double p_exposure = 1.0);
	void copy_visual_settings_from(DynamicSkyWindDebris *p_source);

	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_camera_override(godot::Camera3D *p_camera) { camera_override = receiver::id(p_camera); }
	godot::Camera3D *get_camera_override() const { return receiver::object<godot::Camera3D>(camera_override); }
	void set_start_wind_speed(double p_value) { start_wind_speed = p_value; }
	double get_start_wind_speed() const { return start_wind_speed; }
	void set_full_wind_speed(double p_value) { full_wind_speed = p_value; }
	double get_full_wind_speed() const { return full_wind_speed; }
	void set_shelter_mask(uint32_t p_value) { shelter_mask = p_value; }
	uint32_t get_shelter_mask() const { return shelter_mask; }
	void set_roof_probe_distance(double p_value) { roof_probe_distance = p_value; }
	double get_roof_probe_distance() const { return roof_probe_distance; }
	void set_upwind_probe_distance(double p_value) { upwind_probe_distance = p_value; }
	double get_upwind_probe_distance() const { return upwind_probe_distance; }
	void set_shelter_sample_interval(double p_value) { shelter_sample_interval = p_value; }
	double get_shelter_sample_interval() const { return shelter_sample_interval; }
	void set_emission_scale(double p_value);
	double get_emission_scale() const { return emission_scale; }
	void set_wind_velocity_scale(double p_value) { wind_velocity_scale = p_value; }
	double get_wind_velocity_scale() const { return wind_velocity_scale; }
	void set_fragment_scale(double p_value) { fragment_scale = p_value; }
	double get_fragment_scale() const { return fragment_scale; }
	void set_fragment_opacity(double p_value) { fragment_opacity = p_value; }
	double get_fragment_opacity() const { return fragment_opacity; }
	void set_leaf_mesh_override(const godot::Ref<godot::Mesh> &p_value) { set_mesh_override(leaf_mesh_override, p_value); }
	godot::Ref<godot::Mesh> get_leaf_mesh_override() const { return leaf_mesh_override; }
	void set_needle_mesh_override(const godot::Ref<godot::Mesh> &p_value) { set_mesh_override(needle_mesh_override, p_value); }
	godot::Ref<godot::Mesh> get_needle_mesh_override() const { return needle_mesh_override; }
	void set_twig_mesh_override(const godot::Ref<godot::Mesh> &p_value) { set_mesh_override(twig_mesh_override, p_value); }
	godot::Ref<godot::Mesh> get_twig_mesh_override() const { return twig_mesh_override; }
	void set_surface_collision_enabled(bool p_value) { surface_collision_enabled = p_value; }
	bool get_surface_collision_enabled() const { return surface_collision_enabled; }
	void set_editor_preview(bool p_value) { editor_preview = p_value; }
	bool get_editor_preview() const { return editor_preview; }
};

class DynamicSkyScreenWeather : public godot::CanvasLayer {
	GDCLASS(DynamicSkyScreenWeather, godot::CanvasLayer)

	godot::Ref<SkyScreenWeatherNative> driver;
	godot::Ref<SkyScreenWeatherNative> preview_driver;
	godot::Ref<DynamicSkyScreenSettings> settings;
	godot::ObjectID camera_override;
	godot::ObjectID preview_layer;

protected:
	static void _bind_methods();

public:
	DynamicSkyScreenWeather();
	void _ready() override;
	void _physics_process(double p_delta) override;
	void apply_weather(double p_rain, double p_snow, double p_dust, godot::Vector2 p_wind, double p_temperature,
			double p_delta, bool p_active = true, godot::Vector2 p_night_grade = godot::Vector2());
	void reset();
	void preview_optics(godot::Camera3D *p_camera);
	void wet_on_emerge();
	godot::Vector4 get_lens_state() const;
	void set_settings(const godot::Ref<DynamicSkyScreenSettings> &p_value) { settings = p_value; }
	godot::Ref<DynamicSkyScreenSettings> get_settings() const { return settings; }
	void set_camera_override(godot::Camera3D *p_camera) { camera_override = receiver::id(p_camera); }
	godot::Camera3D *get_camera_override() const { return receiver::object<godot::Camera3D>(camera_override); }
};

void register_weather_receiver_types();

} // namespace dynamic_sky
