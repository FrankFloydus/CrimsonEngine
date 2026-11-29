#pragma once

#include "core/io/image.h"
#include "core/object/gdvirtual.gen.h"
#include "scene/3d/node_3d.h"

class CrimsonTerrainScriptBrush : public Node3D {
	GDCLASS(CrimsonTerrainScriptBrush, Node3D);

	bool enabled = true;
	bool affects_height = true;
	bool affects_weights = false;
	bool affects_visibility = false;
	PackedStringArray weight_targets;
	int64_t height_layer_id = -1;
	bool rebuild_queued = false;
	bool rebuilding = false;
	bool restore_layer_visibility = false;
	PackedFloat32Array last_surface;
	HashMap<StringName, PackedByteArray> last_weight_maps;
	PackedByteArray last_visibility_map;
	PackedByteArray last_visibility_input;
	ObjectID landscape_owner;
	void _queue_editor_rebuild();
	void _rebuild_editor_layer();

protected:
	static void _bind_methods();
	void _notification(int p_what);
	GDVIRTUAL3(_initialize_landscape, Transform3D, Vector2i, Vector2);
	GDVIRTUAL3R(Ref<Image>, _render_landscape_layer, StringName, StringName, Ref<Image>);

public:
	void set_enabled(bool p_enabled);
	bool is_enabled() const { return enabled; }
	void set_affects_height(bool p_enabled);
	bool get_affects_height() const { return affects_height; }
	void set_affects_weights(bool p_enabled);
	bool get_affects_weights() const { return affects_weights; }
	void set_affects_visibility(bool p_enabled);
	bool get_affects_visibility() const { return affects_visibility; }
	void set_weight_targets(const PackedStringArray &p_targets);
	PackedStringArray get_weight_targets() const { return weight_targets; }
	void _set_height_layer_id(int64_t p_id) { height_layer_id = p_id; }
	int64_t _get_height_layer_id() const { return height_layer_id; }
	void _set_restore_layer_visibility(bool p_restore) { restore_layer_visibility = p_restore; }
	bool _get_restore_layer_visibility() const { return restore_layer_visibility; }

	void request_landscape_update();
	void initialize_landscape(const Transform3D &p_terrain, Vector2i p_samples, Vector2 p_spacing);
	bool can_render_target(const StringName &p_target_type, const StringName &p_weight) const;
	Ref<Image> render_landscape_layer(const StringName &p_target_type, const StringName &p_weight, const Ref<Image> &p_combined);
};
