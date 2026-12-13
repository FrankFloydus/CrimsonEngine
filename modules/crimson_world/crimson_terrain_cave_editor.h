#pragma once

#ifdef TOOLS_ENABLED

#include "core/object/object.h"

class Button;
class Terrain;
class EditorDock;
class EditorPlugin;
class Label;
class Node;
class Node3D;
class OptionButton;
class SpinBox;
class VBoxContainer;

class CrimsonTerrainCaveEditor : public Object {
	ObjectID terrain_id;
	ObjectID scene_id;
	ObjectID cave_id;
	ObjectID point_id;
	EditorDock *dock = nullptr;
	VBoxContainer *tool_host = nullptr;
	OptionButton *cave_picker = nullptr;
	Button *new_workshop = nullptr;
	Button *new_graph = nullptr;
	VBoxContainer *selection_fields = nullptr;
	SpinBox *point_width = nullptr;
	SpinBox *point_height = nullptr;
	Label *status = nullptr;
	bool active = false;

	Terrain *_get_terrain() const;
	Node3D *_selected_cave(Node *p_scene) const;
	void _build(VBoxContainer *p_parent);
	void _collect_caves(Node *p_node);
	void _focus_cave();
	void _open_cave(int p_index);
	void _create_cave(bool p_workshop);
	void _sync_selected_point();
	void _change_point_dimension(double p_value, const StringName &p_property);

public:
	void setup(EditorPlugin *p_plugin);
	void teardown(EditorPlugin *p_plugin);
	void set_terrain(Terrain *p_terrain);
	void set_active(bool p_active);
	void selection_changed();
};

#endif // TOOLS_ENABLED
