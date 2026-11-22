#include "streaming_world_debug.h"

#include "core/os/time.h"
#include "scene/gui/box_container.h"
#include "scene/gui/label.h"
#include "scene/gui/panel_container.h"
#include "scene/main/canvas_layer.h"
#include "scene/resources/style_box_flat.h"

namespace {
const Color TEXT(0.92, 0.94, 0.96);
const Color SECONDARY_TEXT(0.70, 0.76, 0.82);
const Color LOAD_TEXT(0.57, 0.86, 0.76);
const Color UNLOAD_TEXT(0.94, 0.73, 0.50);
const Color PANEL_BACKGROUND(0.053, 0.069, 0.091, 0.94);
const Color PANEL_BORDER(0.30, 0.37, 0.44, 0.72);

Label *add_label(Node *p_parent, const String &p_text, int p_font_size, const Color &p_color) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	label->add_theme_font_size_override("font_size", p_font_size);
	label->add_theme_color_override("font_color", p_color);
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	p_parent->add_child(label);
	return label;
}

String format_cell(const Vector2i &p_cell) {
	return vformat("(%d, %d)", p_cell.x, p_cell.y);
}
} // namespace

void StreamingWorldDebug::setup(Node *p_parent) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(panel);
	start_time = Time::get_singleton()->get_ticks_msec();

	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_layer(8);
	p_parent->add_child(layer);

	Control *overlay = memnew(Control);
	overlay->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	layer->add_child(overlay);
	overlay->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);

	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(PANEL_BACKGROUND);
	style->set_border_color(PANEL_BORDER);
	style->set_border_width_all(1);
	style->set_corner_radius_all(6);
	style->set_content_margin(SIDE_LEFT, 12);
	style->set_content_margin(SIDE_RIGHT, 12);
	style->set_content_margin(SIDE_TOP, 10);
	style->set_content_margin(SIDE_BOTTOM, 10);

	panel = memnew(PanelContainer);
	panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	panel->add_theme_style_override("panel", style);
	panel->set_custom_minimum_size(Size2(320, 0));
	overlay->add_child(panel);
	panel->set_position(Vector2(16, 16));

	VBoxContainer *body = memnew(VBoxContainer);
	body->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	body->add_theme_constant_override("separation", 3);
	panel->add_child(body);

	HBoxContainer *header = memnew(HBoxContainer);
	header->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	body->add_child(header);
	add_label(header, "World streaming", 15, TEXT)->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	add_label(header, "F3 hide", 12, SECONDARY_TEXT);

	position_label = add_label(body, "X 0.0 m   Z 0.0 m", 15, TEXT);
	cell_label = add_label(body, "Cell (0, 0)   Origin (0, 0)   Shifts 0", 13, SECONDARY_TEXT);
	count_label = add_label(body, "0 attached   0 in range   0 authored", 13, SECONDARY_TEXT);
	transition_label = add_label(body, "0 loads   0 unloads", 13, SECONDARY_TEXT);

	VBoxContainer *history = memnew(VBoxContainer);
	history->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	history->add_theme_constant_override("separation", 1);
	body->add_child(history);
	add_label(history, "Recent cell events", 13, TEXT);
	no_events_label = add_label(history, "Waiting for the first cell transition", 12, SECONDARY_TEXT);

	for (EventLabels &labels : event_labels) {
		HBoxContainer *row = memnew(HBoxContainer);
		labels.row = row;
		row->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
		row->add_theme_constant_override("separation", 7);
		history->add_child(row);

		labels.time = add_label(row, "", 12, SECONDARY_TEXT);
		labels.time->set_custom_minimum_size(Size2(50, 0));
		labels.action = add_label(row, "", 12, LOAD_TEXT);
		labels.action->set_custom_minimum_size(Size2(57, 0));
		labels.cell = add_label(row, "", 12, TEXT);
		row->hide();
	}

	add_label(body, "WASD move   Mouse look   Space jump", 12, SECONDARY_TEXT);
	add_label(body, "C toggle crouch   Hold Ctrl to slow walk", 12, SECONDARY_TEXT);
	add_label(body, "Esc release mouse   Click to capture", 12, SECONDARY_TEXT);
}

void StreamingWorldDebug::update(const Dictionary &p_diagnostics) {
	ERR_FAIL_NULL(panel);
	if (!panel->is_visible()) {
		return;
	}

	const double world_x = p_diagnostics.get("world_x", 0.0);
	const double world_z = p_diagnostics.get("world_z", 0.0);
	const Vector2i cell = p_diagnostics.get("cell", Vector2i());
	const Vector2i origin_cell = p_diagnostics.get("origin_cell", Vector2i());

	position_label->set_text(vformat("X %s m   Z %s m", String::num(world_x, 1), String::num(world_z, 1)));
	cell_label->set_text(vformat("Cell %s   Origin %s   Shifts %d", format_cell(cell), format_cell(origin_cell),
			p_diagnostics.get("origin_shifts", 0)));
	count_label->set_text(vformat("%d attached   %d in range   %d authored", p_diagnostics.get("active_cells", 0),
			p_diagnostics.get("desired_cells", 0), p_diagnostics.get("authored_cells", 0)));
	transition_label->set_text(vformat("%d loads   %d unloads", p_diagnostics.get("loads", 0), p_diagnostics.get("unloads", 0)));
	_refresh_events();
}

void StreamingWorldDebug::record_cell(Vector2i p_cell, bool p_loaded) {
	ERR_FAIL_NULL(panel);
	events[next_event] = { p_cell, Time::get_singleton()->get_ticks_msec() - start_time, p_loaded };
	next_event = (next_event + 1) % HISTORY_SIZE;
	event_count = MIN(event_count + 1, HISTORY_SIZE);
	events_dirty = true;
}

void StreamingWorldDebug::_refresh_events() {
	if (!events_dirty) {
		return;
	}

	no_events_label->set_visible(event_count == 0);
	for (int index = 0; index < event_count; index++) {
		const CellEvent &event = events[(next_event + HISTORY_SIZE - 1 - index) % HISTORY_SIZE];
		const EventLabels &labels = event_labels[index];
		labels.time->set_text(vformat("%s s", String::num(event.milliseconds / 1000.0, 1)));
		labels.action->set_text(event.loaded ? "Load" : "Unload");
		labels.action->add_theme_color_override("font_color", event.loaded ? LOAD_TEXT : UNLOAD_TEXT);
		labels.cell->set_text(format_cell(event.cell));
		labels.row->show();
	}
	events_dirty = false;
}

void StreamingWorldDebug::toggle() {
	ERR_FAIL_NULL(panel);
	panel->set_visible(!panel->is_visible());
	if (panel->is_visible()) {
		_refresh_events();
	}
}
