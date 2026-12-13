#pragma once

#include "core/math/rect2.h"
#include "core/math/rect2i.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"

#include <array>

class Control;
class Label;
class Node;
class Node3D;
class PanelContainer;

class StreamingWorldDebug {
	class MapSurface;

	static constexpr int MAP_CELLS_PER_AXIS = 10;

	enum class CellState : uint8_t {
		EMPTY,
		AUTHORED,
		LOADED,
	};

	PanelContainer *panel = nullptr;
	Label *position_label = nullptr;
	Control *map = nullptr;
	Control *marker = nullptr;

	Rect2i visible_cells;
	Rect2i streaming_area;
	std::array<CellState, MAP_CELLS_PER_AXIS * MAP_CELLS_PER_AXIS> cell_states = {};
	Vector2 player_in_map;
	int64_t x_decimeters = 0;
	int64_t z_decimeters = 0;
	real_t playtest_speed = 1.0;
	bool has_position = false;

	Rect2 _map_rect() const;
	void _draw_map();
	void _draw_player();

public:
	void setup(Node *p_parent);
	void set_visible(bool p_visible);
	void update(Vector2i p_cell_count, int p_cell_size, double p_world_x, double p_world_z, const Rect2i &p_streaming_area, const HashSet<Vector2i> &p_authored_cells, const HashMap<Vector2i, Node3D *> &p_live_cells, real_t p_playtest_speed = 1.0);
	void toggle();
};
