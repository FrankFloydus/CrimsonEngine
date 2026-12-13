#pragma once

#ifdef TOOLS_ENABLED

#include "core/input/shortcut.h"
#include "core/math/aabb.h"
#include "scene/debugger/view_3d_controller.h"
#include "scene/gui/subviewport_container.h"

class BoxContainer;
class Button;
class Camera3D;

class CrimsonAuthoringPreviewCamera : public SubViewportContainer {
	GDCLASS(CrimsonAuthoringPreviewCamera, SubViewportContainer);

	Ref<View3DController> controller;
	ObjectID camera_id;
	ObjectID ground_grid_id;
	ObjectID human_reference_id;
	AABB asset_bounds;
	Vector3 asset_focus;
	Vector3 camera_direction;
	real_t asset_radius = 0.0;
	real_t distance_scale = 1.0;
	bool human_reference_visible = true;

	Vector3 focus;
	real_t radius = 0.0;
	real_t frame_distance = 0.0;
	real_t base_fov = 42.0;
	float speed_setting = 5.0;
	bool speed_zoom_link = false;
	int activation_modifier = 0;
	bool rmb_navigation_available[3] = {};
	Ref<Shortcut> rmb_navigation_modifiers[3][2];

	void _update_settings();
	void _update_freelook_speed();
	void _update_ground_grid(const Vector3 &p_camera_position);
	void _show_human_reference(bool p_visible);
	void _frame_preview();
	void _apply_camera();
	void _focus_asset(bool p_frame);
	void _stop_freelook();
	void _stop_navigation();
	bool _can_start_rmb_freelook(const Ref<InputEventMouseButton> &p_event) const;
	bool _handle_freelook_input(const Ref<InputEvent> &p_event);

protected:
	void _notification(int p_what);

public:
	void set_preview_camera(Camera3D *p_camera);
	Button *add_human_reference_toggle(BoxContainer *p_parent);
	void set_asset_bounds(const AABB &p_bounds);
	void frame(const Vector3 &p_focus, real_t p_radius, const Vector3 &p_camera_direction, real_t p_distance_scale);

	void input(const Ref<InputEvent> &p_event) override;
	void gui_input(const Ref<InputEvent> &p_event) override;

	CrimsonAuthoringPreviewCamera();
};

#endif // TOOLS_ENABLED

