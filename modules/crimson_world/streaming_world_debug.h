#pragma once

#include "core/math/vector2i.h"
#include "core/variant/dictionary.h"

#include <array>

class Control;
class Label;
class Node;
class PanelContainer;

class StreamingWorldDebug {
	// Keep the most recent transitions, including those recorded while the HUD is hidden.
	static constexpr int HISTORY_SIZE = 6;

	struct CellEvent {
		Vector2i cell;
		uint64_t milliseconds = 0;
		bool loaded = false;
	};

	struct EventLabels {
		Control *row = nullptr;
		Label *time = nullptr;
		Label *action = nullptr;
		Label *cell = nullptr;
	};

	PanelContainer *panel = nullptr;
	Label *position_label = nullptr;
	Label *cell_label = nullptr;
	Label *count_label = nullptr;
	Label *transition_label = nullptr;
	Label *no_events_label = nullptr;

	std::array<CellEvent, HISTORY_SIZE> events = {};
	std::array<EventLabels, HISTORY_SIZE> event_labels = {};
	uint64_t start_time = 0;
	int next_event = 0;
	int event_count = 0;
	bool events_dirty = false;

	void _refresh_events();

public:
	void setup(Node *p_parent);
	void update(const Dictionary &p_diagnostics);
	void record_cell(Vector2i p_cell, bool p_loaded);
	void toggle();
};
