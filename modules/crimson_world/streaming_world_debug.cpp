#include "streaming_world_debug.h"

#include "core/math/math_funcs.h"
#include "scene/gui/box_container.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/panel_container.h"
#include "scene/main/canvas_layer.h"
#include "scene/resources/style_box_flat.h"

namespace {
constexpr int MAP_SIZE = 224;
const Color TEXT(0.92, 0.94, 0.96);
const Color LEGEND_TEXT(0.76, 0.81, 0.86);
const Color PANEL_BACKGROUND(0.053, 0.069, 0.091, 0.94);
const Color PANEL_BORDER(0.30, 0.37, 0.44, 0.72);
const Color MAP_BACKGROUND(0.05, 0.065, 0.086);
const Color EMPTY_CELL(0.105, 0.13, 0.16);
const Color AUTHORED_CELL(0.22, 0.43, 0.68);
const Color LOADED_CELL(0.20, 0.57, 0.42);
const Color GRID_LINE(0.035, 0.055, 0.078, 0.80);
const Color STREAM_AREA(0.32, 0.25, 0.15);
const Color STREAM_BORDER(0.96, 0.74, 0.38);
const Color PLAYER_DOT(0.98, 0.99, 1.0);
const Color PLAYER_OUTLINE(0.05, 0.07, 0.10);

Label *add_label(Node *p_parent, const String &p_text, int p_font_size, const Color &p_color) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	label->add_theme_font_size_override("font_size", p_font_size);
	label->add_theme_color_override("font_color", p_color);
	label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	p_parent->add_child(label);
	return label;
}

void add_legend_key(GridContainer *p_parent, const String &p_text, const Color &p_swatch) {
	HBoxContainer *key = memnew(HBoxContainer);
	key->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	key->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	key->add_theme_constant_override("separation", 6);
	p_parent->add_child(key);

	ColorRect *swatch = memnew(ColorRect);
	swatch->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	swatch->set_custom_minimum_size(Size2(8, 8));
	swatch->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
	swatch->set_color(p_swatch);
	key->add_child(swatch);
	add_label(key, p_text, 12, LEGEND_TEXT);
}
} // namespace

class StreamingWorldDebug::MapSurface : public Control {
	GDCLASS(MapSurface, Control);

	StreamingWorldDebug &debug;
	void (StreamingWorldDebug::*draw)();

protected:
	void _notification(int p_what) {
		if (p_what == NOTIFICATION_DRAW) {
			(debug.*draw)();
		}
	}

public:
	MapSurface(StreamingWorldDebug &p_debug, void (StreamingWorldDebug::*p_draw)()) :
			debug(p_debug), draw(p_draw) {}
};

void StreamingWorldDebug::setup(Node *p_parent) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(panel);

	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_name("StreamingWorldHUD");
	layer->set_layer(8);
	p_parent->add_child(layer);

	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(PANEL_BACKGROUND);
	style->set_border_color(PANEL_BORDER);
	style->set_border_width_all(1);
	style->set_corner_radius_all(6);
	for (int side = SIDE_LEFT; side <= SIDE_BOTTOM; side++) {
		style->set_content_margin(Side(side), 10);
	}

	panel = memnew(PanelContainer);
	panel->set_name("StreamingWorldMinimap");
	panel->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	panel->add_theme_style_override("panel", style);
	layer->add_child(panel);
	panel->set_position(Vector2(14, 14));

	VBoxContainer *body = memnew(VBoxContainer);
	body->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	body->add_theme_constant_override("separation", 6);
	panel->add_child(body);

	position_label = add_label(body, "X 0.0 m   Z 0.0 m", 14, TEXT);
	position_label->set_name("WorldCoordinates");

	map = memnew(MapSurface(*this, &StreamingWorldDebug::_draw_map));
	map->set_name("StreamingCellMap");
	map->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	map->set_custom_minimum_size(Size2(MAP_SIZE, MAP_SIZE));
	body->add_child(map);

	marker = memnew(MapSurface(*this, &StreamingWorldDebug::_draw_player));
	marker->set_name("StreamingCellPlayer");
	marker->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	map->add_child(marker);
	marker->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);

	GridContainer *legend = memnew(GridContainer);
	legend->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	legend->set_columns(2);
	legend->add_theme_constant_override("h_separation", 12);
	legend->add_theme_constant_override("v_separation", 2);
	body->add_child(legend);
	add_legend_key(legend, "Loaded", LOADED_CELL);
	add_legend_key(legend, "Streaming range", STREAM_BORDER);
	add_legend_key(legend, "Authored", AUTHORED_CELL);
	add_legend_key(legend, "Player", PLAYER_DOT);
}

void StreamingWorldDebug::update(Vector2i p_cell_count, int p_cell_size, double p_world_x, double p_world_z, const Rect2i &p_streaming_area, const HashSet<Vector2i> &p_authored_cells, const HashMap<Vector2i, Node3D *> &p_live_cells, real_t p_playtest_speed) {
	ERR_FAIL_NULL(panel);
	if (!panel->is_visible()) {
		return;
	}

	const int64_t next_x = Math::round(p_world_x * 10.0);
	const int64_t next_z = Math::round(p_world_z * 10.0);
	if (!has_position || next_x != x_decimeters || next_z != z_decimeters || p_playtest_speed != playtest_speed) {
		x_decimeters = next_x;
		z_decimeters = next_z;
		playtest_speed = p_playtest_speed;
		String text = vformat("X %s m   Z %s m", String::num(x_decimeters / 10.0, 1), String::num(z_decimeters / 10.0, 1));
		if (!Math::is_equal_approx(playtest_speed, real_t(1.0))) {
			text += vformat("   x%s", String::num(playtest_speed, 2));
		}
		position_label->set_text(text);
	}

	const double player_x = p_world_x / p_cell_size;
	const double player_z = p_world_z / p_cell_size;
	const Vector2i view_size(MIN(p_cell_count.x, MAP_CELLS_PER_AXIS), MIN(p_cell_count.y, MAP_CELLS_PER_AXIS));
	const Vector2i max_start = p_cell_count - view_size;
	const Vector2i view_start(
			int(CLAMP(Math::floor(player_x) - view_size.x / 2, 0.0, double(max_start.x))),
			int(CLAMP(Math::floor(player_z) - view_size.y / 2, 0.0, double(max_start.y))));
	const Rect2i next_view(view_start, view_size);
	const bool view_changed = visible_cells != next_view;
	bool map_changed = view_changed || streaming_area != p_streaming_area;
	visible_cells = next_view;
	streaming_area = p_streaming_area;

	// Keep the overview readable and bound the amount of work for huge worlds.
	for (int z = 0; z < view_size.y; z++) {
		for (int x = 0; x < view_size.x; x++) {
			const Vector2i cell = view_start + Vector2i(x, z);
			CellState state = CellState::EMPTY;
			if (p_live_cells.has(cell)) {
				state = CellState::LOADED;
			} else if (p_authored_cells.has(cell)) {
				state = CellState::AUTHORED;
			}
			CellState &previous = cell_states[z * MAP_CELLS_PER_AXIS + x];
			map_changed |= previous != state;
			previous = state;
		}
	}
	if (map_changed) {
		map->queue_redraw();
	}

	const Vector2 next_player(player_x - view_start.x, player_z - view_start.y);
	if (!has_position || view_changed || player_in_map != next_player) {
		player_in_map = next_player;
		marker->queue_redraw();
	}
	has_position = true;
}

Rect2 StreamingWorldDebug::_map_rect() const {
	const Size2 control_size = map->get_size();
	const real_t tile_size = Math::floor(MIN(control_size.x / visible_cells.size.x, control_size.y / visible_cells.size.y));
	const Size2 extent = Vector2(visible_cells.size) * tile_size;
	return Rect2(((control_size - extent) * 0.5).floor(), extent);
}

void StreamingWorldDebug::_draw_map() {
	map->draw_rect(Rect2(Vector2(), map->get_size()), MAP_BACKGROUND);
	if (!visible_cells.has_area()) {
		return;
	}

	const Rect2 bounds = _map_rect();
	const real_t tile_size = bounds.size.x / visible_cells.size.x;
	map->draw_rect(bounds, EMPTY_CELL);

	const Rect2i visible_range = visible_cells.intersection(streaming_area);
	Rect2 range_rect;
	if (visible_range.has_area()) {
		const Point2 start = bounds.position + Vector2(visible_range.position - visible_cells.position) * tile_size;
		range_rect = Rect2(start, Vector2(visible_range.size) * tile_size);
		map->draw_rect(range_rect, STREAM_AREA);
	}

	for (int z = 0; z < visible_cells.size.y; z++) {
		for (int x = 0; x < visible_cells.size.x; x++) {
			const CellState state = cell_states[z * MAP_CELLS_PER_AXIS + x];
			if (state == CellState::EMPTY) {
				continue;
			}
			const Point2 start = bounds.position + Vector2(x, z) * tile_size;
			map->draw_rect(Rect2(start, Size2(tile_size, tile_size)), state == CellState::LOADED ? LOADED_CELL : AUTHORED_CELL);
		}
	}

	const Point2 end = bounds.get_end();
	for (int x = 0; x <= visible_cells.size.x; x++) {
		const real_t edge = bounds.position.x + tile_size * x;
		map->draw_line(Point2(edge, bounds.position.y), Point2(edge, end.y), GRID_LINE, 1.0);
	}
	for (int z = 0; z <= visible_cells.size.y; z++) {
		const real_t edge = bounds.position.y + tile_size * z;
		map->draw_line(Point2(bounds.position.x, edge), Point2(end.x, edge), GRID_LINE, 1.0);
	}

	if (visible_range.has_area()) {
		// Draw just the true range boundaries, leaving edges beyond the visible map open.
		const Point2 start = range_rect.position;
		const Point2 range_end = range_rect.get_end();
		if (visible_range.position.y == streaming_area.position.y) {
			map->draw_line(start, Point2(range_end.x, start.y), STREAM_BORDER, 2.0);
		}
		if (visible_range.position.x == streaming_area.position.x) {
			map->draw_line(start, Point2(start.x, range_end.y), STREAM_BORDER, 2.0);
		}
		if (visible_range.get_end().y == streaming_area.get_end().y) {
			map->draw_line(Point2(start.x, range_end.y), range_end, STREAM_BORDER, 2.0);
		}
		if (visible_range.get_end().x == streaming_area.get_end().x) {
			map->draw_line(Point2(range_end.x, start.y), range_end, STREAM_BORDER, 2.0);
		}
	}
}

void StreamingWorldDebug::_draw_player() {
	if (!has_position || !visible_cells.has_area()) {
		return;
	}

	const Rect2 bounds = _map_rect();
	const real_t tile_size = bounds.size.x / visible_cells.size.x;
	const Point2 position = bounds.position + player_in_map * tile_size;
	const Rect2 inset = bounds.grow(-5.0);
	const Point2 dot = position.clamp(inset.position, inset.get_end());
	marker->draw_circle(dot, 5.0, PLAYER_OUTLINE, true, -1.0, true);
	const bool in_bounds = bounds.has_point(position);
	marker->draw_circle(dot, 3.5, PLAYER_DOT, in_bounds, in_bounds ? -1.0 : 1.0, true);
}

void StreamingWorldDebug::set_visible(bool p_visible) {
	if (panel) {
		panel->set_visible(p_visible);
	}
}

void StreamingWorldDebug::toggle() {
	ERR_FAIL_NULL(panel);
	panel->set_visible(!panel->is_visible());
}
