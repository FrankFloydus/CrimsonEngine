#pragma once

#ifdef TOOLS_ENABLED

#include "core/math/rect2i.h"
#include "core/math/vector3i.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/templates/list.h"
#include "core/variant/variant.h"
#include "servers/rendering/independent_buffer_readback.h"

// Composed heights visible to a Combined Flatten pick. Rendering, collision and
// Undo continue to use the authoritative terrain data.
class CrimsonTerrainHeightPublication {
	struct Block {
		PackedFloat32Array visible;
		int pending = 0;
	};

	struct Revision {
		Vector<Vector2i> blocks;
		int byte_count = 0;
		Ref<IndependentBufferReadback> readback;
	};

	struct Page {
		HashMap<Vector2i, Block> blocks;
		HashMap<Vector2i, PackedFloat32Array> captured;
		List<Revision> revisions;
	};

	static constexpr int BLOCK_SIDE = 32;
	Vector2i cell_count;
	Vector2i sample_size;
	int component_quads = 0;
	int components_per_page = 0;
	Rect2i bulk_atlas_cells;
	HashSet<Vector2i> independent_cells;
	HashMap<Vector3i, Page> pages;
	HashSet<Vector3i> captured_pages;

	Rect2i _page_samples(const Vector3i &p_page) const;
	Rect2i _block_samples(const Rect2i &p_page_samples, const Vector2i &p_block) const;
	PackedFloat32Array _copy_block(const PackedFloat32Array &p_heights, const Rect2i &p_bounds) const;
	void _retain_block(Page &r_page, Vector2i p_block, const PackedFloat32Array &p_current);
	void _release_block(Page &r_page, Vector2i p_block);

public:
	static int get_components_per_page(int p_quads_per_section, int p_sections_per_component);
	void configure(Vector2i p_count, int p_quads, int p_per_page, const Rect2i &p_bulk_atlas_cells, const HashSet<Vector2i> &p_independent_cells = {});
	bool is_configured(Vector2i p_count, int p_quads, int p_per_page, const Rect2i &p_bulk_atlas_cells) const;
	void clear();
	bool has_captured() const { return !captured_pages.is_empty(); }
	bool has_pending() const;
	Vector3i page_for_component(Vector2i p_cell) const;
	void capture(Vector3i p_page, const Rect2i &p_region, const PackedFloat32Array &p_heights);
	Vector<Ref<IndependentBufferReadback>> submit(const PackedFloat32Array &p_heights);
	Vector<Vector3i> pending_pages() const;
	Vector<Ref<IndependentBufferReadback>> pending_readbacks(Vector3i p_page) const;
	void publish_staged(Vector3i p_page);
	bool try_read(Vector3i p_page, Vector2i p_sample, float &r_height) const;
};

#endif // TOOLS_ENABLED
