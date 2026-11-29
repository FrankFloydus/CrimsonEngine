#include "crimson_valley_hud.h"

#include "scene/gui/box_container.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/panel_container.h"
#include "scene/main/canvas_layer.h"
#include "scene/resources/style_box_flat.h"

namespace {
const Color TEXT(0.92, 0.94, 0.96);
const Color MUTED_TEXT(0.67, 0.73, 0.79);
const Color ACCENT_TEXT(0.56, 0.86, 0.80);
const Color WARM_TEXT(0.98, 0.79, 0.49);
const Color ERROR_TEXT(1.0, 0.56, 0.51);
const Color CELL_COLORS[] = {
	Color(0.19, 0.23, 0.27),
	Color(0.32, 0.43, 0.61),
	Color(0.38, 0.63, 0.83),
	Color(0.24, 0.57, 0.50),
	Color(0.70, 0.94, 0.81),
	Color(0.30, 0.30, 0.37),
};

Label *add_label(Node *p_parent, const String &p_text, int p_font_size, const Color &p_color) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	label->add_theme_font_size_override("font_size", p_font_size);
	label->add_theme_color_override("font_color", p_color);
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	p_parent->add_child(label);
	return label;
}

PanelContainer *add_panel(Control *p_parent, const Ref<StyleBoxFlat> &p_style) {
	PanelContainer *panel = memnew(PanelContainer);
	panel->add_theme_style_override("panel", p_style);
	panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	p_parent->add_child(panel);
	return panel;
}

VBoxContainer *add_column(Node *p_parent, int p_separation) {
	VBoxContainer *column = memnew(VBoxContainer);
	column->add_theme_constant_override("separation", p_separation);
	column->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	p_parent->add_child(column);
	return column;
}

void add_crosshair_line(Control *p_parent, const Size2 &p_size, const Color &p_color) {
	ColorRect *line = memnew(ColorRect);
	line->set_color(p_color);
	line->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	p_parent->add_child(line);
	line->set_anchors_preset(Control::PRESET_CENTER, false);
	line->set_offset(SIDE_LEFT, -p_size.x / 2);
	line->set_offset(SIDE_RIGHT, p_size.x / 2);
	line->set_offset(SIDE_TOP, -p_size.y / 2);
	line->set_offset(SIDE_BOTTOM, p_size.y / 2);
}
} // namespace

void CrimsonValleyHud::setup(Node *p_parent) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(diagnostics_panel);

	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_layer(8);
	p_parent->add_child(layer);

	Control *overlay = memnew(Control);
	overlay->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	layer->add_child(overlay);
	overlay->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);

	const Color crosshair_shadow(0.04, 0.07, 0.10, 0.72);
	const Color crosshair_light(0.95, 0.98, 1.0, 0.90);
	add_crosshair_line(overlay, Size2(14, 3), crosshair_shadow);
	add_crosshair_line(overlay, Size2(3, 14), crosshair_shadow);
	add_crosshair_line(overlay, Size2(12, 1), crosshair_light);
	add_crosshair_line(overlay, Size2(1, 12), crosshair_light);

	Ref<StyleBoxFlat> panel_style;
	panel_style.instantiate();
	panel_style->set_bg_color(Color(0.051, 0.068, 0.089, 0.94));
	panel_style->set_border_color(Color(0.36, 0.45, 0.54, 0.58));
	panel_style->set_border_width_all(1);
	panel_style->set_corner_radius_all(8);
	panel_style->set_content_margin(SIDE_LEFT, 13);
	panel_style->set_content_margin(SIDE_RIGHT, 13);
	panel_style->set_content_margin(SIDE_TOP, 10);
	panel_style->set_content_margin(SIDE_BOTTOM, 10);

	diagnostics_panel = add_panel(overlay, panel_style);
	diagnostics_panel->set_position(Vector2(18, 18));
	diagnostics_panel->set_custom_minimum_size(Size2(350, 0));

	VBoxContainer *body = add_column(diagnostics_panel, 4);
	HBoxContainer *header = memnew(HBoxContainer);
	header->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	body->add_child(header);
	add_label(header, "WORLD STREAMING", 15, TEXT);
	location_label = add_label(header, "NEAR ORIGIN", 13, ACCENT_TEXT);
	location_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	location_label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);

	position_label = add_label(body, "", 17, TEXT);
	cell_label = add_label(body, "", 13, MUTED_TEXT);
	activity_label = add_label(body, "Preparing the valley", 13, WARM_TEXT);

	HBoxContainer *telemetry = memnew(HBoxContainer);
	telemetry->add_theme_constant_override("separation", 15);
	telemetry->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	body->add_child(telemetry);
	GridContainer *map = memnew(GridContainer);
	map->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	map->set_columns(7);
	map->add_theme_constant_override("h_separation", 2);
	map->add_theme_constant_override("v_separation", 2);
	map->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
	telemetry->add_child(map);

	for (ColorRect *&cell : map_cells) {
		cell = memnew(ColorRect);
		cell->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
		cell->set_custom_minimum_size(Size2(11, 11));
		cell->set_color(CELL_COLORS[0]);
		map->add_child(cell);
	}

	VBoxContainer *stats = add_column(telemetry, 3);
	streaming_label = add_label(stats, "", 13, TEXT);
	lifecycle_label = add_label(stats, "", 13, MUTED_TEXT);
	lod_label = add_label(stats, "", 13, ACCENT_TEXT);
	ground_label = add_label(stats, "", 13, TEXT);
	add_label(body, "Green live   Blue prefetch   Bright green player", 12, MUTED_TEXT);

	controls_panel = add_panel(overlay, panel_style);
	controls_panel->set_anchors_preset(Control::PRESET_BOTTOM_LEFT, false);
	controls_panel->set_offset(SIDE_LEFT, 18);
	controls_panel->set_offset(SIDE_RIGHT, 18);
	controls_panel->set_offset(SIDE_TOP, -18);
	controls_panel->set_offset(SIDE_BOTTOM, -18);
	controls_panel->set_v_grow_direction(Control::GROW_DIRECTION_BEGIN);
	VBoxContainer *controls = add_column(controls_panel, 1);
	add_label(controls, "WASD move   Mouse look   Space jump   E interact", 13, TEXT);
	add_label(controls, "1 near   2 50 km   T test walk   F3 HUD", 13, TEXT);
	add_label(controls, "Esc releases mouse   Click to recapture", 12, MUTED_TEXT);

	interaction_panel = add_panel(overlay, panel_style);
	interaction_panel->set_anchors_preset(Control::PRESET_CENTER, false);
	interaction_panel->set_offset(SIDE_TOP, 26);
	interaction_panel->set_offset(SIDE_BOTTOM, 26);
	interaction_panel->set_v_grow_direction(Control::GROW_DIRECTION_END);
	interaction_panel->set_h_grow_direction(Control::GROW_DIRECTION_BOTH);
	interaction_label = add_label(interaction_panel, "", 15, TEXT);
	interaction_panel->hide();
}

void CrimsonValleyHud::update(const Dictionary &p_diagnostics, const PackedInt32Array &p_cell_states) {
	ERR_FAIL_NULL(diagnostics_panel);

	const String interaction = p_diagnostics.get("interaction_hint", String());
	interaction_label->set_text(interaction);
	interaction_panel->set_visible(!interaction.is_empty());
	if (!diagnostics_panel->is_visible()) {
		return;
	}

	const bool ready = p_diagnostics.get("ready", false);
	const bool grounded = p_diagnostics.get("grounded", false);
	const bool test_walk = p_diagnostics.get("test_walk", false);
	const bool ruin_detail = p_diagnostics.get("ruin_detail", false);
	const int64_t ground_misses = p_diagnostics.get("ground_misses", 0);
	const String location = p_diagnostics.get("location", "near");
	const double world_x = p_diagnostics.get("world_x", 0.0);
	const double world_z = p_diagnostics.get("world_z", 0.0);
	location_label->set_text(location == "far" ? "50 KM TEST" : "NEAR ORIGIN");
	position_label->set_text(vformat("X %s m    Z %s m", String::num(world_x, 1), String::num(world_z, 1)));
	cell_label->set_text(vformat("Cell (%d, %d)   Origin (%d, %d)   Shifts %d",
			p_diagnostics.get("cell_x", 0), p_diagnostics.get("cell_z", 0),
			p_diagnostics.get("origin_x", 0), p_diagnostics.get("origin_z", 0),
			p_diagnostics.get("origin_shifts", 0)));
	activity_label->set_text(!ready ? "Preparing ground collision" : (test_walk ? "Test walk active" : "Ready to explore"));
	if (ready != was_ready) {
		activity_label->add_theme_color_override("font_color", ready ? ACCENT_TEXT : WARM_TEXT);
		was_ready = ready;
	}
	streaming_label->set_text(vformat("%d live   %d ready   %d pending",
			p_diagnostics.get("live_cells", 0), p_diagnostics.get("ready_cells", 0),
			p_diagnostics.get("pending_cells", 0)));
	lifecycle_label->set_text(vformat("Loaded %d   Unloaded %d",
			p_diagnostics.get("cell_loads", 0), p_diagnostics.get("cell_unloads", 0)));
	lod_label->set_text(vformat("Ruin %s   Switches %d", ruin_detail ? "detail" : "proxy",
			p_diagnostics.get("lod_switches", 0)));
	ground_label->set_text(vformat("%s   Ground misses %d",
			grounded ? "Grounded" : "Airborne", ground_misses));
	const bool has_ground_misses = ground_misses > 0;
	if (has_ground_misses != had_ground_misses) {
		ground_label->add_theme_color_override("font_color", has_ground_misses ? ERROR_TEXT : TEXT);
		had_ground_misses = has_ground_misses;
	}

	for (int i = 0; i < int(map_cells.size()); i++) {
		const int state = i < p_cell_states.size() ? p_cell_states[i] : 0;
		if (state == map_states[i]) {
			continue;
		}
		map_states[i] = state;
		map_cells[i]->set_color(state >= 0 && state < 6 ? CELL_COLORS[state] : CELL_COLORS[0]);
	}
}

void CrimsonValleyHud::toggle() {
	ERR_FAIL_NULL(diagnostics_panel);
	const bool show = !diagnostics_panel->is_visible();
	diagnostics_panel->set_visible(show);
	controls_panel->set_visible(show);
}
