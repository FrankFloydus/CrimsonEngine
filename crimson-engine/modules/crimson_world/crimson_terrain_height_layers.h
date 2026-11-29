#pragma once

#include "core/math/rect2i.h"
#include "core/templates/hash_map.h"
#include "core/variant/variant.h"

#include <functional>

// The height editing sources and their order. Rendering and collision consume
// the composed heightfield, while tools can read an individual layer or a
// prefix of the stack.
class CrimsonTerrainHeightLayers {
public:
	static constexpr int BLOCK_SIZE = 32;
	enum BlendMode {
		ADDITIVE,
		ALPHA_BLEND,
		LEGACY_ALPHA_BLEND,
	};

private:
	struct Block {
		PackedFloat32Array heights;
		// Alpha fraction is packed into the upper 14 bits. The low bits
		// select Lower and Raise independently.
		PackedInt32Array alpha_and_flags;
	};

	struct Layer {
		int64_t id = 0;
		String name;
		float alpha = 1.0f;
		bool visible = true;
		bool locked = false;
		BlendMode blend = ADDITIVE;
		PackedFloat32Array imported;
		HashMap<Vector2i, Block> blocks;
	};

	Vector2i sample_size;
	Vector<Layer> layers;
	int64_t next_id = 1;
	int64_t selected_id = 0;

	int _find(int64_t p_id) const;
	Rect2i _block_bounds(Vector2i p_block) const;
	bool _contains(Rect2i p_rect) const;
	PackedFloat32Array _read(Rect2i p_rect, int p_layer_index, bool p_compose) const;

public:
	bool initialize(Vector2i p_sample_size, const PackedFloat32Array &p_imported);
	int64_t add_layer(const String &p_name, BlendMode p_mode = ADDITIVE);
	bool remove_layer(int64_t p_id);
	bool move_layer(int64_t p_id, int p_destination);
	bool select_layer(int64_t p_id);
	bool set_layer_name(int64_t p_id, const String &p_name);
	bool set_layer_alpha(int64_t p_id, float p_alpha);
	bool set_layer_visible(int64_t p_id, bool p_visible);
	bool set_layer_locked(int64_t p_id, bool p_locked);
	int64_t get_selected_layer() const { return selected_id; }
	bool is_editable(int64_t p_id) const;
	bool is_enabled() const { return !layers.is_empty(); }
	bool has_layer(int64_t p_id) const { return _find(p_id) >= 0; }
	int64_t get_layer_by_blend(BlendMode p_mode) const;
	Array get_layers() const;

	PackedFloat32Array read_layer(int64_t p_id, Rect2i p_rect) const;
	PackedFloat32Array compose(Rect2i p_rect, int64_t p_through_layer = 0) const;
	PackedFloat32Array compose_below(Rect2i p_rect, int64_t p_id) const;
	bool write_layer(int64_t p_id, Rect2i p_rect, const PackedFloat32Array &p_heights, bool p_combined = false, bool p_topology = false);
	bool restore_layer_block(int64_t p_id, Vector2i p_block, const PackedFloat32Array &p_heights);
	Error write_alpha_surface(int64_t p_id, const PackedFloat32Array &p_absolute_surface, bool &r_changed);
	Error replace_legacy_alpha_blocks(int64_t p_id, const Dictionary &p_blocks, bool &r_changed);
	Error remap(Vector2i p_size, const std::function<PackedFloat32Array(const PackedFloat32Array &)> &p_heights, const std::function<Vector2i(Vector2i)> &p_alpha_sample);

	Dictionary serialize() const;
	bool deserialize(const Dictionary &p_data, Vector2i p_expected_size);
};
