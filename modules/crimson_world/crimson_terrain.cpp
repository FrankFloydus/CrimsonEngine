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

#include "crimson_terrain_ground_material.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_undo_redo_manager.h"
#endif

#include <cstring>

void CrimsonTerrain::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create_flat", "cell_count", "cell_size"), &CrimsonTerrain::create_flat);
	ClassDB::bind_method(D_METHOD("can_extend_to_region", "region"), &CrimsonTerrain::can_extend_to_region);
	ClassDB::bind_method(D_METHOD("extend_to_region", "region"), &CrimsonTerrain::extend_to_region);
	ClassDB::bind_method(D_METHOD("set_terrain_layout", "cell_count", "heights", "preview_region"), &CrimsonTerrain::set_terrain_layout);
	ClassDB::bind_method(D_METHOD("get_region_bounds", "region"), &CrimsonTerrain::get_region_bounds);
	ClassDB::bind_method(D_METHOD("_set_cell_count", "cell_count"), &CrimsonTerrain::_set_cell_count);
	ClassDB::bind_method(D_METHOD("get_cell_count"), &CrimsonTerrain::get_cell_count);
	ClassDB::bind_method(D_METHOD("_set_cell_size", "cell_size"), &CrimsonTerrain::_set_cell_size);
	ClassDB::bind_method(D_METHOD("get_cell_size"), &CrimsonTerrain::get_cell_size);
	ClassDB::bind_method(D_METHOD("has_terrain"), &CrimsonTerrain::has_terrain);
	ClassDB::bind_method(D_METHOD("has_unsaved_changes"), &CrimsonTerrain::has_unsaved_changes);
	ClassDB::bind_method(D_METHOD("get_heights"), &CrimsonTerrain::get_heights);
	ClassDB::bind_method(D_METHOD("set_heights", "heights"), &CrimsonTerrain::set_heights);
	ClassDB::bind_method(D_METHOD("apply_height_brush", "global_hit", "radius", "amount"), &CrimsonTerrain::apply_height_brush);
	ClassDB::bind_method(D_METHOD("flatten_height_brush", "global_hit", "radius", "amount", "global_height"), &CrimsonTerrain::flatten_height_brush);
	ClassDB::bind_method(D_METHOD("apply_height_brush_with_falloff", "global_hit", "radius", "amount", "falloff"), &CrimsonTerrain::apply_height_brush_with_falloff);
	ClassDB::bind_method(D_METHOD("flatten_height_brush_with_falloff", "global_hit", "radius", "amount", "global_height", "falloff"), &CrimsonTerrain::flatten_height_brush_with_falloff);
	ClassDB::bind_method(D_METHOD("smooth_height_brush", "global_hit", "radius", "strength", "falloff"), &CrimsonTerrain::smooth_height_brush);
	ClassDB::bind_method(D_METHOD("apply_mountain_ridge", "global_points", "width", "rise"), &CrimsonTerrain::apply_mountain_ridge);
	ClassDB::bind_method(D_METHOD("set_storage_path", "path"), &CrimsonTerrain::set_storage_path);
	ClassDB::bind_method(D_METHOD("get_storage_path"), &CrimsonTerrain::get_storage_path);
	ClassDB::bind_method(D_METHOD("get_cell_scene_path", "cell"), &CrimsonTerrain::get_cell_scene_path);
	ClassDB::bind_method(D_METHOD("get_distant_heightfield_path"), &CrimsonTerrain::get_distant_heightfield_path);
	ClassDB::bind_method(D_METHOD("save_terrain"), &CrimsonTerrain::save_terrain);
	ClassDB::bind_method(D_METHOD("bake_distant_terrain"), &CrimsonTerrain::bake_distant_terrain);
	ClassDB::bind_method(D_METHOD("set_cell_preview_visible", "cell", "visible"), &CrimsonTerrain::set_cell_preview_visible);
	ClassDB::bind_method(D_METHOD("is_cell_preview_visible", "cell"), &CrimsonTerrain::is_cell_preview_visible);
	ClassDB::bind_method(D_METHOD("set_show_terrain_overview", "enabled"), &CrimsonTerrain::set_show_terrain_overview);
	ClassDB::bind_method(D_METHOD("get_show_terrain_overview"), &CrimsonTerrain::get_show_terrain_overview);
	ClassDB::bind_method(D_METHOD("set_water_enabled", "enabled"), &CrimsonTerrain::set_water_enabled);
	ClassDB::bind_method(D_METHOD("get_water_enabled"), &CrimsonTerrain::get_water_enabled);
	ClassDB::bind_method(D_METHOD("set_water_scene_reflections", "enabled"), &CrimsonTerrain::set_water_scene_reflections);
	ClassDB::bind_method(D_METHOD("get_water_scene_reflections"), &CrimsonTerrain::get_water_scene_reflections);
	ClassDB::bind_method(D_METHOD("set_water_level", "level"), &CrimsonTerrain::set_water_level);
	ClassDB::bind_method(D_METHOD("get_water_level"), &CrimsonTerrain::get_water_level);
	ClassDB::bind_method(D_METHOD("set_water_profile", "profile"), &CrimsonTerrain::set_water_profile);
	ClassDB::bind_method(D_METHOD("get_water_profile"), &CrimsonTerrain::get_water_profile);
	ClassDB::bind_method(D_METHOD("set_water_flow_map", "texture"), &CrimsonTerrain::set_water_flow_map);
	ClassDB::bind_method(D_METHOD("get_water_flow_map"), &CrimsonTerrain::get_water_flow_map);
	ClassDB::bind_method(D_METHOD("set_water_flow_speed", "speed"), &CrimsonTerrain::set_water_flow_speed);
	ClassDB::bind_method(D_METHOD("get_water_flow_speed"), &CrimsonTerrain::get_water_flow_speed);
	ClassDB::bind_method(D_METHOD("set_water_reflection_sky", "top", "horizon", "lower"), &CrimsonTerrain::set_water_reflection_sky, DEFVAL(Color()));
	ClassDB::bind_method(D_METHOD("set_water_reflection_key", "direction", "radiance"), &CrimsonTerrain::set_water_reflection_key);
	ClassDB::bind_method(D_METHOD("set_water_solar_light", "direction", "radiance"), &CrimsonTerrain::set_water_solar_light);
	ClassDB::bind_method(D_METHOD("set_water_weather_tint", "tint"), &CrimsonTerrain::set_water_weather_tint);
	ClassDB::bind_method(D_METHOD("set_water_weather_rain", "intensity"), &CrimsonTerrain::set_water_weather_rain);

	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2I, "cell_count", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_cell_count", "get_cell_count");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "cell_size", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_cell_size", "get_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "storage_path", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_storage_path", "get_storage_path");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "show_terrain_overview"), "set_show_terrain_overview", "get_show_terrain_overview");
	ADD_GROUP("Water", "water_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "water_enabled"), "set_water_enabled", "get_water_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "water_scene_reflections"), "set_water_scene_reflections", "get_water_scene_reflections");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_level", PROPERTY_HINT_RANGE, "-1000,1000,0.1,or_less,or_greater,suffix:m"), "set_water_level", "get_water_level");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "water_profile", PROPERTY_HINT_RESOURCE_TYPE, "CrimsonWaterProfile"), "set_water_profile", "get_water_profile");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "water_flow_map", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_water_flow_map", "get_water_flow_map");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "water_flow_speed", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater,suffix:m/s"), "set_water_flow_speed", "get_water_flow_speed");

	ADD_SIGNAL(MethodInfo("terrain_cells_changed"));
	ADD_SIGNAL(MethodInfo("terrain_edited"));
	ADD_SIGNAL(MethodInfo("water_settings_changed"));
	_bind_terrain_paint_methods();
}

void CrimsonTerrain::set_water_profile(const Ref<CrimsonWaterProfile> &p_profile) {
	if (water_profile == p_profile) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_update_water_profile_uniforms);
	if (water_profile.is_valid()) {
		water_profile->disconnect_changed(changed);
	}
	water_profile = p_profile;
	if (water_profile.is_valid()) {
		water_profile->connect_changed(changed);
	}
	_update_water_profile_uniforms();
}

void CrimsonTerrain::_notification(int p_what) {
	if (p_what == NOTIFICATION_READY) {
		_refresh_water_surface();
	} else if (p_what == NOTIFICATION_INTERNAL_PROCESS) {
		_update_water_view();
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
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
		if (EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton()) {
			const Callable changed = callable_mp(this, &CrimsonTerrain::_on_ground_material_history_changed);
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
	if (p_what == NOTIFICATION_EDITOR_PRE_SAVE && _has_height_data()) {
		const Error error = save_terrain();
		if (error != OK) {
			ERR_PRINT(vformat("Could not save terrain to %s (error %d).", storage_path, error));
		}
	}
#endif
}

int CrimsonTerrain::_sample_width() const {
	return cell_count.x * SEGMENTS_PER_CELL + 1;
}

int CrimsonTerrain::_sample_depth() const {
	return cell_count.y * SEGMENTS_PER_CELL + 1;
}

bool CrimsonTerrain::has_terrain() const {
	return cell_count.x > 0 && cell_count.y > 0;
}

bool CrimsonTerrain::_has_height_data() const {
	return has_terrain() && heights.size() == _sample_width() * _sample_depth();
}

bool CrimsonTerrain::_is_valid_cell(Vector2i p_cell) const {
	return p_cell.x >= 0 && p_cell.y >= 0 && p_cell.x < cell_count.x && p_cell.y < cell_count.y;
}

void CrimsonTerrain::_set_cell_count(Vector2i p_count) {
	ERR_FAIL_COND(p_count != Vector2i() && (p_count.x < 1 || p_count.y < 1 || p_count.x > MAX_CELLS_PER_AXIS || p_count.y > MAX_CELLS_PER_AXIS));
	cell_count = p_count;
}

void CrimsonTerrain::_set_cell_size(int p_cell_size) {
	ERR_FAIL_COND(p_cell_size < 1);
	cell_size = p_cell_size;
}

bool CrimsonTerrain::create_flat(Vector2i p_cell_count, int p_cell_size) {
	ERR_FAIL_COND_V(has_terrain(), false);
	ERR_FAIL_COND_V(p_cell_count.x < 1 || p_cell_count.y < 1 || p_cell_count.x > MAX_CELLS_PER_AXIS || p_cell_count.y > MAX_CELLS_PER_AXIS || p_cell_size < 1, false);

	PackedFloat32Array initial_heights;
	const int width = p_cell_count.x * SEGMENTS_PER_CELL + 1;
	const int depth = p_cell_count.y * SEGMENTS_PER_CELL + 1;
	ERR_FAIL_COND_V(initial_heights.resize(width * depth) != OK, false);
	initial_heights.fill(0.0f);

	cell_count = p_cell_count;
	cell_size = p_cell_size;
	heights = initial_heights;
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
	emit_signal(SNAME("terrain_cells_changed"));
	return true;
}

bool CrimsonTerrain::_get_extension_size(const Rect2i &p_region, Vector2i &r_count) const {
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

bool CrimsonTerrain::can_extend_to_region(const Rect2i &p_region) const {
	Vector2i count;
	return _get_extension_size(p_region, count);
}

Error CrimsonTerrain::extend_to_region(const Rect2i &p_region) {
	Vector2i new_count;
	if (!_get_extension_size(p_region, new_count)) {
		return ERR_INVALID_PARAMETER;
	}

	const int old_width = _sample_width();
	const int old_depth = _sample_depth();
	const int new_width = new_count.x * SEGMENTS_PER_CELL + 1;
	const int new_depth = new_count.y * SEGMENTS_PER_CELL + 1;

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
			const real_t ratio = 1.0 - real_t(MIN(from_edge, SEGMENTS_PER_CELL)) / SEGMENTS_PER_CELL;
			row[x] = edge_row[MIN(x, old_width - 1)] * ratio * ratio * (3.0 - 2.0 * ratio);
		}
	}

	set_terrain_layout(new_count, expanded, p_region);
	return OK;
}

void CrimsonTerrain::set_terrain_layout(Vector2i p_cell_count, const PackedFloat32Array &p_heights, const Rect2i &p_preview_region) {
	ERR_FAIL_COND(!Engine::get_singleton()->is_editor_hint() || !_has_height_data());
	ERR_FAIL_COND(p_cell_count.x < 1 || p_cell_count.y < 1 || p_cell_count.x > MAX_CELLS_PER_AXIS || p_cell_count.y > MAX_CELLS_PER_AXIS);
	const int next_width = p_cell_count.x * SEGMENTS_PER_CELL + 1;
	const int next_depth = p_cell_count.y * SEGMENTS_PER_CELL + 1;
	ERR_FAIL_COND(p_heights.size() != next_width * next_depth);
	if (p_cell_count == cell_count) {
		set_heights(p_heights);
		return;
	}

	const Vector2i previous_count = cell_count;
	const Rect2i previous_area(Vector2i(), previous_count);
	const Vector2i overlap = previous_count.min(p_cell_count);
	const int previous_width = _sample_width();
	const size_t shared_row_bytes = (overlap.x * SEGMENTS_PER_CELL + 1) * sizeof(float);
	bool shared_heights_changed = false;
	for (int z = 0; z <= overlap.y * SEGMENTS_PER_CELL; ++z) {
		if (std::memcmp(heights.ptr() + z * previous_width, p_heights.ptr() + z * next_width, shared_row_bytes) != 0) {
			shared_heights_changed = true;
			break;
		}
	}

	cell_count = p_cell_count;
	heights = p_heights;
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

AABB CrimsonTerrain::get_region_bounds(const Rect2i &p_region) const {
	const Rect2i region = Rect2i(Vector2i(), cell_count).intersection(p_region);
	if (!_has_height_data() || !region.has_area()) {
		return AABB();
	}

	const Vector2i start = region.position * SEGMENTS_PER_CELL;
	const Vector2i end = region.get_end() * SEGMENTS_PER_CELL;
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

String CrimsonTerrain::get_cell_scene_path(Vector2i p_cell) const {
	if (!_is_valid_cell(p_cell) || storage_path.is_empty()) {
		return String();
	}
	return storage_path.path_join(vformat("cell_%d_%d.scn", p_cell.x, p_cell.y));
}

String CrimsonTerrain::get_distant_heightfield_path() const {
	return storage_path.path_join("heightfield_lod.res");
}

void CrimsonTerrain::_load_heightfield() {
	const String path = storage_path.path_join("heightfield.res");
	const Ref<Image> heightfield = ResourceLoader::load(path, "Image", ResourceFormatLoader::CACHE_MODE_IGNORE);
	ERR_FAIL_COND_MSG(heightfield.is_null() || heightfield->get_format() != Image::FORMAT_RF ||
					heightfield->has_mipmaps() || heightfield->get_width() != _sample_width() || heightfield->get_height() != _sample_depth(),
			vformat("Invalid or missing terrain heightfield at %s.", path));
	const PackedByteArray bytes = heightfield->get_data();
	const int sample_count = _sample_width() * _sample_depth();
	ERR_FAIL_COND(bytes.size() != int64_t(sample_count) * sizeof(float));
	const Error error = heights.resize(sample_count);
	ERR_FAIL_COND(error != OK);
	std::memcpy(heights.ptrw(), bytes.ptr(), bytes.size());
	_load_paint_weights(heightfield);
	saved_cell_count = cell_count;
}

void CrimsonTerrain::_mark_saved() {
	saved_cell_count = cell_count;
	dirty_cells.clear();
	paint_palette_dirty = false;
	emit_signal(SNAME("terrain_cells_changed"));
	emit_signal(SNAME("terrain_edited"));
}

void CrimsonTerrain::set_heights(const PackedFloat32Array &p_heights) {
	ERR_FAIL_COND(!_has_height_data() || p_heights.size() != heights.size());
	const int width = _sample_width();
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
	const float *before = heights.ptr();
	const float *after = p_heights.ptr();
	for (int i = 0; i < heights.size(); ++i) {
		ERR_FAIL_COND(!Math::is_finite(after[i]));
		if (after[i] != before[i]) {
			_mark_height_sample_cells(Vector2i(i % width, i / width), changed_cells);
			changed = true;
		}
	}
	if (changed) {
		heights = p_heights;
		_update_changed_height_cells(changed_cells);
	}
}

void CrimsonTerrain::apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount) {
	apply_height_brush_with_falloff(p_global_hit, p_radius, p_amount, 1.0);
}

void CrimsonTerrain::flatten_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height) {
	flatten_height_brush_with_falloff(p_global_hit, p_radius, p_amount, p_global_height, 1.0);
}

void CrimsonTerrain::apply_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff) {
	_apply_height_brush(p_global_hit, p_radius, p_amount, p_falloff, false, 0.0);
}

void CrimsonTerrain::flatten_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height, real_t p_falloff) {
	if (p_amount <= 0 || !Math::is_finite(p_global_height)) {
		return;
	}
	const real_t local_height = to_local(Vector3(p_global_hit.x, p_global_height, p_global_hit.z)).y;
	if (Math::is_finite(local_height)) {
		_apply_height_brush(p_global_hit, p_radius, p_amount, p_falloff, true, local_height);
	}
}

Rect2i CrimsonTerrain::_get_brush_samples(const Vector2 &p_center, real_t p_radius, bool &r_single_sample) const {
	const Vector2 limit(_sample_width() - 1, _sample_depth() - 1);
	const Vector2 nearest = p_center.round();
	r_single_sample = p_center.x >= 0.0 && p_center.y >= 0.0 && p_center.x <= limit.x && p_center.y <= limit.y &&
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

void CrimsonTerrain::_apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff, bool p_flatten, real_t p_local_height) {
	if (!_has_height_data() || p_radius <= 0 || p_amount == 0 || !Math::is_finite(p_radius) || !Math::is_finite(p_amount) || !Math::is_finite(p_falloff)) {
		return;
	}

	const Vector3 local_hit = to_local(p_global_hit);
	if (!local_hit.is_finite()) {
		return;
	}
	const real_t step = real_t(cell_size) / SEGMENTS_PER_CELL;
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
	float *samples = heights.ptrw();
	const real_t falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));

	for (int z = bounds.position.y; z < end.y; ++z) {
		for (int x = bounds.position.x; x < end.x; ++x) {
			const real_t weight = single_sample ? real_t(1.0) : _height_brush_falloff(center.distance_to(Vector2(x, z)) / sample_radius, falloff);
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

void CrimsonTerrain::_refresh_changed_height_cell(Vector2i p_cell) {
	dirty_cells.insert(p_cell);
	if (preview_cells.has(p_cell)) {
		_refresh_preview_cell(p_cell);
	}
}

void CrimsonTerrain::_mark_height_sample_cells(Vector2i p_sample, uint8_t *r_changed_cells) const {
	const Vector2i first = (p_sample - Vector2i(2, 2)).max(Vector2i()) / SEGMENTS_PER_CELL;
	const Vector2i last = ((p_sample + Vector2i(1, 1)) / SEGMENTS_PER_CELL).min(cell_count - Vector2i(1, 1));
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			r_changed_cells[z * cell_count.x + x] = 1;
		}
	}
}

void CrimsonTerrain::_update_changed_height_cells(const uint8_t *p_changed_cells) {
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

void CrimsonTerrain::_update_changed_samples(Vector2i p_first, Vector2i p_last) {
	// Normals use the samples on both sides of an edge. Include neighboring cells
	// even when the brush changes a sample one grid step away from their edge.
	const Vector2i min_cell = (p_first - Vector2i(2, 2)).max(Vector2i()) / SEGMENTS_PER_CELL;
	const Vector2i max_cell = ((p_last + Vector2i(1, 1)) / SEGMENTS_PER_CELL).min(cell_count - Vector2i(1, 1));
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

const Ref<ShaderMaterial> &CrimsonTerrain::_get_ground_material() const {
	if (preview_material.is_null()) {
		preview_material = create_crimson_terrain_ground_material();
		configure_ground_material(preview_material);
	}
	return preview_material;
}

Ref<ArrayMesh> CrimsonTerrain::_make_tile_mesh(Vector2i p_cell) const {
	ERR_FAIL_COND_V(!_has_height_data() || !_is_valid_cell(p_cell), Ref<ArrayMesh>());

	constexpr int vertices_per_side = SEGMENTS_PER_CELL + 1;
	const int width = _sample_width();
	const int depth = _sample_depth();
	const real_t step = real_t(cell_size) / SEGMENTS_PER_CELL;
	const Vector2i start = p_cell * SEGMENTS_PER_CELL;
	const float *samples = heights.ptr();

	PackedVector3Array vertices;
	vertices.resize(vertices_per_side * vertices_per_side);
	PackedVector3Array normals;
	normals.resize(vertices.size());
	PackedVector2Array uvs;
	uvs.resize(vertices.size());
	PackedColorArray paint_colors;
	if (has_paint_at_cell(p_cell)) {
		paint_colors.resize(vertices.size());
	}
	PackedInt32Array indices;
	indices.resize(SEGMENTS_PER_CELL * SEGMENTS_PER_CELL * 6);
	Vector3 *vertex = vertices.ptrw();
	Vector3 *normal = normals.ptrw();
	Vector2 *uv = uvs.ptrw();
	Color *paint_color = paint_colors.is_empty() ? nullptr : paint_colors.ptrw();
	int32_t *index = indices.ptrw();

	for (int z = 0; z < vertices_per_side; ++z) {
		const int global_z = start.y + z;
		const int north = MAX(global_z - 1, 0);
		const int south = MIN(global_z + 1, depth - 1);
		for (int x = 0; x < vertices_per_side; ++x) {
			const int global_x = start.x + x;
			const int west = MAX(global_x - 1, 0);
			const int east = MIN(global_x + 1, width - 1);
			const float height = samples[global_z * width + global_x];
			const real_t dx = (samples[global_z * width + west] - samples[global_z * width + east]) / ((east - west) * step);
			const real_t dz = (samples[north * width + global_x] - samples[south * width + global_x]) / ((south - north) * step);
			*vertex++ = Vector3(x * step, height, z * step);
			*normal++ = Vector3(dx, 1, dz).normalized();
			*uv++ = Vector2(global_x * step, global_z * step);
			if (paint_color) {
				*paint_color++ = get_paint_vertex_color(paint_weights, Vector2i(global_x, global_z));
			}
		}
	}

	for (int z = 0; z < SEGMENTS_PER_CELL; ++z) {
		for (int x = 0; x < SEGMENTS_PER_CELL; ++x) {
			const int northwest = z * vertices_per_side + x;
			const int northeast = northwest + 1;
			const int southwest = northwest + vertices_per_side;
			const int southeast = southwest + 1;
			*index++ = northwest;
			*index++ = northeast;
			*index++ = southwest;
			*index++ = northeast;
			*index++ = southeast;
			*index++ = southwest;
		}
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
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	mesh->surface_set_material(0, _get_ground_material());
	return mesh;
}

void CrimsonTerrain::_refresh_preview_cell(Vector2i p_cell) {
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
	_set_preview_cell_paint_material(p_cell, mesh_instance);
#endif
}

void CrimsonTerrain::_remove_cell_preview(Vector2i p_cell) {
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

void CrimsonTerrain::set_cell_preview_visible(Vector2i p_cell, bool p_visible) {
	if (!p_visible) {
		_remove_cell_preview(p_cell);
#ifdef TOOLS_ENABLED
		if (_is_valid_cell(p_cell)) {
			hidden_overview_cells.insert(p_cell);
			_queue_overview_update(Rect2i(p_cell, Vector2i(1, 1)));
		}
#endif
		return;
	}
	int manual_preview_count = preview_cells.size();
#ifdef TOOLS_ENABLED
	manual_preview_count -= brush_preview_cells.size() + editor_view_preview_cells.size();
	if (manual_preview_count < MAX_CELL_PREVIEWS) {
		brush_preview_cells.erase(p_cell);
		editor_view_preview_cells.erase(p_cell);
	}
#endif
	if (Engine::get_singleton()->is_editor_hint() && is_inside_tree() && _is_valid_cell(p_cell) && _has_height_data() &&
			!preview_cells.has(p_cell) && manual_preview_count < MAX_CELL_PREVIEWS) {
		_refresh_preview_cell(p_cell);
#ifdef TOOLS_ENABLED
		hidden_overview_cells.erase(p_cell);
		_queue_overview_update(Rect2i(p_cell, Vector2i(1, 1)));
#endif
	}
}

bool CrimsonTerrain::is_cell_preview_visible(Vector2i p_cell) const {
	MeshInstance3D *const *cell = preview_cells.getptr(p_cell);
	return cell && (*cell)->is_visible_in_tree();
}

bool CrimsonTerrain::raycast_editor(const Vector3 &p_global_from, const Vector3 &p_global_dir, Vector3 &r_global_hit) const {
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
