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

#include "crimson_terrain_mesh_geometry.h"

#ifdef TOOLS_ENABLED
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/math/geometry_3d.h"
#include "core/object/callable_mp.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

namespace {
constexpr int MAX_BRUSH_PREVIEWS = 24;
constexpr int EDITOR_VIEW_DETAIL_RADIUS = 2;
constexpr int EDITOR_CAMERA_DETAIL_RADIUS = 1;

const Vector2i EDGE_NEIGHBORS[] = { Vector2i(0, -1), Vector2i(1, 0), Vector2i(0, 1), Vector2i(-1, 0) };
const Vector2i QUAD_CORNERS[] = { Vector2i(0, 0), Vector2i(1, 0), Vector2i(1, 1), Vector2i(0, 1) };

int overview_quad_edges(Vector2i p_in_cell, int p_segments) {
	const int last = p_segments - 1;
	return int(p_in_cell.y == 0) | (int(p_in_cell.x == last) << 1) | (int(p_in_cell.y == last) << 2) | (int(p_in_cell.x == 0) << 3);
}

// Fan triangles share every authored edge sample with a detailed component.
// Keep corners ordered clockwise for rendering and the CPU viewport pick.
template <typename Vertex, typename AddVertex, typename Triangle>
void stitch_overview_quad(Vector2i p_quad_start, Vector2i p_size, int p_edges, const Vertex (&p_corners)[4], Vertex p_center,
		const AddVertex &p_add_vertex, const Triangle &p_triangle) {
	for (int edge = 0; edge < 4; ++edge) {
		const int next = (edge + 1) & 3;
		Vertex previous = p_corners[edge];
		if ((p_edges & (1 << edge)) != 0) {
			const Vector2i start = p_quad_start + QUAD_CORNERS[edge] * p_size;
			const Vector2i direction = QUAD_CORNERS[next] - QUAD_CORNERS[edge];
			const int length = (edge & 1) == 0 ? p_size.x : p_size.y;
			for (int i = 1; i < length; ++i) {
				const Vertex current = p_add_vertex(start + direction * i);
				p_triangle(previous, current, p_center);
				previous = current;
			}
		}
		p_triangle(previous, p_corners[next], p_center);
	}
}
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
	_set_water_view_processing();
	if (!_has_height_data()) {
		return;
	}
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		_refresh_preview_cell(entry.key);
	}
	if (show_terrain_overview) {
		_queue_overview_update(Rect2i(Vector2i(), cell_count));
	} else {
		_set_editor_view_detail_regions(Rect2i(), Rect2i());
		_clear_overview();
	}
#endif
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::_update_editor_view_detail() {
	if (!show_terrain_overview || !_has_height_data() || !is_visible_in_tree()) {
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
	Node3DEditorViewport *viewport = editor->get_last_used_viewport();
	if (!viewport || !viewport->is_visible_in_tree()) {
		return;
	}
	const Rect2i bounds(Vector2i(), cell_count);
	const auto get_detail_region = [&](const Vector3 &p_world_point, int p_radius) {
		const Vector3 point = to_local(p_world_point);
		if (!point.is_finite()) {
			return Rect2i();
		}
		const Vector2i radius(p_radius, p_radius);
		const Vector2i center = Vector2i((Vector2(point.x, point.z) / cell_size).floor());
		return Rect2i(center - radius, radius * 2 + Vector2i(1, 1)).intersection(bounds);
	};

	// Orbit focus and camera can be far apart, especially in freelook or a low-angle view.
	const View3DController::Cursor &cursor = viewport->get_controller()->cursor;
	const Rect2i focus_region = get_detail_region(Vector3(cursor.pos_x, cursor.pos_y, cursor.pos_z), EDITOR_VIEW_DETAIL_RADIUS);
	const Camera3D *camera = viewport->get_camera_3d();
	const Rect2i camera_region = camera ? get_detail_region(camera->get_camera_transform().origin, EDITOR_CAMERA_DETAIL_RADIUS) : Rect2i();
	_set_editor_view_detail_regions(focus_region, camera_region);
}

bool CrimsonTerrain::_is_editor_view_detail_cell(Vector2i p_cell) const {
	return editor_view_detail_region.has_point(p_cell) || editor_camera_detail_region.has_point(p_cell);
}

void CrimsonTerrain::_set_editor_view_detail_regions(const Rect2i &p_focus_region, const Rect2i &p_camera_region) {
	if (editor_view_detail_region == p_focus_region && editor_camera_detail_region == p_camera_region) {
		return;
	}
	editor_view_detail_region = p_focus_region;
	editor_camera_detail_region = p_camera_region;
	Vector<Vector2i> obsolete;
	for (const Vector2i &cell : editor_view_preview_cells) {
		if (!_is_editor_view_detail_cell(cell)) {
			obsolete.push_back(cell);
		}
	}
	for (const Vector2i &cell : obsolete) {
		_remove_cell_preview(cell);
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
	}

	bool changed = !obsolete.is_empty();
	for (const Rect2i &region : { p_focus_region, p_camera_region }) {
		const Vector2i end = region.get_end();
		for (int z = region.position.y; z < end.y; ++z) {
			for (int x = region.position.x; x < end.x; ++x) {
				const Vector2i cell(x, z);
				if (!has_terrain_component(cell) || preview_cells.has(cell) || hidden_overview_cells.has(cell)) {
					continue;
				}
				_refresh_preview_cell(cell);
				editor_view_preview_cells.insert(cell);
				_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
				changed = true;
			}
		}
	}
	if (changed) {
		if (StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent())) {
			world->emit_signal(SNAME("world_cells_changed"));
		}
	}
}

int CrimsonTerrain::_get_overview_stitch_neighbors(Vector2i p_cell) const {
	int mask = 0;
	for (int edge = 0; edge < 4; ++edge) {
		if (is_cell_preview_visible(p_cell + EDGE_NEIGHBORS[edge])) {
			mask |= 1 << edge;
		}
	}
	return mask;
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
	const int segments = CrimsonTerrainMeshGeometry::coarse_quad_count(height_segments_per_cell);
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector2i count = cell_count * segments;
	const auto map_axis = [&](int p_index) { return CrimsonTerrainMeshGeometry::map_coarse_sample(p_index, height_segments_per_cell, segments); };
	const Vector2 start = origin + direction * entry;
	const Vector2i initial(CrimsonTerrainMeshGeometry::find_coarse_quad(MAX(start.x / step, real_t(0.0)), height_segments_per_cell, segments),
			CrimsonTerrainMeshGeometry::find_coarse_quad(MAX(start.y / step, real_t(0.0)), height_segments_per_cell, segments));
	Vector2i quad = initial.clamp(Vector2i(), count - Vector2i(1, 1));
	const Vector2i offset(int(SIGN(direction.x)), int(SIGN(direction.y)));
	const int width = _sample_width();
	const float *samples = heights.ptr();
	while (Rect2i(Vector2i(), count).has_point(quad) && entry <= end) {
		const Vector2i first(map_axis(quad.x), map_axis(quad.y));
		const Vector2i last(map_axis(quad.x + 1), map_axis(quad.y + 1));
		const real_t next_x = offset.x == 0 ? real_t(Math::INF) : (((offset.x > 0 ? last.x : first.x) * step) - origin.x) / direction.x;
		const real_t next_z = offset.y == 0 ? real_t(Math::INF) : (((offset.y > 0 ? last.y : first.y) * step) - origin.y) / direction.y;
		const real_t next = MIN(next_x, next_z);
		const Vector2i cell = quad / segments;
		if (is_editor_terrain_component_loaded(cell) && !preview_cells.has(cell) &&
				!is_height_visibility_region_hidden(Rect2i(first, last - first))) {
			const auto sample_vertex = [&](Vector2i p_sample) {
				return Vector3(p_sample.x * step, samples[p_sample.y * width + p_sample.x], p_sample.y * step);
			};
			const Vector3 northwest = sample_vertex(first);
			const Vector3 northeast = sample_vertex(Vector2i(last.x, first.y));
			const Vector3 southwest = sample_vertex(Vector2i(first.x, last.y));
			const Vector3 southeast = sample_vertex(last);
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
			const int stitches = overview_quad_edges(quad % segments, segments) & _get_overview_stitch_neighbors(cell);
			if (stitches != 0) {
				const Vector3 corners[] = { northwest, northeast, southeast, southwest };
				const Vector3 center = landscape_quad_diagonal ? (northwest + southeast) * 0.5f : (northeast + southwest) * 0.5f;
				stitch_overview_quad(first, last - first, stitches, corners, center, sample_vertex, intersect);
			} else {
				intersect(northwest, northeast, landscape_quad_diagonal ? southeast : southwest);
				intersect(landscape_quad_diagonal ? northwest : northeast, southeast, southwest);
			}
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
	const Vector2 padding(p_radius, p_radius);
	const Vector2i first = Vector2i(((center - padding) / cell_size).floor()).clamp(Vector2i(), cell_count - Vector2i(1, 1));
	const Vector2i last = Vector2i(((center + padding) / cell_size).floor()).clamp(Vector2i(), cell_count - Vector2i(1, 1));
	struct PreviewCandidate {
		Vector2i cell;
		real_t distance;
		bool operator<(const PreviewCandidate &p_other) const { return distance < p_other.distance; }
	};
	Vector<PreviewCandidate> candidates;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i cell(x, z);
			const Vector2 corner = Vector2(cell) * cell_size;
			const Vector2 nearest = center.clamp(corner, corner + Vector2(cell_size, cell_size));
			if (has_terrain_component(cell) && !hidden_overview_cells.has(cell) && center.distance_squared_to(nearest) <= p_radius * p_radius) {
				candidates.push_back({ cell, center.distance_squared_to(corner + Vector2(cell_size, cell_size) * 0.5) });
			}
		}
	}
	candidates.sort();
	bool changed = false;
	for (int i = MIN(int(candidates.size()), MAX_BRUSH_PREVIEWS) - 1; i >= 0; --i) {
		const Vector2i cell = candidates[i].cell;
		if (preview_cells.has(cell)) {
			// Keep recently brushed cells in detail, without affecting manually loaded cells.
			if (brush_preview_cells.erase(cell)) {
				brush_preview_cells.push_back(cell);
			}
			continue;
		}
		if (brush_preview_cells.size() == MAX_BRUSH_PREVIEWS) {
			const Vector2i oldest = brush_preview_cells[0];
			if (_is_editor_view_detail_cell(oldest)) {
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
	if (changed) {
		if (StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent())) {
			world->emit_signal(SNAME("world_cells_changed"));
		}
	}
	return changed;
}

void CrimsonTerrain::_queue_overview_update(const Rect2i &p_cells) {
	if (!show_terrain_overview || !Engine::get_singleton()->is_editor_hint() || !is_inside_tree() || !p_cells.has_area()) {
		return;
	}
	// A change in detail on a patch boundary also changes its neighbor's seam.
	const Rect2i expanded(p_cells.position - Vector2i(1, 1), p_cells.size + Vector2i(2, 2));
	const Rect2i cells = expanded.intersection(Rect2i(Vector2i(), cell_count));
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
	struct OverviewCell {
		Vector2i position;
		int stitch_neighbors = 0;
	};
	Vector<OverviewCell> cells;
	int stitched_edges = 0;
	for (int z = first.y; z < end.y; ++z) {
		for (int x = first.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (is_editor_terrain_component_loaded(cell) && !preview_cells.has(cell)) {
				const int neighbors = _get_overview_stitch_neighbors(cell);
				for (int edge = 0; edge < 4; ++edge) {
					stitched_edges += int((neighbors & (1 << edge)) != 0);
				}
				cells.push_back({ cell, neighbors });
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

	const int segments = CrimsonTerrainMeshGeometry::coarse_quad_count(height_segments_per_cell);
	const int max_stride = (height_segments_per_cell + segments - 1) / segments;
	const int side = segments + 1;
	const int vertex_count = side * side;
	const int index_count = segments * segments * 6;
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const int width = _sample_width();
	const int depth = _sample_depth();
	const float *sample = heights.ptr();
	const HashSet<Vector2i> *inactive = inactive_terrain_components.is_empty() ? nullptr : &inactive_terrain_components;
	const auto map_axis = [&](int p_index) { return CrimsonTerrainMeshGeometry::map_coarse_sample(p_index, height_segments_per_cell, segments); };
	const auto coarse_sample = [&](int x, int z) { return sample[map_axis(z) * width + map_axis(x)]; };
	const Vector2i coarse_grid_size = cell_count * segments + Vector2i(1, 1);

	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	PackedColorArray paint_colors;
	const int stitched_quads = stitched_edges * segments;
	vertices.resize(cells.size() * vertex_count + stitched_quads * max_stride);
	normals.resize(vertices.size());
	uvs.resize(vertices.size());
	if (!paint_weights.is_empty()) {
		paint_colors.resize(vertices.size());
	}
	indices.resize(cells.size() * index_count + stitched_quads * 3 * (max_stride + 1));
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *paint_color = paint_colors.is_empty() ? nullptr : paint_colors.ptrw();
	int32_t *index = indices.ptrw();

	int next_vertex = 0;
	const auto put_vertex = [&](Vector3 p_position, Vector3 p_normal, Color p_paint) {
		const int at = next_vertex++;
		vertex[at] = p_position;
		normal[at] = p_normal;
		uv[at] = Vector2(p_position.x, p_position.z);
		if (paint_color) {
			paint_color[at] = p_paint;
		}
		return at;
	};
	const auto put_triangle = [&](int p_first, int p_second, int p_third) {
		*index++ = p_first;
		*index++ = p_second;
		*index++ = p_third;
	};
	for (const OverviewCell &cell : cells) {
		const Vector2i start = cell.position * segments;
		const int offset = next_vertex;
		for (int z = 0; z < side; ++z) {
			const int gz = map_axis(start.y + z);
			for (int x = 0; x < side; ++x) {
				const int gx = map_axis(start.x + x);
				const bool on_cell_edge = x == 0 || x == side - 1 || z == 0 || z == side - 1;
				const Vector3 shading_normal = on_cell_edge ?
						CrimsonTerrainMeshGeometry::sample_normal(sample, width, depth, gx, gz, 1, step, landscape_quad_diagonal, inactive, height_segments_per_cell) :
						CrimsonTerrainMeshGeometry::coarse_sample_normal(start + Vector2i(x, z), coarse_grid_size, step, coarse_sample, map_axis, landscape_quad_diagonal, inactive, segments);
				Color paint;
				if (paint_color) {
					const Vector2 point = Vector2(gx, gz) * (real_t(SEGMENTS_PER_CELL) / height_segments_per_cell);
					paint = on_cell_edge ? _get_coarse_paint_color(point) : get_filtered_paint_vertex_color(paint_weights, Vector2i(point), (SEGMENTS_PER_CELL / segments) / 2, Vector2i(_paint_sample_width() - 1, _paint_sample_depth() - 1));
				}
				put_vertex(Vector3(gx * step, sample[gz * width + gx], gz * step), shading_normal, paint);
			}
		}

		for (int z = 0; z < segments; ++z) {
			for (int x = 0; x < segments; ++x) {
				const Vector2i quad(map_axis(start.x + x), map_axis(start.y + z));
				const Vector2i end_sample(map_axis(start.x + x + 1), map_axis(start.y + z + 1));
				const Vector2i size = end_sample - quad;
				if (is_height_visibility_region_hidden(Rect2i(quad, size), false)) {
					continue;
				}
				const int northwest = offset + z * side + x;
				const int northeast = northwest + 1;
				const int southwest = northwest + side;
				const int southeast = southwest + 1;
				const int stitches = overview_quad_edges(Vector2i(x, z), segments) & cell.stitch_neighbors;
				if (stitches == 0) {
					CrimsonTerrainMeshGeometry::write_quad(index, northwest, northeast, southwest, southeast, landscape_quad_diagonal);
					continue;
				}
				const int corners[] = { northwest, northeast, southeast, southwest };
				const int a = landscape_quad_diagonal ? northwest : northeast;
				const int b = landscape_quad_diagonal ? southeast : southwest;
				const int center = put_vertex((vertex[a] + vertex[b]) * 0.5f, (normal[a] + normal[b]).normalized(), paint_color ? (paint_color[a] + paint_color[b]) * 0.5f : Color());
				stitch_overview_quad(quad, size, stitches, corners, center, [&](Vector2i p_sample) {
					const Vector3 position(p_sample.x * step, sample[p_sample.y * width + p_sample.x], p_sample.y * step);
					const Vector3 shading_normal = CrimsonTerrainMeshGeometry::sample_normal(sample, width, depth, p_sample.x, p_sample.y, 1, step, landscape_quad_diagonal, inactive, height_segments_per_cell);
					const Color paint = paint_color ? _get_coarse_paint_color(Vector2(p_sample) * (real_t(SEGMENTS_PER_CELL) / height_segments_per_cell)) : Color();
					return put_vertex(position, shading_normal, paint);
				}, put_triangle);
			}
		}
	}
	indices.resize(index - indices.ptr());
	vertices.resize(next_vertex);
	normals.resize(next_vertex);
	uvs.resize(next_vertex);
	if (paint_color) {
		paint_colors.resize(next_vertex);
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
	if (indices.is_empty()) {
		if (instance) {
			instance->set_mesh(Ref<ArrayMesh>());
		}
		return;
	}
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	mesh->surface_set_material(0, _get_ground_material());
	const Ref<ShaderMaterial> target_material = _get_ground_material()->duplicate();
	const Rect2i area(first, end - first);
	const bool target_paint = configure_named_paint_material(target_material, area, segments);
	const bool visibility_mask = configure_height_visibility_material(target_material, area);
	if (target_paint || visibility_mask) {
		mesh->surface_set_material(0, target_material);
	}

	if (!instance) {
		instance = memnew(MeshInstance3D);
		instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		terrain_overview->add_child(instance, false, INTERNAL_MODE_BACK);
		overview_patches.insert(p_patch, instance);
	}
	instance->set_mesh(mesh);
	_apply_landscape_visualization(instance, area, segments);
}
#endif
