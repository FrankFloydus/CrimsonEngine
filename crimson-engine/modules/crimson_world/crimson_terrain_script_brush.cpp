#include "crimson_terrain_script_brush.h"
#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

#include <cstring>

void CrimsonTerrainScriptBrush::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &CrimsonTerrainScriptBrush::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &CrimsonTerrainScriptBrush::is_enabled);
	ClassDB::bind_method(D_METHOD("set_affects_height", "enabled"), &CrimsonTerrainScriptBrush::set_affects_height);
	ClassDB::bind_method(D_METHOD("get_affects_height"), &CrimsonTerrainScriptBrush::get_affects_height);
	ClassDB::bind_method(D_METHOD("set_affects_weights", "enabled"), &CrimsonTerrainScriptBrush::set_affects_weights);
	ClassDB::bind_method(D_METHOD("get_affects_weights"), &CrimsonTerrainScriptBrush::get_affects_weights);
	ClassDB::bind_method(D_METHOD("set_affects_visibility", "enabled"), &CrimsonTerrainScriptBrush::set_affects_visibility);
	ClassDB::bind_method(D_METHOD("get_affects_visibility"), &CrimsonTerrainScriptBrush::get_affects_visibility);
	ClassDB::bind_method(D_METHOD("set_weight_targets", "targets"), &CrimsonTerrainScriptBrush::set_weight_targets);
	ClassDB::bind_method(D_METHOD("get_weight_targets"), &CrimsonTerrainScriptBrush::get_weight_targets);
	ClassDB::bind_method(D_METHOD("request_landscape_update"), &CrimsonTerrainScriptBrush::request_landscape_update);
	ClassDB::bind_method(D_METHOD("can_render_target", "target_type", "weight_target"), &CrimsonTerrainScriptBrush::can_render_target);
	ClassDB::bind_method(D_METHOD("render_landscape_layer", "target_type", "weight_target", "combined"), &CrimsonTerrainScriptBrush::render_landscape_layer);
	ClassDB::bind_method(D_METHOD("_set_height_layer_id", "id"), &CrimsonTerrainScriptBrush::_set_height_layer_id);
	ClassDB::bind_method(D_METHOD("_get_height_layer_id"), &CrimsonTerrainScriptBrush::_get_height_layer_id);
	ClassDB::bind_method(D_METHOD("_set_restore_layer_visibility", "restore"), &CrimsonTerrainScriptBrush::_set_restore_layer_visibility);
	ClassDB::bind_method(D_METHOD("_get_restore_layer_visibility"), &CrimsonTerrainScriptBrush::_get_restore_layer_visibility);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "affects_height"), "set_affects_height", "get_affects_height");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "affects_weights"), "set_affects_weights", "get_affects_weights");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "weight_targets"), "set_weight_targets", "get_weight_targets");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "affects_visibility"), "set_affects_visibility", "get_affects_visibility");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "_height_layer_id", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_height_layer_id", "_get_height_layer_id");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "_restore_layer_visibility", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_restore_layer_visibility", "_get_restore_layer_visibility");
	ADD_SIGNAL(MethodInfo("landscape_update_requested"));
	GDVIRTUAL_BIND(_initialize_landscape, "terrain_transform", "sample_count", "sample_spacing");
	GDVIRTUAL_BIND(_render_landscape_layer, "target_type", "weight_target", "combined");
}

void CrimsonTerrainScriptBrush::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
		CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(get_parent());
		if (Engine::get_singleton()->is_editor_hint() && terrain) {
			landscape_owner = terrain->get_instance_id();
			const Callable rebuild = callable_mp(this, &CrimsonTerrainScriptBrush::_queue_editor_rebuild);
			if (!terrain->is_connected(SNAME("terrain_cells_changed"), rebuild)) {
				terrain->connect(SNAME("terrain_cells_changed"), rebuild);
				terrain->connect(SNAME("terrain_edited"), rebuild);
			}
			if (!is_connected(SNAME("script_changed"), rebuild)) {
				connect(SNAME("script_changed"), rebuild);
			}
			_queue_editor_rebuild();
		}
	}
	if (p_what == NOTIFICATION_TRANSFORM_CHANGED || p_what == NOTIFICATION_VISIBILITY_CHANGED) {
		request_landscape_update();
	}
	if (p_what == NOTIFICATION_UNPARENTED) {
		CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(landscape_owner);
		if (terrain) {
			const Callable rebuild = callable_mp(this, &CrimsonTerrainScriptBrush::_queue_editor_rebuild);
			if (terrain->is_connected(SNAME("terrain_cells_changed"), rebuild)) {
				terrain->disconnect(SNAME("terrain_cells_changed"), rebuild);
				terrain->disconnect(SNAME("terrain_edited"), rebuild);
			}
			if (terrain->is_inside_tree() && height_layer_id >= 0) {
				callable_mp(terrain, &CrimsonTerrain::remove_height_edit_layer).call_deferred(height_layer_id);
				height_layer_id = -1;
				restore_layer_visibility = false;
			}
		}
		landscape_owner = ObjectID();
	}
}

void CrimsonTerrainScriptBrush::set_enabled(bool p_enabled) {
	if (enabled != p_enabled) {
		enabled = p_enabled;
		request_landscape_update();
	}
}

void CrimsonTerrainScriptBrush::set_affects_height(bool p_enabled) {
	if (affects_height != p_enabled) {
		affects_height = p_enabled;
		request_landscape_update();
	}
}

void CrimsonTerrainScriptBrush::set_affects_weights(bool p_enabled) {
	if (affects_weights != p_enabled) {
		affects_weights = p_enabled;
		request_landscape_update();
	}
}

void CrimsonTerrainScriptBrush::set_affects_visibility(bool p_enabled) {
	if (affects_visibility != p_enabled) {
		affects_visibility = p_enabled;
		request_landscape_update();
	}
}

void CrimsonTerrainScriptBrush::set_weight_targets(const PackedStringArray &p_targets) {
	if (weight_targets != p_targets) {
		weight_targets = p_targets;
		request_landscape_update();
	}
}

void CrimsonTerrainScriptBrush::request_landscape_update() {
	emit_signal(SNAME("landscape_update_requested"));
	_queue_editor_rebuild();
}

void CrimsonTerrainScriptBrush::_queue_editor_rebuild() {
	if (landscape_owner.is_null() || rebuild_queued || rebuilding) {
		return;
	}
	rebuild_queued = true;
	callable_mp(this, &CrimsonTerrainScriptBrush::_rebuild_editor_layer).call_deferred();
}

void CrimsonTerrainScriptBrush::_rebuild_editor_layer() {
	rebuild_queued = false;
	CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(landscape_owner);
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	const bool active = is_enabled() && is_visible_in_tree() && GDVIRTUAL_IS_OVERRIDDEN(_render_landscape_layer) &&
			(affects_height || affects_visibility || (affects_weights && !weight_targets.is_empty()));
	const auto rebuild = [&]() {
		Dictionary layer;
		if (height_layer_id >= 0) {
			for (const Variant &entry : terrain->get_height_edit_layers()) {
				const Dictionary properties = entry;
				if (int64_t(properties["id"]) == height_layer_id) {
					layer = properties;
					break;
				}
			}
			if (layer.is_empty()) {
				// Keep the assigned ID so an Undo restoring the layer can recover it.
				return;
			}
		}
		if (!active) {
			if (!layer.is_empty() && bool(layer["visible"])) {
				restore_layer_visibility = terrain->set_height_edit_layer_visible(height_layer_id, false);
			}
			return;
		}
		if (!layer.is_empty()) {
			if (restore_layer_visibility) {
				if (!bool(layer["visible"]) && !terrain->set_height_edit_layer_visible(height_layer_id, true)) {
					return;
				}
				restore_layer_visibility = false;
			} else if (!bool(layer["visible"])) {
				return;
			}
			if (bool(layer["locked"])) {
				return;
			}
		} else {
			if (!terrain->enable_height_edit_layers()) {
				return;
			}
			const int64_t previous_active = terrain->get_active_height_edit_layer();
			height_layer_id = terrain->add_height_edit_layer(get_name(), 1);
			if (height_layer_id < 0) {
				return;
			}
			last_surface.clear();
			last_weight_maps.clear();
			last_visibility_map.clear();
			last_visibility_input.clear();
			if (previous_active >= 0) {
				terrain->select_height_edit_layer(previous_active);
			}
		}
		const PackedFloat32Array accumulated = terrain->get_height_edit_layer_input(height_layer_id);
		const int segments = terrain->get_height_segments_per_cell();
		const Vector2i size = terrain->get_cell_count() * segments + Vector2i(1, 1);
		if (accumulated.size() != size.x * size.y) {
			return;
		}
		const real_t spacing = real_t(terrain->get_cell_size()) / segments;
		initialize_landscape(terrain->get_global_transform(), size, Vector2(spacing, spacing));
		if (affects_height || !last_surface.is_empty()) {
			const Ref<Image> input = Image::create_from_data(size.x, size.y, false, Image::FORMAT_RF, accumulated.to_byte_array());
			const Ref<Image> output = render_landscape_layer(SNAME("height"), StringName(), input);
			const PackedByteArray bytes = output->get_data();
			PackedFloat32Array result;
			if (result.resize(accumulated.size()) != OK) {
				return;
			}
			memcpy(result.ptrw(), bytes.ptr(), bytes.size());
			for (float height : result) {
				if (!Math::is_finite(height)) {
					ERR_PRINT("A Script Brush returned a non-finite terrain height.");
					return;
				}
			}
			if (result != last_surface && terrain->write_height_edit_layer_surface(height_layer_id, result) == OK) {
				last_surface = result;
			}
		}

		HashSet<StringName> targets;
		for (const KeyValue<StringName, PackedByteArray> &previous : last_weight_maps) {
			targets.insert(previous.key);
		}
		if (affects_weights) {
			for (const String &target : weight_targets) {
				if (!target.is_empty()) {
					targets.insert(StringName(target));
				}
			}
		}
		for (const StringName &target : targets) {
			const Ref<Image> input = terrain->get_paint_edit_layer_input(height_layer_id, target);
			if (input.is_null()) {
				continue;
			}
			const Ref<Image> output = render_landscape_layer(SNAME("weight"), target, input);
			const PackedByteArray bytes = output->get_data();
			const PackedByteArray *previous = last_weight_maps.getptr(target);
			if ((!previous || *previous != bytes) && terrain->write_paint_edit_layer_surface(height_layer_id, target, output) == OK) {
				last_weight_maps[target] = bytes;
			}
		}
		if (affects_visibility || !last_visibility_map.is_empty()) {
			const Ref<Image> input = terrain->get_visibility_edit_layer_input(height_layer_id);
			if (input.is_valid()) {
				const Ref<Image> output = render_landscape_layer(SNAME("visibility"), StringName(), input);
				const PackedByteArray bytes = output->get_data();
				const PackedByteArray input_bytes = input->get_data();
				if ((bytes != last_visibility_map || input_bytes != last_visibility_input) &&
						terrain->write_visibility_edit_layer_surface(height_layer_id, output) == OK) {
					last_visibility_map = bytes;
					last_visibility_input = input_bytes;
				}
			}
		}
	};
	rebuilding = true;
	rebuild();
	rebuilding = false;
}

void CrimsonTerrainScriptBrush::initialize_landscape(const Transform3D &p_terrain, Vector2i p_samples, Vector2 p_spacing) {
	GDVIRTUAL_CALL(_initialize_landscape, p_terrain, p_samples, p_spacing);
}

bool CrimsonTerrainScriptBrush::can_render_target(const StringName &p_target_type, const StringName &p_weight) const {
	if (!enabled || (is_inside_tree() && !is_visible_in_tree())) {
		return false;
	}
	if (p_target_type == SNAME("height")) {
		return affects_height;
	}
	if (p_target_type == SNAME("visibility")) {
		return affects_visibility;
	}
	return p_target_type == SNAME("weight") && affects_weights && weight_targets.has(String(p_weight));
}

Ref<Image> CrimsonTerrainScriptBrush::render_landscape_layer(const StringName &p_target_type, const StringName &p_weight, const Ref<Image> &p_combined) {
	if (p_combined.is_null() || p_combined->is_empty() || !can_render_target(p_target_type, p_weight)) {
		return p_combined;
	}
	// A brush may mutate its copy. Returning an empty or invalid result leaves the input intact.
	const Ref<Image> input = p_combined->duplicate();
	Ref<Image> result;
	if (!GDVIRTUAL_CALL(_render_landscape_layer, p_target_type, p_weight, input, result) || result.is_null()) {
		return p_combined;
	}
	if (result->get_size() != p_combined->get_size() || result->get_format() != p_combined->get_format() || result->has_mipmaps()) {
		ERR_PRINT("A Script Brush must return the same map size and format, with no mipmaps.");
		return p_combined;
	}
	return result;
}
