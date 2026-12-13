#include "cave_editor.h"

#include "cave_density.h"
#include "cave_editor_ui.h"
#include "cave_graph.h"
#include "cave_node.h"

#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace godot {
namespace {

constexpr real_t MIN_SCALE = 0.25;
constexpr real_t MAX_SCALE = 12.0;
constexpr real_t PICK_RADIUS = 13.0;
constexpr real_t DOT_LIFT = 0.14;
constexpr int ARC_STEPS = 32;
const char *properties[] = {"width_scale", "ceiling_scale"};
const char *labels[] = {"Width", "Height"};
const Color grip_colors[] = {Color(.49, .68, .65), Color(.63, .66, .76)};
const Color section_color(.94f, .51f, .24f, .89f);
const Color leader_color(.94f, .63f, .38f, .77f);
const Color occluded_color(.82f, .43f, .21f, .24f);

struct Grip {
	Vector3 position;
	Vector3 direction;
	real_t metres_per_scale = 1.0;
	real_t scale = 1.0;
};

struct Profile {
	std::array<Grip, 2> grips;
	Vector3 forward;
	cave::SectionFrame frame;
	Vector3 dot;
};

real_t scale_at(const Dictionary &point, int axis) {
	const real_t value = point.get(properties[axis], 1.0);
	return std::isfinite(value) ? std::clamp(value, MIN_SCALE, MAX_SCALE) : 1.0;
}

Dictionary point_record(const TypedArray<Dictionary> &records, const String &id) {
	for (int index = 0; index < records.size(); ++index) {
		const Dictionary point = records[index];
		if (point.get("id", String()) == id) {
			return point;
		}
	}
	return {};
}

bool estimated_frame(const TypedArray<Dictionary> &points, const Dictionary &passage,
		const String &point_id, const Dictionary &point, cave::SectionFrame &frame) {
	const PackedStringArray route = passage.get("points", PackedStringArray());
	const int64_t index = route.find(point_id);
	if (index < 0 || route.size() < 2) {
		return false;
	}
	const Vector3 position = point.get("position", Vector3());
	const Dictionary previous = index > 0 ? point_record(points, route[index - 1]) : Dictionary();
	const Dictionary next = index + 1 < route.size() ? point_record(points, route[index + 1]) : Dictionary();
	Vector3 forward = Vector3(next.get("position", position)) - Vector3(previous.get("position", position));
	forward.y = 0.0f;
	if (!position.is_finite() || !forward.is_finite() || forward.is_zero_approx()) {
		return false;
	}
	forward.normalize();
	const Vector3 up(0, 1, 0);
	const bool chamber = int(passage.get("mode", cave::TUNNEL)) == cave::CHAMBER;
	const real_t width_scale = passage.get("width_scale", 1.0);
	const real_t ceiling_scale = passage.get("ceiling_scale", 1.0);
	const real_t right = (chamber ? 2.45f : 1.7f) * scale_at(point, 0) * width_scale;
	const real_t ceiling = (chamber ? 3.6f : 3.1f) * scale_at(point, 1) * ceiling_scale;
	if (!std::isfinite(right) || !std::isfinite(ceiling) || right <= 0.0f || ceiling <= 0.0f) {
		return false;
	}
	frame = {Transform3D(Basis(forward.cross(up), up, -forward), position), float(right), float(right), float(ceiling), 0.0f};
	return true;
}

bool get_profile(Cave *cave, const Ref<CaveGraph> &graph, const String &point_id, Profile &profile) {
	if (!cave || graph.is_null() || point_id.is_empty()) {
		return false;
	}
	Dictionary passage;
	const TypedArray<Dictionary> passages = graph->get_passages();
	for (int index = 0; index < passages.size(); ++index) {
		const Dictionary candidate = passages[index];
		const PackedStringArray ids = candidate.get("points", PackedStringArray());
		if (!ids.has(point_id)) {
			continue;
		}
		const int mode = candidate.get("mode", cave::TUNNEL);
		if (mode == cave::SCENE) {
			return false;
		}
		if (passage.is_empty() && (mode == cave::TUNNEL || mode == cave::CHAMBER)) {
			passage = candidate;
		}
	}
	const TypedArray<Dictionary> points = graph->get_points();
	const Dictionary point = point_record(points, point_id);
	cave::SectionFrame frame;
	if (point.is_empty() || passage.is_empty()) {
		return false;
	}
	if (!cave->get_section_frame(passage.get("id", String()), point.get("position", Vector3()), frame) &&
			!estimated_frame(points, passage, point_id, point, frame)) {
		return false;
	}
	if (!frame.transform.is_finite() || !std::isfinite(frame.left) || !std::isfinite(frame.right) ||
			!std::isfinite(frame.floor) || !std::isfinite(frame.ceiling) || frame.ceiling <= frame.floor) {
		return false;
	}
	profile.frame = frame;
	profile.dot = Vector3(point.get("position", Vector3())) + Vector3(0, DOT_LIFT, 0);
	const Vector3 center = frame.transform.xform(Vector3(0, frame.floor + (frame.ceiling - frame.floor) * 0.45f, 0));
	const Vector3 extents[] = {
		Vector3(frame.right * 0.84f, frame.floor + (frame.ceiling - frame.floor) * 0.45f, 0),
		Vector3(0, frame.ceiling, 0),
	};
	const real_t profile_metres[] = {frame.right, frame.ceiling - frame.floor};
	profile.forward = frame.transform.basis.get_column(2);
	for (int axis = 0; axis < 2; ++axis) {
		Grip &grip = profile.grips[axis];
		grip.scale = scale_at(point, axis);
		grip.metres_per_scale = std::max(real_t(0.20), profile_metres[axis] / grip.scale);
		grip.direction = frame.transform.basis.get_column(axis);
		const Vector3 estimate = frame.transform.xform(extents[axis]);
		const real_t distance = (estimate - center).dot(grip.direction);
		const real_t inset = std::clamp(distance * 0.24f, real_t(0.12), real_t(0.27));
		grip.position = estimate - grip.direction * inset;
		const Dictionary hit = cave->find_support(center, grip.direction);
		if (!hit.is_empty()) {
			const real_t hit_distance = hit.get("distance", 0.0);
			const Vector3 normal = hit.get("normal", Vector3());
			if (std::isfinite(hit_distance) && hit_distance > inset + 0.10f && hit_distance < distance * 1.6f + 0.3f &&
					normal.dot(grip.direction) < -0.20f) {
				grip.position = Vector3(hit["position"]) - grip.direction * inset;
			}
		}
	}
	return true;
}

void triangle(ImmediateMesh &mesh, const Vector3 &a, const Vector3 &b, const Vector3 &c) {
	mesh.surface_add_vertex(a);
	mesh.surface_add_vertex(b);
	mesh.surface_add_vertex(c);
}

void draw_grip(ImmediateMesh &mesh, const Vector3 &at, const Vector3 &axis,
		const Vector3 &across, const Vector3 &forward, const Color &color, real_t size) {
	// A short double arrow in two planes reads from the cave interior and in overhead views.
	mesh.surface_set_color(color);
	for (const Vector3 &plane : {across, forward}) {
		const Vector3 shaft = axis * (size * 0.55f);
		const Vector3 stem = plane * (size * 0.115f);
		triangle(mesh, at - shaft - stem, at + shaft - stem, at + shaft + stem);
		triangle(mesh, at - shaft - stem, at + shaft + stem, at - shaft + stem);
		const Vector3 wing = plane * (size * 0.43f);
		triangle(mesh, at + axis * size, at + shaft + wing, at + shaft - wing);
		triangle(mesh, at - axis * size, at - shaft - wing, at - shaft + wing);
	}
}

void stroke(ImmediateMesh &mesh, const Vector3 &from, const Vector3 &to) {
	mesh.surface_add_vertex(from);
	mesh.surface_add_vertex(to);
}

void dashed_stroke(ImmediateMesh &mesh, const Vector3 &from, const Vector3 &to) {
	const real_t length = from.distance_to(to);
	if (!(length > 0.0) || !std::isfinite(length)) {
		return;
	}
	const int count = int(std::ceil(std::clamp(length / 0.27f, real_t(1), real_t(512))));
	for (int index = 0; index < count; ++index) {
		stroke(mesh, from.lerp(to, real_t(index) / count), from.lerp(to, (index + .53f) / count));
	}
}

Ref<StandardMaterial3D> sketch_material(bool occluded) {
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, occluded);
	material->set_render_priority(occluded ? -1 : 0);
	return material;
}

void draw_profile_sketch(MeshInstance3D &guide, const Profile &profile) {
	auto *sketch = Object::cast_to<MeshInstance3D>(guide.get_node_or_null("_CaveWaypointProfileOutline"));
	if (!sketch) {
		sketch = memnew(MeshInstance3D);
		sketch->set_name("_CaveWaypointProfileOutline");
		sketch->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		sketch->set_mesh(mesh);
		guide.add_child(sketch, false, Node::INTERNAL_MODE_BACK);
	}
	const Ref<ImmediateMesh> mesh = sketch->get_mesh();
	const bool has_materials = mesh->get_surface_count() == 2;
	const Ref<Material> visible_material = has_materials ? mesh->surface_get_material(0) : Ref<Material>(sketch_material(false));
	const Ref<Material> occluded_material = has_materials ? mesh->surface_get_material(1) : Ref<Material>(sketch_material(true));
	mesh->clear_surfaces();

	const cave::SectionFrame &frame = profile.frame;
	const real_t span = std::max(real_t(0.12), real_t(frame.ceiling - frame.floor));
	const real_t floor = frame.floor;
	const auto in_cave = [&](real_t x, real_t y) {
		return frame.transform.xform(Vector3(x, y, 0));
	};
	std::array<Vector3, ARC_STEPS + 1> contour;
	for (int step = 0; step <= ARC_STEPS; ++step) {
		const real_t theta = Math::PI * step / ARC_STEPS;
		const real_t side = std::cos(theta);
		contour[step] = in_cave(side * (side >= 0.0 ? frame.right : frame.left), floor + span * std::sin(theta));
	}

	mesh->surface_begin(Mesh::PRIMITIVE_LINES, visible_material);
	mesh->surface_set_color(section_color);
	for (int step = 1; step <= ARC_STEPS; ++step) {
		stroke(*mesh.ptr(), contour[step - 1], contour[step]);
	}
	stroke(*mesh.ptr(), contour.back(), contour.front());
	mesh->surface_set_color(leader_color);
	stroke(*mesh.ptr(), in_cave(0, floor), profile.dot);
	const Vector3 grip = frame.transform.affine_inverse().xform(profile.grips[0].position);
	const real_t height = std::clamp((grip.y - floor) / span, real_t(0), real_t(1));
	const real_t width_at_grip = frame.right * std::sqrt(std::max(real_t(0), real_t(1) - height * height));
	stroke(*mesh.ptr(), in_cave(width_at_grip, floor + span * height), profile.grips[0].position);
	stroke(*mesh.ptr(), in_cave(0, floor + span), profile.grips[1].position);
	mesh->surface_end();

	// The dashed underlay keeps the cross-section locatable when its nominal boundary is inside rock.
	mesh->surface_begin(Mesh::PRIMITIVE_LINES, occluded_material);
	mesh->surface_set_color(occluded_color);
	for (int step = 1; step <= ARC_STEPS; ++step) {
		dashed_stroke(*mesh.ptr(), contour[step - 1], contour[step]);
	}
	dashed_stroke(*mesh.ptr(), contour.back(), contour.front());
	mesh->surface_end();
}

real_t axis_parameter(const Vector3 &anchor, const Vector3 &axis, const Vector3 &ray_origin, const Vector3 &ray_direction) {
	const real_t alignment = axis.dot(ray_direction);
	const real_t denominator = 1.0f - alignment * alignment;
	if (denominator < 0.12f) {
		return std::numeric_limits<real_t>::quiet_NaN();
	}
	const Vector3 from_anchor = ray_origin - anchor;
	return (from_anchor.dot(axis) - from_anchor.dot(ray_direction) * alignment) / denominator;
}

} // namespace

void CaveEditor::_clear_point_profile_guide() {
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(point_profile_guide_instance));
	point_profile_guide_instance = 0;
	if (!guide) {
		return;
	}
	guide->hide();
	// Inspector selection can replace the guide in this same editor update.
	if (Node *parent = guide->get_parent()) {
		parent->remove_child(guide);
	}
	guide->queue_free();
}

void CaveEditor::_update_point_profile_guide() {
	Cave *cave = _cave();
	Profile profile;
	if (tool != SELECT || !_route_context() || !drag.id.is_empty() ||
			!get_profile(cave, watched_graph, selected_point, profile)) {
		_clear_point_profile_guide();
		return;
	}
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(point_profile_guide_instance));
	if (!guide) {
		guide = memnew(MeshInstance3D);
		guide->set_name("_CaveWaypointProfileGrips");
		guide->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
		material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		guide->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		guide->set_mesh(mesh);
		cave->add_child(guide, false, Node::INTERNAL_MODE_BACK);
		point_profile_guide_instance = guide->get_instance_id();
	}
	const Ref<ImmediateMesh> mesh = guide->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
	for (int axis = 0; axis < 2; ++axis) {
		Grip &grip = profile.grips[axis];
		const bool active = point_profile_drag.axis == axis && point_profile_drag.point == selected_point;
		if (active) {
			grip.position = point_profile_drag.origin + point_profile_drag.direction *
					((grip.scale - point_profile_drag.initial_value) * point_profile_drag.metres_per_scale);
		}
		const Color color = active ? grip_colors[axis].lightened(0.21f) : grip_colors[axis];
		draw_grip(*mesh.ptr(), grip.position, grip.direction, profile.grips[1 - axis].direction,
				profile.forward, color, active ? 0.17f : 0.14f);
	}
	mesh->surface_end();
	draw_profile_sketch(*guide, profile);
}

int32_t CaveEditor::_point_profile_input(Camera3D *camera, const Ref<InputEvent> &event) {
	Cave *cave = _cave();
	if (!camera || !cave || tool != SELECT || selected_point.is_empty() || !drag.id.is_empty()) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> button = event;
	const Ref<InputEventKey> key = event;
	if (point_profile_drag.axis >= 0) {
		const auto &state = point_profile_drag;
		const auto current = cave->get_graph();
		if ((current != state.original && current != state.draft) || state.point != selected_point) {
			_finish_point_profile_drag(false);
			return AFTER_GUI_INPUT_PASS;
		}
		if ((key.is_valid() && key->is_pressed() && key->get_keycode() == KEY_ESCAPE) ||
				(button.is_valid() && button->is_pressed() && button->get_button_index() == MOUSE_BUTTON_RIGHT)) {
			_finish_point_profile_drag(false);
			return AFTER_GUI_INPUT_STOP;
		}
		if (button.is_valid() && !button->is_pressed() && button->get_button_index() == MOUSE_BUTTON_LEFT) {
			_finish_point_profile_drag(true);
			return AFTER_GUI_INPUT_STOP;
		}
		const Ref<InputEventMouseMotion> motion = event;
		if (motion.is_null()) {
			return AFTER_GUI_INPUT_PASS;
		}
		const Vector2 screen = motion->get_position();
		if (screen.distance_squared_to(state.press) < 4.0f && current == state.original) {
			return AFTER_GUI_INPUT_STOP;
		}
		real_t delta = (screen - state.press).dot(state.screen_direction) * state.metres_per_pixel;
		if (std::isfinite(state.initial_parameter)) {
			const auto parameter_at = [&](const Vector2 &pixel) {
				const Ray ray = _local_ray(cave, camera, pixel);
				return axis_parameter(state.origin, state.direction, ray.origin, ray.direction);
			};
			Vector2 reliable = screen;
			real_t parameter = parameter_at(screen);
			if (!std::isfinite(parameter)) {
				// Continue screen motion from the edge of the reliable ray projection to avoid a jump.
				reliable = state.press;
				Vector2 unstable = screen;
				parameter = state.initial_parameter;
				for (int pass = 0; pass < 9; ++pass) {
					const Vector2 probe = reliable.lerp(unstable, 0.5f);
					const real_t candidate = parameter_at(probe);
					if (std::isfinite(candidate)) {
						reliable = probe;
						parameter = candidate;
					} else {
						unstable = probe;
					}
				}
			}
			delta = parameter - state.initial_parameter +
					(screen - reliable).dot(state.screen_direction) * state.metres_per_pixel;
		}
		const real_t value = std::clamp(state.initial_value + delta / state.metres_per_scale, MIN_SCALE, MAX_SCALE);
		const int axis = state.axis;
		TypedArray<Dictionary> points = state.draft->get_points();
		const int index = _find(points, state.point);
		if (index < 0 || Math::is_equal_approx(value, scale_at(points[index], axis))) {
			return AFTER_GUI_INPUT_STOP;
		}
		Dictionary point = Dictionary(points[index]).duplicate();
		point[properties[axis]] = value;
		points[index] = point;
		state.draft->set_points(points);
		if (current == state.original) {
			cave->set_graph(state.draft);
			_watch_graph();
			_graph_changed();
		}
		if (toolbar) {
			toolbar->set_status(String(labels[axis]) + "  " + String::num(value, 2) + String::utf8("×"));
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (button.is_null() || !button->is_pressed() || button->get_button_index() != MOUSE_BUTTON_LEFT ||
			button->is_alt_pressed() || button->is_ctrl_pressed() || button->is_meta_pressed() || button->is_shift_pressed()) {
		return AFTER_GUI_INPUT_PASS;
	}
	Profile profile;
	if (!get_profile(cave, watched_graph, selected_point, profile)) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector2 screen = button->get_position();
	const Ray ray = _local_ray(cave, camera, screen);
	int picked = -1;
	real_t nearest = PICK_RADIUS * PICK_RADIUS;
	for (int axis = 0; axis < 2; ++axis) {
		const Grip &grip = profile.grips[axis];
		const Vector3 world = cave->to_global(grip.position);
		if (camera->is_position_behind(world)) {
			continue;
		}
		const real_t distance = camera->unproject_position(world).distance_squared_to(screen);
		if (distance < nearest && _visible_at(cave, camera, grip.position)) {
			nearest = distance;
			picked = axis;
		}
	}
	if (picked < 0) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Grip &grip = profile.grips[picked];
	const Vector3 world = cave->to_global(grip.position);
	const Vector3 axis_world = cave->to_global(grip.position + grip.direction);
	const Vector2 at = camera->unproject_position(world);
	const Vector2 travel = camera->is_position_behind(axis_world) ? Vector2() : camera->unproject_position(axis_world) - at;
	const Vector2 screen_direction = travel.length() >= 5.0f ? travel.normalized() : (picked == 0 ? Vector2(1, 0) : Vector2(0, -1));
	const Vector3 camera_axis = camera->get_camera_transform().basis.get_column(picked);
	const real_t axis_scale = cave->get_global_transform().basis.inverse().xform(camera_axis).length();
	const real_t alternate_pixels = camera->unproject_position(world + camera_axis / std::max(axis_scale, real_t(0.001))).distance_to(at);
	const real_t pixels_per_metre = travel.length() >= 5.0f ? travel.length() : alternate_pixels;
	const real_t metres_per_pixel = 1.0f / std::max(real_t(14), pixels_per_metre);
	const Ref<CaveGraph> original = cave->get_graph();
	if (original.is_null() || original != watched_graph) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<CaveGraph> draft = original->duplicate(true);
	if (draft.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	point_profile_drag = {picked, selected_point, grip.position, grip.direction, screen, screen_direction,
		axis_parameter(grip.position, grip.direction, ray.origin, ray.direction), grip.scale, grip.metres_per_scale,
		metres_per_pixel, original, draft};
	_update_point_profile_guide();
	return AFTER_GUI_INPUT_STOP;
}

void CaveEditor::_finish_point_profile_drag(bool commit) {
	const PointProfileDrag last = point_profile_drag;
	point_profile_drag = {};
	Cave *cave = _cave();
	if (last.axis < 0 || !cave) {
		return;
	}
	if (cave->get_graph() == last.draft) {
		const TypedArray<Dictionary> points = last.draft->get_points();
		const int index = _find(points, last.point);
		EditorUndoRedoManager *undo = get_undo_redo();
		if (commit && undo && index >= 0 && !Math::is_equal_approx(scale_at(points[index], last.axis), last.initial_value)) {
			undo->create_action(last.axis == 0 ? "Resize Cave Waypoint Width" : "Resize Cave Waypoint Height", UndoRedo::MERGE_DISABLE, cave);
			undo->add_do_property(cave, "graph", last.draft);
			undo->add_undo_property(cave, "graph", last.original);
			undo->commit_action(false);
		} else {
			cave->set_graph(last.original);
		}
		_watch_graph();
		_graph_changed();
	} else {
		_update_point_profile_guide();
	}
	if (toolbar) {
		toolbar->set_status(String());
	}
}

} // namespace godot
