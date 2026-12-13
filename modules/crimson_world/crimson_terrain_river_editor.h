#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"
#include "scene/gui/box_container.h"

class Button;
class CheckButton;
class River;
class RiverPoint;
class Terrain;
class EditorInspector;
class EditorResourcePicker;
class EditorUndoRedoManager;
class FoldableContainer;
class Label;
class LineEdit;
class Node3D;
class OptionButton;
class SpinBox;

class CrimsonTerrainRiverEditor : public VBoxContainer {
	GDCLASS(CrimsonTerrainRiverEditor, VBoxContainer);

	struct RiverProfile {
		PackedVector3Array points;
		PackedFloat32Array widths;
		PackedInt32Array falls;
	};

	enum class WaterEffect { NONE, WATERFALL, ROCK_FOAM };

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
	Button *cancel_water_effect = nullptr;
	Label *water_effect_status = nullptr;
	CheckButton *water_snap_surface = nullptr;
	SpinBox *water_plane_height = nullptr;
	SpinBox *water_surface_offset = nullptr;
	WaterEffect water_effect = WaterEffect::NONE;
	ObjectID water_effect_parent_id;
	ObjectID water_effect_river_id;
	Vector3 waterfall_crest;
	bool waterfall_has_crest = false;

	River *_river() const;
	Terrain *_terrain() const;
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
	void _select_point(RiverPoint *p_point);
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
	static bool _has_water_effect(WaterEffect p_effect);
	void _build_water_effect_tools();
	void _on_water_effect_controls_visibility_changed(Control *p_controls);
	void _on_water_snap_surface_toggled(bool p_enabled);
	void _begin_water_effect(int p_effect);
	void _finish_water_effect();
	void _set_water_effect_status(const String &p_status);
	EditorPlugin::AfterGUIInput _forward_water_effect_input(Camera3D *p_camera, const Ref<InputEvent> &p_event);
	bool _pick_water_effect_position(Camera3D *p_camera, const Vector2 &p_cursor, Vector3 &r_point) const;
	void _place_waterfall(Node3D *p_parent, const Vector3 &p_point);
	void _place_rock_foam(Node3D *p_parent, Vector3 p_point);
	Node3D *_instantiate_water_effect(const String &p_path);
	void _add_water_effect(Node3D *p_node, Node3D *p_parent, const String &p_action);

	static RiverProfile _read_profile(const River &p_river);
	void _commit_point_change(const String &p_action, RiverPoint *p_point, int p_child_index, bool p_insert, const PackedInt32Array &p_falls, int p_impact_after = -1);
	static void _add_point_operations(EditorUndoRedoManager *p_undo, River *p_river, RiverPoint *p_point, Node *p_owner, int p_child_index, bool p_insert);

protected:
	void _notification(int p_what);

public:
	void set_begin_editing(const Callable &p_callback) { begin_editing = p_callback; }
	void set_drawing_changed(const Callable &p_callback) { drawing_changed = p_callback; }
	bool is_drawing() const { return drawing; }
	void set_context(Terrain *p_terrain, Node *p_scene, bool p_active);
	void select_river(River *p_river);
	EditorPlugin::AfterGUIInput forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event);
	void draw_viewport(Control *p_overlay);

	CrimsonTerrainRiverEditor();
};

#endif
