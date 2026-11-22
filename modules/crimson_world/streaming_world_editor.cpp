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

#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/io/json.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "editor/docks/editor_dock.h"
#include "editor/docks/editor_dock_manager.h"
#include "editor/editor_data.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/run/editor_run_bar.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/label.h"
#include "scene/gui/popup_menu.h"
#include "scene/main/scene_tree.h"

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
			cell_map->set_tooltip_text(TTRC("Left-drag to select cells. Right-click for cell actions. Scroll to zoom. Middle-drag to pan."));
			cell_map->connect(SceneStringName(draw), callable_mp(this, &StreamingWorldEditorPlugin::_draw_cell_map));
			cell_map->connect(SceneStringName(gui_input), callable_mp(this, &StreamingWorldEditorPlugin::_cell_map_input));
			content->add_child(cell_map);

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
			cell_menu->add_item(TTRC("Fill Test Cells"), FILL_CELLS);
			cell_menu->add_separator();
			cell_menu->add_item(TTRC("Play from Here"), PLAY_FROM_CELL);
			cell_menu->connect(SceneStringName(id_pressed), callable_mp(this, &StreamingWorldEditorPlugin::_cell_action_pressed));
			cell_map->add_child(cell_menu);

			add_dock(dock);
			EditorDockManager::get_singleton()->set_dock_enabled(dock, false);
			EditorNode::get_singleton()->get_editor_selection()->connect(SNAME("selection_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_update_world_selection));
			_update_world_selection();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			EditorNode::get_singleton()->get_editor_selection()->disconnect(SNAME("selection_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_update_world_selection));
			if (StreamingWorld *world = _get_world()) {
				world->disconnect(SNAME("world_cells_changed"), callable_mp(this, &StreamingWorldEditorPlugin::_refresh));
			}
			world_id = ObjectID();
			remove_dock(dock);
			memdelete(dock);
			dock = nullptr;
		} break;
	}
}

StreamingWorld *StreamingWorldEditorPlugin::_get_world() const {
	return world_id.is_valid() ? ObjectDB::get_instance<StreamingWorld>(world_id) : nullptr;
}

void StreamingWorldEditorPlugin::_update_world_selection() {
	EditorSelection *editor_selection = EditorNode::get_singleton()->get_editor_selection();
	const List<Node *> selected_nodes = editor_selection->get_full_selected_node_list();
	StreamingWorld *next = selected_nodes.size() == 1 ? Object::cast_to<StreamingWorld>(selected_nodes.front()->get()) : nullptr;
	const ObjectID next_id = next ? next->get_instance_id() : ObjectID();
	if (world_id == next_id) {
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
	const Vector2i count = world ? world->get_cell_count() : Vector2i();
	selection = selection.intersection(Rect2i(Vector2i(), count));
	const int64_t selected_count = int64_t(selection.size.x) * selection.size.y;
	if (world) {
		world_summary->set_text(vformat(TTR("%d x %d cells   |   %d authored"), count.x, count.y, world->get_test_cells().size() / 2));
	}
	if (selected_count == 1) {
		const String state = world->is_editor_cell_loaded(selection.position) ? TTR("Loaded") : (world->has_test_cell(selection.position) ? TTR("Authored") : TTR("Empty"));
		selection_summary->set_text(vformat(TTR("Cell (%d, %d)   |   %s"), selection.position.x, selection.position.y, state));
	} else if (selected_count > 0) {
		const Vector2i last = selection.get_end() - Vector2i(1, 1);
		selection_summary->set_text(vformat(TTR("%d selected   |   (%d, %d) to (%d, %d)"), selected_count, selection.position.x, selection.position.y, last.x, last.y));
	} else {
		selection_summary->set_text(TTR("Select cells and right-click for actions."));
	}
	cell_menu->set_item_disabled(cell_menu->get_item_index(PLAY_FROM_CELL), selected_count != 1);
	cell_map->queue_redraw();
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

	const Size2 canvas = cell_map->get_size();
	const real_t margin = 16.0 * EDSCALE;
	const real_t fitted_cell_size = MAX(real_t(0.001), MIN((canvas.x - margin) / count.x, (canvas.y - margin) / count.y));
	const Size2 extent = Vector2(count) * (fitted_cell_size * map_zoom);
	return Rect2((canvas - extent) * 0.5 + map_pan, extent);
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
	const Color background = cell_map->get_theme_color(SNAME("dark_color_2"), EditorStringName(Editor));
	cell_map->draw_rect(canvas, background);
	if (!world || !map_rect.has_area() || !canvas.intersects(map_rect)) {
		return;
	}

	const Vector2i count = world->get_cell_count();
	const real_t cell_pixels = map_rect.size.x / count.x;
	const Color foreground = cell_map->get_theme_color(SNAME("font_color"), EditorStringName(Editor));
	const Color grid_color = background.lerp(foreground, 0.24);
	const Color empty_color = background.lerp(foreground, 0.07);
	const Color authored_color = Color(0.22, 0.43, 0.68);
	const Color loaded_color = Color(0.20, 0.57, 0.42);
	const Color selection_color = cell_map->get_theme_color(SNAME("accent_color"), EditorStringName(Editor));
	const Vector2i first = _get_cell_at(canvas.position);
	const Vector2i last = _get_cell_at(canvas.get_end());

	cell_map->draw_rect(map_rect, empty_color);
	if (cell_pixels >= 3.0 * EDSCALE) {
		const real_t line_width = MAX(real_t(1), real_t(EDSCALE));
		for (int z = first.y; z <= last.y; z++) {
			for (int x = first.x; x <= last.x; x++) {
				const Vector2i cell(x, z);
				const Rect2 tile(map_rect.position + Vector2(cell) * cell_pixels, Size2(cell_pixels, cell_pixels));
				if (world->is_editor_cell_loaded(cell)) {
					cell_map->draw_rect(tile, loaded_color);
				} else if (world->has_test_cell(cell)) {
					cell_map->draw_rect(tile, authored_color);
				}
				cell_map->draw_rect(tile, grid_color, false, line_width);
			}
		}
	} else {
		const PackedInt64Array test_cells = world->get_test_cells();
		for (int i = 0; i + 1 < test_cells.size(); i += 2) {
			const Vector2i cell(test_cells[i], test_cells[i + 1]);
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
}

void StreamingWorldEditorPlugin::_select_to(const Vector2i &p_cell) {
	const Vector2i start(MIN(selection_start.x, p_cell.x), MIN(selection_start.y, p_cell.y));
	const Vector2i end(MAX(selection_start.x, p_cell.x), MAX(selection_start.y, p_cell.y));
	selection = Rect2i(start, end - start + Vector2i(1, 1));
	_refresh();
}

void StreamingWorldEditorPlugin::_cell_map_input(const Ref<InputEvent> &p_event) {
	if (!_get_world()) {
		return;
	}

	const Ref<InputEventMouseButton> button = p_event;
	if (button.is_valid()) {
		switch (button->get_button_index()) {
			case MouseButton::LEFT: {
				if (button->is_pressed()) {
					if (!_get_map_rect().has_point(button->get_position())) {
						return;
					}
					selecting = true;
					selection_start = _get_cell_at(button->get_position());
				} else if (selecting) {
					selecting = false;
				} else {
					return;
				}
				_select_to(_get_cell_at(button->get_position()));
			} break;
			case MouseButton::RIGHT: {
				if (!button->is_pressed() || !_get_map_rect().has_point(button->get_position())) {
					return;
				}
				_popup_cell_menu(button->get_position());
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
			_select_to(_get_cell_at(motion->get_position()));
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

void StreamingWorldEditorPlugin::_play_from_selection(StreamingWorld *p_world) {
	Node *scene_root = get_tree()->get_edited_scene_root();
	if (!scene_root || scene_root->get_scene_file_path().is_empty()) {
		EditorNode::get_singleton()->show_warning(TTR("Save the scene before playing from a cell."));
		return;
	}
	if (p_world->get_streaming_source().is_empty() || !Object::cast_to<Node3D>(p_world->get_node_or_null(p_world->get_streaming_source()))) {
		EditorNode::get_singleton()->show_warning(TTR("Assign a Streaming Source before playing from a cell."));
		return;
	}

	Dictionary request;
	request["scene"] = scene_root->get_scene_file_path();
	request["world"] = String(scene_root->get_path_to(p_world));
	request["x"] = selection.position.x;
	request["z"] = selection.position.y;

	// The run bar spawns the game synchronously, so the override only reaches this launch.
	OS *os = OS::get_singleton();
	const String environment_key = "CRIMSON_PLAY_FROM_CELL";
	const bool had_override = os->has_environment(environment_key);
	const String previous = os->get_environment(environment_key);
	os->set_environment(environment_key, JSON::stringify(request));
	EditorRunBar::get_singleton()->play_current_scene();
	if (had_override) {
		os->set_environment(environment_key, previous);
	} else {
		os->unset_environment(environment_key);
	}
}

#endif // TOOLS_ENABLED
