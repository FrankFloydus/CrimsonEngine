/**************************************************************************/
/*  streaming_world.h                                                   */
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

#include "streaming_world_cheats.h"
#include "streaming_world_debug.h"
#include "streaming_world_terrain_lod.h"

#include "core/math/rect2i.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/packed_scene.h"

class BoxMesh;
class Terrain;
class Label3D;
class Mesh;
class MeshInstance3D;
class StandardMaterial3D;
class Texture2D;
struct JoltTerrainShapePrebuild;

class StreamingWorldCell : public Node3D {
	GDCLASS(StreamingWorldCell, Node3D);

protected:
	void _validate_property(PropertyInfo &p_property) const;
};

class StreamingWorld : public Node3D {
	GDCLASS(StreamingWorld, Node3D);

	Vector2i world_size = Vector2i(2000, 2000);
	int cell_size = 125;
	int load_distance = 250;
	bool show_cell_grid = true;
	bool show_runtime_debug = true;
	bool show_cell_coordinates = false;
	NodePath streaming_source;
	PackedInt64Array test_cells;
	Dictionary test_terrain_meshes;

	HashSet<Vector2i> test_cell_positions;
	HashSet<Vector2i> authored_cells;
	HashMap<Vector2i, ObjectID> terrain_scene_cells;
	HashSet<Vector2i> editor_requested;
	HashSet<Vector2i> desired_cells;
	HashMap<Vector2i, Node3D *> editor_cells;
	HashMap<Vector2i, Node3D *> live_cells;
	HashMap<Vector2i, Ref<ShaderMaterial>> cell_ground_materials;
	struct TerrainSceneResource {
		Ref<PackedScene> packed;
		int vertices = 0;
	};
	HashMap<Vector2i, TerrainSceneResource> terrain_scene_resources;
	Vector<Vector2i> retired_terrain_scenes;
	int retired_terrain_vertices = 0;
	HashMap<Vector2i, Ref<PackedScene>> prefetched_terrain_scenes;
	Vector<Vector2i> terrain_prefetch_queue;
	int64_t terrain_prefetch_next = 0;
	Vector2 terrain_prefetch_motion_anchor;
	bool terrain_prefetch_has_anchor = false;
	Vector2i terrain_prefetch_cell;
	String terrain_prefetch_path;
	Ref<PackedScene> terrain_prefetch_scene;
	JoltTerrainShapePrebuild *terrain_shape_prebuild = nullptr;

	Node3D *cell_container = nullptr;
	MeshInstance3D *grid = nullptr;
#ifdef TOOLS_ENABLED
	Node3D *cell_coordinates = nullptr;
	Vector<Label3D *> coordinate_labels;
	Rect2i coordinate_region;
	HashSet<Vector2i> sculpt_cells;
	HashMap<Vector2i, Ref<Image>> preview_paint_masks;
	Ref<Texture2D> kit_region_overlay;
	Vector4 kit_region_uv;
	void _bind_kit_region_overlay(const Ref<ShaderMaterial> &p_ground) const;
	bool _update_live_grid(Vector2i p_cell, Node3D *p_tile);
	void _apply_sculpt_geometry(Vector2i p_cell, Node3D *p_tile, const Ref<ArrayMesh> &p_mesh);
#endif
	Ref<BoxMesh> unit_box;
	Ref<StandardMaterial3D> floor_materials[2];
	Ref<StandardMaterial3D> marker_material;
	Ref<StandardMaterial3D> terrain_material;
	Ref<ShaderMaterial> ground_material;
	Ref<ShaderMaterial> distant_ground_material;
	StreamingWorldDebug debug;
	StreamingWorldCheats cheats;
	StreamingWorldTerrainLOD distant_terrain;
	Vector<ObjectID> distant_scenes;

	Vector2i last_cell;
	Vector2i origin_cell;
	Vector2i playtest_spawn_cell = Vector2i(-1, -1);
	Rect2i streaming_area;
	double world_x = 0.0;
	double world_z = 0.0;
	int64_t origin_shifts = 0;
	int startup_collision_prebuilds = 0;
	int64_t loads = 0;
	int64_t unloads = 0;
	bool playtest_spawn_on_mesh = false;
	bool playtest_kit_mesh_pick = false;
	bool playtest_spawn_support_pending = false;
	bool desired_dirty = true;
	bool tiles_pending = false;
	bool creation_kit_preview = false;
	bool _preview_tile_ready(Vector2i p_cell);
	bool active = false;
	bool graphical = false;

	bool _in_bounds(Vector2i p_cell) const;
	bool _editor_mode() const;
	Vector2i _source_cell() const;
	Vector2 _cell_extent(Vector2i p_cell) const;
	Vector3 _tile_position(Vector2i p_cell, Vector2i p_origin) const;
	void _setup_materials();
	void _refresh_ground_material();
	void _update_grid();
#ifdef TOOLS_ENABLED
	void _update_cell_coordinates();
#endif
	void _index_terrain_cells();
	void _refresh_authored_cells();
	bool _has_heightfield_terrain_cell(Vector2i p_cell) const;
	void _set_heightfield_preview_visible(const Rect2i &p_region, bool p_visible);
	Node3D *_load_heightfield_terrain_cell(Vector2i p_cell);
	void _retire_terrain_scene_resource(Vector2i p_cell);
	void _clear_terrain_scene_resources();
	void _queue_terrain_prefetch(const Vector2 &p_direction);
	void _update_terrain_prefetch();
	Node *_get_terrain_cell(Vector2i p_cell) const;
	Node3D *_instantiate_terrain_cell(Vector2i p_cell);
	Ref<Mesh> _get_test_terrain_mesh(Vector2i p_cell) const;
	Node3D *_make_test_tile(Vector2i p_cell, bool p_collision);
	void _clear_tiles(HashMap<Vector2i, Node3D *> &r_tiles);
	void _refresh_editor_tiles();
	void _notify_world_layout_changed();
	Node3D *_get_streaming_source() const;
	void _apply_playtest_spawn();
	void _place_runtime_spawn_on_terrain();
	bool _is_playtest_spawn_submerged(const Vector3 &p_ground_position) const;
	void _reject_playtest_spawn(const String &p_reason);
	bool _validate_playtest_spawn_support();
	void _update_runtime();
	void _setup_distant_terrain();
	void _rebase_authored_content(Node3D *p_source, const Vector3 &p_offset);
	void _index_distant_scenes();
	void _update_distant_scenes();
	void _rebuild_desired();
	bool _retire_tiles();
	bool _attach_tiles();
	bool _shift_origin_if_needed(Node3D *p_source, const Vector3 &p_local_position);

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void input(const Ref<InputEvent> &p_event) override;

public:
	void set_world_size(Vector2i p_size);
	Vector2i get_world_size() const { return world_size; }

	void set_cell_size(int p_size);
	int get_cell_size() const { return cell_size; }

	void set_load_distance(int p_distance);
	int get_load_distance() const { return load_distance; }

	void set_show_cell_grid(bool p_show);
	bool get_show_cell_grid() const { return show_cell_grid; }
	void set_show_runtime_debug(bool p_show);
	bool get_show_runtime_debug() const { return show_runtime_debug; }
	void set_show_cell_coordinates(bool p_show);
	bool get_show_cell_coordinates() const { return show_cell_coordinates; }

	void set_streaming_source(const NodePath &p_path);
	NodePath get_streaming_source() const { return streaming_source; }

	Vector2i get_cell_count() const;
	Terrain *get_heightfield_terrain() const;
	bool has_test_cell(Vector2i p_cell) const;
	bool has_authored_cell(Vector2i p_cell) const;
	const HashSet<Vector2i> &get_authored_cells() const { return authored_cells; }
	PackedInt64Array get_test_cells() const { return test_cells; }
	void set_test_cells(const PackedInt64Array &p_cells);
	void set_test_terrain_meshes(const Dictionary &p_meshes);
	Dictionary get_test_terrain_meshes() const { return test_terrain_meshes; }

	PackedInt64Array get_test_cells_with_region(const Rect2i &p_region) const;
	bool is_editor_cell_loaded(Vector2i p_cell) const;
	void load_editor_region(const Rect2i &p_region);
	void unload_editor_region(const Rect2i &p_region);
	void fill_test_cells(const Rect2i &p_region);

	Vector3 get_origin_offset() const { return _tile_position(origin_cell, Vector2i()); }
#ifdef TOOLS_ENABLED
	Vector<Ref<ShaderMaterial>> get_kit_ground_materials() const;
	static Dictionary rasterize_kit_regions(const Array &p_records, const Rect2 &p_bounds);
	static Dictionary generate_region_textures(const Array &p_regions, const Rect2 &p_bounds, const PackedFloat32Array &p_heights, Vector2i p_size, Vector2i p_resolution, int p_padding = -1);
	void set_kit_region_overlay(const Ref<Texture2D> &p_texture, const Vector4 &p_uv);
	void flush_terrain_edits() { distant_terrain.flush_edits(); }
	void close_terrain_preview();
	void refresh_sculpt_cell(Vector2i p_cell);
	void refresh_paint_cell(Vector2i p_cell, const Ref<Image> &p_mask, const Dictionary &p_weights);
#endif
	Dictionary get_diagnostics() const;
	PackedStringArray get_configuration_warnings() const override;
};
