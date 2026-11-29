#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

#include "core/input/input_event.h"
#include "core/object/callable_mp.h"
#include "core/templates/hash_set.h"
#include "editor/editor_string_names.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/check_box.h"
#include "scene/gui/box_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/tab_container.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"

namespace {
Vector2 surface_axes(const Vector3 &p_point) {
	return Vector2(p_point.x, p_point.z);
}

Vector2 sample_bounds_center(const Rect2i &p_extent) {
	return Vector2(p_extent.position) + Vector2(p_extent.size - Vector2i(1, 1)) * real_t(0.5);
}

real_t transfer_ring_radius(Camera3D *p_camera, const Vector3 &p_center) {
	if (p_camera->is_position_behind(p_center)) {
		return 0.0;
	}
	const Vector3 camera_right = p_camera->get_camera_transform().basis.get_column(0).normalized();
	const real_t pixels = p_camera->unproject_position(p_center).distance_to(p_camera->unproject_position(p_center + camera_right));
	return pixels > CMP_EPSILON ? 61.0 * EDSCALE / pixels : 0.0;
}
} // namespace

bool CrimsonTerrainEditorPlugin::_is_sculpt_region_tool(BrushMode p_mode) {
	return p_mode == BrushMode::REGION_COPY_PASTE || p_mode == BrushMode::REGION_MIRROR;
}

Vector2 CrimsonTerrainEditorPlugin::_get_sculpt_mirror_point(CrimsonTerrain *p_terrain) const {
	if (sculpt_mirror_terrain == p_terrain->get_instance_id()) {
		return sculpt_mirror_point;
	}
	const real_t pitch = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
	return sample_bounds_center(p_terrain->get_editor_terrain_height_extent()) * pitch;
}

Transform3D CrimsonTerrainEditorPlugin::_get_sculpt_mirror_pivot(CrimsonTerrain *p_terrain) const {
	const int axis = (region_mirror_direction->get_selected_id() % 4) / 2;
	const real_t pitch = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
	Vector2 center = sample_bounds_center(p_terrain->get_editor_terrain_height_extent()) * pitch;
	center[axis] = _get_sculpt_mirror_point(p_terrain)[axis];
	Vector3 point(center.x, 0.0, center.y);
	Vector3 ground;
	Vector3 normal;
	if (p_terrain->sample_foliage_surface(center, ground, normal)) {
		point.y = ground.y;
	}
	const Basis orientation = p_terrain->get_global_basis().orthonormalized();
	return Transform3D(orientation, p_terrain->to_global(point) + orientation.get_column(1) * 10.0);
}

void CrimsonTerrainEditorPlugin::_draw_sculpt_region_gizmo(Control *p_overlay) {
	CrimsonTerrain *terrain = _get_terrain();
	Node3DEditorViewport *view = Object::cast_to<Node3DEditorViewport>(p_overlay->get_parent());
	if (!terrain || !view) {
		return;
	}
	Camera3D *camera = view->get_camera_3d();
	if (sculpt_mode != BrushMode::REGION_MIRROR) {
		_draw_transfer_gizmo(p_overlay, camera, terrain);
		return;
	}
	const int axis = (region_mirror_direction->get_selected_id() % 4) / 2;
	const int across = 1 - axis;
	const Rect2i loaded = terrain->get_editor_terrain_height_extent();
	if (!loaded.has_area()) {
		return;
	}
	const real_t pitch = real_t(terrain->get_cell_size()) / terrain->get_height_segments_per_cell();
	const Vector2 size = Vector2(loaded.size - Vector2i(1, 1)) * pitch;
	Vector2 local = _get_sculpt_mirror_point(terrain);
	local[axis] = Math::round(local[axis] / pitch) * pitch;
	const Color color = p_overlay->get_theme_color(SNAME("accent_color"), EditorStringName(Editor));
	Vector2 previous;
	bool previous_visible = false;
	for (int i = 0; i <= 64; ++i) {
		local[across] = loaded.position[across] * pitch + size[across] * (real_t(i) / 64);
		Vector3 point(local.x, 0, local.y);
		Vector3 sampled;
		Vector3 normal;
		if (terrain->sample_foliage_surface(local, sampled, normal)) {
			point.y = sampled.y;
		}
		const Vector3 world = terrain->to_global(point);
		const bool visible = !camera->is_position_behind(world);
		if (visible) {
			const Vector2 screen = camera->unproject_position(world);
			if (previous_visible) {
				p_overlay->draw_line(previous, screen, color, 2.0 * EDSCALE, true);
			}
			previous = screen;
		}
		previous_visible = visible;
	}
	_draw_terrain_translation_gizmo(p_overlay, camera, _get_sculpt_mirror_pivot(terrain), axis == 0 ? 1 : 4, sculpt_region_drag_axes);
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::_forward_mirror_input(CrimsonTerrain *p_terrain, Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
		if (key->get_keycode() == Key::ENTER || key->get_keycode() == Key::KP_ENTER) {
			_apply_sculpt_region();
			return AFTER_GUI_INPUT_STOP;
		}
		if (key->get_keycode() == Key::ESCAPE) {
			_cancel_sculpt_region();
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
	}
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const bool left = button.is_valid() && button->get_button_index() == MouseButton::LEFT;
	const bool dragging = sculpt_region_drag_camera == p_camera->get_instance_id();
	if (dragging && ((left && !button->is_pressed()) || (motion.is_valid() && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT)))) {
		sculpt_region_drag_camera = ObjectID();
		sculpt_region_drag_axes = 0;
		update_overlays();
		return AFTER_GUI_INPUT_STOP;
	}
	const int axis = (region_mirror_direction->get_selected_id() % 4) / 2;
	const int axes = axis == 0 ? 1 : 4;
	if (left && button->is_pressed() && !button->is_alt_pressed() && !button->get_button_mask().has_flag(MouseButtonMask::MIDDLE) && !button->get_button_mask().has_flag(MouseButtonMask::RIGHT)) {
		const Transform3D pivot = _get_sculpt_mirror_pivot(p_terrain);
		const Vector2 pixel = button->get_position();
		if (_pick_terrain_translation_gizmo(p_camera, pivot, pixel, axes) && _terrain_translation_gizmo_contact(p_camera, pixel, pivot, axes, sculpt_region_drag_contact)) {
			sculpt_region_drag_camera = p_camera->get_instance_id();
			sculpt_region_drag_axes = axes;
			sculpt_region_drag_anchor = pivot.origin;
			sculpt_mirror_point = _get_sculpt_mirror_point(p_terrain);
			sculpt_mirror_terrain = p_terrain->get_instance_id();
			update_overlays();
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (!dragging || motion.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Transform3D pivot(p_terrain->get_global_basis().orthonormalized(), sculpt_region_drag_anchor);
	Vector3 contact;
	if (_terrain_translation_gizmo_contact(p_camera, motion->get_position(), pivot, sculpt_region_drag_axes, contact)) {
		const Vector3 local = p_terrain->to_local(pivot.origin + contact - sculpt_region_drag_contact);
		const real_t position = local[axis == 0 ? 0 : 2];
		const Rect2i loaded = p_terrain->get_editor_terrain_height_extent();
		const real_t pitch = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
		if (loaded.has_area()) {
			sculpt_mirror_point[axis] = CLAMP(position, loaded.position[axis] * pitch, (loaded.get_end()[axis] - 1) * pitch);
		}
		update_overlays();
	}
	return AFTER_GUI_INPUT_STOP;
}

void CrimsonTerrainEditorPlugin::_reset_sculpt_region_action() {
	if (sculpt_mode == BrushMode::REGION_MIRROR) {
		sculpt_mirror_terrain = ObjectID();
	} else if (!sculpt_height_clipboard.is_empty()) {
		sculpt_height_clipboard.erase("gizmo_height_fit");
		sculpt_height_clipboard.erase("gizmo_height_fit_bottom");
		_restore_region_paste_transform();
	} else {
		sculpt_gizmo_terrain = ObjectID();
		_ensure_region_gizmo(_get_terrain());
	}
	_cancel_sculpt_region();
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_restore_region_paste_transform() {
	const Vector2 center = sculpt_height_clipboard.get("gizmo_source_center", Vector2());
	const real_t bottom = sculpt_height_clipboard.get("gizmo_source_bottom", 0.0);
	const Vector3 original(center.x, real_t(sculpt_height_clipboard.get("gizmo_source_origin_y", bottom)), center.y);
	sculpt_gizmo_center = original;
	sculpt_gizmo_size = sculpt_height_clipboard.get("gizmo_source_base_size", sculpt_height_clipboard.get("gizmo_source_size", Vector2()));
	sculpt_gizmo_height = sculpt_height_clipboard.get("gizmo_source_base_height", sculpt_height_clipboard.get("gizmo_source_height", 1.0));
	const Vector3 scale = sculpt_height_clipboard.get("gizmo_source_scale", Vector3(1, 1, 1));
	const real_t angle = Math::rad_to_deg(real_t(sculpt_height_clipboard.get("gizmo_source_rotation", 0.0)));
	region_paste_rotation->set_value_no_signal(angle);
	for (int axis = 0; axis < 3; ++axis) {
		region_gizmo_scale[axis]->set_value_no_signal(scale[axis]);
	}
	if (CrimsonTerrain *terrain = _get_terrain()) {
		sculpt_gizmo_terrain = terrain->get_instance_id();
	}
}

void CrimsonTerrainEditorPlugin::_show_sculpt_region_preview(CrimsonTerrain *p_terrain, const Vector3 &p_at) {
	if (sculpt_mode != BrushMode::REGION_COPY_PASTE || sculpt_region_points.size() != 1) {
		_hide_brush_ring();
		return;
	}

	const Vector2 first = surface_axes(p_terrain->to_local(sculpt_region_points[0]));
	const Vector2 opposite = surface_axes(p_terrain->to_local(p_at));
	const Vector2 corners[] = { first, Vector2(opposite.x, first.y), opposite, Vector2(first.x, opposite.y) };

	MeshInstance3D *preview = _get_sculpt_path_preview(p_terrain, Color(0.42, 0.88, 1.0));
	const Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	bool started = false;
	const real_t sample_spacing = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
	for (int side = 0; side < 4; ++side) {
		const Vector2 from = corners[side];
		const Vector2 to = corners[(side + 1) % 4];
		const int segments = CLAMP(int(Math::ceil(from.distance_to(to) / sample_spacing)), 1, 64);
		Vector3 previous;
		bool previous_valid = false;
		for (int i = 0; i <= segments; ++i) {
			Vector3 point;
			Vector3 normal;
			const bool valid = p_terrain->sample_foliage_surface(from.lerp(to, real_t(i) / segments), point, normal);
			if (valid && previous_valid) {
				if (!started) {
					mesh->surface_begin(Mesh::PRIMITIVE_LINES);
					started = true;
				}
				mesh->surface_add_vertex(previous + Vector3(0, 0.22, 0));
				mesh->surface_add_vertex(point + Vector3(0, 0.22, 0));
			}
			previous = point;
			previous_valid = valid;
		}
	}
	if (started) {
		mesh->surface_end();
	}
	preview->set_transform(Transform3D());
	preview->set_visible(started);
}

Vector3 CrimsonTerrainEditorPlugin::_region_gizmo_scale() const {
	Vector3 scale(region_gizmo_scale[0]->get_value(), region_gizmo_scale[1]->get_value(), region_gizmo_scale[2]->get_value());
	for (int i : { 0, 2 }) {
		if (Math::abs(scale[i]) < 0.01) {
			scale[i] = scale[i] < 0 ? -0.01 : 0.01;
		}
	}
	return scale;
}

Vector3 CrimsonTerrainEditorPlugin::_region_gizmo_paste_scale() const {
	const Vector2 source_size = sculpt_height_clipboard.get("gizmo_source_size", sculpt_gizmo_size);
	const real_t source_height = sculpt_height_clipboard.get("gizmo_source_height", sculpt_gizmo_height);
	const real_t height_fit = sculpt_height_clipboard.get("gizmo_height_fit", 1.0);
	const Vector3 dimensions(sculpt_gizmo_size.x / source_size.x, height_fit * sculpt_gizmo_height / source_height, sculpt_gizmo_size.y / source_size.y);
	return _region_gizmo_scale() * dimensions;
}

bool CrimsonTerrainEditorPlugin::_has_region_gizmo(const CrimsonTerrain *p_terrain) const {
	return p_terrain && sculpt_gizmo_terrain == p_terrain->get_instance_id() && sculpt_gizmo_size.is_finite() &&
			sculpt_gizmo_size.x != 0.0 && sculpt_gizmo_size.y != 0.0;
}

void CrimsonTerrainEditorPlugin::_ensure_region_gizmo(CrimsonTerrain *p_terrain) {
	if (!p_terrain || !p_terrain->has_terrain() || _has_region_gizmo(p_terrain)) {
		return;
	}
	if (!sculpt_height_clipboard.is_empty()) {
		_restore_region_paste_transform();
		return;
	}
	const real_t cell = p_terrain->get_cell_size();
	const Rect2i loaded = p_terrain->get_editor_terrain_height_extent();
	if (!loaded.has_area()) {
		return;
	}
	const real_t pitch = cell / p_terrain->get_height_segments_per_cell();
	const real_t side = cell + pitch;
	const Vector2 center = sample_bounds_center(loaded) * pitch;
	sculpt_gizmo_terrain = p_terrain->get_instance_id();
	sculpt_gizmo_center = Vector3(center.x, 0.0, center.y);
	sculpt_gizmo_size = Vector2(side, side);
	sculpt_gizmo_height = 2.0;
	region_paste_rotation->set_value_no_signal(0.0);
	for (SpinBox *control : region_gizmo_scale) {
		control->set_value_no_signal(1.0);
	}
	_fit_region_source_height(p_terrain);
}

Transform3D CrimsonTerrainEditorPlugin::_get_region_gizmo_pivot(CrimsonTerrain *p_terrain) const {
	const real_t yaw = Math::deg_to_rad(real_t(region_paste_rotation->get_value()));
	return Transform3D(p_terrain->get_global_basis().orthonormalized() * Basis(Vector3(0, 1, 0), -yaw), p_terrain->to_global(sculpt_gizmo_center));
}

void CrimsonTerrainEditorPlugin::_draw_transfer_gizmo(Control *p_overlay, Camera3D *p_camera, CrimsonTerrain *p_terrain) {
	if (!_has_region_gizmo(p_terrain)) {
		return;
	}
	const Transform3D pivot = _get_region_gizmo_pivot(p_terrain);
	const Vector3 scale = _region_gizmo_scale();
	const real_t angle = Math::deg_to_rad(real_t(region_paste_rotation->get_value()));
	const Vector2 half = (sculpt_gizmo_size * surface_axes(scale)).abs() * 0.5;
	const real_t top = sculpt_gizmo_height * scale.y;
	const Color color = p_overlay->get_theme_color(SNAME("accent_color"), EditorStringName(Editor));
	Vector3 corners[8];
	for (int i = 0; i < 8; ++i) {
		const Vector2 offset = Vector2((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y).rotated(angle);
		corners[i] = p_terrain->to_global(sculpt_gizmo_center + Vector3(offset.x, (i & 4) ? top : 0.0, offset.y));
	}
	for (int i = 0; i < 8; ++i) {
		for (int axis = 0; axis < 3; ++axis) {
			const int j = i | (1 << axis);
			if (j != i && !p_camera->is_position_behind(corners[i]) && !p_camera->is_position_behind(corners[j])) {
				p_overlay->draw_line(p_camera->unproject_position(corners[i]), p_camera->unproject_position(corners[j]), Color(color, axis == 2 ? 0.48 : 0.85), 1.5 * EDSCALE, true);
			}
		}
	}
	const int operation = region_gizmo_operation->get_selected_id();
	if (operation != 1) {
		_draw_terrain_translation_gizmo(p_overlay, p_camera, pivot, 7, sculpt_region_drag_axes, operation == 2);
		return;
	}
	const real_t radius = transfer_ring_radius(p_camera, pivot.origin);
	if (radius <= 0.0) {
		return;
	}
	const Color axis_color = p_overlay->get_theme_color(SNAME("axis_y_color"), EditorStringName(Editor));
	Vector2 previous;
	bool previous_visible = false;
	for (int i = 0; i <= 64; ++i) {
		const real_t phase = real_t(Math::TAU) * i / 64;
		const Vector3 point = pivot.xform(Vector3(Math::cos(phase), 0, Math::sin(phase)) * radius);
		const bool visible = !p_camera->is_position_behind(point);
		if (visible) {
			const Vector2 pixel = p_camera->unproject_position(point);
			if (previous_visible) {
				p_overlay->draw_line(previous, pixel, axis_color, 2.0 * EDSCALE, true);
			}
			previous = pixel;
		}
		previous_visible = visible;
	}
}

void CrimsonTerrainEditorPlugin::_update_region_gizmo_bounds(CrimsonTerrain *p_terrain) {
	const real_t pitch = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
	const Vector3 from = p_terrain->to_local(sculpt_region_points[0]);
	const Vector3 to = p_terrain->to_local(sculpt_region_points[1]);
	const Vector2 first = (surface_axes(from) / pitch).round() * pitch;
	const Vector2 last = (surface_axes(to) / pitch).round() * pitch;
	sculpt_gizmo_size = (last - first).abs() + Vector2(pitch, pitch);
	const Vector2 center = (first + last) * 0.5;
	sculpt_gizmo_center = Vector3(center.x, MIN(from.y, to.y), center.y);
	sculpt_gizmo_height = 2.0;
	sculpt_gizmo_terrain = p_terrain->get_instance_id();
	region_paste_rotation->set_value_no_signal(0.0);
	for (SpinBox *control : region_gizmo_scale) {
		control->set_value_no_signal(1.0);
	}
}

void CrimsonTerrainEditorPlugin::_fit_region_source_height(CrimsonTerrain *p_terrain) {
	constexpr real_t VERTICAL_MARGIN = 3.0;
	const int segments = p_terrain->get_height_segments_per_cell();
	const Vector2i grid = p_terrain->get_cell_count() * segments;
	const real_t inverse_pitch = real_t(segments) / p_terrain->get_cell_size();
	const Vector2 center = surface_axes(sculpt_gizmo_center);
	const Vector2 half = sculpt_gizmo_size.abs() * 0.5;
	const Vector2i begin = ((center - half) * inverse_pitch).ceil().clamp(Vector2(), Vector2(grid));
	const Vector2i end = ((center + half) * inverse_pitch).floor().clamp(Vector2(), Vector2(grid));
	const PackedFloat32Array samples = p_terrain->get_heights();
	const float *heights = samples.ptr();
	real_t minimum = INFINITY;
	real_t maximum = -INFINITY;
	for (int z = begin.y; z <= end.y; ++z) {
		for (int x = begin.x; x <= end.x; ++x) {
			if (!p_terrain->is_editor_terrain_height_sample_loaded(Vector2i(x, z))) {
				continue;
			}
			const real_t height = heights[z * (grid.x + 1) + x];
			minimum = MIN(minimum, height);
			maximum = MAX(maximum, height);
		}
	}
	if (Math::is_finite(minimum) && Math::is_finite(maximum)) {
		sculpt_gizmo_center.y = minimum - VERTICAL_MARGIN;
		sculpt_gizmo_height = maximum - minimum + 2.0 * VERTICAL_MARGIN;
	}
}

void CrimsonTerrainEditorPlugin::_fit_region_gizmo_to_selection() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	_ensure_region_gizmo(terrain);
	const Dictionary before = _capture_region_gizmo_state();
	if (_fit_region_bounds_to_selection(terrain)) {
		_commit_region_gizmo_state(terrain, TTR("Fit Terrain Gizmo to Selection"), before);
	}
}

bool CrimsonTerrainEditorPlugin::_fit_region_bounds_to_selection(CrimsonTerrain *p_terrain) {
	const Dictionary state = p_terrain->get_height_region_mask_state();
	const Rect2 rect = state.get("rectangle", Rect2());
	Vector2 minimum = rect.position;
	Vector2 maximum = rect.get_end();
	if (!rect.has_area()) {
		const Dictionary blocks = state.get("selection", Dictionary());
		const real_t pitch = state.get("step", 0.0);
		const int side = state.get("block_side", 0);
		minimum = Vector2(INFINITY, INFINITY);
		maximum = Vector2(-INFINITY, -INFINITY);
		for (const KeyValue<Variant, Variant> &entry : blocks) {
			const Vector2i origin = Vector2i(entry.key) * side;
			const PackedFloat32Array weights = entry.value;
			for (int index = 0; index < weights.size(); ++index) {
				if (weights[index] > 0.0f) {
					const Vector2 point = Vector2(origin + Vector2i(index % side, index / side)) * pitch;
					minimum = minimum.min(point);
					maximum = maximum.max(point);
				}
			}
		}
		if (!minimum.is_finite()) {
			const real_t cell_extent = p_terrain->get_cell_size();
			for (const Vector2i &cell : p_terrain->get_selected_terrain_components()) {
				const Vector2 first = Vector2(cell) * cell_extent;
				minimum = minimum.min(first);
				maximum = maximum.max(first + Vector2(cell_extent, cell_extent));
			}
		}
	}
	if (!minimum.is_finite() || !maximum.is_finite()) {
		return false;
	}
	const Vector3 scale = _region_gizmo_scale();
	sculpt_region_points.clear();
	sculpt_region_points.push_back(p_terrain->to_global(Vector3(minimum.x, 0, minimum.y)));
	sculpt_region_points.push_back(p_terrain->to_global(Vector3(maximum.x, 0, maximum.y)));
	_update_region_gizmo_bounds(p_terrain);
	_fit_region_source_height(p_terrain);
	// A negative widget scale is absorbed by the fitted base dimension.
	sculpt_gizmo_size /= surface_axes(scale);
	sculpt_gizmo_height /= scale.y;
	for (int axis = 0; axis < 3; ++axis) {
		region_gizmo_scale[axis]->set_value_no_signal(scale[axis]);
	}
	// Fitting a new selection restores the copied samples' original vertical mapping.
	sculpt_height_clipboard.erase("gizmo_height_fit");
	sculpt_height_clipboard.erase("gizmo_height_fit_bottom");
	_cancel_sculpt_region();
	_hide_brush_ring();
	_refresh_sculpt_controls();
	update_overlays();
	return true;
}

Dictionary CrimsonTerrainEditorPlugin::_capture_region_gizmo_state() const {
	Dictionary state;
	state["terrain"] = uint64_t(sculpt_gizmo_terrain);
	state["center"] = sculpt_gizmo_center;
	state["size"] = sculpt_gizmo_size;
	state["height"] = sculpt_gizmo_height;
	state["rotation"] = region_paste_rotation->get_value();
	state["scale"] = _region_gizmo_scale();
	state["clipboard"] = sculpt_height_clipboard.duplicate(true);
	return state;
}

void CrimsonTerrainEditorPlugin::_apply_region_gizmo_state(const Dictionary &p_state) {
	const ObjectID terrain_id{ uint64_t(p_state["terrain"]) };
	if (!ObjectDB::get_instance<CrimsonTerrain>(terrain_id)) {
		return;
	}
	sculpt_gizmo_terrain = terrain_id;
	sculpt_gizmo_center = p_state["center"];
	sculpt_gizmo_size = p_state["size"];
	sculpt_gizmo_height = p_state["height"];
	region_paste_rotation->set_value_no_signal(p_state["rotation"]);
	const Vector3 scale = p_state["scale"];
	for (int axis = 0; axis < 3; ++axis) {
		region_gizmo_scale[axis]->set_value_no_signal(scale[axis]);
	}
	const Dictionary clipboard = p_state["clipboard"];
	sculpt_height_clipboard = clipboard.duplicate(true);
	_cancel_sculpt_region();
	_refresh_sculpt_controls();
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_commit_region_gizmo_state(CrimsonTerrain *p_terrain, const String &p_action, const Dictionary &p_before) {
	const Dictionary after = _capture_region_gizmo_state();
	if (p_before == after) {
		return;
	}
	EditorUndoRedoManager *manager = EditorUndoRedoManager::get_singleton();
	manager->create_action(p_action, UndoRedo::MERGE_DISABLE, p_terrain, false, false);
	UndoRedo *history = manager->get_history_for_object(p_terrain).undo_redo;
	history->add_do_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_region_gizmo_state).bind(after));
	history->add_undo_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_region_gizmo_state).bind(p_before));
	manager->commit_action(false);
}

void CrimsonTerrainEditorPlugin::_snap_region_gizmo_to_grid() {
	CrimsonTerrain *terrain = _get_terrain();
	const int mode = region_gizmo_snap->get_selected_id();
	if (mode == 0 || sculpt_mode != BrushMode::REGION_COPY_PASTE || !_has_region_gizmo(terrain)) {
		return;
	}
	const real_t cell = terrain->get_cell_size();
	const real_t pitch = mode == 2 ? cell : cell / terrain->get_height_segments_per_cell();
	sculpt_gizmo_center = sculpt_gizmo_center.snapped(Vector3(pitch, pitch, pitch));
	const real_t yaw = Math::snapped(real_t(region_paste_rotation->get_value()), real_t(90));
	region_paste_rotation->set_value_no_signal(Math::wrapf(yaw, real_t(-180), real_t(180)));
}

void CrimsonTerrainEditorPlugin::_fit_region_gizmo_heights() {
	CrimsonTerrain *terrain = _get_terrain();
	const real_t relief = sculpt_height_clipboard.get("gizmo_source_relief", 0.0);
	if (!_has_region_gizmo(terrain) || relief <= CMP_EPSILON) {
		return;
	}
	_finish_stroke();
	const Dictionary before = _capture_region_gizmo_state();
	sculpt_height_clipboard["gizmo_height_fit"] = real_t(sculpt_height_clipboard.get("gizmo_source_height", relief)) / relief;
	sculpt_height_clipboard["gizmo_height_fit_bottom"] = sculpt_height_clipboard.get("gizmo_data_bottom", 0.0);
	_commit_region_gizmo_state(terrain, TTR("Fit Terrain Heights to Gizmo"), before);
	update_overlays();
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::_forward_region_gizmo_input(CrimsonTerrain *p_terrain, Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	_ensure_region_gizmo(p_terrain);
	const bool available = _has_region_gizmo(p_terrain);
	const bool draw_bounds = region_draw_button->is_pressed();
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
		const Key code = key->get_keycode();
		if (code == Key::ENTER || code == Key::KP_ENTER) {
			_apply_sculpt_region();
			return AFTER_GUI_INPUT_STOP;
		}
		if (code == Key::ESCAPE) {
			_finish_stroke();
			_cancel_sculpt_region();
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		if (available && !key->is_alt_pressed() && !key->is_command_or_control_pressed() && (code == Key::W || code == Key::E || code == Key::R)) {
			_finish_stroke();
			region_gizmo_operation->select(code == Key::W ? 0 : (code == Key::E ? 1 : 2));
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const bool left = button.is_valid() && button->get_button_index() == MouseButton::LEFT;
	const bool dragging = sculpt_region_drag_camera == p_camera->get_instance_id();
	if (dragging && ((left && !button->is_pressed()) || (motion.is_valid() && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT)))) {
		if (draw_bounds && sculpt_region_points.size() == 2) {
			_fit_region_source_height(p_terrain);
			_cancel_sculpt_region();
		}
		sculpt_region_drag_camera = ObjectID();
		sculpt_region_drag_axes = 0;
		sculpt_region_drawing = false;
		update_overlays();
		return AFTER_GUI_INPUT_STOP;
	}
	const bool pressed = left && button->is_pressed();
	if (stroke_active) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!(pressed || motion.is_valid())) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouse> mouse = p_event;
	if (mouse->is_alt_pressed() || mouse->get_button_mask().has_flag(MouseButtonMask::MIDDLE) || mouse->get_button_mask().has_flag(MouseButtonMask::RIGHT)) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector2 pixel = mouse->get_position();
	const int operation = region_gizmo_operation->get_selected_id();
	const Transform3D pivot = _get_region_gizmo_pivot(p_terrain);
	if (!draw_bounds && available && pressed) {
		int axes = 0;
		if (operation == 1) {
			const real_t radius = transfer_ring_radius(p_camera, pivot.origin);
			Vector3 contact;
			if (radius > 0.0 && _terrain_translation_gizmo_contact(p_camera, pixel, pivot, 5, contact) && Math::abs(contact.length() / radius - 1.0) < 0.14) {
				axes = 5;
			}
		} else {
			axes = _pick_terrain_translation_gizmo(p_camera, pivot, pixel, 7);
		}
		if (axes != 0 && _terrain_translation_gizmo_contact(p_camera, pixel, pivot, axes, sculpt_region_drag_contact)) {
			sculpt_region_drag_camera = p_camera->get_instance_id();
			sculpt_region_drag_axes = axes;
			sculpt_region_drag_anchor = pivot.origin;
			sculpt_region_drag_scale = _region_gizmo_scale();
			sculpt_region_drag_rotation = region_paste_rotation->get_value();
			return AFTER_GUI_INPUT_STOP;
		}
	}
	if (dragging && motion.is_valid() && sculpt_region_drag_axes != 0) {
		const Basis orientation = p_terrain->get_global_basis().orthonormalized() * Basis(Vector3(0, 1, 0), -Math::deg_to_rad(sculpt_region_drag_rotation));
		Vector3 contact;
		if (_terrain_translation_gizmo_contact(p_camera, pixel, Transform3D(orientation, sculpt_region_drag_anchor), sculpt_region_drag_axes, contact)) {
			const Vector3 change = contact - sculpt_region_drag_contact;
			if (operation == 0) {
				sculpt_gizmo_center = p_terrain->to_local(sculpt_region_drag_anchor + change);
				_snap_region_gizmo_to_grid();
			} else if (operation == 1) {
				const Vector3 start = orientation.xform_inv(sculpt_region_drag_contact);
				const Vector3 end = orientation.xform_inv(contact);
				const real_t delta = Math::rad_to_deg(Math::atan2(end.z, end.x) - Math::atan2(start.z, start.x));
				region_paste_rotation->set_value_no_signal(Math::wrapf(sculpt_region_drag_rotation + delta, real_t(-180), real_t(180)));
				_snap_region_gizmo_to_grid();
			} else {
				const Vector3 basis_scale = p_terrain->get_global_basis().get_scale().abs();
				const Vector3 size = Vector3(sculpt_gizmo_size.x * 0.5, sculpt_gizmo_height, sculpt_gizmo_size.y * 0.5) * basis_scale;
				const Vector3 delta = orientation.xform_inv(change) / size;
				for (int axis = 0; axis < 3; ++axis) {
					if (sculpt_region_drag_axes & (1 << axis)) {
						region_gizmo_scale[axis]->set_value_no_signal(sculpt_region_drag_scale[axis] + delta[axis]);
					}
				}
			}
			update_overlays();
		}
		return AFTER_GUI_INPUT_STOP;
	}
	// Mouse interaction outside the transform handles uses the selected landscape brush.
	if (!draw_bounds) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!pressed && !sculpt_region_drawing && sculpt_region_points.size() != 1) {
		return AFTER_GUI_INPUT_PASS;
	}
	Vector3 hit;
	if (!p_terrain->raycast_height_editor(p_camera->project_ray_origin(pixel), p_camera->project_ray_normal(pixel), hit)) {
		return AFTER_GUI_INPUT_STOP;
	}
	if (pressed || sculpt_region_drawing) {
		if (sculpt_region_points.is_empty()) {
			sculpt_region_points.push_back(hit);
		} else if (sculpt_region_points.size() == 1) {
			sculpt_region_points.push_back(hit);
			_update_region_gizmo_bounds(p_terrain);
		} else {
			sculpt_region_points.write[1] = hit;
			_update_region_gizmo_bounds(p_terrain);
		}
		sculpt_region_drag_camera = p_camera->get_instance_id();
		sculpt_region_drawing = true;
	}
	_show_sculpt_region_preview(p_terrain, hit);
	_refresh_sculpt_controls();
	update_overlays();
	return AFTER_GUI_INPUT_STOP;
}

void CrimsonTerrainEditorPlugin::_sculpt_region_settings_changed(double p_value) {
	_snap_region_gizmo_to_grid();
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_apply_sculpt_region() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	if (sculpt_mode == BrushMode::REGION_MIRROR) {
		const Dictionary before = terrain->get_paint_weights();
		const Dictionary visibility = terrain->get_visibility_edit_layer_state();
		terrain->begin_height_stroke(true);
		terrain->mirror_landscape_editor(_get_sculpt_mirror_point(terrain), region_mirror_direction->get_selected_id(), region_mirror_smoothing->get_value());
		_commit_terrain_region(terrain, TTR("Mirror Terrain"), before, &visibility);
		return;
	}
	_paste_sculpt_region(terrain);
}

void CrimsonTerrainEditorPlugin::_copy_sculpt_region(bool p_fit_selection) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	_ensure_region_gizmo(terrain);
	const Dictionary before = p_fit_selection ? _capture_region_gizmo_state() : Dictionary();
	if (p_fit_selection) {
		_fit_region_bounds_to_selection(terrain);
	}
	if (!_has_region_gizmo(terrain)) {
		return;
	}
	const Vector3 scale = _region_gizmo_scale();
	const Vector2 effective_size = sculpt_gizmo_size * surface_axes(scale);
	Dictionary clip = terrain->copy_landscape_editor_region(surface_axes(sculpt_gizmo_center), effective_size.abs(), region_paste_rotation->get_value(),
			sculpt_gizmo_center.y, sculpt_gizmo_height * scale.y, region_apply_to_all_targets->is_pressed());
	if (!clip.is_empty()) {
		if (effective_size.x > 0.0 && effective_size.y > 0.0) {
			clip["gizmo_source_base_size"] = sculpt_gizmo_size;
			clip["gizmo_source_base_height"] = sculpt_gizmo_height;
			clip["gizmo_source_scale"] = scale;
		}
		sculpt_height_clipboard = clip;
		_restore_region_paste_transform();
		_cancel_sculpt_region();
		_refresh_sculpt_controls();
		update_overlays();
	}
	if (p_fit_selection) {
		_commit_region_gizmo_state(terrain, TTR("Copy Terrain Data to Gizmo"), before);
	}
}

void CrimsonTerrainEditorPlugin::_paste_sculpt_region(CrimsonTerrain *p_terrain) {
	if (sculpt_height_clipboard.is_empty() || !_has_region_gizmo(p_terrain)) {
		return;
	}
	const Dictionary before = p_terrain->get_paint_weights();
	const Dictionary visibility = p_terrain->get_visibility_edit_layer_state();
	const real_t falloff = region_smooth_gizmo->is_pressed() ? region_paste_feather->get_value() : 0.0;
	p_terrain->begin_height_stroke(true);
	p_terrain->paste_landscape_editor_region(p_terrain->to_global(sculpt_gizmo_center), sculpt_height_clipboard, _region_gizmo_paste_scale(),
			region_paste_rotation->get_value(), falloff, region_paste_mode->get_selected_id(), region_apply_to_all_targets->is_pressed());
	_commit_terrain_region(p_terrain, TTR("Paste Terrain Region"), before, &visibility);
}

void CrimsonTerrainEditorPlugin::_clear_sculpt_region_data() {
	_finish_stroke();
	sculpt_height_clipboard.clear();
	_refresh_sculpt_controls();
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_commit_terrain_region(CrimsonTerrain *p_terrain, const String &p_action, const Dictionary &p_previous_paint, const Dictionary *p_previous_visibility) {
	Dictionary before;
	Dictionary after;
	p_terrain->end_height_stroke(before, after);
	const Dictionary painted = p_terrain->get_paint_weights();
	const bool paint_changed = painted != p_previous_paint;
	const Dictionary visibility = p_previous_visibility ? p_terrain->get_visibility_edit_layer_state() : Dictionary();
	const bool visibility_changed = p_previous_visibility && visibility != *p_previous_visibility;
	if (before.is_empty() && !paint_changed && !visibility_changed) {
		return;
	}
	EditorUndoRedoManager *manager = EditorUndoRedoManager::get_singleton();
	manager->create_action(p_action, UndoRedo::MERGE_DISABLE, p_terrain);
	if (!before.is_empty()) {
		manager->add_do_method(p_terrain, SNAME("apply_height_patch"), after);
		manager->add_undo_method(p_terrain, SNAME("apply_height_patch"), before);
	}
	if (paint_changed) {
		manager->add_do_method(p_terrain, SNAME("set_paint_weights"), painted);
		manager->add_undo_method(p_terrain, SNAME("set_paint_weights"), p_previous_paint);
	}
	if (visibility_changed) {
		manager->add_do_method(p_terrain, SNAME("set_visibility_edit_layer_state"), visibility);
		manager->add_undo_method(p_terrain, SNAME("set_visibility_edit_layer_state"), *p_previous_visibility);
	}
	manager->commit_action(false);
}

void CrimsonTerrainEditorPlugin::_cancel_sculpt_region() {
	sculpt_region_drag_camera = ObjectID();
	sculpt_region_drag_axes = 0;
	sculpt_region_drawing = false;
	region_draw_button->set_pressed_no_signal(false);
	if (sculpt_region_points.is_empty()) {
		return;
	}
	sculpt_region_points.clear();
	_hide_brush_ring();
	_refresh_sculpt_controls();
}

void CrimsonTerrainEditorPlugin::_clear_sculpt_region_mask() {
	if (CrimsonTerrain *terrain = _get_terrain(); terrain && terrain->has_height_region_mask()) {
		const Dictionary before = terrain->get_height_region_mask_state();
		terrain->clear_height_region_mask();
		EditorUndoRedoManager *manager = EditorUndoRedoManager::get_singleton();
		manager->create_action(TTR("Clear Terrain Region Selection"), UndoRedo::MERGE_DISABLE, terrain);
		manager->add_do_method(terrain, SNAME("clear_height_region_mask"));
		manager->add_undo_method(terrain, SNAME("set_height_region_mask_state"), before);
		manager->commit_action(false);
		_refresh_sculpt_controls();
	}
}

void CrimsonTerrainEditorPlugin::_set_region_selection_usage(bool p_enabled) {
	if (CrimsonTerrain *terrain = _get_terrain()) {
		terrain->set_height_region_mask_enabled(p_enabled);
	}
}

void CrimsonTerrainEditorPlugin::_set_region_selection_inversion(bool p_inverted) {
	if (CrimsonTerrain *terrain = _get_terrain()) {
		terrain->set_height_region_mask_inverted(p_inverted);
	}
}

void CrimsonTerrainEditorPlugin::_queue_region_selection_preview() {
	if (!region_selection_preview_pending) {
		region_selection_preview_pending = true;
		callable_mp(this, &CrimsonTerrainEditorPlugin::_update_region_selection_preview).call_deferred();
	}
}

void CrimsonTerrainEditorPlugin::_remove_region_selection_preview() {
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(region_selection_preview_id)) {
		preview->hide();
		preview->queue_free();
	}
	region_selection_preview_id = ObjectID();
}

void CrimsonTerrainEditorPlugin::_update_region_selection_preview() {
	region_selection_preview_pending = false;
	if (!dock) {
		return;
	}
	CrimsonTerrain *terrain = _get_terrain();
	const int tab = tabs->get_current_tab();
	const bool sculpt_or_paint = tab == TAB_SCULPT || tab == TAB_PAINT;
	const bool selection_tool = (tab == TAB_SCULPT && sculpt_mode == BrushMode::REGION_MASK) ||
			(tab == TAB_PAINT && _paint_viewport_tool() == BrushMode::REGION_MASK);
	const bool selected = terrain && terrain->has_height_region_mask();
	const bool controls_visible = terrain && sculpt_or_paint && (selected || selection_tool);
	region_selection_controls->set_visible(controls_visible);
	region_clear_mask_button->set_visible(selected);
	if (controls_visible) {
		region_use_selection->set_pressed_no_signal(terrain->is_height_region_mask_enabled());
		region_invert_selection->set_pressed_no_signal(terrain->is_height_region_mask_inverted());
		region_invert_selection->set_disabled(!terrain->is_height_region_mask_enabled());
	}
	MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(region_selection_preview_id);
	if (!editing || !sculpt_or_paint || !selected || (!selection_tool && !terrain->is_height_region_mask_enabled())) {
		if (preview) {
			preview->hide();
		}
		return;
	}

	const Dictionary selection = terrain->get_height_region_mask_state();
	const Dictionary blocks = selection.get("selection", Dictionary());
	const Rect2 rectangle = selection.get("rectangle", Rect2());
	const int block_side = selection.get("block_side", 0);
	const real_t sample_step = selection.get("step", 0.0);
	if (!preview) {
		preview = memnew(MeshInstance3D);
		preview->set_name(SNAME("TerrainRegionSelectionPreview"));
		preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
		material->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
		material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		preview->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		preview->set_mesh(mesh);
		terrain->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		region_selection_preview_id = preview->get_instance_id();
	}
	const Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	bool started = false;
	const auto add_quad = [&](const Vector2 &p_minimum, const Vector2 &p_maximum) {
		const Vector2 corners[4] = { p_minimum, Vector2(p_maximum.x, p_minimum.y), p_maximum, Vector2(p_minimum.x, p_maximum.y) };
		real_t weights[4];
		for (int corner = 0; corner < 4; ++corner) {
			weights[corner] = terrain->sample_height_region_selection(corners[corner]);
		}
		if (weights[0] <= 0.0 && weights[1] <= 0.0 && weights[2] <= 0.0 && weights[3] <= 0.0) {
			return;
		}
		Vector3 positions[4];
		for (int corner = 0; corner < 4; ++corner) {
			Vector3 normal;
			if (!terrain->sample_foliage_surface(corners[corner], positions[corner], normal)) {
				return;
			}
		}
		if (!started) {
			mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
			started = true;
		}
		for (int corner : { 0, 2, 1, 0, 3, 2 }) {
			mesh->surface_set_color(Color(1.0f, 0.25f, 0.09f, 0.42f * weights[corner]));
			mesh->surface_add_vertex(positions[corner] + Vector3(0, 0.04, 0));
		}
	};

	if (rectangle.has_area()) {
		const int divisions = 24;
		const Vector2 spacing = rectangle.size / divisions;
		for (int z = 0; z < divisions; ++z) {
			for (int x = 0; x < divisions; ++x) {
				const Vector2 start = rectangle.position + Vector2(x, z) * spacing;
				add_quad(start, start + spacing);
			}
		}
	} else if (block_side > 0 && sample_step > 0.0) {
		HashSet<Vector2i> areas;
		for (const KeyValue<Variant, Variant> &entry : blocks) {
			const Vector2i block = entry.key;
			for (int z = MAX(0, block.y - 1); z <= block.y; ++z) {
				for (int x = MAX(0, block.x - 1); x <= block.x; ++x) {
					areas.insert(Vector2i(x, z));
				}
			}
		}
		int step = 1;
		while (step < block_side && int64_t(areas.size()) * (block_side / step) * (block_side / step) > 8192) {
			step *= 2;
		}
		const Vector2 terrain_limit = Vector2(terrain->get_cell_count() * terrain->get_cell_size());
		for (const Vector2i &block : areas) {
			const Vector2i origin = block * block_side;
			for (int z = 0; z < block_side; z += step) {
				for (int x = 0; x < block_side; x += step) {
					const Vector2 first = Vector2(origin + Vector2i(x, z)) * sample_step;
					const Vector2 last = (first + Vector2(step, step) * sample_step).min(terrain_limit);
					if (last.x > first.x && last.y > first.y) {
						add_quad(first, last);
					}
				}
			}
		}
	}
	if (started) {
		mesh->surface_end();
	}
	preview->set_visible(started);
}

void CrimsonTerrainEditorPlugin::_commit_height_visibility_stroke(CrimsonTerrain *p_terrain, const String &p_action) {
	const Dictionary legacy_before = height_visibility_before_stroke.get(SNAME("legacy"), Dictionary());
	const Dictionary vertex_before = height_visibility_before_stroke.get(SNAME("vertices"), Dictionary());
	const Dictionary legacy_after = p_terrain->get_height_visibility();
	const Dictionary vertex_after = p_terrain->get_visibility_edit_layer_state();
	if (legacy_after != legacy_before || vertex_after != vertex_before) {
		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		undo_redo->create_action(p_action.is_empty() ? TTR("Change Terrain Visibility") : p_action, UndoRedo::MERGE_DISABLE, p_terrain);
		if (legacy_after != legacy_before) {
			undo_redo->add_do_method(p_terrain, SNAME("set_height_visibility"), legacy_after);
			undo_redo->add_undo_method(p_terrain, SNAME("set_height_visibility"), legacy_before);
		}
		if (vertex_after != vertex_before) {
			undo_redo->add_do_method(p_terrain, SNAME("set_visibility_edit_layer_state"), vertex_after);
			undo_redo->add_undo_method(p_terrain, SNAME("set_visibility_edit_layer_state"), vertex_before);
		}
		undo_redo->commit_action(false);
	}
	height_visibility_before_stroke = Dictionary();
}

#endif // TOOLS_ENABLED
