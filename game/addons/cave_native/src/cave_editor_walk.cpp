#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_node.h"
#include "cave_walk.h"

#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/core/object.hpp>

namespace godot {
namespace {

const Color route_pass(0.21f, 0.93f, 0.61f);
const Color route_pending(1.0f, 0.68f, 0.26f);
const Color stop_color(1.0f, 0.24f, 0.27f);
const Color start_color(0.33f, 0.84f, 1.0f);
const Vector3 lift(0, 0.14f, 0);

void line(const Ref<ImmediateMesh> &mesh, const Vector3 &a, const Vector3 &b, const Color &color) {
	mesh->surface_set_color(color);
	mesh->surface_add_vertex(a);
	mesh->surface_add_vertex(b);
}

void append_path(const Ref<ImmediateMesh> &mesh, const PackedVector3Array &points, const Color &color) {
	for (int64_t index = 1; index < points.size(); ++index) {
		line(mesh, points[index - 1] + lift, points[index] + lift, color);
	}
}

void append_marker(const Ref<ImmediateMesh> &mesh, const Vector3 &point, const Color &color, real_t radius) {
	const Vector3 center = point + lift;
	const Vector3 east(radius, 0, 0);
	const Vector3 north(0, 0, radius);
	line(mesh, center - east, center + east, color);
	line(mesh, center - north, center + north, color);
	line(mesh, center, center + Vector3(0, radius * 2, 0), color);
	line(mesh, center + east, center + north, color);
	line(mesh, center + north, center - east, color);
	line(mesh, center - east, center - north, color);
	line(mesh, center - north, center + east, color);
}

} // namespace

void CaveEditor::_clear_walk() {
	if (auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(walk_guide_instance))) {
		guide->hide();
		guide->queue_free();
	}
	walk_guide_instance = 0;
	walk_from = String();
	walk_to = String();
}

void CaveEditor::_walk_click(const String &point_id) {
	if (tool != WALK_ROUTE || _cave() == nullptr || toolbar == nullptr) {
		return;
	}
	if (point_id.is_empty()) {
		toolbar->set_status(walk_from.is_empty() || !walk_to.is_empty()
						? "Click the starting waypoint." : "Click a different destination waypoint.");
		return;
	}
	if (walk_from.is_empty() || !walk_to.is_empty()) {
		walk_from = point_id;
		walk_to = String();
	} else if (point_id != walk_from) {
		walk_to = point_id;
	}
	_walk_ready(true);
}

void CaveEditor::_walk_ready(bool ok) {
	Cave *cave = _cave();
	if (tool != WALK_ROUTE || cave == nullptr || toolbar == nullptr || walk_from.is_empty()) {
		return;
	}
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(walk_guide_instance));
	if (guide != nullptr) {
		guide->hide();
	}

	const Ref<CaveGraph> graph = cave->get_graph();
	const TypedArray<Dictionary> points = graph.is_valid() ? graph->get_points() : TypedArray<Dictionary>();
	const int first = _find(points, walk_from);
	const int last = _find(points, walk_to);
	if (first < 0 || (!walk_to.is_empty() && last < 0)) {
		_clear_walk();
		toolbar->set_status("Click the starting waypoint.");
		return;
	}
	if (!ok || (!walk_to.is_empty() && !cave->is_preview_current())) {
		toolbar->set_status("Rebuild the current cave to check the selected route.");
		return;
	}
	cave::WalkResult result;
	if (walk_to.is_empty()) {
		toolbar->set_status("Click the destination waypoint.");
	} else {
		result = cave::check_walk_route(*cave, walk_from, walk_to);
		toolbar->set_status(result.message);
	}

	if (guide == nullptr) {
		guide = memnew(MeshInstance3D);
		guide->set_name("_CaveWalkRoute");
		guide->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		cave->add_child(guide, false, Node::INTERNAL_MODE_BACK);
		walk_guide_instance = guide->get_instance_id();
	}
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	Ref<ImmediateMesh> mesh;
	mesh.instantiate();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES, material);
	append_path(mesh, result.remaining_points, route_pending);
	append_path(mesh, result.passed_points, route_pass);
	const Dictionary start_point = points[first];
	append_marker(mesh, start_point.get("position", Vector3()), start_color, 0.14f);
	if (last >= 0) {
		const Dictionary target_point = points[last];
		append_marker(mesh, target_point.get("position", Vector3()), result.passed ? route_pass : route_pending, 0.14f);
	}
	if (result.has_stop) {
		append_marker(mesh, result.stop, stop_color, 0.28f);
	}
	mesh->surface_end();
	guide->set_mesh(mesh);
	guide->show();
}

} // namespace godot
