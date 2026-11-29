#include "crimson_authoring_preview_camera.h"

#ifdef TOOLS_ENABLED

#include "core/input/input.h"
#include "core/object/callable_mp.h"
#include "editor/settings/editor_settings.h"
#include "scene/3d/camera_3d.h"
#include "scene/main/viewport.h"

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

void CrimsonAuthoringPreviewCamera::_apply_camera() {
	Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
	if (!camera || !camera->is_inside_tree() || radius <= 0.0) {
		return;
	}
	camera->set_global_transform(controller->interp_to_camera_transform());
	const real_t fov = CLAMP(base_fov * controller->cursor.fov_scale, real_t(1.0), real_t(179.0));
	if (!Math::is_equal_approx(camera->get_fov(), fov)) {
		camera->set_fov(fov);
	}
}

void CrimsonAuthoringPreviewCamera::set_preview_camera(Camera3D *p_camera) {
	_stop_navigation();
	camera_id = p_camera ? p_camera->get_instance_id() : ObjectID();
	radius = 0.0;
	set_process_internal(false);
}

void CrimsonAuthoringPreviewCamera::frame(const Vector3 &p_focus, real_t p_radius, const Vector3 &p_camera_direction, real_t p_distance_scale) {
	Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
	ERR_FAIL_NULL(camera);
	const real_t next_radius = MAX(p_radius, real_t(0.05));
	Controller::Cursor &cursor = controller->cursor;
	frame_distance = next_radius * p_distance_scale;
	base_fov = camera->get_fov();
	if (radius <= 0.0) {
		const Vector3 direction = p_camera_direction.normalized();
		cursor.pos_x = p_focus.x;
		cursor.pos_y = p_focus.y;
		cursor.pos_z = p_focus.z;
		cursor.x_rot = Math::asin(CLAMP(direction.y, real_t(-1.0), real_t(1.0)));
		cursor.y_rot = -Math::atan2(direction.x, direction.z);
		cursor.unsnapped_x_rot = cursor.x_rot;
		cursor.unsnapped_y_rot = cursor.y_rot;
		cursor.distance = frame_distance;
		cursor.fov_scale = 1.0;
	} else if (focus != p_focus || radius != next_radius) {
		const double scale = next_radius / radius;
		cursor.pos_x = p_focus.x + (cursor.pos_x - focus.x) * scale;
		cursor.pos_y = p_focus.y + (cursor.pos_y - focus.y) * scale;
		cursor.pos_z = p_focus.z + (cursor.pos_z - focus.z) * scale;
		cursor.distance *= scale;
		if (controller->is_freelook_enabled()) {
			cursor.eye_pos_x = p_focus.x + (cursor.eye_pos_x - focus.x) * scale;
			cursor.eye_pos_y = p_focus.y + (cursor.eye_pos_y - focus.y) * scale;
			cursor.eye_pos_z = p_focus.z + (cursor.eye_pos_z - focus.z) * scale;
		}
	}
	const bool scale_changed = radius != next_radius;
	focus = p_focus;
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

