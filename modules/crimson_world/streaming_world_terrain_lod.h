/**************************************************************************/
/*  streaming_world_terrain_lod.h                                       */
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

#pragma once

#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/variant/dictionary.h"
#include "scene/3d/node_3d.h"

class Image;
class ImageTexture;
class ArrayMesh;
class Terrain;
class MeshInstance3D;
class ShaderMaterial;

class StreamingWorldTerrainLOD {
	static constexpr int NEAR_PATCH_CELLS = 4;
	static constexpr int ROOT_PATCH_CELLS = 32;

	struct Patch {
		MeshInstance3D *instance = nullptr;
		int cells = 0;
		int triangles = 0;
		int stitched_edges = 0;
	};

	struct FractionalCell {
		Ref<Image> heightmap;
		Ref<Image> slope;
		Ref<Image> paint;
		Ref<ImageTexture> texture;
		Vector2 height_bounds;
		MeshInstance3D *instance = nullptr;
	};

	Node3D *container = nullptr;
	Ref<ShaderMaterial> material;
	Vector2i cell_count;
	Vector2i origin_cell;
	Vector2i center_cell;
	int cell_size = 0;
	int edge_segments_per_cell = 0;
	int coarse_segments_per_cell = 0;
	bool landscape_quad_diagonal = false;
	PackedFloat32Array heights;
	PackedFloat32Array horizontal_edges;
	PackedFloat32Array vertical_edges;
	PackedVector3Array horizontal_edge_normals;
	PackedVector3Array vertical_edge_normals;
	PackedByteArray horizontal_slope_edges;
	PackedByteArray vertical_slope_edges;
	Dictionary paint_weights;
	Dictionary height_visibility;
	Dictionary visibility_vertices;
	HashSet<Vector2i> inactive_components;
	HashSet<Vector2i> detailed_cells;
	Vector<int> cell_strides;
	HashMap<Vector3i, Patch> patches;
	Vector<FractionalCell> fractional_cells;
	Ref<ArrayMesh> fractional_grid;
	bool partition_dirty = false;
#ifdef TOOLS_ENABLED
	HashSet<Vector3i> edited_patches;
	void _mark_edited_patches(Vector2i p_cell);
#endif

	int _stride_at(Vector2i p_cell) const;
	void _collect_leaves(Vector2i p_first, int p_side, Vector<int> &r_strides, HashSet<Vector3i> &r_leaves) const;
	void _mark_leaf(Vector2i p_cell, HashSet<Vector3i> &r_dirty) const;
	void _rebuild_patch(Vector3i p_patch);
	float _edge_height(Vector2i p_sample) const;
	Vector3 _edge_normal(Vector2i p_sample, const Vector3 &p_fallback) const;
	Color _edge_paint(Vector2i p_sample) const;
	void _load_fractional_data(const Ref<Image> &p_image);
	void _update_fractional_geometry();
	bool _bind_fractional_geometry(const Ref<ShaderMaterial> &p_material, Vector2i p_cell, bool p_proxy);

public:
	StreamingWorldTerrainLOD();
	~StreamingWorldTerrainLOD();

	bool setup(Node3D *p_parent, const String &p_lod_path, Vector2i p_cell_count, int p_cell_size, Vector2i p_origin, const Ref<ShaderMaterial> &p_material);
	void set_detailed(Vector2i p_cell, bool p_enabled);
	void update();
	void set_origin(Vector2i p_origin);
	void set_center(Vector2i p_center);
	void clear();
	bool has_fractional_geometry() const { return fractional_grid.is_valid(); }
	bool configure_fractional_material(const Ref<ShaderMaterial> &p_material, Vector2i p_cell, bool p_proxy = false);
#ifdef TOOLS_ENABLED
	void collect_kit_ground_materials(Vector<Ref<ShaderMaterial>> &r_materials) const;
	void flush_edits();
	void refresh_sculpt_cell(Vector2i p_cell, const Terrain &p_terrain, const Ref<ArrayMesh> &p_mesh, const HashMap<Vector2i, Ref<ShaderMaterial>> &p_detail_materials);
	void refresh_paint_cell(Vector2i p_cell, const Terrain &p_terrain, const Ref<Image> &p_mask, const Dictionary &p_weights, const Ref<ShaderMaterial> &p_detail_material);
#endif
	void refresh_fractional_ground_materials(const Terrain &p_terrain) const;
	Ref<Image> match_auto_slope_edges(const Ref<Image> &p_mask, Vector2i p_cell) const;
	const Dictionary &get_runtime_height_visibility() const { return height_visibility; }
	const Dictionary &get_runtime_visibility_vertices() const { return visibility_vertices; }
	int get_height_segments_per_cell() const { return edge_segments_per_cell; }
	Dictionary get_diagnostics() const;
};
