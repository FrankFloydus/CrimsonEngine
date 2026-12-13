#pragma once

#ifdef TOOLS_ENABLED

#include "core/math/plane.h"
#include "editor/plugins/editor_plugin.h"

class Button;
class ConfirmationDialog;
class LandscapeSpline;
class LandscapeSplinePoint;
class LandscapeSplineSegment;
class Terrain;
class EditorUndoRedoManager;
class HBoxContainer;
class Node3DEditorViewport;

class CrimsonLandscapeSplineEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonLandscapeSplineEditorPlugin, EditorPlugin);

	struct DeletePlan;
	struct MoveConnection {
		StringName start_socket;
		StringName end_socket;
		Vector2 tangents;
	};
	using MoveConnections = HashMap<ObjectID, MoveConnection>;

	static CrimsonLandscapeSplineEditorPlugin *instance;
	HBoxContainer *toolbar = nullptr;
	Button *edit_button = nullptr;
	Button *apply_button = nullptr;
	ConfirmationDialog *delete_join_dialog = nullptr;
	DeletePlan *delete_plan = nullptr;
	HashMap<ObjectID, MoveConnections> move_connections;
	ObjectID terrain_id;
	ObjectID tangent_segment_id;
	int tangent_end = 0;
	Vector2 tangent_before;
	Vector3 tangent_start;
	Vector3 tangent_axis;
	Plane tangent_plane;

	Terrain *_get_terrain() const;
	void _selection_changed();
	void _set_active(bool p_active);
	void _apply();
	void _select(Node *p_node, bool p_extend);
	bool _show_spline_properties(LandscapeSpline *p_graph);
	bool _flip_selected_segments(LandscapeSpline *p_graph);
	bool _select_connected(LandscapeSpline *p_graph);
	bool _auto_rotate(LandscapeSpline *p_graph);
	bool _auto_flip_tangents(LandscapeSpline *p_graph);
	bool _snap_to_ground(LandscapeSpline *p_graph);
	bool _delete_selection(LandscapeSpline *p_graph);
	void _advance_delete();
	void _resolve_delete_choice(const StringName &p_choice);
	void _commit_delete(LandscapeSpline *p_graph);
	void _clear_delete_plan();
	LandscapeSplinePoint *_pick_point(LandscapeSpline *p_graph, Camera3D *p_camera, const Vector2 &p_pixel) const;
	LandscapeSplineSegment *_pick_segment(LandscapeSpline *p_graph, Camera3D *p_camera, const Vector2 &p_pixel) const;
	void _append(Terrain *p_terrain, LandscapeSpline *p_graph, const Vector3 &p_hit);
	void _connect(LandscapeSpline *p_graph, LandscapeSplinePoint *p_target);
	void _split(LandscapeSpline *p_graph, LandscapeSplineSegment *p_segment, const Vector3 &p_hit);
	bool _begin_tangent(LandscapeSpline *p_graph, Camera3D *p_camera, const Vector2 &p_mouse);
	void _update_tangent(Camera3D *p_camera, const Vector2 &p_mouse);
	void _finish_tangent(bool p_cancel = false);

protected:
	void _notification(int p_what);

public:
	static bool is_editing(const Terrain *p_terrain);
	static void end_editing_for(const Terrain *p_terrain);
	static bool is_active_control_point(const Node *p_node);
	static void update_control_point_connections(Node3DEditorViewport *p_viewport, Node3D *p_node);
	static bool has_control_point_connection_changes(const Node3DEditorViewport *p_viewport);
	static void finish_control_point_move(const Node3DEditorViewport *p_viewport, EditorUndoRedoManager *p_undo = nullptr);
	AfterGUIInput forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) override;
	void forward_3d_force_draw_over_viewport(Control *p_overlay) override;
};

#endif // TOOLS_ENABLED
