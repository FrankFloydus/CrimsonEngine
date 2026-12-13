/**************************************************************************/
/*  crimson_terrain.cpp                                                  */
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

#include "crimson_river.h"
#include "crimson_terrain_ground_material.h"
#include "crimson_terrain_mesh_geometry.h"
#include "crimson_terrain_render_lod.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#endif

#include <cstring>

void Terrain::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create_flat", "cell_count", "cell_size", "height_segments"), &Terrain::create_flat, DEFVAL(SEGMENTS_PER_CELL));
	ClassDB::bind_method(D_METHOD("_create_landscape_from_data", "cell_count", "cell_size", "height_segments", "heights", "weight_maps", "create_edit_layer"), &Terrain::create_landscape_from_data, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("can_extend_to_region", "region"), &Terrain::can_extend_to_region);
	ClassDB::bind_method(D_METHOD("extend_to_region", "region"), &Terrain::extend_to_region);
	ClassDB::bind_method(D_METHOD("set_terrain_layout", "cell_count", "heights", "preview_region", "edit_layers"), &Terrain::set_terrain_layout, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("get_region_bounds", "region"), &Terrain::get_region_bounds);
	ClassDB::bind_method(D_METHOD("_set_cell_count", "cell_count"), &Terrain::_set_cell_count);
	ClassDB::bind_method(D_METHOD("get_cell_count"), &Terrain::get_cell_count);
	ClassDB::bind_method(D_METHOD("_set_cell_size", "cell_size"), &Terrain::_set_cell_size);
	ClassDB::bind_method(D_METHOD("get_cell_size"), &Terrain::get_cell_size);
	ClassDB::bind_method(D_METHOD("set_paint_resolution", "segments"), &Terrain::set_paint_resolution);
	ClassDB::bind_method(D_METHOD("get_paint_resolution"), &Terrain::get_paint_resolution);
	ClassDB::bind_method(D_METHOD("get_paint_segments_per_cell"), &Terrain::get_paint_segments_per_cell);
	ClassDB::bind_method(D_METHOD("has_terrain"), &Terrain::has_terrain);
	ClassDB::bind_method(D_METHOD("has_unsaved_changes"), &Terrain::has_unsaved_changes);
	ClassDB::bind_method(D_METHOD("pick_surface", "origin", "direction"), &Terrain::pick_surface);
	ClassDB::bind_method(D_METHOD("get_heights"), &Terrain::get_heights);
	ClassDB::bind_method(D_METHOD("set_heights", "heights"), &Terrain::set_heights);
	ClassDB::bind_method(D_METHOD("apply_height_brush", "global_hit", "radius", "amount"), &Terrain::apply_height_brush);
	ClassDB::bind_method(D_METHOD("flatten_height_brush", "global_hit", "radius", "amount", "global_height"), &Terrain::flatten_height_brush);
	ClassDB::bind_method(D_METHOD("apply_height_brush_with_falloff", "global_hit", "radius", "amount", "falloff"), &Terrain::apply_height_brush_with_falloff);
	ClassDB::bind_method(D_METHOD("flatten_height_brush_with_falloff", "global_hit", "radius", "amount", "global_height", "falloff"), &Terrain::flatten_height_brush_with_falloff);
	ClassDB::bind_method(D_METHOD("smooth_height_brush", "global_hit", "radius", "strength", "falloff"), &Terrain::smooth_height_brush);
	ClassDB::bind_method(D_METHOD("apply_mountain_ridge", "global_points", "width", "rise"), &Terrain::apply_mountain_ridge);
	ClassDB::bind_method(D_METHOD("apply_height_ramp", "start", "end", "width", "side_falloff", "strength"), &Terrain::apply_height_ramp);
	ClassDB::bind_method(D_METHOD("carve_river_channel", "river", "bed_depth", "bank_width"), &Terrain::carve_river_channel);
	ClassDB::bind_method(D_METHOD("set_storage_path", "path"), &Terrain::set_storage_path);
	ClassDB::bind_method(D_METHOD("get_storage_path"), &Terrain::get_storage_path);
	ClassDB::bind_method(D_METHOD("get_cell_scene_path", "cell"), &Terrain::get_cell_scene_path);
	ClassDB::bind_method(D_METHOD("get_distant_heightfield_path"), &Terrain::get_distant_heightfield_path);
	ClassDB::bind_method(D_METHOD("save_terrain"), &Terrain::save_terrain);
	ClassDB::bind_method(D_METHOD("bake_distant_terrain"), &Terrain::bake_distant_terrain);
	ClassDB::bind_method(D_METHOD("set_cell_preview_visible", "cell", "visible"), &Terrain::set_cell_preview_visible);
	ClassDB::bind_method(D_METHOD("is_cell_preview_visible", "cell"), &Terrain::is_cell_preview_visible);
	ClassDB::bind_method(D_METHOD("set_show_terrain_overview", "enabled"), &Terrain::set_show_terrain_overview);
	ClassDB::bind_method(D_METHOD("get_show_terrain_overview"), &Terrain::get_show_terrain_overview);
	ClassDB::bind_method(D_METHOD("set_water_enabled", "enabled"), &Terrain::set_water_enabled);
	ClassDB::bind_method(D_METHOD("get_water_enabled"), &Terrain::get_water_enabled);
	ClassDB::bind_method(D_METHOD("set_water_scene_reflections", "enabled"), &Terrain::set_water_scene_reflections);
	ClassDB::bind_method(D_METHOD("get_water_scene_reflections"), &Terrain::get_water_scene_reflections);
	ClassDB::bind_method(D_METHOD("set_water_level", "level"), &Terrain::set_water_level);
	ClassDB::bind_method(D_METHOD("get_water_level"), &Terrain::get_water_level);
	ClassDB::bind_method(D_METHOD("is_point_in_water", "world_position"), &Terrain::is_point_in_water);
	ClassDB::bind_method(D_METHOD("set_water_profile", "profile"), &Terrain::set_water_profile);
	ClassDB::bind_method(D_METHOD("get_water_profile"), &Terrain::get_water_profile);
	ClassDB::bind_method(D_METHOD("set_water_flow_map", "texture"), &Terrain::set_water_flow_map);
	ClassDB::bind_method(D_METHOD("get_water_flow_map"), &Terrain::get_water_flow_map);
	ClassDB::bind_method(D_METHOD("set_water_flow_speed", "speed"), &Terrain::set_water_flow_speed);
	ClassDB::bind_method(D_METHOD("get_water_flow_speed"), &Terrain::get_water_flow_speed);
	ClassDB::bind_method(D_METHOD("set_water_reflection_sky", "top", "horizon", "lower"), &Terrain::set_water_reflection_sky, DEFVAL(Color()));
	ClassDB::bind_method(D_METHOD("set_water_reflection_key", "direction", "radiance"), &Terrain::set_water_reflection_key);
	ClassDB::bind_method(D_METHOD("set_water_solar_light", "direction", "radiance"), &Terrain::set_water_solar_light);
	ClassDB::bind_method(D_METHOD("set_water_weather_tint", "tint"), &Terrain::set_water_weather_tint);
	ClassDB::bind_method(D_METHOD("set_water_weather_rain", "intensity"), &Terrain::set_water_weather_rain);
	ClassDB::bind_method(D_METHOD("set_water_weather_wind", "velocity"), &Terrain::set_water_weather_wind);

	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2I, "cell_count", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_cell_count", "get_cell_count");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "cell_size", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_cell_size", "get_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "paint_resolution", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_paint_resolution", "get_paint_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "storage_path", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_storage_path", "get_storage_path");
	ClassDB::bind_method(D_METHOD("_set_unassigned_ground_grid", "enabled"), &Terrain::_set_unassigned_ground_grid);
	ClassDB::bind_method(D_METHOD("_get_unassigned_ground_grid"), &Terrain::_get_unassigned_ground_grid);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "unassigned_ground_grid", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_unassigned_ground_grid", "_get_unassigned_ground_grid");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "show_terrain_overview"), "set_show_terrain_overview", "get_show_terrain_overview");
	ADD_GROUP("Water", "water_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "water_enabled"), "set_water_enabled", "get_water_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "water_scene_reflections"), "set_water_scene_reflections", "get_water_scene_reflections");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_level", PROPERTY_HINT_RANGE, "-1000,1000,0.1,or_less,or_greater,suffix:m"), "set_water_level", "get_water_level");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "water_profile", PROPERTY_HINT_RESOURCE_TYPE, "WaterProfile"), "set_water_profile", "get_water_profile");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "water_flow_map", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_water_flow_map", "get_water_flow_map");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_flow_speed", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater,suffix:m/s"), "set_water_flow_speed", "get_water_flow_speed");

	ADD_SIGNAL(MethodInfo("terrain_cells_changed"));
	ADD_SIGNAL(MethodInfo("terrain_edited"));
	ADD_SIGNAL(MethodInfo("water_settings_changed"));
	ADD_SIGNAL(MethodInfo("water_surface_weather_changed", PropertyInfo(Variant::STRING_NAME, "parameter"), PropertyInfo(Variant::NIL, "value", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NIL_IS_VARIANT)));
	ADD_SIGNAL(MethodInfo("water_surface_weather_wind_changed", PropertyInfo(Variant::VECTOR3, "velocity")));
	_bind_terrain_paint_methods();
	_bind_foliage_methods();
	_bind_ground_cover_methods();
	_bind_height_visibility_methods();
	_bind_component_methods();
	_bind_landscape_component_level_methods();
	_bind_height_edit_methods();
#ifdef TOOLS_ENABLED
	ClassDB::bind_method(D_METHOD("hydrate_terrain_source"), &Terrain::hydrate_terrain_source);
	ClassDB::bind_method(D_METHOD("kit_terrain_edit", "request"), &Terrain::kit_terrain_edit);
	ClassDB::bind_method(D_METHOD("kit_palette_status"), &Terrain::kit_palette_status);
	ClassDB::bind_method(D_METHOD("kit_layers_status"), &Terrain::kit_layers_status);
	ClassDB::bind_method(D_METHOD("open_sculpt_session", "scene", "scene_sha256"), &Terrain::open_sculpt_session, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("sculpt_command", "action"), &Terrain::sculpt_command);
	ClassDB::bind_method(D_METHOD("sculpt_selection_points", "limit"), &Terrain::sculpt_selection_points, DEFVAL(2048));
	ClassDB::bind_method(D_METHOD("sculpt_hit", "origin", "direction", "radius"), &Terrain::sculpt_hit);
	ClassDB::bind_method(D_METHOD("sculpt_sample", "origin", "direction", "radius", "strength", "lower", "delta", "begin", "falloff", "tool", "settings"), &Terrain::sculpt_sample, DEFVAL(0.5), DEFVAL(StringName()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("paint_sample", "origin", "direction", "radius", "strength", "erase", "delta", "begin", "target", "falloff", "opacity", "tool", "settings"), &Terrain::paint_sample, DEFVAL(0.5), DEFVAL(1.0), DEFVAL(StringName()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("pick_paint_target", "origin", "direction", "radius"), &Terrain::pick_paint_target);
	ADD_SIGNAL(MethodInfo("sculpt_bake_progress", PropertyInfo(Variant::INT, "completed"), PropertyInfo(Variant::INT, "total")));
	ClassDB::bind_method(D_METHOD("_replace_landscape_sampling", "segments", "editor_segments", "heights", "edit_layers", "visibility_edit_layers", "paint"), &Terrain::replace_landscape_sampling, DEFVAL(Dictionary()), DEFVAL(Dictionary()), DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("_apply_landscape_retile", "state"), &Terrain::apply_landscape_retile);
#endif
	_bind_advanced_sculpt_methods();
	_bind_region_sculpt_methods();
}

void Terrain::set_water_profile(const Ref<WaterProfile> &p_profile) {
	if (water_profile == p_profile) {
		return;
	}
	const Callable changed = callable_mp(this, &Terrain::_update_water_profile_uniforms);
	if (water_profile.is_valid()) {
		water_profile->disconnect_changed(changed);
	}
	water_profile = p_profile;
	if (water_profile.is_valid()) {
		water_profile->connect_changed(changed);
	}
	_update_water_profile_uniforms();
}

void Terrain::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == SNAME("sculpt_resolution") && !has_terrain() && !Object::cast_to<StreamingWorld>(get_parent())) {
		// Section topology controls standalone creation. Only Match Streaming Grid
		// also uses the stored resolution before any landscape has been created.
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void Terrain::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
		get_tree()->connect(SNAME("tree_changed"), callable_mp(this, &Terrain::_on_foliage_receiver_tree_changed));
		if (!landscape_component_levels.is_empty() && !Object::cast_to<StreamingWorld>(get_parent())) {
			if (Engine::get_singleton()->is_editor_hint()) {
				_start_standalone_level_tracking();
				_queue_standalone_level_refresh();
			} else {
				callable_mp(this, &Terrain::_attach_standalone_terrain).call_deferred();
			}
		}
	} else if (p_what == NOTIFICATION_READY) {
		if (!Engine::get_singleton()->is_editor_hint() && !Object::cast_to<StreamingWorld>(get_parent()) && has_terrain()) {
			if (!_has_height_data()) {
				_load_heightfield();
			}
			_attach_standalone_terrain();
		}
		_load_foliage();
		_on_foliage_receiver_tree_changed();
		for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
			_queue_foliage_chunk(entry.key);
		}
		_refresh_water_surface();
	} else if (p_what == NOTIFICATION_ENTER_WORLD) {
		_on_foliage_receiver_tree_changed();
		for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
			_queue_foliage_chunk(entry.key);
		}
	} else if (p_what == NOTIFICATION_EXIT_WORLD) {
		foliage_renderer.clear();
	} else if (p_what == NOTIFICATION_TRANSFORM_CHANGED) {
		foliage_renderer.update_transform(*this);
		_queue_standalone_level_refresh();
	} else if (p_what == NOTIFICATION_INTERNAL_PROCESS) {
		_update_water_view();
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		_detach_standalone_terrain_levels();
#ifdef TOOLS_ENABLED
		pending_height_previews.clear();
		_clear_flatten_height_reference();
#endif
		get_tree()->disconnect(SNAME("tree_changed"), callable_mp(this, &Terrain::_on_foliage_receiver_tree_changed));
		_clear_foliage_mesh_attachments();
		foliage_renderer.clear();
		foliage_live_cells.clear();
		foliage_render_dirty.clear();
		foliage_render_force_update.clear();
		foliage_flush_queued = false;
		_stop_staged_water_reflections();
		_stop_water_reflection_updates();
		set_process_internal(false);
		_hide_water_rain();
		_hide_water_wake();
		_set_water_wet_view(false);
	}
	if (!Engine::get_singleton()->is_editor_hint()) {
		return;
	}

#ifdef TOOLS_ENABLED
	if (p_what == NOTIFICATION_INTERNAL_PROCESS) {
		_update_editor_view_detail();
		return;
	}
	if (p_what == NOTIFICATION_ENTER_TREE || p_what == NOTIFICATION_EXIT_TREE) {
		set_process_internal(p_what == NOTIFICATION_ENTER_TREE && show_terrain_overview);
		if (p_what == NOTIFICATION_ENTER_TREE && !has_terrain()) {
			notify_property_list_changed();
		}
		if (EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton()) {
			const Callable changed = callable_mp(this, &Terrain::_on_ground_material_history_changed);
			if (p_what == NOTIFICATION_ENTER_TREE) {
				ground_material_versions = _get_ground_material_versions();
				undo_redo->connect(SNAME("history_changed"), changed);
				undo_redo->connect(SNAME("version_changed"), changed);
			} else {
				undo_redo->disconnect(SNAME("history_changed"), changed);
				undo_redo->disconnect(SNAME("version_changed"), changed);
			}
		}
	}
#endif

	if (p_what == NOTIFICATION_READY && has_terrain()) {
		if (!_has_height_data()) {
			_load_heightfield();
		}
		if (_has_height_data()) {
			if (show_terrain_overview) {
#ifdef TOOLS_ENABLED
				_queue_overview_update(Rect2i(Vector2i(), cell_count));
#endif
				return;
			}
			const int total_cells = cell_count.x * cell_count.y;
			const int initial_previews = total_cells > MAX_CELL_PREVIEWS ? LARGE_TERRAIN_INITIAL_PREVIEWS : total_cells;
			for (int i = 0; i < initial_previews; ++i) {
				set_cell_preview_visible(Vector2i(i % cell_count.x, i / cell_count.x), true);
			}
		}
	}
#ifdef TOOLS_ENABLED
	if (p_what == NOTIFICATION_EDITOR_PRE_SAVE) {
		EditorNode *editor = EditorNode::get_singleton();
		if (!_has_height_data() && !(editor && editor->is_saving_detached_scene_copy() && has_terrain())) {
			return;
		}
		const Error error = editor ? _prepare_editor_scene_save(*editor) : save_terrain();
		if (error != OK) {
			const String copy_target = editor ? editor->get_scene_save_copy_target() : String();
			String message;
			if (error == ERR_BUSY) {
				message = TTR("Finish the active terrain edit before saving the scene.");
			} else if (error == ERR_UNAUTHORIZED) {
				message = TTR("This scene cannot store edits to the instanced terrain. Open its source scene or enable Editable Children, then save again.");
			} else {
				message = copy_target.is_empty() ? vformat(TTR("Could not save terrain to %s (error %d)."), storage_path, error) :
						vformat(TTR("Could not copy terrain from %s for %s (error %d)."), storage_path, copy_target, error);
			}
			if (editor) {
				editor->report_scene_pre_save_failure(error, message);
			}
			ERR_PRINT(message);
		}
	}
#endif
}

int Terrain::_sample_width() const {
	return cell_count.x * height_segments_per_cell + 1;
}

int Terrain::_sample_depth() const {
	return cell_count.y * height_segments_per_cell + 1;
}

bool Terrain::is_supported_height_resolution(int64_t p_segments) {
	const auto is_section = [](int64_t p_quads) {
		return p_quads >= 7 && p_quads <= 255 && ((p_quads + 1) & p_quads) == 0;
	};
	return is_section(p_segments) || (p_segments % 2 == 0 && is_section(p_segments / 2)) || p_segments == 252 ||
			p_segments == SEGMENTS_PER_CELL || p_segments == SEGMENTS_PER_CELL * 2 || p_segments == LEGACY_MAX_HEIGHT_SEGMENTS_PER_CELL;
}

bool Terrain::can_refine_height_resolution(int p_from, int p_to) {
	return p_to >= p_from && p_from > 0 && is_supported_height_resolution(p_from) && is_supported_height_resolution(p_to) &&
			(p_to == p_from || p_to == p_from * 2 || p_to == p_from * 4);
}

PackedFloat32Array Terrain::_conform_heights_to_resolution(const PackedFloat32Array &p_heights, Vector2i p_cell_count) const {
	for (int divisor : { 1, 2, 4 }) {
		const int segments = height_segments_per_cell / divisor;
		if (!can_refine_height_resolution(segments, height_segments_per_cell)) {
			continue;
		}
		const Vector2i size = p_cell_count * segments + Vector2i(1, 1);
		if (p_heights.size() == int64_t(size.x) * size.y) {
			return segments == height_segments_per_cell ? p_heights : _refine_heightfield(p_heights, p_cell_count, segments, height_segments_per_cell, landscape_quad_diagonal);
		}
	}
	return PackedFloat32Array();
}

bool Terrain::has_terrain() const {
	return cell_count.x > 0 && cell_count.y > 0;
}

bool Terrain::_has_height_data() const {
	return has_terrain() && heights.size() == _sample_width() * _sample_depth();
}

bool Terrain::_is_valid_cell(Vector2i p_cell) const {
	return p_cell.x >= 0 && p_cell.y >= 0 && p_cell.x < cell_count.x && p_cell.y < cell_count.y;
}

void Terrain::_set_cell_count(Vector2i p_count) {
	ERR_FAIL_COND(p_count != Vector2i() && (p_count.x < 1 || p_count.y < 1 || p_count.x > MAX_CELLS_PER_AXIS || p_count.y > MAX_CELLS_PER_AXIS));
	const bool had_terrain = has_terrain();
	cell_count = p_count;
	if (is_inside_tree() && had_terrain != has_terrain()) {
		notify_property_list_changed();
	}
}

void Terrain::_set_cell_size(int p_cell_size) {
	ERR_FAIL_COND(p_cell_size < 1);
	cell_size = p_cell_size;
}

void Terrain::set_paint_resolution(int p_segments) {
	ERR_FAIL_COND_MSG(p_segments != 0 && (p_segments < 128 || p_segments > MAX_PAINT_SEGMENTS_PER_CELL || (p_segments & (p_segments - 1)) != 0),
			"Paint resolution must be automatic (0), 128, 256, 512, 1024 or 2048 segments per cell.");
	ERR_FAIL_COND_MSG(p_segments != paint_resolution && (paint_edit_layer_base != 0 || !paint_target_maps.is_empty()),
			"Set paint resolution before creating paint layers.");
	paint_resolution = p_segments;
}

void Terrain::_set_unassigned_ground_grid(bool p_enabled) {
	if (unassigned_ground_grid == p_enabled) {
		return;
	}
	unassigned_ground_grid = p_enabled;
	if (is_inside_tree()) {
		_refresh_ground_material();
	}
}

bool Terrain::create_flat(Vector2i p_cell_count, int p_cell_size, int p_height_segments) {
	return create_landscape_from_data(p_cell_count, p_cell_size, p_height_segments, PackedFloat32Array(), Dictionary());
}

bool Terrain::create_landscape_from_data(Vector2i p_cell_count, int p_cell_size, int p_height_segments, const PackedFloat32Array &p_heights, const Dictionary &p_weights, bool p_create_edit_layer) {
	ERR_FAIL_COND_V(has_terrain(), false);
	ERR_FAIL_COND_V(p_cell_count.x < 1 || p_cell_count.y < 1 || p_cell_count.x > MAX_CELLS_PER_AXIS || p_cell_count.y > MAX_CELLS_PER_AXIS || p_cell_size < 1, false);
	ERR_FAIL_COND_V(!is_supported_height_resolution(p_height_segments), false);

	const int width = p_cell_count.x * p_height_segments + 1;
	const int depth = p_cell_count.y * p_height_segments + 1;
	PackedFloat32Array initial_heights = p_heights;
	if (initial_heights.is_empty()) {
		ERR_FAIL_COND_V(initial_heights.resize_initialized(int64_t(width) * depth) != OK, false);
	} else {
		ERR_FAIL_COND_V(initial_heights.size() != int64_t(width) * depth, false);
		for (const float height : initial_heights) {
			ERR_FAIL_COND_V(!Math::is_finite(height), false);
		}
	}
	Dictionary imported_targets;
	ERR_FAIL_COND_V(_pack_landscape_import_targets(p_cell_count * (paint_resolution > 0 ? paint_resolution : p_height_segments) + Vector2i(1, 1), p_weights, imported_targets) != OK, false);
	CrimsonTerrainHeightLayers initial_layers;
	ERR_FAIL_COND_V(p_create_edit_layer && !initial_layers.initialize(Vector2i(width, depth), initial_heights), false);

	cell_count = p_cell_count;
	cell_size = p_cell_size;
	height_segments_per_cell = p_height_segments;
	landscape_quad_diagonal = true;
	heights = initial_heights;
	paint_target_maps = imported_targets;
	PackedStringArray imported_keys;
	for (const Variant &key : imported_targets.keys()) {
		imported_keys.push_back(key);
	}
	_set_imported_paint_target_keys(imported_keys);
	paint_target_segments = imported_targets.is_empty() ? 0 : get_paint_segments_per_cell();
	paint_target_state_dirty = !imported_targets.is_empty();
	for (int layer = 0; layer < PAINT_LAYER_COUNT; ++layer) {
		if (paint_target_maps.has(get_paint_target_key(layer))) {
			_update_coarse_paint(Rect2i(Vector2i(), cell_count * PAINT_SEGMENTS_PER_CELL + Vector2i(1, 1)));
			break;
		}
	}
	if (p_create_edit_layer) {
		height_edit_layers = std::move(initial_layers);
		height_edit_layers_combined = true;
		height_edit_layers_dirty = true;
		_initialize_paint_edit_layers();
	}
	_set_unassigned_ground_grid(true);
	const bool use_overview = cell_count.x * cell_count.y > MAX_CELL_PREVIEWS;
	set_show_terrain_overview(show_terrain_overview || use_overview);
	_refresh_water_surface();
	_update_changed_samples(Vector2i(), Vector2i(width - 1, depth - 1));
	if (Engine::get_singleton()->is_editor_hint() && is_inside_tree() && !use_overview) {
		for (int z = 0; z < cell_count.y; ++z) {
			for (int x = 0; x < cell_count.x; ++x) {
				set_cell_preview_visible(Vector2i(x, z), true);
			}
		}
	}
	if (Engine::get_singleton()->is_editor_hint() && is_inside_tree()) {
		notify_property_list_changed();
	}
	emit_signal(SNAME("terrain_cells_changed"));
	if (!imported_targets.is_empty()) {
		emit_signal(SNAME("paint_layers_changed"));
	}
	return true;
}

bool Terrain::_get_extension_size(const Rect2i &p_region, Vector2i &r_count) const {
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	if (!Engine::get_singleton()->is_editor_hint() || !_has_height_data() || !world || world->get_cell_size() != cell_size) {
		return false;
	}

	const Vector2i limit = (world->get_world_size() / cell_size).min(Vector2i(MAX_CELLS_PER_AXIS, MAX_CELLS_PER_AXIS));
	const Vector2i start = p_region.position;
	if (start.x < 0 || start.y < 0 || p_region.size.x < 1 || p_region.size.y < 1 ||
			p_region.size.x > limit.x - start.x || p_region.size.y > limit.y - start.y) {
		return false;
	}
	if (start.x > cell_count.x || start.y > cell_count.y || start == cell_count) {
		return false;
	}

	r_count = cell_count.max(p_region.get_end());
	return r_count != cell_count && r_count.x <= limit.x && r_count.y <= limit.y;
}

bool Terrain::can_extend_to_region(const Rect2i &p_region) const {
	Vector2i count;
	return _get_extension_size(p_region, count);
}

Error Terrain::extend_to_region(const Rect2i &p_region) {
	Vector2i new_count;
	if (!_get_extension_size(p_region, new_count)) {
		return ERR_INVALID_PARAMETER;
	}

	const int old_width = _sample_width();
	const int old_depth = _sample_depth();
	const int new_width = new_count.x * height_segments_per_cell + 1;
	const int new_depth = new_count.y * height_segments_per_cell + 1;

	PackedFloat32Array expanded;
	const Error resize_error = expanded.resize(new_width * new_depth);
	if (resize_error != OK) {
		return resize_error;
	}

	const float *previous = heights.ptr();
	float *next = expanded.ptrw();
	for (int z = 0; z < new_depth; ++z) {
		const float *edge_row = previous + MIN(z, old_depth - 1) * old_width;
		float *row = next + z * new_width;
		int x = 0;
		if (z < old_depth) {
			std::memcpy(row, edge_row, old_width * sizeof(float));
			x = old_width;
		}
		// Keep every existing sample. Carry its edge into the new area and taper the
		// added ground to zero within one cell, including around the outer corner.
		for (; x < new_width; ++x) {
			const int from_edge = MAX(x - (old_width - 1), z - (old_depth - 1));
			const real_t ratio = 1.0 - real_t(MIN(from_edge, height_segments_per_cell)) / height_segments_per_cell;
			row[x] = edge_row[MIN(x, old_width - 1)] * ratio * ratio * (3.0 - 2.0 * ratio);
		}
	}

	set_terrain_layout(new_count, expanded, p_region);
	return OK;
}

void Terrain::set_terrain_layout(Vector2i p_cell_count, const PackedFloat32Array &p_heights, const Rect2i &p_preview_region, const Dictionary &p_layers) {
	ERR_FAIL_COND(!Engine::get_singleton()->is_editor_hint() || !_has_height_data());
	ERR_FAIL_COND(p_cell_count.x < 1 || p_cell_count.y < 1 || p_cell_count.x > MAX_CELLS_PER_AXIS || p_cell_count.y > MAX_CELLS_PER_AXIS);
	const int next_width = p_cell_count.x * height_segments_per_cell + 1;
	const int next_depth = p_cell_count.y * height_segments_per_cell + 1;
	PackedFloat32Array next_heights = _conform_heights_to_resolution(p_heights, p_cell_count);
	ERR_FAIL_COND(next_heights.size() != next_width * next_depth);
	if (p_cell_count == cell_count) {
		if (p_layers.is_empty()) {
			set_heights(next_heights);
		} else {
			set_height_edit_layer_state(p_layers);
		}
		return;
	}
	CrimsonTerrainHeightLayers next_layers;
	Dictionary layer_state = p_layers;
#ifdef TOOLS_ENABLED
	if (layer_state.is_empty() && height_edit_layers.is_enabled()) {
		ERR_FAIL_COND(_build_height_layer_grid_state(Vector2i(next_width, next_depth), Vector2i(), false, true, layer_state) != OK);
	}
#endif
	if (!layer_state.is_empty()) {
		const Vector2i next_size(next_width, next_depth);
		ERR_FAIL_COND(!next_layers.deserialize(layer_state, next_size));
		next_heights = next_layers.compose(Rect2i(Vector2i(), next_size));
		ERR_FAIL_COND(next_heights.size() != int64_t(next_width) * next_depth);
	}

	const Vector2i previous_count = cell_count;
	const Rect2i previous_area(Vector2i(), previous_count);
	const Vector2i overlap = previous_count.min(p_cell_count);
	const int previous_width = _sample_width();
	const size_t shared_row_bytes = (overlap.x * height_segments_per_cell + 1) * sizeof(float);
	bool shared_heights_changed = false;
	for (int z = 0; z <= overlap.y * height_segments_per_cell; ++z) {
		if (std::memcmp(heights.ptr() + z * previous_width, next_heights.ptr() + z * next_width, shared_row_bytes) != 0) {
			shared_heights_changed = true;
			break;
		}
	}

	cell_count = p_cell_count;
	if (next_layers.is_enabled()) {
		height_edit_layers = std::move(next_layers);
		height_edit_layers_combined = layer_state.get(SNAME("combined"), true);
		height_edit_layers_dirty = true;
	}
	heights = next_heights;
	height_erase_baseline.clear();
	if (p_cell_count.x < previous_count.x || p_cell_count.y < previous_count.y) {
		_clip_paint_weights();
	}
	_refresh_water_surface();
	// The overlap remains intact in the normal extend/undo path. Its old outer
	// edges still need to be rebuilt because the normals now sample new neighbors.
	for (int z = 0; z < MAX(cell_count.y, previous_count.y); ++z) {
		for (int x = 0; x < MAX(cell_count.x, previous_count.x); ++x) {
			const Vector2i cell(x, z);
			if (!_is_valid_cell(cell)) {
#ifdef TOOLS_ENABLED
				// Keep placements in memory so layout Undo can restore them.
				for (int dz = 0; dz < FOLIAGE_CHUNKS_PER_CELL; ++dz) {
					for (int dx = 0; dx < FOLIAGE_CHUNKS_PER_CELL; ++dx) {
						const Vector2i chunk = cell * FOLIAGE_CHUNKS_PER_CELL + Vector2i(dx, dz);
						if (foliage_chunks.has(chunk)) {
							_queue_foliage_chunk(chunk);
							foliage_dirty = true;
						}
					}
				}
#endif
				_remove_cell_preview(cell);
				dirty_cells.erase(cell);
#ifdef TOOLS_ENABLED
				hidden_overview_cells.erase(cell);
#endif
				continue;
			}
			const bool changed_east_edge = cell_count.x != previous_count.x && x == overlap.x - 1;
			const bool changed_south_edge = cell_count.y != previous_count.y && z == overlap.y - 1;
			if (shared_heights_changed || changed_east_edge || changed_south_edge || !previous_area.has_point(cell)) {
				_refresh_foliage_heights(cell);
				dirty_cells.insert(cell);
				if (preview_cells.has(cell)) {
					_refresh_preview_cell(cell);
				}
			}
		}
	}

	const Rect2i new_area(Vector2i(), cell_count);
#ifdef TOOLS_ENABLED
	if (show_terrain_overview) {
		_clear_overview();
		_queue_overview_update(new_area);
	}
#endif
	const Rect2i preview_area = cell_count.x * cell_count.y <= MAX_CELL_PREVIEWS ? new_area : new_area.intersection(p_preview_region);
	for (int z = preview_area.position.y; z < preview_area.get_end().y; ++z) {
		for (int x = preview_area.position.x; x < preview_area.get_end().x; ++x) {
			const Vector2i cell(x, z);
			if (!previous_area.has_point(cell)) {
				set_cell_preview_visible(cell, true);
			}
		}
	}
	emit_signal(SNAME("terrain_cells_changed"));
	emit_signal(SNAME("terrain_edited"));
}

AABB Terrain::get_region_bounds(const Rect2i &p_region) const {
	const Rect2i region = Rect2i(Vector2i(), cell_count).intersection(p_region);
	if (!_has_height_data() || !region.has_area()) {
		return AABB();
	}

	const Vector2i start = region.position * height_segments_per_cell;
	const Vector2i end = region.get_end() * height_segments_per_cell;
	const int width = _sample_width();
	const float *samples = heights.ptr();
	float minimum = samples[start.y * width + start.x];
	float maximum = minimum;
	for (int z = start.y; z <= end.y; ++z) {
		for (int x = start.x; x <= end.x; ++x) {
			const float value = samples[z * width + x];
			minimum = MIN(minimum, value);
			maximum = MAX(maximum, value);
		}
	}
	return AABB(Vector3(real_t(region.position.x) * cell_size, minimum, real_t(region.position.y) * cell_size),
			Vector3(real_t(region.size.x) * cell_size, maximum - minimum, real_t(region.size.y) * cell_size));
}

String Terrain::get_cell_scene_path(Vector2i p_cell) const {
	if (!_is_valid_cell(p_cell) || storage_path.is_empty()) {
		return String();
	}
	return storage_path.path_join(vformat("cell_%d_%d.scn", p_cell.x, p_cell.y));
}

String Terrain::get_distant_heightfield_path() const {
	return storage_path.path_join("heightfield_lod.res");
}

Error Terrain::_load_heightfield(bool p_strict) {
	const String path = storage_path.path_join("heightfield.res");
	const Ref<Image> heightfield = ResourceLoader::load(path, "Image", ResourceFormatLoader::CACHE_MODE_IGNORE);
	const int64_t segments = heightfield.is_valid() ? int64_t(heightfield->get_meta(SNAME("terrain_height_segments_per_cell"), SEGMENTS_PER_CELL)) : 0;
	ERR_FAIL_COND_V_MSG(heightfield.is_null() || !is_supported_height_resolution(segments) ||
					heightfield->get_format() != Image::FORMAT_RF || heightfield->has_mipmaps() ||
					heightfield->get_width() != cell_count.x * segments + 1 || heightfield->get_height() != cell_count.y * segments + 1, ERR_FILE_CORRUPT,
			vformat("Invalid or missing terrain heightfield at %s.", path));
	const PackedByteArray bytes = heightfield->get_data();
	const int sample_count = heightfield->get_width() * heightfield->get_height();
	ERR_FAIL_COND_V(bytes.size() != int64_t(sample_count) * sizeof(float), ERR_FILE_CORRUPT);
	const Error error = heights.resize(sample_count);
	ERR_FAIL_COND_V(error != OK, error);
	height_segments_per_cell = int(segments);
	landscape_quad_diagonal = heightfield->get_meta(SNAME("terrain_landscape_quad_diagonal"), false);
	std::memcpy(heights.ptrw(), bytes.ptr(), bytes.size());
	height_edit_layers = CrimsonTerrainHeightLayers();
	const Dictionary layer_state = heightfield->get_meta(SNAME("terrain_height_edit_layers"), Dictionary());
	if (!layer_state.is_empty()) {
		if (height_edit_layers.deserialize(layer_state, Vector2i(heightfield->get_width(), heightfield->get_height()))) {
			height_edit_layers_combined = layer_state.get(SNAME("combined"), true);
		} else if (p_strict) {
			return ERR_FILE_CORRUPT;
		} else {
			WARN_PRINT(vformat("Invalid height edit layer data in %s. Loaded the baked heightfield.", path));
		}
	}
	height_edit_layers_dirty = false;
	const Error paint = _load_paint_weights(heightfield);
	_load_height_visibility(heightfield);
	saved_cell_count = cell_count;
	if (p_strict) {
		for (float sample : heights) {
			if (!Math::is_finite(sample)) {
				return ERR_FILE_CORRUPT;
			}
		}
		if (height_visibility.size() != Dictionary(heightfield->get_meta(SNAME("terrain_height_visibility"), Dictionary())).size() ||
				visibility_composed_vertices.size() != Dictionary(heightfield->get_meta(SNAME("terrain_visibility_vertices"), Dictionary())).size()) {
			return ERR_FILE_CORRUPT;
		}
	}
	return paint;
}

#ifdef TOOLS_ENABLED
void Terrain::copy_editor_terrain_data_to(Terrain &r_copy) const {
	ERR_FAIL_COND(r_copy.is_inside_tree());
	if (!_has_height_data()) {
		return;
	}

	// Serialized node properties and resource references were already copied.
	// This snapshot carries the live data normally stored in the sidecars.
	r_copy.storage_path = String();
	r_copy.saved_cell_count = Vector2i();
	r_copy.heights = heights;
	r_copy.height_segments_per_cell = height_segments_per_cell;
	r_copy.landscape_quad_diagonal = landscape_quad_diagonal;
	r_copy.height_edit_layers = height_edit_layers;
	r_copy.height_edit_layers_combined = height_edit_layers_combined;
	r_copy.height_visibility = height_visibility.duplicate();
	r_copy.visibility_base_vertices = visibility_base_vertices.duplicate();
	r_copy.visibility_edit_vertices = visibility_edit_vertices.duplicate(true);
	r_copy.visibility_script_deltas = visibility_script_deltas.duplicate(true);
	r_copy.visibility_composed_vertices = visibility_composed_vertices.duplicate();

	r_copy.paint_weights = paint_weights.duplicate();
	r_copy.fine_paint_weights = fine_paint_weights.duplicate();
	r_copy.legacy_paint_weights = legacy_paint_weights.duplicate();
	r_copy.paint_target_maps = paint_target_maps.duplicate(true);
	r_copy.paint_resolution = paint_resolution;
	r_copy.paint_target_segments = paint_target_segments;
	r_copy.paint_target_groups = paint_target_groups.duplicate();
	r_copy.paint_component_allow_list = paint_component_allow_list.duplicate();
	r_copy.paint_edit_layer_base = paint_edit_layer_base;
	r_copy.paint_edit_layer_maps = paint_edit_layer_maps.duplicate(true);
	r_copy.paint_edit_layer_absolute = paint_edit_layer_absolute.duplicate(true);
	r_copy.paint_edit_layer_alpha = paint_edit_layer_alpha.duplicate();
	r_copy.paint_edit_layer_subtractive = paint_edit_layer_subtractive.duplicate();
	r_copy.paint_spline_layer_id = paint_spline_layer_id;
	r_copy.paint_spline_layer_targets = paint_spline_layer_targets.duplicate(true);
	r_copy.landscape_spline_has_paint = landscape_spline_has_paint;

	r_copy.foliage_chunks = get_foliage_chunks();
	r_copy.foliage_mesh_receivers = _get_saved_foliage_mesh_receivers().duplicate(true);
	r_copy.foliage_instance_transforms = foliage_instance_transforms.duplicate();
	r_copy.next_foliage_transform_id = next_foliage_transform_id;
	r_copy.foliage_type_counts = foliage_type_counts;

	// The first save reserves a new store and bakes every authored cell.
	r_copy.height_edit_layers_dirty = true;
	r_copy.paint_target_state_dirty = true;
	r_copy.foliage_dirty = true;
}
#endif

void Terrain::_mark_saved() {
	saved_cell_count = cell_count;
	dirty_cells.clear();
	height_erase_baseline.clear();
	paint_palette_dirty = false;
	emit_signal(SNAME("terrain_cells_changed"));
	emit_signal(SNAME("terrain_edited"));
}

void Terrain::set_heights(const PackedFloat32Array &p_heights) {
	ERR_FAIL_COND(!_has_height_data());
	const PackedFloat32Array next_heights = _conform_heights_to_resolution(p_heights, cell_count);
	ERR_FAIL_COND(next_heights.size() != heights.size());
	const int width = _sample_width();
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
	const float *before = heights.ptr();
	const float *after = next_heights.ptr();
	HashSet<Vector2i> changed_blocks;
	for (int i = 0; i < heights.size(); ++i) {
		ERR_FAIL_COND(!Math::is_finite(after[i]));
		if (after[i] != before[i]) {
			const Vector2i sample(i % width, i / width);
			_mark_height_sample_cells(sample, changed_cells);
			changed_blocks.insert(sample / HEIGHT_UNDO_BLOCK);
			changed = true;
		}
	}
	if (changed) {
		for (const Vector2i &block : changed_blocks) {
			_capture_height_patch(Rect2i(block * HEIGHT_UNDO_BLOCK, Vector2i(HEIGHT_UNDO_BLOCK, HEIGHT_UNDO_BLOCK)));
		}
		heights = next_heights;
		_update_changed_height_cells(changed_cells);
	}
}

void Terrain::apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount) {
	apply_height_brush_with_falloff(p_global_hit, p_radius, p_amount, 1.0);
}

void Terrain::flatten_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height) {
	flatten_height_brush_with_falloff(p_global_hit, p_radius, p_amount, p_global_height, 1.0);
}

void Terrain::apply_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff) {
	_apply_height_brush(p_global_hit, p_radius, p_amount, p_falloff, false, 0.0);
}

void Terrain::flatten_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height, real_t p_falloff) {
	if (p_amount <= 0 || !Math::is_finite(p_global_height)) {
		return;
	}
	const real_t local_height = to_local(Vector3(p_global_hit.x, p_global_height, p_global_hit.z)).y;
	if (Math::is_finite(local_height)) {
		_apply_height_brush(p_global_hit, p_radius, p_amount, p_falloff, true, local_height);
	}
}

Rect2i Terrain::_get_brush_samples(const Vector2 &p_center, real_t p_radius, bool &r_single_sample) const {
	const Vector2 limit(_sample_width() - 1, _sample_depth() - 1);
	const Vector2 nearest = p_center.round();
	r_single_sample = !height_stroke_editor_brush && p_center.x >= 0.0 && p_center.y >= 0.0 && p_center.x <= limit.x && p_center.y <= limit.y &&
			p_center.distance_to(nearest) >= p_radius;
	if (r_single_sample) {
		// A positive brush smaller than the sample grid can still edit one vertex.
		return Rect2i(Vector2i(nearest), Vector2i(1, 1));
	}
	const Vector2 offset(p_radius, p_radius);
	const Vector2i first = Vector2i((p_center - offset).floor().clamp(Vector2(), limit));
	const Vector2i last = Vector2i((p_center + offset).ceil().clamp(Vector2(), limit));
	return Rect2i(first, last - first + Vector2i(1, 1));
}

void Terrain::_apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff, bool p_flatten, real_t p_local_height) {
	if (!_has_height_data() || p_radius <= 0 || p_amount == 0 || !Math::is_finite(p_radius) || !Math::is_finite(p_amount) || !Math::is_finite(p_falloff)) {
		return;
	}

	const Vector3 local_hit = to_local(p_global_hit);
	if (!local_hit.is_finite()) {
		return;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const int width = _sample_width();
	const int depth = _sample_depth();
	const Vector2 center(local_hit.x / step, local_hit.z / step);
	const real_t sample_radius = p_radius / step;
	if (!center.is_finite() || sample_radius <= 0.0) {
		return;
	}
	bool single_sample;
	const Rect2i bounds = _get_brush_samples(center, sample_radius, single_sample);
	const Vector2i end = bounds.get_end();
	Vector2i first(width, depth);
	Vector2i last(-1, -1);
	_capture_height_patch(bounds);
	float *samples = heights.ptrw();
	const real_t falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));

	for (int z = bounds.position.y; z < end.y; ++z) {
		for (int x = bounds.position.x; x < end.x; ++x) {
			if (!_is_height_sculpt_sample_allowed(Vector2i(x, z))) {
				continue;
			}
			const Vector2 offset = single_sample ? Vector2() : Vector2(x, z) - center;
			const real_t weight = _sculpt_brush_sample_weight(offset, Vector2i(x, z), sample_radius, falloff);
			if (weight <= 0.0) {
				continue;
			}
			const int index = z * width + x;
			const real_t delta = p_amount * weight;
			const float height = p_flatten ? Math::move_toward(real_t(samples[index]), p_local_height, delta) : real_t(samples[index]) + delta;
			if (Math::is_finite(height) && height != samples[index]) {
				samples[index] = height;
				first = first.min(Vector2i(x, z));
				last = last.max(Vector2i(x, z));
			}
		}
	}

	if (last.x >= 0) {
		_update_changed_samples(first, last);
	}
}

void Terrain::_refresh_changed_height_cell(Vector2i p_cell) {
	dirty_cells.insert(p_cell);
	_refresh_foliage_heights(p_cell);
#ifdef TOOLS_ENABLED
	if (preview_cells.has(p_cell) || sculpt_session) {
		const bool queued = !pending_height_previews.is_empty();
		pending_height_previews.insert(p_cell);
		if (!queued) {
			callable_mp(this, &Terrain::_update_height_previews).call_deferred();
		}
	}
#else
	if (preview_cells.has(p_cell)) {
		_refresh_preview_cell(p_cell);
	}
#endif
}

#ifdef TOOLS_ENABLED
void Terrain::_update_height_previews() {
	HashSet<Vector2i> changed = std::move(pending_height_previews);
	StreamingWorld *world = sculpt_session ? Object::cast_to<StreamingWorld>(get_parent()) : nullptr;
	for (const Vector2i &cell : changed) {
		if (world && has_terrain_component(cell)) {
			world->refresh_sculpt_cell(cell);
		}
		if (preview_cells.has(cell)) {
			_refresh_preview_cell(cell);
		}
	}
	if (world) {
		world->flush_terrain_edits();
	}
}
#endif

void Terrain::_mark_height_sample_cells(Vector2i p_sample, uint8_t *r_changed_cells) const {
	const int reach = _get_auto_slope_sample_radius();
	const Vector2i first = (p_sample - Vector2i(reach + 1, reach + 1)).max(Vector2i()) / height_segments_per_cell;
	const Vector2i last = ((p_sample + Vector2i(reach, reach)) / height_segments_per_cell).min(cell_count - Vector2i(1, 1));
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			r_changed_cells[z * cell_count.x + x] = 1;
		}
	}
}

void Terrain::_update_changed_height_cells(const uint8_t *p_changed_cells) {
#ifdef TOOLS_ENABLED
	if (!flatten_height_capturing) {
		_clear_flatten_height_reference();
	}
#endif
	_commit_legacy_height_layer_writes();
	for (int z = 0; z < cell_count.y; ++z) {
		for (int x = 0; x < cell_count.x; ++x) {
			if (!p_changed_cells[z * cell_count.x + x]) {
				continue;
			}
			const Vector2i cell(x, z);
			_refresh_changed_height_cell(cell);
#ifdef TOOLS_ENABLED
			_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
#endif
		}
	}
	emit_signal(SNAME("terrain_edited"));
}

void Terrain::_update_changed_samples(Vector2i p_first, Vector2i p_last) {
#ifdef TOOLS_ENABLED
	if (!flatten_height_capturing) {
		_clear_flatten_height_reference();
	}
#endif
	_commit_legacy_height_layer_writes();
	// Include neighbors within reach of the mesh normals and the automatic slope filter.
	const int reach = _get_auto_slope_sample_radius();
	const Vector2i min_cell = (p_first - Vector2i(reach + 1, reach + 1)).max(Vector2i()) / height_segments_per_cell;
	const Vector2i max_cell = ((p_last + Vector2i(reach, reach)) / height_segments_per_cell).min(cell_count - Vector2i(1, 1));
	for (int z = min_cell.y; z <= max_cell.y; ++z) {
		for (int x = min_cell.x; x <= max_cell.x; ++x) {
			_refresh_changed_height_cell(Vector2i(x, z));
		}
	}
#ifdef TOOLS_ENABLED
	_queue_overview_update(Rect2i(min_cell, max_cell - min_cell + Vector2i(1, 1)));
#endif
	emit_signal(SNAME("terrain_edited"));
}

const Ref<ShaderMaterial> &Terrain::_get_ground_material() const {
	if (preview_material.is_null()) {
		preview_material = create_crimson_terrain_ground_material();
		configure_ground_material(preview_material);
	}
	return preview_material;
}

Ref<ArrayMesh> Terrain::_make_tile_mesh(Vector2i p_cell, bool p_collision) const {
	ERR_FAIL_COND_V(!_has_height_data() || !_is_valid_cell(p_cell), Ref<ArrayMesh>());

	const int vertices_per_side = height_segments_per_cell + 1;
	const int width = _sample_width();
	const int depth = _sample_depth();
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector2i start = p_cell * height_segments_per_cell;
	const float *samples = heights.ptr();

	PackedVector3Array vertices;
	vertices.resize(vertices_per_side * vertices_per_side);
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedColorArray paint_colors;
	if (!p_collision) {
		normals.resize(vertices.size());
		uvs.resize(vertices.size());
		if (has_paint_at_cell(p_cell)) {
			paint_colors.resize(vertices.size());
		}
	}
	PackedInt32Array indices;
	indices.resize(height_segments_per_cell * height_segments_per_cell * 6);
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *paint_color = paint_colors.is_empty() ? nullptr : paint_colors.ptrw();
	int32_t *index = indices.ptrw();
	const bool cell_has_legacy_holes = height_visibility.has(p_cell);
	const bool filter_indices = p_collision ? has_height_visibility_at_cell(p_cell) : cell_has_legacy_holes;
	const HashSet<Vector2i> *inactive = inactive_terrain_components.is_empty() ? nullptr : &inactive_terrain_components;

	for (int z = 0; z < vertices_per_side; ++z) {
		const int global_z = start.y + z;
		for (int x = 0; x < vertices_per_side; ++x) {
			const int global_x = start.x + x;
			const float height = samples[global_z * width + global_x];
			*vertex++ = Vector3(x * step, height, z * step);
			if (!p_collision) {
				*normal++ = CrimsonTerrainMeshGeometry::sample_normal(samples, width, depth, global_x, global_z, 1, step, landscape_quad_diagonal, inactive, height_segments_per_cell);
				*uv++ = Vector2(global_x * step, global_z * step);
			}
			if (paint_color) {
				*paint_color++ = _get_coarse_paint_color(Vector2(global_x, global_z) * (real_t(SEGMENTS_PER_CELL) / height_segments_per_cell));
			}
		}
	}

	for (int z = 0; z < height_segments_per_cell; ++z) {
		for (int x = 0; x < height_segments_per_cell; ++x) {
			if (filter_indices && (p_collision ? is_height_quad_hidden(start + Vector2i(x, z)) : _is_legacy_height_quad_hidden(start + Vector2i(x, z)))) {
				continue;
			}
			const int northwest = z * vertices_per_side + x;
			const int northeast = northwest + 1;
			const int southwest = northwest + vertices_per_side;
			const int southeast = southwest + 1;
			CrimsonTerrainMeshGeometry::write_quad(index, northwest, northeast, southwest, southeast, landscape_quad_diagonal);
		}
	}
	if (filter_indices) {
		indices.resize(index - indices.ptr());
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	if (indices.is_empty()) {
		return mesh;
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_INDEX] = indices;
	if (!p_collision) {
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
	}
	if (!paint_colors.is_empty()) {
		arrays[Mesh::ARRAY_COLOR] = paint_colors;
	}
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	if (p_collision) {
		return mesh;
	}
	mesh->surface_set_material(0, _get_ground_material());
	const CrimsonTerrainRenderLOD::SectionLayout section_layout = CrimsonTerrainRenderLOD::get_section_layout(height_segments_per_cell);
	if (landscape_quad_diagonal && section_layout.is_valid()) {
		const Ref<Image> lod_heightmap = CrimsonTerrainRenderLOD::create_heightmap(section_layout, vertices, normals);
		if (lod_heightmap.is_valid()) {
			mesh->set_meta(SNAME("terrain_visual_lod_version"), CrimsonTerrainRenderLOD::DATA_VERSION);
			mesh->set_meta(SNAME("terrain_visual_lod_heightmap"), lod_heightmap);
		}
	}
	return mesh;
}

void Terrain::_refresh_preview_cell(Vector2i p_cell) {
	MeshInstance3D *const *existing = preview_cells.getptr(p_cell);
	MeshInstance3D *mesh_instance = existing ? *existing : nullptr;
	if (!mesh_instance) {
		mesh_instance = memnew(MeshInstance3D);
		mesh_instance->set_name(vformat("PreviewCell_%d_%d", p_cell.x, p_cell.y));
		mesh_instance->set_position(Vector3(real_t(p_cell.x) * cell_size, 0, real_t(p_cell.y) * cell_size));
		add_child(mesh_instance, false, INTERNAL_MODE_BACK);
		preview_cells.insert(p_cell, mesh_instance);
	}
	mesh_instance->set_mesh(_make_tile_mesh(p_cell));
#ifdef TOOLS_ENABLED
	mesh_instance->set_visible(!editor_hidden_level_cells.has(p_cell));
	_set_preview_cell_ground_material(p_cell, mesh_instance, true);
	const Ref<ShaderMaterial> terrain_material = mesh_instance->get_material_override();
	if (terrain_material.is_valid()) {
		configure_height_visibility_material(terrain_material, Rect2i(p_cell, Vector2i(1, 1)));
		configure_visual_lod(terrain_material, mesh_instance->get_mesh(), p_cell);
		_refresh_preview_visual_lod_neighbors(p_cell, terrain_material);
	}
	_apply_landscape_visualization(mesh_instance, Rect2i(p_cell, Vector2i(1, 1)), height_segments_per_cell);
#endif
}

void Terrain::_remove_cell_preview(Vector2i p_cell) {
#ifdef TOOLS_ENABLED
	brush_preview_cells.erase(p_cell);
	editor_view_preview_cells.erase(p_cell);
#endif
	if (MeshInstance3D *const *found = preview_cells.getptr(p_cell)) {
		MeshInstance3D *cell = *found;
		preview_cells.erase(p_cell);
		remove_child(cell);
		cell->queue_free();
	}
}

void Terrain::set_cell_preview_visible(Vector2i p_cell, bool p_visible) {
	if (!p_visible) {
		_remove_cell_preview(p_cell);
#ifdef TOOLS_ENABLED
		if (_is_valid_cell(p_cell)) {
			const bool was_loaded = Engine::get_singleton()->is_editor_hint() && is_editor_terrain_component_loaded(p_cell);
			hidden_overview_cells.insert(p_cell);
			selected_terrain_components.erase(p_cell);
			_queue_overview_update(Rect2i(p_cell, Vector2i(1, 1)));
			if (was_loaded) {
				emit_signal(SNAME("terrain_component_residency_changed"));
			}
		}
#endif
		return;
	}
	int manual_preview_count = preview_cells.size();
#ifdef TOOLS_ENABLED
	if (has_terrain_component(p_cell) && hidden_overview_cells.erase(p_cell)) {
		_queue_overview_update(Rect2i(p_cell, Vector2i(1, 1)));
		if (Engine::get_singleton()->is_editor_hint() && is_editor_terrain_component_loaded(p_cell)) {
			emit_signal(SNAME("terrain_component_residency_changed"));
		}
	}
	manual_preview_count -= brush_preview_cells.size() + editor_view_preview_cells.size();
	if (manual_preview_count < MAX_CELL_PREVIEWS) {
		brush_preview_cells.erase(p_cell);
		editor_view_preview_cells.erase(p_cell);
	}
#endif
	if (Engine::get_singleton()->is_editor_hint() && is_inside_tree() && has_terrain_component(p_cell) && _has_height_data() &&
			!preview_cells.has(p_cell) && manual_preview_count < MAX_CELL_PREVIEWS) {
		_refresh_preview_cell(p_cell);
#ifdef TOOLS_ENABLED
		_queue_overview_update(Rect2i(p_cell, Vector2i(1, 1)));
#endif
	}
}

bool Terrain::is_cell_preview_visible(Vector2i p_cell) const {
	MeshInstance3D *const *cell = preview_cells.getptr(p_cell);
	return cell && (*cell)->is_visible_in_tree();
}

Variant Terrain::pick_surface(const Vector3 &p_origin, const Vector3 &p_direction) const {
	if (!p_origin.is_finite() || !p_direction.is_finite()) {
		return Variant();
	}
	Vector3 hit;
#ifdef TOOLS_ENABLED
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	if (world && world->has_meta(SNAME("creation_kit_preview"))) {
		// The Kit streams visual tiles only. Trace the authored triangles in
		// their original frame, respecting visibility holes on both faces.
		const Vector3 offset = world->get_global_transform().basis.xform(world->get_origin_offset());
		if (raycast_height_editor(p_origin + offset, p_direction, hit, false)) {
			return hit - offset;
		}
		return Variant();
	}
#endif
	if (raycast_editor(p_origin, p_direction, hit)) {
		return hit;
	}
	return Variant();
}

bool Terrain::raycast_editor(const Vector3 &p_global_from, const Vector3 &p_global_dir, Vector3 &r_global_hit) const {
	if (!is_visible_in_tree() || !_has_height_data()) {
		return false;
	}
	const Transform3D inverse = get_global_transform().affine_inverse();
	const Vector3 origin = inverse.xform(p_global_from);
	const Vector3 direction = inverse.basis.xform(p_global_dir).normalized();
	if (direction.is_zero_approx()) {
		return false;
	}

	real_t best_distance = real_t(Math::INF);
	bool found = false;
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		MeshInstance3D *cell = entry.value;
		if (!cell->is_visible_in_tree()) {
			continue;
		}
#ifdef TOOLS_ENABLED
		if (Engine::get_singleton()->is_editor_hint() && !is_editor_terrain_component_loaded(entry.key)) {
			continue;
		}
#endif
		const Ref<Mesh> mesh = cell->get_mesh();
		const Vector3 from = origin - cell->get_position();
		if (mesh.is_null() || !mesh->get_aabb().grow(0.01).intersects_ray(from, direction)) {
			continue;
		}
		const Ref<TriangleMesh> triangles = mesh->generate_triangle_mesh();
		Vector3 hit;
		Vector3 normal;
		if (triangles.is_valid() && triangles->intersect_ray(from, direction, hit, normal)) {
			const real_t distance = from.distance_squared_to(hit);
			if (distance < best_distance) {
				best_distance = distance;
				r_global_hit = to_global(hit + cell->get_position());
				found = true;
			}
		}
	}
#ifdef TOOLS_ENABLED
	Vector3 overview_hit;
	if (_raycast_overview(origin, direction, Math::sqrt(best_distance), overview_hit)) {
		r_global_hit = to_global(overview_hit);
		return true;
	}
#endif
	return found;
}
