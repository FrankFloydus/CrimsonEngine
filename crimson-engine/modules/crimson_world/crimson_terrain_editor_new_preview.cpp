#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/input/input_event.h"
#include "core/math/geometry_2d.h"
#include "core/object/callable_mp.h"
#include "crimson_terrain.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/check_box.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "streaming_world.h"

namespace {

constexpr real_t CORNER_LENGTH = 0.33;

template <typename Draw>
void visit_resize_lines(Vector2 p_minimum, Vector2 p_maximum, bool p_anchored, Draw p_draw) {
	for (int axis = 0; axis < 2; ++axis) {
		const int across = axis ^ 1;
		for (int side = -1; side <= 1; side += 2) {
			Vector2 start = p_minimum;
			Vector2 end = p_maximum;
			start[axis] = end[axis] = side < 0 ? p_minimum[axis] : p_maximum[axis];
			Vector2 near_corner = start;
			Vector2 far_corner = end;
			near_corner[across] += CORNER_LENGTH;
			far_corner[across] -= CORNER_LENGTH;
			Vector2i edge;
			edge[axis] = side;
			Vector2i near_edge = edge;
			Vector2i far_edge = edge;
			near_edge[across] = -1;
			far_edge[across] = 1;
			if (p_anchored) {
				near_edge = near_edge.max(Vector2i());
				edge = edge.max(Vector2i());
				far_edge = far_edge.max(Vector2i());
			}
			p_draw(start, near_corner, near_edge, true);
			p_draw(near_corner, far_corner, edge, false);
			p_draw(far_corner, end, far_edge, true);
		}
	}
}

bool project_line(Camera3D *p_camera, const Transform3D &p_placement, Vector3 p_from, Vector3 p_to, Vector2 &r_from, Vector2 &r_to) {
	Vector3 from = p_placement.xform(p_from);
	Vector3 to = p_placement.xform(p_to);
	const Transform3D view = p_camera->get_camera_transform();
	const Vector3 forward = -view.basis.get_column(2);
	const real_t clip = p_camera->get_near() + 0.0001f;
	const real_t near_from = forward.dot(from - view.origin) - clip;
	const real_t near_to = forward.dot(to - view.origin) - clip;
	if (near_from < 0 && near_to < 0) {
		return false;
	}
	if (near_from < 0) {
		from = from.lerp(to, near_from / (near_from - near_to));
	} else if (near_to < 0) {
		to = to.lerp(from, near_to / (near_to - near_from));
	}
	r_from = p_camera->unproject_position(from);
	r_to = p_camera->unproject_position(to);
	return r_from.is_finite() && r_to.is_finite();
}

template <typename Preview, typename Visit>
void visit_grid_line(const Preview &p_preview, Vector2 p_from, Vector2 p_to, Visit p_visit) {
	Vector3 start = p_preview.point(p_from);
	if (!p_preview.imported_heights.is_empty()) {
		// Imported geometry is shown on the component lattice. Split long borders at
		// each component, including the ones with a fractional corner handle.
		const int axis = p_from.x == p_to.x ? 1 : 0;
		const real_t origin = p_preview.minimum[axis];
		for (int index = int(Math::floor(p_from[axis] - origin)) + 1; origin + index < p_to[axis]; ++index) {
			Vector2 split = p_from;
			split[axis] = origin + index;
			const Vector3 end = p_preview.point(split);
			p_visit(start, end);
			start = end;
		}
	}
	p_visit(start, p_preview.point(p_to));
}

bool trace_preview_plane(Camera3D *p_camera, Vector2 p_pointer, const Transform3D &p_placement, Vector3 &r_component_position) {
	const Vector3 normal = p_placement.basis.get_column(2).cross(p_placement.basis.get_column(0)).normalized();
	const Vector3 origin = p_camera->project_ray_origin(p_pointer);
	const Vector3 ray = p_camera->project_ray_normal(p_pointer);
	const real_t alignment = normal.dot(ray);
	if (Math::abs(alignment) < 0.001f) {
		return false;
	}
	const real_t distance = normal.dot(p_placement.origin - origin) / alignment;
	if (distance < 0) {
		return false;
	}
	r_component_position = p_placement.affine_inverse().xform(origin + ray * distance);
	return r_component_position.is_finite();
}

Node3DEditorViewport *find_editor_view(Control *p_surface, Camera3D *p_camera) {
	Node3DEditor *editor = Node3DEditor::get_singleton();
	if (!editor) {
		return nullptr;
	}
	for (unsigned int i = 0; i < Node3DEditor::VIEWPORTS_COUNT; ++i) {
		Node3DEditorViewport *view = editor->get_editor_viewport(i);
		if (view && ((p_surface && view->get_surface() == p_surface) || (p_camera && view->get_camera_3d() == p_camera))) {
			return view;
		}
	}
	return nullptr;
}

} // namespace

Vector3 CrimsonTerrainEditorPlugin::NewLandscapePreview::point(Vector2 p_position) const {
	if (imported_heights.is_empty()) {
		return Vector3(p_position.x, 0, p_position.y);
	}
	const Vector2 component = (p_position - minimum).clamp(Vector2(), Vector2(count));
	const Vector2i first(component.floor());
	const Vector2i last = (first + Vector2i(1, 1)).min(count);
	const Vector2 blend = component - Vector2(first);
	const Vector2i source_end = imported_size - Vector2i(1, 1);
	const float *heights = imported_heights.ptr();
	const auto sample = [&](Vector2i p_component) {
		const Vector2i index = (p_component * quads - imported_offset).clamp(Vector2i(), source_end);
		return heights[index.y * imported_size.x + index.x];
	};
	const real_t north = Math::lerp(real_t(sample(first)), real_t(sample(Vector2i(last.x, first.y))), blend.x);
	const real_t south = Math::lerp(real_t(sample(Vector2i(first.x, last.y))), real_t(sample(last)), blend.x);
	return Vector3(p_position.x, Math::lerp(north, south, blend.y), p_position.y);
}

Vector2 CrimsonTerrainEditorPlugin::_get_new_landscape_horizontal_scale(bool p_streaming) const {
	const real_t x = new_horizontal_scale->get_value() / 100.0;
	const real_t z = p_streaming || new_link_horizontal_scale->is_pressed() ? x : new_horizontal_scale_z->get_value() / 100.0;
	return Vector2(x, z);
}

bool CrimsonTerrainEditorPlugin::_get_new_landscape_preview(NewLandscapePreview &r_preview) const {
	CrimsonTerrain *terrain = _get_terrain();
	Node *root = EditorInterface::get_singleton()->get_edited_scene_root();
	if (editing || !terrain || terrain->has_terrain() || !root || (root != terrain && !root->is_ancestor_of(terrain)) ||
			!EditorNode::get_singleton()->get_editor_selection()->is_selected(terrain) || !create_controls->is_visible_in_tree()) {
		return false;
	}
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(terrain->get_parent());
	const bool matched = world && new_match_world->is_pressed();
	// The streaming runtime owns its X/Z origin. Only show its real corner-anchored layout.
	if (world && !terrain->get_transform().is_equal_approx(Transform3D())) {
		return false;
	}
	r_preview.count = Vector2i(cells_x->get_value(), cells_z->get_value());
	r_preview.sections = matched ? 1 : new_sections_per_component->get_selected_id();
	r_preview.quads = matched ? terrain->get_sculpt_resolution() : new_section_quads->get_selected_id() * r_preview.sections;
	r_preview.anchored = world != nullptr;
	if (r_preview.quads <= 0 || r_preview.sections < 1 || r_preview.sections > 2 || r_preview.count.x < 1 || r_preview.count.y < 1) {
		return false;
	}
	Vector2 pitch = _get_new_landscape_horizontal_scale(world != nullptr) * r_preview.quads;
	if (world) {
		const real_t width = matched ? world->get_cell_size() : Math::round(pitch.x);
		pitch = Vector2(width, width);
	}
	if (pitch.x <= 0 || pitch.y <= 0) {
		return false;
	}
	r_preview.minimum = r_preview.anchored ? Vector2() : -Vector2(r_preview.count) * 0.5f;
	if (_uses_new_landscape_import()) {
		if (terrain->get_instance_id() != new_landscape_heightmap_terrain || new_landscape_height_values.is_empty() ||
				new_landscape_height_values.size() != int64_t(new_landscape_height_size.x) * new_landscape_height_size.y) {
			return false;
		}
		r_preview.imported_heights = new_landscape_height_values;
		r_preview.imported_size = new_landscape_height_size;
		r_preview.imported_offset = (r_preview.count * r_preview.quads + Vector2i(1, 1) - r_preview.imported_size) / 2;
	}
	const real_t elevation = new_elevation_scale->get_value() / 100.0;
	r_preview.world_from_components = terrain->get_global_transform().scaled_local(Vector3(pitch.x, elevation, pitch.y));
	return r_preview.world_from_components.is_finite() && r_preview.world_from_components.basis.determinant() != 0.0;
}

bool CrimsonTerrainEditorPlugin::_draw_new_landscape_preview(Control *p_overlay) {
	NewLandscapePreview preview;
	if (!_get_new_landscape_preview(preview)) {
		return false;
	}
	Node3DEditorViewport *view = find_editor_view(p_overlay, nullptr);
	if (!view) {
		return false;
	}
	Camera3D *camera = view->get_camera_3d();
	const Vector2 minimum = preview.minimum;
	const Vector2 maximum = minimum + Vector2(preview.count);
	const Color accent = p_overlay->get_theme_color(SNAME("accent_color"), SNAME("Editor"));
	const Color body(accent.r, accent.g, accent.b, 0.48f);
	const Color section(accent.r, accent.g, accent.b, 0.28f);
	const Color sample(accent.r, accent.g, accent.b, 0.13f);
	const auto draw = [&](Vector2 p_a, Vector2 p_b, Color p_color, real_t p_width) {
		visit_grid_line(preview, p_a, p_b, [&](Vector3 p_start, Vector3 p_end) {
			Vector2 a;
			Vector2 b;
			if (project_line(camera, preview.world_from_components, p_start, p_end, a, b)) {
				p_overlay->draw_line(a, b, p_color, p_width * EDSCALE, true);
			}
		});
	};
	const Vector3 normal = preview.world_from_components.basis.get_column(2).cross(preview.world_from_components.basis.get_column(0)).normalized();
	const bool side_view = camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL &&
			Math::abs(normal.dot(camera->get_camera_transform().basis.get_column(2))) < 0.001f;
	if (side_view && preview.imported_heights.is_empty()) {
		draw(minimum, Vector2(maximum.x, minimum.y), body, 1.0f);
		draw(Vector2(minimum.x, maximum.y), maximum, body, 1.0f);
		draw(minimum, Vector2(minimum.x, maximum.y), body, 1.0f);
		draw(Vector2(maximum.x, minimum.y), maximum, body, 1.0f);
		return true;
	}
	for (int axis = 0; axis < 2; ++axis) {
		const int segments = preview.count[axis] * preview.quads;
		const int subsection = preview.quads / preview.sections;
		Vector2 start;
		Vector2 end;
		Vector2 axis_extent = minimum;
		axis_extent[axis] = maximum[axis];
		const bool draw_samples = preview.imported_heights.is_empty() &&
				project_line(camera, preview.world_from_components, preview.point(minimum), preview.point(axis_extent), start, end) &&
				start.distance_to(end) >= segments * 2.5f * EDSCALE;
		const int stride = !preview.imported_heights.is_empty() ? preview.quads : (draw_samples ? 1 : subsection);
		for (int line = stride; line < segments; line += stride) {
			Vector2 from = minimum;
			Vector2 to = maximum;
			from[axis] = to[axis] = minimum[axis] + real_t(line) / preview.quads;
			const bool component = line % preview.quads == 0;
			draw(from, to, component ? body : (line % subsection == 0 ? section : sample), component ? 1.3f : 1.0f);
		}
	}
	visit_resize_lines(minimum, maximum, preview.anchored, [&](Vector2 p_a, Vector2 p_b, Vector2i p_edge, bool p_corner) {
		if (p_edge == Vector2i()) {
			draw(p_a, p_b, body, 1.5f);
			return;
		}
		const bool active = new_landscape_resize.terrain.is_valid() && new_landscape_resize.edge == p_edge;
		const Color line = active || p_corner ? accent.lerp(Color(1, 1, 1), active ? 0.62f : 0.30f) : accent;
		draw(p_a, p_b, line, p_corner ? 3.0f : 2.0f);
	});
	return true;
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::_forward_new_landscape_preview(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	Node3DEditorViewport *view = find_editor_view(nullptr, p_camera);
	NewLandscapePreview preview;
	if (!view || !_get_new_landscape_preview(preview)) {
		_finish_new_landscape_resize(true);
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventKey> key = p_event;
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	if (new_landscape_resize.terrain.is_valid()) {
		if (key.is_valid() && key->is_pressed() && key->get_keycode() == Key::ESCAPE) {
			_finish_new_landscape_resize(true);
			return AFTER_GUI_INPUT_STOP;
		}
		if (button.is_valid() && button->get_button_index() == MouseButton::LEFT && !button->is_pressed()) {
			_finish_new_landscape_resize(false);
			return AFTER_GUI_INPUT_STOP;
		}
		if (motion.is_valid() && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT)) {
			_finish_new_landscape_resize(false);
			return AFTER_GUI_INPUT_PASS;
		}
		if (motion.is_valid() && p_camera->get_instance_id() == new_landscape_resize.camera) {
			const NewLandscapeResize &resize = new_landscape_resize;
			Vector3 hit;
			if (trace_preview_plane(p_camera, motion->get_position(), resize.initial.world_from_components, hit)) {
				const Vector3 delta = hit - resize.press_position;
				Vector2i count = resize.initial.count;
				count.x = CLAMP(count.x + resize.edge.x * Math::floor(delta.x + 0.5f), cells_x->get_min(), cells_x->get_max());
				count.y = CLAMP(count.y + resize.edge.y * Math::floor(delta.z + 0.5f), cells_z->get_min(), cells_z->get_max());
				Vector3 position = resize.terrain_position;
				if (!resize.initial.anchored) {
					const Vector2i change = (count - resize.initial.count) * resize.edge;
					const Vector3 offset = resize.initial.world_from_components.basis.xform(Vector3(real_t(change.x) * 0.5, 0, real_t(change.y) * 0.5));
					CrimsonTerrain *terrain = _get_terrain();
					const Node3D *parent = terrain->get_parent_node_3d();
					position += parent && !terrain->is_set_as_top_level() ? parent->get_global_basis().inverse().xform(offset) : offset;
				}
				_apply_new_landscape_preview_layout(uint64_t(resize.terrain), count, position);
			}
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	const bool pressing = button.is_valid() && button->get_button_index() == MouseButton::LEFT && button->is_pressed() && !button->is_alt_pressed();
	const bool hovering = motion.is_valid() && !motion->is_alt_pressed() && motion->get_button_mask().is_empty();
	if (!pressing && !hovering) {
		_set_new_landscape_preview_cursor(nullptr, Vector2i());
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector2 pointer = pressing ? button->get_position() : motion->get_position();
	Vector3 hit;
	if (!trace_preview_plane(p_camera, pointer, preview.world_from_components, hit)) {
		_set_new_landscape_preview_cursor(nullptr, Vector2i());
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector2 minimum = preview.minimum;
	const Vector2 maximum = minimum + Vector2(preview.count);
	Vector2i edge;
	real_t distance = 7.0f * EDSCALE;
	visit_resize_lines(minimum, maximum, preview.anchored, [&](Vector2 p_a, Vector2 p_b, Vector2i p_edge, bool) {
		if (p_edge == Vector2i()) {
			return;
		}
		visit_grid_line(preview, p_a, p_b, [&](Vector3 p_start, Vector3 p_end) {
			Vector2 a;
			Vector2 b;
			if (project_line(p_camera, preview.world_from_components, p_start, p_end, a, b)) {
				const real_t pixels = pointer.distance_to(Geometry2D::get_closest_point_to_segment(pointer, a, b));
				if (pixels < distance) {
					distance = pixels;
					edge = p_edge;
				}
			}
		});
	});
	_set_new_landscape_preview_cursor(view->get_surface(), edge);
	if (pressing && edge != Vector2i()) {
		CrimsonTerrain *terrain = _get_terrain();
		new_landscape_resize = { terrain->get_instance_id(), p_camera->get_instance_id(), preview, edge, hit, terrain->get_position() };
		update_overlays();
		return AFTER_GUI_INPUT_STOP;
	}
	return AFTER_GUI_INPUT_PASS;
}

void CrimsonTerrainEditorPlugin::_apply_new_landscape_preview_layout(uint64_t p_terrain, Vector2i p_count, Vector3 p_position) {
	CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(ObjectID(p_terrain));
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	terrain->set_position(p_position);
	if (terrain == _get_terrain()) {
		cells_x->set_value_no_signal(p_count.x);
		cells_z->set_value_no_signal(p_count.y);
		_refresh_new_terrain_fields();
	}
}

void CrimsonTerrainEditorPlugin::_finish_new_landscape_resize(bool p_cancel) {
	const NewLandscapeResize previous = new_landscape_resize;
	new_landscape_resize = {};
	_set_new_landscape_preview_cursor(nullptr, Vector2i());
	CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(previous.terrain);
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	const Vector2i count(cells_x->get_value(), cells_z->get_value());
	const Vector3 position = terrain->get_position();
	if (p_cancel) {
		_apply_new_landscape_preview_layout(uint64_t(previous.terrain), previous.initial.count, previous.terrain_position);
	} else if (count != previous.initial.count || position != previous.terrain_position) {
		EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
		undo->create_action(TTR("Resize Landscape Preview"), UndoRedo::MERGE_DISABLE, terrain);
		UndoRedo *action = undo->get_history_for_object(terrain).undo_redo;
		const Callable apply = callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_new_landscape_preview_layout);
		action->add_do_method(apply.bind(uint64_t(previous.terrain), count, position));
		action->add_undo_method(apply.bind(uint64_t(previous.terrain), previous.initial.count, previous.terrain_position));
		undo->commit_action(false);
	}
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_set_new_landscape_preview_cursor(Control *p_surface, Vector2i p_edge) {
	Control *previous = ObjectDB::get_instance<Control>(new_landscape_cursor);
	if (previous && (previous != p_surface || p_edge == Vector2i())) {
		previous->set_default_cursor_shape(Control::CursorShape(new_landscape_previous_cursor));
		new_landscape_cursor = ObjectID();
	}
	if (!p_surface || p_edge == Vector2i()) {
		return;
	}
	if (previous != p_surface) {
		new_landscape_cursor = p_surface->get_instance_id();
		new_landscape_previous_cursor = p_surface->get_default_cursor_shape();
	}
	const Control::CursorShape shape = p_edge.x == 0 ? Control::CURSOR_VSIZE : (p_edge.y == 0 ? Control::CURSOR_HSIZE :
			(p_edge.x == p_edge.y ? Control::CURSOR_BDIAGSIZE : Control::CURSOR_FDIAGSIZE));
	p_surface->set_default_cursor_shape(shape);
}

#endif // TOOLS_ENABLED
