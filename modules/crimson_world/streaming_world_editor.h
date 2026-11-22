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

class Button;
class EditorDock;
class Label;
class StreamingWorld;

class StreamingWorldEditorPlugin : public EditorPlugin {
	GDCLASS(StreamingWorldEditorPlugin, EditorPlugin);

	EditorDock *dock = nullptr;
	Control *cell_map = nullptr;
	Label *world_summary = nullptr;
	Label *selection_summary = nullptr;
	Button *fill_button = nullptr;
	Button *load_button = nullptr;
	Button *unload_button = nullptr;
	ObjectID world_id;

	Rect2i selection;
	Vector2i selection_start;
	Vector2 map_pan;
	real_t map_zoom = 1.0;
	bool selecting = false;
	bool panning = false;

	StreamingWorld *_get_world() const;
	void _update_world_selection();
	void _refresh();
	void _draw_cell_map();
	void _cell_map_input(const Ref<InputEvent> &p_event);
	Rect2 _get_map_rect() const;
	Vector2i _get_cell_at(const Vector2 &p_position) const;
	void _select_to(const Vector2i &p_cell);
	void _fill_selection();
	void _load_selection();
	void _unload_selection();

protected:
	void _notification(int p_what);
};

#endif // TOOLS_ENABLED
