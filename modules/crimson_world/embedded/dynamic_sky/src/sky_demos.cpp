#include "sky_demos.hpp"
#include "weather_receivers.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>

namespace dynamic_sky {

namespace {

constexpr const char *MSAA_OPTIONS = "Disabled,2x,4x,8x";

bool right_button(const Ref<InputEvent> &p_event, bool p_pressed) {
	const Ref<InputEventMouseButton> button = p_event;
	return button.is_valid() && button->get_button_index() == MOUSE_BUTTON_RIGHT && button->is_pressed() == p_pressed;
}

template <typename T>
T *find_node(Node *p_parent, const char *p_path) {
	return Object::cast_to<T>(p_parent->get_node_or_null(NodePath(p_path)));
}

} // namespace

void SkyDemoFlight::advance(double p_delta, double p_speed) {
	if (!looking || camera == nullptr) {
		return;
	}
	Input *input = Input::get_singleton();
	const Vector3 movement(
			static_cast<int>(input->is_physical_key_pressed(KEY_D)) - static_cast<int>(input->is_physical_key_pressed(KEY_A)),
			static_cast<int>(input->is_physical_key_pressed(KEY_E)) - static_cast<int>(input->is_physical_key_pressed(KEY_Q)),
			static_cast<int>(input->is_physical_key_pressed(KEY_S)) - static_cast<int>(input->is_physical_key_pressed(KEY_W)));
	const Basis basis = camera->get_basis();
	const Vector3 direction = basis.get_column(0) * movement.x + Vector3(0, movement.y, 0) + basis.get_column(2) * movement.z;
	camera->set_position(camera->get_position() + direction.normalized() * p_speed * p_delta);
}

bool SkyDemoFlight::input(const Ref<InputEvent> &p_event, double p_sensitivity) {
	if (!looking || camera == nullptr) {
		return false;
	}
	const Ref<InputEventMouseMotion> motion = p_event;
	if (motion.is_valid()) {
		Vector3 angles = camera->get_rotation_degrees();
		const Vector2 travel = motion->get_screen_relative();
		angles.y -= travel.x * p_sensitivity;
		angles.x = std::clamp(angles.x - travel.y * p_sensitivity, -85.0, 85.0);
		camera->set_rotation_degrees(angles);
		return true;
	}
	if (p_event->is_action_pressed("ui_cancel") || right_button(p_event, false)) {
		release();
		return true;
	}
	return false;
}

bool SkyDemoFlight::capture(const Ref<InputEvent> &p_event) {
	if (camera == nullptr || !right_button(p_event, true)) {
		return false;
	}
	looking = true;
	Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_CAPTURED);
	return true;
}

void SkyDemoFlight::release() {
	if (looking) {
		looking = false;
		Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_VISIBLE);
	}
}

void show_demo_time(Node *p_sky, HSlider *p_slider, Label *p_readout) {
	if (p_slider == nullptr || p_readout == nullptr) {
		return;
	}
	const double time = p_sky->get("time_of_day");
	const int minutes = static_cast<int>(Math::floor(time * 60.0));
	p_slider->set_value_no_signal(time);
	p_readout->set_text(String::num_int64(static_cast<int64_t>(Math::floor(time))).pad_zeros(2) + ":" + String::num_int64(minutes % 60).pad_zeros(2));
}

void populate_demo_weather(Node *p_sky, OptionButton *p_menu) {
	if (p_menu == nullptr) {
		return;
	}
	p_menu->clear();
	const Array presets = p_sky->get("weather_presets");
	const Ref<Resource> start = p_sky->get("start_weather");
	for (int index = 0; index < presets.size(); ++index) {
		const Ref<Resource> preset = presets[index];
		if (preset.is_valid()) {
			p_menu->add_item(preset->get_name(), index);
			if (preset == start) {
				p_menu->select(p_menu->get_item_count() - 1);
			}
		}
	}
}

Ref<Resource> select_demo_weather(Node *p_sky, OptionButton *p_menu, int p_index) {
	if (p_sky == nullptr || p_menu == nullptr || p_index < 0 || p_index >= p_menu->get_item_count()) {
		return {};
	}
	const int id = p_menu->get_item_id(p_index);
	const Array presets = p_sky->get("weather_presets");
	return id >= 0 && id < presets.size() ? Ref<Resource>(presets[id]) : Ref<Resource>();
}

#define BIND_DEMO_FIELD(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyDemo::_bind_methods() {
	BIND_DEMO_FIELD(DynamicSkyDemo, FLOAT, preview_day_length_seconds, PROPERTY_HINT_RANGE, "1,3600,1,suffix:s");
	BIND_DEMO_FIELD(DynamicSkyDemo, FLOAT, weather_transition_seconds, PROPERTY_HINT_RANGE, "0,30,0.1,suffix:s");
	BIND_DEMO_FIELD(DynamicSkyDemo, FLOAT, camera_speed, PROPERTY_HINT_RANGE, "1,30,0.1,suffix:m/s");
	BIND_DEMO_FIELD(DynamicSkyDemo, FLOAT, look_sensitivity, PROPERTY_HINT_RANGE, "0.01,0.5,0.01");
	BIND_DEMO_FIELD(DynamicSkyDemo, INT, scene_msaa, PROPERTY_HINT_ENUM, MSAA_OPTIONS);
	ClassDB::bind_method(D_METHOD("_on_time_changed", "value"), &DynamicSkyDemo::time_changed);
	ClassDB::bind_method(D_METHOD("_on_run_clock_toggled", "enabled"), &DynamicSkyDemo::run_clock_toggled);
	ClassDB::bind_method(D_METHOD("_on_weather_selected", "index"), &DynamicSkyDemo::weather_selected);
	ClassDB::bind_method(D_METHOD("_on_cloud_mode_selected", "index"), &DynamicSkyDemo::cloud_mode_selected);
	ClassDB::bind_method(D_METHOD("_on_color_mode_selected", "index"), &DynamicSkyDemo::color_mode_selected);
	ClassDB::bind_method(D_METHOD("_on_view_selected", "index"), &DynamicSkyDemo::view_selected);
	ClassDB::bind_method(D_METHOD("_on_lightning_pressed"), &DynamicSkyDemo::lightning_pressed);
	ClassDB::bind_method(D_METHOD("_on_panel_toggled", "expanded"), &DynamicSkyDemo::panel_toggled);
}

void DynamicSkyDemo::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		set_process(false);
		set_process_input(false);
		set_process_unhandled_input(false);
		return;
	}
	sky = find_node<Node>(this, "DynamicSky");
	flight.camera = find_node<Camera3D>(this, "Lookout/Camera3D");
	const std::array<const char *, 6> view_paths = { "Lookout/RidgeView", "Lookout/ShelterView", "Lookout/LakeshoreView",
		"Lookout/SkySurveyView", "Lookout/WeatherApronView", "Lookout/RidgeTrailView" };
	for (size_t index = 0; index < view_paths.size(); ++index) {
		viewpoints[index] = find_node<Camera3D>(this, view_paths[index]);
	}
	time_slider = find_node<HSlider>(this, "%TimeSlider");
	time_readout = find_node<Label>(this, "%TimeReadout");
	cloud_selector = find_node<OptionButton>(this, "%CloudModeSelector");
	color_selector = find_node<OptionButton>(this, "%ColorModeSelector");
	weather_menu = find_node<OptionButton>(this, "Controls/Panel/Rows/Weather/WeatherPreset");
	settings_panel = find_node<PanelContainer>(this, "Controls/Panel");
	settings_rows = find_node<VBoxContainer>(this, "Controls/Panel/Rows");
	panel_toggle = find_node<Button>(this, "Controls/Panel/Rows/Title");
	ERR_FAIL_NULL(sky);
	if (DisplayServer::get_singleton()->get_name() != "headless") {
		previous_msaa = get_viewport()->get_msaa_3d();
		get_viewport()->set_msaa_3d(scene_msaa);
		applied_msaa = true;
	}
	show_demo_time(sky, time_slider, time_readout);
	view_selected(0);
	if (cloud_selector != nullptr) {
		cloud_selector->select(cloud_selector->get_item_index(sky->call("get_cloud_mode")));
	}
	if (color_selector != nullptr) {
		color_selector->select(color_selector->get_item_index(sky->call("get_color_mode")));
	}
	populate_demo_weather(sky, weather_menu);
	if (panel_toggle != nullptr) {
		panel_toggled(panel_toggle->is_pressed());
	}
}

void DynamicSkyDemo::_process(double p_delta) {
	if (sky != nullptr && double(sky->get("day_length_seconds")) > 0.0) {
		show_demo_time(sky, time_slider, time_readout);
	}
	flight.advance(p_delta, camera_speed);
}

void DynamicSkyDemo::_input(const Ref<InputEvent> &p_event) {
	if (flight.input(p_event, look_sensitivity)) {
		get_viewport()->set_input_as_handled();
	}
}

void DynamicSkyDemo::_unhandled_input(const Ref<InputEvent> &p_event) {
	if (flight.capture(p_event)) {
		get_viewport()->set_input_as_handled();
	}
}

void DynamicSkyDemo::_notification(int p_what) {
	if (p_what == NOTIFICATION_APPLICATION_FOCUS_OUT) {
		flight.release();
	}
}

void DynamicSkyDemo::_exit_tree() {
	flight.release();
	if (applied_msaa && get_viewport() != nullptr) {
		get_viewport()->set_msaa_3d(previous_msaa);
	}
	applied_msaa = false;
}

void DynamicSkyDemo::time_changed(double p_value) {
	if (sky != nullptr) {
		sky->set("time_of_day", p_value);
		show_demo_time(sky, time_slider, time_readout);
	}
}

void DynamicSkyDemo::run_clock_toggled(bool p_enabled) {
	if (sky != nullptr) {
		sky->set("day_length_seconds", p_enabled ? preview_day_length_seconds : 0.0);
	}
}

void DynamicSkyDemo::weather_selected(int p_index) {
	const Ref<Resource> preset = select_demo_weather(sky, weather_menu, p_index);
	if (preset.is_valid()) {
		sky->call("set_weather", preset, weather_transition_seconds);
	}
}

void DynamicSkyDemo::cloud_mode_selected(int p_index) {
	if (sky != nullptr && cloud_selector != nullptr && p_index >= 0 && p_index < cloud_selector->get_item_count()) {
		sky->call("set_cloud_mode", cloud_selector->get_item_id(p_index));
	}
}

void DynamicSkyDemo::color_mode_selected(int p_index) {
	if (sky != nullptr && color_selector != nullptr && p_index >= 0 && p_index < color_selector->get_item_count()) {
		sky->call("set_color_mode", color_selector->get_item_id(p_index));
	}
}

void DynamicSkyDemo::view_selected(int p_index) {
	if (p_index < 0 || p_index >= static_cast<int>(viewpoints.size()) || viewpoints[p_index] == nullptr || flight.camera == nullptr) {
		return;
	}
	flight.camera->set_global_transform(viewpoints[p_index]->get_global_transform());
	flight.camera->set_fov(viewpoints[p_index]->get_fov());
	flight.camera->reset_physics_interpolation();
}

void DynamicSkyDemo::lightning_pressed() {
	if (sky != nullptr) {
		sky->call("trigger_lightning");
	}
}

void DynamicSkyDemo::panel_toggled(bool p_expanded) {
	if (settings_rows == nullptr || panel_toggle == nullptr || settings_panel == nullptr) {
		return;
	}
	const TypedArray<Node> rows = settings_rows->get_children();
	for (int index = 0; index < rows.size(); ++index) {
		Control *row = Object::cast_to<Control>(rows[index]);
		if (row != nullptr && row != panel_toggle) {
			row->set_visible(p_expanded);
		}
	}
	panel_toggle->set_text(p_expanded ? String::utf8("▾ Dynamic Sky") : String::utf8("▸ Dynamic Sky"));
	panel_toggle->set_tooltip_text(p_expanded ? "Collapse sky settings" : "Expand sky settings");
	settings_panel->reset_size();
}

void DynamicSkySnowTracksDemo::_bind_methods() {
	BIND_DEMO_FIELD(DynamicSkySnowTracksDemo, FLOAT, orbit_radius_meters, PROPERTY_HINT_RANGE, "0.5,2.4,0.05,suffix:m");
	BIND_DEMO_FIELD(DynamicSkySnowTracksDemo, FLOAT, orbit_speed_degrees, PROPERTY_HINT_RANGE, String::utf8("10,180,1,suffix:°/s"));
}

void DynamicSkySnowTracksDemo::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		set_physics_process(false);
		return;
	}
	receiver = find_node<Node>(this, "SnowTrackReceiver");
	sphere = find_node<Node3D>(this, "RollingSphere");
	sphere_mesh = find_node<MeshInstance3D>(this, "RollingSphere/Mesh");
	stamp = find_node<Node>(this, "RollingSphere/SnowTrackStamp");
	ERR_FAIL_NULL(receiver);
	Object *accumulation = receiver->get("accumulation");
	ERR_FAIL_NULL(accumulation);
	accumulation->call("apply_weather", 0.0, 1.0, 0.0, 30.0, -12.0);
	update_sphere(0.0);
}

void DynamicSkySnowTracksDemo::_physics_process(double p_delta) {
	if (receiver == nullptr || sphere == nullptr || sphere_mesh == nullptr || stamp == nullptr) {
		return;
	}
	const double step = Math::deg_to_rad(orbit_speed_degrees) * p_delta;
	phase = Math::fposmod(phase + step, Math::TAU);
	update_sphere(step);
}

void DynamicSkySnowTracksDemo::update_sphere(double p_step) {
	const Ref<Resource> settings = receiver->get("settings");
	const double radius = double(stamp->get("diameter_meters")) * 0.5;
	const double depth = double(receiver->call("get_snow_depth_meters")) * (1.0 - double(settings->get("compression")));
	const Vector3 axle(Math::cos(phase), 0.0, Math::sin(phase));
	sphere->set_position(axle * orbit_radius_meters + Vector3(0.0, radius + depth, 0.0));
	sphere_mesh->rotate(axle, -p_step * orbit_radius_meters / MAX(radius, 0.001));
}

void DynamicSkyDemoLake::_bind_methods() {
	BIND_DEMO_FIELD(DynamicSkyDemoLake, OBJECT, sky_rig, PROPERTY_HINT_NODE_TYPE, "Node3D");
}

void DynamicSkyDemoLake::set_sky_rig(Node3D *p_sky) {
	sky_rig = p_sky == nullptr ? ObjectID() : ObjectID(p_sky->get_instance_id());
}

Node3D *DynamicSkyDemoLake::get_sky_rig() const {
	return Object::cast_to<Node3D>(ObjectDB::get_instance(sky_rig));
}

void DynamicSkyDemoLake::_process(double p_delta) {
	if (Engine::get_singleton()->is_editor_hint()) {
		set_process(false);
		return;
	}
	Node3D *sky = SkyWindSourceNative::resolve(this, get_sky_rig(), ObjectDB::get_instance(cached_sky));
	if (sky != nullptr) {
		cached_sky = sky->get_instance_id();
		const Vector3 velocity = sky->call("get_wind_at", get_global_position());
		wind = wind.lerp(Vector2(velocity.x, velocity.z), 1.0 - Math::exp(-p_delta * 1.6));
		set_instance_shader_parameter("lake_wind", wind);
	}
}

void DynamicSkyDemoForestPatch::_bind_methods() {
	BIND_DEMO_FIELD(DynamicSkyDemoForestPatch, OBJECT, nearby_mesh, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_DEMO_FIELD(DynamicSkyDemoForestPatch, OBJECT, middle_mesh, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_DEMO_FIELD(DynamicSkyDemoForestPatch, OBJECT, distant_mesh, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_DEMO_FIELD(DynamicSkyDemoForestPatch, FLOAT, nearby_distance, PROPERTY_HINT_RANGE, "10,500,1,suffix:m");
	BIND_DEMO_FIELD(DynamicSkyDemoForestPatch, FLOAT, distant_distance, PROPERTY_HINT_RANGE, "100,2000,1,suffix:m");
	BIND_DEMO_FIELD(DynamicSkyDemoForestPatch, FLOAT, patch_radius, PROPERTY_HINT_RANGE, "1,200,1,suffix:m");
}

void DynamicSkyDemoForestPatch::_ready() {
	set_process(!Engine::get_singleton()->is_editor_hint());
}

void DynamicSkyDemoForestPatch::_process(double p_delta) {
	time_until_update -= p_delta;
	if (time_until_update > 0.0) {
		return;
	}
	time_until_update = 0.35;
	const Camera3D *camera = get_viewport()->get_camera_3d();
	const Ref<MultiMesh> multimesh = get_multimesh();
	if (camera == nullptr || multimesh.is_null()) {
		return;
	}
	const double distance = MAX(get_global_position().distance_to(camera->get_global_position()) - patch_radius, 0.0);
	const Ref<Mesh> mesh = distance < nearby_distance ? nearby_mesh : (distance > distant_distance ? distant_mesh : middle_mesh);
	if (mesh.is_valid() && mesh != multimesh->get_mesh()) {
		multimesh->set_mesh(mesh);
	}
}

#undef BIND_DEMO_FIELD

void register_sky_blizzard_calibration();

void register_sky_demo_types() {
	ClassDB::register_class<DynamicSkyDemo>();
	ClassDB::register_class<DynamicSkySnowTracksDemo>();
	ClassDB::register_class<DynamicSkyDemoLake>();
	ClassDB::register_class<DynamicSkyDemoForestPatch>();
	ClassDB::register_class<DynamicSkyComparisonSurface>();
	ClassDB::register_class<DynamicSkyComparisonDemo>();
	register_sky_blizzard_calibration();
}

} // namespace dynamic_sky
