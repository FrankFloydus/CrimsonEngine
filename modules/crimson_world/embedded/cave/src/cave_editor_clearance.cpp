#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_node.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

#include <algorithm>

namespace godot {
namespace {
const Vector3 UP(0, 1, 0);
const Color HEIGHT_COLOR(0.55, 0.92, 1.0);
const Color WIDTH_COLOR(1.0, 0.81, 0.48);
constexpr float PROBE_LIMIT = 28.0f;

bool usable_hit(const Dictionary &hit) {
	return !hit.is_empty() && double(hit.get("distance", PROBE_LIMIT)) < PROBE_LIMIT;
}

void dimension(ImmediateMesh *mesh, const Vector3 &from, const Vector3 &to,
		const Vector3 &tick, const Color &color) {
	mesh->surface_set_color(color);
	mesh->surface_add_vertex(from);
	mesh->surface_add_vertex(to);
	mesh->surface_add_vertex(from - tick);
	mesh->surface_add_vertex(from + tick);
	mesh->surface_add_vertex(to - tick);
	mesh->surface_add_vertex(to + tick);
}

String meters(Cave *cave, const Vector3 &from, const Vector3 &to) {
	const Vector3 delta = cave->get_global_transform().basis.xform(to - from);
	return String::num(delta.length(), 2) + String(" m");
}
} // namespace

void CaveEditor::_clear_clearance() {
	if (auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(clearance_instance))) {
		guide->queue_free();
	}
	clearance_instance = 0;
}

void CaveEditor::_update_clearance(Camera3D *camera, const Vector2 &screen) {
	Cave *cave = _cave();
	if (!cave || !toolbar) {
		return;
	}
	auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(clearance_instance));
	const auto no_floor = [&] {
		if (guide) {
			guide->hide();
		}
		toolbar->set_status("Hover over the cave floor to measure clearance.");
	};
	const Ray ray = _local_ray(cave, camera, screen);
	Dictionary ground = cave->pick_surface(ray.origin, ray.direction);
	if (ground.is_empty()) {
		no_floor();
		return;
	}
	Vector3 normal = ground["normal"];
	if (normal.y < 0.35) {
		const Vector3 start = Vector3(ground["position"]) + normal * 0.18;
		ground = cave->find_support(start, -UP);
		if (!usable_hit(ground) || Vector3(ground["normal"]).y < 0.35) {
			no_floor();
			return;
		}
	}
	const Vector3 floor = ground["position"];
	const Dictionary roof = cave->find_support(floor + UP * 0.06, UP);
	const bool has_roof = usable_hit(roof);
	const Vector3 top = has_roof ? Vector3(roof["position"]) : floor;
	const real_t cross_height = has_roof ? std::min<real_t>(1.1f, (top.y - floor.y) * 0.55f) : 1.1f;
	const Vector3 cross_center = floor + UP * std::max<real_t>(0.06f, cross_height);
	Vector3 right = cave->get_global_transform().basis.inverse().xform(
			camera->get_global_transform().basis.get_column(0));
	right.y = 0;
	if (right.length_squared() < 0.001) {
		right = Vector3(1, 0, 0);
	}
	right.normalize();
	const Dictionary left_wall = cave->find_support(cross_center, -right);
	const Dictionary right_wall = cave->find_support(cross_center, right);
	const bool has_left = usable_hit(left_wall);
	const bool has_right = usable_hit(right_wall);
	const Vector3 left = has_left ? Vector3(left_wall["position"]) : cross_center;
	const Vector3 right_edge = has_right ? Vector3(right_wall["position"]) : cross_center;
	const String height = has_roof ? meters(cave, floor, top) : String("open");
	const String width = has_left && has_right ? meters(cave, left, right_edge) : String("open");
	toolbar->set_status(String("H ") + height + String("  |  W ") + width);
	if (!has_roof && !has_left && !has_right) {
		if (guide) {
			guide->hide();
		}
		return;
	}
	if (!guide) {
		guide = memnew(MeshInstance3D);
		guide->set_name("_CaveClearanceProbe");
		guide->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		guide->set_material_override(material);
		Ref<ImmediateMesh> lines;
		lines.instantiate();
		guide->set_mesh(lines);
		cave->add_child(guide, false, Node::INTERNAL_MODE_BACK);
		clearance_instance = guide->get_instance_id();
	}
	const Ref<ImmediateMesh> lines = guide->get_mesh();
	lines->clear_surfaces();
	lines->surface_begin(Mesh::PRIMITIVE_LINES);
	if (has_roof) {
		dimension(lines.ptr(), floor + UP * 0.025, top - UP * 0.025, right * 0.12, HEIGHT_COLOR);
	}
	if (has_left || has_right) {
		dimension(lines.ptr(), left + right * (has_left ? 0.025 : 0),
				right_edge - right * (has_right ? 0.025 : 0), UP * 0.10, WIDTH_COLOR);
	}
	lines->surface_end();
	guide->show();
}

} // namespace godot
