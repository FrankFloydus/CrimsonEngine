#pragma once

#include "core/variant/dictionary.h"
#include "core/variant/variant.h"

#include <array>

class ColorRect;
class Label;
class Node;
class PanelContainer;

class CrimsonValleyHud {
	PanelContainer *diagnostics_panel = nullptr;
	PanelContainer *controls_panel = nullptr;
	PanelContainer *interaction_panel = nullptr;
	Label *location_label = nullptr;
	Label *position_label = nullptr;
	Label *cell_label = nullptr;
	Label *activity_label = nullptr;
	Label *streaming_label = nullptr;
	Label *lifecycle_label = nullptr;
	Label *lod_label = nullptr;
	Label *ground_label = nullptr;
	Label *interaction_label = nullptr;
	std::array<ColorRect *, 49> map_cells = {};
	std::array<int, 49> map_states = {};
	bool was_ready = false;
	bool had_ground_misses = false;

public:
	void setup(Node *p_parent);
	void update(const Dictionary &p_diagnostics, const PackedInt32Array &p_cell_states);
	void toggle();
};
