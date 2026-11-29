#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

#include "core/input/input_event.h"
#include "core/math/geometry_2d.h"
#include "editor/editor_string_names.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/check_box.h"
#include "scene/gui/spin_box.h"
#include "scene/resources/immediate_mesh.h"

namespace {
constexpr real_t ENDPOINT_RADIUS = 7.0;
constexpr real_t GIZMO_LENGTH = 66.0;
constexpr real_t PLANE_START = 0.28;
constexpr real_t PLANE_END = 0.46;
constexpr real_t RAMP_UNIT_METRES = 0.01;
constexpr float LANDSCAPE_HEIGHT_BIAS = 32768.0f;
constexpr float LANDSCAPE_HEIGHT_UNITS = 128.0f;

uint16_t packed_ramp_corner_sample(const uint16_t (&p_corners)[4], Vector2i p_offset, int p_quads) {
	const int west = p_offset.x;
	const int east = p_quads - west;
	const int north = p_offset.y;
	const int south = p_quads - north;
	const int nearest_x = MIN(west, east);
	const int nearest_z = MIN(north, south);
	if (nearest_x == 0 && nearest_z == 0) {
		return p_corners[(east == 0 ? 1 : 0) + (south == 0 ? 2 : 0)];
	}

	const uint16_t left = float(south * p_corners[0] + north * p_corners[2]) / p_quads;
	const uint16_t right = float(south * p_corners[1] + north * p_corners[3]) / p_quads;
	const uint16_t top = float(east * p_corners[0] + west * p_corners[1]) / p_quads;
	const uint16_t bottom = float(east * p_corners[2] + west * p_corners[3]) / p_quads;
	const float across_x = float(east * left + west * right) / p_quads;
	const float across_z = float(south * top + north * bottom) / p_quads;
	return (across_x * nearest_z + across_z * nearest_x) / (nearest_x + nearest_z);
}

struct TerrainAxisProjection {
	Vector2 center;
	Vector2 vectors[3];

	bool project(Camera3D *p_camera, const Transform3D &p_transform) {
		const Vector3 position = p_transform.origin;
		if (p_camera->is_position_behind(position)) {
			return false;
		}
		center = p_camera->unproject_position(position);
		const Vector3 camera_right = p_camera->get_camera_transform().basis.get_column(0).normalized();
		const real_t pixels_per_meter = center.distance_to(p_camera->unproject_position(position + camera_right));
		if (!Math::is_finite(pixels_per_meter) || pixels_per_meter <= CMP_EPSILON) {
			return false;
		}
		const real_t length = GIZMO_LENGTH * EDSCALE / pixels_per_meter;
		for (int axis = 0; axis < 3; ++axis) {
			const Vector3 endpoint = position + p_transform.basis.get_column(axis) * length;
			vectors[axis] = p_camera->is_position_behind(endpoint) ? Vector2() : p_camera->unproject_position(endpoint) - center;
		}
		return true;
	}

	int hit(const Vector2 &p_pixel, int p_allowed_axes) const {
		const Vector2 relative = p_pixel - center;
		for (int i = 0; i < 3; ++i) {
			const int j = (i + 1) % 3;
			const int axes = (1 << i) | (1 << j);
			const real_t determinant = vectors[i].cross(vectors[j]);
			if ((p_allowed_axes & axes) != axes || Math::abs(determinant) <= 80.0 * EDSCALE * EDSCALE) {
				continue;
			}
			const real_t a = relative.cross(vectors[j]) / determinant;
			const real_t b = vectors[i].cross(relative) / determinant;
			if (a >= PLANE_START && a <= PLANE_END && b >= PLANE_START && b <= PLANE_END) {
				return axes;
			}
		}
		int hit_mask = 0;
		real_t best_distance = 8.0 * EDSCALE;
		for (int i = 0; i < 3; ++i) {
			if (!(p_allowed_axes & (1 << i)) || vectors[i].length() <= 14.0 * EDSCALE) {
				continue;
			}
			const Vector2 start = vectors[i].normalized() * (ENDPOINT_RADIUS * EDSCALE);
			const real_t distance = Geometry2D::get_closest_point_to_segment(relative, start, vectors[i]).distance_to(relative);
			if (distance < best_distance) {
				best_distance = distance;
				hit_mask = 1 << i;
			}
		}
		return hit_mask;
	}
};
} // namespace

int CrimsonTerrainEditorPlugin::_pick_terrain_translation_gizmo(Camera3D *p_camera, const Transform3D &p_pivot, const Vector2 &p_pixel, int p_allowed_axes) {
	TerrainAxisProjection gizmo;
	return gizmo.project(p_camera, p_pivot) ? gizmo.hit(p_pixel, p_allowed_axes) : 0;
}

bool CrimsonTerrainEditorPlugin::_terrain_translation_gizmo_contact(Camera3D *p_camera, const Vector2 &p_pixel, const Transform3D &p_pivot, int p_mask, Vector3 &r_contact) {
	const Vector3 ray = p_camera->project_ray_normal(p_pixel);
	const Vector3 from = p_camera->project_ray_origin(p_pixel) - p_pivot.origin;
	if (p_mask == 1 || p_mask == 2 || p_mask == 4) {
		const Vector3 axis = p_pivot.basis.get_column(p_mask == 1 ? 0 : (p_mask == 2 ? 1 : 2));
		const Vector3 across_ray = axis - ray * ray.dot(axis);
		const real_t denominator = across_ray.length_squared();
		if (denominator <= CMP_EPSILON2) {
			return false;
		}
		r_contact = axis * (from.dot(across_ray) / denominator);
	} else {
		const Vector3 normal = p_pivot.basis.get_column(p_mask == 3 ? 2 : (p_mask == 5 ? 1 : 0));
		const real_t denominator = ray.dot(normal);
		if (Math::abs(denominator) <= CMP_EPSILON) {
			return false;
		}
		r_contact = from - ray * (from.dot(normal) / denominator);
	}
	return r_contact.is_finite();
}

void CrimsonTerrainEditorPlugin::_draw_ramp_gizmo(Control *p_overlay) {
	CrimsonTerrain *terrain = _get_terrain();
	Node3DEditorViewport *view = Object::cast_to<Node3DEditorViewport>(p_overlay->get_parent());
	if (!terrain || !view || ramp_points.is_empty()) {
		return;
	}
	Camera3D *camera = view->get_camera_3d();
	const Color accent = p_overlay->get_theme_color(SNAME("accent_color"), EditorStringName(Editor));
	const Basis orientation = terrain->get_global_basis().orthonormalized();
	for (int i = 0; i < ramp_points.size(); ++i) {
		const Vector3 position = terrain->to_global(ramp_points[i]);
		if (!camera->is_position_behind(position)) {
			const Vector2 pixel = camera->unproject_position(position);
			p_overlay->draw_circle(pixel, (ENDPOINT_RADIUS + 1.5) * EDSCALE, Color(0.08, 0.09, 0.10, 0.95), true, -1.0, true);
			p_overlay->draw_circle(pixel, ENDPOINT_RADIUS * EDSCALE, i == ramp_selected_point ? accent : Color(0.85, 0.90, 0.95), true, -1.0, true);
		}
	}
	if (ramp_selected_point < 0) {
		return;
	}
	_draw_terrain_translation_gizmo(p_overlay, camera, Transform3D(orientation, terrain->to_global(ramp_points[ramp_selected_point])), 7, ramp_drag_axes);
}

void CrimsonTerrainEditorPlugin::_draw_terrain_translation_gizmo(Control *p_overlay, Camera3D *p_camera, const Transform3D &p_pivot, int p_allowed_axes, int p_active_axes, bool p_scale) {
	TerrainAxisProjection gizmo;
	if (!gizmo.project(p_camera, p_pivot)) {
		return;
	}
	const Color colors[] = {
		p_overlay->get_theme_color(SNAME("axis_x_color"), EditorStringName(Editor)),
		p_overlay->get_theme_color(SNAME("axis_y_color"), EditorStringName(Editor)),
		p_overlay->get_theme_color(SNAME("axis_z_color"), EditorStringName(Editor)),
	};
	for (int i = 0; i < 3; ++i) {
		const int j = (i + 1) % 3;
		const int axes = (1 << i) | (1 << j);
		const Vector2 a = gizmo.vectors[i];
		const Vector2 b = gizmo.vectors[j];
		if ((p_allowed_axes & axes) == axes && Math::abs(a.cross(b)) > 80.0 * EDSCALE * EDSCALE) {
			const Vector2 origin = gizmo.center + (a + b) * PLANE_START;
			const Vector2 da = a * (PLANE_END - PLANE_START);
			const Vector2 db = b * (PLANE_END - PLANE_START);
			const Color fill = colors[(i + 2) % 3];
			const bool active = p_active_axes == axes;
			p_overlay->draw_colored_polygon({ origin, origin + da, origin + da + db, origin + db }, Color(fill, active ? 0.82 : 0.40));
		}
		if ((p_allowed_axes & (1 << i)) && a.length() > 14.0 * EDSCALE) {
			const bool active = p_active_axes == (1 << i);
			const Color color = active ? colors[i].lightened(0.35) : colors[i];
			const Vector2 direction = a.normalized();
			const Vector2 tip = gizmo.center + a;
			const Vector2 base = tip - direction * (11.0 * EDSCALE);
			const Vector2 side(-direction.y, direction.x);
			p_overlay->draw_line(gizmo.center + direction * (ENDPOINT_RADIUS * EDSCALE), base, color, 2.0 * EDSCALE, true);
			if (p_scale) {
				const Vector2 size(9.0 * EDSCALE, 9.0 * EDSCALE);
				p_overlay->draw_rect(Rect2(tip - size * 0.5, size), color);
			} else {
				p_overlay->draw_colored_polygon({ tip, base + side * (4.5 * EDSCALE), base - side * (4.5 * EDSCALE) }, color);
			}
		}
	}
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::_forward_ramp_input(CrimsonTerrain *p_terrain, Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed()) {
		const Key code = key->get_keycode();
		if (code == Key::BRACKETLEFT || code == Key::BRACKETRIGHT) {
			const real_t ticks = ramp_width->get_value();
			const real_t delta = MAX(real_t(1.0), ticks * real_t(0.05));
			const real_t next = Math::round(CLAMP(ticks + (code == Key::BRACKETRIGHT ? delta : -delta), real_t(0), real_t(8192)));
			// The viewport shortcut permits zero, while the numeric field clamps typed widths to one.
			ramp_width->set_allow_lesser(next < ramp_width->get_min());
			ramp_width->set_value(next);
			ramp_width->set_allow_lesser(false);
			return AFTER_GUI_INPUT_STOP;
		}
		if (!key->is_echo()) {
			if (code == Key::ENTER || code == Key::KP_ENTER) {
				_apply_ramp();
				return AFTER_GUI_INPUT_STOP;
			}
			if (code == Key::ESCAPE) {
				_cancel_ramp();
				return AFTER_GUI_INPUT_STOP;
			}
			if (code == Key::END) {
				_snap_ramp_to_terrain(p_terrain);
				return AFTER_GUI_INPUT_STOP;
			}
		}
		return AFTER_GUI_INPUT_PASS;
	}

	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const bool left = button.is_valid() && button->get_button_index() == MouseButton::LEFT;
	const bool dragging = ramp_drag_camera == p_camera->get_instance_id();
	if ((left && !button->is_pressed()) || (dragging && motion.is_valid() && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT))) {
		if (dragging) {
			ramp_drag_camera = ObjectID();
			ramp_drag_axes = 0;
			update_overlays();
		}
		return dragging ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}
	if (!left && !(dragging && motion.is_valid())) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouse> mouse = p_event;
	if (left && (mouse->is_alt_pressed() || mouse->get_button_mask().has_flag(MouseButtonMask::MIDDLE) || mouse->get_button_mask().has_flag(MouseButtonMask::RIGHT))) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector2 pixel = mouse->get_position();
	const Basis orientation = p_terrain->get_global_basis().orthonormalized();
	if (left) {
		for (int i = 0; i < ramp_points.size(); ++i) {
			const Vector3 position = p_terrain->to_global(ramp_points[i]);
			if (!p_camera->is_position_behind(position) && p_camera->unproject_position(position).distance_to(pixel) <= ENDPOINT_RADIUS * EDSCALE) {
				ramp_selected_point = i;
				ramp_drag_axes = 0;
				ramp_drag_camera = p_camera->get_instance_id();
				update_overlays();
				return AFTER_GUI_INPUT_STOP;
			}
		}
		if (ramp_selected_point >= 0) {
			const Transform3D pivot(orientation, p_terrain->to_global(ramp_points[ramp_selected_point]));
			const int axes = _pick_terrain_translation_gizmo(p_camera, pivot, pixel, 7);
			if (axes != 0 && _terrain_translation_gizmo_contact(p_camera, pixel, pivot, axes, ramp_drag_contact)) {
				ramp_drag_origin = pivot.origin;
				ramp_drag_axes = axes;
				ramp_drag_camera = p_camera->get_instance_id();
				update_overlays();
				return AFTER_GUI_INPUT_STOP;
			}
		}
	}

	if (dragging && ramp_drag_axes != 0 && !left) {
		Vector3 contact;
		if (_terrain_translation_gizmo_contact(p_camera, pixel, Transform3D(orientation, ramp_drag_origin), ramp_drag_axes, contact)) {
			ramp_points.write[ramp_selected_point] = p_terrain->to_local(ramp_drag_origin + contact - ramp_drag_contact);
		}
	} else {
		Vector3 hit;
		if (!p_terrain->raycast_height_editor(p_camera->project_ray_origin(pixel), p_camera->project_ray_normal(pixel), hit)) {
			return AFTER_GUI_INPUT_STOP;
		}
		const Vector3 point = p_terrain->to_local(hit);
		if (ramp_points.size() < 2) {
			ramp_selected_point = ramp_points.size();
			ramp_points.push_back(point);
		} else if (ramp_selected_point >= 0) {
			ramp_points.write[ramp_selected_point] = point;
		}
		ramp_drag_axes = 0;
		ramp_drag_camera = p_camera->get_instance_id();
	}
	_show_ramp_preview(p_terrain);
	_refresh_sculpt_controls();
	update_overlays();
	return AFTER_GUI_INPUT_STOP;
}

void CrimsonTerrainEditorPlugin::_snap_ramp_to_terrain(CrimsonTerrain *p_terrain) {
	if (ramp_selected_point < 0) {
		return;
	}
	Vector3 &point = ramp_points.write[ramp_selected_point];
	const int segments = p_terrain->get_height_segments_per_cell();
	const Vector2i maximum = p_terrain->get_cell_count() * segments;
	const Vector2 position = Vector2(point.x, point.z) * (real_t(segments) / p_terrain->get_cell_size());
	if (!position.is_finite()) {
		return;
	}
	uint16_t samples[4] = {};
	const Vector2 border(segments, segments);
	// Only the owning quad and its diagonal donors can affect this one-quad request.
	if (Rect2(-border, Vector2(maximum) + border * 2.0).has_point(position)) {
		const Vector2i first = position.floor();
		const auto component_axis = [segments](int p_sample) {
			return p_sample >= 0 ? p_sample / segments : (p_sample + 1) / segments - 1;
		};
		const Vector2i owner(component_axis(first.x), component_axis(first.y));
		const PackedFloat32Array heights = p_terrain->get_heights();
		const auto packed = [&](Vector2i p_sample) -> uint16_t {
			const real_t units = heights[p_sample.y * (maximum.x + 1) + p_sample.x] * LANDSCAPE_HEIGHT_UNITS + LANDSCAPE_HEIGHT_BIAS;
			return Math::round(CLAMP(units, real_t(0), real_t(65535)));
		};
		if (p_terrain->is_editor_terrain_component_loaded(owner)) {
			for (int i = 0; i < 4; ++i) {
				samples[i] = packed(first + Vector2i(i & 1, i / 2));
			}
		} else {
			uint16_t corners[4] = {};
			uint8_t present = 0;
			for (int i = 0; i < 4; ++i) {
				const Vector2i corner(i & 1, i / 2);
				if (p_terrain->is_editor_terrain_component_loaded(owner + corner * 2 - Vector2i(1, 1))) {
					corners[i] = packed((owner + corner) * segments);
					present |= 1 << i;
				}
			}
			if (present) {
				// Missing corners take the first adjacent original donor in row order.
				while (present != 15) {
					const uint8_t originals = present;
					for (int i = 0; i < 4; ++i) {
						if (!(originals & (1 << i))) {
							continue;
						}
						for (const int neighbor : { i ^ 1, i ^ 2 }) {
							if (!(present & (1 << neighbor))) {
								corners[neighbor] = corners[i];
								present |= 1 << neighbor;
							}
						}
					}
				}
				for (int i = 0; i < 4; ++i) {
					const Vector2i offset = first - owner * segments + Vector2i(i & 1, i / 2);
					samples[i] = packed_ramp_corner_sample(corners, offset, segments);
				}
			}
		}
	}
	// The observed editor snaps an unavailable request without donors to packed zero.
	const Vector2 ratio = position - position.floor();
	const auto interpolate = [](float p_a, float p_b, double p_ratio) -> float {
		return p_a + (p_b - p_a) * p_ratio;
	};
	const float top = interpolate(samples[0], samples[1], ratio.x);
	const float bottom = interpolate(samples[2], samples[3], ratio.x);
	point.y = (interpolate(top, bottom, ratio.y) - LANDSCAPE_HEIGHT_BIAS) / LANDSCAPE_HEIGHT_UNITS;
	_show_ramp_preview(p_terrain);
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_show_ramp_preview(CrimsonTerrain *p_terrain) {
	if (ramp_points.size() != 2 || ramp_width->get_value() <= 0.0) {
		_hide_brush_ring();
		return;
	}
	const Vector3 from = ramp_points[0];
	const Vector3 to = ramp_points[1];
	const Vector3 delta = to - from;
	const real_t scale = p_terrain->get_global_basis().get_column(0).length();
	if (scale <= CMP_EPSILON || Vector2(delta.x, delta.z).is_zero_approx()) {
		_hide_brush_ring();
		return;
	}
	const Vector3 across = Vector3(-delta.z, 0, delta.x).normalized() * (ramp_width->get_value() * RAMP_UNIT_METRES * 0.5 / scale);
	const Vector3 inner = across * (1.0 - ramp_side_falloff->get_value());
	MeshInstance3D *preview = _get_sculpt_path_preview(p_terrain, Color(0.40, 0.89, 1.0));
	const Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES);
	for (const Vector3 &offset : { -across, -inner, inner, across }) {
		mesh->surface_add_vertex(from + offset);
		mesh->surface_add_vertex(to + offset);
	}
	for (const Vector3 &point : ramp_points) {
		mesh->surface_add_vertex(point - inner);
		mesh->surface_add_vertex(point + inner);
	}
	mesh->surface_end();
	preview->set_transform(Transform3D());
	preview->show();
}

void CrimsonTerrainEditorPlugin::_ramp_settings_changed(double p_value) {
	if (CrimsonTerrain *terrain = _get_terrain(); terrain && !ramp_points.is_empty()) {
		_show_ramp_preview(terrain);
	}
	_refresh_sculpt_controls();
	update_overlays();
}

bool CrimsonTerrainEditorPlugin::_can_apply_ramp(const CrimsonTerrain *p_terrain) const {
	return p_terrain && ramp_points.size() == 2 && p_terrain->can_edit_active_height_edit_layer();
}

void CrimsonTerrainEditorPlugin::_apply_ramp() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!_can_apply_ramp(terrain)) {
		return;
	}
	terrain->begin_landscape_height_stroke(sculpt_combined_layers->is_pressed(), false);
	terrain->apply_landscape_editor_ramp(terrain->to_global(ramp_points[0]), terrain->to_global(ramp_points[1]), ramp_width->get_value() * RAMP_UNIT_METRES, ramp_side_falloff->get_value());
	_commit_height_stroke(terrain, TTR("Apply Terrain Ramp"));
}

void CrimsonTerrainEditorPlugin::_cancel_ramp() {
	ramp_drag_camera = ObjectID();
	ramp_drag_axes = 0;
	ramp_selected_point = -1;
	if (!ramp_points.is_empty()) {
		ramp_points.clear();
		_hide_brush_ring();
		_refresh_sculpt_controls();
		update_overlays();
	}
}

#endif
