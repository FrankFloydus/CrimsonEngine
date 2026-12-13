#pragma once

#ifdef TOOLS_ENABLED

#include "core/math/dynamic_bvh.h"
#include "core/math/transform_3d.h"
#include "core/object/object_id.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"

class Mesh;
class MeshInstance3D;
class Node;

class CrimsonFoliageMeshQuery {
public:
	struct Hit {
		ObjectID receiver;
		Vector3 position;
		Vector3 normal;
		real_t distance = 0;
	};

	void refresh(Node *p_edited_scene_root);
	void clear();
	bool raycast(const Vector3 &p_from, const Vector3 &p_direction, real_t p_max_distance, Hit &r_hit, ObjectID p_receiver = ObjectID()) const;

private:
	struct Receiver {
		ObjectID id;
		Ref<Mesh> mesh;
		Transform3D local_to_world;
		Transform3D world_to_local;
		AABB local_bounds;
		DynamicBVH::ID leaf;
		uint64_t last_seen = 0;
	};

	HashMap<ObjectID, Receiver> receivers;
	mutable DynamicBVH spatial_index;
	ObjectID edited_scene_id;
	uint64_t refresh_serial = 0;

	void _index_mesh(MeshInstance3D *p_instance);
	static bool _intersect_receiver(const Receiver &p_receiver, const Vector3 &p_from, const Vector3 &p_direction, real_t p_max_distance, Hit &r_hit);
};

#endif // TOOLS_ENABLED
