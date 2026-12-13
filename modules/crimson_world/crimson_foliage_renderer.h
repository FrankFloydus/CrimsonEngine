/**************************************************************************/
/*  crimson_foliage_renderer.h                                           */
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

#include "crimson_foliage_type.h"

#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/variant/typed_array.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/multimesh.h"

class Node3D;
class World3D;

class CrimsonFoliageRenderer {
	struct MeshBatch {
		Ref<MultiMesh> multimesh;
		ObjectID instance;
		Ref<Mesh> mesh;
		Ref<Material> material_override;
		Ref<Material> material_overlay;
	};

	struct TypeBatch {
		LocalVector<MeshBatch> meshes;
		Ref<FoliageType> type;
		PackedVector3Array placements;
		RID collision_body;
		int instance_count = 0;
		int collision_count = 0;
	};

	struct Chunk {
		Vector3 origin;
		HashMap<int, TypeBatch> types;
	};

	HashMap<Vector2i, Chunk> chunks;
	HashMap<ObjectID, Ref<CapsuleShape3D>> collision_shapes;
	Vector3 origin_offset;
	int instance_count = 0;
	int batch_count = 0;
	int collision_count = 0;

	Transform3D _get_chunk_transform(const Node3D &p_owner, const Vector3 &p_chunk_origin) const;
	void _sync_type(Node3D &p_owner, const Ref<World3D> &p_world, const Vector3 &p_chunk_origin, const Ref<FoliageType> &p_type, const PackedVector3Array &p_placements, const Dictionary &p_transforms, const Basis &p_transform_basis, TypeBatch &r_batch);
	void _sync_collision(Node3D &p_owner, const Ref<World3D> &p_world, const Transform3D &p_chunk_transform, const LocalVector<Transform3D> &p_transforms, const FoliageType &p_type, TypeBatch &r_batch);
	void _free_mesh(MeshBatch &r_batch);
	void _free_collision(TypeBatch &r_batch);
	void _free_type(TypeBatch &r_batch);

public:
	static constexpr int PLACEMENT_STRIDE = 3;
	static constexpr int MAX_PLACEMENT_TRANSFORM_ID = 0xffffff;
	static int get_placement_transform_id(const Vector3 &p_record_data);
	static Transform3D make_placement_transform(const FoliageType &p_type, const Vector3 &p_anchor, const Vector3 &p_normal, const Vector3 &p_record_data,
			const Dictionary &p_transforms, const Basis &p_transform_basis = Basis());

	CrimsonFoliageRenderer() = default;
	CrimsonFoliageRenderer(const CrimsonFoliageRenderer &) = delete;
	CrimsonFoliageRenderer &operator=(const CrimsonFoliageRenderer &) = delete;
	~CrimsonFoliageRenderer();

	void sync_chunk(Node3D &p_owner, Vector2i p_chunk, real_t p_chunk_size, const Dictionary &p_buckets, const TypedArray<FoliageType> &p_types, const Dictionary &p_transforms, bool p_force_update = false, const Basis &p_transform_basis = Basis());
	void update_transform(const Node3D &p_owner);
	void set_origin_offset(const Node3D &p_owner, const Vector3 &p_local_offset);
	void clear();

#ifdef TOOLS_ENABLED
	using EditorSelectionKeys = HashMap<Vector4, Vector3>;
	using EditorSelectionTypes = HashMap<int, EditorSelectionKeys>;
	using EditorSelectionChunks = HashMap<Vector2i, EditorSelectionTypes>;

	struct DragPreviewBatch {
		ObjectID original_node;
		Ref<MultiMesh> original_mesh;
		Ref<MultiMesh> stationary_mesh;
	};

	void create_drag_preview(const EditorSelectionChunks &p_selection, const Dictionary &p_transforms, const Basis &p_attachment_basis,
			bool p_mesh_receiver, Node3D &p_group, LocalVector<DragPreviewBatch> &r_batches) const;
	static void restore_drag_preview(const LocalVector<DragPreviewBatch> &p_batches);
#endif

	int get_batch_count() const { return batch_count; }
	int get_chunk_count() const { return chunks.size(); }
	int get_instance_count() const { return instance_count; }
	int get_collision_instance_count() const { return collision_count; }
};
