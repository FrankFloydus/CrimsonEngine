/**************************************************************************/
/*  environment_editor.cpp                                                */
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

#include "environment_editor.h"

#ifdef TOOLS_ENABLED

#include "environment_controller.h"
#include "weather_preset.h"

#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "editor/docks/editor_dock.h"
#include "editor/docks/editor_dock_manager.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/separator.h"
#include "scene/gui/slider.h"
#include "scene/gui/spin_box.h"

namespace {
constexpr int MINUTES_PER_HOUR = 60;
constexpr int MINUTES_PER_DAY = 24 * MINUTES_PER_HOUR;

Label *add_label(Container *p_parent, const String &p_text) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	p_parent->add_child(label);
	return label;
}

Button *add_button(Container *p_parent, const StringName &p_name, const String &p_title, const Callable &p_action) {
	Button *button = memnew(Button);
	button->set_name(p_name);
	button->set_text(p_title);
	button->connect(SceneStringName(pressed), p_action);
	p_parent->add_child(button);
	return button;
}

void populate_weather_choices(OptionButton *p_options, const TypedArray<WeatherPreset> &p_presets) {
	p_options->clear();
	for (int i = 0; i < p_presets.size(); ++i) {
		const Ref<WeatherPreset> preset = p_presets[i];
		if (preset.is_null()) {
			continue;
		}
		String name = preset->get_name();
		if (name.is_empty()) {
			name = preset->get_path().get_file().get_basename();
		}
		if (name.is_empty()) {
			name = vformat(TTR("Weather %d"), i + 1);
		}
		p_options->add_item(name, i);
	}
}
} // namespace

void EnvironmentEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			_create_dock();
			add_dock(dock);
			EditorDockManager::get_singleton()->set_dock_enabled(dock, false);
			const Callable selection_update = callable_mp(this, &EnvironmentEditorPlugin::_update_selection);
			EditorNode::get_singleton()->get_editor_selection()->connect(SNAME("selection_changed"), selection_update);
			get_editor_interface()->get_inspector()->connect(SNAME("edited_object_changed"), selection_update, CONNECT_DEFERRED);
			connect(SNAME("scene_changed"), selection_update.unbind(1), CONNECT_DEFERRED);
			_update_selection();
		} break;
		case NOTIFICATION_PROCESS: {
			_refresh_preview();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			const Callable selection_update = callable_mp(this, &EnvironmentEditorPlugin::_update_selection);
			EditorNode::get_singleton()->get_editor_selection()->disconnect(SNAME("selection_changed"), selection_update);
			get_editor_interface()->get_inspector()->disconnect(SNAME("edited_object_changed"), selection_update);
			disconnect(SNAME("scene_changed"), selection_update.unbind(1));
			_set_controller(nullptr);
			remove_dock(dock);
			memdelete(dock);
			dock = nullptr;
		} break;
	}
}

void EnvironmentEditorPlugin::_create_dock() {
	dock = memnew(EditorDock);
	dock->set_name("EnvironmentDock");
	dock->set_title(TTRC("Environment"));
	dock->set_layout_key("CrimsonEnvironment");
	dock->set_icon_name(SNAME("WorldEnvironment"));
	dock->set_default_slot(EditorDock::DOCK_SLOT_LEFT_BR);
	dock->set_transient(true);

	ScrollContainer *scroll = memnew(ScrollContainer);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	scroll->set_follow_focus(true);
	dock->add_child(scroll);

	VBoxContainer *content = memnew(VBoxContainer);
	content->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	content->add_theme_constant_override(SNAME("separation"), 6 * EDSCALE);
	scroll->add_child(content);

	HBoxContainer *time_heading = memnew(HBoxContainer);
	content->add_child(time_heading);
	add_label(time_heading, TTRC("Time of Day"))->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	time_label = add_label(time_heading, String());
	time_label->set_name("EnvironmentPreviewTime");

	time_slider = memnew(HSlider);
	time_slider->set_name("EnvironmentPreviewHour");
	time_slider->set_max(MINUTES_PER_DAY - 1);
	time_slider->set_step(1);
	time_slider->set_tooltip_text(TTRC("Scrub the preview clock by minute."));
	time_slider->connect(SNAME("value_changed"), callable_mp(this, &EnvironmentEditorPlugin::_set_preview_time));
	content->add_child(time_slider);
	clock_button = add_button(content, SNAME("EnvironmentPreviewClock"), TTRC("Play Clock"), callable_mp(this, &EnvironmentEditorPlugin::_toggle_preview_clock));

	content->add_child(memnew(HSeparator));
	add_label(content, TTRC("Weather Transition"));

	GridContainer *weather = memnew(GridContainer);
	weather->set_columns(3);
	content->add_child(weather);
	add_label(weather, TTRC("From"));
	weather_from = memnew(OptionButton);
	weather_from->set_name("EnvironmentPreviewFrom");
	weather_from->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	weather_from->set_fit_to_longest_item(false);
	weather_from->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	weather_from->connect(SNAME("item_selected"), callable_mp(this, &EnvironmentEditorPlugin::_select_weather_from));
	weather->add_child(weather_from);
	edit_from = add_button(weather, SNAME("EnvironmentEditFromPreset"), TTRC("Edit"), callable_mp(this, &EnvironmentEditorPlugin::_edit_weather_preset).bind(false));
	edit_from->set_tooltip_text(TTRC("Edit the starting weather preset in the Inspector."));

	add_label(weather, TTRC("To"));
	weather_to = memnew(OptionButton);
	weather_to->set_name("EnvironmentPreviewTo");
	weather_to->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	weather_to->set_fit_to_longest_item(false);
	weather_to->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	weather_to->connect(SNAME("item_selected"), callable_mp(this, &EnvironmentEditorPlugin::_select_weather_to));
	weather->add_child(weather_to);
	edit_to = add_button(weather, SNAME("EnvironmentEditToPreset"), TTRC("Edit"), callable_mp(this, &EnvironmentEditorPlugin::_edit_weather_preset).bind(true));
	edit_to->set_tooltip_text(TTRC("Edit the target weather preset in the Inspector."));

	HBoxContainer *duration_row = memnew(HBoxContainer);
	content->add_child(duration_row);
	add_label(duration_row, TTRC("Duration (s)"))->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	duration = memnew(SpinBox);
	duration->set_name("EnvironmentTransitionDuration");
	duration->set_min(0.1);
	duration->set_max(120);
	duration->set_step(0.1);
	duration->set_value(5);
	duration_row->add_child(duration);

	HBoxContainer *blend_heading = memnew(HBoxContainer);
	content->add_child(blend_heading);
	add_label(blend_heading, TTRC("Blend"))->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	blend_label = add_label(blend_heading, String());
	blend_label->set_name("EnvironmentTransitionPercent");

	blend_slider = memnew(HSlider);
	blend_slider->set_name("EnvironmentTransitionBlend");
	blend_slider->set_max(100);
	blend_slider->set_step(0.1);
	blend_slider->set_tooltip_text(TTRC("Scrub the transition from the starting weather to the target weather."));
	blend_slider->connect(SNAME("value_changed"), callable_mp(this, &EnvironmentEditorPlugin::_scrub_transition));
	content->add_child(blend_slider);
	transition_button = add_button(content, SNAME("EnvironmentPlayTransition"), TTRC("Play Transition"), callable_mp(this, &EnvironmentEditorPlugin::_toggle_transition));

	content->add_child(memnew(HSeparator));
	add_button(content, SNAME("EnvironmentResetPreview"), TTRC("Reset Preview"), callable_mp(this, &EnvironmentEditorPlugin::_reset_preview))
			->set_tooltip_text(TTRC("Restore the scene's starting hour and weather."));
	weather_status = add_label(content, TTRC("Assign weather presets in the Inspector."));
	weather_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
}

EnvironmentController *EnvironmentEditorPlugin::_get_controller() const {
	return controller_id.is_valid() ? ObjectDB::get_instance<EnvironmentController>(controller_id) : nullptr;
}

void EnvironmentEditorPlugin::_update_selection() {
	if (!dock || !is_inside_tree()) {
		return;
	}
	EditorInterface *editor = get_editor_interface();
	const Node *root = editor->get_edited_scene_root();
	const List<Node *> nodes = EditorNode::get_singleton()->get_editor_selection()->get_full_selected_node_list();
	EnvironmentController *next = nodes.size() == 1 ? Object::cast_to<EnvironmentController>(nodes.front()->get()) : nullptr;
	if (nodes.is_empty()) {
		EnvironmentController *previous = _get_controller();
		WeatherPreset *inspected = Object::cast_to<WeatherPreset>(editor->get_inspector()->get_edited_object());
		if (previous && inspected && previous->get_weather_presets().has(Ref<WeatherPreset>(inspected))) {
			// Keep the preview visible while the designer edits one of its weather presets.
			next = previous;
		}
	}
	if (!root || (next && next != root && !root->is_ancestor_of(next))) {
		next = nullptr;
	}
	_set_controller(next);
}

void EnvironmentEditorPlugin::_set_controller(EnvironmentController *p_controller) {
	const ObjectID next = p_controller ? p_controller->get_instance_id() : ObjectID();
	if (controller_id == next) {
		return;
	}
	const Callable refresh = callable_mp(this, &EnvironmentEditorPlugin::_refresh_weather_choices);
	if (EnvironmentController *previous = _get_controller()) {
		previous->disconnect(SNAME("preview_settings_changed"), refresh);
		if (previous->is_inside_tree()) {
			previous->clear_preview();
		}
	}
	controller_id = next;
	set_process(false);
	EditorDockManager::get_singleton()->set_dock_enabled(dock, p_controller != nullptr);
	if (p_controller) {
		p_controller->begin_preview();
		p_controller->connect(SNAME("preview_settings_changed"), refresh);
		_refresh_weather_choices();
		dock->make_visible();
	}
}

void EnvironmentEditorPlugin::_refresh_weather_choices() {
	EnvironmentController *controller = _get_controller();
	if (!controller) {
		return;
	}
	const TypedArray<WeatherPreset> presets = controller->get_weather_presets();
	populate_weather_choices(weather_from, presets);
	populate_weather_choices(weather_to, presets);

	const int count = weather_from->get_item_count();
	const int first = count > 0 ? MAX(weather_from->get_item_index(controller->get_initial_weather()), 0) : -1;
	const int target = count > 1 ? (first == 0 ? 1 : 0) : first;
	weather_from->select(first);
	weather_to->select(target);
	if (first >= 0) {
		controller->scrub_preview_weather_transition(weather_from->get_selected_id(), weather_to->get_selected_id(), 0.0);
	}
	_refresh_preview();
}

void EnvironmentEditorPlugin::_refresh_preview() {
	EnvironmentController *controller = _get_controller();
	if (!controller || !controller->is_inside_tree()) {
		set_process(false);
		return;
	}
	const bool clock_running = controller->get_preview_clock_running();
	const bool transition_running = controller->is_weather_transition_playing();
	const int minute = CLAMP(int(Math::floor(controller->get_current_hour() * MINUTES_PER_HOUR + 0.00001)), 0, MINUTES_PER_DAY - 1);
	const int from = weather_from->get_selected_id();
	const int to = weather_to->get_selected_id();
	const bool can_blend = from >= 0 && to >= 0 && from != to;
	const double percent = can_blend ? controller->get_weather_transition_progress() * 100 : 0.0;

	time_slider->set_value_no_signal(minute);
	time_label->set_text(vformat("%02d:%02d", minute / MINUTES_PER_HOUR, minute % MINUTES_PER_HOUR));
	clock_button->set_text(clock_running ? TTR("Pause Clock") : TTR("Play Clock"));
	weather_from->set_disabled(from < 0);
	weather_to->set_disabled(to < 0);
	edit_from->set_disabled(from < 0);
	edit_to->set_disabled(to < 0);
	weather_status->set_visible(from < 0);
	const bool duration_editable = can_blend && !transition_running;
	if (duration->is_editable() != duration_editable) {
		duration->set_editable(duration_editable);
	}
	blend_slider->set_editable(can_blend);
	blend_slider->set_value_no_signal(percent);
	blend_label->set_text(vformat("%d%%", int(Math::round(percent))));
	transition_button->set_disabled(!can_blend);
	transition_button->set_text(transition_running ? TTR("Pause Transition") : (percent > 0 ? TTR("Restart Transition") : TTR("Play Transition")));
	set_process(clock_running || transition_running);
}

void EnvironmentEditorPlugin::_set_preview_time(double p_minutes) {
	if (EnvironmentController *controller = _get_controller()) {
		controller->set_preview_hour(p_minutes / MINUTES_PER_HOUR);
		_refresh_preview();
	}
}

void EnvironmentEditorPlugin::_toggle_preview_clock() {
	if (EnvironmentController *controller = _get_controller()) {
		controller->set_preview_clock_running(!controller->get_preview_clock_running());
		_refresh_preview();
	}
}

void EnvironmentEditorPlugin::_select_weather_from(int p_item) {
	if (EnvironmentController *controller = _get_controller()) {
		controller->scrub_preview_weather_transition(weather_from->get_item_id(p_item), weather_to->get_selected_id(), 0.0);
		_refresh_preview();
	}
}

void EnvironmentEditorPlugin::_select_weather_to(int p_item) {
	if (EnvironmentController *controller = _get_controller()) {
		const int from = weather_from->get_selected_id();
		const int to = weather_to->get_item_id(p_item);
		controller->scrub_preview_weather_transition(from, to, from == to ? 0.0 : controller->get_weather_transition_progress());
		_refresh_preview();
	}
}

void EnvironmentEditorPlugin::_edit_weather_preset(bool p_target) {
	if (EnvironmentController *controller = _get_controller()) {
		const int index = (p_target ? weather_to : weather_from)->get_selected_id();
		const TypedArray<WeatherPreset> presets = controller->get_weather_presets();
		if (index >= 0 && index < presets.size()) {
			const Ref<WeatherPreset> preset = presets[index];
			if (preset.is_valid()) {
				get_editor_interface()->inspect_object(preset.ptr(), String(), true);
			}
		}
	}
}

void EnvironmentEditorPlugin::_toggle_transition() {
	if (EnvironmentController *controller = _get_controller()) {
		const int from = weather_from->get_selected_id();
		const int to = weather_to->get_selected_id();
		if (from < 0 || to < 0 || from == to) {
			return;
		}
		if (controller->is_weather_transition_playing()) {
			controller->scrub_preview_weather_transition(from, to, controller->get_weather_transition_progress());
		} else {
			controller->play_preview_weather_transition(from, to, duration->get_value());
		}
		_refresh_preview();
	}
}

void EnvironmentEditorPlugin::_scrub_transition(double p_percent) {
	if (EnvironmentController *controller = _get_controller()) {
		const int from = weather_from->get_selected_id();
		const int to = weather_to->get_selected_id();
		if (from >= 0 && to >= 0 && from != to) {
			controller->scrub_preview_weather_transition(from, to, p_percent / 100);
		}
		_refresh_preview();
	}
}

void EnvironmentEditorPlugin::_reset_preview() {
	if (EnvironmentController *controller = _get_controller()) {
		controller->clear_preview();
		controller->begin_preview();
		_refresh_weather_choices();
	}
}

#endif // TOOLS_ENABLED
