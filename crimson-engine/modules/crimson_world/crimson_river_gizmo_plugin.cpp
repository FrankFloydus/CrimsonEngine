#include "crimson_river_gizmo_plugin.h"

#ifdef TOOLS_ENABLED

#include "core/math/triangle_mesh.h"
#include "crimson_river.h"
#include "scene/3d/mesh_instance_3d.h"

namespace {

constexpr int MAX_PICK_STEPS_PER_SEGMENT = 64;
constexpr int MAX_AUTHORED_PICK_FACES = 12000;

struct CourseRow {
	Vector3 center;
	real_t width = 0.0;
};

int course_pick_steps(const CrimsonRiver::CourseSegment &p_segment) {
	if (p_segment.steps <= 1 || p_segment.waterfall) {
		return 1;
	}
	const Vector2 chord(p_segment.to.x - p_segment.from.x, p_segment.to.z - p_segment.from.z);
	const Vector2 first_control = p_segment.start_handle;
	const Vector2 last_control = chord - p_segment.end_handle;
	const real_t second_difference = MAX((last_control - first_control * 2.0).length(),
			(chord - last_control * 2.0 + first_control).length());
	// A cubic curve's deviation from each linear interval is bounded by its
	// maximum second derivative divided by eight times the interval count squared.
	const real_t tolerance = MAX(real_t(0.06), MIN(p_segment.from_width, p_segment.to_width) * real_t(0.10));
	const int steps = int(Math::ceil(Math::sqrt(real_t(0.75) * second_difference / tolerance)));
	return CLAMP(steps, 1, MIN(p_segment.steps, MAX_PICK_STEPS_PER_SEGMENT));
}

void append_course_faces(const CrimsonRiver &p_river, Vector<Vector3> &r_faces) {
	const int point_count = p_river.get_points().size();
	Vector<CourseRow> rows;
	for (int i = 0; i + 1 < point_count; i++) {
		const CrimsonRiver::CourseSegment segment = p_river.get_course_segment(i);
		if (segment.steps == 0 && !segment.waterfall) {
			continue;
		}
		if (rows.is_empty()) {
			rows.push_back({ segment.from, segment.from_width });
		}
		const int steps = course_pick_steps(segment);
		for (int j = 1; j <= steps; j++) {
			const real_t progress = real_t(j) / steps;
			rows.push_back({ segment.position_at(progress), segment.width_at(progress) });
		}
	}

	Vector3 previous_left;
	Vector3 previous_right;
	for (int i = 0; i < rows.size(); i++) {
		const CourseRow &row = rows[i];
		const Vector3 before = rows[MAX(i - 1, 0)].center;
		const Vector3 after = rows[MIN(i + 1, rows.size() - 1)].center;
		Vector2 direction(after.x - before.x, after.z - before.z);
		if (direction.is_zero_approx()) {
			direction = Vector2(after.x - row.center.x, after.z - row.center.z);
		}
		if (direction.is_zero_approx()) {
			direction = Vector2(0.0, 1.0);
		}
		direction.normalize();
		const Vector3 half_width = Vector3(direction.y, 0.0, -direction.x) * (row.width * 0.5);
		const Vector3 left = row.center - half_width;
		const Vector3 right = row.center + half_width;
		if (i > 0) {
			r_faces.push_back(previous_left);
			r_faces.push_back(previous_right);
			r_faces.push_back(left);
			r_faces.push_back(previous_right);
			r_faces.push_back(right);
			r_faces.push_back(left);
		}
		previous_left = left;
		previous_right = right;
	}
}

bool fits_authored_face_budget(const Mesh &p_mesh, int p_remaining_faces) {
	int64_t triangles = 0;
	for (int i = 0; i < p_mesh.get_surface_count(); i++) {
		const Mesh::PrimitiveType primitive = p_mesh.surface_get_primitive_type(i);
		if (primitive != Mesh::PRIMITIVE_TRIANGLES && primitive != Mesh::PRIMITIVE_TRIANGLE_STRIP) {
			continue;
		}
		const int element_count = (p_mesh.surface_get_format(i) & Mesh::ARRAY_FORMAT_INDEX)
				? p_mesh.surface_get_array_index_len(i)
				: p_mesh.surface_get_array_len(i);
		triangles += primitive == Mesh::PRIMITIVE_TRIANGLES ? element_count / 3 : MAX(0, element_count - 2);
		if (triangles > p_remaining_faces) {
			return false;
		}
	}
	return true;
}

void append_authored_faces(const Node3D &p_node, const Transform3D &p_world_to_river, Vector<Vector3> &r_faces) {
	if (!p_node.is_visible_in_tree() || r_faces.size() >= MAX_AUTHORED_PICK_FACES * 3) {
		return;
	}
	if (p_node.is_in_group(SNAME("crimson_river_surface"))) {
		const MeshInstance3D *surface = Object::cast_to<MeshInstance3D>(&p_node);
		if (surface) {
			const Ref<Mesh> mesh = surface->get_mesh();
			const int remaining_faces = MAX_AUTHORED_PICK_FACES - r_faces.size() / 3;
			if (mesh.is_valid() && fits_authored_face_budget(*mesh.ptr(), remaining_faces)) {
				const Transform3D surface_to_river = p_world_to_river * surface->get_global_transform();
				for (const Face3 &face : mesh->get_faces()) {
					r_faces.push_back(surface_to_river.xform(face.vertex[0]));
					r_faces.push_back(surface_to_river.xform(face.vertex[1]));
					r_faces.push_back(surface_to_river.xform(face.vertex[2]));
				}
			}
		}
	}
	for (int i = 0; i < p_node.get_child_count(); i++) {
		const Node3D *child = Object::cast_to<Node3D>(p_node.get_child(i));
		if (child) {
			append_authored_faces(*child, p_world_to_river, r_faces);
		}
	}
}

} // namespace

bool CrimsonRiverGizmoPlugin::has_gizmo(Node3D *p_node) {
	return Object::cast_to<CrimsonRiver>(p_node) != nullptr;
}

String CrimsonRiverGizmoPlugin::get_gizmo_name() const {
	return "Crimson River";
}

bool CrimsonRiverGizmoPlugin::can_be_hidden() const {
	return false;
}

void CrimsonRiverGizmoPlugin::redraw(EditorNode3DGizmo *p_gizmo) {
	p_gizmo->clear();
	const CrimsonRiver *river = Object::cast_to<CrimsonRiver>(p_gizmo->get_node_3d());
	ERR_FAIL_NULL(river);

	Vector<Vector3> faces;
	const NodePath authored_path = river->get_authored_water();
	if (!authored_path.is_empty()) {
		const Node3D *authored = Object::cast_to<Node3D>(river->get_node_or_null(authored_path));
		if (authored && authored != river) {
			const Transform3D river_transform = river->get_global_transform();
			if (!Math::is_zero_approx(river_transform.basis.determinant())) {
				append_authored_faces(*authored, river_transform.affine_inverse(), faces);
			}
		}
	}
	if (faces.is_empty()) {
		append_course_faces(*river, faces);
	}
	if (faces.is_empty()) {
		return;
	}

	Ref<TriangleMesh> collision;
	collision.instantiate();
	collision->create(faces);
	if (collision->is_valid()) {
		p_gizmo->add_collision_triangles(collision);
	}
}

#endif // TOOLS_ENABLED
