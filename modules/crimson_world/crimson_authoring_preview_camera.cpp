#include "crimson_authoring_preview_camera.h"

#ifdef TOOLS_ENABLED

#include "core/input/input.h"
#include "core/object/callable_mp.h"
#include "editor/settings/editor_settings.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

#include <iterator>

namespace {

using Controller = View3DController;

struct NavigationBinding {
	const char *button_setting;
	Controller::ShortcutName first_modifier;
	Controller::ShortcutName second_modifier;
};

constexpr NavigationBinding navigation_bindings[] = {
	{ "editors/3d/navigation/orbit_mouse_button", Controller::SHORTCUT_ORBIT_MOD_1, Controller::SHORTCUT_ORBIT_MOD_2 },
	{ "editors/3d/navigation/pan_mouse_button", Controller::SHORTCUT_PAN_MOD_1, Controller::SHORTCUT_PAN_MOD_2 },
	{ "editors/3d/navigation/zoom_mouse_button", Controller::SHORTCUT_ZOOM_MOD_1, Controller::SHORTCUT_ZOOM_MOD_2 },
};

constexpr const char *shortcut_names[] = {
	"spatial_editor/increase_fov",
	"spatial_editor/decrease_fov",
	"spatial_editor/reset_fov",
	"spatial_editor/viewport_pan_modifier_1",
	"spatial_editor/viewport_pan_modifier_2",
	"spatial_editor/viewport_orbit_modifier_1",
	"spatial_editor/viewport_orbit_modifier_2",
	"spatial_editor/viewport_orbit_snap_modifier_1",
	"spatial_editor/viewport_orbit_snap_modifier_2",
	"spatial_editor/viewport_zoom_modifier_1",
	"spatial_editor/viewport_zoom_modifier_2",
	"spatial_editor/freelook_forward",
	"spatial_editor/freelook_backwards",
	"spatial_editor/freelook_left",
	"spatial_editor/freelook_right",
	"spatial_editor/freelook_up",
	"spatial_editor/freelook_down",
	"spatial_editor/freelook_speed_modifier",
	"spatial_editor/freelook_slow_modifier",
};
static_assert(std::size(shortcut_names) == Controller::SHORTCUT_MAX);

constexpr real_t HUMAN_HEIGHT = 1.80;

MeshInstance3D *make_ground_grid() {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(R"(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled, fog_disabled;

uniform float fade_distance = 20.0;
varying vec3 world_position;

void vertex() {
	world_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

float grid_line(vec2 point, vec2 pixel, float spacing) {
	vec2 line_distance = abs(fract(point / spacing + 0.5) - 0.5) * spacing;
	vec2 coverage = 1.0 - smoothstep(vec2(0.0), pixel, line_distance);
	return max(coverage.x, coverage.y);
}

void fragment() {
	vec2 point = world_position.xz;
	vec2 pixel = max(fwidth(point), vec2(0.00001));
	// Use metric decades and fade the finer lines as their projected spacing shrinks.
	float level = clamp(log(max(length(pixel) * 34.0, 0.01)) / log(10.0), -2.0, 4.0);
	float step_metres = pow(10.0, floor(level));
	float transition = smoothstep(0.0, 1.0, fract(level));
	float minor = grid_line(point, pixel, step_metres) * 0.12 * (1.0 - transition);
	float major = grid_line(point, pixel * 1.2, step_metres * 10.0) * mix(0.31, 0.12, transition);
	float next = grid_line(point, pixel * 1.2, step_metres * 100.0) * 0.31 * transition;

	vec2 axes = 1.0 - smoothstep(vec2(0.0), pixel * 1.7, abs(point));
	vec3 grid_color = mix(vec3(0.40, 0.43, 0.48), vec3(0.34, 0.54, 0.88), axes.x);
	grid_color = mix(grid_color, vec3(0.80, 0.31, 0.33), axes.y);
	float distance_fade = 1.0 - smoothstep(fade_distance * 0.35, fade_distance,
			distance(CAMERA_POSITION_WORLD, world_position));
	ALBEDO = grid_color;
	ALPHA = max(max(max(minor, major), next), max(axes.x, axes.y) * 0.48) * distance_fade;
}
)");
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	material->set_render_priority(-1);

	Ref<PlaneMesh> plane;
	plane.instantiate();
	MeshInstance3D *grid = memnew(MeshInstance3D);
	grid->set_name("AuthoringGroundGrid");
	grid->set_mesh(plane);
	grid->set_material_override(material);
	grid->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	grid->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	return grid;
}

void add_reference_part(Node3D *p_figure, const Ref<Mesh> &p_mesh, const Ref<Material> &p_material, const Vector3 &p_position, const Vector3 &p_size, const Quaternion &p_rotation = Quaternion()) {
	MeshInstance3D *part = memnew(MeshInstance3D);
	p_figure->add_child(part);
	part->set_mesh(p_mesh);
	part->set_material_override(p_material);
	part->set_transform(Transform3D(Basis(p_rotation, p_size), p_position));
	part->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	part->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
}

Node3D *make_human_reference() {
	Node3D *figure = memnew(Node3D);
	figure->set_name("AuthoringHumanReference");
	Ref<SphereMesh> part;
	part.instantiate();
	part->set_radial_segments(16);
	part->set_rings(8);

	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_albedo(Color(0.30, 0.63, 0.76));
	material->set_roughness(0.86);

	auto add_body_part = [&](const Vector3 &p_position, const Vector3 &p_size) {
		add_reference_part(figure, part, material, p_position, p_size);
	};
	auto add_limb = [&](const Vector3 &p_from, const Vector3 &p_to, real_t p_width) {
		const Vector3 line = p_to - p_from;
		const Quaternion rotation(Vector3(0, 1, 0), line.normalized());
		add_reference_part(figure, part, material, (p_from + p_to) * 0.5,
				Vector3(p_width, line.length() + p_width * 0.65, p_width), rotation);
	};

	constexpr real_t head_height = 0.235;
	add_body_part(Vector3(0, HUMAN_HEIGHT - head_height * 0.5, 0), Vector3(0.175, head_height, 0.193));
	add_body_part(Vector3(0, 1.548, 0), Vector3(0.104, 0.18, 0.108));
	add_body_part(Vector3(0, 1.314, 0), Vector3(0.405, 0.506, 0.226));
	add_body_part(Vector3(0, 1.055, 0), Vector3(0.287, 0.423, 0.184));
	add_body_part(Vector3(0, 0.920, 0), Vector3(0.333, 0.265, 0.211));

	for (int side : { -1, 1 }) {
		const Vector3 hip(side * 0.092, 0.915, 0);
		const Vector3 knee(side * 0.106, 0.508, 0.021);
		const Vector3 ankle(side * 0.112, 0.100, -0.024);
		add_limb(hip, knee, 0.162);
		add_limb(knee, ankle, 0.124);
		add_body_part(Vector3(ankle.x, 0.060, 0.040), Vector3(0.132, 0.120, 0.261));

		const Vector3 shoulder(side * 0.174, 1.474, 0);
		const Vector3 elbow(side * 0.232, 1.213, -0.009);
		const Vector3 wrist(side * 0.252, 1.007, 0.031);
		add_limb(shoulder, elbow, 0.122);
		add_limb(elbow, wrist, 0.094);
		add_body_part(wrist - Vector3(0, 0.054, -0.016), Vector3(0.080, 0.157, 0.078));
	}
	return figure;
}

bool modifier_pressed(const Ref<Shortcut> &p_shortcut) {
	if (p_shortcut.is_null() || p_shortcut->get_events().is_empty()) {
		return true;
	}
	const Input *input = Input::get_singleton();
	for (const Ref<InputEventKey> key : p_shortcut->get_events()) {
		if (key.is_valid() && (input->is_key_pressed(key->get_keycode()) || input->is_physical_key_pressed(key->get_physical_keycode()))) {
			return true;
		}
	}
	return false;
}

} // namespace

CrimsonAuthoringPreviewCamera::CrimsonAuthoringPreviewCamera() {
	controller.instantiate();
	controller->connect(SNAME("cursor_interpolated"), callable_mp(this, &CrimsonAuthoringPreviewCamera::_apply_camera));
	set_focus_mode(FOCUS_ALL);
}

void CrimsonAuthoringPreviewCamera::_update_settings() {
	Ref<Shortcut> shortcuts[Controller::SHORTCUT_MAX];
	for (int i = 0; i < Controller::SHORTCUT_MAX; i++) {
		shortcuts[i] = ED_GET_SHORTCUT(shortcut_names[i]);
		controller->set_shortcut(Controller::ShortcutName(i), shortcuts[i]);
	}
	for (int i = 0; i < 3; i++) {
		const NavigationBinding &binding = navigation_bindings[i];
		rmb_navigation_available[i] = int(EDITOR_GET(binding.button_setting)) == Controller::NAV_MOUSE_BUTTON_RIGHT;
		rmb_navigation_modifiers[i][0] = shortcuts[binding.first_modifier];
		rmb_navigation_modifiers[i][1] = shortcuts[binding.second_modifier];
	}
	controller->set_navigation_scheme(Controller::NavigationScheme(int(EDITOR_GET("editors/3d/navigation/navigation_scheme"))));
	controller->set_pan_mouse_button(Controller::NavigationMouseButton(int(EDITOR_GET("editors/3d/navigation/pan_mouse_button"))));
	controller->set_orbit_mouse_button(Controller::NavigationMouseButton(int(EDITOR_GET("editors/3d/navigation/orbit_mouse_button"))));
	controller->set_zoom_mouse_button(Controller::NavigationMouseButton(int(EDITOR_GET("editors/3d/navigation/zoom_mouse_button"))));
	controller->set_zoom_style(Controller::ZoomStyle(int(EDITOR_GET("editors/3d/navigation/zoom_style"))));
	controller->set_emulate_3_button_mouse(EDITOR_GET("editors/3d/navigation/emulate_3_button_mouse"));
	controller->set_invert_x_axis(EDITOR_GET("editors/3d/navigation/invert_x_axis"));
	controller->set_invert_y_axis(EDITOR_GET("editors/3d/navigation/invert_y_axis"));
	controller->set_warped_mouse_panning(EDITOR_GET("editors/3d/navigation/warped_mouse_panning"));
	controller->set_orbit_sensitivity(EDITOR_GET("editors/3d/navigation_feel/orbit_sensitivity"));
	controller->set_orbit_inertia(EDITOR_GET("editors/3d/navigation_feel/orbit_inertia"));
	controller->set_zoom_inertia(EDITOR_GET("editors/3d/navigation_feel/zoom_inertia"));
	controller->set_translation_sensitivity(EDITOR_GET("editors/3d/navigation_feel/translation_sensitivity"));
	controller->set_translation_inertia(EDITOR_GET("editors/3d/navigation_feel/translation_inertia"));
	controller->set_angle_snap_threshold(EDITOR_GET("editors/3d/navigation_feel/angle_snap_threshold"));
	controller->set_freelook_scheme(Controller::FreelookScheme(int(EDITOR_GET("editors/3d/freelook/freelook_navigation_scheme"))));
	controller->set_freelook_sensitivity(EDITOR_GET("editors/3d/freelook/freelook_sensitivity"));
	controller->set_freelook_inertia(EDITOR_GET("editors/3d/freelook/freelook_inertia"));
	controller->set_freelook_invert_y_axis(EDITOR_GET("editors/3d/freelook/freelook_invert_y_axis"));
	activation_modifier = EDITOR_GET("editors/3d/freelook/freelook_activation_modifier");
	const float new_speed = EDITOR_GET("editors/3d/freelook/freelook_base_speed");
	const bool new_zoom_link = EDITOR_GET("editors/3d/freelook/freelook_speed_zoom_link");
	if (new_speed != speed_setting || new_zoom_link != speed_zoom_link) {
		speed_setting = new_speed;
		speed_zoom_link = new_zoom_link;
		controller->set_freelook_speed_zoom_link(speed_zoom_link);
		_update_freelook_speed();
	}
}

void CrimsonAuthoringPreviewCamera::_update_freelook_speed() {
	// Preview models range from small plants to kilometre-scale mountains.
	// Scale the editor speed to a comparable fraction of the visible asset.
	const float scale = speed_zoom_link ? 0.25f : MAX(radius * 0.25f, 0.01f);
	controller->set_freelook_base_speed(speed_setting * scale);
}

void CrimsonAuthoringPreviewCamera::_update_ground_grid(const Vector3 &p_camera_position) {
	MeshInstance3D *grid = ObjectDB::get_instance<MeshInstance3D>(ground_grid_id);
	if (!grid) {
		return;
	}
	const real_t extent = MAX(2.0, MAX(Math::abs(p_camera_position.y) * 8.0, controller->cursor.distance * 4.0));
	grid->set_position(Vector3(p_camera_position.x, 0, p_camera_position.z));
	grid->set_scale(Vector3(extent, 1, extent));
	const Ref<ShaderMaterial> grid_material = grid->get_material_override();
	grid_material->set_shader_parameter(SNAME("fade_distance"), extent);
}

void CrimsonAuthoringPreviewCamera::_apply_camera() {
	Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
	if (!camera || !camera->is_inside_tree() || radius <= 0.0) {
		return;
	}
	camera->set_global_transform(controller->interp_to_camera_transform());
	_update_ground_grid(camera->get_global_position());
	const real_t fov = CLAMP(base_fov * controller->cursor.fov_scale, real_t(1.0), real_t(179.0));
	if (!Math::is_equal_approx(camera->get_fov(), fov)) {
		camera->set_fov(fov);
	}
}

void CrimsonAuthoringPreviewCamera::set_preview_camera(Camera3D *p_camera) {
	_stop_navigation();
	if (Node3D *grid = ObjectDB::get_instance<Node3D>(ground_grid_id)) {
		memdelete(grid);
	}
	if (Node3D *figure = ObjectDB::get_instance<Node3D>(human_reference_id)) {
		memdelete(figure);
	}
	ground_grid_id = ObjectID();
	human_reference_id = ObjectID();
	camera_id = p_camera ? p_camera->get_instance_id() : ObjectID();
	asset_radius = 0.0;
	radius = 0.0;
	set_process_internal(false);
	if (!p_camera) {
		return;
	}
	Node *preview = p_camera->get_parent();
	ERR_FAIL_NULL(preview);
	// The guides live in the private preview world, beside the asset being exported.
	MeshInstance3D *grid = make_ground_grid();
	preview->add_child(grid);
	ground_grid_id = grid->get_instance_id();
	Node3D *figure = make_human_reference();
	preview->add_child(figure);
	human_reference_id = figure->get_instance_id();
	figure->set_visible(human_reference_visible);
	set_asset_bounds(AABB());
}

Button *CrimsonAuthoringPreviewCamera::add_human_reference_toggle(BoxContainer *p_parent) {
	Button *toggle = memnew(Button(TTRC("1.80 m Human")));
	toggle->set_name("AuthoringHumanToggle");
	toggle->set_toggle_mode(true);
	toggle->set_pressed_no_signal(human_reference_visible);
	toggle->connect(SNAME("toggled"), callable_mp(this, &CrimsonAuthoringPreviewCamera::_show_human_reference));
	p_parent->add_child(toggle);
	return toggle;
}

void CrimsonAuthoringPreviewCamera::_show_human_reference(bool p_visible) {
	human_reference_visible = p_visible;
	if (Node3D *figure = ObjectDB::get_instance<Node3D>(human_reference_id)) {
		figure->set_visible(p_visible);
		_frame_preview();
	}
}

void CrimsonAuthoringPreviewCamera::set_asset_bounds(const AABB &p_bounds) {
	asset_bounds = p_bounds;
	if (Node3D *figure = ObjectDB::get_instance<Node3D>(human_reference_id)) {
		figure->set_position(Vector3(p_bounds.position.x - 0.45, 0, p_bounds.position.z + p_bounds.size.z * 0.65));
	}
}

void CrimsonAuthoringPreviewCamera::frame(const Vector3 &p_focus, real_t p_radius, const Vector3 &p_camera_direction, real_t p_distance_scale) {
	Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
	ERR_FAIL_NULL(camera);
	asset_focus = p_focus;
	asset_radius = MAX(p_radius, real_t(0.05));
	camera_direction = p_camera_direction;
	distance_scale = p_distance_scale;
	base_fov = camera->get_fov();
	_frame_preview();
}

void CrimsonAuthoringPreviewCamera::_frame_preview() {
	Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
	if (!camera || asset_radius <= 0.0) {
		return;
	}
	Vector3 next_focus = asset_focus;
	real_t next_radius = asset_radius;
	const Node3D *figure = ObjectDB::get_instance<Node3D>(human_reference_id);
	if (human_reference_visible && figure) {
		const AABB figure_bounds(figure->get_position() - Vector3(0.31, 0, 0.15), Vector3(0.62, HUMAN_HEIGHT, 0.34));
		const AABB bounds = asset_bounds.merge(figure_bounds);
		next_focus = bounds.get_center();
		next_radius = MAX(bounds.size.length() * 0.5, next_radius);
	}
	Controller::Cursor &cursor = controller->cursor;
	frame_distance = next_radius * distance_scale;
	if (radius <= 0.0) {
		const Vector3 direction = camera_direction.normalized();
		cursor.pos_x = next_focus.x;
		cursor.pos_y = next_focus.y;
		cursor.pos_z = next_focus.z;
		cursor.x_rot = Math::asin(CLAMP(direction.y, real_t(-1.0), real_t(1.0)));
		cursor.y_rot = -Math::atan2(direction.x, direction.z);
		cursor.unsnapped_x_rot = cursor.x_rot;
		cursor.unsnapped_y_rot = cursor.y_rot;
		cursor.distance = frame_distance;
		cursor.fov_scale = 1.0;
	} else if (focus != next_focus || radius != next_radius) {
		const double scale = next_radius / radius;
		cursor.pos_x = next_focus.x + (cursor.pos_x - focus.x) * scale;
		cursor.pos_y = next_focus.y + (cursor.pos_y - focus.y) * scale;
		cursor.pos_z = next_focus.z + (cursor.pos_z - focus.z) * scale;
		cursor.distance *= scale;
		if (controller->is_freelook_enabled()) {
			cursor.eye_pos_x = next_focus.x + (cursor.eye_pos_x - focus.x) * scale;
			cursor.eye_pos_y = next_focus.y + (cursor.eye_pos_y - focus.y) * scale;
			cursor.eye_pos_z = next_focus.z + (cursor.eye_pos_z - focus.z) * scale;
		}
	}
	const bool scale_changed = radius != next_radius;
	focus = next_focus;
	radius = next_radius;
	// View3DController uses one quarter of the far plane as its zoom limit.
	camera->set_far(MAX(camera->get_far(), radius * 64.0));
	controller->set_z_near(camera->get_near());
	controller->set_z_far(camera->get_far());
	if (scale_changed) {
		_update_freelook_speed();
	}
	controller->update_camera();
	set_process_internal(is_visible_in_tree());
}

void CrimsonAuthoringPreviewCamera::_focus_asset(bool p_frame) {
	Controller::Cursor &cursor = controller->cursor;
	cursor.pos_x = focus.x;
	cursor.pos_y = focus.y;
	cursor.pos_z = focus.z;
	if (p_frame) {
		cursor.distance = frame_distance;
		cursor.fov_scale = 1.0;
	}
	controller->update_camera();
}

void CrimsonAuthoringPreviewCamera::_stop_freelook() {
	if (controller->is_freelook_enabled()) {
		controller->set_freelook_enabled(false);
	}
}

void CrimsonAuthoringPreviewCamera::_stop_navigation() {
	_stop_freelook();
	if (controller->is_navigating()) {
		// A hidden or unfocused preview may never see the drag's button-up.
		Ref<InputEventMouseButton> release;
		release.instantiate();
		release->set_button_index(MouseButton::MIDDLE);
		release->set_pressed(false);
		controller->gui_input(release, Rect2());
	}
}

bool CrimsonAuthoringPreviewCamera::_can_start_rmb_freelook(const Ref<InputEventMouseButton> &p_event) const {
	for (int i = 0; i < 3; i++) {
		if (rmb_navigation_available[i] && modifier_pressed(rmb_navigation_modifiers[i][0]) && modifier_pressed(rmb_navigation_modifiers[i][1])) {
			return false;
		}
	}
	if (Input::get_singleton()->get_mouse_mode() == Input::MouseMode::MOUSE_MODE_CAPTURED) {
		return false;
	}
	const int event_modifier = p_event->is_shift_pressed() ? 1 : p_event->is_alt_pressed() ? 2 : p_event->is_ctrl_pressed() ? 4 : p_event->is_meta_pressed() ? 3 : 0;
	return activation_modifier == event_modifier;
}

bool CrimsonAuthoringPreviewCamera::_handle_freelook_input(const Ref<InputEvent> &p_event) {
	Ref<InputEventMouseButton> button = p_event;
	Ref<InputEventKey> key = p_event;
	if ((button.is_valid() && button->get_button_index() == MouseButton::RIGHT && button->is_released()) ||
			(key.is_valid() && key->is_pressed() && key->get_keycode() == Key::ESCAPE)) {
		_stop_freelook();
		return true;
	}
	if (key.is_valid()) {
		// The stock controller polls the configured movement shortcuts during
		// processing. Keep those keypresses out of neighboring controls.
		return true;
	}
	controller->gui_input(p_event, get_global_rect());
	return Object::cast_to<InputEventMouse>(p_event.ptr()) || Object::cast_to<InputEventGesture>(p_event.ptr());
}

void CrimsonAuthoringPreviewCamera::input(const Ref<InputEvent> &p_event) {
	if (controller->is_freelook_enabled() && _handle_freelook_input(p_event)) {
		get_viewport()->set_input_as_handled();
		return;
	}
	SubViewportContainer::input(p_event);
}

void CrimsonAuthoringPreviewCamera::gui_input(const Ref<InputEvent> &p_event) {
	if (radius <= 0.0) {
		return;
	}
	if (controller->is_freelook_enabled()) {
		if (_handle_freelook_input(p_event)) {
			accept_event();
		}
		return;
	}

	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
		if (ED_IS_SHORTCUT("spatial_editor/focus_aabb", p_event)) {
			_focus_asset(true);
			accept_event();
			return;
		}
		if (ED_IS_SHORTCUT("spatial_editor/focus_selection", p_event)) {
			_focus_asset(false);
			accept_event();
			return;
		}
	}

	const Ref<InputEventMouseButton> button = p_event;
	const bool handled = controller->gui_input(p_event, get_global_rect());
	if (handled) {
		accept_event();
	} else if (button.is_valid() && button->is_pressed() && button->get_button_index() == MouseButton::RIGHT && _can_start_rmb_freelook(button)) {
		grab_focus();
		controller->update_camera();
		controller->set_freelook_enabled(true);
		accept_event();
	}
}

void CrimsonAuthoringPreviewCamera::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
		case EditorSettings::NOTIFICATION_EDITOR_SETTINGS_CHANGED: {
			_update_settings();
		} break;
		case NOTIFICATION_VISIBILITY_CHANGED: {
			const bool preview_visible = is_visible_in_tree();
			if (!preview_visible) {
				_stop_navigation();
			}
			set_process_internal(preview_visible && radius > 0.0);
		} break;
		case NOTIFICATION_EXIT_TREE:
		case NOTIFICATION_FOCUS_EXIT:
		case NOTIFICATION_WM_WINDOW_FOCUS_OUT:
		case NOTIFICATION_APPLICATION_FOCUS_OUT: {
			_stop_navigation();
		} break;
		case NOTIFICATION_INTERNAL_PROCESS: {
			const float delta = get_process_delta_time();
			controller->update_freelook(delta);
			controller->update_camera(delta);
		} break;
	}
}

#endif // TOOLS_ENABLED

