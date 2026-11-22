/**************************************************************************/
/*  streaming_world_terrain_lod.cpp                                     */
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

#include "streaming_world_terrain_lod.h"

#include "crimson_terrain.h"
#include "crimson_terrain_ground_material.h"

#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

#include <cstring>

namespace {
constexpr int COARSE_SEGMENTS = CrimsonTerrain::DISTANT_SEGMENTS_PER_CELL;
constexpr int FINE_SEGMENTS = CrimsonTerrain::SEGMENTS_PER_CELL;
constexpr int STITCH_STRIDE = FINE_SEGMENTS / COARSE_SEGMENTS;
static_assert(FINE_SEGMENTS % COARSE_SEGMENTS == 0);

enum TileEdge {
	NORTH,
	EAST,
	SOUTH,
	WEST,
	EDGE_COUNT,
};

struct CoarseCell {
	Vector2i position;
	int edge_steps[EDGE_COUNT];
};
} // namespace

StreamingWorldTerrainLOD::StreamingWorldTerrainLOD() = default;
StreamingWorldTerrainLOD::~StreamingWorldTerrainLOD() = default;

bool StreamingWorldTerrainLOD::setup(Node3D *p_parent, const String &p_lod_path, Vector2i p_cell_count, int p_cell_size, Vector2i p_origin) {
	clear();

	if (p_cell_count.x < 1 || p_cell_count.y < 1 || p_cell_size < 1 || !FileAccess::exists(p_lod_path)) {
		return false;
	}

	const Ref<Image> image = ResourceLoader::load(p_lod_path, "Image");
	const Vector2i sample_count = p_cell_count * COARSE_SEGMENTS + Vector2i(1, 1);
	ERR_FAIL_COND_V_MSG(image.is_null() || image->get_size() != sample_count || image->get_format() != Image::FORMAT_RF || image->has_mipmaps(), false,
			vformat("Distant terrain heightfield does not match the terrain grid: %s", p_lod_path));

	const PackedFloat32Array edge_x = image->get_meta(SNAME("terrain_edge_x"), PackedFloat32Array());
	const PackedFloat32Array edge_z = image->get_meta(SNAME("terrain_edge_z"), PackedFloat32Array());
	const int full_width = p_cell_count.x * FINE_SEGMENTS + 1;
	const int full_depth = p_cell_count.y * FINE_SEGMENTS + 1;
	ERR_FAIL_COND_V_MSG(edge_x.size() != full_width * (p_cell_count.y + 1) || edge_z.size() != full_depth * (p_cell_count.x + 1), false,
			vformat("Distant terrain has missing or invalid cell edges: %s", p_lod_path));

	const PackedByteArray data = image->get_data();
	const int image_samples = sample_count.x * sample_count.y;
	ERR_FAIL_COND_V(data.size() != image_samples * int(sizeof(float)), false);
	ERR_FAIL_COND_V(heights.resize(image_samples) != OK, false);
	std::memcpy(heights.ptrw(), data.ptr(), data.size());

	horizontal_edges = edge_x;
	vertical_edges = edge_z;
	paint_weights = image->get_meta(SNAME("terrain_paint_weights"), Dictionary());
	cell_count = p_cell_count;
	cell_size = p_cell_size;

	if (!container) {
		container = memnew(Node3D);
		container->set_name(SNAME("DistantTerrain"));
		p_parent->add_child(container, false, Node::INTERNAL_MODE_BACK);
	}
	const String ground_path = p_lod_path.get_base_dir().path_join(CRIMSON_GROUND_MATERIAL_FILE);
	if (FileAccess::exists(ground_path)) {
		material = ResourceLoader::load(ground_path, "ShaderMaterial");
		update_crimson_terrain_ground_material(material);
	}
	if (material.is_null()) {
		material = create_crimson_terrain_ground_material();
	}

	container->show();
	set_origin(p_origin);
	center_cell = p_origin;
	partition_dirty = true;
	return true;
}

void StreamingWorldTerrainLOD::clear() {
	heights.clear();
	horizontal_edges.clear();
	vertical_edges.clear();
	paint_weights = Dictionary();
	material.unref();
	detailed_cells.clear();
	cell_strides.clear();
	partition_dirty = false;
	cell_count = Vector2i();
	cell_size = 0;
	origin_cell = Vector2i();
	if (container) {
		container->hide();
		// Retain the empty nodes for reentry; the owning world may be exiting the tree.
		for (KeyValue<Vector3i, Patch> &entry : patches) {
			entry.value.instance->set_mesh(Ref<Mesh>());
			entry.value.cells = 0;
			entry.value.triangles = 0;
			entry.value.stitched_edges = 0;
		}
	}
}

void StreamingWorldTerrainLOD::set_origin(Vector2i p_origin) {
	origin_cell = p_origin;
	if (!heights.is_empty()) {
		container->set_position(Vector3(-real_t(p_origin.x) * cell_size, 0, -real_t(p_origin.y) * cell_size));
		container->reset_physics_interpolation();
	}
}

void StreamingWorldTerrainLOD::set_center(Vector2i p_center) {
	if (center_cell != p_center) {
		center_cell = p_center;
		partition_dirty = true;
	}
}

int StreamingWorldTerrainLOD::_stride_at(Vector2i p_cell) const {
	return Rect2i(Vector2i(), cell_count).has_point(p_cell) ? cell_strides[p_cell.y * cell_count.x + p_cell.x] : COARSE_SEGMENTS;
}

void StreamingWorldTerrainLOD::set_detailed(Vector2i p_cell, bool p_enabled) {
	if (heights.is_empty() || !Rect2i(Vector2i(), cell_count).has_point(p_cell) || detailed_cells.has(p_cell) == p_enabled) {
		return;
	}
	if (p_enabled) {
		detailed_cells.insert(p_cell);
	} else {
		detailed_cells.erase(p_cell);
	}
	partition_dirty = true;
}

void StreamingWorldTerrainLOD::_collect_leaves(Vector2i p_first, int p_side, Vector<int> &r_strides, HashSet<Vector3i> &r_leaves) const {
	if (p_first.x >= cell_count.x || p_first.y >= cell_count.y) {
		return;
	}
	const Vector2i end = (p_first + Vector2i(p_side, p_side)).min(cell_count);
	if (p_side > NEAR_PATCH_CELLS) {
		const Vector2i nearest = center_cell.clamp(p_first, end - Vector2i(1, 1));
		const Vector2i offset = (center_cell - nearest).abs();
		bool split = MAX(offset.x, offset.y) <= p_side / 2;
		if (!split) {
			const Rect2i border(p_first - Vector2i(1, 1), end - p_first + Vector2i(2, 2));
			for (const Vector2i &cell : detailed_cells) {
				if (border.has_point(cell)) {
					split = true;
					break;
				}
			}
		}
		if (split) {
			const int half = p_side / 2;
			_collect_leaves(p_first, half, r_strides, r_leaves);
			_collect_leaves(p_first + Vector2i(half, 0), half, r_strides, r_leaves);
			_collect_leaves(p_first + Vector2i(0, half), half, r_strides, r_leaves);
			_collect_leaves(p_first + Vector2i(half, half), half, r_strides, r_leaves);
			return;
		}
	}

	r_leaves.insert(Vector3i(p_first.x, p_first.y, p_side));
	const int stride = p_side / NEAR_PATCH_CELLS;
	for (int z = p_first.y; z < end.y; ++z) {
		for (int x = p_first.x; x < end.x; ++x) {
			r_strides.write[z * cell_count.x + x] = detailed_cells.has(Vector2i(x, z)) ? 0 : stride;
		}
	}
}

void StreamingWorldTerrainLOD::_mark_leaf(Vector2i p_cell, HashSet<Vector3i> &r_dirty) const {
	if (!Rect2i(Vector2i(), cell_count).has_point(p_cell)) {
		return;
	}
	// Detailed cells also belong to a finest-tier leaf. Its old mesh must
	// be removed when the last coarse cell of that leaf becomes detailed.
	const int side = MAX(1, _stride_at(p_cell)) * NEAR_PATCH_CELLS;
	const Vector2i first = (p_cell / side) * side;
	r_dirty.insert(Vector3i(first.x, first.y, side));
}

void StreamingWorldTerrainLOD::update() {
	if (heights.is_empty() || !partition_dirty) {
		return;
	}
	partition_dirty = false;
	const Vector<int> previous_strides = cell_strides;
	cell_strides.resize(cell_count.x * cell_count.y);
	HashSet<Vector3i> leaves;
	for (int z = 0; z < cell_count.y; z += ROOT_PATCH_CELLS) {
		for (int x = 0; x < cell_count.x; x += ROOT_PATCH_CELLS) {
			_collect_leaves(Vector2i(x, z), ROOT_PATCH_CELLS, cell_strides, leaves);
		}
	}

	HashSet<Vector3i> rebuild;
	for (const Vector3i &leaf : leaves) {
		if (previous_strides.is_empty() || !patches.has(leaf)) {
			rebuild.insert(leaf);
		}
	}
	if (!previous_strides.is_empty()) {
		for (int z = 0; z < cell_count.y; ++z) {
			for (int x = 0; x < cell_count.x; ++x) {
				const int index = z * cell_count.x + x;
				if (previous_strides[index] == cell_strides[index]) {
					continue;
				}
				const Vector2i cell(x, z);
				_mark_leaf(cell, rebuild);
				_mark_leaf(cell + Vector2i(1, 0), rebuild);
				_mark_leaf(cell + Vector2i(-1, 0), rebuild);
				_mark_leaf(cell + Vector2i(0, 1), rebuild);
				_mark_leaf(cell + Vector2i(0, -1), rebuild);
			}
		}
	}

	// Stage the replacements before removing superseded patches so a tier change
	// never leaves a render frame with missing terrain.
	for (const Vector3i &leaf : rebuild) {
		_rebuild_patch(leaf);
	}
	Vector<Vector3i> retired;
	for (const KeyValue<Vector3i, Patch> &entry : patches) {
		if (!leaves.has(entry.key)) {
			container->remove_child(entry.value.instance);
			entry.value.instance->queue_free();
			retired.push_back(entry.key);
		}
	}
	for (const Vector3i &leaf : retired) {
		patches.erase(leaf);
	}
}

float StreamingWorldTerrainLOD::_edge_height(Vector2i p_sample) const {
	if (p_sample.y % FINE_SEGMENTS == 0) {
		const int full_width = cell_count.x * FINE_SEGMENTS + 1;
		return horizontal_edges[(p_sample.y / FINE_SEGMENTS) * full_width + p_sample.x];
	}

	const int full_depth = cell_count.y * FINE_SEGMENTS + 1;
	return vertical_edges[(p_sample.x / FINE_SEGMENTS) * full_depth + p_sample.y];
}

void StreamingWorldTerrainLOD::_rebuild_patch(Vector3i p_patch) {
	const Vector2i first(p_patch.x, p_patch.y);
	const int side = p_patch.z;
	const int stride = side / NEAR_PATCH_CELLS;
	const int segments = COARSE_SEGMENTS / stride;
	const int vertices_per_side = segments + 1;
	const int fine_stride = STITCH_STRIDE * stride;
	const Vector2i end = (first + Vector2i(side, side)).min(cell_count);
	const auto get_edge_step = [&](Vector2i p_neighbor) {
		const int neighbor_stride = _stride_at(p_neighbor);
		return neighbor_stride == 0 ? 1 : MIN(fine_stride, neighbor_stride * STITCH_STRIDE);
	};
	Vector<CoarseCell> cells;
	int stitched_edges = 0;
	for (int z = first.y; z < end.y; ++z) {
		for (int x = first.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (detailed_cells.has(cell)) {
				continue;
			}
			const CoarseCell item = { cell, {
													get_edge_step(cell + Vector2i(0, -1)),
													get_edge_step(cell + Vector2i(1, 0)),
													get_edge_step(cell + Vector2i(0, 1)),
													get_edge_step(cell + Vector2i(-1, 0)),
											} };
			for (const int step : item.edge_steps) {
				stitched_edges += int(step < fine_stride);
			}
			cells.push_back(item);
		}
	}

	Patch *patch = patches.getptr(p_patch);
	if (cells.is_empty()) {
		if (patch) {
			patch->instance->set_mesh(Ref<Mesh>());
			patch->cells = 0;
			patch->triangles = 0;
			patch->stitched_edges = 0;
		}
		return;
	}

	const real_t coarse_step = real_t(cell_size) / COARSE_SEGMENTS;
	const real_t fine_step = real_t(cell_size) / FINE_SEGMENTS;
	const int width = cell_count.x * COARSE_SEGMENTS + 1;
	const int depth = cell_count.y * COARSE_SEGMENTS + 1;
	const float *samples = heights.ptr();
	const Vector2i paint_sample_limit = cell_count * FINE_SEGMENTS;

	// Each stitched quad needs a center plus the extra edge vertices. Two
	// stitched sides can share a quad, so the counted edges give an upper bound.
	const int seam_quads = stitched_edges * segments;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	PackedColorArray paint_colors;
	vertices.resize(cells.size() * vertices_per_side * vertices_per_side + seam_quads * fine_stride);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	if (!paint_weights.is_empty()) {
		paint_colors.resize(vertices.size());
	}
	indices.resize(6 * cells.size() * segments * segments + seam_quads * 3 * (fine_stride + 1));
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *paint_color = paint_colors.is_empty() ? nullptr : paint_colors.ptrw();
	int32_t *index = indices.ptrw();
	int vertex_count = 0;
	int index_count = 0;
	const auto put_vertex = [&](Vector3 p_position, Vector3 p_normal, Color p_paint) {
		vertex[vertex_count] = p_position;
		normal[vertex_count] = p_normal;
		uv[vertex_count] = Vector2(first.x * cell_size + p_position.x, first.y * cell_size + p_position.z);
		if (paint_color) {
			paint_color[vertex_count] = p_paint;
		}
		return vertex_count++;
	};
	const auto put_triangle = [&](int a, int b, int c) {
		index[index_count++] = a;
		index[index_count++] = b;
		index[index_count++] = c;
	};

	for (const CoarseCell &item : cells) {
		const int base = vertex_count;
		const Vector2i sample_start = item.position * COARSE_SEGMENTS;
		const Vector2i cell_offset = (item.position - first) * cell_size;
		for (int z = 0; z < vertices_per_side; ++z) {
			const int gz = sample_start.y + z * stride;
			const int north = MAX(gz - 1, 0);
			const int south = MIN(gz + 1, depth - 1);
			for (int x = 0; x < vertices_per_side; ++x) {
				const int gx = sample_start.x + x * stride;
				const int west = MAX(gx - 1, 0);
				const int east = MIN(gx + 1, width - 1);
				const real_t dx = (samples[gz * width + west] - samples[gz * width + east]) / ((east - west) * coarse_step);
				const real_t dz = (samples[north * width + gx] - samples[south * width + gx]) / ((south - north) * coarse_step);
				Color paint;
				if (paint_color) {
					const Vector2i point(gx * STITCH_STRIDE, gz * STITCH_STRIDE);
					const bool on_cell_edge = x == 0 || x == segments || z == 0 || z == segments;
					paint = on_cell_edge ? CrimsonTerrain::get_paint_vertex_color(paint_weights, point) :
										   CrimsonTerrain::get_filtered_paint_vertex_color(paint_weights, point, fine_stride / 2, paint_sample_limit);
				}
				put_vertex(Vector3(cell_offset.x + x * stride * coarse_step, samples[gz * width + gx], cell_offset.y + z * stride * coarse_step),
						Vector3(dx, 1, dz).normalized(), paint);
			}
		}

		for (int z = 0; z < segments; ++z) {
			for (int x = 0; x < segments; ++x) {
				const int nw = base + z * vertices_per_side + x;
				const int ne = nw + 1;
				const int sw = nw + vertices_per_side;
				const int se = sw + 1;
				const bool stitched[EDGE_COUNT] = {
					z == 0 && item.edge_steps[NORTH] < fine_stride,
					x == segments - 1 && item.edge_steps[EAST] < fine_stride,
					z == segments - 1 && item.edge_steps[SOUTH] < fine_stride,
					x == 0 && item.edge_steps[WEST] < fine_stride,
				};
				if (!(stitched[NORTH] || stitched[EAST] || stitched[SOUTH] || stitched[WEST])) {
					put_triangle(nw, ne, sw);
					put_triangle(ne, se, sw);
					continue;
				}

				// Refine only the quad's shared edges. The radial fan exactly follows
				// the detailed tile border without a skirt, overlapping faces, or a gap.
				const int corners[EDGE_COUNT] = { nw, ne, se, sw };
				const Vector2i corner_samples[EDGE_COUNT] = {
					Vector2i(x, z),
					Vector2i(x + 1, z),
					Vector2i(x + 1, z + 1),
					Vector2i(x, z + 1),
				};
				const Color center_paint = paint_color ? (paint_color[nw] + paint_color[ne] + paint_color[se] + paint_color[sw]) * 0.25f : Color();
				const int center = put_vertex((vertex[nw] + vertex[ne] + vertex[se] + vertex[sw]) * 0.25f,
						(normal[nw] + normal[ne] + normal[se] + normal[sw]).normalized(), center_paint);
				for (int edge = 0; edge < EDGE_COUNT; ++edge) {
					const int next = (edge + 1) % EDGE_COUNT;
					int previous = corners[edge];
					if (stitched[edge]) {
						const Vector2i border_start = sample_start * STITCH_STRIDE + corner_samples[edge] * fine_stride;
						const Vector2i direction = corner_samples[next] - corner_samples[edge];
						const int edge_step = item.edge_steps[edge];
						for (int segment = edge_step; segment < fine_stride; segment += edge_step) {
							const Vector2i sample = border_start + direction * segment;
							const real_t fraction = real_t(segment) / fine_stride;
							const Vector2i local = sample - first * FINE_SEGMENTS;
							const float height = edge_step == 1 ? _edge_height(sample) : samples[(sample.y / STITCH_STRIDE) * width + sample.x / STITCH_STRIDE];
							const Color edge_paint = paint_color ? CrimsonTerrain::get_paint_vertex_color(paint_weights, sample) : Color();
							const int added = put_vertex(Vector3(local.x * fine_step, height, local.y * fine_step),
									normal[corners[edge]].lerp(normal[corners[next]], fraction).normalized(), edge_paint);
							put_triangle(previous, added, center);
							previous = added;
						}
					}
					put_triangle(previous, corners[next], center);
				}
			}
		}
	}

	vertices.resize(vertex_count);
	normals.resize(vertex_count);
	uvs.resize(vertex_count);
	indices.resize(index_count);
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	if (paint_color) {
		paint_colors.resize(vertex_count);
		arrays[Mesh::ARRAY_COLOR] = paint_colors;
	}

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	mesh->surface_set_material(0, material);

	if (!patch) {
		MeshInstance3D *instance = memnew(MeshInstance3D);
		instance->set_name(vformat("DistantTerrainPatch_%d_%d_%d", first.x, first.y, side));
		instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		container->add_child(instance, false, Node::INTERNAL_MODE_BACK);
		patch = &patches.insert(p_patch, Patch{ instance })->value;
	}

	patch->instance->set_position(Vector3(real_t(first.x) * cell_size, 0, real_t(first.y) * cell_size));
	patch->instance->reset_physics_interpolation();
	patch->instance->set_mesh(mesh);
	patch->cells = cells.size();
	patch->triangles = index_count / 3;
	patch->stitched_edges = stitched_edges;
}

Dictionary StreamingWorldTerrainLOD::get_diagnostics() const {
	int patch_count = 0;
	int cells = 0;
	int triangles = 0;
	int stitched_edges = 0;
	Dictionary lod_levels;
	for (const KeyValue<Vector3i, Patch> &entry : patches) {
		if (entry.value.cells > 0) {
			++patch_count;
			const int side = entry.key.z;
			lod_levels[side] = int(lod_levels.get(side, 0)) + 1;
		}
		cells += entry.value.cells;
		triangles += entry.value.triangles;
		stitched_edges += entry.value.stitched_edges;
	}
	Dictionary diagnostics;
	diagnostics["terrain_lod_ready"] = !heights.is_empty();
	diagnostics["terrain_lod_patch_count"] = patch_count;
	diagnostics["terrain_lod_cell_count"] = cells;
	diagnostics["terrain_lod_triangles"] = triangles;
	diagnostics["terrain_lod_origin_cell"] = origin_cell;
	diagnostics["terrain_lod_stitched_edges"] = stitched_edges;
	diagnostics["terrain_lod_patches_by_level"] = lod_levels;
	return diagnostics;
}
