#include "cave_editor.h"

#include "cave_fit.h"
#include "cave_graph.h"
#include "cave_node.h"
#include "cave_sculpt.h"
#include "cave_section.h"
#include "cave_shelf.h"

#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/marker3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/core/object.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace godot {
namespace {

// XY geometry is expressed in viewport pixels. Z gives the badge a shallow front bevel.
constexpr real_t half_width = 7.0;
constexpr real_t half_height = 9.0;
const char *marker_shader = R"(
shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, fog_disabled;
varying vec3 tint;

void vertex() {
	vec4 center = MODELVIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0);
	float clip_w = (PROJECTION_MATRIX * center).w;
	vec2 units_per_pixel = 2.0 * clip_w / (VIEWPORT_SIZE * vec2(PROJECTION_MATRIX[0][0], PROJECTION_MATRIX[1][1]));
	vec2 face = VERTEX.xy * units_per_pixel * mix(1.0, 1.14, INSTANCE_CUSTOM.a);
	POSITION = PROJECTION_MATRIX * (center + vec4(face, VERTEX.z * units_per_pixel.y, 0.0));
	tint = INSTANCE_CUSTOM.rgb * UV.x;
}

void fragment() {
	ALBEDO = tint;
}
)";

struct Marker {
	uint64_t id = 0;
	String passage;
	Vector3 position;
	Color color;
	bool selected = false;
};

struct Bounds {
	Transform3D frame;
	Vector3 half_extent;
};

struct SurfaceLine {
	Vector3 origin;
	Vector3 direction;
	Dictionary hit;
};

SurfaceLine surface_line(Cave &cave, Camera3D &camera, const Vector2 &screen) {
	const Transform3D inverse = cave.get_global_transform().affine_inverse();
	const Vector3 origin = inverse.xform(camera.project_ray_origin(screen));
	const Vector3 direction = inverse.basis.xform(camera.project_ray_normal(screen)).normalized();
	return { origin, direction, cave.pick_surface(origin, direction) };
}

real_t units_per_pixel(const Camera3D &camera, const Vector3 &world) {
	const Vector3 up = camera.get_camera_transform().basis.get_column(1);
	const real_t pixels = camera.unproject_position(world).distance_to(camera.unproject_position(world + up));
	return pixels > 0.0001 ? 1.0 / pixels : 0.04;
}

Vector3 visible_anchor(Cave &cave, Camera3D &camera, const Bounds &bounds) {
	const Vector3 anchor = bounds.frame.origin;
	const Vector3 world = cave.to_global(anchor);
	if (camera.is_position_behind(world) || bounds.half_extent.is_zero_approx()) {
		return anchor;
	}
	const SurfaceLine ray = surface_line(cave, camera, camera.unproject_position(world));
	if (ray.hit.is_empty()) {
		return anchor;
	}
	const Vector3 rock = ray.hit["position"];
	const real_t margin = std::clamp(units_per_pixel(camera, cave.to_global(rock)) * 5.0, 0.04, 0.34);
	const Vector3 world_rock = cave.to_global(rock);
	const Vector3 facing = cave.get_global_transform().basis.xform(ray.direction).normalized();
	if ((world - world_rock).dot(facing) < -margin || Math::is_zero_approx(bounds.frame.basis.determinant())) {
		return anchor;
	}
	// Only bring a marker forward if the hit lies within the edit's neighborhood.
	// A different tunnel closer to the camera must continue to hide the edit.
	const Vector3 relative = bounds.frame.affine_inverse().xform(rock).abs();
	if (relative.x > bounds.half_extent.x || relative.y > bounds.half_extent.y || relative.z > bounds.half_extent.z) {
		return anchor;
	}
	return cave.to_local(world_rock - facing * margin);
}

Color marker_color(const Color &color, bool selected) {
	return (selected ? color.lerp(Color(0.98, 0.94, 0.83), 0.55) : color).srgb_to_linear();
}

Ref<ImmediateMesh> make_marker_mesh() {
	Ref<ImmediateMesh> mesh;
	mesh.instantiate();
	mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
	const Vector3 corners[] = { Vector3(0, half_height, 0), Vector3(half_width, 0, 0),
		Vector3(0, -half_height, 0), Vector3(-half_width, 0, 0) };
	const real_t face_light[] = { 0.94, 0.77, 0.61, 0.84 };
	const auto triangle = [&](const Vector3 &a, const Vector3 &b, const Vector3 &c, real_t light) {
		mesh->surface_set_uv(Vector2(light, 0.0));
		mesh->surface_add_vertex(a);
		mesh->surface_add_vertex(b);
		mesh->surface_add_vertex(c);
	};
	const Vector3 tip(0, 0, 1.8);
	for (int index = 0; index < 4; ++index) {
		const Vector3 outer = corners[index];
		const Vector3 next = corners[(index + 1) % 4];
		const Vector3 inner = outer * 0.76 + Vector3(0, 0, 0.9);
		const Vector3 inner_next = next * 0.76 + Vector3(0, 0, 0.9);
		triangle(outer, next, inner_next, 0.28);
		triangle(outer, inner_next, inner, 0.28);
		triangle(inner, inner_next, tip, face_light[index]);
	}
	mesh->surface_end();
	return mesh;
}

struct PathMiddle {
	Vector3 point;
	int64_t index = 0;
	real_t fraction = 0.0;
};

PathMiddle path_middle(const PackedVector3Array &points) {
	real_t length = 0.0;
	for (int64_t index = 1; index < points.size(); ++index) {
		length += points[index - 1].distance_to(points[index]);
	}
	real_t remaining = length * 0.5;
	for (int64_t index = 1; index < points.size(); ++index) {
		const real_t segment = points[index - 1].distance_to(points[index]);
		if (segment > CMP_EPSILON && remaining <= segment) {
			const real_t fraction = remaining / segment;
			return { points[index - 1].lerp(points[index], fraction), index - 1, fraction };
		}
		remaining -= segment;
	}
	return { points.is_empty() ? Vector3() : Vector3(points[0]) };
}

bool node_marker(Node &node, const Transform3D &cave_from_world, Bounds &bounds, Color &tint) {
	if (auto *sculpt = Object::cast_to<CaveSculpt>(&node)) {
		bounds.frame = cave_from_world * sculpt->get_global_transform();
		const Vector3 size = sculpt->get_size();
		bounds.half_extent = size * 0.5 + Vector3(0.22, 0.22, 0.22);
		switch (sculpt->get_shape()) {
			case CaveSculpt::PILLAR: tint = Color(0.67, 0.65, 0.79); break;
			case CaveSculpt::BOULDER:
				tint = Color(0.73, 0.67, 0.53);
				if (!sculpt->affects_cave()) {
					const Ref<ArrayMesh> mesh = sculpt->get_boulder_mesh();
					const real_t top = mesh.is_valid() ? mesh->get_aabb().get_end().y : size.y * 0.5;
					bounds.frame.origin = bounds.frame.xform(Vector3(0, top + 0.12, 0));
				}
				break;
			case CaveSculpt::DOORWAY: tint = Color(0.72, 0.60, 0.70); break;
			default:
				tint = sculpt->get_operation() == CaveSculpt::CARVE ? Color(0.55, 0.68, 0.77) : Color(0.57, 0.72, 0.62);
				break;
		}
		return true;
	}
	if (auto *section = Object::cast_to<CaveSection>(&node)) {
		bounds.frame = cave_from_world * section->get_global_transform();
		bounds.frame.origin = bounds.frame.xform(Vector3(0, 0.9 + section->get_floor_offset(), 0));
		bounds.half_extent = Vector3(1.0, 1.1, std::max(0.4, section->get_length() * 0.5));
		tint = Color(0.61, 0.62, 0.78);
		return true;
	}
	if (auto *shelf = Object::cast_to<CaveShelf>(&node)) {
		bounds.frame = cave_from_world * shelf->get_global_transform();
		const PackedVector3Array points = shelf->get_stroke_points();
		const PackedVector3Array normals = shelf->get_stroke_normals();
		const PathMiddle middle = path_middle(points);
		Vector3 normal;
		if (middle.index < normals.size()) {
			normal = normals[middle.index];
			if (middle.index + 1 < normals.size()) {
				normal = normal.lerp(normals[middle.index + 1], middle.fraction);
			}
		}
		bounds.frame.origin = bounds.frame.xform(middle.point + normal.normalized() * (shelf->get_protrusion() + 0.12)
				+ Vector3(0, shelf->get_height_offset() + 0.10, 0));
		bounds.half_extent = Vector3(0.72, 0.63, 0.72);
		tint = Color(0.75, 0.62, 0.52);
		return true;
	}
	if (auto *fit = Object::cast_to<CaveFit>(&node)) {
		bounds.frame = cave_from_world * fit->get_global_transform();
		bounds.half_extent = fit->get_clearance_size() * 0.5 + Vector3(0.22, 0.22, 0.22);
		tint = Color(0.52, 0.71, 0.70);
		return true;
	}
	return false;
}

void collect_nodes(Cave &cave, Node &parent, Camera3D &camera, const Transform3D &cave_from_world, Node *selected,
		std::vector<Marker> &out) {
	for (int index = 0; index < parent.get_child_count(); ++index) {
		Node *child = parent.get_child(index);
		if (child == cave.get_generated() || child->is_queued_for_deletion() || Object::cast_to<Cave>(child)) {
			continue;
		}
		Bounds bounds;
		Color tint;
		if (node_marker(*child, cave_from_world, bounds, tint) && bounds.frame.is_finite()) {
			const bool active = selected == child;
			out.push_back({ child->get_instance_id(), String(), visible_anchor(cave, camera, bounds), marker_color(tint, active), active });
		}
		collect_nodes(cave, *child, camera, cave_from_world, selected, out);
	}
}

const Marker *marker_at(const std::vector<Marker> &markers, Cave &cave, Camera3D &camera, const Vector2 &screen) {
	const Marker *best = nullptr;
	real_t best_distance = 0.0;
	real_t best_depth = 0.0;
	bool best_on_face = false;
	SurfaceLine ray;
	bool checked_ray = false;
	for (const Marker &marker : markers) {
		const Vector3 world = cave.to_global(marker.position);
		if (camera.is_position_behind(world)) {
			continue;
		}
		const Vector2 delta = (camera.unproject_position(world) - screen).abs();
		const real_t scale = marker.selected ? 1.14 : 1.0;
		const real_t diamond = delta.x / (half_width * scale + 3.0) + delta.y / (half_height * scale + 3.0);
		if (diamond > 1.0) {
			continue;
		}
		if (!checked_ray) {
			ray = surface_line(cave, camera, screen);
			checked_ray = true;
		}
		const real_t depth = (marker.position - ray.origin).dot(ray.direction);
		if (!ray.hit.is_empty()) {
			const Vector3 world_hit = cave.to_global(ray.hit["position"]);
			const real_t allowance = units_per_pixel(camera, world) * 2.0;
			if ((world - world_hit).dot(camera.project_ray_normal(screen)) > allowance) {
				continue;
			}
		}
		const bool on_face = delta.x / (half_width * scale) + delta.y / (half_height * scale) <= 1.0;
		const real_t distance = delta.length_squared();
		const bool coincident = Math::is_equal_approx(depth, best_depth) && Math::is_equal_approx(distance, best_distance);
		const bool closer = on_face ? depth < best_depth : distance < best_distance;
		if (best == nullptr || (on_face && !best_on_face) ||
				(on_face == best_on_face && (coincident ? best->selected && !marker.selected : closer))) {
			best = &marker;
			best_distance = distance;
			best_depth = depth;
			best_on_face = on_face;
		}
	}
	return best;
}

} // namespace

struct CaveEditorMarkerState {
	uint64_t cave_id = 0;
	uint64_t display = 0;
	std::vector<Marker> markers;
	std::vector<Marker> next;
};

void CaveEditor::_clear_entity_markers() {
	if (entity_markers) {
		if (auto *display = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(entity_markers->display))) {
			display->hide();
			display->queue_free();
		}
		entity_markers.reset();
	}
}

void CaveEditor::_update_entity_markers(Camera3D *camera) {
	Cave *cave = _cave();
	if (cave == nullptr || !cave->is_inside_tree() || camera == nullptr) {
		_clear_entity_markers();
		return;
	}
	if (!entity_markers || entity_markers->cave_id != cave->get_instance_id()) {
		_clear_entity_markers();
		entity_markers = std::make_shared<CaveEditorMarkerState>();
		entity_markers->cave_id = cave->get_instance_id();
	}
	auto &state = *entity_markers;
	state.next.clear();
	const Transform3D cave_from_world = cave->get_global_transform().affine_inverse();
	collect_nodes(*cave, *cave, *camera, cave_from_world, _target(), state.next);
	if (const Ref<CaveGraph> graph = cave->get_graph(); graph.is_valid()) {
		const auto passages = graph->get_passages();
		const auto points = graph->get_points();
		for (int index = 0; index < passages.size(); ++index) {
			const Dictionary passage = passages[index];
			if (int(passage.get("mode", cave::TUNNEL)) != cave::SCENE) {
				continue;
			}
			const String id = passage.get("id", String());
			const Ref<PackedScene> scene = passage.get("module_scene", Variant());
			if (id.is_empty() || scene.is_null()) {
				continue;
			}
			PackedVector3Array line;
			if (Node3D *generated = cave->get_generated(); generated && cave->is_preview_current()) {
				const String module_path = id.validate_node_name() + String("Module/WalkRoute");
				if (Node *route = generated->get_node_or_null(NodePath(module_path))) {
					for (int station = 0; station < route->get_child_count(); ++station) {
						if (auto *point = Object::cast_to<Marker3D>(route->get_child(station))) {
							line.append(cave_from_world.xform(point->get_global_position()));
						}
					}
				}
			}
			if (line.size() < 2) {
				line.clear();
				const PackedStringArray sockets = passage.get("points", PackedStringArray());
				for (int64_t socket = 0; socket < sockets.size(); ++socket) {
					const int point = _find(points, sockets[socket]);
					if (point >= 0) {
						line.append(Dictionary(points[point]).get("position", Vector3()));
					}
				}
			}
			Vector3 center = path_middle(line).point;
			if (line.is_empty()) {
				const Variant placement = passage.get("module_transform", Variant());
				if (placement.get_type() != Variant::TRANSFORM3D) {
					continue;
				}
				center = Transform3D(placement).origin;
			}
			const bool active = selected_passage == id && _route_context();
			state.next.push_back({ 0, id, center + Vector3(0, 1.04, 0), marker_color(Color(0.75, 0.61, 0.52), active), active });
		}
	}
	auto *display = Object::cast_to<MultiMeshInstance3D>(ObjectDB::get_instance(state.display));
	if (state.next.empty()) {
		if (display != nullptr) {
			display->hide();
		}
		state.markers.clear();
		return;
	}
	if (display == nullptr) {
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(marker_shader);
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(shader);
		Ref<MultiMesh> mesh;
		mesh.instantiate();
		mesh->set_transform_format(MultiMesh::TRANSFORM_3D);
		mesh->set_use_custom_data(true);
		mesh->set_mesh(make_marker_mesh());
		display = memnew(MultiMeshInstance3D);
		display->set_name("_CaveEntityMarkers");
		display->set_multimesh(mesh);
		display->set_material_override(material);
		display->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		cave->add_child(display, false, Node::INTERNAL_MODE_BACK);
		state.display = display->get_instance_id();
	}
	const Ref<MultiMesh> mesh = display->get_multimesh();
	const int count = static_cast<int>(state.next.size());
	const bool resized = mesh->get_instance_count() != count;
	if (resized) {
		mesh->set_instance_count(count);
	}
	for (int index = 0; index < count; ++index) {
		const Marker &marker = state.next[index];
		const bool cached = !resized && index < static_cast<int>(state.markers.size());
		if (!cached || !state.markers[index].position.is_equal_approx(marker.position)) {
			mesh->set_instance_transform(index, Transform3D(Basis(), marker.position));
		}
		if (!cached || state.markers[index].color != marker.color || state.markers[index].selected != marker.selected) {
			const Color color = marker.color;
			mesh->set_instance_custom_data(index, Color(color.r, color.g, color.b, marker.selected ? 1.0 : 0.0));
		}
	}
	display->show();
	state.markers.swap(state.next);
}

Node *CaveEditor::_pick_entity_marker(Camera3D *camera, const Vector2 &screen) const {
	Cave *cave = _cave();
	if (!entity_markers || cave == nullptr || camera == nullptr) {
		return nullptr;
	}
	const Marker *marker = marker_at(entity_markers->markers, *cave, *camera, screen);
	return marker != nullptr && marker->id != 0 ? Object::cast_to<Node>(ObjectDB::get_instance(marker->id)) : nullptr;
}

String CaveEditor::_pick_module_marker(Camera3D *camera, const Vector2 &screen) const {
	Cave *cave = _cave();
	if (!entity_markers || cave == nullptr || camera == nullptr) {
		return String();
	}
	const Marker *marker = marker_at(entity_markers->markers, *cave, *camera, screen);
	return marker != nullptr ? marker->passage : String();
}

} // namespace godot
