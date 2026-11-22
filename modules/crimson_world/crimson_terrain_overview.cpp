/**************************************************************************/
/*  crimson_terrain_overview.cpp                                         */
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

#include "crimson_terrain.h"

#ifdef TOOLS_ENABLED
#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

namespace {
constexpr int OVERVIEW_PATCH_CELLS = 8;
constexpr int OVERVIEW_SEGMENTS_PER_CELL = 8;
} // namespace
#endif

void CrimsonTerrain::set_show_terrain_overview(bool p_enabled) {
	if (show_terrain_overview == p_enabled) {
		return;
	}
	show_terrain_overview = p_enabled;

#ifdef TOOLS_ENABLED
	if (!Engine::get_singleton()->is_editor_hint() || !is_inside_tree() || !_has_height_data()) {
		return;
	}
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		_refresh_preview_cell(entry.key);
	}
	if (show_terrain_overview) {
		_queue_overview_update(Rect2i(Vector2i(), cell_count));
	} else {
		_clear_overview();
	}
#endif
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::_queue_overview_update(const Rect2i &p_cells) {
	if (!show_terrain_overview || !Engine::get_singleton()->is_editor_hint() || !is_inside_tree()) {
		return;
	}
	const Rect2i cells = p_cells.intersection(Rect2i(Vector2i(), cell_count));
	if (!cells.has_area()) {
		return;
	}
	const Vector2i first = cells.position / OVERVIEW_PATCH_CELLS;
	const Vector2i last = (cells.get_end() - Vector2i(1, 1)) / OVERVIEW_PATCH_CELLS;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			dirty_overview_patches.insert(Vector2i(x, z));
		}
	}
	if (!overview_update_queued) {
		overview_update_queued = true;
		callable_mp(this, &CrimsonTerrain::_update_overview).call_deferred();
	}
}

void CrimsonTerrain::_clear_overview() {
	dirty_overview_patches.clear();
	overview_patches.clear();
	if (terrain_overview) {
		remove_child(terrain_overview);
		terrain_overview->queue_free();
		terrain_overview = nullptr;
	}
}

void CrimsonTerrain::_update_overview() {
	overview_update_queued = false;
	if (!show_terrain_overview || !is_inside_tree() || !_has_height_data() || dirty_overview_patches.is_empty()) {
		return;
	}

	if (!terrain_overview) {
		terrain_overview = memnew(Node3D);
		terrain_overview->set_name(SNAME("TerrainOverview"));
		add_child(terrain_overview, false, INTERNAL_MODE_BACK);
	}
	for (const Vector2i &patch : dirty_overview_patches) {
		_rebuild_overview_patch(patch);
	}
	dirty_overview_patches.clear();
}

void CrimsonTerrain::_rebuild_overview_patch(Vector2i p_patch) {
	const Vector2i first = p_patch * OVERVIEW_PATCH_CELLS;
	const Vector2i end = (first + Vector2i(OVERVIEW_PATCH_CELLS, OVERVIEW_PATCH_CELLS)).min(cell_count);
	Vector<Vector2i> cells;
	for (int z = first.y; z < end.y; ++z) {
		for (int x = first.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (!preview_cells.has(cell) && !hidden_overview_cells.has(cell)) {
				cells.push_back(cell);
			}
		}
	}

	MeshInstance3D *const *existing = overview_patches.getptr(p_patch);
	MeshInstance3D *instance = existing ? *existing : nullptr;
	if (cells.is_empty()) {
		if (instance) {
			instance->set_mesh(Ref<ArrayMesh>());
		}
		return;
	}

	constexpr int stride = SEGMENTS_PER_CELL / OVERVIEW_SEGMENTS_PER_CELL;
	constexpr int side = OVERVIEW_SEGMENTS_PER_CELL + 1;
	constexpr int vertex_count = side * side;
	constexpr int index_count = OVERVIEW_SEGMENTS_PER_CELL * OVERVIEW_SEGMENTS_PER_CELL * 6;
	const real_t step = real_t(cell_size) / SEGMENTS_PER_CELL;
	const int width = _sample_width();
	const int depth = _sample_depth();
	const float *sample = heights.ptr();

	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	PackedColorArray paint_colors;
	vertices.resize(cells.size() * vertex_count);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	if (!paint_weights.is_empty()) {
		paint_colors.resize(vertices.size());
	}
	indices.resize(cells.size() * index_count);
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *paint_color = paint_colors.is_empty() ? nullptr : paint_colors.ptrw();
	int32_t *index = indices.ptrw();

	int offset = 0;
	for (const Vector2i &cell : cells) {
		const Vector2i start = cell * SEGMENTS_PER_CELL;
		for (int z = 0; z < side; ++z) {
			const int gz = start.y + z * stride;
			const int north = MAX(gz - stride, 0);
			const int south = MIN(gz + stride, depth - 1);
			for (int x = 0; x < side; ++x) {
				const int gx = start.x + x * stride;
				const int west = MAX(gx - stride, 0);
				const int east = MIN(gx + stride, width - 1);
				const real_t y = sample[gz * width + gx];
				const real_t dx = (sample[gz * width + west] - sample[gz * width + east]) / ((east - west) * step);
				const real_t dz = (sample[north * width + gx] - sample[south * width + gx]) / ((south - north) * step);
				*vertex++ = Vector3(gx * step, y, gz * step);
				*normal++ = Vector3(dx, 1, dz).normalized();
				*uv++ = Vector2(gx * step, gz * step);
				if (paint_color) {
					const Vector2i point(gx, gz);
					const bool on_cell_edge = x == 0 || x == side - 1 || z == 0 || z == side - 1;
					*paint_color++ = on_cell_edge ? get_paint_vertex_color(paint_weights, point) :
												  get_filtered_paint_vertex_color(paint_weights, point, stride / 2, Vector2i(width - 1, depth - 1));
				}
			}
		}

		for (int z = 0; z < OVERVIEW_SEGMENTS_PER_CELL; ++z) {
			for (int x = 0; x < OVERVIEW_SEGMENTS_PER_CELL; ++x) {
				const int northwest = offset + z * side + x;
				const int northeast = northwest + 1;
				const int southwest = northwest + side;
				const int southeast = southwest + 1;
				*index++ = northwest;
				*index++ = northeast;
				*index++ = southwest;
				*index++ = northeast;
				*index++ = southeast;
				*index++ = southwest;
			}
		}
		offset += vertex_count;
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_TEX_UV] = uvs;
	arrays[Mesh::ARRAY_INDEX] = indices;
	if (!paint_colors.is_empty()) {
		arrays[Mesh::ARRAY_COLOR] = paint_colors;
	}

	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	mesh->surface_set_material(0, _get_ground_material());

	if (!instance) {
		instance = memnew(MeshInstance3D);
		instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		terrain_overview->add_child(instance, false, INTERNAL_MODE_BACK);
		overview_patches.insert(p_patch, instance);
	}
	instance->set_mesh(mesh);
}
#endif
