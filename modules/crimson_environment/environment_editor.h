/**************************************************************************/
/*  environment_editor.h                                                  */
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

#include "editor/plugins/editor_plugin.h"

class Button;
class EditorDock;
class EnvironmentController;
class HSlider;
class Label;
class OptionButton;
class SpinBox;

class EnvironmentEditorPlugin : public EditorPlugin {
	GDCLASS(EnvironmentEditorPlugin, EditorPlugin);

	EditorDock *dock = nullptr;
	HSlider *time_slider = nullptr;
	Label *time_label = nullptr;
	Button *clock_button = nullptr;
	OptionButton *weather_from = nullptr;
	OptionButton *weather_to = nullptr;
	Button *edit_from = nullptr;
	Button *edit_to = nullptr;
	SpinBox *duration = nullptr;
	HSlider *blend_slider = nullptr;
	Label *blend_label = nullptr;
	Button *transition_button = nullptr;
	Label *weather_status = nullptr;
	ObjectID controller_id;

	void _create_dock();
	EnvironmentController *_get_controller() const;
	void _update_selection();
	void _set_controller(EnvironmentController *p_controller);
	void _refresh_weather_choices();
	void _refresh_preview();
	void _set_preview_time(double p_minutes);
	void _toggle_preview_clock();
	void _select_weather_from(int p_item);
	void _select_weather_to(int p_item);
	void _edit_weather_preset(bool p_target);
	void _toggle_transition();
	void _scrub_transition(double p_percent);
	void _reset_preview();

protected:
	void _notification(int p_what);
};

#endif // TOOLS_ENABLED
