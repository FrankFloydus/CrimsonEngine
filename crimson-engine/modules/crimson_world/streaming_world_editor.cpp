/**************************************************************************/
/*  streaming_world_editor.cpp                                          */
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

#include "streaming_world_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "editor/docks/editor_dock.h"
#include "editor/docks/editor_dock_manager.h"
#include "editor/editor_data.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/plugins/editor_plugin_list.h"
#include "editor/run/editor_run_bar.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_object_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/label.h"
#include "scene/gui/popup_menu.h"
#include "scene/main/scene_tree.h"
#include "scene/main/timer.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/font.h"
#include "servers/physics_3d/physics_server_3d.h"
#include "servers/rendering/rendering_server.h"

namespace {
bool get_spawn_cell(StreamingWorld *p_world, const Vector3 &p_global_position, Vector3 &r_local_position, Vector2i &r_cell) {
	const Vector3 position = p_world->to_local(p_global_position);
	const Vector2i world_size = p_world->get_world_size();
	if (!position.is_finite() || position.x < 0.0 || position.z < 0.0 || position.x >= world_size.x || position.z >= world_size.y) {
		return false;
	}
	const int cell_size = p_world->get_cell_size();
	r_local_position = position;
	r_cell = Vector2i(Math::floor(position.x / cell_size), Math::floor(position.z / cell_size));
	return true;
}

// Sample the same two triangles as the baked terrain grid, at the clicked X/Z.
bool get_detail_height(const CrimsonTerrain *p_terrain, const PackedFloat32Array &p_heights, const Vector2 &p_xz, real_t &r_height) {
	const int resolution = p_terrain->get_height_segments_per_cell();
	const Vector2i grid = p_terrain->get_cell_count() * resolution;
	const int width = grid.x + 1;
	if (grid.x <= 0 || grid.y <= 0 || p_heights.size() != int64_t(width) * (grid.y + 1)) {
		return false;
	}
	const Vector2 sample = p_xz * (real_t(resolution) / p_terrain->get_cell_size());
	if (sample.x < 0.0 || sample.x > grid.x || sample.y < 0.0 || sample.y > grid.y) {
		return false;
	}
	const Vector2i quad = Vector2i(sample.floor()).min(grid - Vector2i(1, 1));
	const real_t u = sample.x - quad.x;
	const real_t v = sample.y - quad.y;
	const float *heights = p_heights.ptr() + quad.y * width + quad.x;
	if (u + v <= 1.0) {
		r_height = heights[0] + u * (heights[1] - heights[0]) + v * (heights[width] - heights[0]);
	} else {
		r_height = heights[width + 1] + (1.0 - u) * (heights[width] - heights[width + 1]) + (1.0 - v) * (heights[1] - heights[width + 1]);
	}
	return true;
}

bool is_underwater(const CrimsonTerrain *p_terrain, const Vector3 &p_terrain_local_position) {
	if (!p_terrain || !p_terrain->get_water_enabled()) {
		return false;
	}
	const Vector2 extent = Vector2(p_terrain->get_cell_count()) * p_terrain->get_cell_size();
	const Vector2 xz(p_terrain_local_position.x, p_terrain_local_position.z);
	return Rect2(Vector2(), extent).has_point(xz) && p_terrain_local_position.y <= p_terrain->get_water_level();
}

bool ray_hits_water(const CrimsonTerrain *p_terrain, const PackedFloat32Array &p_heights, const Vector3 &p_ray_start, const Vector3 &p_ray_end) {
	if (!p_terrain || !p_terrain->get_water_enabled() || !p_terrain->is_visible_in_tree()) {
		return false;
	}

	const Vector3 start = p_terrain->to_local(p_ray_start);
	const Vector3 segment = p_terrain->to_local(p_ray_end) - start;
	if (Math::is_zero_approx(segment.y)) {
		return false;
	}
	const real_t t = (p_terrain->get_water_level() - start.y) / segment.y;
	if (t < 0.0 || t > 1.0) {
		return false;
	}

	const Vector3 hit = start + segment * t;
	real_t floor;
	return get_detail_height(p_terrain, p_heights, Vector2(hit.x, hit.z), floor) && floor < p_terrain->get_water_level();
}

bool get_cell_spawn_position(StreamingWorld *p_world, const CrimsonTerrain *p_terrain, Vector2i p_cell, Vector3 &r_position) {
	const PackedFloat32Array heights = p_terrain->get_heights();
	const int cell_size = p_world->get_cell_size();
	const Vector2 cell_start = Vector2(p_cell) * cell_size;
	const Vector2 extent = (Vector2(p_world->get_world_size()) - cell_start).min(Vector2(cell_size, cell_size));
	const Vector2 center = cell_start + extent * 0.5;
	const Transform3D world_to_terrain = p_terrain->get_global_transform().affine_inverse() * p_world->get_global_transform();
	const Transform3D terrain_to_world = world_to_terrain.affine_inverse();

	const auto test_position = [&](const Vector2 &p_xz, Vector3 &r_candidate) {
		Vector3 local = world_to_terrain.xform(Vector3(p_xz.x, 0.0, p_xz.y));
		if (!get_detail_height(p_terrain, heights, Vector2(local.x, local.z), local.y) || is_underwater(p_terrain, local)) {
			return false;
		}
		r_candidate = Vector3(p_xz.x, terrain_to_world.xform(local).y, p_xz.y);
		return true;
	};

	if (test_position(center, r_position)) {
		return true;
	}

	// Use the nearest dry detailed sample inside the selected cell.
	const real_t step = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
	real_t best = real_t(Math::INF);
	for (real_t z = step * 0.5; z < extent.y; z += step) {
		for (real_t x = step * 0.5; x < extent.x; x += step) {
			const Vector2 sample = cell_start + Vector2(x, z);
			const real_t distance = center.distance_squared_to(sample);
			Vector3 candidate;
			if (distance < best && test_position(sample, candidate)) {
				best = distance;
				r_position = candidate;
			}
		}
	}
	return Math::is_finite(best);
}

bool uses_heightfield_cell(const StreamingWorld *p_world, const CrimsonTerrain *p_terrain, Vector2i p_cell) {
	return p_terrain && p_terrain->has_terrain() && p_terrain->get_cell_size() == p_world->get_cell_size() &&
			Rect2i(Vector2i(), p_terrain->get_cell_count()).has_point(p_cell);
}

bool has_mesh_spawn_support(StreamingWorld *p_world, const Ref<World3D> &p_world_3d, const Vector3 &p_global_hit) {
	if (p_world_3d.is_null()) {
		return false;
	}
	PhysicsDirectSpaceState3D *space = p_world_3d->get_direct_space_state();
	if (!space) {
		return false;
	}
	PhysicsServer3DTypes::RayParameters query;
	const Vector3 margin(0, 0.6, 0);
	query.from = p_global_hit + margin;
	query.to = p_global_hit - margin;
	if (CollisionObject3D *source = Object::cast_to<CollisionObject3D>(p_world->get_node_or_null(p_world->get_streaming_source()))) {
		query.collision_mask = source->get_collision_mask();
		query.exclude.insert(source->get_rid());
	}
	PhysicsServer3DTypes::RayResult support;
	return space->intersect_ray(query, support) && support.normal.y > 0.0;
}
} // namespace

static int get_axis_label_step(real_t p_min_spacing, real_t p_cell_pixels) {
	const int min_cells = MAX(1, int(Math::ceil(p_min_spacing / p_cell_pixels)));
	int power_of_ten = 1;
	while (10 * power_of_ten < min_cells) {
		power_of_ten *= 10;
	}
	for (int factor : { 1, 2, 5 }) {
		if (min_cells <= factor * power_of_ten) {
			return factor * power_of_ten;
		}
	}
	return 10 * power_of_ten;
}

void StreamingWorldEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			dock = memnew(EditorDock);
			dock->set_name("WorldCells");
			dock->set_title(TTRC("World Cells"));
			dock->set_layout_key("StreamingWorldCells");
			dock->set_icon_name(SNAME("GridMap"));
			dock->set_default_slot(EditorDock::DOCK_SLOT_LEFT_BR);
			dock->set_transient(true);

			VBoxContainer *content = memnew(VBoxContainer);
			dock->add_child(content);

			world_summary = memnew(Label);
			content->add_child(world_summary);

			cell_map = memnew(Control);
			cell_map->set_name("WorldCellsMap");
			cell_map->set_custom_minimum_size(Size2(168, 168) * EDSCALE);
			cell_map->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			cell_map->set_clip_contents(true);
			cell_map->set_mouse_filter(Control::MOUSE_FILTER_STOP);
			cell_map->set_tooltip_text(TTRC("Left-drag to select cells. Double-click to frame the selection in 3D. Right-click for cell actions. Scroll to zoom. Middle-drag to pan. The map's Y axis is the 3D world's Z axis."));
			cell_map->connect(SceneStringName(draw), callable_mp(this, &StreamingWorldEditorPlugin::_draw_cell_map));
			cell_map->connect(SceneStringName(gui_input), callable_mp(this, &StreamingWorldEditorPlugin::_cell_map_input));
			content->add_child(cell_map);

			relief_update_timer = memnew(Timer);
			relief_update_timer->set_one_shot(true);
			relief_update_timer->set_wait_time(0.12);
			relief_update_timer->connect(SNAME("timeout"), callable_mp(this, &StreamingWorldEditorPlugin::_update_relief_texture));
			dock->add_child(relief_update_timer);
			cell_map->connect(SceneStringName(visibility_changed), callable_mp(this, &StreamingWorldEditorPlugin::_queue_relief_update));

			Label *legend = memnew(Label);
			legend->set_text(TTRC("Empty (gray), authored (blue), loaded (green)"));
			legend->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			content->add_child(legend);

			selection_summary = memnew(Label);
			selection_summary->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			content->add_child(selection_summary);

			cell_menu = memnew(PopupMenu);
			cell_menu->set_name("WorldCellsContextMenu");
			cell_menu->add_item(TTRC("Load Selected"), LOAD_CELLS);
			cell_menu->add_item(TTRC("Unload Selected"), UNLOAD_CELLS);
			cell_menu->add_item(TTRC("Extend Terrain to Selection"), EXTEND_TERRAIN);
			cell_menu->add_item(TTRC("Fill Test Cells"), FILL_CELLS);
			cell_menu->add_separator();
			cell_menu->add_item(TTRC("Play from Here"), PLAY_FROM_CELL);
			cell_menu->connect(SceneStringName(id_pressed), callable_mp(this, &StreamingWorldEditorPlugin::_cell_action_pressed));
			cell_map->add_child(cell_menu);

			viewport_menu = memnew(PopupMenu);
			viewport_menu->set_name("WorldViewportContextMenu");
			viewport_menu->add_item(TTRC("Play from Here"), PLAY_FROM_CELL);
			viewport_menu->connect(SceneStringName(id_pressed), callable_mp(this, &StreamingWorldEditorPlugin::_play_from_viewport));
			add_child(viewport_menu);
			set_input_event_forwarding_always_enabled();

			add_dock(dock);
			EditorDockManager::get_singleton()->set_dock_enabled(dock, false);
			EditorNode::get_singleton()->get_editor_selection()->connect(SNAME("selection_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_update_world_selection));
			_update_world_selection();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			EditorNode::get_singleton()->get_editor_plugins_force_input_forwarding()->remove_plugin(this);
			memdelete(viewport_menu);
			viewport_menu = nullptr;
			EditorNode::get_singleton()->get_editor_selection()->disconnect(SNAME("selection_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_update_world_selection));
			if (StreamingWorld *world = _get_world()) {
				world->disconnect(SNAME("world_cells_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_refresh));
			}
			world_id = ObjectID();
			_sync_relief_terrain();
			remove_dock(dock);
			memdelete(dock);
			dock = nullptr;
			relief_update_timer = nullptr;
		} break;
	}
}

StreamingWorld *StreamingWorldEditorPlugin::_get_world() const {
	return world_id.is_valid() ? ObjectDB::get_instance<StreamingWorld>(world_id) : nullptr;
}

void StreamingWorldEditorPlugin::_update_world_selection() {
	EditorSelection *editor_selection = EditorNode::get_singleton()->get_editor_selection();
	const List<Node *> selected_nodes = editor_selection->get_full_selected_node_list();
	Node *selected = selected_nodes.size() == 1 ? selected_nodes.front()->get() : nullptr;
	StreamingWorld *next = Object::cast_to<StreamingWorld>(selected);
	if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(selected)) {
		next = Object::cast_to<StreamingWorld>(terrain->get_parent());
	}
	const ObjectID next_id = next ? next->get_instance_id() : ObjectID();
	if (world_id == next_id) {
		_sync_relief_terrain();
		return;
	}

	if (StreamingWorld *previous = _get_world()) {
		previous->disconnect(SNAME("world_cells_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_refresh));
	}
	cell_menu->hide();
	world_id = next_id;
	selection = Rect2i();
	map_pan = Vector2();
	map_zoom = 1.0;
	selecting = false;
	selection_dragged = false;
	panning = false;

	EditorDockManager::get_singleton()->set_dock_enabled(dock, next != nullptr);
	if (next) {
		next->connect(SNAME("world_cells_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_refresh));
		dock->make_visible();
	}
	_refresh();
}

void StreamingWorldEditorPlugin::_refresh() {
	StreamingWorld *world = _get_world();
	_sync_relief_terrain();
	const Vector2i count = world ? world->get_cell_count() : Vector2i();
	selection = selection.intersection(Rect2i(Vector2i(), count));
	const int64_t selected_count = int64_t(selection.size.x) * selection.size.y;
	if (world) {
		world_summary->set_text(vformat(TTR("%d x %d cells   |   %d authored"), count.x, count.y, world->get_authored_cells().size()));
	}
	if (selected_count == 1) {
		const String state = world->is_editor_cell_loaded(selection.position) ? TTR("Loaded") : (world->has_authored_cell(selection.position) ? TTR("Authored") : TTR("Empty"));
		selection_summary->set_text(vformat(TTR("Cell (%d, %d)   |   %s"), selection.position.x, selection.position.y, state));
	} else if (selected_count > 0) {
		const Vector2i last = selection.get_end() - Vector2i(1, 1);
		selection_summary->set_text(vformat(TTR("%d selected   |   (%d, %d) to (%d, %d)"), selected_count, selection.position.x, selection.position.y, last.x, last.y));
	} else {
		selection_summary->set_text(TTR("Select cells and right-click for actions."));
	}
	const CrimsonTerrain *terrain = world ? world->get_heightfield_terrain() : nullptr;
	cell_menu->set_item_disabled(cell_menu->get_item_index(EXTEND_TERRAIN), !terrain || !terrain->can_extend_to_region(selection));
	cell_menu->set_item_disabled(cell_menu->get_item_index(PLAY_FROM_CELL), selected_count != 1);
	cell_map->queue_redraw();
}

void StreamingWorldEditorPlugin::_sync_relief_terrain() {
	StreamingWorld *world = _get_world();
	CrimsonTerrain *terrain = world ? world->get_heightfield_terrain() : nullptr;
	const ObjectID next_id = terrain ? terrain->get_instance_id() : ObjectID();
	if (relief_terrain_id == next_id) {
		return;
	}

	const Callable update = callable_mp(this, &StreamingWorldEditorPlugin::_queue_relief_update);
	if (CrimsonTerrain *previous = ObjectDB::get_instance<CrimsonTerrain>(relief_terrain_id)) {
		previous->disconnect(SNAME("terrain_edited"), update);
		previous->disconnect(SNAME("terrain_cells_changed"), update);
		previous->disconnect(SNAME("water_settings_changed"), update);
	}
	relief_terrain_id = next_id;
	relief_cell_count = Vector2i();
	terrain_relief.unref();
	relief_update_timer->stop();
	if (terrain) {
		terrain->connect(SNAME("terrain_edited"), update);
		terrain->connect(SNAME("terrain_cells_changed"), update);
		terrain->connect(SNAME("water_settings_changed"), update);
		_queue_relief_update();
	}
}

void StreamingWorldEditorPlugin::_queue_relief_update() {
	if (relief_terrain_id.is_valid() && cell_map->is_visible_in_tree() && relief_update_timer->is_inside_tree()) {
		relief_update_timer->start();
	}
}

void StreamingWorldEditorPlugin::_update_relief_texture() {
	const CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(relief_terrain_id);
	relief_cell_count = terrain ? terrain->get_cell_count() : Vector2i();
	const Vector2i segments = terrain ? relief_cell_count * terrain->get_height_segments_per_cell() : Vector2i();
	const int sample_width = segments.x + 1;
	const PackedFloat32Array samples = terrain ? terrain->get_heights() : PackedFloat32Array();
	if (segments.x < 1 || segments.y < 1 || samples.size() != sample_width * (segments.y + 1)) {
		terrain_relief.unref();
		cell_map->queue_redraw();
		return;
	}

	// Sample the shared heightfield directly. This works with every terrain cell unloaded.
	const int longest_side = MAX(relief_cell_count.x, relief_cell_count.y);
	const int map_size = CLAMP(longest_side * 12, 128, 512);
	const int width = MAX(1, map_size * relief_cell_count.x / longest_side);
	const int height = MAX(1, map_size * relief_cell_count.y / longest_side);
	const Vector2 spacing = Vector2(relief_cell_count) * terrain->get_cell_size() / Vector2(width, height);
	const float *source = samples.ptr();
	Vector<float> map_heights;
	ERR_FAIL_COND(map_heights.resize(width * height) != OK);
	float *elevations = map_heights.ptrw();
	for (int z = 0; z < height; z++) {
		const float sample_z = (z + 0.5f) * segments.y / height;
		const int top = int(sample_z);
		const float *north = source + top * sample_width;
		const float *south = north + sample_width;
		for (int x = 0; x < width; x++) {
			const float sample_x = (x + 0.5f) * segments.x / width;
			const int left = int(sample_x);
			const float north_height = Math::lerp(north[left], north[left + 1], sample_x - left);
			const float south_height = Math::lerp(south[left], south[left + 1], sample_x - left);
			elevations[z * width + x] = Math::lerp(north_height, south_height, sample_z - top);
		}
	}

	const float water_level = terrain->get_water_level();
	const bool water_enabled = terrain->get_water_enabled();
	const Color deep_water(0.11, 0.27, 0.37);
	const Color shallow_water(0.31, 0.50, 0.56);
	const Color low_ground(0.55, 0.54, 0.37);
	const Color high_ground(0.72, 0.66, 0.55);
	const Color rocky_ground(0.67, 0.65, 0.60);
	const Vector3 light_direction = Vector3(-0.53, 0.76, -0.37).normalized();
	PackedByteArray pixels;
	ERR_FAIL_COND(pixels.resize(width * height * 3) != OK);
	uint8_t *colors = pixels.ptrw();
	for (int z = 0; z < height; z++) {
		const int north = MAX(z - 1, 0);
		const int south = MIN(z + 1, height - 1);
		for (int x = 0; x < width; x++) {
			const float elevation = elevations[z * width + x];
			Color color;
			if (water_enabled && elevation < water_level) {
				color = shallow_water.lerp(deep_water, Math::smoothstep(0.0f, 30.0f, water_level - elevation));
			} else {
				const int west = MAX(x - 1, 0);
				const int east = MIN(x + 1, width - 1);
				const real_t slope_x = (elevations[z * width + east] - elevations[z * width + west]) / (MAX(east - west, 1) * spacing.x);
				const real_t slope_z = (elevations[south * width + x] - elevations[north * width + x]) / (MAX(south - north, 1) * spacing.y);
				const Vector3 normal = Vector3(-slope_x, 1.0, -slope_z).normalized();
				const float above_base = elevation - (water_enabled ? water_level : 0.0f);
				color = low_ground.lerp(high_ground, Math::smoothstep(20.0f, 550.0f, above_base));
				color = color.lerp(rocky_ground, Math::smoothstep(real_t(0.08), real_t(0.40), real_t(1.0) - normal.y));
				color *= real_t(0.62) + real_t(0.48) * MAX(real_t(0.0), normal.dot(light_direction));
			}
			*colors++ = uint8_t(CLAMP(color.r * 255.0f, 0.0f, 255.0f));
			*colors++ = uint8_t(CLAMP(color.g * 255.0f, 0.0f, 255.0f));
			*colors++ = uint8_t(CLAMP(color.b * 255.0f, 0.0f, 255.0f));
		}
	}

	const Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGB8, pixels);
	if (terrain_relief.is_valid() && terrain_relief->get_size() == Vector2(width, height)) {
		terrain_relief->update(image);
	} else {
		terrain_relief = ImageTexture::create_from_image(image);
	}
	cell_map->queue_redraw();
}

Rect2 StreamingWorldEditorPlugin::_get_map_area() const {
	const Vector2 axis_margin = Vector2(44, 24) * EDSCALE;
	return Rect2(axis_margin, (cell_map->get_size() - axis_margin).max(Vector2()));
}

Rect2 StreamingWorldEditorPlugin::_get_map_rect() const {
	StreamingWorld *world = _get_world();
	if (!world) {
		return Rect2();
	}
	const Vector2i count = world->get_cell_count();
	if (count.x <= 0 || count.y <= 0) {
		return Rect2();
	}

	const Rect2 map_area = _get_map_area();
	const real_t margin = 16.0 * EDSCALE;
	const real_t fitted_cell_size = MAX(real_t(0.001), MIN((map_area.size.x - margin) / count.x, (map_area.size.y - margin) / count.y));
	const Size2 extent = Vector2(count) * (fitted_cell_size * map_zoom);
	return Rect2(map_area.position + (map_area.size - extent) * 0.5 + map_pan, extent);
}

Vector2i StreamingWorldEditorPlugin::_get_cell_at(const Vector2 &p_position) const {
	StreamingWorld *world = _get_world();
	const Rect2 map_rect = _get_map_rect();
	if (!world || !map_rect.has_area()) {
		return Vector2i();
	}

	const Vector2i count = world->get_cell_count();
	const Vector2 normalized = (p_position - map_rect.position) / map_rect.size;
	return Vector2i(
			CLAMP(int(Math::floor(normalized.x * count.x)), 0, count.x - 1),
			CLAMP(int(Math::floor(normalized.y * count.y)), 0, count.y - 1));
}

void StreamingWorldEditorPlugin::_draw_cell_map() {
	StreamingWorld *world = _get_world();
	const Rect2 map_rect = _get_map_rect();
	const Rect2 canvas(Vector2(), cell_map->get_size());
	const Rect2 map_area = _get_map_area();
	const Color background = cell_map->get_theme_color(SNAME("dark_color_2"), EditorStringName(Editor));
	cell_map->draw_rect(canvas, background);
	if (!world || !map_rect.has_area() || !map_area.intersects(map_rect)) {
		return;
	}

	const Vector2i count = world->get_cell_count();
	const real_t cell_pixels = map_rect.size.x / count.x;
	const Color foreground = cell_map->get_theme_color(SNAME("font_color"), EditorStringName(Editor));
	const Color grid_color = terrain_relief.is_valid() ? Color(background, 0.40) : background.lerp(foreground, 0.24);
	const Color empty_color = background.lerp(foreground, 0.07);
	const Color authored_color(0.22, 0.43, 0.68, terrain_relief.is_valid() ? 0.12 : 1.0);
	const Color loaded_color(0.20, 0.77, 0.45, terrain_relief.is_valid() ? 0.44 : 1.0);
	const Color selection_color = cell_map->get_theme_color(SNAME("accent_color"), EditorStringName(Editor));
	const Vector2i first = _get_cell_at(map_area.position);
	const Vector2i last = _get_cell_at(map_area.get_end());

	cell_map->draw_rect(map_rect, empty_color);
	if (terrain_relief.is_valid()) {
		const CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(relief_terrain_id);
		const real_t terrain_cell_pixels = terrain ? cell_pixels * terrain->get_cell_size() / world->get_cell_size() : cell_pixels;
		const Rect2 terrain_rect(map_rect.position, Vector2(relief_cell_count) * terrain_cell_pixels);
		const Rect2 visible = terrain_rect.intersection(map_rect).intersection(map_area);
		if (visible.has_area()) {
			const Vector2 pixels_per_unit = terrain_relief->get_size() / terrain_rect.size;
			const Rect2 source((visible.position - terrain_rect.position) * pixels_per_unit, visible.size * pixels_per_unit);
			cell_map->draw_texture_rect_region(terrain_relief, visible, source);
		}
	}
	if (cell_pixels >= 3.0 * EDSCALE) {
		const real_t line_width = MAX(real_t(1), real_t(EDSCALE));
		for (int z = first.y; z <= last.y; z++) {
			for (int x = first.x; x <= last.x; x++) {
				const Vector2i cell(x, z);
				const Rect2 tile(map_rect.position + Vector2(cell) * cell_pixels, Size2(cell_pixels, cell_pixels));
				if (world->is_editor_cell_loaded(cell)) {
					cell_map->draw_rect(tile, loaded_color);
				} else if (world->has_authored_cell(cell)) {
					cell_map->draw_rect(tile, authored_color);
				}
				cell_map->draw_rect(tile, grid_color, false, line_width);
			}
		}
	} else {
		for (const Vector2i &cell : world->get_authored_cells()) {
			if (cell.x < first.x || cell.x > last.x || cell.y < first.y || cell.y > last.y) {
				continue;
			}
			const Rect2 tile(map_rect.position + Vector2(cell) * cell_pixels, Size2(cell_pixels, cell_pixels));
			cell_map->draw_rect(tile, world->is_editor_cell_loaded(cell) ? loaded_color : authored_color);
		}
	}
	cell_map->draw_rect(map_rect, grid_color, false, MAX(real_t(1), real_t(EDSCALE)));
	if (selection.has_area()) {
		const Rect2 selected(map_rect.position + Vector2(selection.position) * cell_pixels, Vector2(selection.size) * cell_pixels);
		cell_map->draw_rect(selected, Color(selection_color, 0.20));
		cell_map->draw_rect(selected, selection_color, false, MAX(real_t(1), real_t(2) * EDSCALE));
	}
	_draw_cell_axes(canvas, map_rect, count, background, foreground);
}

void StreamingWorldEditorPlugin::_draw_cell_axes(const Rect2 &p_canvas, const Rect2 &p_map_rect, Vector2i p_count, const Color &p_background, const Color &p_foreground) {
	const Rect2 visible_map = p_map_rect.intersection(_get_map_area());
	const Vector2i first = _get_cell_at(visible_map.position);
	const Vector2i last = _get_cell_at(visible_map.get_end());
	const real_t cell_pixels = p_map_rect.size.x / p_count.x;
	const Ref<Font> font = cell_map->get_theme_default_font();
	const int font_size = MAX(1, cell_map->get_theme_default_font_size() - int(Math::round(2 * EDSCALE)));
	const real_t padding = 6 * EDSCALE;
	const real_t top_baseline = visible_map.position.y - padding - font->get_descent(font_size);
	const real_t left_label_offset = (font->get_ascent(font_size) - font->get_descent(font_size)) * 0.5;
	const real_t max_x_width = font->get_string_size(itos(p_count.x - 1), HORIZONTAL_ALIGNMENT_LEFT, -1, font_size).x;
	const int x_step = get_axis_label_step(max_x_width + padding, cell_pixels);
	const int y_step = get_axis_label_step(font->get_height(font_size) + padding, cell_pixels);
	const Color axis_text = p_background.lerp(p_foreground, 0.8);

	// Keep the rulers visible outside the grid when its edges are panned offscreen.
	cell_map->draw_rect(Rect2(0, 0, p_canvas.size.x, visible_map.position.y), p_background);
	cell_map->draw_rect(Rect2(0, visible_map.position.y, visible_map.position.x, p_canvas.size.y - visible_map.position.y), p_background);
	const real_t left_band = visible_map.position.x - padding;
	cell_map->draw_string(font, Point2(left_band - 34 * EDSCALE, top_baseline), TTR("X / Y"), HORIZONTAL_ALIGNMENT_RIGHT, 34 * EDSCALE, font_size, axis_text);

	for (int x = ((first.x + x_step - 1) / x_step) * x_step; x <= last.x; x += x_step) {
		const real_t center = p_map_rect.position.x + (x + 0.5) * cell_pixels;
		if (center < visible_map.position.x || center > visible_map.get_end().x) {
			continue;
		}
		cell_map->draw_string(font, Point2(center - max_x_width * 0.5, top_baseline), itos(x), HORIZONTAL_ALIGNMENT_CENTER, max_x_width, font_size, axis_text);
	}
	for (int y = ((first.y + y_step - 1) / y_step) * y_step; y <= last.y; y += y_step) {
		const real_t center = p_map_rect.position.y + (y + 0.5) * cell_pixels;
		if (center < visible_map.position.y || center > visible_map.get_end().y) {
			continue;
		}
		cell_map->draw_string(font, Point2(0, center + left_label_offset), itos(y), HORIZONTAL_ALIGNMENT_RIGHT, left_band, font_size, axis_text);
	}
}

void StreamingWorldEditorPlugin::_select_to(const Vector2i &p_cell) {
	const Vector2i start(MIN(selection_start.x, p_cell.x), MIN(selection_start.y, p_cell.y));
	const Vector2i end(MAX(selection_start.x, p_cell.x), MAX(selection_start.y, p_cell.y));
	selection = Rect2i(start, end - start + Vector2i(1, 1));
	_refresh();
}

void StreamingWorldEditorPlugin::_focus_selection(StreamingWorld *p_world) const {
	const real_t cell_size = p_world->get_cell_size();
	const Vector2 first = Vector2(selection.position) * cell_size;
	const Vector2 end = (Vector2(selection.get_end()) * cell_size).min(Vector2(p_world->get_world_size()));
	AABB terrain_bounds;
	if (const CrimsonTerrain *terrain = p_world->get_heightfield_terrain()) {
		terrain_bounds = terrain->get_transform().xform(terrain->get_region_bounds(selection));
	}
	const AABB local_bounds(Vector3(first.x, terrain_bounds.position.y, first.y), Vector3(end.x - first.x, terrain_bounds.size.y, end.y - first.y));
	Node3DEditor *editor_3d = Node3DEditor::get_singleton();
	EditorDockManager::get_singleton()->force_focus_dock(editor_3d);
	editor_3d->get_last_used_viewport()->focus_aabb(p_world->get_global_transform().xform(local_bounds));
}

void StreamingWorldEditorPlugin::_cell_map_input(const Ref<InputEvent> &p_event) {
	StreamingWorld *world = _get_world();
	if (!world) {
		return;
	}

	const Ref<InputEventMouseButton> button = p_event;
	if (button.is_valid()) {
		switch (button->get_button_index()) {
			case MouseButton::LEFT: {
				const Vector2i cell = _get_cell_at(button->get_position());
				if (button->is_pressed()) {
					if (!_get_map_area().intersection(_get_map_rect()).has_point(button->get_position())) {
						return;
					}
					if (button->is_double_click()) {
						selecting = false;
						if (!selection.has_point(cell)) {
							selection_start = cell;
							_select_to(cell);
						}
						_focus_selection(world);
					} else {
						selecting = true;
						selection_dragged = false;
						selection_start = cell;
						if (!selection.has_point(cell)) {
							_select_to(cell);
						}
					}
				} else if (selecting) {
					selecting = false;
					if (selection_dragged || cell != selection_start) {
						_select_to(cell);
					}
				}
			} break;
			case MouseButton::RIGHT: {
				if (!_get_map_area().intersection(_get_map_rect()).has_point(button->get_position())) {
					return;
				}
				// Open after release so the same click cannot act on the new popup.
				if (!button->is_pressed()) {
					_popup_cell_menu(button->get_position());
				}
			} break;
			case MouseButton::MIDDLE: {
				panning = button->is_pressed();
			} break;
			case MouseButton::WHEEL_UP:
			case MouseButton::WHEEL_DOWN: {
				if (!button->is_pressed()) {
					return;
				}
				const Rect2 before = _get_map_rect();
				if (!before.has_area()) {
					return;
				}
				const real_t factor = button->get_button_index() == MouseButton::WHEEL_UP ? 1.25 : 0.8;
				map_zoom = CLAMP(map_zoom * factor, real_t(1.0), real_t(4096.0));
				if (map_zoom == 1.0) {
					map_pan = Vector2();
				} else {
					const Vector2 relative = (button->get_position() - before.position) / before.size;
					const Rect2 after = _get_map_rect();
					map_pan += button->get_position() - (after.position + after.size * relative);
				}
				cell_map->queue_redraw();
			} break;
			default:
				return;
		}
		cell_map->accept_event();
		return;
	}

	const Ref<InputEventMouseMotion> motion = p_event;
	if (motion.is_valid()) {
		if (panning) {
			map_pan += motion->get_relative();
			cell_map->queue_redraw();
			cell_map->accept_event();
		} else if (selecting) {
			const Vector2i cell = _get_cell_at(motion->get_position());
			selection_dragged = selection_dragged || cell != selection_start;
			if (selection_dragged) {
				_select_to(cell);
			}
			cell_map->accept_event();
		}
	}
}

void StreamingWorldEditorPlugin::_popup_cell_menu(const Vector2 &p_position) {
	const Vector2i cell = _get_cell_at(p_position);
	if (!selection.has_point(cell)) {
		selection_start = cell;
		_select_to(cell);
	}
	const int play_item = cell_menu->get_item_index(PLAY_FROM_CELL);
	StreamingWorld *world = _get_world();
	const CrimsonTerrain *terrain = world ? world->get_heightfield_terrain() : nullptr;
	const bool single_cell = selection.size == Vector2i(1, 1);
	Vector3 dry_position;
	const bool flooded = single_cell && uses_heightfield_cell(world, terrain, selection.position) &&
			!get_cell_spawn_position(world, terrain, selection.position, dry_position);
	cell_menu->set_item_text(play_item, flooded ? TTR("Play from Here (No Dry Ground)") : TTR("Play from Here"));
	cell_menu->set_item_disabled(play_item, !single_cell || flooded);
	cell_menu->set_position(cell_map->get_screen_transform().xform(p_position));
	cell_menu->reset_size();
	cell_menu->popup();
}

void StreamingWorldEditorPlugin::_cell_action_pressed(int p_id) {
	StreamingWorld *world = _get_world();
	if (!world || !selection.has_area()) {
		return;
	}
	switch (p_id) {
		case LOAD_CELLS:
			world->load_editor_region(selection);
			break;
		case UNLOAD_CELLS:
			world->unload_editor_region(selection);
			break;
		case EXTEND_TERRAIN:
			_extend_selection(world);
			break;
		case FILL_CELLS:
			_fill_selection(world);
			break;
		case PLAY_FROM_CELL:
			if (selection.size == Vector2i(1, 1)) {
				_play_from_selection(world);
			}
			break;
	}
}

void StreamingWorldEditorPlugin::_extend_selection(StreamingWorld *p_world) {
	CrimsonTerrain *terrain = p_world->get_heightfield_terrain();
	if (!terrain || !terrain->can_extend_to_region(selection)) {
		return;
	}
	const Vector2i previous_count = terrain->get_cell_count();
	const PackedFloat32Array previous_heights = terrain->get_heights();
	if (terrain->extend_to_region(selection) != OK) {
		EditorNode::get_singleton()->show_warning(TTR("Could not extend terrain to the selected cells."));
		return;
	}

	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(TTR("Extend Terrain"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_terrain_layout"), terrain->get_cell_count(), terrain->get_heights(), selection);
	undo_redo->add_undo_method(terrain, SNAME("set_terrain_layout"), previous_count, previous_heights, Rect2i());
	undo_redo->commit_action(false);
}

void StreamingWorldEditorPlugin::_fill_selection(StreamingWorld *p_world) {
	const PackedInt64Array before = p_world->get_test_cells();
	const PackedInt64Array after = p_world->get_test_cells_with_region(selection);
	if (before == after) {
		return;
	}

	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(TTR("Fill Test Cells"), UndoRedo::MERGE_DISABLE, p_world);
	undo_redo->add_do_method(p_world, SNAME("set_test_cells"), after);
	undo_redo->add_undo_method(p_world, SNAME("set_test_cells"), before);
	undo_redo->commit_action();
}

EditorPlugin::AfterGUIInput StreamingWorldEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	const Ref<InputEventMouseButton> button = p_event;
	if (button.is_valid() && button->get_button_index() == MouseButton::RIGHT) {
		if (!button->is_pressed()) {
			// Let Godot restore the cursor and leave freelook before opening the menu.
			if (viewport_click_camera == p_camera->get_instance_id()) {
				callable_mp(this, &StreamingWorldEditorPlugin::_popup_viewport_menu).call_deferred(viewport_click_scene, viewport_ray_start, viewport_ray_end, viewport_popup_position);
			}
			viewport_click_camera = ObjectID();
			return AFTER_GUI_INPUT_PASS;
		}

		viewport_click_camera = ObjectID();
		Node *scene_root = get_tree()->get_edited_scene_root();
		if (!scene_root || button->is_alt_pressed() || button->is_shift_pressed() || button->is_ctrl_pressed() || button->is_meta_pressed() ||
				button->get_button_mask().has_flag(MouseButtonMask::LEFT) || button->get_button_mask().has_flag(MouseButtonMask::MIDDLE)) {
			return AFTER_GUI_INPUT_PASS;
		}
		Node3DEditor *editor = Node3DEditor::get_singleton();
		for (unsigned int index = 0; index < Node3DEditor::VIEWPORTS_COUNT; ++index) {
			Node3DEditorViewport *editor_viewport = editor->get_editor_viewport(index);
			// Exclude camera preview and active instant transforms.
			if (editor_viewport->get_camera_3d() != p_camera || editor_viewport->is_processing_input()) {
				continue;
			}
			const Point2 click = button->get_position();
			viewport_click_camera = p_camera->get_instance_id();
			viewport_click_scene = scene_root->get_instance_id();
			viewport_ray_start = p_camera->project_ray_origin(click);
			viewport_ray_end = p_camera->project_position(click, p_camera->get_far());
			viewport_popup_position = Point2i(editor_viewport->get_surface()->get_screen_position() + click);
			viewport_click_motion = 0.0;
			break;
		}
	} else if (viewport_click_camera.is_valid()) {
		const Ref<InputEventMouseMotion> motion = p_event;
		const Ref<InputEventKey> key = p_event;
		if (motion.is_valid()) {
			const Vector2 screen_delta = motion->get_relative_screen_position();
			viewport_click_motion += (screen_delta.is_zero_approx() ? motion->get_relative() : screen_delta).length();
			if (viewport_click_motion > 4.0 * EDSCALE) {
				viewport_click_camera = ObjectID();
			}
		} else if ((key.is_valid() && key->is_pressed()) || button.is_valid()) {
			// Mouse or keyboard navigation during RMB is a camera gesture.
			viewport_click_camera = ObjectID();
		}
	}
	return AFTER_GUI_INPUT_PASS;
}

void StreamingWorldEditorPlugin::_popup_viewport_menu(ObjectID p_scene, const Vector3 &p_ray_start, const Vector3 &p_ray_end, const Point2i &p_screen_position) {
	if (!viewport_menu || !is_inside_tree()) {
		return;
	}
	Node *scene_root = get_tree()->get_edited_scene_root();
	if (!scene_root || scene_root->get_instance_id() != p_scene) {
		return;
	}
	StreamingWorld *world = _get_world();
	if (!world || (world != scene_root && !scene_root->is_ancestor_of(world))) {
		world = Object::cast_to<StreamingWorld>(scene_root);
	}
	if (!world) {
		const TypedArray<Node> worlds = scene_root->find_children("*", "StreamingWorld", true, false);
		if (worlds.size() == 1) {
			Object *first_world = worlds[0];
			world = Object::cast_to<StreamingWorld>(first_world);
		}
	}
	if (!world) {
		return;
	}

	const Vector3 ray = p_ray_end - p_ray_start;
	const Vector3 direction = ray.normalized();
	if (direction.is_zero_approx()) {
		return;
	}
	real_t nearest = ray.length_squared();
	Vector3 hit;
	bool found = false;
	const auto consider = [&](const Vector3 &p_global_hit, bool p_mesh) {
		const real_t distance = p_ray_start.distance_squared_to(p_global_hit);
		if (distance <= nearest && get_spawn_cell(world, p_global_hit, viewport_spawn_position, viewport_spawn_cell)) {
			viewport_spawn_mesh = p_mesh;
			found = true;
			nearest = distance;
		}
	};

	const CrimsonTerrain *terrain = world->get_heightfield_terrain();
	if (terrain && terrain->raycast_editor(p_ray_start, direction, hit)) {
		consider(hit, false);
	}

	const Ref<World3D> world_3d = world->get_world_3d();
	if (world_3d.is_valid()) {
		// Look at visible scene mesh triangles so bridges, roofs and other raised
		// surfaces win over the heightfield behind them.
		const Vector<ObjectID> candidates = RS::get_singleton()->instances_cull_ray(p_ray_start, p_ray_start + direction * Math::sqrt(nearest), world_3d->get_scenario());
		for (const ObjectID &id : candidates) {
			MeshInstance3D *instance = ObjectDB::get_instance<MeshInstance3D>(id);
			if (!instance || !instance->get_owner() || !instance->is_visible_in_tree() || !scene_root->is_ancestor_of(instance) ||
					(terrain && terrain->is_ancestor_of(instance))) {
				continue;
			}
			const Ref<Mesh> mesh = instance->get_mesh();
			if (mesh.is_null()) {
				continue;
			}
			const Transform3D transform = instance->get_global_transform();
			if (Math::is_zero_approx(transform.basis.determinant())) {
				continue;
			}
			const Transform3D inverse = transform.affine_inverse();
			const Ref<TriangleMesh> triangles = mesh->generate_triangle_mesh();
			Vector3 normal;
			if (triangles.is_valid() && triangles->intersect_ray(inverse.xform(p_ray_start), inverse.basis.xform(direction).normalized(), hit, normal)) {
				consider(transform.xform(hit), true);
			}
		}
	}

	const PackedFloat32Array heights = terrain ? terrain->get_heights() : PackedFloat32Array();
	const bool water_in_front = ray_hits_water(terrain, heights, p_ray_start, p_ray_start + direction * Math::sqrt(nearest));
	if (!found && !water_in_front) {
		return;
	}

	String label = TTR("Play from Here");
	bool allowed = found && !water_in_front;
	if (water_in_front) {
		label = TTR("Play from Here (Underwater)");
	} else if (found) {
		const Vector3 visual_hit = world->to_global(viewport_spawn_position);
		if (terrain) {
			Vector3 terrain_hit = terrain->to_local(visual_hit);
			if (!viewport_spawn_mesh && get_detail_height(terrain, heights, Vector2(terrain_hit.x, terrain_hit.z), terrain_hit.y)) {
				viewport_spawn_position.y = world->to_local(terrain->to_global(terrain_hit)).y;
			}
			if (is_underwater(terrain, terrain_hit)) {
				allowed = false;
				label = TTR("Play from Here (Underwater)");
			}
		}
		if (allowed && viewport_spawn_mesh && !has_mesh_spawn_support(world, world_3d, visual_hit)) {
			allowed = false;
			label = TTR("Play from Here (No Collision)");
		}
	}

	const int play_item = viewport_menu->get_item_index(PLAY_FROM_CELL);
	viewport_menu->set_item_text(play_item, label);
	viewport_menu->set_item_disabled(play_item, !allowed);
	viewport_spawn_world = allowed ? world->get_instance_id() : ObjectID();
	viewport_menu->set_position(p_screen_position);
	viewport_menu->reset_size();
	viewport_menu->popup();
}

void StreamingWorldEditorPlugin::_play_from_viewport(int p_id) {
	if (p_id != PLAY_FROM_CELL) {
		return;
	}
	if (StreamingWorld *world = ObjectDB::get_instance<StreamingWorld>(viewport_spawn_world)) {
		_play_from(world, viewport_spawn_cell, &viewport_spawn_position, viewport_spawn_mesh ? "mesh" : "terrain");
	}
}

void StreamingWorldEditorPlugin::_play_from_selection(StreamingWorld *p_world) {
	const CrimsonTerrain *terrain = p_world->get_heightfield_terrain();
	if (!uses_heightfield_cell(p_world, terrain, selection.position)) {
		_play_from(p_world, selection.position);
		return;
	}
	Vector3 position;
	if (!get_cell_spawn_position(p_world, terrain, selection.position, position)) {
		EditorNode::get_singleton()->show_warning(TTR("This cell has no dry ground. Choose another cell."));
		return;
	}
	_play_from(p_world, selection.position, &position);
}

void StreamingWorldEditorPlugin::_play_from(StreamingWorld *p_world, Vector2i p_cell, const Vector3 *p_position, const char *p_surface) {
	Node *scene_root = get_tree()->get_edited_scene_root();
	if (!scene_root || scene_root->get_scene_file_path().is_empty() || (scene_root != p_world && !scene_root->is_ancestor_of(p_world))) {
		EditorNode::get_singleton()->show_warning(TTR("Save the scene before playing from here."));
		return;
	}
	if (p_world->get_streaming_source().is_empty() || !Object::cast_to<Node3D>(p_world->get_node_or_null(p_world->get_streaming_source()))) {
		EditorNode::get_singleton()->show_warning(TTR("Assign a Streaming Source before playing from here."));
		return;
	}

	Dictionary request;
	request["scene"] = scene_root->get_scene_file_path();
	request["world"] = String(scene_root->get_path_to(p_world));
	request["x"] = p_cell.x;
	request["z"] = p_cell.y;
	if (p_position) {
		Array coordinates;
		coordinates.push_back(p_position->x);
		coordinates.push_back(p_position->y);
		coordinates.push_back(p_position->z);
		request["position"] = coordinates;
		request["surface"] = p_surface;
	}

	// The run bar spawns the game synchronously, so the override only reaches this launch.
	OS *os = OS::get_singleton();
	const String environment_key = "CRIMSON_PLAY_FROM_CELL";
	const bool had_override = os->has_environment(environment_key);
	const String previous = os->get_environment(environment_key);
	os->set_environment(environment_key, JSON::stringify(request, "", true, true));
	EditorRunBar::get_singleton()->play_current_scene();
	if (had_override) {
		os->set_environment(environment_key, previous);
	} else {
		os->unset_environment(environment_key);
	}
}

#endif // TOOLS_ENABLED
