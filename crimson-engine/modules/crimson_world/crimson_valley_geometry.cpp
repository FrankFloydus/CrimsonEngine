/**************************************************************************/
/*  crimson_valley_geometry.cpp                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "crimson_valley_geometry.h"

#include "core/math/basis.h"
#include "core/math/math_funcs.h"
#include "core/templates/local_vector.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

namespace CrimsonValleyGeometry {
namespace {

double regional_x(int64_t p_cell_x, double p_local_x) {
	const int64_t region_x = p_cell_x >= FAR_REGION_CELLS / 2 ? p_cell_x - FAR_REGION_CELLS : p_cell_x;
	return static_cast<double>(region_x) * CELL_SIZE + p_local_x;
}

double path_center(double p_x) {
	return 60.0 + 8.0 * Math::sin(p_x * 0.009) + 5.0 * Math::sin(p_x * 0.004);
}

double hill(double p_x, double p_z, double p_center_x, double p_center_z, double p_width, double p_depth) {
	const double x = (p_x - p_center_x) / p_width;
	const double z = (p_z - p_center_z) / p_depth;
	return Math::exp(-(x * x + z * z));
}

double height_at(double p_x, double p_z) {
	const double across = p_z - path_center(p_x);
	const double side = Math::smoothstep(27.0, 310.0, Math::abs(across));
	const double gentler_side = across >= 0.0 ? 0.83 : 1.0;
	const double floor = 1.35 * Math::sin(p_x * 0.012) + 0.87 * Math::sin(p_x * 0.019 + p_z * 0.018) +
			0.42 * Math::sin(p_z * 0.045 - p_x * 0.008);
	const double ridges = 13.0 * Math::sin(p_x * 0.010 + p_z * 0.008) +
			9.0 * Math::cos(p_x * 0.014 - p_z * 0.016) +
			4.5 * Math::sin(p_x * 0.032 + p_z * 0.035);
	const double distant_peaks = 90.0 * hill(p_x, p_z, 470.0, -420.0, 220.0, 145.0) +
			71.0 * hill(p_x, p_z, 947.0, 465.0, 195.0, 210.0) +
			75.0 * hill(p_x, p_z, 1270.0, -285.0, 175.0, 210.0) +
			54.0 * hill(p_x, p_z, -190.0, 382.0, 215.0, 180.0);
	const double ruin_ledge = 5.0 * hill(p_x, p_z, RUIN_X, RUIN_Z, 74.0, 37.0);
	return floor + side * (gentler_side * (57.0 + ridges) + distant_peaks) + ruin_ledge;
}

Color terrain_color(double p_x, double p_z, double p_height, const Vector3 &p_normal) {
	const double patch = 0.5 + 0.5 * Math::sin(p_x * 0.056 + Math::cos(p_z * 0.039) * 1.6) * Math::cos(p_z * 0.041 - Math::sin(p_x * 0.013));
	const Color moor_loam = Color(0.22f, 0.27f, 0.115f);
	const Color moor_gorse = Color(0.41f, 0.39f, 0.19f);
	const Color slate = Color(0.36f, 0.35f, 0.31f).lerp(Color(0.51f, 0.48f, 0.39f), float(patch));
	const float rock = float(CLAMP(0.76 * Math::smoothstep(0.77, 0.95, 1.65 - p_normal.y) +
					0.50 * Math::smoothstep(57.0, 102.0, p_height),
			0.0, 1.0));
	const float track = float(1.0 - Math::smoothstep(6.0, 24.0, Math::abs(p_z - path_center(p_x))));
	return moor_loam.lerp(moor_gorse, float(patch)).lerp(slate, rock).lerp(Color(0.49f, 0.39f, 0.25f), track * 0.68f);
}

Ref<ArrayMesh> create_mesh(const TerrainData &p_data) {
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = p_data.vertices;
	arrays[Mesh::ARRAY_NORMAL] = p_data.normals;
	arrays[Mesh::ARRAY_COLOR] = p_data.colors;
	arrays[Mesh::ARRAY_INDEX] = p_data.indices;

	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_flag(StandardMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	material->set_roughness(1.0f);

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	mesh->surface_set_material(0, material);
	return mesh;
}

class Masonry {
	LocalVector<Vector3> vertices;
	LocalVector<Vector3> normals;
	LocalVector<Color> colors;
	LocalVector<int32_t> indices;

	void add_face(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c, const Vector3 &p_d, const Vector3 &p_normal, const Color &p_color) {
		const int start = vertices.size();
		vertices.push_back(p_a);
		vertices.push_back(p_b);
		vertices.push_back(p_c);
		vertices.push_back(p_d);
		const bool clockwise = (p_b - p_a).cross(p_c - p_a).dot(p_normal) < 0.0f;
		indices.push_back(start);
		indices.push_back(start + (clockwise ? 1 : 2));
		indices.push_back(start + (clockwise ? 2 : 1));
		indices.push_back(start);
		indices.push_back(start + (clockwise ? 2 : 3));
		indices.push_back(start + (clockwise ? 3 : 2));
		for (int i = 0; i < 4; i++) {
			normals.push_back(p_normal);
			colors.push_back(p_color);
		}
	}

public:
	void add_stone(const Vector3 &p_center, const Vector3 &p_size, const Color &p_color, const Basis &p_rotation = Basis()) {
		const Vector3 x = p_rotation.get_column(0) * (p_size.x * 0.5f);
		const Vector3 y = p_rotation.get_column(1) * (p_size.y * 0.5f);
		const Vector3 z = p_rotation.get_column(2) * (p_size.z * 0.5f);
		const Vector3 corners[8] = {
			p_center - x - y - z,
			p_center + x - y - z,
			p_center + x + y - z,
			p_center - x + y - z,
			p_center - x - y + z,
			p_center + x - y + z,
			p_center + x + y + z,
			p_center - x + y + z,
		};
		const Vector3 normal_x = p_rotation.get_column(0);
		const Vector3 normal_y = p_rotation.get_column(1);
		const Vector3 normal_z = p_rotation.get_column(2);
		add_face(corners[0], corners[3], corners[7], corners[4], -normal_x, p_color);
		add_face(corners[1], corners[5], corners[6], corners[2], normal_x, p_color);
		add_face(corners[3], corners[2], corners[6], corners[7], normal_y, p_color.lightened(0.09f));
		add_face(corners[0], corners[4], corners[5], corners[1], -normal_y, p_color.darkened(0.15f));
		add_face(corners[0], corners[1], corners[2], corners[3], -normal_z, p_color);
		add_face(corners[4], corners[7], corners[6], corners[5], normal_z, p_color);
	}

	TerrainData finish() const {
		return { PackedVector3Array(vertices.span()), PackedVector3Array(normals.span()), PackedColorArray(colors.span()), PackedInt32Array(indices.span()) };
	}
};

Color weathered_stone(int p_seed, float p_height) {
	const float tone = float((p_seed * 157 + 61) % 89) / 88.0f;
	const Color rock = Color(0.34f, 0.31f, 0.27f).lerp(Color(0.60f, 0.55f, 0.45f), tone * 0.78f);
	const float moss = (1.0f - CLAMP(p_height / 8.0f, 0.0f, 1.0f)) * (0.32f + 0.21f * tone);
	return rock.lerp(Color(0.32f, 0.33f, 0.17f), moss);
}

void add_tower(Masonry &r_mesh, const Vector3 &p_base, float p_span, int p_courses, bool p_detailed) {
	constexpr float course_height = 1.48f;
	constexpr float wall_thickness = 1.56f;
	const int top_course_offsets[4] = { 0, -3, -1, -4 };

	r_mesh.add_stone(p_base + Vector3(0, -1.4, 0), Vector3(p_span + 2.8f, 4.2f, p_span + 2.8f), weathered_stone(8, 0));
	for (int face = 0; face < 4; face++) {
		const bool normal_is_x = face < 2;
		const float wall = (face % 2 == 0 ? -1.0f : 1.0f) * (p_span - wall_thickness) * 0.5f;
		const float span = normal_is_x ? p_span : p_span - 2.0f * wall_thickness;
		const int columns = p_detailed ? 7 : 3;
		const float stone_width = span / columns;
		for (int column = 0; column < columns; column++) {
			const float along_wall = (column + 0.5f) * stone_width - span * 0.5f;
			const float break_profile = 1.0f - Math::abs(along_wall) / (0.5f * span);
			const int height_courses = p_courses + top_course_offsets[face] - int(3.0f * break_profile) + (column % 2);
			for (int course = 0; course < height_courses;) {
				const bool opening = column == columns / 2 && (face == 0 || face == 2) &&
						((course >= 5 && course < 8) || (course >= 13 && course < 16));
				const int courses_this_stone = p_detailed || opening ? 1 : MIN(3 - course % 3, height_courses - course);
				if (!opening) {
					const float stone_height = course_height * courses_this_stone;
					const float y = course * course_height + stone_height * 0.5f;
					const float width = p_detailed ? stone_width - 0.044f : stone_width;
					const float thickness = wall_thickness + ((course * 3 + column * 2 + face) % 5) * 0.035f;
					const Vector3 position = normal_is_x ? Vector3(wall, y, along_wall) : Vector3(along_wall, y, wall);
					const Vector3 size = normal_is_x ? Vector3(thickness, stone_height, width) : Vector3(width, stone_height, thickness);
					r_mesh.add_stone(p_base + position, size, weathered_stone(31 * course + 7 * column + 3 * face, y));
				}
				course += courses_this_stone;
			}
		}
		const float band_height = (p_courses - 5) * course_height;
		const float band_y = band_height + 0.60f;
		const Vector3 band_position = normal_is_x ? Vector3(wall, band_y, 0) : Vector3(0, band_y, wall);
		const Vector3 band_size = normal_is_x ? Vector3(wall_thickness + 0.5f, 1.08f, span) : Vector3(span, 1.08f, wall_thickness + 0.5f);
		r_mesh.add_stone(p_base + band_position, band_size, weathered_stone(14, band_y));
	}
}

void add_gate(Masonry &r_mesh, bool p_detailed) {
	constexpr float x = -14.0f;
	constexpr float z = 2.0f;
	constexpr float spring = 5.1f;
	constexpr float radius = 3.7f;
	const int segments = p_detailed ? 13 : 7;
	for (int i = 0; i < segments; i++) {
		const float angle = float(Math::PI) * (i + 0.5f) / segments;
		const Vector3 position(x, spring + radius * Math::sin(angle), z + radius * Math::cos(angle));
		const Basis rotation(Vector3(1, 0, 0), float(Math::PI) * 0.5f - angle);
		r_mesh.add_stone(position, Vector3(2.8f, 1.58f, radius * float(Math::PI) / segments + 0.10f), weathered_stone(12 + 11 * i, position.y), rotation);
	}

	for (int sign : { -1, 1 }) {
		const float column_z = z + sign * radius;
		const int courses = p_detailed ? 5 : 1;
		for (int i = 0; i < courses; i++) {
			const float height = (spring + 2.0f) / courses;
			const float y = -2.0f + (i + 0.5f) * height;
			r_mesh.add_stone(Vector3(x, y, column_z), Vector3(2.9f, height, 1.76f), weathered_stone(5 + i * 6, y));
		}
		const float shoulder_z = z + sign * 9.4f;
		r_mesh.add_stone(Vector3(x + 0.80f, 0.2f, shoulder_z), Vector3(2.35f, 5.8f, 10.15f), weathered_stone(13 + sign, 1.8f));
		r_mesh.add_stone(Vector3(x + 0.80f, 3.4f, shoulder_z + sign), Vector3(2.52f, 1.0f, 8.15f), weathered_stone(34 + sign, 3.4f));
	}
}

} // namespace

float ground_height(int64_t p_cell_x, int64_t p_cell_z, double p_local_x, double p_local_z) {
	return float(height_at(regional_x(p_cell_x, p_local_x), static_cast<double>(p_cell_z) * CELL_SIZE + p_local_z));
}

TerrainData generate_terrain(int64_t p_cell_x, int64_t p_cell_z, int p_segments) {
	ERR_FAIL_COND_V(p_segments < 1 || p_segments > 256, TerrainData());
	TerrainData data;
	const int side = p_segments + 1;
	const int top_vertex_count = side * side;
	const int vertex_count = top_vertex_count + 4 * side * 2;
	data.top_index_count = p_segments * p_segments * 6;
	data.vertices.resize(vertex_count);
	data.normals.resize(vertex_count);
	data.colors.resize(vertex_count);
	data.indices.resize(data.top_index_count + 4 * p_segments * 6);
	Vector3 *vertices = data.vertices.ptrw();
	Vector3 *normals = data.normals.ptrw();
	Color *colors = data.colors.ptrw();
	int32_t *indices = data.indices.ptrw();

	const double cell_origin_x = regional_x(p_cell_x, 0.0);
	const double cell_origin_z = static_cast<double>(p_cell_z) * CELL_SIZE;
	for (int z = 0; z < side; z++) {
		const double local_z = CELL_SIZE * (static_cast<double>(z) / p_segments);
		const double world_z = cell_origin_z + local_z;
		for (int x = 0; x < side; x++) {
			const double local_x = CELL_SIZE * (static_cast<double>(x) / p_segments);
			const double world_x = cell_origin_x + local_x;
			const double height = height_at(world_x, world_z);
			// World-space differences give neighboring cells exactly the same edge normals.
			const double dx = height_at(world_x - 1.0, world_z) - height_at(world_x + 1.0, world_z);
			const double dz = height_at(world_x, world_z - 1.0) - height_at(world_x, world_z + 1.0);
			const int offset = z * side + x;
			vertices[offset] = Vector3(local_x, height, local_z);
			normals[offset] = Vector3(dx, 2.0, dz).normalized();
			colors[offset] = terrain_color(world_x, world_z, height, normals[offset]);
		}
	}
	for (int z = 0; z < p_segments; z++) {
		for (int x = 0; x < p_segments; x++) {
			const int i = z * side + x;
			*indices++ = i;
			*indices++ = i + 1;
			*indices++ = i + side;
			*indices++ = i + 1;
			*indices++ = i + side + 1;
			*indices++ = i + side;
		}
	}
	// Shallow skirts close visual gaps where the neighboring cell samples the same edge at another resolution.
	// They are omitted from the collision mesh so bodies can cross the terrain surface cleanly.
	int next_vertex = top_vertex_count;
	auto add_skirt = [&](int p_offset, int p_stride, const Vector3 &p_normal) {
		for (int i = 0; i < side; i++) {
			const int edge_vertex = p_offset + i * p_stride;
			const int top = next_vertex;
			const int bottom = next_vertex + 1;
			constexpr real_t skirt_depth = 12.0;
			vertices[top] = vertices[edge_vertex];
			vertices[bottom] = vertices[edge_vertex] - Vector3(0, skirt_depth, 0);
			normals[top] = p_normal;
			normals[bottom] = p_normal;
			colors[top] = colors[edge_vertex];
			colors[bottom] = colors[edge_vertex].darkened(0.2f);
			if (i < p_segments) {
				*indices++ = top;
				*indices++ = bottom;
				*indices++ = top + 2;
				*indices++ = bottom;
				*indices++ = bottom + 2;
				*indices++ = top + 2;
			}
			next_vertex += 2;
		}
	};
	add_skirt(0, 1, Vector3(0, 0, -1));
	add_skirt(p_segments, side, Vector3(1, 0, 0));
	add_skirt(top_vertex_count - 1, -1, Vector3(0, 0, 1));
	add_skirt(p_segments * side, -side, Vector3(-1, 0, 0));
	return data;
}

Node3D *instantiate_terrain(const TerrainData &p_data, bool p_collision) {
	ERR_FAIL_COND_V(p_data.vertices.is_empty(), nullptr);
	MeshInstance3D *surface = memnew(MeshInstance3D);
	surface->set_mesh(create_mesh(p_data));
#ifndef PHYSICS_3D_DISABLED
	if (p_collision) {
		PackedVector3Array faces;
		faces.resize(p_data.top_index_count);
		Vector3 *face_points = faces.ptrw();
		const int32_t *indices = p_data.indices.ptr();
		const Vector3 *vertices = p_data.vertices.ptr();
		for (int i = 0; i < p_data.top_index_count; i++) {
			face_points[i] = vertices[indices[i]];
		}

		Ref<ConcavePolygonShape3D> shape;
		shape.instantiate();
		shape->set_faces(faces);
		StaticBody3D *ground = memnew(StaticBody3D);
		CollisionShape3D *collision = memnew(CollisionShape3D);
		collision->set_shape(shape);
		ground->add_child(collision);
		surface->add_child(ground);
	}
#endif
	return surface;
}

Node3D *instantiate_ruin(bool p_detailed) {
	Masonry masonry;
	add_tower(masonry, Vector3(-0.5f, 0.0f, -12.5f), 16.6f, 22, p_detailed);
	add_tower(masonry, Vector3(9.0f, 0.0f, 15.4f), 12.6f, 15, p_detailed);
	add_gate(masonry, p_detailed);

	if (p_detailed) {
		for (int i = 0; i < 5; i++) {
			masonry.add_stone(Vector3(-19.8f + i * 1.10f, -0.55f + i * 0.21f, 2.0f),
					Vector3(1.25f, 1.12f + i * 0.42f, 7.0f), weathered_stone(13 + i, 1.0f));
		}
		for (int i = 0; i < 25; i++) {
			const float x = -25.0f + float((i * 19) % 39);
			const float z = float((i * 31) % 47) - 24.0f;
			const float width = 0.7f + float((i * 13) % 19) * 0.11f;
			const Basis orientation(Vector3(0, 1, 0), i * 1.79f);
			masonry.add_stone(Vector3(x, -0.24f, z), Vector3(width * 1.3f, width * 0.65f, width), weathered_stone(i + 9, 0.0f), orientation);
		}
	}
	MeshInstance3D *ruin = memnew(MeshInstance3D);
	ruin->set_name(p_detailed ? "RuinDetailed" : "RuinDistant");
	ruin->set_mesh(create_mesh(masonry.finish()));
	return ruin;
}

} // namespace CrimsonValleyGeometry
