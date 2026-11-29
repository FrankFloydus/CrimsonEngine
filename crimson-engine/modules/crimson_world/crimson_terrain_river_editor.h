#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"

class Button;
class CheckButton;
class CrimsonRiver;
class CrimsonRiverPoint;
class CrimsonTerrain;
class EditorInspector;
class EditorResourcePicker;
class EditorUndoRedoManager;
class FoldableContainer;
class Label;
class LineEdit;
class OptionButton;
class SpinBox;

class CrimsonTerrainRiverEditor : public VBoxContainer {
	GDCLASS(CrimsonTerrainRiverEditor, VBoxContainer);

	struct RiverProfile {
		PackedVector3Array points;
		PackedFloat32Array widths;
		PackedInt32Array falls;
	};

	ObjectID terrain_id;
	ObjectID scene_id;
	ObjectID river_id;
	Vector<ObjectID> river_ids;
	Vector<ObjectID> visible_river_ids;
	Callable begin_editing;
	Callable drawing_changed;
	bool active = false;
	bool drawing = false;
	int selected_point = -1;
	PackedVector3Array draft;
	Vector3 preview_position;
	bool preview_valid = false;

	LineEdit *river_filter = nullptr;
	OptionButton *river_picker = nullptr;
	Label *status = nullptr;
	Label *run_scene_note = nullptr;
	Button *draw_button = nullptr;
	Button *extend_button = nullptr;
	Button *edit_points_button = nullptr;
	Button *insert_button = nullptr;
	Button *remove_button = nullptr;
	Button *carve_button = nullptr;
	SpinBox *point_width = nullptr;
	SpinBox *point_elevation = nullptr;
	SpinBox *flow_speed = nullptr;
	EditorResourcePicker *water_profile = nullptr;
	FoldableContainer *profile_settings = nullptr;
	Button *create_profile = nullptr;
	EditorInspector *profile_inspector = nullptr;
	SpinBox *draw_offset = nullptr;
	SpinBox *bed_depth = nullptr;
	SpinBox *bank_width = nullptr;
	CheckButton *fall = nullptr;

	CrimsonRiver *_river() const;
	CrimsonTerrain *_terrain() const;
	Node *_scene() const;
	void _refresh_rivers();
	void _filter_rivers(const String &p_filter);
	void _refresh_run_scene_note();
	void _refresh_controls();
	void _redraw();
	bool _can_edit_course() const;
	bool _can_remove_point(const RiverProfile &p_profile) const;
	void _select_picker(int p_row);
	void _set_river(ObjectID p_id);
	void _select_point(CrimsonRiverPoint *p_point);
	void _on_editor_selection_changed();
	void _on_course_changed();
	void _enable_point_nodes();
	void _on_history_changed();
	void _draw_new();
	void _extend_or_finish();
	void _finish_drawing(bool p_select_point = false);
	void _insert_point();
	void _remove_point();
	void _change_width(double p_value);
	void _change_elevation(double p_value);
	void _change_flow(double p_value);
	void _change_water_profile(const Ref<Resource> &p_resource);
	void _create_water_profile();
	void _show_water_profile(const Ref<Resource> &p_resource, bool p_inspect);
	void _change_fall(bool p_enabled);
	void _carve_channel();
	bool _terrain_position(Camera3D *p_camera, const Vector2 &p_mouse, Vector3 &r_point) const;
	void _append_position(const Vector3 &p_point);

	static RiverProfile _read_profile(const CrimsonRiver &p_river);
	void _commit_point_change(const String &p_action, CrimsonRiverPoint *p_point, int p_child_index, bool p_insert, const PackedInt32Array &p_falls, int p_impact_after = -1);
	static void _add_point_operations(EditorUndoRedoManager *p_undo, CrimsonRiver *p_river, CrimsonRiverPoint *p_point, Node *p_owner, int p_child_index, bool p_insert);

protected:
	void _notification(int p_what);

public:
	void set_begin_editing(const Callable &p_callback) { begin_editing = p_callback; }
	void set_drawing_changed(const Callable &p_callback) { drawing_changed = p_callback; }
	bool is_drawing() const { return drawing; }
	void set_context(CrimsonTerrain *p_terrain, Node *p_scene, bool p_active);
	void select_river(CrimsonRiver *p_river);
	EditorPlugin::AfterGUIInput forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event);
	void draw_viewport(Control *p_overlay);

	CrimsonTerrainRiverEditor();
};

#endif
