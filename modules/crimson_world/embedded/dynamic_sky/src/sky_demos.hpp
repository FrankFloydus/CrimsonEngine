#pragma once

#include "surface_weather.hpp"

#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <array>

namespace godot {
class Button;
class Camera3D;
class CanvasLayer;
class HSlider;
class Label;
class OptionButton;
class PanelContainer;
class VBoxContainer;
}

namespace dynamic_sky {

using namespace godot;

#define DYNAMIC_SKY_DEMO_ACCESSORS(m_type, m_name) \
	void set_##m_name(m_type p_value) { m_name = p_value; } \
	m_type get_##m_name() const { return m_name; }

struct SkyDemoFlight {
	Camera3D *camera = nullptr;
	bool looking = false;

	void advance(double p_delta, double p_speed);
	bool input(const Ref<InputEvent> &p_event, double p_sensitivity);
	bool capture(const Ref<InputEvent> &p_event);
	void release();
};

void show_demo_time(Node *p_sky, HSlider *p_slider, Label *p_readout);
void populate_demo_weather(Node *p_sky, OptionButton *p_menu);
Ref<Resource> select_demo_weather(Node *p_sky, OptionButton *p_menu, int p_index);

class DynamicSkyDemo : public Node3D {
	GDCLASS(DynamicSkyDemo, Node3D)

	double preview_day_length_seconds = 90.0;
	double weather_transition_seconds = 2.0;
	double camera_speed = 6.0;
	double look_sensitivity = 0.14;
	Viewport::MSAA scene_msaa = Viewport::MSAA_4X;
	Viewport::MSAA previous_msaa = Viewport::MSAA_DISABLED;
	bool applied_msaa = false;
	SkyDemoFlight flight;
	Node *sky = nullptr;
	std::array<Camera3D *, 6> viewpoints = {};
	HSlider *time_slider = nullptr;
	Label *time_readout = nullptr;
	OptionButton *cloud_selector = nullptr;
	OptionButton *color_selector = nullptr;
	OptionButton *weather_menu = nullptr;
	PanelContainer *settings_panel = nullptr;
	VBoxContainer *settings_rows = nullptr;
	Button *panel_toggle = nullptr;

	void time_changed(double p_value);
	void run_clock_toggled(bool p_enabled);
	void weather_selected(int p_index);
	void cloud_mode_selected(int p_index);
	void color_mode_selected(int p_index);
	void view_selected(int p_index);
	void lightning_pressed();
	void panel_toggled(bool p_expanded);
	DYNAMIC_SKY_DEMO_ACCESSORS(double, preview_day_length_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, weather_transition_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, camera_speed)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, look_sensitivity)
	DYNAMIC_SKY_DEMO_ACCESSORS(Viewport::MSAA, scene_msaa)

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	void _ready() override;
	void _process(double p_delta) override;
	void _input(const Ref<InputEvent> &p_event) override;
	void _unhandled_input(const Ref<InputEvent> &p_event) override;
	void _exit_tree() override;
};

class DynamicSkySnowTracksDemo : public Node3D {
	GDCLASS(DynamicSkySnowTracksDemo, Node3D)

	double orbit_radius_meters = 2.0;
	double orbit_speed_degrees = 85.0;
	double phase = 0.0;
	Node *receiver = nullptr;
	Node3D *sphere = nullptr;
	MeshInstance3D *sphere_mesh = nullptr;
	Node *stamp = nullptr;

	void update_sphere(double p_step);
	DYNAMIC_SKY_DEMO_ACCESSORS(double, orbit_radius_meters)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, orbit_speed_degrees)

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _physics_process(double p_delta) override;
};

class DynamicSkyDemoLake : public MeshInstance3D {
	GDCLASS(DynamicSkyDemoLake, MeshInstance3D)

	ObjectID sky_rig;
	ObjectID cached_sky;
	Vector2 wind = Vector2(2.5, 0.8);

	void set_sky_rig(Node3D *p_sky);
	Node3D *get_sky_rig() const;

protected:
	static void _bind_methods();

public:
	void _process(double p_delta) override;
};

class DynamicSkyDemoForestPatch : public MultiMeshInstance3D {
	GDCLASS(DynamicSkyDemoForestPatch, MultiMeshInstance3D)

	Ref<Mesh> nearby_mesh;
	Ref<Mesh> middle_mesh;
	Ref<Mesh> distant_mesh;
	double nearby_distance = 105.0;
	double distant_distance = 450.0;
	double patch_radius = 70.0;
	double time_until_update = 0.0;
	DYNAMIC_SKY_DEMO_ACCESSORS(Ref<Mesh>, nearby_mesh)
	DYNAMIC_SKY_DEMO_ACCESSORS(Ref<Mesh>, middle_mesh)
	DYNAMIC_SKY_DEMO_ACCESSORS(Ref<Mesh>, distant_mesh)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, nearby_distance)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, distant_distance)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, patch_radius)

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _process(double p_delta) override;
};

class DynamicSkyComparisonSurface : public DynamicSkySurface {
	GDCLASS(DynamicSkyComparisonSurface, DynamicSkySurface)

	bool use_source_state = false;
	double airborne_rain = 0.0;
	void update_source_uniform();

protected:
	static void _bind_methods();
	Vector4 get_preview_weather_state(const Ref<Resource> &p_profile, double p_base_temperature) override;

public:
	void set_source_state(Vector3 p_state);
	void clear_source_state();
	void apply_weather(double p_rain, double p_snow, double p_dust, double p_delta, double p_temperature,
			double p_snow_limit, Vector2 p_precipitation, double p_dust_wash) override;
};

class DynamicSkyComparisonDemo : public Node3D {
	GDCLASS(DynamicSkyComparisonDemo, Node3D)

	Viewport::MSAA comparison_msaa = Viewport::MSAA_DISABLED;
	double preview_day_length_seconds = 90.0;
	double weather_transition_seconds = 2.0;
	double camera_speed = 6.0;
	double look_sensitivity = 0.14;
	bool simulate_source_material_timing = true;
	double source_snow_build_seconds = 60.0;
	double source_snow_melt_seconds = 90.0;
	double source_wetting_seconds = 20.0;
	double source_drying_seconds = 90.0;
	double source_snow_melt_wetness = 0.75;
	bool animate_small_sphere = true;
	double sphere_orbit_radius = 2.0;
	double sphere_orbit_speed = 85.0;

	SkyDemoFlight flight;
	double sphere_orbit_time = 0.0;
	Vector3 material_blend_from;
	Vector3 material_blend_to;
	double material_blend_elapsed = 0.0;
	double material_blend_seconds = 0.0;
	bool source_timing_active = false;
	Ref<Resource> source_timed_transition;
	Vector2 source_wet_snow;
	double pool_wind = 0.0;
	Viewport::MSAA previous_viewport_msaa = Viewport::MSAA_DISABLED;
	Viewport::MSAA applied_viewport_msaa = Viewport::MSAA_DISABLED;
	Node *sky = nullptr;
	Node3D *reference_views = nullptr;
	MeshInstance3D *landscape = nullptr;
	MeshInstance3D *small_sphere = nullptr;
	CanvasLayer *controls = nullptr;
	OptionButton *weather_menu = nullptr;
	OptionButton *view_menu = nullptr;
	HSlider *time_slider = nullptr;
	Label *time_readout = nullptr;
	std::array<DynamicSkyComparisonSurface *, 2> comparison_surfaces = {};

	void update_pool_wind();
	void apply_profile_material(const Ref<Resource> &p_profile);
	void advance_source_wet_snow(const Dictionary &p_weather, bool p_sun_up, double p_delta);
	void set_source_material_state(Vector3 p_state);
	void apply_sphere_orbit();
	void reference_selected(int p_index);
	void weather_selected(int p_index);
	void time_changed(double p_value);
	void run_clock_toggled(bool p_enabled);
	DYNAMIC_SKY_DEMO_ACCESSORS(Viewport::MSAA, comparison_msaa)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, preview_day_length_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, weather_transition_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, camera_speed)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, look_sensitivity)
	DYNAMIC_SKY_DEMO_ACCESSORS(bool, simulate_source_material_timing)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, source_snow_build_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, source_snow_melt_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, source_wetting_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, source_drying_seconds)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, source_snow_melt_wetness)
	DYNAMIC_SKY_DEMO_ACCESSORS(bool, animate_small_sphere)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, sphere_orbit_radius)
	DYNAMIC_SKY_DEMO_ACCESSORS(double, sphere_orbit_speed)

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	void _ready() override;
	void _process(double p_delta) override;
	void _physics_process(double p_delta) override;
	void _input(const Ref<InputEvent> &p_event) override;
	void _unhandled_input(const Ref<InputEvent> &p_event) override;
	void _exit_tree() override;
	bool select_view(const NodePath &p_path);
	void set_small_sphere_orbit_time(double p_seconds);
	void set_comparison_weather(const Ref<Resource> &p_profile, double p_seconds = 0.0);
};

void register_sky_demo_types();

#undef DYNAMIC_SKY_DEMO_ACCESSORS

} // namespace dynamic_sky
