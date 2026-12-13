#include "cave_edit_overlay.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <array>
#include <unordered_map>

namespace cave {
namespace {

using namespace godot;

using Edge = std::pair<int32_t, int32_t>;

struct IncidentEdges {
	std::array<size_t, 2> edges{};
	size_t degree = 0;

	void add(size_t index) {
		if (degree < edges.size()) {
			edges[degree] = index;
		}
		++degree;
	}
};

uint64_t edge_key(int32_t a, int32_t b) {
	if (a > b) {
		std::swap(a, b);
	}
	return (uint64_t(uint32_t(a)) << 32) | uint32_t(b);
}

Ref<ArrayMesh> mesh_from_arrays(Mesh::PrimitiveType primitive, const Array &arrays) {
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(primitive, arrays);
	return mesh->get_surface_count() > 0 ? mesh : Ref<ArrayMesh>();
}

void append_module_faces(Node &node, const Transform3D &module_from_world, PackedVector3Array &vertices) {
	if (auto *spatial = Object::cast_to<Node3D>(&node); spatial && !spatial->is_visible_in_tree()) {
		return;
	}
	if (auto *instance = Object::cast_to<MeshInstance3D>(&node); instance && instance->get_mesh().is_valid()) {
		const Transform3D transform = module_from_world * instance->get_global_transform();
		const real_t determinant = transform.basis.determinant();
		if (transform.is_finite() && determinant != 0) {
			const PackedVector3Array faces = instance->get_mesh()->get_faces();
			const int64_t first = vertices.size();
			if (!faces.is_empty() && vertices.resize(first + faces.size()) == OK) {
				Vector3 *out = vertices.ptrw() + first;
				const Vector3 *src = faces.ptr();
				for (int64_t i = 0; i + 2 < faces.size(); i += 3) {
					out[i] = transform.xform(src[i]);
					// The renderer reverses the front face for negative-scale mesh instances.
					out[i + 1] = transform.xform(src[i + (determinant < 0 ? 2 : 1)]);
					out[i + 2] = transform.xform(src[i + (determinant < 0 ? 1 : 2)]);
				}
			}
		}
	}
	for (int i = 0; i < node.get_child_count(); ++i) {
		append_module_faces(*node.get_child(i), module_from_world, vertices);
	}
}

} // namespace

Ref<ArrayMesh> make_edit_overlay_fill(const Surface &surface, const std::vector<int32_t> &indices) {
	if (indices.size() < 3 || surface.vertices.empty()) {
		return {};
	}
	godot::PackedVector3Array vertices;
	godot::PackedInt32Array packed_indices;
	if (vertices.resize(surface.vertices.size()) != godot::OK ||
			packed_indices.resize(indices.size()) != godot::OK) {
		return {};
	}
	std::copy(surface.vertices.begin(), surface.vertices.end(), vertices.ptrw());
	std::copy(indices.begin(), indices.end(), packed_indices.ptrw());
	godot::Array arrays;
	arrays.resize(godot::Mesh::ARRAY_MAX);
	arrays[godot::Mesh::ARRAY_VERTEX] = vertices;
	arrays[godot::Mesh::ARRAY_INDEX] = packed_indices;
	return mesh_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
}

Ref<ArrayMesh> make_edit_overlay_boundary(const Surface &surface, const std::vector<int32_t> &indices) {
	if (indices.size() < 3 || surface.vertices.empty()) {
		return {};
	}
	std::unordered_map<uint64_t, uint32_t> use_counts;
	use_counts.reserve(indices.size() / 2);
	for (size_t i = 0; i + 2 < indices.size(); i += 3) {
		++use_counts[edge_key(indices[i], indices[i + 1])];
		++use_counts[edge_key(indices[i + 1], indices[i + 2])];
		++use_counts[edge_key(indices[i + 2], indices[i])];
	}
	std::vector<Edge> segments;
	for (const auto &[key, uses] : use_counts) {
		const int32_t a = int32_t(key >> 32);
		const int32_t b = int32_t(uint32_t(key));
		if (uses == 1 && a != b) {
			segments.emplace_back(a, b);
		}
	}
	if (segments.empty()) {
		return {};
	}
	std::sort(segments.begin(), segments.end());

	std::vector<IncidentEdges> incident(surface.vertices.size());
	for (size_t i = 0; i < segments.size(); ++i) {
		const auto &[a, b] = segments[i];
		incident[a].add(i);
		incident[b].add(i);
	}
	godot::PackedVector3Array vertices;
	godot::PackedVector2Array uvs;
	if (vertices.resize(segments.size() * 2) != godot::OK || uvs.resize(vertices.size()) != godot::OK) {
		return {};
	}
	Vector3 *points = vertices.ptrw();
	Vector2 *coordinates = uvs.ptrw();
	std::vector<bool> visited(segments.size());
	const auto trace = [&](size_t segment, int32_t vertex) {
		real_t distance = 0;
		while (!visited[segment]) {
			visited[segment] = true;
			const auto &[a, b] = segments[segment];
			const int32_t next = a == vertex ? b : a;
			*points++ = surface.vertices[vertex];
			*coordinates++ = Vector2(distance, 0);
			distance += surface.vertices[vertex].distance_to(surface.vertices[next]);
			*points++ = surface.vertices[next];
			*coordinates++ = Vector2(distance, 0);
			const auto &options = incident[next];
			if (options.degree != 2) {
				break;
			}
			segment = options.edges[0] == segment ? options.edges[1] : options.edges[0];
			vertex = next;
		}
	};

	// Start at ends or junctions, then trace closed loops. Dash phase stays continuous along a border.
	for (size_t segment = 0; segment < segments.size(); ++segment) {
		const auto &[a, b] = segments[segment];
		if (incident[a].degree != 2) {
			trace(segment, a);
		} else if (incident[b].degree != 2) {
			trace(segment, b);
		}
	}
	for (size_t segment = 0; segment < segments.size(); ++segment) {
		trace(segment, segments[segment].first);
	}

	godot::Array arrays;
	arrays.resize(godot::Mesh::ARRAY_MAX);
	arrays[godot::Mesh::ARRAY_VERTEX] = vertices;
	arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
	return mesh_from_arrays(godot::Mesh::PRIMITIVE_LINES, arrays);
}

Ref<Mesh> make_module_overlay(godot::Node3D &module) {
	const Transform3D world_from_module = module.get_global_transform();
	if (!world_from_module.is_finite() || world_from_module.basis.determinant() == 0) {
		return {};
	}
	godot::PackedVector3Array vertices;
	append_module_faces(module, world_from_module.affine_inverse(), vertices);
	if (vertices.is_empty()) {
		return {};
	}
	godot::Array arrays;
	arrays.resize(godot::Mesh::ARRAY_MAX);
	arrays[godot::Mesh::ARRAY_VERTEX] = vertices;
	return mesh_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
}

} // namespace cave
