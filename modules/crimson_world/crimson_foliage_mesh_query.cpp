#include "crimson_foliage_mesh_query.h"

#ifdef TOOLS_ENABLED

#include "core/math/triangle_mesh.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/skeleton_3d.h"
#include "scene/main/viewport.h"

namespace {
constexpr real_t BOUNDS_MARGIN = 0.005;
} // namespace

void CrimsonFoliageMeshQuery::clear() {
	spatial_index.clear();
	receivers.clear();
	edited_scene_id = ObjectID();
	refresh_serial = 0;
}

void CrimsonFoliageMeshQuery::refresh(Node *p_edited_scene_root) {
	if (!p_edited_scene_root || !p_edited_scene_root->is_inside_tree()) {
		clear();
		return;
	}
	if (edited_scene_id != p_edited_scene_root->get_instance_id()) {
		clear();
		edited_scene_id = p_edited_scene_root->get_instance_id();
	}
	++refresh_serial;

	LocalVector<Node *> pending;
	pending.push_back(p_edited_scene_root);
	while (!pending.is_empty()) {
		Node *node = pending[pending.size() - 1];
		pending.resize(pending.size() - 1);
		if (node != p_edited_scene_root && (node->is_queued_for_deletion() || Object::cast_to<Viewport>(node))) {
			continue;
		}
		if (Node3D *spatial = Object::cast_to<Node3D>(node)) {
			if (!spatial->is_visible_in_tree()) {
				continue;
			}
			// Keep static pieces inside instanced scenes. Editor previews and runtime
			// helpers are internal or lack a scene owner.
			if (node == p_edited_scene_root || node->get_owner()) {
				if (MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(spatial)) {
					_index_mesh(mesh);
				}
			}
		}
		for (int i = 0; i < node->get_child_count(false); ++i) {
			pending.push_back(node->get_child(i, false));
		}
	}

	for (auto it = receivers.begin(); it != receivers.end();) {
		const auto current = it;
		++it;
		if (current->value.last_seen != refresh_serial) {
			spatial_index.remove(current->value.leaf);
			receivers.remove(current);
		}
	}
}

void CrimsonFoliageMeshQuery::_index_mesh(MeshInstance3D *p_instance) {
	const Ref<Mesh> mesh = p_instance->get_mesh();
	if (mesh.is_null() || p_instance->get_skin_reference().is_valid()) {
		return;
	}
	for (int i = 0; i < p_instance->get_blend_shape_count(); ++i) {
		if (!Math::is_zero_approx(p_instance->get_blend_shape_value(i))) {
			return;
		}
	}
	const Transform3D local_to_world = p_instance->get_global_transform();
	const real_t determinant = local_to_world.basis.determinant();
	if (!local_to_world.is_finite() || !Math::is_finite(determinant) || determinant == 0) {
		return;
	}
	const AABB local_bounds = mesh->get_aabb();
	if (!local_bounds.is_finite() || local_bounds.size.is_zero_approx()) {
		return;
	}

	const ObjectID id = p_instance->get_instance_id();
	Receiver *receiver = receivers.getptr(id);
	if (receiver && receiver->local_to_world == local_to_world && receiver->local_bounds == local_bounds) {
		receiver->mesh = mesh;
		receiver->last_seen = refresh_serial;
		return;
	}
	const Transform3D world_to_local = local_to_world.affine_inverse();
	const AABB world_bounds = local_to_world.xform(local_bounds).grow(BOUNDS_MARGIN);
	if (!world_to_local.is_finite() || !world_bounds.is_finite()) {
		return;
	}
	if (!receiver) {
		receiver = &receivers[id];
		receiver->id = id;
		// HashMap keeps element addresses stable during insertion and rehashing.
		receiver->leaf = spatial_index.insert(world_bounds, receiver);
	} else {
		spatial_index.update(receiver->leaf, world_bounds);
	}
	receiver->mesh = mesh;
	receiver->local_to_world = local_to_world;
	receiver->world_to_local = world_to_local;
	receiver->local_bounds = local_bounds;
	receiver->last_seen = refresh_serial;
}

bool CrimsonFoliageMeshQuery::_intersect_receiver(const Receiver &p_receiver, const Vector3 &p_from, const Vector3 &p_direction, real_t p_max_distance, Hit &r_hit) {
	const MeshInstance3D *instance = ObjectDB::get_instance<MeshInstance3D>(p_receiver.id);
	if (!instance || !instance->is_visible_in_tree() || instance->is_queued_for_deletion() || instance->get_mesh() != p_receiver.mesh) {
		return false;
	}
	const Vector3 local_from = p_receiver.world_to_local.xform(p_from);
	const Vector3 local_to = p_receiver.world_to_local.xform(p_from + p_direction * p_max_distance);
	if (!local_from.is_finite() || !local_to.is_finite() || !p_receiver.local_bounds.grow(BOUNDS_MARGIN).intersects_segment(local_from, local_to)) {
		return false;
	}
	// Mesh owns its TriangleMesh cache, so repeated scene instances share one
	// triangle BVH and geometry edits invalidate it through the regular mesh API.
	const Ref<TriangleMesh> triangles = p_receiver.mesh->generate_triangle_mesh();
	const Vector3 local_direction = p_receiver.world_to_local.basis.xform(p_direction).normalized();
	Vector3 local_hit;
	Vector3 local_normal;
	if (triangles.is_null() || local_direction.is_zero_approx() || !triangles->intersect_ray(local_from, local_direction, local_hit, local_normal)) {
		return false;
	}
	const Vector3 position = p_receiver.local_to_world.xform(local_hit);
	const Vector3 normal = p_receiver.world_to_local.basis.transposed().xform(local_normal).normalized();
	const real_t distance = p_direction.dot(position - p_from);
	if (!position.is_finite() || !normal.is_finite() || normal.is_zero_approx() || distance < 0 || distance > p_max_distance) {
		return false;
	}
	r_hit = { p_receiver.id, position, normal, distance };
	return true;
}

bool CrimsonFoliageMeshQuery::raycast(const Vector3 &p_from, const Vector3 &p_direction, real_t p_max_distance, Hit &r_hit, ObjectID p_receiver) const {
	if (!p_from.is_finite() || !p_direction.is_finite() || !Math::is_finite(p_max_distance) || p_max_distance <= 0) {
		return false;
	}
	const Vector3 direction = p_direction.normalized();
	if (direction.is_zero_approx()) {
		return false;
	}
	if (p_receiver.is_valid()) {
		const Receiver *receiver = receivers.getptr(p_receiver);
		return receiver && _intersect_receiver(*receiver, p_from, direction, p_max_distance, r_hit);
	}

	bool found = false;
	real_t nearest_distance = p_max_distance;
	auto find_nearest = [&](void *p_data) {
		Hit hit;
		if (_intersect_receiver(*static_cast<const Receiver *>(p_data), p_from, direction, nearest_distance, hit)) {
			found = true;
			nearest_distance = hit.distance;
			r_hit = hit;
		}
		return found && nearest_distance <= 0;
	};
	spatial_index.ray_query(p_from, p_from + direction * p_max_distance, find_nearest);
	return found;
}

#endif // TOOLS_ENABLED
