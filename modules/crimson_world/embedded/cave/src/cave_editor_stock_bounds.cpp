#include "cave_editor.h"

#include "cave_fit.h"
#include "cave_node.h"
#include "cave_sculpt.h"
#include "cave_section.h"
#include "cave_shelf.h"
#include "cave_waypoint_edit.h"

#include <godot_cpp/classes/base_button.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/menu_button.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shortcut.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/sub_viewport_container.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

// Node3DEditorViewport::GIZMO_EDIT_LAYER in Godot 4.4–4.7 contains the
// stock selection boxes. Its transform gizmos are on separate layers.
constexpr uint32_t stock_edit_gizmo_layer = 1u << 26;

// Pick dimensions used by Node3DEditorViewport in Godot's 3D editor.
constexpr real_t gizmo_ring = 1.1;
constexpr real_t gizmo_tip_offset = 1.4;
constexpr real_t gizmo_plane_offset = 0.325;
constexpr real_t gizmo_plane_radius = 0.1875;

bool transform_visible(Camera3D &camera, const Ref<EditorSettings> &settings) {
	const Ref<Shortcut> shortcut = settings->call("get_shortcut", "spatial_editor/view_transform_gizmo");
	if (shortcut.is_null()) {
		return true;
	}
	Node *host = camera.get_viewport();
	while (host && !host->is_class("Node3DEditorViewport")) {
		host = host->get_parent();
	}
	if (!host) {
		return false;
	}
	const TypedArray<Node> menus = host->find_children("*", "MenuButton", true, false);
	for (int i = 0; i < menus.size(); ++i) {
		auto *menu = Object::cast_to<MenuButton>(menus[i]);
		PopupMenu *popup = menu ? menu->get_popup() : nullptr;
		for (int index = 0; popup && index < popup->get_item_count(); ++index) {
			if (popup->get_item_shortcut(index) == shortcut) {
				return popup->is_item_checked(index);
			}
		}
	}
	return true;
}

} // namespace

bool CaveEditor::_stock_transform_at(Camera3D &camera, const Vector2 &screen) {
	EditorInterface *editor = EditorInterface::get_singleton();
	if (!editor || !camera.get_viewport()) {
		return false;
	}
	const TypedArray<Node> nodes = editor->get_selection()->get_transformable_selected_nodes();
	if (nodes.is_empty()) {
		return false;
	}
	const auto pressed = [this](uint64_t &id, const StringName &shortcut) {
		const BaseButton *button = _stock_tool_button(id, shortcut);
		return button && button->is_pressed();
	};
	const bool universal = pressed(stock_transform_button, "spatial_editor/tool_transform");
	const bool translate = universal || pressed(stock_move_button, "spatial_editor/tool_move");
	const bool rotate = universal || pressed(stock_rotate_button, "spatial_editor/tool_rotate");
	const bool scale = pressed(stock_scale_button, "spatial_editor/tool_scale");
	const Ref<EditorSettings> settings = editor->get_editor_settings();
	if ((!translate && !rotate && !scale) || settings.is_null() || !transform_visible(camera, settings)) {
		return false;
	}

	Vector3 center;
	Basis basis;
	int count = 0;
	for (int i = 0; i < nodes.size(); ++i) {
		const auto *node = Object::cast_to<Node3D>(nodes[i]);
		if (node && !node->has_meta("_edit_lock_")) {
			const Transform3D transform = node->get_global_transform();
			if (transform.is_finite()) {
				center += transform.origin;
				basis = transform.basis;
				++count;
			}
		}
	}
	if (count == 0) {
		return false;
	}
	center /= count;
	if (camera.is_position_behind(center)) {
		return false;
	}
	if (count != 1 || !pressed(stock_local_button, "spatial_editor/local_coords")) {
		basis = Basis();
	}

	const Transform3D eye = camera.get_global_transform();
	const Vector3 forward = -eye.basis.get_column(2).normalized();
	const Vector3 view_up = eye.basis.get_column(1).normalized();
	const real_t depth = forward.dot(center - eye.origin);
	if (depth <= 1e-5) {
		return false;
	}
	const Vector3 eye_plane = eye.origin + forward * depth;
	const real_t pixels_per_metre = std::abs(camera.unproject_position(eye_plane + view_up).y -
			camera.unproject_position(eye_plane).y);
	if (pixels_per_metre <= 1e-5) {
		return false;
	}
	const auto *host = Object::cast_to<SubViewportContainer>(camera.get_viewport()->get_parent());
	const real_t viewport_height = host ? host->get_size().y : camera.get_viewport()->get_visible_rect().size.y;
	const real_t editor_scale = std::max<real_t>(1.0, editor->get_editor_scale());
	const real_t gizmo_pixels = settings->get("editors/3d/manipulator_gizmo_size");
	const real_t unit = gizmo_pixels * editor_scale *
			std::min<real_t>(1.0, viewport_height / (400.0 * editor_scale)) / pixels_per_metre;
	if (!std::isfinite(unit) || unit <= 0.0) {
		return false;
	}

	const Vector3 origin = camera.project_ray_origin(screen);
	const Vector3 ray = camera.project_ray_normal(screen);
	const auto nearest_crossing = [&](const Vector3 &first, real_t radius, Vector3 &point) {
		const real_t along = ray.dot(first - origin);
		const real_t gap = radius * radius - (first - origin - ray * along).length_squared();
		if (gap < 0.0 || along + std::sqrt(gap) < 0.0) {
			return false;
		}
		point = origin + ray * std::max<real_t>(0.0, along - std::sqrt(gap));
		return true;
	};
	const auto intersect_plane = [&](const Vector3 &normal, Vector3 &point) {
		const real_t divisor = normal.dot(ray);
		if (std::abs(divisor) < 1e-6) {
			return false;
		}
		const real_t distance = normal.dot(center - origin) / divisor;
		if (distance < 0.0) {
			return false;
		}
		point = origin + ray * distance;
		return true;
	};
	std::array<Vector3, 3> axes;
	for (int i = 0; i < 3; ++i) {
		axes[i] = basis.get_column(i).normalized();
	}
	Vector3 hit;
	if (translate || scale) {
		const real_t tip_length = translate ? 0.35 : 0.15;
		std::array<Vector3, 3> plane_axes = axes;
		if (camera.get_projection() != Camera3D::PROJECTION_ORTHOGONAL) {
			for (Vector3 &axis : plane_axes) {
				if (axis.dot(center - eye.origin) > 0.0) {
					axis = -axis;
				}
			}
		}
		for (int i = 0; i < 3; ++i) {
			const Vector3 tip = center + axes[i] * unit * (gizmo_tip_offset + tip_length * 0.5);
			const Vector3 plane = center + (plane_axes[(i + 1) % 3] + plane_axes[(i + 2) % 3]) * unit * gizmo_plane_offset;
			if (nearest_crossing(tip, unit * tip_length * 0.75, hit) ||
					(intersect_plane(axes[i], hit) && hit.distance_to(plane) < unit * gizmo_plane_radius)) {
				return true;
			}
		}
	}
	if (!rotate) {
		return false;
	}
	const real_t ring = unit * gizmo_ring;
	const real_t tolerance = unit * 0.1;
	if (nearest_crossing(center, ring, hit) && (hit - center).normalized().dot(forward) < 0.05) {
		for (const Vector3 &axis : axes) {
			if (std::abs((hit - center).dot(axis)) < tolerance) {
				return true;
			}
		}
	}
	for (const Vector3 &axis : axes) {
		if (intersect_plane(axis, hit) && (hit - center).normalized().dot(forward) <= 0.005 &&
				std::abs(hit.distance_to(center) - ring) < tolerance) {
			return true;
		}
	}
	const real_t along = ray.dot(center - origin);
	if (along <= 0.0) {
		return false;
	}
	const real_t distance = (origin + ray * along).distance_to(center);
	const real_t view_ring_scale = settings->has_setting("editors/3d/view_plane_rotation_gizmo_scale")
			? real_t(settings->get("editors/3d/view_plane_rotation_gizmo_scale")) : 1.15;
	return std::abs(distance - ring * view_ring_scale) < tolerance ||
			(distance < ring - tolerance && pressed(stock_trackball_button, "spatial_editor/trackball"));
}

void CaveEditor::_sync_stock_selection_bounds(const TypedArray<Node> &selection) {
	if (selection.is_empty()) {
		_restore_stock_selection_bounds();
		return;
	}
	for (int i = 0; i < selection.size(); ++i) {
		Node *node = Object::cast_to<Node>(selection[i]);
		Cave *cave = _cave_for(node);
		const bool generated_module = cave && node->get_parent() == cave->get_generated() &&
				!node->get_scene_file_path().is_empty();
		if (!_in_edited_scene(cave) || !(node == cave || Object::cast_to<CaveSculpt>(node) ||
					Object::cast_to<CaveFit>(node) || Object::cast_to<CaveSection>(node) ||
					Object::cast_to<CaveShelf>(node) || Object::cast_to<CaveWaypointEdit>(node) ||
					generated_module)) {
			_restore_stock_selection_bounds();
			return;
		}
	}
	stock_bounds_suppressed = true;
	_update_stock_selection_bounds();
}

void CaveEditor::_update_stock_selection_bounds() {
	if (!stock_bounds_suppressed) {
		return;
	}
	EditorInterface *editor = EditorInterface::get_singleton();
	RenderingServer *renderer = RenderingServer::get_singleton();
	if (!editor || !renderer) {
		return;
	}
	for (std::size_t i = 0; i < stock_bounds_cameras.size(); ++i) {
		StockBoundsCamera &state = stock_bounds_cameras[i];
		auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(state.instance));
		if (!camera) {
			SubViewport *viewport = editor->get_editor_viewport_3d(static_cast<int32_t>(i));
			camera = viewport ? viewport->get_camera_3d() : nullptr;
			if (!camera || camera->get_parent() != viewport) {
				continue;
			}
			state.configured_mask = 0;
			state.instance = camera->get_instance_id();
		}
		const uint32_t configured_mask = camera->get_cull_mask();
		if (configured_mask != state.configured_mask) {
			// Keep the camera's configured mask intact so View Gizmos and scene
			// switches still preserve Godot's actual editor preferences.
			renderer->camera_set_cull_mask(camera->get_camera_rid(), configured_mask & ~stock_edit_gizmo_layer);
			state.configured_mask = configured_mask;
		}
	}
}

void CaveEditor::_restore_stock_selection_bounds() {
	if (!stock_bounds_suppressed) {
		return;
	}
	stock_bounds_suppressed = false;
	RenderingServer *renderer = RenderingServer::get_singleton();
	for (StockBoundsCamera &state : stock_bounds_cameras) {
		if (auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(state.instance)); camera && renderer) {
			renderer->camera_set_cull_mask(camera->get_camera_rid(), camera->get_cull_mask());
		}
		state = {};
	}
}

} // namespace godot
