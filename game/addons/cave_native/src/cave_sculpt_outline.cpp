#include "cave_sculpt_outline.h"

#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace cave {
namespace {

using namespace godot;
using Pair = std::pair<int, int>;
using Cell = std::pair<int64_t, int64_t>;

struct Lines {
	PackedVector3Array vertices;
	PackedVector2Array uvs;

	void add(const Vector3 &a, const Vector3 &b, real_t &distance) {
		vertices.append(a);
		uvs.append(Vector2(distance, 0));
		distance += a.distance_to(b);
		vertices.append(b);
		uvs.append(Vector2(distance, 0));
	}
};

Pair edge_key(int a, int b) {
	return a < b ? Pair(a, b) : Pair(b, a);
}

class Section {
public:
	Section(int axis, const Vector3 &center, real_t epsilon) :
			axis(axis), u((axis + 1) % 3), v((axis + 2) % 3), center(center), epsilon(epsilon) {}

	void intersect(const Vector3 &a, const Vector3 &b, const Vector3 &c) {
		const std::array<Vector3, 3> polygon{ a, b, c };
		std::array<real_t, 3> distances;
		bool above = false;
		bool below = false;
		int on_plane = 0;
		for (int i = 0; i < 3; ++i) {
			if (!polygon[i].is_finite()) {
				return;
			}
			const real_t distance = polygon[i][axis] - center[axis];
			distances[i] = std::abs(distance) <= epsilon ? 0 : distance;
			above = above || distances[i] > 0;
			below = below || distances[i] < 0;
			on_plane += distances[i] == 0;
		}
		if (on_plane == 3) {
			add_coplanar(polygon);
			return;
		}
		if (!(above && below) && on_plane < 2) {
			return;
		}

		std::array<Vector3, 3> intersection;
		int count = 0;
		for (int i = 0; i < 3; ++i) {
			const int next = (i + 1) % 3;
			const real_t first = distances[i];
			const real_t second = distances[next];
			if (first == 0) {
				intersection[count++] = polygon[i];
			} else if ((first < 0 && second > 0) || (first > 0 && second < 0)) {
				intersection[count++] = polygon[i].lerp(polygon[next], first / (first - second));
			}
		}
		if (count == 2) {
			const int start = weld(intersection[0]);
			const int end = weld(intersection[1]);
			if (start != end) {
				edges.insert(edge_key(start, end));
			}
		}
	}

	void append(Lines &lines) {
		for (const auto &[edge, count] : coplanar_edges) {
			if (count == 1) {
				edges.insert(edge);
			}
		}

		const std::vector<Pair> segments(edges.begin(), edges.end());
		std::vector<std::vector<int>> adjacency(points.size());
		for (int index = 0; index < static_cast<int>(segments.size()); ++index) {
			const auto &[a, b] = segments[index];
			adjacency[a].push_back(index);
			adjacency[b].push_back(index);
		}
		std::vector<bool> visited(segments.size());
		const auto trace = [&](int first, int start) {
			std::vector<int> path{ start };
			int connection = first;
			int point = start;
			while (!visited[connection]) {
				visited[connection] = true;
				const auto &[a, b] = segments[connection];
				point = a == point ? b : a;
				if (path.size() > 1 && is_straight(path[path.size() - 2], path.back(), point)) {
					path.back() = point;
				} else {
					path.push_back(point);
				}
				const auto &next = adjacency[point];
				if (next.size() != 2) {
					break;
				}
				connection = next[0] == connection ? next[1] : next[0];
			}
			if (path.size() > 3 && adjacency[start].size() == 2 && path.back() == start &&
					is_straight(path[path.size() - 2], start, path[1])) {
				path.front() = path[path.size() - 2];
				path.pop_back();
			}
			real_t distance = 0;
			for (size_t i = 1; i < path.size(); ++i) {
				lines.add(points[path[i - 1]], points[path[i]], distance);
			}
		};

		// Open paths and junctions first, followed by untouched closed loops.
		for (int point = 0; point < static_cast<int>(adjacency.size()); ++point) {
			if (adjacency[point].size() != 2) {
				for (int edge : adjacency[point]) {
					if (!visited[edge]) {
						trace(edge, point);
					}
				}
			}
		}
		for (int edge = 0; edge < static_cast<int>(segments.size()); ++edge) {
			if (!visited[edge]) {
				trace(edge, segments[edge].first);
			}
		}
	}

private:
	int axis;
	int u;
	int v;
	Vector3 center;
	real_t epsilon;
	std::vector<Vector3> points;
	std::map<Cell, std::vector<int>> point_cells;
	std::set<Pair> edges;
	std::map<Pair, int> coplanar_edges;
	std::set<std::array<int, 3>> coplanar_faces;

	int weld(Vector3 point) {
		point[axis] = center[axis];
		const Vector3 offset = point - center;
		const int64_t x = std::llround(offset[u] / epsilon);
		const int64_t y = std::llround(offset[v] / epsilon);
		for (int dy = -1; dy <= 1; ++dy) {
			for (int dx = -1; dx <= 1; ++dx) {
				const auto cell = point_cells.find(Cell(x + dx, y + dy));
				if (cell == point_cells.end()) {
					continue;
				}
				for (int nearby : cell->second) {
					if (points[nearby].distance_squared_to(point) <= epsilon * epsilon) {
						return nearby;
					}
				}
			}
		}
		const int result = static_cast<int>(points.size());
		points.push_back(point);
		point_cells[Cell(x, y)].push_back(result);
		return result;
	}

	void add_coplanar(const std::array<Vector3, 3> &triangle) {
		const Vector3 ab = triangle[1] - triangle[0];
		const Vector3 ac = triangle[2] - triangle[0];
		if (std::abs(ab[u] * ac[v] - ab[v] * ac[u]) <= epsilon * epsilon) {
			return;
		}
		std::array<int, 3> face{ weld(triangle[0]), weld(triangle[1]), weld(triangle[2]) };
		std::sort(face.begin(), face.end());
		if (face[0] == face[1] || face[1] == face[2] || !coplanar_faces.insert(face).second) {
			return;
		}
		++coplanar_edges[edge_key(face[0], face[1])];
		++coplanar_edges[edge_key(face[1], face[2])];
		++coplanar_edges[edge_key(face[0], face[2])];
	}

	bool is_straight(int start, int middle, int finish) const {
		const Vector3 first = points[middle] - points[start];
		const Vector3 second = points[finish] - points[middle];
		const Vector3 length = first + second;
		return first.dot(second) >= 0 &&
				first.cross(length).length_squared() <= epsilon * epsilon * length.length_squared();
	}
};

} // namespace

godot::Ref<godot::ArrayMesh> make_sculpt_outline(const godot::Ref<godot::Mesh> &mesh) {
	if (mesh.is_null()) {
		return {};
	}

	const godot::AABB bounds = mesh->get_aabb();
	const godot::PackedVector3Array faces = mesh->get_faces();
	if (!bounds.is_finite() || faces.size() < 3) {
		return {};
	}
	const real_t epsilon = std::max(
			static_cast<real_t>(0.000001), bounds.size[bounds.size.max_axis_index()] * static_cast<real_t>(0.00001));
	Lines lines;
	for (int axis = 0; axis < 3; ++axis) {
		Section section(axis, bounds.get_center(), epsilon);
		for (int64_t i = 0; i + 2 < faces.size(); i += 3) {
			section.intersect(faces[i], faces[i + 1], faces[i + 2]);
		}
		section.append(lines);
	}
	if (lines.vertices.is_empty()) {
		return {};
	}

	godot::Array arrays;
	arrays.resize(godot::Mesh::ARRAY_MAX);
	arrays[godot::Mesh::ARRAY_VERTEX] = lines.vertices;
	arrays[godot::Mesh::ARRAY_TEX_UV] = lines.uvs;
	godot::Ref<godot::ArrayMesh> result;
	result.instantiate();
	result->add_surface_from_arrays(godot::Mesh::PRIMITIVE_LINES, arrays);
	return result;
}

} // namespace cave

