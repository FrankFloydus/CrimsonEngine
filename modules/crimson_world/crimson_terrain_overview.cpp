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
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/math/geometry_3d.h"
#include "core/object/callable_mp.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

namespace {
constexpr int OVERVIEW_PATCH_CELLS = 8;
constexpr int OVERVIEW_SEGMENTS_PER_CELL = 8;
constexpr int MAX_BRUSH_PREVIEWS = 24;
constexpr int EDITOR_VIEW_DETAIL_RADIUS = 2;
} // namespace
#endif

void CrimsonTerrain::set_show_terrain_overview(bool p_enabled) {
	if (show_terrain_overview == p_enabled) {
		return;
	}
	show_terrain_overview = p_enabled;

#ifdef TOOLS_ENABLED
	if (!Engine::get_singleton()->is_editor_hint() || !is_inside_tree()) {
		return;
	}
	set_process_internal(show_terrain_overview);
	if (!_has_height_data()) {
		return;
	}
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		_refresh_preview_cell(entry.key);
	}
	if (show_terrain_overview) {
		_queue_overview_update(Rect2i(Vector2i(), cell_count));
	} else {
		_set_editor_view_detail_region(Rect2i());
		_clear_overview();
	}
#endif
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::_update_editor_view_detail() {
	if (!_has_height_data() || !is_visible_in_tree()) {
		return;
	}
	const Node *edited_root = get_tree()->get_edited_scene_root();
	if (!edited_root || (edited_root != this && !edited_root->is_ancestor_of(this))) {
		return;
	}

	Node3DEditor *editor = Node3DEditor::get_singleton();
	if (!editor || !editor->is_visible_in_tree()) {
		return;
	}
	// The editor restores the orbit focus with the scene's viewport state.
	const View3DController::Cursor &cursor = editor->get_last_used_viewport()->get_controller()->cursor;
	const Vector3 focus = to_local(Vector3(cursor.pos_x, cursor.pos_y, cursor.pos_z));
	if (!focus.is_finite()) {
		return;
	}
	constexpr Vector2i radius(EDITOR_VIEW_DETAIL_RADIUS, EDITOR_VIEW_DETAIL_RADIUS);
	const Vector2i focus_cell = Vector2i((Vector2(focus.x, focus.z) / cell_size).floor());
	const Rect2i detail(focus_cell - radius, radius * 2 + Vector2i(1, 1));
	_set_editor_view_detail_region(detail.intersection(Rect2i(Vector2i(), cell_count)));
}

void CrimsonTerrain::_set_editor_view_detail_region(const Rect2i &p_region) {
	if (editor_view_detail_region == p_region) {
		return;
	}
	editor_view_detail_region = p_region;
	Vector<Vector2i> obsolete;
	for (const Vector2i &cell : editor_view_preview_cells) {
		if (!p_region.has_point(cell)) {
			obsolete.push_back(cell);
		}
	}
	for (const Vector2i &cell : obsolete) {
		_remove_cell_preview(cell);
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
	}

	bool changed = !obsolete.is_empty();
	const Vector2i end = p_region.get_end();
	for (int z = p_region.position.y; z < end.y; ++z) {
		for (int x = p_region.position.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (preview_cells.has(cell) || hidden_overview_cells.has(cell)) {
				continue;
			}
			_refresh_preview_cell(cell);
			editor_view_preview_cells.insert(cell);
			_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
			changed = true;
		}
	}
	if (changed) {
		if (StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent())) {
			world->emit_signal(SNAME("world_cells_changed"));
		}
	}
}

bool CrimsonTerrain::_raycast_overview(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_max_distance, Vector3 &r_hit) const {
	if (!show_terrain_overview || !terrain_overview || !terrain_overview->is_visible_in_tree()) {
		return false;
	}
	const Vector2 origin(p_origin.x, p_origin.z);
	const Vector2 direction(p_direction.x, p_direction.z);
	const Vector2 extent = Vector2(cell_count) * cell_size;
	real_t entry = 0.0;
	real_t end = p_max_distance;
	for (int axis = 0; axis < 2; ++axis) {
		if (direction[axis] == 0.0) {
			if (origin[axis] < 0.0 || origin[axis] > extent[axis]) {
				return false;
			}
			continue;
		}
		const real_t start_edge = -origin[axis] / direction[axis];
		const real_t end_edge = (extent[axis] - origin[axis]) / direction[axis];
		entry = MAX(entry, MIN(start_edge, end_edge));
		end = MIN(end, MAX(start_edge, end_edge));
	}
	if (entry > end) {
		return false;
	}

	// Walk the overview quads front to back, using the same samples and diagonal
	// as the rendered mesh. This also works while overview meshes are rebuilding.
	constexpr int stride = SEGMENTS_PER_CELL / OVERVIEW_SEGMENTS_PER_CELL;
	const real_t step = real_t(cell_size) / OVERVIEW_SEGMENTS_PER_CELL;
	const Vector2i count = cell_count * OVERVIEW_SEGMENTS_PER_CELL;
	const Vector2 start = origin + direction * entry;
	Vector2i quad = Vector2i((start / step).floor()).clamp(Vector2i(), count - Vector2i(1, 1));
	const Vector2i offset(int(SIGN(direction.x)), int(SIGN(direction.y)));
	const int width = _sample_width();
	const float *samples = heights.ptr();
	while (Rect2i(Vector2i(), count).has_point(quad) && entry <= end) {
		const real_t next_x = offset.x == 0 ? real_t(Math::INF) : ((quad.x + (offset.x > 0)) * step - origin.x) / direction.x;
		const real_t next_z = offset.y == 0 ? real_t(Math::INF) : ((quad.y + (offset.y > 0)) * step - origin.y) / direction.y;
		const real_t next = MIN(next_x, next_z);
		const Vector2i cell = quad / OVERVIEW_SEGMENTS_PER_CELL;
		if (!preview_cells.has(cell) && !hidden_overview_cells.has(cell)) {
			const int index = (quad.y * width + quad.x) * stride;
			const real_t x0 = quad.x * step;
			const real_t z0 = quad.y * step;
			const real_t x1 = (quad.x + 1) * step;
			const real_t z1 = (quad.y + 1) * step;
			const Vector3 northwest(x0, samples[index], z0);
			const Vector3 northeast(x1, samples[index + stride], z0);
			const Vector3 southwest(x0, samples[index + stride * width], z1);
			const Vector3 southeast(x1, samples[index + stride * (width + 1)], z1);
			real_t closest = MIN(end, next);
			bool found = false;
			const auto intersect = [&](const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c) {
				Vector3 hit;
				if (Geometry3D::ray_intersects_triangle(p_origin, p_direction, p_a, p_b, p_c, &hit)) {
					const real_t distance = (hit - p_origin).dot(p_direction);
					if (distance >= entry - CMP_EPSILON && distance <= closest + CMP_EPSILON) {
						closest = distance;
						r_hit = hit;
						found = true;
					}
				}
			};
			intersect(northwest, northeast, southwest);
			intersect(northeast, southeast, southwest);
			if (found) {
				return true;
			}
		}
		if (next >= end) {
			break;
		}
		if (next_x <= next_z) {
			quad.x += offset.x;
		}
		if (next_z <= next_x) {
			quad.y += offset.y;
		}
		entry = next;
	}
	return false;
}

bool CrimsonTerrain::ensure_editor_brush_detail(const Vector3 &p_global_hit, real_t p_radius) {
	if (!show_terrain_overview || !_has_height_data()) {
		return false;
	}
	const Vector3 local_hit = to_local(p_global_hit);
	const Vector2 center(local_hit.x, local_hit.z);
	const Vector2i hit_cell = Vector2i((center / cell_size).floor()).clamp(Vector2i(), cell_count - Vector2i(1, 1));
	const Rect2i nearby = Rect2i(hit_cell - Vector2i(1, 1), Vector2i(3, 3)).intersection(Rect2i(Vector2i(), cell_count));
	const Vector2i end = nearby.get_end();
	bool changed = false;
	for (int z = nearby.position.y; z < end.y; ++z) {
		for (int x = nearby.position.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			const Vector2 corner = Vector2(cell) * cell_size;
			const Vector2 nearest = center.clamp(corner, corner + Vector2(cell_size, cell_size));
			if (hidden_overview_cells.has(cell) || center.distance_squared_to(nearest) > p_radius * p_radius) {
				continue;
			}
			if (preview_cells.has(cell)) {
				// Keep recently brushed cells in detail, without affecting manually loaded cells.
				if (brush_preview_cells.erase(cell)) {
					brush_preview_cells.push_back(cell);
				}
				continue;
			}
			if (brush_preview_cells.size() == MAX_BRUSH_PREVIEWS) {
				const Vector2i oldest = brush_preview_cells[0];
				if (editor_view_detail_region.has_point(oldest)) {
					brush_preview_cells.remove_at(0);
					editor_view_preview_cells.insert(oldest);
				} else {
					_remove_cell_preview(oldest);
					_queue_overview_update(Rect2i(oldest, Vector2i(1, 1)));
				}
			}
			_refresh_preview_cell(cell);
			brush_preview_cells.push_back(cell);
			_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
			changed = true;
		}
	}
	if (changed) {
		if (StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent())) {
			world->emit_signal(SNAME("world_cells_changed"));
		}
	}
	return changed;
}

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
					*paint_color++ = on_cell_edge ? get_paint_vertex_color(paint_weights, point) : get_filtered_paint_vertex_color(paint_weights, point, stride / 2, Vector2i(width - 1, depth - 1));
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
