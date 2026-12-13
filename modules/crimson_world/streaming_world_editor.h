/**************************************************************************/
/*  streaming_world_editor.h                                            */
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

#ifdef TOOLS_ENABLED

#include "core/math/rect2.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/resources/image_texture.h"

class EditorDock;
class Label;
class PopupMenu;
class StreamingWorld;
class Timer;

class StreamingWorldEditorPlugin : public EditorPlugin {
	GDCLASS(StreamingWorldEditorPlugin, EditorPlugin);

	enum CellAction {
		LOAD_CELLS,
		UNLOAD_CELLS,
		EXTEND_TERRAIN,
		FILL_CELLS,
		PLAY_FROM_CELL,
	};

	EditorDock *dock = nullptr;
	Control *cell_map = nullptr;
	Label *world_summary = nullptr;
	Label *selection_summary = nullptr;
	PopupMenu *cell_menu = nullptr;
	PopupMenu *viewport_menu = nullptr;
	ObjectID viewport_click_camera;
	ObjectID viewport_click_scene;
	Vector3 viewport_ray_start;
	Vector3 viewport_ray_end;
	Point2i viewport_popup_position;
	real_t viewport_click_motion = 0.0;
	ObjectID viewport_spawn_world;
	Vector2i viewport_spawn_cell;
	Vector3 viewport_spawn_position;
	bool viewport_spawn_mesh = false;
	ObjectID world_id;
	ObjectID relief_terrain_id;
	Ref<ImageTexture> terrain_relief;
	Vector2i relief_cell_count;
	Timer *relief_update_timer = nullptr;

	Rect2i selection;
	Vector2i selection_start;
	Vector2 map_pan;
	real_t map_zoom = 1.0;
	bool selecting = false;
	bool selection_dragged = false;
	bool panning = false;

	StreamingWorld *_get_world() const;
	void _update_world_selection();
	void _refresh();
	void _sync_relief_terrain();
	void _queue_relief_update();
	void _update_relief_texture();
	void _draw_cell_map();
	void _draw_cell_axes(const Rect2 &p_canvas, const Rect2 &p_map_rect, Vector2i p_count, const Color &p_background, const Color &p_foreground);
	void _cell_map_input(const Ref<InputEvent> &p_event);
	Rect2 _get_map_area() const;
	Rect2 _get_map_rect() const;
	Vector2i _get_cell_at(const Vector2 &p_position) const;
	void _select_to(const Vector2i &p_cell);
	void _focus_selection(StreamingWorld *p_world) const;
	void _popup_cell_menu(const Vector2 &p_position);
	void _cell_action_pressed(int p_id);
	void _extend_selection(StreamingWorld *p_world);
	void _fill_selection(StreamingWorld *p_world);
	void _play_from_selection(StreamingWorld *p_world);
	void _popup_viewport_menu(ObjectID p_scene, const Vector3 &p_ray_start, const Vector3 &p_ray_end, const Point2i &p_screen_position);
	void _play_from_viewport(int p_id);
	void _play_from(StreamingWorld *p_world, Vector2i p_cell, const Vector3 *p_position = nullptr, const char *p_surface = "terrain");

protected:
	void _notification(int p_what);

public:
	AfterGUIInput forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) override;
};

#endif // TOOLS_ENABLED
