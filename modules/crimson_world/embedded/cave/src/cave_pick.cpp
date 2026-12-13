#include "cave_pick.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cave {
namespace {

constexpr uint32_t LEAF_TRIANGLES = 8;
constexpr float MIN_FACING = 0.0001f;
constexpr double EDGE_TOLERANCE = 0.000001;

struct Ray {
	Vector3 origin;
	Vector3 direction;
	std::array<double, 3> inverse;
};

double enter_box(const Ray &ray, const Vector3 &lower, const Vector3 &upper, double limit) {
	double near = 0.0;
	double far = limit;
	for (int axis = 0; axis < 3; ++axis) {
		const double start = ray.origin[axis];
		if (ray.direction[axis] == 0.0f) {
			if (start < lower[axis] || start > upper[axis]) {
				return -1.0;
			}
			continue;
		}
		const double a = (double(lower[axis]) - start) * ray.inverse[axis];
		const double b = (double(upper[axis]) - start) * ray.inverse[axis];
		near = std::max(near, std::min(a, b));
		far = std::min(far, std::max(a, b));
		if (near > far) {
			return -1.0;
		}
	}
	return near;
}

double triangle_hit(const Ray &ray, const Vector3 &a, const Vector3 &b, const Vector3 &c,
		bool front_only, Vector3 &normal) {
	const Vector3 ab = b - a;
	const Vector3 ac = c - a;
	const Vector3 inward = ac.cross(ab);
	const double normal_length = inward.length();
	const Vector3 p = ray.direction.cross(ac);
	const double determinant = ab.dot(p);
	const double minimum = MIN_FACING * normal_length;
	if (normal_length == 0.0 || (front_only ? determinant >= -minimum : std::abs(determinant) <= minimum)) {
		return -1.0;
	}
	const double inverse = 1.0 / determinant;
	const Vector3 offset = ray.origin - a;
	const double u = offset.dot(p) * inverse;
	if (u < -EDGE_TOLERANCE || u > 1.0 + EDGE_TOLERANCE) {
		return -1.0;
	}
	const Vector3 q = offset.cross(ab);
	const double v = ray.direction.dot(q) * inverse;
	if (v < -EDGE_TOLERANCE || u + v > 1.0 + EDGE_TOLERANCE) {
		return -1.0;
	}
	const double distance = ac.dot(q) * inverse;
	normal = inward / static_cast<godot::real_t>(normal_length);
	return distance;
}

} // namespace

bool CaveRayMesh::build(const Surface &surface, const std::atomic_bool *cancel) {
	const auto cancelled = [cancel]() { return cancel && cancel->load(std::memory_order_relaxed); };
	const size_t count = surface.indices.size() / 3;
	if (cancelled() || count == 0 || surface.indices.size() % 3 != 0 || surface.cutaway.size() % 3 != 0 ||
			count > (std::numeric_limits<uint32_t>::max)() / 2) {
		return false;
	}

	struct Primitive {
		Triangle triangle;
		Vector3 lower;
		Vector3 upper;
		Vector3 center;
	};
	std::vector<Primitive> primitives;
	primitives.reserve(count);
	size_t open_face = 0;
	for (size_t index = 0; index < surface.indices.size(); index += 3) {
		if ((index & 4095) == 0 && cancelled()) {
			return false;
		}
		const auto a = static_cast<uint32_t>(surface.indices[index]);
		const auto b = static_cast<uint32_t>(surface.indices[index + 1]);
		const auto c = static_cast<uint32_t>(surface.indices[index + 2]);
		if (a >= surface.vertices.size() || b >= surface.vertices.size() || c >= surface.vertices.size()) {
			return false;
		}
		const auto &va = surface.vertices[a];
		const auto &vb = surface.vertices[b];
		const auto &vc = surface.vertices[c];
		const bool visible = open_face < surface.cutaway.size() &&
				surface.indices[index] == surface.cutaway[open_face] &&
				surface.indices[index + 1] == surface.cutaway[open_face + 1] &&
				surface.indices[index + 2] == surface.cutaway[open_face + 2];
		if (visible) {
			open_face += 3;
		}
		primitives.push_back({{{a, b, c}, visible}, va.min(vb).min(vc), va.max(vb).max(vc), (va + vb + vc) / 3.0f});
	}
	// Normal extraction preserves triangle order in the cutaway subset. Allow reordering for other callers.
	if (open_face != surface.cutaway.size()) {
		std::vector<std::array<uint32_t, 3>> visible;
		visible.reserve(surface.cutaway.size() / 3);
		for (size_t index = 0; index < surface.cutaway.size(); index += 3) {
			visible.push_back({static_cast<uint32_t>(surface.cutaway[index]),
					static_cast<uint32_t>(surface.cutaway[index + 1]), static_cast<uint32_t>(surface.cutaway[index + 2])});
		}
		std::sort(visible.begin(), visible.end());
		for (Primitive &primitive : primitives) {
			primitive.triangle.cutaway = std::binary_search(visible.begin(), visible.end(), primitive.triangle.vertices);
		}
	}

	std::vector<Node> tree;
	tree.reserve(count / LEAF_TRIANGLES * 4 + 1);
	bool aborted = false;
	const auto add_node = [&](auto &&self, uint32_t first, uint32_t end) -> uint32_t {
		if (aborted || ((tree.size() & 63) == 0 && cancelled())) {
			aborted = true;
			return 0;
		}
		const auto &initial = primitives[first];
		Node node{initial.lower, initial.upper, first, end, end - first <= LEAF_TRIANGLES, false};
		Vector3 center_min = initial.center;
		Vector3 center_max = initial.center;
		for (uint32_t index = first; index < end; ++index) {
			const auto &primitive = primitives[index];
			node.lower = node.lower.min(primitive.lower);
			node.upper = node.upper.max(primitive.upper);
			center_min = center_min.min(primitive.center);
			center_max = center_max.max(primitive.center);
			node.cutaway = node.cutaway || primitive.triangle.cutaway;
		}
		const uint32_t node_index = static_cast<uint32_t>(tree.size());
		tree.push_back(node);
		if (!node.leaf) {
			const Vector3 extent = center_max - center_min;
			const auto axis = extent.max_axis_index();
			const uint32_t middle = first + (end - first) / 2;
			std::nth_element(primitives.begin() + first, primitives.begin() + middle, primitives.begin() + end,
					[axis](const Primitive &a, const Primitive &b) { return a.center[axis] < b.center[axis]; });
			const uint32_t left = self(self, first, middle);
			const uint32_t right = self(self, middle, end);
			tree[node_index].first = left;
			tree[node_index].second = right;
		}
		return node_index;
	};
	add_node(add_node, 0, static_cast<uint32_t>(count));
	if (aborted || cancelled()) {
		return false;
	}
	std::vector<Triangle> sorted_triangles;
	sorted_triangles.reserve(count);
	for (const Primitive &primitive : primitives) {
		sorted_triangles.push_back(primitive.triangle);
	}
	vertices = surface.vertices;
	triangles = std::move(sorted_triangles);
	nodes = std::move(tree);
	return true;
}

Hit CaveRayMesh::pick(const Vector3 &origin, const Vector3 &direction, bool cutaway, bool front_only, const LocalClip *clip) const {
	if (nodes.empty() || !origin.is_finite() || !direction.is_finite()) {
		return {};
	}
	Ray ray{origin, direction.normalized(), {}};
	if (ray.direction.is_zero_approx()) {
		return {};
	}
	for (int axis = 0; axis < 3; ++axis) {
		if (ray.direction[axis] != 0.0f) {
			ray.inverse[axis] = 1.0 / ray.direction[axis];
		}
	}
	double nearest = std::numeric_limits<double>::infinity();
	const auto enter_node = [&](uint32_t index) {
		const Node &node = nodes[index];
		return cutaway && !node.cutaway ? -1.0 : enter_box(ray, node.lower, node.upper, nearest);
	};
	struct Pending {
		uint32_t index;
		double near;
	};
	const double root_near = enter_node(0);
	if (root_near < 0.0) {
		return {};
	}
	// Median splits limit depth to the bit width of the triangle count.
	std::array<Pending, std::numeric_limits<uint32_t>::digits> stack;
	stack[0] = {0, root_near};
	size_t count = 1;
	Hit result;
	while (count > 0) {
		const Pending pending = stack[--count];
		if (pending.near > nearest) {
			continue;
		}
		const Node &node = nodes[pending.index];
		if (!node.leaf) {
			Pending left{node.first, enter_node(node.first)};
			Pending right{node.second, enter_node(node.second)};
			if (left.near > right.near) {
				std::swap(left, right);
			}
			if (right.near >= 0.0) {
				stack[count++] = right;
			}
			if (left.near >= 0.0) {
				stack[count++] = left;
			}
			continue;
		}
		for (uint32_t index = node.first; index < node.second; ++index) {
			const Triangle &triangle = triangles[index];
			if (cutaway && !triangle.cutaway) {
				continue;
			}
			const auto &points = triangle.vertices;
			Vector3 normal;
			const double distance = triangle_hit(ray, vertices[points[0]], vertices[points[1]], vertices[points[2]], front_only, normal);
			if (distance >= 0.0 && distance < nearest &&
					(clip == nullptr || !clip->contains(ray.origin + ray.direction * static_cast<godot::real_t>(distance)))) {
				nearest = distance;
				result.normal = normal;
			}
		}
	}
	if (std::isfinite(nearest)) {
		result.position = ray.origin + ray.direction * static_cast<godot::real_t>(nearest);
		result.distance = static_cast<float>(nearest);
		result.valid = true;
	}
	return result;
}

} // namespace cave
