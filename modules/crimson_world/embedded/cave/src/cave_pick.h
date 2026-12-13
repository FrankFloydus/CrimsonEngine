#pragma once

#include "cave_data.h"

#include <godot_cpp/variant/plane.hpp>

#include <array>

namespace cave {

struct Hit {
	Vector3 position;
	Vector3 normal;
	float distance = 0.0f;
	bool valid = false;
};

// The editor subtracts the common interior of these local-space planes.
struct LocalClip {
	std::array<godot::Plane, 7> planes;

	bool contains(const Vector3 &position) const {
		for (const godot::Plane &plane : planes) {
			if (plane.distance_to(position) > 0.0f) {
				return false;
			}
		}
		return true;
	}
};

class CaveRayMesh {
public:
	bool build(const Surface &surface, const std::atomic_bool *cancel = nullptr);
	Hit pick(const Vector3 &origin, const Vector3 &direction, bool cutaway, bool front_only, const LocalClip *clip = nullptr) const;

private:
	struct Triangle {
		std::array<uint32_t, 3> vertices;
		bool cutaway;
	};
	struct Node {
		Vector3 lower;
		Vector3 upper;
		uint32_t first;
		uint32_t second;
		bool leaf;
		bool cutaway;
	};

	std::vector<Vector3> vertices;
	std::vector<Triangle> triangles;
	std::vector<Node> nodes;
};

} // namespace cave
