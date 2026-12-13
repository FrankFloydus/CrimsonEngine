#pragma once

#include "crimson_foliage_renderer.h"

#include "core/math/transform_3d.h"
#include "scene/3d/node_3d.h"

class MeshInstance3D;

// One internal node per receiver keeps its render batches and physics bodies
// in the same world and visibility hierarchy as the mesh they are painted on.
class FoliageAttachment : public Node3D {
	GDCLASS(FoliageAttachment, Node3D);

	struct ChunkCache {
		Dictionary source;
		Dictionary converted;
	};

	Dictionary chunks;
	Dictionary authored_transforms;
	TypedArray<FoliageType> types;
	real_t chunk_size = 0;
	CrimsonFoliageRenderer renderer;
	HashMap<Vector2i, ChunkCache> chunk_cache;
	Basis receiver_to_attachment;
	Transform3D rendered_transform;
	bool has_render_frame = false;

	void _clear_render_state();
	void _synchronize(bool p_placements_changed, bool p_force_update = false);
	Dictionary _convert_chunk(ChunkCache &r_cache, const Dictionary &p_buckets, const Basis &p_normal_basis, bool p_basis_changed);

protected:
	static void _bind_methods() {}
	void _notification(int p_what);

public:
	FoliageAttachment();

	void sync(MeshInstance3D &p_receiver, const Dictionary &p_chunks, real_t p_chunk_size, const TypedArray<FoliageType> &p_types, const Dictionary &p_transforms, bool p_force_update = false);
#ifdef TOOLS_ENABLED
	void create_drag_preview(const CrimsonFoliageRenderer::EditorSelectionChunks &p_selection, Node3D &p_group,
			LocalVector<CrimsonFoliageRenderer::DragPreviewBatch> &r_batches) const {
		renderer.create_drag_preview(p_selection, authored_transforms, receiver_to_attachment, true, p_group, r_batches);
	}
#endif
	int get_instance_count() const { return renderer.get_instance_count(); }
	int get_batch_count() const { return renderer.get_batch_count(); }
	int get_chunk_count() const { return renderer.get_chunk_count(); }
	int get_collision_instance_count() const { return renderer.get_collision_instance_count(); }
};
