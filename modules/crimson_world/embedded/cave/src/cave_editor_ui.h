#pragma once

#include <array>
#include <vector>

#include <godot_cpp/classes/editor_inspector_plugin.hpp>
#include <godot_cpp/classes/editor_property.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace godot {
class Button;
class Control;
class EditorPlugin;
class HBoxContainer;
class HSlider;
class Label;
class MarginContainer;
class Node;
class SpinBox;

Control *cave_workspace_tools(const EditorPlugin *p_plugin);
Node *cave_workspace_selected_cave(const Control *p_host);

struct CaveVolumeStyle {
	bool enabled = true;
	float fill_opacity = 0.02f;
	float outline_opacity = 0.65f;
	float hidden_outline_opacity = 0.24f;
	Color add_color = Color(0.39f, 0.67f, 0.57f);
	Color carve_color = Color(0.49f, 0.65f, 0.80f);

	static CaveVolumeStyle read();
};

class CaveEditorUI : public godot::VBoxContainer {
	GDCLASS(CaveEditorUI, godot::VBoxContainer)

public:
	enum Tool { SELECT, DRAW, INSERT, CARVE, ADD_ROCK, PILLAR, BOULDER, DOORWAY, CLEARANCE };
	enum Action { ROCK_SHELF, EDIT_SECTION, WALK_ROUTE, LOCAL_CUTAWAY, FIT_TO_SCENE, BAKE_TO_SCENE, VOLUME_DISPLAY };

	void _ready() override;
	void attach_to_editor(EditorPlugin *p_plugin);
	void detach_from_editor(EditorPlugin *p_plugin);
	void set_context(bool p_has_cave, bool p_is_sculpt, int p_active_tool);
	void set_active_action(int p_action);
	void set_status(const godot::String &p_status);
	void set_live_preview(bool p_enabled);
	void set_cutaway(bool p_enabled);
	void set_cutaway_available(bool p_available);
	void set_actions_context(int p_available, bool p_local_cutaway_active = false, double p_local_cutaway_distance = 2.0);

protected:
	static void _bind_methods();
	void _notification(int p_what);

private:
	std::array<godot::Button *, CLEARANCE + 1> tool_buttons{};
	std::array<godot::Button *, VOLUME_DISPLAY + 1> action_buttons{};
	godot::Button *live_button = nullptr;
	godot::Button *cutaway_button = nullptr;
	godot::Button *rebuild_button = nullptr;
	godot::Label *hint = nullptr;
	godot::MarginContainer *toolbar_band = nullptr;
	godot::HBoxContainer *local_cutaway_controls = nullptr;
	godot::HSlider *local_cutaway_slider = nullptr;
	godot::Label *local_cutaway_value = nullptr;
	bool has_cave = false;
	bool in_workspace_dock = false;
	bool is_sculpt = false;
	bool live_preview = true;
	bool cutaway = false;
	bool cutaway_available = false;
	int active_tool = SELECT;
	int available_actions = 0;
	int active_action = -1;
	bool local_cutaway_active = false;
	double local_cutaway_distance = 2.0;
	godot::String status;

	void sync_controls();
	void sync_actions();
	void sync_theme();
	bool is_action_enabled(int p_action) const;
	void select_tool(int p_tool);
	void toggle_live(bool p_enabled);
	void toggle_cutaway(bool p_enabled);
	void request_rebuild();
	void request_action(int p_action);
	void change_local_cutaway_distance(double p_distance);
};

class CavePillarProfileEditor : public godot::EditorProperty {
	GDCLASS(CavePillarProfileEditor, godot::EditorProperty)

public:
	CavePillarProfileEditor();
	void _update_property() override;
	void _set_read_only(bool p_read_only) override;

protected:
	static void _bind_methods() {}

private:
	struct Row {
		godot::SpinBox *height;
		godot::SpinBox *radius;
		godot::Button *remove;
	};

	godot::VBoxContainer *rows_container = nullptr;
	godot::Button *add = nullptr;
	std::vector<Row> rows;

	godot::PackedVector2Array read_profile();
	void rebuild_rows(int p_count);
	void edit_point(double p_value, int p_index, bool p_height);
	void remove_point(int p_index);
	void add_point();
};

class CaveSculptInspector : public godot::EditorInspectorPlugin {
	GDCLASS(CaveSculptInspector, godot::EditorInspectorPlugin)

public:
	bool _can_handle(godot::Object *p_object) const override;
	bool _parse_property(
			godot::Object *p_object, godot::Variant::Type p_type, const godot::String &p_name,
			godot::PropertyHint p_hint_type, const godot::String &p_hint_string,
			godot::BitField<godot::PropertyUsageFlags> p_usage_flags, bool p_wide) override;

protected:
	static void _bind_methods() {}
};

} // namespace godot
