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

	Node3D *container = nullptr;
	Ref<ShaderMaterial> material;
	Vector2i cell_count;
	Vector2i origin_cell;
	Vector2i center_cell;
	int cell_size = 0;
	PackedFloat32Array heights;
	PackedFloat32Array horizontal_edges;
	PackedFloat32Array vertical_edges;
	Dictionary paint_weights;
	HashSet<Vector2i> detailed_cells;
	Vector<int> cell_strides;
	HashMap<Vector3i, Patch> patches;
	bool partition_dirty = false;

	int _stride_at(Vector2i p_cell) const;
	void _collect_leaves(Vector2i p_first, int p_side, Vector<int> &r_strides, HashSet<Vector3i> &r_leaves) const;
	void _mark_leaf(Vector2i p_cell, HashSet<Vector3i> &r_dirty) const;
	void _rebuild_patch(Vector3i p_patch);
	float _edge_height(Vector2i p_sample) const;

public:
	StreamingWorldTerrainLOD();
	~StreamingWorldTerrainLOD();

	bool setup(Node3D *p_parent, const String &p_lod_path, Vector2i p_cell_count, int p_cell_size, Vector2i p_origin, const Ref<ShaderMaterial> &p_material);
	void set_detailed(Vector2i p_cell, bool p_enabled);
	void update();
	void set_origin(Vector2i p_origin);
	void set_center(Vector2i p_center);
	void clear();
	Dictionary get_diagnostics() const;
};
