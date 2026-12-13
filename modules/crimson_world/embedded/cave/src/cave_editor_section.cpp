#include "cave_editor.h"

#include "cave_density.h"
#include "cave_editor_ui.h"
#include "cave_node.h"
#include "cave_section.h"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace godot {
namespace {
const char *properties[] = {"left_wall_offset", "right_wall_offset", "floor_offset", "ceiling_offset"};
const Color colors[] = {Color(0.32, .91, .78), Color(.32, .91, .78), Color(1.0, .72, .36), Color(.62, .75, 1.0)};
const char *names[] = {"Left wall", "Right wall", "Floor", "Ceiling"};
const Vector3 outward[] = {Vector3(-1, 0, 0), Vector3(1, 0, 0), Vector3(0, -1, 0), Vector3(0, 1, 0)};
const Color section_trace_color(0.92, 0.58, 0.32);

bool supports_section(const Dictionary &passage) {
	const int mode = passage.get("mode", cave::TUNNEL);
	return mode == cave::TUNNEL || mode == cave::CHAMBER;
}

Dictionary point_index(const TypedArray<Dictionary> &points) {
	Dictionary indexed;
	for (int i = 0; i < points.size(); ++i) {
		const Dictionary point = points[i];
		indexed[point.get("id", String())] = point;
	}
	return indexed;
}

bool station_frame(Cave &cave, const Ref<CaveGraph> &graph, const Dictionary &passage,
		int segment, real_t fraction, cave::SectionFrame &frame) {
	const PackedStringArray route = passage.get("points", PackedStringArray());
	if (segment < 0 || segment + 1 >= route.size()) {
		return false;
	}
	const Dictionary points = point_index(graph->get_points());
	if (!points.has(route[segment]) || !points.has(route[segment + 1])) {
		return false;
	}
	const Vector3 from = Dictionary(points[route[segment]]).get("position", Vector3());
	const Vector3 to = Dictionary(points[route[segment + 1]]).get("position", Vector3());
	return cave.get_section_frame(passage.get("id", String()), from.lerp(to, fraction), frame);
}

real_t profile_factor(const Dictionary &passage, const Dictionary &from, const Dictionary &to,
		const StringName &property, real_t fraction) {
	const real_t a = from.get(property, 1.0);
	const real_t b = to.get(property, 1.0);
	const real_t scale = passage.get(property, 1.0);
	const real_t factor = scale * Math::lerp(a, b, fraction);
	return std::isfinite(factor) && factor > 0.0 ? factor : 1.0;
}

struct SectionShape {
	Transform3D frame;
	real_t left = 0;
	real_t right = 0;
	real_t floor = 0;
	real_t roof = 0;
	std::array<Vector3, 4> handles;

	std::array<Vector3, 4> estimated_handles() const {
		const real_t middle = floor + (roof - floor) * 0.5;
		return {Vector3(left + 0.10, middle, 0), Vector3(right - 0.10, middle, 0),
				Vector3(0, floor + 0.13, 0), Vector3(0, roof - 0.13, 0)};
	}
};

bool section_shape(Cave *cave, CaveSection *section, SectionShape &shape) {
	cave::SectionFrame frame;
	if (!cave->get_section_frame(section->get_passage_id(), cave->to_local(section->get_global_position()), frame)) {
		return false;
	}
	shape.frame = frame.transform;
	shape.left = -std::max(0.28f, frame.left + section->get_left_wall_offset());
	shape.right = std::max(0.28f, frame.right + section->get_right_wall_offset());
	shape.floor = frame.floor + section->get_floor_offset();
	shape.roof = std::max(shape.floor + 0.45f, frame.ceiling + section->get_ceiling_offset());
	shape.handles = shape.estimated_handles();
	const Vector3 center(0, shape.floor + (shape.roof - shape.floor) * 0.5f, 0);
	const Transform3D inverse = shape.frame.affine_inverse();
	for (int i = 0; i < int(shape.handles.size()); ++i) {
		const Vector3 cast_direction = shape.frame.basis.xform(outward[i]);
		const Vector3 start = shape.frame.xform(center);
		const Dictionary hit = cave->find_support(start, cast_direction);
		if (!hit.is_empty() && float(hit.get("distance", 32.0)) < 18.0 &&
				Vector3(hit.get("normal", Vector3())).dot(cast_direction) < -0.20f) {
			shape.handles[i] = inverse.xform(Vector3(hit["position"])) - outward[i] * 0.17f;
		}
	}
	return true;
}

void line(ImmediateMesh &mesh, const Vector3 &from, const Vector3 &to, const Color &color) {
	mesh.surface_set_color(color);
	mesh.surface_add_vertex(from);
	mesh.surface_add_vertex(to);
}

void retire_guide(uint64_t &instance) {
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(instance));
	instance = 0;
	if (!guide) {
		return;
	}
	guide->hide();
	guide->queue_free();
	// Release the name before building a replacement in the same selection change.
	if (Node *parent = guide->get_parent()) {
		parent->remove_child(guide);
	}
}

void draw_section_trace(ImmediateMesh &mesh, Cave &cave, const SectionShape &shape, bool sample_rock, const Color &color) {
	constexpr int samples = 24;
	struct Sample {
		Vector3 local;
		bool touches_rock = false;
	};
	std::array<Sample, samples> ring;
	const real_t half_height = (shape.roof - shape.floor) * 0.5;
	const Vector3 center(0, shape.floor + half_height, 0);
	const Vector3 start = shape.frame.xform(center);
	bool has_hits = false;
	for (int i = 0; i < samples; ++i) {
		const real_t angle = real_t(i) * Math::TAU / samples;
		const Vector3 radial(std::cos(angle), std::sin(angle), 0);
		const real_t spread = radial.x < 0.0 ? -shape.left : shape.right;
		const Vector3 estimated(radial.x * spread, radial.y * half_height, 0);
		Sample &sample = ring[i];
		sample.local = center + estimated * 0.96;
		if (!sample_rock) {
			continue;
		}
		const Vector3 direction = shape.frame.basis.xform(radial);
		const Dictionary hit = cave.find_support(start, direction);
		const real_t distance = hit.get("distance", 0.0);
		const Vector3 normal = hit.get("normal", Vector3());
		if (distance >= 0.06 && distance <= estimated.length() * 1.65 + 0.45 && normal.dot(direction) < -0.15) {
			sample.local = center + radial * (distance - 0.045);
			sample.touches_rock = true;
			has_hits = true;
		}
	}
	for (int i = 0; i < samples; ++i) {
		const Sample &current = ring[i];
		const Sample &next = ring[(i + 1) % samples];
		if (!has_hits || (current.touches_rock && next.touches_rock)) {
			line(mesh, current.local, next.local, color);
		}
	}
}

real_t axis_parameter(const Vector3 &origin, const Vector3 &direction, const Vector3 &view_origin, const Vector3 &view_direction) {
	const real_t dot = direction.dot(view_direction);
	const real_t determinant = 1.0 - dot * dot;
	const Vector3 relative = origin - view_origin;
	return determinant > 0.01 ? (dot * view_direction.dot(relative) - direction.dot(relative)) / determinant : 0.0;
}
}

CaveEditor::SegmentHit CaveEditor::_pick_section_surface(Camera3D *camera, const Vector2 &screen) const {
	Cave *cave = _cave();
	if (!cave || !camera || watched_graph.is_null()) {
		return {};
	}
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	const Ray ray = _local_ray(cave, camera, screen);
	const Dictionary ground = cave->pick_surface(ray.origin, ray.direction);
	if (!ground.is_empty()) {
		const Vector3 at = ground["position"];
		const Vector3 normal = ground["normal"];
		const Vector2 flat(at.x, at.z);
		const Dictionary points = point_index(watched_graph->get_points());
		SegmentHit result;
		real_t best = std::numeric_limits<real_t>::infinity();
		for (int p = 0; p < passages.size(); ++p) {
			const Dictionary passage = passages[p];
			if (!supports_section(passage)) {
				continue;
			}
			const bool chamber = int(passage.get("mode", cave::TUNNEL)) == cave::CHAMBER;
			const bool selected = !selected_passage.is_empty() && passage.get("id", String()) == selected_passage;
			const PackedStringArray route = passage.get("points", PackedStringArray());
			for (int i = 0; i + 1 < route.size(); ++i) {
				if (!points.has(route[i]) || !points.has(route[i + 1])) {
					continue;
				}
				const Dictionary from = points[route[i]];
				const Dictionary to = points[route[i + 1]];
				const Vector3 a = from.get("position", Vector3());
				const Vector3 b = to.get("position", Vector3());
				const Vector2 start(a.x, a.z);
				const Vector2 along(b.x - a.x, b.z - a.z);
				const real_t run_squared = along.length_squared();
				if (!a.is_finite() || !b.is_finite() || run_squared < 0.0001) {
					continue;
				}
				const real_t fraction = std::clamp((flat - start).dot(along) / run_squared, real_t(0), real_t(1));
				const real_t sideways = (flat - (start + along * fraction)).length();
				const real_t width = (chamber ? 3.9 : 3.6) * profile_factor(passage, from, to, "width_scale", fraction);
				const real_t height = (chamber ? 3.6 : 3.25) * profile_factor(passage, from, to, "ceiling_scale", fraction);
				const real_t elevation = at.y - Math::lerp(a.y, b.y, fraction);
				if (sideways > width + 0.70 || elevation < -1.2 || elevation > height * 1.45 + 0.60) {
					continue;
				}
				// Favor the floor level and account for roof height when routes overlap in plan view.
				real_t vertical = std::max({ -elevation, elevation - height, real_t(0) }) * 1.6 +
						std::abs(elevation - height * 0.5) * 0.18;
				if (normal.y > 0.55) {
					vertical = std::abs(elevation) * 1.55;
				} else if (normal.y < -0.55) {
					vertical = std::abs(elevation - height);
				}
				const real_t score = sideways * sideways + vertical * vertical - (selected ? 0.18 : 0.0);
				if (score < best) {
					best = score;
					result = {p, i, fraction};
				}
			}
		}
		if (result.passage_index >= 0) {
			return result;
		}
	}
	const SegmentHit route = _pick_segment(camera, screen);
	return route.passage_index >= 0 && route.passage_index < passages.size() &&
			supports_section(passages[route.passage_index]) ? route : SegmentHit();
}

void CaveEditor::_clear_section_placement() {
	retire_guide(section_placement_instance);
}

void CaveEditor::_update_section_placement(Camera3D *camera, const Vector2 &screen) {
	Cave *cave = _cave();
	if (tool != SECTION || !cave || !camera || watched_graph.is_null() || section_drag.handle >= 0) {
		_clear_section_placement();
		return;
	}
	const SegmentHit hit = _pick_section_surface(camera, screen);
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	cave::SectionFrame frame;
	if (hit.passage_index < 0 || hit.passage_index >= passages.size() ||
			!station_frame(*cave, watched_graph, passages[hit.passage_index], hit.segment_index, hit.fraction, frame)) {
		_clear_section_placement();
		return;
	}
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(section_placement_instance));
	if (!guide) {
		guide = memnew(MeshInstance3D);
		guide->set_name("_CaveSectionPlacement");
		guide->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> ink;
		ink.instantiate();
		ink->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		ink->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		ink->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
		ink->set_albedo(Color(1, 1, 1, 0.62));
		ink->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		guide->set_material_override(ink);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		guide->set_mesh(mesh);
		cave->add_child(guide, false, Node::INTERNAL_MODE_BACK);
		section_placement_instance = guide->get_instance_id();
	}
	const Ref<ImmediateMesh> mesh = guide->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES);
	const SectionShape shape{frame.transform, -frame.left, frame.right, frame.floor, frame.ceiling, {}};
	draw_section_trace(*mesh.ptr(), *cave, shape, true, section_trace_color);
	// Mark the route station even if the contour opens into a branch.
	const real_t floor = frame.floor + 0.13;
	line(*mesh.ptr(), Vector3(-0.14, floor, 0), Vector3(0.14, floor, 0), section_trace_color);
	mesh->surface_end();
	guide->set_transform(frame.transform);
}

void CaveEditor::_place_section(const SegmentHit &hit) {
	Cave *cave = _cave();
	if (!cave || watched_graph.is_null() || hit.passage_index < 0) {
		toolbar->set_status("Click a tunnel or chamber floor or wall.");
		return;
	}
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	if (hit.passage_index >= passages.size()) {
		return;
	}
	const Dictionary passage = passages[hit.passage_index];
	if (!supports_section(passage)) {
		toolbar->set_status("Choose a tunnel or chamber. Stairs and scene modules have authored profiles.");
		return;
	}
	const String id = passage.get("id", String());
	cave::SectionFrame frame;
	if (!station_frame(*cave, watched_graph, passage, hit.segment_index, hit.fraction, frame)) {
		toolbar->set_status("Resolve the cave layout before editing this cross-section.");
		return;
	}
	EditorInterface *editor = EditorInterface::get_singleton();
	if (!editor || !editor->get_edited_scene_root()) {
		return;
	}
	_clear_section_placement();
	auto *section = memnew(CaveSection);
	section->set_name("CaveSection");
	section->set_transform(frame.transform);
	section->set_passage_id(id);
	auto *undo = get_undo_redo();
	undo->create_action("Add Cave Section", UndoRedo::MERGE_DISABLE, cave);
	undo->add_do_method(cave, "add_child", section, true);
	undo->add_do_method(section, "set_owner", editor->get_edited_scene_root());
	undo->add_do_reference(section);
	undo->add_undo_method(cave, "remove_child", section);
	undo->commit_action();
	editor->get_selection()->clear();
	editor->get_selection()->add_node(section);
	editor->edit_node(section);
	_set_context(cave, section);
	section_handles_visible = true;
	_show_section_guide();
	toolbar->set_status("Drag the four section handles. Length and Fade are in the Inspector.");
}

void CaveEditor::_clear_section_guide() {
	retire_guide(section_guide_instance);
}

void CaveEditor::_show_section_guide() {
	Cave *cave = _cave();
	auto *section = Object::cast_to<CaveSection>(_target());
	SectionShape shape;
	if (!cave || !section || !section_handles_visible || (tool != SELECT && tool != SECTION) ||
			!section_shape(cave, section, shape)) {
		_clear_section_guide();
		return;
	}
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(section_guide_instance));
	if (!guide) {
		guide = memnew(MeshInstance3D);
		guide->set_name("_CaveSectionHandles");
		guide->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		guide->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		guide->set_mesh(mesh);
		cave->add_child(guide, false, Node::INTERNAL_MODE_BACK);
		section_guide_instance = guide->get_instance_id();
	}
	const Ref<ImmediateMesh> mesh = guide->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES);
	if (section_drag.handle >= 0) {
		const real_t value = section->get(properties[section_drag.handle]);
		const Vector3 position = section_drag.origin + section_drag.direction * (value - section_drag.initial_value);
		shape.handles[section_drag.handle] = shape.frame.affine_inverse().xform(position);
	}
	draw_section_trace(*mesh.ptr(), *cave, shape, section_drag.handle < 0, Color(0.62, 0.39, 0.23));
	for (int i = 0; i < int(shape.handles.size()); ++i) {
		const Vector3 at = shape.handles[i];
		const real_t size = section_drag.handle == i ? 0.19f : 0.135f;
		const Vector3 dx(size, 0, 0), dy(0, size, 0);
		line(*mesh.ptr(), at, at + outward[i] * 0.20f, colors[i]);
		line(*mesh.ptr(), at + dx, at + dy, colors[i]);
		line(*mesh.ptr(), at + dy, at - dx, colors[i]);
		line(*mesh.ptr(), at - dx, at - dy, colors[i]);
		line(*mesh.ptr(), at - dy, at + dx, colors[i]);
		line(*mesh.ptr(), at - Vector3(0, 0, size), at + Vector3(0, 0, size), colors[i]);
	}
	mesh->surface_end();
	guide->set_transform(shape.frame);
}

int32_t CaveEditor::_section_input(Camera3D *camera, const Ref<InputEvent> &event) {
	Cave *cave = _cave();
	auto *section = Object::cast_to<CaveSection>(_target());
	if (!cave || !section) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (const Ref<InputEventKey> key = event; section_drag.handle >= 0 &&
			key.is_valid() && key->is_pressed() && key->get_keycode() == KEY_ESCAPE) {
		_finish_section_drag(false);
		return AFTER_GUI_INPUT_STOP;
	}
	if (const Ref<InputEventMouseMotion> motion = event; section_drag.handle >= 0 && motion.is_valid()) {
		if (motion->get_button_mask().has_flag(MOUSE_BUTTON_MASK_RIGHT) ||
				motion->get_button_mask().has_flag(MOUSE_BUTTON_MASK_MIDDLE) || motion->is_alt_pressed()) {
			return AFTER_GUI_INPUT_PASS;
		}
		const Ray ray = _local_ray(cave, camera, motion->get_position());
		const real_t value = section_drag.initial_value + axis_parameter(section_drag.origin, section_drag.direction,
				ray.origin, ray.direction) - section_drag.initial_parameter;
		section->set(properties[section_drag.handle], value);
		const double current = section->get(properties[section_drag.handle]);
		toolbar->set_status(String(names[section_drag.handle]) + String("  ") + String::num(current, 2) + String(" m"));
		return AFTER_GUI_INPUT_STOP;
	}
	const Ref<InputEventMouseButton> click = event;
	if (click.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (click->get_button_index() != MOUSE_BUTTON_LEFT) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!click->is_pressed() && section_drag.handle >= 0) {
		_finish_section_drag(true);
		return AFTER_GUI_INPUT_STOP;
	}
	if (!click->is_pressed() || click->is_alt_pressed() || click->is_ctrl_pressed() ||
			click->is_meta_pressed() || click->is_shift_pressed()) {
		return AFTER_GUI_INPUT_PASS;
	}
	SectionShape shape;
	if (!section_shape(cave, section, shape)) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Vector2 screen = click->get_position();
	const Ray ray = _local_ray(cave, camera, screen);
	real_t nearest = 14.0f * 14.0f;
	for (int i = 0; i < int(shape.handles.size()); ++i) {
		const Vector3 position = shape.frame.xform(shape.handles[i]);
		const Vector3 world = cave->to_global(position);
		if (camera->is_position_behind(world) || !_visible_at(cave, camera, position)) {
			continue;
		}
		const real_t distance = camera->unproject_position(world).distance_squared_to(screen);
		const Vector3 axis = i < 2 ? shape.frame.basis.get_column(0) * (i == 0 ? -1.0f : 1.0f)
								  : shape.frame.basis.get_column(1);
		if (distance < nearest && std::abs(axis.dot(ray.direction)) < 0.995) {
			nearest = distance;
			section_drag = {i, position, axis, real_t(section->get(properties[i])),
					axis_parameter(position, axis, ray.origin, ray.direction)};
		}
	}
	if (section_drag.handle < 0) {
		return AFTER_GUI_INPUT_PASS;
	}
	_clear_section_placement();
	_show_section_guide();
	return AFTER_GUI_INPUT_STOP;
}

void CaveEditor::_finish_section_drag(bool commit) {
	const SectionDrag prior = section_drag;
	section_drag = {};
	auto *section = Object::cast_to<CaveSection>(_target());
	if (prior.handle < 0 || !section) {
		return;
	}
	const StringName property = properties[prior.handle];
	const real_t value = section->get(property);
	if (!commit) {
		section->set(property, prior.initial_value);
	} else if (!Math::is_equal_approx(value, prior.initial_value)) {
		auto *undo = get_undo_redo();
		undo->create_action("Shape Cave Section", UndoRedo::MERGE_DISABLE, _cave());
		undo->add_do_property(section, property, value);
		undo->add_undo_property(section, property, prior.initial_value);
		undo->commit_action(false);
	}
	_show_section_guide();
}

} // namespace godot
