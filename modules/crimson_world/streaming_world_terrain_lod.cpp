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
#include "crimson_terrain_mesh_geometry.h"
#include "crimson_terrain_render_lod.h"
#include "crimson_terrain_visibility.h"
#include "streaming_world.h"

#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

#include <cstring>

namespace {
constexpr int PAINT_SEGMENTS = Terrain::SEGMENTS_PER_CELL;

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

AABB fractional_bounds(Vector2 p_bounds, int p_size) {
	const real_t vertical = p_bounds.y - p_bounds.x;
	const real_t padding = vertical > 0.0 ? real_t(0.01) : real_t(1.0);
	return AABB(Vector3(0, p_bounds.x - padding, 0), Vector3(p_size, vertical + 2 * padding, p_size));
}
} // namespace

StreamingWorldTerrainLOD::StreamingWorldTerrainLOD() = default;
StreamingWorldTerrainLOD::~StreamingWorldTerrainLOD() = default;

bool StreamingWorldTerrainLOD::setup(Node3D *p_parent, const String &p_lod_path, Vector2i p_cell_count, int p_cell_size, Vector2i p_origin, const Ref<ShaderMaterial> &p_material) {
	clear();

	if (p_cell_count.x < 1 || p_cell_count.y < 1 || p_cell_size < 1 || !FileAccess::exists(p_lod_path)) {
		return false;
	}

	const Ref<Image> image = ResourceLoader::load(p_lod_path, "Image");
	ERR_FAIL_COND_V_MSG(image.is_null(), false, vformat("Missing distant terrain heightfield: %s", p_lod_path));
	const int64_t edge_segments = image->get_meta(SNAME("terrain_height_segments_per_cell"), Terrain::SEGMENTS_PER_CELL);
	ERR_FAIL_COND_V_MSG(!Terrain::is_supported_height_resolution(edge_segments), false,
			vformat("Distant terrain has an unsupported cell edge resolution: %s", p_lod_path));
	const int coarse_segments = CrimsonTerrainMeshGeometry::coarse_quad_count(int(edge_segments));
	const Vector2i sample_count = p_cell_count * coarse_segments + Vector2i(1, 1);
	ERR_FAIL_COND_V_MSG(image->get_size() != sample_count || image->get_format() != Image::FORMAT_RF || image->has_mipmaps(), false,
			vformat("Distant terrain heightfield does not match the terrain grid: %s", p_lod_path));

	const PackedFloat32Array edge_x = image->get_meta(SNAME("terrain_edge_x"), PackedFloat32Array());
	const PackedFloat32Array edge_z = image->get_meta(SNAME("terrain_edge_z"), PackedFloat32Array());
	const int full_width = p_cell_count.x * int(edge_segments) + 1;
	const int full_depth = p_cell_count.y * int(edge_segments) + 1;
	ERR_FAIL_COND_V_MSG(edge_x.size() != full_width * (p_cell_count.y + 1) || edge_z.size() != full_depth * (p_cell_count.x + 1), false,
			vformat("Distant terrain has missing or invalid cell edges: %s", p_lod_path));

	const PackedByteArray data = image->get_data();
	const int image_samples = sample_count.x * sample_count.y;
	ERR_FAIL_COND_V(data.size() != image_samples * int(sizeof(float)), false);
	ERR_FAIL_COND_V(heights.resize(image_samples) != OK, false);
	std::memcpy(heights.ptrw(), data.ptr(), data.size());

	horizontal_edges = edge_x;
	vertical_edges = edge_z;
	landscape_quad_diagonal = image->get_meta(SNAME("terrain_landscape_quad_diagonal"), false);
	const PackedVector3Array edge_normals_x = image->get_meta(SNAME("terrain_edge_normals_x"), PackedVector3Array());
	const PackedVector3Array edge_normals_z = image->get_meta(SNAME("terrain_edge_normals_z"), PackedVector3Array());
	if (edge_normals_x.size() == edge_x.size() && edge_normals_z.size() == edge_z.size()) {
		horizontal_edge_normals = edge_normals_x;
		vertical_edge_normals = edge_normals_z;
	}
	constexpr int slope_segments = CRIMSON_TERRAIN_SLOPE_MASK_SEGMENTS;
	const Vector2i slope_size = p_cell_count * slope_segments + Vector2i(1, 1);
	const PackedByteArray slope_x = image->get_meta(SNAME("terrain_slope_edge_x"), PackedByteArray());
	const PackedByteArray slope_z = image->get_meta(SNAME("terrain_slope_edge_z"), PackedByteArray());
	if (slope_x.size() == slope_size.x * (p_cell_count.y + 1) && slope_z.size() == slope_size.y * (p_cell_count.x + 1)) {
		horizontal_slope_edges = slope_x;
		vertical_slope_edges = slope_z;
	}
	paint_weights = image->get_meta(SNAME("terrain_paint_weights"), Dictionary());
	const Dictionary stored_visibility = image->get_meta(SNAME("terrain_height_visibility"), Dictionary());
	if (int(image->get_meta(SNAME("terrain_visibility_version"), 0)) == CrimsonTerrainVisibility::VERTEX_FORMAT_VERSION) {
		visibility_vertices = CrimsonTerrainVisibility::sanitize_vertices(image->get_meta(SNAME("terrain_visibility_vertices"), Dictionary()), p_cell_count * int(edge_segments) + Vector2i(1, 1));
	}
	const Rect2i terrain_cells(Vector2i(), p_cell_count);
	const Array inactive = image->get_meta(SNAME("terrain_inactive_components"), Array());
	for (const Variant &cell : inactive) {
		if (cell.get_type() == Variant::VECTOR2I && terrain_cells.has_point(cell)) {
			inactive_components.insert(cell);
		}
	}
	for (const KeyValue<Variant, Variant> &entry : stored_visibility) {
		if (entry.key.get_type() == Variant::VECTOR2I && entry.value.get_type() == Variant::PACKED_BYTE_ARRAY &&
				terrain_cells.has_point(entry.key) && PackedByteArray(entry.value).size() == CrimsonTerrainVisibility::MASK_BYTES) {
			height_visibility[entry.key] = entry.value;
		}
	}
	cell_count = p_cell_count;
	cell_size = p_cell_size;
	edge_segments_per_cell = int(edge_segments);
	coarse_segments_per_cell = coarse_segments;
	// The Kit's editable grid and fractional LOD both own terrain_lod_heightmap.
	// Choose once, before mounting any cells. The coarse surface loaded above
	// stitches to the full-resolution grid and remains available during streaming.
#ifdef TOOLS_ENABLED
	const bool live_grid = p_parent->has_meta(SNAME("creation_kit_preview")) && landscape_quad_diagonal &&
			inactive_components.is_empty() && height_visibility.is_empty();
#else
	constexpr bool live_grid = false;
#endif
	if (!live_grid) {
		_load_fractional_data(image);
	}
	real_t elevation_scale = 1.0;
	if (const StreamingWorld *world = Object::cast_to<StreamingWorld>(p_parent)) {
		if (Terrain *terrain = world->get_heightfield_terrain()) {
			terrain->load_streaming_paint_targets(image);
			elevation_scale = terrain->get_scale().y;
		}
	}

	if (!container) {
		container = memnew(Node3D);
		container->set_name(SNAME("DistantTerrain"));
		p_parent->add_child(container, false, Node::INTERNAL_MODE_BACK);
	}
	material = p_material;

	container->set_scale(Vector3(1.0, elevation_scale, 1.0));
	container->show();
	set_origin(p_origin);
	center_cell = p_origin;
	partition_dirty = true;
	return true;
}

void StreamingWorldTerrainLOD::clear() {
	for (const FractionalCell &cell : fractional_cells) {
		if (cell.instance) {
			cell.instance->hide();
			cell.instance->queue_free();
		}
	}
	fractional_cells.clear();
	fractional_grid.unref();
	heights.clear();
	horizontal_edges.clear();
	vertical_edges.clear();
	horizontal_edge_normals.clear();
	vertical_edge_normals.clear();
	landscape_quad_diagonal = false;
	horizontal_slope_edges.clear();
	vertical_slope_edges.clear();
	paint_weights = Dictionary();
	height_visibility = Dictionary();
	visibility_vertices.clear();
	inactive_components.clear();
	material.unref();
	detailed_cells.clear();
#ifdef TOOLS_ENABLED
	edited_patches.clear();
#endif
	cell_strides.clear();
	partition_dirty = false;
	cell_count = Vector2i();
	cell_size = 0;
	edge_segments_per_cell = 0;
	coarse_segments_per_cell = 0;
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

Ref<Image> StreamingWorldTerrainLOD::match_auto_slope_edges(const Ref<Image> &p_mask, Vector2i p_cell) const {
	if (horizontal_slope_edges.is_empty() || vertical_slope_edges.is_empty() || !Rect2i(Vector2i(), cell_count).has_point(p_cell) ||
			p_mask.is_null() || p_mask->is_empty() || p_mask->get_format() != Image::FORMAT_R8 ||
			p_mask->get_width() != p_mask->get_height() || p_mask->get_width() < 2) {
		return p_mask;
	}

	constexpr int segments = CRIMSON_TERRAIN_SLOPE_MASK_SEGMENTS;
	constexpr int side = segments + 1;
	const Vector2i full_size = cell_count * segments + Vector2i(1, 1);
	const int source_side = p_mask->get_width();
	const uint8_t *top = horizontal_slope_edges.ptr() + p_cell.y * full_size.x + p_cell.x * segments;
	const uint8_t *bottom = top + full_size.x;
	const uint8_t *left = vertical_slope_edges.ptr() + p_cell.x * full_size.y + p_cell.y * segments;
	const uint8_t *right = left + full_size.y;
	const PackedByteArray source = p_mask->get_data();
	PackedByteArray pixels = source;

	if (source_side != side) {
		// Sample on the common world grid. Legacy 64-interval masks keep their
		// original sample positions, including both ends of each boundary.
		ERR_FAIL_COND_V(pixels.resize(side * side) != OK, p_mask);
		const uint8_t *input = source.ptr();
		uint8_t *output = pixels.ptrw();
		for (int z = 0; z < side; ++z) {
			const real_t source_z = real_t(z * (source_side - 1)) / segments;
			const int z0 = int(source_z);
			const int z1 = MIN(z0 + 1, source_side - 1);
			for (int x = 0; x < side; ++x) {
				const real_t source_x = real_t(x * (source_side - 1)) / segments;
				const int x0 = int(source_x);
				const int x1 = MIN(x0 + 1, source_side - 1);
				const real_t upper = Math::lerp(real_t(input[z0 * source_side + x0]), real_t(input[z0 * source_side + x1]), source_x - x0);
				const real_t lower = Math::lerp(real_t(input[z1 * source_side + x0]), real_t(input[z1 * source_side + x1]), source_x - x0);
				*output++ = uint8_t(Math::round(Math::lerp(upper, lower, source_z - z0)));
			}
		}
	} else if (std::memcmp(pixels.ptr(), top, side) == 0 && std::memcmp(pixels.ptr() + segments * side, bottom, side) == 0) {
		const uint8_t *input = pixels.ptr();
		bool same_vertical_edges = true;
		for (int z = 0; z < side; ++z) {
			same_vertical_edges &= input[z * side] == left[z] && input[z * side + segments] == right[z];
		}
		if (same_vertical_edges) {
			return p_mask;
		}
	}

	// Older cells used their own boundary gradients. Fade the shared correction
	// a short way into those masks so the replacement does not leave an inner line.
	uint8_t *output = pixels.ptrw();
	const real_t apron = MIN(real_t(segments * 0.5), real_t(2.5 * segments / cell_size));
	for (int z = 1; z < segments; ++z) {
		const int row = z * side;
		const real_t top_weight = 1.0 - Math::smoothstep(real_t(0.0), apron, real_t(z));
		const real_t bottom_weight = 1.0 - Math::smoothstep(real_t(0.0), apron, real_t(segments - z));
		for (int x = 1; x < segments; ++x) {
			if (top_weight == 0.0 && bottom_weight == 0.0 && MIN(x, segments - x) >= apron) {
				continue;
			}
			const real_t left_weight = 1.0 - Math::smoothstep(real_t(0.0), apron, real_t(x));
			const real_t right_weight = 1.0 - Math::smoothstep(real_t(0.0), apron, real_t(segments - x));
			const real_t correction = top_weight * (top[x] - output[x]) + bottom_weight * (bottom[x] - output[segments * side + x]) +
					left_weight * (left[z] - output[row]) + right_weight * (right[z] - output[row + segments]);
			const real_t combined_weight = MAX(real_t(1.0), top_weight + bottom_weight + left_weight + right_weight);
			output[row + x] = uint8_t(Math::round(CLAMP(output[row + x] + correction / combined_weight, real_t(0.0), real_t(255.0))));
		}
	}
	std::memcpy(output, top, side);
	std::memcpy(output + segments * side, bottom, side);
	for (int z = 1; z < segments; ++z) {
		output[z * side] = left[z];
		output[z * side + segments] = right[z];
	}
	return Image::create_from_data(side, side, false, Image::FORMAT_R8, pixels);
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
		partition_dirty |= !has_fractional_geometry();
	}
}

int StreamingWorldTerrainLOD::_stride_at(Vector2i p_cell) const {
	return Rect2i(Vector2i(), cell_count).has_point(p_cell) ? cell_strides[p_cell.y * cell_count.x + p_cell.x] : coarse_segments_per_cell;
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
	if (has_fractional_geometry()) {
		_update_fractional_geometry();
		return;
	}
	const Vector<int> previous_strides = cell_strides;
	cell_strides.resize(cell_count.x * cell_count.y);
	HashSet<Vector3i> leaves;
	const int root_side = MIN(ROOT_PATCH_CELLS, coarse_segments_per_cell * NEAR_PATCH_CELLS);
	for (int z = 0; z < cell_count.y; z += root_side) {
		for (int x = 0; x < cell_count.x; x += root_side) {
			_collect_leaves(Vector2i(x, z), root_side, cell_strides, leaves);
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

void StreamingWorldTerrainLOD::_load_fractional_data(const Ref<Image> &p_image) {
	using namespace CrimsonTerrainRenderLOD;
	const SectionLayout layout = get_section_layout(edge_segments_per_cell);
	if (!landscape_quad_diagonal || !height_visibility.is_empty() || !layout.is_valid() ||
			int(p_image->get_meta(SNAME("terrain_fractional_stream_version"), 0)) != STREAMING_DATA_VERSION) {
		return;
	}
	const int count = cell_count.x * cell_count.y;
	if (count > MAX_STREAMED_COMPONENTS || int64_t(count) * (edge_segments_per_cell + 1) * (edge_segments_per_cell + 1) > 4 * 1024 * 1024) {
		return;
	}
	const TypedArray<Image> heightmaps = p_image->get_meta(SNAME("terrain_fractional_stream_mips"), Array());
	const PackedVector2Array bounds = p_image->get_meta(SNAME("terrain_fractional_stream_bounds"), PackedVector2Array());
	const TypedArray<Image> slopes = p_image->get_meta(SNAME("terrain_fractional_stream_slope"), Array());
	const TypedArray<Image> paints = p_image->get_meta(SNAME("terrain_fractional_stream_paint"), Array());
	if (heightmaps.size() != count || bounds.size() != count || slopes.size() != count || paints.size() != count) {
		return;
	}
	Vector<FractionalCell> cells;
	ERR_FAIL_COND(cells.resize(count) != OK);
	int64_t bytes = 0;
	for (int i = 0; i < count; ++i) {
		if (inactive_components.has(Vector2i(i % cell_count.x, i / cell_count.x))) {
			continue;
		}
		const Ref<Image> heightmap = heightmaps[i];
		if (!is_compatible_heightmap(heightmap, layout) || !bounds[i].is_finite() || bounds[i].x > bounds[i].y) {
			return;
		}
		const Ref<Image> slope = slopes[i];
		const Ref<Image> paint = paints[i];
		bytes += heightmap->get_data_size();
		bytes += slope.is_valid() ? slope->get_data_size() : 0;
		bytes += paint.is_valid() ? paint->get_data_size() : 0;
		if (bytes > MAX_STREAMED_MIP_BYTES) {
			return;
		}
		cells.write[i].heightmap = heightmap;
		cells.write[i].slope = slope;
		cells.write[i].paint = paint;
		cells.write[i].height_bounds = bounds[i];
	}
	const int side = edge_segments_per_cell + 1;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	const int index_count = edge_segments_per_cell * edge_segments_per_cell * 6;
	ERR_FAIL_COND(vertices.resize(side * side) != OK || normals.resize(side * side) != OK || uvs.resize(side * side) != OK || indices.resize(index_count) != OK);
	Vector3 *position = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	int32_t *index = indices.ptrw();
	const real_t step = real_t(cell_size) / edge_segments_per_cell;
	for (int z = 0; z < side; ++z) {
		for (int x = 0; x < side; ++x) {
			*position++ = Vector3(x * step, 0, z * step);
			*normal++ = Vector3(0, 1, 0);
			*uv++ = Vector2(x * step, z * step);
		}
	}
	for (int z = 0; z < side - 1; ++z) {
		for (int x = 0; x < side - 1; ++x) {
			const int nw = z * side + x;
			const int sw = nw + side;
			CrimsonTerrainMeshGeometry::write_quad(index, nw, nw + 1, sw, sw + 1, true);
		}
	}
	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	fractional_grid.instantiate();
	fractional_grid->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	fractional_cells = std::move(cells);
}

bool StreamingWorldTerrainLOD::_bind_fractional_geometry(const Ref<ShaderMaterial> &p_material, Vector2i p_cell, bool p_proxy) {
	using namespace CrimsonTerrainRenderLOD;
	const Rect2i terrain_rect(Vector2i(), cell_count);
	if (!has_fractional_geometry() || !terrain_rect.has_point(p_cell)) {
		return false;
	}
	FractionalCell &cell = fractional_cells.write[p_cell.y * cell_count.x + p_cell.x];
	if (cell.heightmap.is_null()) {
		return false;
	}
	if (cell.texture.is_null()) {
		cell.texture = ImageTexture::create_from_image(cell.heightmap);
	}
	Vector4 neighbors[4];
	for (int i = 0; i < 4; ++i) {
		Vector2i offset;
		Vector2 range = cell.height_bounds;
		const Vector2i position = p_cell + CARDINAL_OFFSETS[i];
		if (terrain_rect.has_point(position)) {
			const FractionalCell &neighbor = fractional_cells[position.y * cell_count.x + position.x];
			if (neighbor.heightmap.is_valid()) {
				offset = CARDINAL_OFFSETS[i] * cell_size;
				range = neighbor.height_bounds;
			}
		}
		neighbors[i] = Vector4(offset.x, range.x, offset.y, range.y);
	}
	bind_material(p_material, get_section_layout(edge_segments_per_cell), cell_size, cell.texture,
			cell.height_bounds, neighbors, p_proxy ? Vector2(p_cell * cell_size) : Vector2());
	return true;
}

bool StreamingWorldTerrainLOD::configure_fractional_material(const Ref<ShaderMaterial> &p_material, Vector2i p_cell, bool p_proxy) {
	if (!_bind_fractional_geometry(p_material, p_cell, p_proxy)) {
		return false;
	}
	const FractionalCell &cell = fractional_cells[p_cell.y * cell_count.x + p_cell.x];
	set_crimson_terrain_slope_mask(p_material, cell.slope, p_cell, cell_size);
	if (cell.paint.is_valid()) {
		Terrain::configure_fine_paint_material(p_material, cell.paint, p_cell, cell_size);
	}
	return true;
}

void StreamingWorldTerrainLOD::_update_fractional_geometry() {
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(container->get_parent());
	const Terrain *terrain = world ? world->get_heightfield_terrain() : nullptr;
	if (!terrain) {
		return;
	}
	for (int i = 0; i < fractional_cells.size(); ++i) {
		FractionalCell &cell = fractional_cells.write[i];
		const Vector2i position(i % cell_count.x, i / cell_count.x);
		const bool visible = cell.heightmap.is_valid() && !detailed_cells.has(position);
		if (visible && !cell.instance) {
			Ref<ShaderMaterial> ground = material->duplicate();
			terrain->configure_ground_material(ground);
			const Rect2i region(position, Vector2i(1, 1));
			terrain->configure_named_paint_material(ground, region, edge_segments_per_cell);
			terrain->configure_height_visibility_material(ground, region);
			configure_fractional_material(ground, position, true);
			cell.instance = memnew(MeshInstance3D);
			cell.instance->set_name(vformat("LandscapeLOD_%d_%d", position.x, position.y));
			cell.instance->set_mesh(fractional_grid);
			cell.instance->set_surface_override_material(0, ground);
			cell.instance->set_custom_aabb(fractional_bounds(cell.height_bounds, cell_size));
			cell.instance->set_position(Vector3(real_t(position.x) * cell_size, 0, real_t(position.y) * cell_size));
			container->add_child(cell.instance, false, Node::INTERNAL_MODE_BACK);
		}
		if (cell.instance) {
			cell.instance->set_visible(visible);
		}
	}
}

#ifdef TOOLS_ENABLED
void StreamingWorldTerrainLOD::collect_kit_ground_materials(Vector<Ref<ShaderMaterial>> &r_materials) const {
	for (const FractionalCell &cell : fractional_cells) {
		if (cell.instance) {
			const Ref<ShaderMaterial> ground = cell.instance->get_surface_override_material(0);
			if (ground.is_valid()) {
				r_materials.push_back(ground);
			}
		}
	}
	// Painted patches may have their own copy instead of the shared distant material.
	for (const KeyValue<Vector3i, Patch> &entry : patches) {
		const Ref<Mesh> mesh = entry.value.instance->get_mesh();
		if (mesh.is_valid() && mesh->get_surface_count() > 0) {
			const Ref<ShaderMaterial> ground = mesh->surface_get_material(0);
			if (ground.is_valid() && ground != material) {
				r_materials.push_back(ground);
			}
		}
	}
}

void StreamingWorldTerrainLOD::refresh_paint_cell(Vector2i p_cell, const Terrain &p_terrain, const Ref<Image> &p_mask, const Dictionary &p_weights, const Ref<ShaderMaterial> &p_detail_material) {
	const auto bind_paint = [&](const Ref<ShaderMaterial> &p_ground, int p_segments) {
		if (p_ground.is_null()) {
			return;
		}
		if (p_mask.is_valid()) {
			Terrain::configure_fine_paint_material(p_ground, p_mask, p_cell, p_terrain.get_cell_size());
		} else {
			p_ground->set_shader_parameter(SNAME("fine_paint_enabled"), false);
			p_ground->set_shader_parameter(SNAME("fine_paint_mask"), Variant());
		}
		p_terrain.configure_named_paint_material(p_ground, Rect2i(p_cell, Vector2i(1, 1)), p_segments);
	};
	bind_paint(p_detail_material, p_terrain.get_paint_segments_per_cell());
	if (!Rect2i(Vector2i(), cell_count).has_point(p_cell) || cell_count != p_terrain.get_cell_count()) {
		return;
	}
	if (has_fractional_geometry()) {
		// Hidden proxies are reused when their detailed counterpart streams out.
		FractionalCell &cell = fractional_cells.write[p_cell.y * cell_count.x + p_cell.x];
		cell.paint = p_mask;
		if (cell.instance) {
			bind_paint(cell.instance->get_surface_override_material(0), edge_segments_per_cell);
		}
		return;
	}

	// Legacy patches use coarse vertex colours and a named mask per patch.
	paint_weights = p_weights;
	_mark_edited_patches(p_cell);
}

void StreamingWorldTerrainLOD::_mark_edited_patches(Vector2i p_cell) {
	if (cell_strides.is_empty()) {
		return;
	}
	// A detailed cell has no vertices in the distant mesh. Keep its
	// stitched neighbors up to date, once per patch for the entire edit.
	if (!detailed_cells.has(p_cell)) {
		_mark_leaf(p_cell, edited_patches);
	}
	for (const Vector2i &offset : CrimsonTerrainRenderLOD::CARDINAL_OFFSETS) {
		if (!detailed_cells.has(p_cell + offset)) {
			_mark_leaf(p_cell + offset, edited_patches);
		}
	}
}

void StreamingWorldTerrainLOD::flush_edits() {
	for (const Vector3i &leaf : edited_patches) {
		_rebuild_patch(leaf);
	}
	edited_patches.clear();
}

void StreamingWorldTerrainLOD::refresh_sculpt_cell(Vector2i p_cell, const Terrain &p_terrain, const Ref<ArrayMesh> &p_mesh, const HashMap<Vector2i, Ref<ShaderMaterial>> &p_detail_materials) {
	using namespace CrimsonTerrainRenderLOD;
	const Rect2i grid(Vector2i(), cell_count);
	if (!grid.has_point(p_cell) || cell_count != p_terrain.get_cell_count() || edge_segments_per_cell != p_terrain.get_height_segments_per_cell()) {
		return;
	}
	// A detailed live grid contributes only its border to distant patches.
	// Visibility strokes and their undo use the same queue, so stay conservative
	// when either the previous or the current surface has holes.
	bool refresh_patches = p_mesh.is_valid() || !detailed_cells.has(p_cell) ||
			!visibility_vertices.is_empty() || !height_visibility.is_empty() || p_terrain.has_any_height_visibility() ||
			horizontal_edge_normals.is_empty() || vertical_edge_normals.is_empty();
	visibility_vertices = p_terrain.get_composed_visibility_vertices();
	if (has_fractional_geometry()) {
		// Detailed meshes and distant proxies share vertex mips, including border normals.
		const Ref<Image> mip = p_mesh->get_meta(SNAME("terrain_visual_lod_heightmap"), Variant());
		ERR_FAIL_COND(!is_compatible_heightmap(mip, get_section_layout(edge_segments_per_cell)));
		FractionalCell &cell = fractional_cells.write[p_cell.y * cell_count.x + p_cell.x];
		const Vector2 previous = cell.height_bounds;
		const AABB bounds = p_terrain.get_region_bounds(Rect2i(p_cell, Vector2i(1, 1)));
		cell.height_bounds = Vector2(bounds.position.y, bounds.get_end().y);
		cell.heightmap = mip;
		if (cell.texture.is_valid()) {
			cell.texture->update(mip);
		}
		if (p_mesh->has_meta(SNAME("terrain_slope_mask"))) {
			cell.slope = p_mesh->get_meta(SNAME("terrain_slope_mask"));
		}
		if (cell.instance) {
			cell.instance->set_custom_aabb(fractional_bounds(cell.height_bounds, cell_size));
		}
		const auto rebind = [&](Vector2i p_position) {
			if (!grid.has_point(p_position)) {
				return;
			}
			// A height edit does not need to upload paint masks again.
			const auto update_geometry = [&](const Ref<ShaderMaterial> &p_ground, bool p_proxy) {
				if (previous != cell.height_bounds) {
					_bind_fractional_geometry(p_ground, p_position, p_proxy);
				}
				if (p_position == p_cell) {
					set_crimson_terrain_slope_mask(p_ground, cell.slope, p_cell, cell_size);
					if (p_proxy) {
						p_terrain.configure_height_visibility_material(p_ground, Rect2i(p_cell, Vector2i(1, 1)));
					}
				}
			};
			if (const Ref<ShaderMaterial> *ground = p_detail_materials.getptr(p_position)) {
				update_geometry(*ground, false);
			}
			MeshInstance3D *proxy = fractional_cells[p_position.y * cell_count.x + p_position.x].instance;
			if (proxy) {
				update_geometry(proxy->get_surface_override_material(0), true);
			}
		};
		rebind(p_cell);
		if (previous != cell.height_bounds) {
			for (const Vector2i &offset : CARDINAL_OFFSETS) {
				rebind(p_cell + offset);
			}
		}
		return;
	}

	// Legacy patches sample a coarse grid but stitch against every detailed edge vertex.
	height_visibility = p_terrain.get_height_visibility();
	const int fine = edge_segments_per_cell;
	const int coarse = coarse_segments_per_cell;
	const Vector2i size = cell_count * fine + Vector2i(1, 1);
	const PackedFloat32Array source = p_terrain.get_heights();
	ERR_FAIL_COND(source.size() != int64_t(size.x) * size.y);
	const float *samples = source.ptr();
	const Vector2i start = p_cell * fine;
	const auto map_axis = [&](int p_index) { return CrimsonTerrainMeshGeometry::map_coarse_sample(p_index, fine, coarse); };
	for (int z = 0; z <= coarse; ++z) {
		const float *row = samples + (start.y + map_axis(z)) * size.x + start.x;
		const int index = (p_cell.y * coarse + z) * (cell_count.x * coarse + 1) + p_cell.x * coarse;
		for (int x = 0; x <= coarse; ++x) {
			heights.write[index + x] = row[map_axis(x)];
		}
	}
	const auto update_edge = [&](Vector2i p_at, int p_index, PackedFloat32Array &r_edge, PackedVector3Array &r_normals) {
		const float height = samples[p_at.y * size.x + p_at.x];
		if (r_edge[p_index] != height) {
			r_edge.write[p_index] = height;
			refresh_patches = true;
		}
		if (!r_normals.is_empty()) {
			const Vector3 normal = CrimsonTerrainMeshGeometry::sample_normal(samples, size.x, size.y, p_at.x, p_at.y, 1,
					real_t(cell_size) / fine, landscape_quad_diagonal, inactive_components.is_empty() ? nullptr : &inactive_components, fine);
			if (r_normals[p_index] != normal) {
				r_normals.write[p_index] = normal;
				refresh_patches = true;
			}
		}
	};
	for (int edge = 0; edge <= 1; ++edge) {
		for (int i = 0; i <= fine; ++i) {
			update_edge(start + Vector2i(i, edge * fine), (p_cell.y + edge) * size.x + start.x + i, horizontal_edges, horizontal_edge_normals);
			update_edge(start + Vector2i(edge * fine, i), (p_cell.x + edge) * size.y + start.y + i, vertical_edges, vertical_edge_normals);
		}
	}
	if (refresh_patches) {
		_mark_edited_patches(p_cell);
	}
}
#endif

void StreamingWorldTerrainLOD::refresh_fractional_ground_materials(const Terrain &p_terrain) const {
	for (int i = 0; i < fractional_cells.size(); ++i) {
		const FractionalCell &cell = fractional_cells[i];
		if (!cell.instance) {
			continue;
		}
		const Ref<ShaderMaterial> ground = cell.instance->get_surface_override_material(0);
		const Rect2i region(Vector2i(i % cell_count.x, i / cell_count.x), Vector2i(1, 1));
		p_terrain.configure_ground_material(ground);
		p_terrain.configure_named_paint_material(ground, region, edge_segments_per_cell);
		p_terrain.configure_height_visibility_material(ground, region);
	}
}

float StreamingWorldTerrainLOD::_edge_height(Vector2i p_sample) const {
	if (p_sample.y % edge_segments_per_cell == 0) {
		const int full_width = cell_count.x * edge_segments_per_cell + 1;
		return horizontal_edges[(p_sample.y / edge_segments_per_cell) * full_width + p_sample.x];
	}

	const int full_depth = cell_count.y * edge_segments_per_cell + 1;
	return vertical_edges[(p_sample.x / edge_segments_per_cell) * full_depth + p_sample.y];
}

Vector3 StreamingWorldTerrainLOD::_edge_normal(Vector2i p_sample, const Vector3 &p_fallback) const {
	if (horizontal_edge_normals.is_empty()) {
		return p_fallback;
	}
	if (p_sample.y % edge_segments_per_cell == 0) {
		const int full_width = cell_count.x * edge_segments_per_cell + 1;
		return horizontal_edge_normals[(p_sample.y / edge_segments_per_cell) * full_width + p_sample.x];
	}
	const int full_depth = cell_count.y * edge_segments_per_cell + 1;
	return vertical_edge_normals[(p_sample.x / edge_segments_per_cell) * full_depth + p_sample.y];
}

Color StreamingWorldTerrainLOD::_edge_paint(Vector2i p_sample) const {
	// Height edges may be finer than the fixed paint grid. Along a cell edge,
	// at most one coordinate falls between paint samples.
	const Vector2i scaled = p_sample * PAINT_SEGMENTS;
	const Vector2i first = scaled / edge_segments_per_cell;
	const Vector2i remainder = scaled % edge_segments_per_cell;
	const Color paint = Terrain::get_paint_vertex_color(paint_weights, first);
	if (remainder.x == 0 && remainder.y == 0) {
		return paint;
	}
	const Vector2i adjacent = remainder.x == 0 ? Vector2i(0, 1) : Vector2i(1, 0);
	return paint.lerp(Terrain::get_paint_vertex_color(paint_weights, first + adjacent), real_t(remainder.x + remainder.y) / edge_segments_per_cell);
}

void StreamingWorldTerrainLOD::_rebuild_patch(Vector3i p_patch) {
	const Vector2i first(p_patch.x, p_patch.y);
	const int side = p_patch.z;
	const int stride = side / NEAR_PATCH_CELLS;
	const int segments = coarse_segments_per_cell / stride;
	const int vertices_per_side = segments + 1;
	const int max_fine_stride = (stride * edge_segments_per_cell + coarse_segments_per_cell - 1) / coarse_segments_per_cell;
	const Vector2i end = (first + Vector2i(side, side)).min(cell_count);
	const auto get_edge_step = [&](Vector2i p_neighbor) {
		if (inactive_components.has(p_neighbor)) {
			return stride;
		}
		return MIN(stride, _stride_at(p_neighbor));
	};
	Vector<CoarseCell> cells;
	int stitched_edges = 0;
	for (int z = first.y; z < end.y; ++z) {
		for (int x = first.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (detailed_cells.has(cell) || inactive_components.has(cell)) {
				continue;
			}
			const CoarseCell item = { cell, {
													get_edge_step(cell + Vector2i(0, -1)),
													get_edge_step(cell + Vector2i(1, 0)),
													get_edge_step(cell + Vector2i(0, 1)),
													get_edge_step(cell + Vector2i(-1, 0)),
											} };
			for (const int step : item.edge_steps) {
				stitched_edges += int(step < stride);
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

	const real_t fine_step = real_t(cell_size) / edge_segments_per_cell;
	const int width = cell_count.x * coarse_segments_per_cell + 1;
	const int depth = cell_count.y * coarse_segments_per_cell + 1;
	const float *samples = heights.ptr();
	const HashSet<Vector2i> *inactive = inactive_components.is_empty() ? nullptr : &inactive_components;
	const Vector2i paint_sample_limit = cell_count * PAINT_SEGMENTS;
	const auto map_axis = [&](int p_sample) { return CrimsonTerrainMeshGeometry::map_coarse_sample(p_sample, edge_segments_per_cell, coarse_segments_per_cell); };
	const auto to_fine = [&](Vector2i p_sample) { return Vector2i(map_axis(p_sample.x), map_axis(p_sample.y)); };
	const auto coarse_height = [&](int x, int z) { return samples[z * width + x]; };

	// Each stitched quad needs a center plus the extra edge vertices. Two
	// stitched sides can share a quad, so the counted edges give an upper bound.
	const int seam_quads = stitched_edges * segments;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	PackedColorArray paint_colors;
	vertices.resize(cells.size() * vertices_per_side * vertices_per_side + seam_quads * max_fine_stride);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	if (!paint_weights.is_empty()) {
		paint_colors.resize(vertices.size());
	}
	indices.resize(6 * cells.size() * segments * segments + seam_quads * 3 * (max_fine_stride + 1));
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
		const Vector2i sample_start = item.position * coarse_segments_per_cell;
		const Vector2i patch_start = first * edge_segments_per_cell;
		const PackedByteArray visibility = height_visibility.get(item.position, PackedByteArray());
		for (int z = 0; z < vertices_per_side; ++z) {
			const int gz = sample_start.y + z * stride;
			for (int x = 0; x < vertices_per_side; ++x) {
				const int gx = sample_start.x + x * stride;
				const Vector2i fine_sample = to_fine(Vector2i(gx, gz));
				const Vector2i local = fine_sample - patch_start;
				const bool on_cell_edge = x == 0 || x == segments || z == 0 || z == segments;
				Vector3 shading_normal = CrimsonTerrainMeshGeometry::coarse_sample_normal(Vector2i(gx, gz), Vector2i(width, depth), fine_step,
						coarse_height, map_axis, landscape_quad_diagonal, inactive, coarse_segments_per_cell);
				if (on_cell_edge) {
					shading_normal = _edge_normal(fine_sample, shading_normal);
				}
				Color paint;
				if (paint_color) {
					const Vector2i point = fine_sample * PAINT_SEGMENTS / edge_segments_per_cell;
					paint = on_cell_edge ? _edge_paint(fine_sample) :
										   Terrain::get_filtered_paint_vertex_color(paint_weights, point, PAINT_SEGMENTS * stride / coarse_segments_per_cell / 2, paint_sample_limit);
				}
				put_vertex(Vector3(local.x * fine_step, samples[gz * width + gx], local.y * fine_step),
						shading_normal, paint);
			}
		}

		for (int z = 0; z < segments; ++z) {
			for (int x = 0; x < segments; ++x) {
				// Keep distant gaps proportionate as quads merge at coarser LODs.
				if (!visibility.is_empty()) {
					const Vector2i quad(x * stride, z * stride);
					const Vector2i mask_first = to_fine(quad) * CrimsonTerrainVisibility::SEGMENTS / edge_segments_per_cell;
					const Vector2i mask_end = (to_fine(quad + Vector2i(stride, stride)) - Vector2i(1, 1)) * CrimsonTerrainVisibility::SEGMENTS / edge_segments_per_cell + Vector2i(1, 1);
					if (CrimsonTerrainVisibility::is_region_hidden(visibility, Rect2i(mask_first, mask_end - mask_first))) {
						continue;
					}
				}
				const int nw = base + z * vertices_per_side + x;
				const int ne = nw + 1;
				const int sw = nw + vertices_per_side;
				const int se = sw + 1;
				const bool stitched[EDGE_COUNT] = {
					z == 0 && item.edge_steps[NORTH] < stride,
					x == segments - 1 && item.edge_steps[EAST] < stride,
					z == segments - 1 && item.edge_steps[SOUTH] < stride,
					x == 0 && item.edge_steps[WEST] < stride,
				};
				if (!(stitched[NORTH] || stitched[EAST] || stitched[SOUTH] || stitched[WEST])) {
					put_triangle(nw, ne, landscape_quad_diagonal ? se : sw);
					put_triangle(landscape_quad_diagonal ? nw : ne, se, sw);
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
				const Vector3 center_position = landscape_quad_diagonal ? (vertex[nw] + vertex[se]) * 0.5f : (vertex[nw] + vertex[ne] + vertex[se] + vertex[sw]) * 0.25f;
				const int center = put_vertex(center_position,
						(normal[nw] + normal[ne] + normal[se] + normal[sw]).normalized(), center_paint);
				for (int edge = 0; edge < EDGE_COUNT; ++edge) {
					const int next = (edge + 1) % EDGE_COUNT;
					int previous = corners[edge];
					if (stitched[edge]) {
						const Vector2i border_start = sample_start + corner_samples[edge] * stride;
						const Vector2i direction = corner_samples[next] - corner_samples[edge];
						const Vector2i fine_start = to_fine(border_start);
						const Vector2i fine_length = (to_fine(border_start + direction * stride) - fine_start).abs();
						const int extent = fine_length.x + fine_length.y;
						const bool neighbor_has_detail = item.edge_steps[edge] == 0;
						const int increment = neighbor_has_detail ? 1 : item.edge_steps[edge];
						const int segment_count = neighbor_has_detail ? extent : stride;
						for (int segment = increment; segment < segment_count; segment += increment) {
							const Vector2i coarse = border_start + direction * segment;
							const Vector2i sample = neighbor_has_detail ? fine_start + direction * segment : to_fine(coarse);
							const Vector2i offset = (sample - fine_start).abs();
							const real_t fraction = real_t(offset.x + offset.y) / extent;
							const Vector2i local = sample - patch_start;
							const float height = neighbor_has_detail ? _edge_height(sample) : coarse_height(coarse.x, coarse.y);
							const Color edge_paint = paint_color ? _edge_paint(sample) : Color();
							const Vector3 interpolated_normal = normal[corners[edge]].lerp(normal[corners[next]], fraction).normalized();
							const int added = put_vertex(Vector3(local.x * fine_step, height, local.y * fine_step), _edge_normal(sample, interpolated_normal), edge_paint);
							put_triangle(previous, added, center);
							previous = added;
						}
					}
					put_triangle(previous, corners[next], center);
				}
			}
		}
	}
	if (index_count == 0) {
		if (patch) {
			patch->instance->set_mesh(Ref<Mesh>());
			patch->cells = 0;
			patch->triangles = 0;
			patch->stitched_edges = 0;
		}
		return;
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
	if (const StreamingWorld *world = Object::cast_to<StreamingWorld>(container->get_parent())) {
		if (const Terrain *terrain = world->get_heightfield_terrain()) {
			const Ref<ShaderMaterial> candidate = material->duplicate();
			const Rect2i area(first, end - first);
			const bool near_patch = side == NEAR_PATCH_CELLS;
			const bool target_paint = terrain->configure_named_paint_material(candidate, area, MAX(1, segments), near_patch ? edge_segments_per_cell : 0);
			const bool visibility_mask = CrimsonTerrainVisibility::configure_material(candidate, visibility_vertices, area, edge_segments_per_cell, cell_size);
			if (target_paint || visibility_mask) {
				mesh->surface_set_material(0, candidate);
			}
		}
	}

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
	for (const FractionalCell &cell : fractional_cells) {
		if (cell.instance && cell.instance->is_visible()) {
			++cells;
			++patch_count;
		}
	}
	if (has_fractional_geometry()) {
		triangles = cells * edge_segments_per_cell * edge_segments_per_cell * 2;
	}
	Dictionary diagnostics;
	diagnostics["terrain_lod_ready"] = !heights.is_empty();
	diagnostics["terrain_lod_height_segments_per_cell"] = edge_segments_per_cell;
	diagnostics["terrain_lod_patch_count"] = patch_count;
	diagnostics["terrain_lod_cell_count"] = cells;
	diagnostics["terrain_lod_triangles"] = triangles;
	diagnostics["terrain_lod_fractional"] = has_fractional_geometry();
	diagnostics["terrain_lod_origin_cell"] = origin_cell;
	diagnostics["terrain_lod_stitched_edges"] = stitched_edges;
	diagnostics["terrain_lod_patches_by_level"] = lod_levels;
	return diagnostics;
}
