/**************************************************************************/
/*  streaming_world.cpp                                                 */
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

#include "streaming_world.h"

#include "crimson_river.h"
#include "crimson_terrain.h"
#include "crimson_terrain_ground_material.h"
#include "player_character.h"
#include "streaming_world_landmark.h"

#include "core/config/engine.h"
#include "core/input/input_event.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/3d/label_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/main/instance_placeholder.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/box_shape_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"
#include "servers/display/display_server.h"
#include "servers/physics_3d/direct_states/physics_direct_space_state_3d.h"

#ifdef TOOLS_ENABLED
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#endif

namespace {
constexpr int MAX_WORLD_SIZE = 1'000'000;
constexpr int MAX_TEST_CELLS = 4096;
constexpr int MAX_PREVIEW_CELLS = 512;
constexpr int MAX_GRID_LINES_PER_AXIS = 256;
constexpr int MAX_CHANGES_PER_TICK = 8;
constexpr int REBASE_AFTER_CELLS = 4;
constexpr real_t TILE_THICKNESS = 0.35;
constexpr real_t PLAYTEST_SPAWN_CLEARANCE = 0.15;
constexpr real_t PLAYTEST_SUPPORT_TOLERANCE = 0.35;
} // namespace

void StreamingWorldCell::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == SNAME("visible")) {
		// Cell visibility controls the editor preview. Saving must keep the cell loaded on reopen.
		p_property.usage &= ~PROPERTY_USAGE_STORAGE;
	}
}

void StreamingWorld::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_world_size", "size"), &StreamingWorld::set_world_size);
	ClassDB::bind_method(D_METHOD("get_world_size"), &StreamingWorld::get_world_size);
	ClassDB::bind_method(D_METHOD("set_cell_size", "size"), &StreamingWorld::set_cell_size);
	ClassDB::bind_method(D_METHOD("get_cell_size"), &StreamingWorld::get_cell_size);
	ClassDB::bind_method(D_METHOD("set_load_distance", "distance"), &StreamingWorld::set_load_distance);
	ClassDB::bind_method(D_METHOD("get_load_distance"), &StreamingWorld::get_load_distance);
	ClassDB::bind_method(D_METHOD("set_show_cell_grid", "show"), &StreamingWorld::set_show_cell_grid);
	ClassDB::bind_method(D_METHOD("get_show_cell_grid"), &StreamingWorld::get_show_cell_grid);
	ClassDB::bind_method(D_METHOD("set_show_cell_coordinates", "show"), &StreamingWorld::set_show_cell_coordinates);
	ClassDB::bind_method(D_METHOD("get_show_cell_coordinates"), &StreamingWorld::get_show_cell_coordinates);
	ClassDB::bind_method(D_METHOD("set_streaming_source", "path"), &StreamingWorld::set_streaming_source);
	ClassDB::bind_method(D_METHOD("get_streaming_source"), &StreamingWorld::get_streaming_source);
	ClassDB::bind_method(D_METHOD("get_cell_count"), &StreamingWorld::get_cell_count);
	ClassDB::bind_method(D_METHOD("set_test_cells", "cells"), &StreamingWorld::set_test_cells);
	ClassDB::bind_method(D_METHOD("get_test_cells"), &StreamingWorld::get_test_cells);
	ClassDB::bind_method(D_METHOD("set_test_terrain_meshes", "meshes"), &StreamingWorld::set_test_terrain_meshes);
	ClassDB::bind_method(D_METHOD("get_test_terrain_meshes"), &StreamingWorld::get_test_terrain_meshes);
	ClassDB::bind_method(D_METHOD("has_test_cell", "cell"), &StreamingWorld::has_test_cell);
	ClassDB::bind_method(D_METHOD("has_authored_cell", "cell"), &StreamingWorld::has_authored_cell);
	ClassDB::bind_method(D_METHOD("get_test_cells_with_region", "region"), &StreamingWorld::get_test_cells_with_region);
	ClassDB::bind_method(D_METHOD("is_editor_cell_loaded", "cell"), &StreamingWorld::is_editor_cell_loaded);
	ClassDB::bind_method(D_METHOD("load_editor_region", "region"), &StreamingWorld::load_editor_region);
	ClassDB::bind_method(D_METHOD("unload_editor_region", "region"), &StreamingWorld::unload_editor_region);
	ClassDB::bind_method(D_METHOD("fill_test_cells", "region"), &StreamingWorld::fill_test_cells);
	ClassDB::bind_method(D_METHOD("get_origin_offset"), &StreamingWorld::get_origin_offset);
	ClassDB::bind_method(D_METHOD("get_diagnostics"), &StreamingWorld::get_diagnostics);

	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2I, "world_size", PROPERTY_HINT_RANGE, "1,1000000,1,suffix:m"), "set_world_size", "get_world_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "cell_size", PROPERTY_HINT_RANGE, "8,2048,1,suffix:m"), "set_cell_size", "get_cell_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "load_distance", PROPERTY_HINT_RANGE, "0,8192,1,suffix:m"), "set_load_distance", "get_load_distance");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "show_cell_grid"), "set_show_cell_grid", "get_show_cell_grid");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "show_cell_coordinates"), "set_show_cell_coordinates", "get_show_cell_coordinates");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "streaming_source", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_streaming_source", "get_streaming_source");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_INT64_ARRAY, "test_cells", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_test_cells", "get_test_cells");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "test_terrain_meshes", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_test_terrain_meshes", "get_test_terrain_meshes");

	ADD_SIGNAL(MethodInfo("world_cells_changed"));
	ADD_SIGNAL(MethodInfo("origin_shifted", PropertyInfo(Variant::VECTOR3, "origin_offset")));
}

bool StreamingWorld::_editor_mode() const {
	return Engine::get_singleton()->is_editor_hint();
}

void StreamingWorld::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY: {
			if (!cell_container) {
				_setup_materials();
				cell_container = memnew(Node3D);
				cell_container->set_name(_editor_mode() ? "EditorCells" : "LiveCells");
				add_child(cell_container, false, INTERNAL_MODE_BACK);
			}
			_index_terrain_cells();
			active = true;

			if (_editor_mode()) {
				if (CrimsonTerrain *terrain = get_heightfield_terrain()) {
					terrain->connect(SNAME("terrain_cells_changed"), callable_mp(this, &StreamingWorld::_notify_world_layout_changed));
				}
				if (Node *terrain_root = get_node_or_null(NodePath("TerrainCells"))) {
					terrain_root->connect(SNAME("child_order_changed"), callable_mp(this, &StreamingWorld::_index_terrain_cells), CONNECT_DEFERRED);
				}
				_update_grid();
#ifdef TOOLS_ENABLED
				set_process(show_cell_coordinates);
#endif
				_refresh_editor_tiles();
			} else {
				graphical = DisplayServer::get_singleton()->get_name() != "headless";
				if (graphical) {
					debug.setup(this);
					cheats.setup(this);
				}
				set_physics_process_priority(-100);
				set_physics_process(true);
				set_process_input(graphical);
				_apply_playtest_spawn();
				if (origin_cell != Vector2i()) {
					Node3D *source = _get_streaming_source();
					const Vector3 spawn_position = source ? source->get_global_position() : Vector3();
					_rebase_authored_content(source, _tile_position(origin_cell, Vector2i()));
					// A streaming source nested under an authored parent is already in the shifted frame.
					if (source && source->get_global_position() != spawn_position) {
						source->set_global_position(spawn_position);
						source->reset_physics_interpolation();
					}
				}
				if (CrimsonTerrain *terrain = get_heightfield_terrain()) {
					terrain->set_water_origin_cell(origin_cell);
					terrain->set_foliage_origin_offset(get_origin_offset());
					terrain->connect(SNAME("ground_material_changed"), callable_mp(this, &StreamingWorld::_refresh_ground_material));
					_refresh_ground_material();
				}
				_setup_distant_terrain();
				_index_distant_scenes();
				_update_runtime();
				_update_distant_scenes();
				_place_runtime_spawn_on_terrain();
			}
		} break;
#ifdef TOOLS_ENABLED
		case NOTIFICATION_PROCESS: {
			_update_cell_coordinates();
		} break;
#endif
		case NOTIFICATION_PHYSICS_PROCESS: {
			if (active && !_editor_mode()) {
				// Check support once the physics server has registered the startup cells.
				if (playtest_spawn_support_pending && !_validate_playtest_spawn_support()) {
					break;
				}
				_update_runtime();
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			active = false;
#ifdef TOOLS_ENABLED
			set_process(false);
#endif
			set_physics_process(false);
			set_process_input(false);
			if (!_editor_mode()) {
				if (CrimsonTerrain *terrain = get_heightfield_terrain()) {
					const Callable refresh = callable_mp(this, &StreamingWorld::_refresh_ground_material);
					if (terrain->is_connected(SNAME("ground_material_changed"), refresh)) {
						terrain->disconnect(SNAME("ground_material_changed"), refresh);
					}
				}
			}
			distant_terrain.clear();
			distant_scenes.clear();
			cell_ground_materials.clear();
			ground_material.unref();
			distant_ground_material.unref();
			cheats.close();
		} break;
	}
}

void StreamingWorld::set_world_size(Vector2i p_size) {
	p_size.x = CLAMP(p_size.x, 1, MAX_WORLD_SIZE);
	p_size.y = CLAMP(p_size.y, 1, MAX_WORLD_SIZE);
	if (world_size == p_size) {
		return;
	}
	world_size = p_size;
	_notify_world_layout_changed();
}

void StreamingWorld::set_cell_size(int p_size) {
	p_size = CLAMP(p_size, 8, 2048);
	if (cell_size == p_size) {
		return;
	}
	cell_size = p_size;
	_notify_world_layout_changed();
}

void StreamingWorld::set_load_distance(int p_distance) {
	load_distance = CLAMP(p_distance, 0, 8192);
	desired_dirty = true;
}

void StreamingWorld::set_show_cell_grid(bool p_show) {
	show_cell_grid = p_show;
	if (active && _editor_mode()) {
		_update_grid();
	}
}

void StreamingWorld::set_show_cell_coordinates(bool p_show) {
	show_cell_coordinates = p_show;
#ifdef TOOLS_ENABLED
	if (active && _editor_mode()) {
		set_process(p_show);
		if (cell_coordinates) {
			cell_coordinates->set_visible(p_show);
		}
		if (p_show) {
			_update_cell_coordinates();
		}
	}
#endif
}

void StreamingWorld::set_streaming_source(const NodePath &p_path) {
	streaming_source = p_path;
	desired_dirty = true;
	update_configuration_warnings();
}

Vector2i StreamingWorld::get_cell_count() const {
	return Vector2i((world_size.x + cell_size - 1) / cell_size, (world_size.y + cell_size - 1) / cell_size);
}

bool StreamingWorld::_in_bounds(Vector2i p_cell) const {
	const Vector2i count = get_cell_count();
	return p_cell.x >= 0 && p_cell.y >= 0 && p_cell.x < count.x && p_cell.y < count.y;
}

bool StreamingWorld::has_test_cell(Vector2i p_cell) const {
	return _in_bounds(p_cell) && test_cell_positions.has(p_cell);
}

bool StreamingWorld::has_authored_cell(Vector2i p_cell) const {
	return authored_cells.has(p_cell);
}

void StreamingWorld::_index_terrain_cells() {
	terrain_scene_cells.clear();
	if (Node *terrain_root = get_node_or_null(NodePath("TerrainCells"))) {
		for (int i = 0; i < terrain_root->get_child_count(); i++) {
			Node *child = terrain_root->get_child(i);
			const Variant coordinate = child->get_meta(SNAME("streaming_cell"), Vector2i(-1, -1));
			if (coordinate.get_type() == Variant::VECTOR2I && child->get_scene_instance_load_placeholder()) {
				terrain_scene_cells.insert(Vector2i(coordinate), child->get_instance_id());
			}
		}
	}
	_refresh_authored_cells();
	desired_dirty = true;
	if (active && _editor_mode()) {
		_refresh_editor_tiles();
		emit_signal(SNAME("world_cells_changed"));
	}
}

void StreamingWorld::_refresh_authored_cells() {
	authored_cells.clear();
	for (const Vector2i &cell : test_cell_positions) {
		if (_in_bounds(cell)) {
			authored_cells.insert(cell);
		}
	}
	for (const KeyValue<Vector2i, ObjectID> &entry : terrain_scene_cells) {
		if (_in_bounds(entry.key)) {
			authored_cells.insert(entry.key);
		}
	}

	const CrimsonTerrain *terrain = get_heightfield_terrain();
	if (!terrain || terrain->get_cell_size() != cell_size) {
		return;
	}
	const Vector2i terrain_count = terrain->get_cell_count().min(get_cell_count());
	for (int z = 0; z < terrain_count.y; z++) {
		for (int x = 0; x < terrain_count.x; x++) {
			const Vector2i cell(x, z);
			if (terrain->has_terrain_component(cell) && (_editor_mode() || FileAccess::exists(terrain->get_cell_scene_path(cell)))) {
				authored_cells.insert(cell);
			}
		}
	}
}

CrimsonTerrain *StreamingWorld::get_heightfield_terrain() const {
	for (int i = 0; i < get_child_count(); i++) {
		if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(get_child(i))) {
			return terrain;
		}
	}
	return nullptr;
}

bool StreamingWorld::_has_heightfield_terrain_cell(Vector2i p_cell) const {
	const CrimsonTerrain *terrain = get_heightfield_terrain();
	return terrain && terrain->get_cell_size() == cell_size && terrain->has_terrain_component(p_cell);
}

void StreamingWorld::_set_heightfield_preview_visible(const Rect2i &p_region, bool p_visible) {
	CrimsonTerrain *terrain = get_heightfield_terrain();
	if (!terrain) {
		return;
	}
	const Rect2i region = p_region.intersection(Rect2i(Vector2i(), terrain->get_cell_count()));
	const Vector2i end = region.get_end();
	for (int z = region.position.y; z < end.y; z++) {
		for (int x = region.position.x; x < end.x; x++) {
			terrain->set_cell_preview_visible(Vector2i(x, z), p_visible);
		}
	}
}

void StreamingWorld::_refresh_ground_material() {
	const CrimsonTerrain *terrain = get_heightfield_terrain();
	if (!terrain) {
		return;
	}
	if (ground_material.is_null()) {
		ground_material = create_crimson_terrain_ground_material();
		// Share the opaque shader and fallback textures before the near material can acquire a highlight pass.
		distant_ground_material = ground_material->duplicate();
	}
	terrain->configure_ground_material(ground_material);
	terrain->configure_ground_material(distant_ground_material, false);
	for (const KeyValue<Vector2i, Ref<ShaderMaterial>> &entry : cell_ground_materials) {
		terrain->configure_ground_material(entry.value);
		terrain->configure_named_paint_material(entry.value, Rect2i(entry.key, Vector2i(1, 1)), terrain->get_height_segments_per_cell());
		terrain->configure_height_visibility_material(entry.value, Rect2i(entry.key, Vector2i(1, 1)));
	}
	distant_terrain.refresh_fractional_ground_materials(*terrain);
}

Node3D *StreamingWorld::_load_heightfield_terrain_cell(Vector2i p_cell) {
	const CrimsonTerrain *terrain = get_heightfield_terrain();
	const Ref<PackedScene> packed = ResourceLoader::load(terrain->get_cell_scene_path(p_cell), "PackedScene");
	ERR_FAIL_COND_V(packed.is_null(), nullptr);
	Node *root = packed->instantiate();
	ERR_FAIL_NULL_V(root, nullptr);
	Node3D *tile = Object::cast_to<Node3D>(root);
	if (!tile) {
		memdelete(root);
		ERR_FAIL_V_MSG(nullptr, "A terrain cell requires a Node3D root.");
	}
	MeshInstance3D *surface = Object::cast_to<MeshInstance3D>(tile->get_node_or_null(NodePath("Terrain")));
	if (surface && surface->get_mesh().is_valid() && surface->get_mesh()->get_surface_count() > 0) {
		Ref<ShaderMaterial> material = ground_material;
		const Ref<Mesh> mesh = surface->get_mesh();
		const bool shared_fractional_data = distant_terrain.has_fractional_geometry();
		const Ref<Image> paint_mask = !shared_fractional_data && mesh->has_meta(SNAME("terrain_fine_paint_mask")) ? Ref<Image>(mesh->get_meta(SNAME("terrain_fine_paint_mask"))) : Ref<Image>();
		Ref<Image> slope_mask;
		if (!shared_fractional_data) {
			slope_mask = mesh->has_meta(SNAME("terrain_slope_mask")) ? Ref<Image>(mesh->get_meta(SNAME("terrain_slope_mask"))) : Ref<Image>();
			if (slope_mask.is_null() || slope_mask->is_empty()) {
				slope_mask = create_crimson_terrain_slope_mask_from_mesh(mesh, cell_size);
			}
			slope_mask = distant_terrain.match_auto_slope_edges(slope_mask, p_cell);
		}
		if (slope_mask.is_valid() || (paint_mask.is_valid() && !paint_mask->is_empty()) || terrain->has_height_visibility_at_cell(p_cell) ||
				shared_fractional_data) {
			if (shared_fractional_data) {
				// Both mounts need the same inherited samplers as well as the same vertex mips.
				material = ground_material->duplicate();
			} else {
				material.instantiate();
				material->set_shader(ground_material->get_shader());
			}
			terrain->configure_ground_material(material);
			if (paint_mask.is_valid() && !paint_mask->is_empty()) {
				CrimsonTerrain::configure_fine_paint_material(material, paint_mask, p_cell, cell_size);
			}
			terrain->configure_named_paint_material(material, Rect2i(p_cell, Vector2i(1, 1)), terrain->get_height_segments_per_cell());
			terrain->configure_height_visibility_material(material, Rect2i(p_cell, Vector2i(1, 1)));
			if (!distant_terrain.configure_fractional_material(material, p_cell)) {
				set_crimson_terrain_slope_mask(material, slope_mask, p_cell, cell_size);
			}
			cell_ground_materials.insert(p_cell, material);
		}
		surface->set_surface_override_material(0, material);
	}
	tile->set_position(_tile_position(p_cell, origin_cell));
	tile->set_scale(Vector3(1.0, terrain->get_scale().y, 1.0));
	return tile;
}

Node *StreamingWorld::_get_terrain_cell(Vector2i p_cell) const {
	const ObjectID *id = terrain_scene_cells.getptr(p_cell);
	return id ? ObjectDB::get_instance<Node>(*id) : nullptr;
}

Node3D *StreamingWorld::_instantiate_terrain_cell(Vector2i p_cell) {
	InstancePlaceholder *placeholder = Object::cast_to<InstancePlaceholder>(_get_terrain_cell(p_cell));
	ERR_FAIL_NULL_V(placeholder, nullptr);
	const Ref<PackedScene> scene = ResourceLoader::load(placeholder->get_instance_path(), "PackedScene");
	ERR_FAIL_COND_V(scene.is_null(), nullptr);
	Node *node = scene->instantiate();
	ERR_FAIL_NULL_V(node, nullptr);
	Node3D *cell = Object::cast_to<Node3D>(node);
	if (!cell) {
		memdelete(node);
		ERR_FAIL_V_MSG(nullptr, "A streaming terrain cell requires a Node3D root.");
	}
	const Dictionary overrides = placeholder->get_stored_values();
	for (const KeyValue<Variant, Variant> &entry : overrides) {
		cell->set(entry.key, entry.value);
	}
	cell->set_name(placeholder->get_name());
	const Node3D *terrain_root = Object::cast_to<Node3D>(placeholder->get_parent());
	if (terrain_root) {
		cell->set_transform(terrain_root->get_transform() * cell->get_transform());
	}
	cell->set_position(cell->get_position() - _tile_position(origin_cell, Vector2i()));
	return cell;
}

void StreamingWorld::set_test_cells(const PackedInt64Array &p_cells) {
	PackedInt64Array normalized;
	HashSet<Vector2i> authored;
	const int64_t max_index = MAX_WORLD_SIZE / 8;
	for (int64_t i = 0; i + 1 < p_cells.size() && authored.size() < MAX_TEST_CELLS; i += 2) {
		const int64_t x = p_cells[i];
		const int64_t z = p_cells[i + 1];
		if (x < 0 || z < 0 || x > max_index || z > max_index) {
			continue;
		}
		const Vector2i cell(x, z);
		if (!authored.has(cell)) {
			authored.insert(cell);
			normalized.push_back(x);
			normalized.push_back(z);
		}
	}
	test_cells = normalized;
	test_cell_positions = authored;
	_refresh_authored_cells();
	desired_dirty = true;
	if (active && _editor_mode()) {
		_refresh_editor_tiles();
	}
	emit_signal(SNAME("world_cells_changed"));
}

PackedInt64Array StreamingWorld::get_test_cells_with_region(const Rect2i &p_region) const {
	PackedInt64Array result = test_cells;
	const Rect2i region = Rect2i(Vector2i(), get_cell_count()).intersection(p_region);
	const Vector2i end = region.get_end();
	for (int z = region.position.y; z < end.y && result.size() / 2 < MAX_TEST_CELLS; z++) {
		for (int x = region.position.x; x < end.x && result.size() / 2 < MAX_TEST_CELLS; x++) {
			if (!authored_cells.has(Vector2i(x, z))) {
				result.push_back(x);
				result.push_back(z);
			}
		}
	}
	return result;
}

void StreamingWorld::fill_test_cells(const Rect2i &p_region) {
	set_test_cells(get_test_cells_with_region(p_region));
}

bool StreamingWorld::is_editor_cell_loaded(Vector2i p_cell) const {
	if (_has_heightfield_terrain_cell(p_cell)) {
		return get_heightfield_terrain()->is_cell_preview_visible(p_cell);
	}
	const Node3D *terrain = Object::cast_to<Node3D>(_get_terrain_cell(p_cell));
	return terrain ? terrain->is_visible_in_tree() : editor_cells.has(p_cell);
}

void StreamingWorld::load_editor_region(const Rect2i &p_region) {
	if (!active || !_editor_mode()) {
		return;
	}
	const Rect2i region = Rect2i(Vector2i(), get_cell_count()).intersection(p_region);
	_set_heightfield_preview_visible(region, true);
	const Vector2i end = region.get_end();
	for (int z = region.position.y; z < end.y && editor_requested.size() < MAX_PREVIEW_CELLS; z++) {
		for (int x = region.position.x; x < end.x && editor_requested.size() < MAX_PREVIEW_CELLS; x++) {
			const Vector2i cell(x, z);
			if (Node3D *terrain = Object::cast_to<Node3D>(_get_terrain_cell(cell))) {
				terrain->show();
			} else if (!_has_heightfield_terrain_cell(cell)) {
				editor_requested.insert(cell);
			}
		}
	}
	_refresh_editor_tiles();
	emit_signal(SNAME("world_cells_changed"));
}

void StreamingWorld::unload_editor_region(const Rect2i &p_region) {
	if (!active || !_editor_mode()) {
		return;
	}
	_set_heightfield_preview_visible(p_region, false);
	for (const KeyValue<Vector2i, ObjectID> &entry : terrain_scene_cells) {
		if (p_region.has_point(entry.key)) {
			if (Node3D *terrain = ObjectDB::get_instance<Node3D>(entry.value)) {
				terrain->hide();
			}
		}
	}
	Vector<Vector2i> removed;
	for (const Vector2i &cell : editor_requested) {
		if (p_region.has_point(cell)) {
			removed.push_back(cell);
		}
	}
	for (const Vector2i &cell : removed) {
		editor_requested.erase(cell);
	}
	_refresh_editor_tiles();
	emit_signal(SNAME("world_cells_changed"));
}

void StreamingWorld::set_test_terrain_meshes(const Dictionary &p_meshes) {
	test_terrain_meshes = p_meshes.duplicate();
	_notify_world_layout_changed();
}

void StreamingWorld::_notify_world_layout_changed() {
	_refresh_authored_cells();
	desired_dirty = true;
	if (active) {
		if (_editor_mode()) {
			_clear_tiles(editor_cells);
			_update_grid();
#ifdef TOOLS_ENABLED
			coordinate_region = Rect2i();
#endif
			_refresh_editor_tiles();
		} else {
			_clear_tiles(live_cells);
			cell_ground_materials.clear();
			_setup_distant_terrain();
			_update_distant_scenes();
		}
	}
	update_configuration_warnings();
	emit_signal(SNAME("world_cells_changed"));
}

void StreamingWorld::_setup_materials() {
	unit_box.instantiate();
	unit_box->set_size(Vector3(1, 1, 1));
	for (int i = 0; i < 2; i++) {
		floor_materials[i].instantiate();
		floor_materials[i]->set_albedo(i == 0 ? Color(0.18, 0.33, 0.39) : Color(0.24, 0.40, 0.43));
		floor_materials[i]->set_roughness(0.9);
	}
	marker_material.instantiate();
	marker_material->set_albedo(Color(0.9, 0.58, 0.21));
	terrain_material.instantiate();
	terrain_material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	terrain_material->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
	terrain_material->set_roughness(1.0);
}

void StreamingWorld::_update_grid() {
	if (!show_cell_grid) {
		if (grid) {
			grid->hide();
			grid->set_mesh(Ref<Mesh>());
		}
		return;
	}
	if (!grid) {
		grid = memnew(MeshInstance3D);
		grid->set_name("WorldCellGrid");
		grid->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		add_child(grid, false, INTERNAL_MODE_BACK);
	}
	grid->show();

	const Vector2i count = get_cell_count();
	const int x_step = MAX(1, (count.x + MAX_GRID_LINES_PER_AXIS - 1) / MAX_GRID_LINES_PER_AXIS);
	const int z_step = MAX(1, (count.y + MAX_GRID_LINES_PER_AXIS - 1) / MAX_GRID_LINES_PER_AXIS);
	const real_t lift = 0.08;
	PackedVector3Array points;
	for (int x = 0; x < count.x; x += x_step) {
		points.push_back(Vector3(x * cell_size, lift, 0));
		points.push_back(Vector3(x * cell_size, lift, world_size.y));
	}
	for (int z = 0; z < count.y; z += z_step) {
		points.push_back(Vector3(0, lift, z * cell_size));
		points.push_back(Vector3(world_size.x, lift, z * cell_size));
	}
	points.push_back(Vector3(world_size.x, lift, 0));
	points.push_back(Vector3(world_size.x, lift, world_size.y));
	points.push_back(Vector3(0, lift, world_size.y));
	points.push_back(Vector3(world_size.x, lift, world_size.y));

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = points;
	Ref<ArrayMesh> lines;
	lines.instantiate();
	lines->add_surface_from_arrays(Mesh::PRIMITIVE_LINES, arrays);
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	material->set_albedo(Color(0.32, 0.76, 0.85));
	material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, !test_terrain_meshes.is_empty() || !terrain_scene_cells.is_empty() || get_heightfield_terrain() != nullptr);
	lines->surface_set_material(0, material);
	grid->set_mesh(lines);
}

#ifdef TOOLS_ENABLED
void StreamingWorld::_update_cell_coordinates() {
	if (!show_cell_coordinates || !is_visible_in_tree()) {
		return;
	}
	Node3DEditor *editor = Node3DEditor::get_singleton();
	if (!editor) {
		return;
	}
	Node3DEditorViewport *viewport = editor->get_last_used_viewport();
	if (!viewport || !viewport->is_visible_in_tree()) {
		return;
	}
	const Ref<View3DController> controller = viewport->get_controller();
	const View3DController::Cursor &cursor = controller->cursor;
	const Vector3 focus = to_local(Vector3(cursor.pos_x, cursor.pos_y, cursor.pos_z));
	const Vector2i count = get_cell_count();
	const Vector2i center = Vector2i(Vector2(focus.x, focus.z) / cell_size).clamp(Vector2i(), count - Vector2i(1, 1));
	// Keep text readable and bound viewport work even when the world spans millions of cells.
	const Vector2i region_size = count.min(Vector2i(9, 9));
	const Vector2i first = (center - region_size / 2).clamp(Vector2i(), count - region_size);
	const Rect2i region(first, region_size);
	if (coordinate_region == region) {
		return;
	}
	coordinate_region = region;
	if (!cell_coordinates) {
		cell_coordinates = memnew(Node3D);
		cell_coordinates->set_name(SNAME("WorldCellCoordinates"));
		add_child(cell_coordinates, false, INTERNAL_MODE_BACK);
	}
	int index = 0;
	const Vector2i end = region.get_end();
	for (int z = first.y; z < end.y; ++z) {
		for (int x = first.x; x < end.x; ++x, ++index) {
			if (index == coordinate_labels.size()) {
				Label3D *label = memnew(Label3D);
				label->set_font_size(24);
				label->set_outline_size(7);
				label->set_pixel_size(0.0025);
				label->set_modulate(Color(0.79, 0.95, 1.0));
				label->set_billboard_mode(BaseMaterial3D::BILLBOARD_ENABLED);
				label->set_draw_flag(Label3D::FLAG_FIXED_SIZE, true);
				label->set_draw_flag(Label3D::FLAG_DISABLE_DEPTH_TEST, true);
				cell_coordinates->add_child(label);
				coordinate_labels.push_back(label);
			}
			Label3D *label = coordinate_labels[index];
			const Vector2i cell(x, z);
			const Vector2 extent = _cell_extent(cell);
			label->set_position(_tile_position(cell, Vector2i()) + Vector3(extent.x * 0.5, 1.0, extent.y * 0.5));
			label->set_text(vformat("%d, %d", x, z));
			label->show();
		}
	}
	for (; index < coordinate_labels.size(); ++index) {
		coordinate_labels[index]->hide();
	}
}
#endif

Vector2 StreamingWorld::_cell_extent(Vector2i p_cell) const {
	return Vector2(MIN(cell_size, world_size.x - p_cell.x * cell_size), MIN(cell_size, world_size.y - p_cell.y * cell_size));
}

Vector3 StreamingWorld::_tile_position(Vector2i p_cell, Vector2i p_origin) const {
	return Vector3(double(p_cell.x - p_origin.x) * cell_size, 0, double(p_cell.y - p_origin.y) * cell_size);
}

Ref<Mesh> StreamingWorld::_get_test_terrain_mesh(Vector2i p_cell) const {
	const Ref<Mesh> mesh = test_terrain_meshes.get(p_cell, Variant());
	if (mesh.is_null()) {
		return {};
	}
	const AABB bounds = mesh->get_aabb();
	const Vector2 extent = _cell_extent(p_cell);
	if (!Vector2(bounds.position.x, bounds.position.z).is_zero_approx() ||
			!Vector2(bounds.size.x, bounds.size.z).is_equal_approx(extent)) {
		return {};
	}
	return mesh;
}

Node3D *StreamingWorld::_make_test_tile(Vector2i p_cell, bool p_collision) {
	const Vector2 extent = _cell_extent(p_cell);
	const Vector3 center(extent.x * 0.5, -TILE_THICKNESS / 2, extent.y * 0.5);
	Node3D *tile = memnew(Node3D);
	tile->set_name(vformat("Cell_%d_%d", p_cell.x, p_cell.y));

	MeshInstance3D *surface = memnew(MeshInstance3D);
	const Ref<Mesh> terrain = _get_test_terrain_mesh(p_cell);
	if (terrain.is_valid()) {
		surface->set_name("Terrain");
		surface->set_mesh(terrain);
		surface->set_material_override(terrain_material);
		tile->add_child(surface);
		if (p_collision) {
			Ref<ConcavePolygonShape3D> shape = terrain->create_trimesh_shape();
			if (shape.is_valid()) {
				CollisionShape3D *collider = memnew(CollisionShape3D);
				collider->set_shape(shape);
				StaticBody3D *body = memnew(StaticBody3D);
				body->add_child(collider);
				tile->add_child(body);
			}
		}
		return tile;
	}

	surface->set_mesh(unit_box);
	surface->set_material_override(floor_materials[(p_cell.x + p_cell.y) % 2]);
	surface->set_position(center);
	surface->set_scale(Vector3(extent.x * 0.997, TILE_THICKNESS, extent.y * 0.997));
	surface->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	tile->add_child(surface);

	MeshInstance3D *post = memnew(MeshInstance3D);
	post->set_mesh(unit_box);
	post->set_material_override(marker_material);
	post->set_position(Vector3(center.x, 2.0, center.z));
	post->set_scale(Vector3(0.65, 4.0, 0.65));
	tile->add_child(post);

	Label3D *label = memnew(Label3D);
	label->set_position(Vector3(center.x, 6.0, center.z));
	label->set_text(vformat("(%d, %d)", p_cell.x, p_cell.y));
	label->set_billboard_mode(BaseMaterial3D::BILLBOARD_ENABLED);
	label->set_font_size(68);
	label->set_pixel_size(0.036);
	label->set_outline_size(12);
	tile->add_child(label);

	if (p_collision) {
		Ref<BoxShape3D> shape;
		shape.instantiate();
		shape->set_size(Vector3(extent.x, TILE_THICKNESS, extent.y));
		CollisionShape3D *collider = memnew(CollisionShape3D);
		collider->set_shape(shape);
		collider->set_position(center);
		StaticBody3D *body = memnew(StaticBody3D);
		body->add_child(collider);
		tile->add_child(body);
	}
	return tile;
}

void StreamingWorld::_clear_tiles(HashMap<Vector2i, Node3D *> &r_tiles) {
	for (const KeyValue<Vector2i, Node3D *> &entry : r_tiles) {
		cell_container->remove_child(entry.value);
		entry.value->queue_free();
	}
	r_tiles.clear();
}

void StreamingWorld::_refresh_editor_tiles() {
	Vector<Vector2i> removed;
	for (const KeyValue<Vector2i, Node3D *> &entry : editor_cells) {
		if (!editor_requested.has(entry.key) || !has_test_cell(entry.key) || terrain_scene_cells.has(entry.key) || _has_heightfield_terrain_cell(entry.key)) {
			cell_container->remove_child(entry.value);
			entry.value->queue_free();
			removed.push_back(entry.key);
		}
	}
	for (const Vector2i &cell : removed) {
		editor_cells.erase(cell);
	}
	for (const Vector2i &cell : editor_requested) {
		if (has_test_cell(cell) && !editor_cells.has(cell) && !terrain_scene_cells.has(cell) && !_has_heightfield_terrain_cell(cell)) {
			Node3D *tile = _make_test_tile(cell, false);
			tile->set_position(_tile_position(cell, Vector2i()));
			cell_container->add_child(tile);
			editor_cells.insert(cell, tile);
		}
	}
}

Vector2i StreamingWorld::_source_cell() const {
	return Vector2i(int(Math::floor(world_x / cell_size)), int(Math::floor(world_z / cell_size)));
}

Node3D *StreamingWorld::_get_streaming_source() const {
	return streaming_source.is_empty() ? nullptr : Object::cast_to<Node3D>(get_node_or_null(streaming_source));
}

void StreamingWorld::_apply_playtest_spawn() {
	const String request_json = OS::get_singleton()->get_environment("CRIMSON_PLAY_FROM_CELL");
	if (request_json.is_empty()) {
		return;
	}
	const Variant parsed = JSON::parse_string(request_json);
	if (parsed.get_type() != Variant::DICTIONARY) {
		return;
	}
	const Dictionary request = parsed;
	Node *scene_root = get_tree()->get_current_scene();
	if (!scene_root || (scene_root != this && !scene_root->is_ancestor_of(this)) ||
			scene_root->get_scene_file_path() != String(request.get("scene", "")) ||
			String(scene_root->get_path_to(this)) != String(request.get("world", ""))) {
		return;
	}
	const double x = request.get("x", -1);
	const double z = request.get("z", -1);
	const Vector2i count = get_cell_count();
	if (!(x >= 0 && z >= 0 && x < count.x && z < count.y) || x != Math::floor(x) || z != Math::floor(z)) {
		return;
	}
	Node3D *source = _get_streaming_source();
	if (!source) {
		return;
	}
	const Vector2i spawn_cell = Vector2i(int(x), int(z));
	const Vector2 extent = _cell_extent(spawn_cell);
	Vector3 local_spawn(extent.x * 0.5, PLAYTEST_SPAWN_CLEARANCE, extent.y * 0.5);
	const bool exact = request.has("position");
	const String surface = request.get("surface", "terrain");
	if (exact && surface != "terrain" && surface != "mesh") {
		return;
	}
	if (exact) {
		const Variant value = request["position"];
		if (value.get_type() != Variant::ARRAY) {
			return;
		}
		const Array position = value;
		if (position.size() != 3 || !position[0].is_num() || !position[1].is_num() || !position[2].is_num()) {
			return;
		}
		const double local_x = double(position[0]) - double(spawn_cell.x) * cell_size;
		const double local_z = double(position[2]) - double(spawn_cell.y) * cell_size;
		if (!(local_x >= 0 && local_x < extent.x && local_z >= 0 && local_z < extent.y)) {
			return;
		}
		local_spawn = Vector3(local_x, double(position[1]) + PLAYTEST_SPAWN_CLEARANCE, local_z);
		if (!local_spawn.is_finite()) {
			return;
		}
	}

	const bool on_mesh = exact && surface == "mesh";
	if (!on_mesh) {
		const bool terrain_cell = _has_heightfield_terrain_cell(spawn_cell);
		if (terrain_cell && !FileAccess::exists(get_heightfield_terrain()->get_cell_scene_path(spawn_cell))) {
			WARN_PRINT("Play from Here requires a baked terrain cell. Starting at the authored player position.");
			return;
		}
		if (!terrain_cell && (exact || !has_authored_cell(spawn_cell))) {
			WARN_PRINT("Play from Here requires a cell with ground. Starting at the authored player position.");
			return;
		}
	}

	playtest_spawn_cell = spawn_cell;
	playtest_spawn_on_mesh = on_mesh;
	playtest_spawn_support_pending = true;
	origin_cell = spawn_cell;
	source->set_global_position(to_global(local_spawn));
	source->reset_physics_interpolation();
	if (origin_cell != Vector2i()) {
		emit_signal(SNAME("origin_shifted"), get_origin_offset());
	}
}

void StreamingWorld::_place_runtime_spawn_on_terrain() {
	if (playtest_spawn_on_mesh) {
		return;
	}
	const bool playtest = _in_bounds(playtest_spawn_cell);
	const Vector2i spawn_cell = playtest ? playtest_spawn_cell : _source_cell();
	if (!playtest && !_has_heightfield_terrain_cell(spawn_cell)) {
		return;
	}
	Node3D *const *cell = live_cells.getptr(spawn_cell);
	const MeshInstance3D *terrain = cell ? Object::cast_to<MeshInstance3D>((*cell)->get_node_or_null(NodePath("Terrain"))) : nullptr;
	Node3D *source = _get_streaming_source();
	const Ref<Mesh> mesh = terrain ? terrain->get_mesh() : Ref<Mesh>();
	const Ref<TriangleMesh> triangles = mesh.is_valid() ? mesh->generate_triangle_mesh() : Ref<TriangleMesh>();
	if (triangles.is_null() || !source) {
		if (playtest && _has_heightfield_terrain_cell(spawn_cell)) {
			_reject_playtest_spawn("The selected terrain cell could not load its detailed ground.");
		}
		return;
	}
	Vector3 ray_start = terrain->to_local(source->get_global_position());
	ray_start.y = mesh->get_aabb().get_end().y + 1.0;
	Vector3 hit;
	Vector3 normal;
	if (!triangles->intersect_ray(ray_start, Vector3(0, -1, 0), hit, normal)) {
		if (playtest) {
			_reject_playtest_spawn("The selected position has no ground in the loaded terrain cell.");
		}
		return;
	}
	const Vector3 ground_position = terrain->to_global(hit);
	if (playtest && _is_playtest_spawn_submerged(ground_position)) {
		_reject_playtest_spawn("The selected ground is underwater.");
		return;
	}
	const Vector3 adjusted = ground_position + Vector3(0, playtest ? PLAYTEST_SPAWN_CLEARANCE : real_t(0.6), 0);
	if (!playtest && source->get_global_position().y >= adjusted.y) {
		return;
	}
	source->set_global_position(adjusted);
	source->reset_physics_interpolation();
	get_tree()->flush_transform_notifications();
}

bool StreamingWorld::_is_playtest_spawn_submerged(const Vector3 &p_ground_position) const {
	const CrimsonTerrain *terrain = get_heightfield_terrain();
	if (!terrain || !terrain->get_water_enabled()) {
		return false;
	}
	const Vector3 point = terrain->to_local(p_ground_position) + _tile_position(origin_cell, Vector2i());
	const Vector2i terrain_size = terrain->get_cell_count() * terrain->get_cell_size();
	return point.x >= 0.0 && point.x <= terrain_size.x && point.z >= 0.0 && point.z <= terrain_size.y &&
			point.y <= terrain->get_water_level();
}

void StreamingWorld::_reject_playtest_spawn(const String &p_reason) {
	playtest_spawn_support_pending = false;
	active = false;
	ERR_PRINT(vformat("Play from Here could not start. %s", p_reason));
	get_tree()->quit(EXIT_FAILURE);
}

bool StreamingWorld::_validate_playtest_spawn_support() {
	playtest_spawn_support_pending = false;
	Node3D *source = _get_streaming_source();
	if (!source) {
		_reject_playtest_spawn("The streaming source is missing.");
		return false;
	}

	const Ref<World3D> world = source->get_world_3d();
	PhysicsDirectSpaceState3D *space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	const Vector3 spawn = source->get_global_position();
	CharacterBody3D *body = Object::cast_to<CharacterBody3D>(source);
	const Vector3 up(0, 1, 0);
	const Vector3 expected_ground = spawn - up * PLAYTEST_SPAWN_CLEARANCE;
	PS3DT::RayParameters query;
	query.from = expected_ground + up * PLAYTEST_SUPPORT_TOLERANCE;
	query.to = expected_ground - up * PLAYTEST_SUPPORT_TOLERANCE;
	if (body) {
		query.collision_mask = body->get_collision_mask();
		PlayerMover::set_query_exclusions(*body, query.exclude);
	}
	PS3DT::RayResult hit;
	if (!space || !space->intersect_ray(query, hit) || (body && hit.normal.dot(up) < Math::cos(body->get_floor_max_angle()))) {
		_reject_playtest_spawn("The selected position has no walkable collision surface.");
		return false;
	}
	if (_is_playtest_spawn_submerged(hit.position)) {
		_reject_playtest_spawn("The selected ground is underwater.");
		return false;
	}

	source->set_global_position(hit.position + up * PLAYTEST_SPAWN_CLEARANCE);
	source->reset_physics_interpolation();
	get_tree()->flush_transform_notifications();
	return true;
}

void StreamingWorld::_setup_distant_terrain() {
	distant_terrain.clear();
	CrimsonTerrain *terrain = get_heightfield_terrain();
	if (!terrain || !terrain->has_terrain() || terrain->get_cell_size() != cell_size) {
		return;
	}
	const Vector2i cells = terrain->get_cell_count();
	const Vector2i full_cells = world_size / cell_size;
	if (cells.x > full_cells.x || cells.y > full_cells.y) {
		return;
	}
	if (ground_material.is_null()) {
		_refresh_ground_material();
	}
	distant_terrain.setup(this, terrain->get_distant_heightfield_path(), cells, cell_size, origin_cell, distant_ground_material);
	terrain->set_runtime_height_visibility(distant_terrain.get_runtime_height_visibility());
	terrain->set_runtime_visibility_vertices(distant_terrain.get_runtime_visibility_vertices(), distant_terrain.get_height_segments_per_cell());
}

void StreamingWorld::_rebase_authored_content(Node3D *p_source, const Vector3 &p_offset) {
	if (p_offset.is_zero_approx()) {
		return;
	}

	const Vector3 global_offset = get_global_transform().basis.xform(p_offset);
	// Internal cell containers, legacy scene tiles, terrain and distant proxies have their own transforms.
	for (int i = 0; i < get_child_count(false); i++) {
		Node3D *child = Object::cast_to<Node3D>(get_child(i, false));
		if (!child || child == p_source || child->get_name() == SNAME("TerrainCells") ||
				Object::cast_to<StreamingWorldDistantScene>(child)) {
			continue;
		}
		if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(child)) {
			// The terrain manages its streamed geometry separately. Rivers
			// authored under it still use the world's authored coordinates.
			for (int child_index = 0; child_index < terrain->get_child_count(false); child_index++) {
				CrimsonRiver *river = Object::cast_to<CrimsonRiver>(terrain->get_child(child_index, false));
				if (river && river != p_source) {
					river->set_global_position(river->get_global_position() - global_offset);
					river->reset_physics_interpolation();
				}
			}
			continue;
		}
		child->set_global_position(child->get_global_position() - global_offset);
		child->reset_physics_interpolation();
	}
}

void StreamingWorld::_index_distant_scenes() {
	distant_scenes.clear();
	for (int i = 0; i < get_child_count(); ++i) {
		if (StreamingWorldDistantScene *scene = Object::cast_to<StreamingWorldDistantScene>(get_child(i))) {
			distant_scenes.push_back(scene->get_instance_id());
		}
	}
}

void StreamingWorld::_update_distant_scenes() {
	const Vector3 origin_offset = _tile_position(origin_cell, Vector2i());
	for (const ObjectID &id : distant_scenes) {
		if (StreamingWorldDistantScene *scene = ObjectDB::get_instance<StreamingWorldDistantScene>(id)) {
			const Vector3 pos = scene->get_authored_position();
			const Vector2i cell(int(Math::floor(pos.x / cell_size)), int(Math::floor(pos.z / cell_size)));
			scene->apply_streaming_state(origin_offset, live_cells.has(cell));
		}
	}
}

void StreamingWorld::_update_runtime() {
	Node3D *source = _get_streaming_source();
	if (source) {
		const Vector3 local = to_local(source->get_global_position());
		world_x = double(origin_cell.x) * cell_size + local.x;
		world_z = double(origin_cell.y) * cell_size + local.z;
		const Vector2i cell = _source_cell();
		if (cell != last_cell || desired_dirty) {
			last_cell = cell;
			distant_terrain.set_center(cell);
			_rebuild_desired();
		}

		const bool shifted = _shift_origin_if_needed(source, local);
		bool changed = false;
		if (tiles_pending) {
			const bool attached = _attach_tiles();
			const bool retired = _retire_tiles();
			changed = attached || retired;
			tiles_pending = changed;
		}
		if (shifted || changed) {
			_update_distant_scenes();
			get_tree()->flush_transform_notifications();
		}
	}
	// Distant coverage is removed only after detailed geometry is ready to render.
	distant_terrain.update();

	if (graphical) {
		const PlayerCharacter *player = Object::cast_to<PlayerCharacter>(source);
		debug.update(get_cell_count(), cell_size, world_x, world_z, streaming_area, authored_cells, live_cells,
				player ? player->get_playtest_speed_scale() : real_t(1));
	}
}

void StreamingWorld::_rebuild_desired() {
	desired_cells.clear();
	const int radius = (load_distance + cell_size - 1) / cell_size;
	const Rect2i radius_area(last_cell - Vector2i(radius, radius), Vector2i(2 * radius + 1, 2 * radius + 1));
	streaming_area = Rect2i(Vector2i(), get_cell_count()).intersection(radius_area);
	for (const Vector2i &cell : authored_cells) {
		if (streaming_area.has_point(cell)) {
			desired_cells.insert(cell);
		}
	}
	desired_dirty = false;
	tiles_pending = true;
}

bool StreamingWorld::_attach_tiles() {
	bool changed = false;
	for (int work = 0; work < MAX_CHANGES_PER_TICK; work++) {
		Vector2i best;
		int64_t best_distance = INT64_MAX;
		for (const Vector2i &cell : desired_cells) {
			if (!live_cells.has(cell)) {
				const int64_t x = int64_t(cell.x) - last_cell.x;
				const int64_t z = int64_t(cell.y) - last_cell.y;
				const int64_t distance = x * x + z * z;
				if (distance < best_distance) {
					best = cell;
					best_distance = distance;
				}
			}
		}
		if (best_distance == INT64_MAX) {
			break;
		}
		Node3D *tile;
		const CrimsonTerrain *terrain = get_heightfield_terrain();
		const bool heightfield_cell = _has_heightfield_terrain_cell(best) && FileAccess::exists(terrain->get_cell_scene_path(best));
		if (heightfield_cell) {
			tile = _load_heightfield_terrain_cell(best);
		} else if (terrain_scene_cells.has(best)) {
			tile = _instantiate_terrain_cell(best);
		} else {
			tile = _make_test_tile(best, true);
			tile->set_position(_tile_position(best, origin_cell));
		}
		if (!tile) {
			desired_cells.erase(best);
			continue;
		}
		cell_container->add_child(tile);
		live_cells.insert(best, tile);
		if (heightfield_cell) {
			distant_terrain.set_detailed(best, true);
			get_heightfield_terrain()->set_foliage_cell_live(best, true);
		}
		loads++;
		changed = true;
	}
	return changed;
}

bool StreamingWorld::_retire_tiles() {
	Vector<Vector2i> removed;
	for (const KeyValue<Vector2i, Node3D *> &entry : live_cells) {
		if (!desired_cells.has(entry.key)) {
			cell_container->remove_child(entry.value);
			entry.value->queue_free();
			unloads++;
			removed.push_back(entry.key);
			if (removed.size() >= MAX_CHANGES_PER_TICK) {
				break;
			}
		}
	}
	for (const Vector2i &cell : removed) {
		live_cells.erase(cell);
		cell_ground_materials.erase(cell);
		distant_terrain.set_detailed(cell, false);
		if (CrimsonTerrain *terrain = get_heightfield_terrain()) {
			terrain->set_foliage_cell_live(cell, false);
		}
	}
	return !removed.is_empty();
}

bool StreamingWorld::_shift_origin_if_needed(Node3D *p_source, const Vector3 &p_local_position) {
	if (MAX(Math::abs(p_local_position.x), Math::abs(p_local_position.z)) < REBASE_AFTER_CELLS * cell_size) {
		return false;
	}
	const Vector2i new_origin = _source_cell();
	const Vector3 shift = _tile_position(new_origin, origin_cell);
	origin_cell = new_origin;
	distant_terrain.set_origin(origin_cell);
	if (CrimsonTerrain *terrain = get_heightfield_terrain()) {
		terrain->set_water_origin_cell(origin_cell);
		terrain->set_foliage_origin_offset(get_origin_offset());
	}
	for (const KeyValue<Vector2i, Node3D *> &entry : live_cells) {
		entry.value->set_position(entry.value->get_position() - shift);
		entry.value->reset_physics_interpolation();
	}
	_rebase_authored_content(p_source, shift);
	p_source->set_global_position(to_global(p_local_position - shift));
	p_source->reset_physics_interpolation();
	origin_shifts++;
	emit_signal(SNAME("origin_shifted"), get_origin_offset());
	return true;
}

void StreamingWorld::input(const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (key.is_null() || !key->is_pressed() || key->is_echo()) {
		return;
	}
	const Key code = key->get_physical_keycode();
	const Key symbol = key->get_keycode();
	if (code == Key::F1 || symbol == Key::F1) {
		cheats.toggle(Object::cast_to<PlayerCharacter>(_get_streaming_source()));
	} else if (code == Key::F3 || symbol == Key::F3) {
		debug.toggle();
	} else {
		return;
	}
	get_viewport()->set_input_as_handled();
}

Dictionary StreamingWorld::get_diagnostics() const {
	Dictionary diagnostics;
	diagnostics["cell"] = _source_cell();
	diagnostics["origin_cell"] = origin_cell;
	diagnostics["world_x"] = world_x;
	diagnostics["world_z"] = world_z;
	diagnostics["origin_shifts"] = origin_shifts;
	diagnostics["active_cells"] = live_cells.size();
	diagnostics["desired_cells"] = desired_cells.size();
	diagnostics["authored_cells"] = authored_cells.size();
	diagnostics["loads"] = loads;
	diagnostics["unloads"] = unloads;
	diagnostics.merge(distant_terrain.get_diagnostics());
	return diagnostics;
}

PackedStringArray StreamingWorld::get_configuration_warnings() const {
	PackedStringArray warnings = Node3D::get_configuration_warnings();
	const CrimsonTerrain *terrain = get_heightfield_terrain();
	if (terrain && terrain->has_terrain() && terrain->get_cell_size() != cell_size) {
		warnings.push_back(TTR("The terrain's cell size must match StreamingWorld's Cell Size."));
	}
	if (streaming_source.is_empty() || !Object::cast_to<Node3D>(get_node_or_null(streaming_source))) {
		warnings.push_back(TTR("Assign a Node3D, such as PlayerCharacter, as the streaming source."));
	}
	for (const KeyValue<Variant, Variant> &entry : test_terrain_meshes) {
		if (entry.key.get_type() != Variant::VECTOR2I) {
			continue;
		}
		const Vector2i cell = entry.key;
		if (_in_bounds(cell) && _get_test_terrain_mesh(cell).is_null()) {
			warnings.push_back(TTR("A test terrain mesh does not match its cell dimensions."));
			break;
		}
	}
	return warnings;
}
