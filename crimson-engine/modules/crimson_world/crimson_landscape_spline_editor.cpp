#ifdef TOOLS_ENABLED

#include "crimson_landscape_spline_editor.h"

#include "crimson_landscape_spline.h"
#include "crimson_terrain.h"
#include "crimson_terrain_editor.h"

#include "core/input/input_event.h"
#include "core/math/geometry_2d.h"
#include "core/object/callable_mp.h"
#include "editor/docks/inspector_dock.h"
#include "editor/editor_interface.h"
#include "editor/editor_data.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/inspector/multi_node_edit.h"
#include "editor/plugins/editor_plugin_list.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "scene/3d/camera_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/dialogs.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

namespace {
CrimsonTerrain *selected_terrain(Node *p_node) {
	if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(p_node)) {
		return terrain;
	}
	if (Object::cast_to<CrimsonLandscapeSplinePoint>(p_node) || Object::cast_to<CrimsonLandscapeSplineSegment>(p_node)) {
		p_node = p_node->get_parent();
	}
	CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(p_node);
	return graph ? graph->get_terrain() : nullptr;
}

CrimsonLandscapeSpline *find_spline(CrimsonTerrain *p_terrain) {
	for (int i = 0; i < p_terrain->get_child_count(); ++i) {
		if (CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(p_terrain->get_child(i))) {
			return graph;
		}
	}
	return nullptr;
}

Vector<CrimsonLandscapeSplinePoint *> selected_points(CrimsonLandscapeSpline *p_graph) {
	Vector<CrimsonLandscapeSplinePoint *> points;
	for (const KeyValue<ObjectID, Object *> &entry : EditorNode::get_singleton()->get_editor_selection()->get_selection()) {
		CrimsonLandscapeSplinePoint *point = ObjectDB::get_instance<CrimsonLandscapeSplinePoint>(entry.key);
		if (point && point->get_parent() == p_graph) {
			points.push_back(point);
		}
	}
	return points;
}

Vector<CrimsonLandscapeSplineSegment *> selected_segments(CrimsonLandscapeSpline *p_graph) {
	Vector<CrimsonLandscapeSplineSegment *> segments;
	for (const KeyValue<ObjectID, Object *> &entry : EditorNode::get_singleton()->get_editor_selection()->get_selection()) {
		CrimsonLandscapeSplineSegment *segment = ObjectDB::get_instance<CrimsonLandscapeSplineSegment>(entry.key);
		if (segment && segment->get_parent() == p_graph) {
			segments.push_back(segment);
		}
	}
	return segments;
}

Vector<CrimsonLandscapeSplinePoint *> selected_connection_points(CrimsonLandscapeSpline *p_graph) {
	Vector<CrimsonLandscapeSplinePoint *> points = selected_points(p_graph);
	for (const CrimsonLandscapeSplineSegment *segment : selected_segments(p_graph)) {
		for (int end = 0; end < 2; ++end) {
			if (CrimsonLandscapeSplinePoint *point = segment->get_endpoint(end)) {
				points.push_back(point);
			}
		}
	}
	return points;
}

void record_added_node(EditorUndoRedoManager *p_undo, Node *p_parent, Node *p_child, Node *p_owner) {
	p_undo->add_do_method(p_parent, SNAME("add_child"), p_child, true);
	p_undo->add_do_method(p_child, SNAME("set_owner"), p_owner);
	p_undo->add_undo_method(p_parent, SNAME("remove_child"), p_child);
	p_undo->add_do_reference(p_child);
}

void record_spline_node_owners(EditorUndoRedoManager *p_undo, Node *p_node) {
	if (Node *owner = p_node->get_owner()) {
		p_undo->add_undo_method(p_node, SNAME("set_owner"), owner);
	}
	for (int i = 0; i < p_node->get_child_count(); i++) {
		record_spline_node_owners(p_undo, p_node->get_child(i));
	}
}

template <typename Callback>
void visit_tangent_handles(CrimsonLandscapeSpline *p_graph, Camera3D *p_camera, const Callback &p_visit) {
	if (Node3DEditor::get_singleton()->get_tool_mode() != Node3DEditor::TOOL_MODE_SCALE || p_camera->get_projection() != Camera3D::PROJECTION_PERSPECTIVE) {
		return;
	}
	const auto &selection = EditorNode::get_singleton()->get_editor_selection()->get_selection();
	const TypedArray<CrimsonLandscapeSplineSegment> segments = p_graph->get_segments();
	for (int i = 0; i < segments.size(); ++i) {
		CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(segments[i]);
		const bool selected_segment = selection.has(segment->get_instance_id());
		for (int end = 0; end < 2; ++end) {
			CrimsonLandscapeSplinePoint *point = segment->get_endpoint(end);
			if (!point || (!selected_segment && !selection.has(point->get_instance_id()))) {
				continue;
			}
			const Transform3D connection = segment->get_connection_transform(end);
			const Vector3 axis = -connection.basis.get_column(2).normalized();
			const Vector3 at = p_graph->to_global(connection.origin + axis * (segment->get_tangent_lengths()[end] * 0.5));
			if (!p_camera->is_position_behind(at)) {
				p_visit(segment, end, point, axis, at);
			}
		}
	}
}
} // namespace

struct CrimsonLandscapeSplineEditorPlugin::DeletePlan {
	struct Endpoint {
		ObjectID point;
		NodePath path;
		StringName socket;
		real_t tangent = 0.0;
	};

	struct Segment {
		ObjectID id;
		Endpoint endpoints[2];
		bool removed = false;

		int connection_to(ObjectID p_point) const {
			return endpoints[0].point == p_point ? 0 : (endpoints[1].point == p_point ? 1 : -1);
		}
	};

	ObjectID graph;
	ObjectID scene;
	Vector<ObjectID> selected_points;
	Vector<ObjectID> selected_segments;
	Vector<Segment> segments;
	HashSet<ObjectID> removed_points;
	int next_point = 0;
	ObjectID prompted_point;
	Vector2i prompted_segments;
};

CrimsonLandscapeSplineEditorPlugin *CrimsonLandscapeSplineEditorPlugin::instance = nullptr;

void CrimsonLandscapeSplineEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			instance = this;
			toolbar = memnew(HBoxContainer);
			edit_button = memnew(Button(TTR("Landscape Splines")));
			edit_button->set_name("TerrainSplineEdit");
			edit_button->set_toggle_mode(true);
			edit_button->set_tooltip_text(TTR("Ctrl-click terrain to place or extend a spline. Ctrl-click a point to connect it or a segment to split it. F flips segments, R auto-rotates points, T corrects tangent directions, and End snaps points to the ground. Ctrl+A selects connected points or segments. Delete removes selected spline elements."));
			edit_button->connect(SNAME("toggled"), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_set_active));
			toolbar->add_child(edit_button);
			apply_button = memnew(Button(TTR("Apply Spline")));
			apply_button->set_name("TerrainSplineApply");
			apply_button->set_tooltip_text(TTR("Apply the spline's height and paint profiles to the terrain."));
			apply_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_apply));
			toolbar->add_child(apply_button);
			add_control_to_container(CONTAINER_SPATIAL_EDITOR_MENU, toolbar);
			delete_join_dialog = memnew(ConfirmationDialog);
			delete_join_dialog->set_name("TerrainSplineDeleteJoin");
			delete_join_dialog->set_title(TTR("Delete Landscape Spline Point"));
			delete_join_dialog->set_ok_button_text(TTR("Join Segments"));
			delete_join_dialog->add_button(TTR("Delete Segments"), true, "delete")->set_name("TerrainSplineDeleteWithoutJoin");
			delete_join_dialog->connect(SNAME("confirmed"), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_resolve_delete_choice).bind(SNAME("join")));
			delete_join_dialog->connect(SNAME("custom_action"), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_resolve_delete_choice));
			delete_join_dialog->connect(SNAME("canceled"), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_resolve_delete_choice).bind(SNAME("cancel")));
			add_child(delete_join_dialog);
			set_input_event_forwarding_always_enabled();
			set_force_draw_over_forwarding_enabled();
			EditorNode::get_singleton()->get_editor_selection()->connect(SNAME("selection_changed"), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_selection_changed));
			_selection_changed();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			_clear_delete_plan();
			memdelete(delete_join_dialog);
			delete_join_dialog = nullptr;
			EditorNode::get_singleton()->get_editor_selection()->disconnect(SNAME("selection_changed"), callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_selection_changed));
			EditorNode::get_singleton()->get_editor_plugins_force_input_forwarding()->remove_plugin(this);
			EditorNode::get_singleton()->get_editor_plugins_force_over()->remove_plugin(this);
			remove_control_from_container(CONTAINER_SPATIAL_EDITOR_MENU, toolbar);
			memdelete(toolbar);
			instance = nullptr;
		} break;
	}
}

CrimsonTerrain *CrimsonLandscapeSplineEditorPlugin::_get_terrain() const {
	return ObjectDB::get_instance<CrimsonTerrain>(terrain_id);
}

bool CrimsonLandscapeSplineEditorPlugin::is_editing(const CrimsonTerrain *p_terrain) {
	return instance && p_terrain && instance->terrain_id == p_terrain->get_instance_id() && instance->edit_button->is_pressed();
}

bool CrimsonLandscapeSplineEditorPlugin::is_active_control_point(const Node *p_node) {
	if (!instance || !Object::cast_to<CrimsonLandscapeSplinePoint>(p_node)) {
		return false;
	}
	const CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(p_node->get_parent());
	return graph && is_editing(graph->get_terrain());
}

void CrimsonLandscapeSplineEditorPlugin::update_control_point_connections(Node3DEditorViewport *p_viewport, Node3D *p_node) {
	if (!is_active_control_point(p_node)) {
		return;
	}
	const CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(p_node);
	const CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(point->get_parent());
	for (CrimsonLandscapeSplineSegment *segment : graph->get_connections(point)) {
		const int moved_end = segment->get_endpoint(0) == point ? 0 : 1;
		const int other_end = 1 - moved_end;
		if (!segment->get_endpoint(other_end)) {
			continue;
		}

		// Update only the moved endpoint. The far endpoint's current socket anchors
		// the new choice, and tangent length is retained even if its sign changes.
		const Vector3 destination = segment->get_connection_transform(other_end).origin;
		const StringName socket = point->choose_connection_socket(destination);
		const StringName old_socket = moved_end == 0 ? segment->get_start_socket() : segment->get_end_socket();
		const Vector2 old_tangents = segment->get_tangent_lengths();
		Vector2 tangents = old_tangents;
		tangents[moved_end] = Math::abs(tangents[moved_end]);
		if (socket.is_empty()) {
			const Transform3D start = point->get_connection_transform(socket);
			if ((destination - start.origin).dot(-start.basis.get_column(2).normalized()) < 0.0) {
				tangents[moved_end] = -tangents[moved_end];
			}
		}
		if (socket == old_socket && tangents == old_tangents) {
			continue;
		}
		MoveConnections &original = instance->move_connections[p_viewport->get_instance_id()];
		const ObjectID id = segment->get_instance_id();
		if (!original.has(id)) {
			original.insert(id, { segment->get_start_socket(), segment->get_end_socket(), old_tangents });
		}
		if (socket != old_socket) {
			if (moved_end == 0) {
				segment->set_start_socket(socket);
			} else {
				segment->set_end_socket(socket);
			}
		}
		if (tangents != old_tangents) {
			segment->set_tangent_lengths(tangents);
		}
	}
}

bool CrimsonLandscapeSplineEditorPlugin::has_control_point_connection_changes(const Node3DEditorViewport *p_viewport) {
	return instance && instance->move_connections.has(p_viewport->get_instance_id());
}

void CrimsonLandscapeSplineEditorPlugin::finish_control_point_move(const Node3DEditorViewport *p_viewport, EditorUndoRedoManager *p_undo) {
	if (!has_control_point_connection_changes(p_viewport)) {
		return;
	}
	const ObjectID viewport = p_viewport->get_instance_id();
	const MoveConnections &original = instance->move_connections[viewport];
	for (const KeyValue<ObjectID, MoveConnection> &entry : original) {
		CrimsonLandscapeSplineSegment *segment = ObjectDB::get_instance<CrimsonLandscapeSplineSegment>(entry.key);
		if (!segment) {
			continue;
		}
		const auto finish_property = [&](const StringName &p_property, const Variant &p_before, const Variant &p_after) {
			if (p_before == p_after) {
				return;
			}
			if (p_undo) {
				p_undo->add_do_property(segment, p_property, p_after);
				p_undo->add_undo_property(segment, p_property, p_before);
			} else {
				segment->set(p_property, p_before);
			}
		};
		finish_property(SNAME("start_socket"), entry.value.start_socket, segment->get_start_socket());
		finish_property(SNAME("end_socket"), entry.value.end_socket, segment->get_end_socket());
		finish_property(SNAME("tangent_lengths"), entry.value.tangents, segment->get_tangent_lengths());
	}
	instance->move_connections.erase(viewport);
}

void CrimsonLandscapeSplineEditorPlugin::end_editing_for(const CrimsonTerrain *p_terrain) {
	if (is_editing(p_terrain)) {
		instance->edit_button->set_pressed(false);
	}
}

void CrimsonLandscapeSplineEditorPlugin::_selection_changed() {
	CrimsonTerrain *terrain = nullptr;
	for (const KeyValue<ObjectID, Object *> &entry : EditorNode::get_singleton()->get_editor_selection()->get_selection()) {
		terrain = selected_terrain(ObjectDB::get_instance<Node>(entry.key));
		if (terrain) {
			break;
		}
	}
	if (!terrain && edit_button->is_pressed()) {
		CrimsonTerrain *locked = _get_terrain();
		Node *root = get_editor_interface()->get_edited_scene_root();
		if (locked && root && (root == locked || root->is_ancestor_of(locked))) {
			terrain = locked;
		}
	}
	const ObjectID next = terrain && terrain->has_terrain() ? terrain->get_instance_id() : ObjectID();
	if (next != terrain_id) {
		_clear_delete_plan();
		_finish_tangent(true);
		edit_button->set_pressed_no_signal(false);
		terrain_id = next;
	}
	toolbar->set_visible(terrain_id.is_valid());
	apply_button->set_visible(edit_button->is_pressed());
	update_overlays();
}

void CrimsonLandscapeSplineEditorPlugin::_set_active(bool p_active) {
	if (!p_active) {
		_clear_delete_plan();
		_finish_tangent(true);
		_selection_changed();
		return;
	}
	CrimsonTerrainEditorPlugin::end_editing_for(_get_terrain());
	apply_button->show();
	update_overlays();
}

void CrimsonLandscapeSplineEditorPlugin::_select(Node *p_node, bool p_extend) {
	EditorSelection *selection = EditorNode::get_singleton()->get_editor_selection();
	if (!p_extend) {
		selection->clear();
	}
	selection->add_node(p_node);
	get_editor_interface()->edit_node(p_node);
	update_overlays();
}

bool CrimsonLandscapeSplineEditorPlugin::_show_spline_properties(CrimsonLandscapeSpline *p_graph) {
	EditorNode *editor = EditorNode::get_singleton();
	Node *scene = editor->get_edited_scene();
	if (!scene) {
		return false;
	}
	Vector<Node *> selected;
	for (CrimsonLandscapeSplinePoint *point : selected_points(p_graph)) {
		selected.push_back(point);
	}
	for (CrimsonLandscapeSplineSegment *segment : selected_segments(p_graph)) {
		selected.push_back(segment);
	}
	if (selected.is_empty()) {
		return false;
	}

	InspectorDock *dock = InspectorDock::get_singleton();
	EditorInspector *inspector = dock->get_inspector();
	Object *target = selected[0];
	Ref<MultiNodeEdit> multi;
	if (selected.size() > 1) {
		multi.instantiate();
		for (Node *node : selected) {
			multi->add_node(scene->get_path_to(node));
		}
		MultiNodeEdit *current = Object::cast_to<MultiNodeEdit>(inspector->get_edited_object());
		target = current && current->is_same_selection(multi.ptr()) ? current : multi.ptr();
	}

	// Open the Inspector without replacing the viewport's node selection.
	EditorSelectionHistory *history = editor->get_editor_selection_history();
	if (history->get_current() != target->get_instance_id()) {
		history->add_object(target->get_instance_id(), String(), true);
	}
	inspector->edit(target);
	dock->set_info(String(), String(), false);
	dock->update(target);
	dock->make_visible();
	return true;
}

bool CrimsonLandscapeSplineEditorPlugin::_flip_selected_segments(CrimsonLandscapeSpline *p_graph) {
	const Vector<CrimsonLandscapeSplineSegment *> segments = selected_segments(p_graph);
	if (segments.is_empty()) {
		return false;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Flip Landscape Spline Segments"), UndoRedo::MERGE_DISABLE, p_graph);
	for (CrimsonLandscapeSplineSegment *segment : segments) {
		const NodePath start = segment->get_start_path();
		const NodePath end = segment->get_end_path();
		const StringName start_socket = segment->get_start_socket();
		const StringName end_socket = segment->get_end_socket();
		const Vector2 tangents = segment->get_tangent_lengths();
		undo->add_do_property(segment, SNAME("start_path"), end);
		undo->add_do_property(segment, SNAME("end_path"), start);
		undo->add_do_property(segment, SNAME("start_socket"), end_socket);
		undo->add_do_property(segment, SNAME("end_socket"), start_socket);
		undo->add_do_property(segment, SNAME("tangent_lengths"), Vector2(tangents.y, tangents.x));
		undo->add_undo_property(segment, SNAME("start_path"), start);
		undo->add_undo_property(segment, SNAME("end_path"), end);
		undo->add_undo_property(segment, SNAME("start_socket"), start_socket);
		undo->add_undo_property(segment, SNAME("end_socket"), end_socket);
		undo->add_undo_property(segment, SNAME("tangent_lengths"), tangents);
	}
	undo->commit_action();
	return true;
}

bool CrimsonLandscapeSplineEditorPlugin::_select_connected(CrimsonLandscapeSpline *p_graph) {
	Vector<CrimsonLandscapeSplinePoint *> points = selected_points(p_graph);
	Vector<CrimsonLandscapeSplineSegment *> segments = selected_segments(p_graph);
	if (points.is_empty() && segments.is_empty()) {
		return false;
	}
	HashMap<CrimsonLandscapeSplinePoint *, Vector<CrimsonLandscapeSplineSegment *>> connections;
	const TypedArray<CrimsonLandscapeSplineSegment> edges = p_graph->get_segments();
	for (int i = 0; i < edges.size(); ++i) {
		CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(edges[i]);
		CrimsonLandscapeSplinePoint *first = segment->get_endpoint(0);
		CrimsonLandscapeSplinePoint *last = segment->get_endpoint(1);
		if (first && last) {
			connections[first].push_back(segment);
			connections[last].push_back(segment);
		}
	}

	HashSet<CrimsonLandscapeSplinePoint *> visited_points;
	HashSet<CrimsonLandscapeSplineSegment *> visited_segments;
	for (CrimsonLandscapeSplinePoint *point : points) {
		visited_points.insert(point);
	}
	for (CrimsonLandscapeSplineSegment *segment : segments) {
		visited_segments.insert(segment);
	}
	Vector<Node *> additions;
	for (int i = 0; i < points.size(); ++i) {
		CrimsonLandscapeSplinePoint *point = points[i];
		if (const auto *neighbors = connections.getptr(point)) {
			for (CrimsonLandscapeSplineSegment *segment : *neighbors) {
				CrimsonLandscapeSplinePoint *other = segment->get_endpoint(segment->get_endpoint(0) == point ? 1 : 0);
				if (!visited_points.has(other)) {
					visited_points.insert(other);
					points.push_back(other);
					additions.push_back(other);
				}
			}
		}
	}
	for (int i = 0; i < segments.size(); ++i) {
		CrimsonLandscapeSplineSegment *segment = segments[i];
		for (int endpoint = 0; endpoint < 2; ++endpoint) {
			if (const auto *neighbors = connections.getptr(segment->get_endpoint(endpoint))) {
				for (CrimsonLandscapeSplineSegment *neighbor : *neighbors) {
					if (!visited_segments.has(neighbor)) {
						visited_segments.insert(neighbor);
						segments.push_back(neighbor);
						additions.push_back(neighbor);
					}
				}
			}
		}
	}
	if (!additions.is_empty()) {
		EditorSelection *selection = EditorNode::get_singleton()->get_editor_selection();
		EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
		undo->create_action(TTR("Select Connected Landscape Splines"), UndoRedo::MERGE_DISABLE, p_graph, false, false);
		for (Node *node : additions) {
			undo->add_do_method(selection, SNAME("add_node"), node);
			undo->add_undo_method(selection, SNAME("remove_node"), node);
		}
		undo->commit_action();
	}
	return true;
}

bool CrimsonLandscapeSplineEditorPlugin::_auto_rotate(CrimsonLandscapeSpline *p_graph) {
	const Vector<CrimsonLandscapeSplinePoint *> points = selected_connection_points(p_graph);
	if (points.is_empty()) {
		return false;
	}
	HashMap<CrimsonLandscapeSplinePoint *, Vector3> previous;
	for (CrimsonLandscapeSplinePoint *point : points) {
		if (!previous.has(point)) {
			previous.insert(point, point->get_rotation());
		}
		p_graph->orient_control_point(point);
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	bool recording = false;
	for (const KeyValue<CrimsonLandscapeSplinePoint *, Vector3> &entry : previous) {
		const Vector3 current = entry.key->get_rotation();
		if (current.is_equal_approx(entry.value)) {
			continue;
		}
		if (!recording) {
			undo->create_action(TTR("Auto-Rotate Landscape Spline Points"), UndoRedo::MERGE_DISABLE, p_graph);
			recording = true;
		}
		undo->add_do_property(entry.key, SNAME("rotation"), current);
		undo->add_undo_property(entry.key, SNAME("rotation"), entry.value);
	}
	if (recording) {
		undo->commit_action(false);
	}
	return true;
}

bool CrimsonLandscapeSplineEditorPlugin::_auto_flip_tangents(CrimsonLandscapeSpline *p_graph) {
	const Vector<CrimsonLandscapeSplinePoint *> points = selected_connection_points(p_graph);
	if (points.is_empty()) {
		return false;
	}
	HashSet<CrimsonLandscapeSplineSegment *> segments;
	for (const CrimsonLandscapeSplinePoint *point : points) {
		for (CrimsonLandscapeSplineSegment *segment : p_graph->get_connections(point)) {
			segments.insert(segment);
		}
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	bool recording = false;
	for (CrimsonLandscapeSplineSegment *segment : segments) {
		if (!segment->get_endpoint(0) || !segment->get_endpoint(1)) {
			continue;
		}
		const Transform3D first = segment->get_connection_transform(0);
		const Transform3D second = segment->get_connection_transform(1);
		const Vector3 chord = (second.origin - first.origin).normalized();
		const Vector2 previous = segment->get_tangent_lengths();
		Vector2 adjusted = previous;
		if (segment->get_start_socket().is_empty() && (chord * previous.x).dot(-first.basis.get_column(2).normalized()) < 0) {
			adjusted.x = -previous.x;
		}
		if (segment->get_end_socket().is_empty() && (-chord * previous.y).dot(-second.basis.get_column(2).normalized()) < 0) {
			adjusted.y = -previous.y;
		}
		if (adjusted == previous) {
			continue;
		}
		if (!recording) {
			undo->create_action(TTR("Auto-Flip Landscape Spline Tangents"), UndoRedo::MERGE_DISABLE, p_graph);
			recording = true;
		}
		undo->add_do_property(segment, SNAME("tangent_lengths"), adjusted);
		undo->add_undo_property(segment, SNAME("tangent_lengths"), previous);
	}
	if (recording) {
		undo->commit_action();
	}
	return true;
}

bool CrimsonLandscapeSplineEditorPlugin::_snap_to_ground(CrimsonLandscapeSpline *p_graph) {
	const Vector<CrimsonLandscapeSplinePoint *> points = selected_connection_points(p_graph);
	if (points.is_empty()) {
		return false;
	}
	CrimsonTerrain *terrain = p_graph->get_terrain();
	const Ref<World3D> world = p_graph->get_world_3d();
	PhysicsDirectSpaceState3D *space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	PhysicsServer3D *physics = PhysicsServer3D::get_singleton();
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	HashSet<CrimsonLandscapeSplinePoint *> visited;
	bool recording = false;
	for (CrimsonLandscapeSplinePoint *point : points) {
		if (visited.has(point)) {
			continue;
		}
		visited.insert(point);
		const Vector3 from = point->get_global_position();
		Vector3 ground;
		bool hit = terrain && terrain->raycast_height_editor(from, Vector3(0, -1, 0), ground);
		PhysicsServer3DTypes::RayParameters ray;
		ray.from = from;
		ray.to = hit ? Vector3(from.x, ground.y, from.z) : from - Vector3(0, 30000, 0);
		PhysicsServer3DTypes::RayResult result;
		while (space && ray.to.y < from.y && space->intersect_ray(ray, result)) {
			if (physics->body_get_mode(result.rid) == PhysicsServer3DEnums::BODY_MODE_STATIC) {
				ground = result.position;
				hit = true;
				break;
			}
			ray.exclude.insert(result.rid);
		}
		if (!hit || Math::is_equal_approx(ground.y, from.y)) {
			continue;
		}
		if (!recording) {
			undo->create_action(TTR("Snap Landscape Spline to Ground"), UndoRedo::MERGE_DISABLE, p_graph);
			recording = true;
		}
		undo->add_do_property(point, SNAME("position"), p_graph->to_local(Vector3(from.x, ground.y, from.z)));
		undo->add_undo_property(point, SNAME("position"), point->get_position());
	}
	if (recording) {
		undo->commit_action();
	}
	return true;
}

bool CrimsonLandscapeSplineEditorPlugin::_delete_selection(CrimsonLandscapeSpline *p_graph) {
	if (delete_plan) {
		return true;
	}
	const Vector<CrimsonLandscapeSplinePoint *> points = selected_points(p_graph);
	const Vector<CrimsonLandscapeSplineSegment *> segments = selected_segments(p_graph);
	const Node *scene = get_editor_interface()->get_edited_scene_root();
	if ((points.is_empty() && segments.is_empty()) || !scene || !scene->is_ancestor_of(p_graph)) {
		return false;
	}

	delete_plan = memnew(DeletePlan);
	delete_plan->graph = p_graph->get_instance_id();
	delete_plan->scene = scene->get_instance_id();
	for (const CrimsonLandscapeSplinePoint *point : points) {
		delete_plan->selected_points.push_back(point->get_instance_id());
	}
	for (const CrimsonLandscapeSplineSegment *segment : segments) {
		delete_plan->selected_segments.push_back(segment->get_instance_id());
	}
	for (int i = 0; i < p_graph->get_child_count(); i++) {
		const CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(p_graph->get_child(i));
		if (!segment) {
			continue;
		}
		DeletePlan::Segment edge;
		edge.id = segment->get_instance_id();
		for (int end = 0; end < 2; end++) {
			const CrimsonLandscapeSplinePoint *point = segment->get_endpoint(end);
			edge.endpoints[end] = {
				point ? point->get_instance_id() : ObjectID(),
				end == 0 ? segment->get_start_path() : segment->get_end_path(),
				end == 0 ? segment->get_start_socket() : segment->get_end_socket(),
				segment->get_tangent_lengths()[end],
			};
		}
		delete_plan->segments.push_back(edge);
	}
	_advance_delete();
	return true;
}

void CrimsonLandscapeSplineEditorPlugin::_advance_delete() {
	if (!delete_plan) {
		return;
	}
	CrimsonLandscapeSpline *graph = ObjectDB::get_instance<CrimsonLandscapeSpline>(delete_plan->graph);
	const Node *scene = get_editor_interface()->get_edited_scene_root();
	if (!graph || !scene || scene->get_instance_id() != delete_plan->scene || !scene->is_ancestor_of(graph) || !is_editing(graph->get_terrain())) {
		_clear_delete_plan();
		return;
	}

	// Plan edits in order while the dialog is open. Live graph, selection and
	// Undo stay intact until all prompts have resolved.
	while (delete_plan->next_point < delete_plan->selected_points.size()) {
		const ObjectID point_id = delete_plan->selected_points[delete_plan->next_point++];
		const CrimsonLandscapeSplinePoint *point = ObjectDB::get_instance<CrimsonLandscapeSplinePoint>(point_id);
		if (!point || point->get_parent() != graph) {
			_clear_delete_plan();
			return;
		}
		Vector<int> incident;
		for (int i = 0; i < delete_plan->segments.size(); i++) {
			const DeletePlan::Segment &edge = delete_plan->segments[i];
			if (!edge.removed && edge.connection_to(point_id) >= 0) {
				incident.push_back(i);
			}
		}
		if (incident.size() == 2) {
			const DeletePlan::Segment &first = delete_plan->segments[incident[0]];
			const DeletePlan::Segment &second = delete_plan->segments[incident[1]];
			const ObjectID first_neighbor = first.endpoints[1 - first.connection_to(point_id)].point;
			const ObjectID second_neighbor = second.endpoints[1 - second.connection_to(point_id)].point;
			if (first_neighbor.is_valid() && second_neighbor.is_valid() && first_neighbor != second_neighbor && first_neighbor != point_id && second_neighbor != point_id) {
				delete_plan->prompted_point = point_id;
				delete_plan->prompted_segments = Vector2i(incident[0], incident[1]);
				delete_join_dialog->set_text(vformat(TTR("%s has two connected segments. Join them or delete both?"), point->get_name()));
				delete_join_dialog->popup_centered();
				return;
			}
		}
		delete_plan->removed_points.insert(point_id);
		for (int index : incident) {
			delete_plan->segments.write[index].removed = true;
		}
	}

	for (DeletePlan::Segment &edge : delete_plan->segments) {
		if (delete_plan->selected_segments.has(edge.id)) {
			edge.removed = true;
		}
	}
	_commit_delete(graph);
}

void CrimsonLandscapeSplineEditorPlugin::_resolve_delete_choice(const StringName &p_choice) {
	if (!delete_plan || !delete_plan->prompted_point.is_valid()) {
		return;
	}
	const ObjectID point = delete_plan->prompted_point;
	delete_plan->prompted_point = ObjectID();
	DeletePlan::Segment &first = delete_plan->segments.write[delete_plan->prompted_segments.x];
	DeletePlan::Segment &second = delete_plan->segments.write[delete_plan->prompted_segments.y];
	if (p_choice == SNAME("join")) {
		first.endpoints[first.connection_to(point)] = second.endpoints[1 - second.connection_to(point)];
		second.removed = true;
		delete_plan->removed_points.insert(point);
	} else if (p_choice == SNAME("delete")) {
		first.removed = true;
		second.removed = true;
		delete_plan->removed_points.insert(point);
	}
	if (delete_join_dialog->is_visible()) {
		delete_join_dialog->hide();
	}
	callable_mp(this, &CrimsonLandscapeSplineEditorPlugin::_advance_delete).call_deferred();
}

void CrimsonLandscapeSplineEditorPlugin::_commit_delete(CrimsonLandscapeSpline *p_graph) {
	Vector<CrimsonLandscapeSplineSegment *> links;
	Vector<Node *> removed_nodes;
	Vector<Node *> selected_nodes;
	HashSet<ObjectID> removed_ids(delete_plan->removed_points);
	for (const DeletePlan::Segment &edge : delete_plan->segments) {
		CrimsonLandscapeSplineSegment *segment = ObjectDB::get_instance<CrimsonLandscapeSplineSegment>(edge.id);
		if (!segment || segment->get_parent() != p_graph) {
			_clear_delete_plan();
			return;
		}
		links.push_back(segment);
		if (edge.removed) {
			removed_ids.insert(edge.id);
		}
	}
	for (int i = 0; i < p_graph->get_child_count(); i++) {
		Node *child = p_graph->get_child(i);
		const ObjectID id = child->get_instance_id();
		if (removed_ids.has(id)) {
			removed_nodes.push_back(child);
		}
		if (delete_plan->selected_points.has(id) || delete_plan->selected_segments.has(id)) {
			selected_nodes.push_back(child);
		}
	}
	if (selected_nodes.is_empty()) {
		_clear_delete_plan();
		return;
	}

	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	EditorSelection *selection = EditorNode::get_singleton()->get_editor_selection();
	undo->create_action(TTR("Delete Landscape Splines"), UndoRedo::MERGE_DISABLE, p_graph, false, !removed_nodes.is_empty());
	for (Node *node : selected_nodes) {
		undo->add_do_method(selection, SNAME("remove_node"), node);
	}
	for (Node *node : removed_nodes) {
		undo->add_undo_method(p_graph, SNAME("add_child"), node, true);
		undo->add_undo_reference(node);
	}
	for (Node *node : removed_nodes) {
		undo->add_undo_method(p_graph, SNAME("move_child"), node, node->get_index(false));
		record_spline_node_owners(undo, node);
	}
	for (int i = 0; i < links.size(); i++) {
		const DeletePlan::Segment &edge = delete_plan->segments[i];
		if (edge.removed) {
			continue;
		}
		CrimsonLandscapeSplineSegment *segment = links[i];
		const auto record = [&](const StringName &p_name, const Variant &p_after, const Variant &p_before) {
			if (p_after != p_before) {
				undo->add_do_property(segment, p_name, p_after);
				undo->add_undo_property(segment, p_name, p_before);
			}
		};
		record(SNAME("start_path"), edge.endpoints[0].path, segment->get_start_path());
		record(SNAME("end_path"), edge.endpoints[1].path, segment->get_end_path());
		record(SNAME("start_socket"), edge.endpoints[0].socket, segment->get_start_socket());
		record(SNAME("end_socket"), edge.endpoints[1].socket, segment->get_end_socket());
		record(SNAME("tangent_lengths"), Vector2(edge.endpoints[0].tangent, edge.endpoints[1].tangent), segment->get_tangent_lengths());
	}
	for (Node *node : removed_nodes) {
		undo->add_do_method(p_graph, SNAME("remove_child"), node);
	}
	for (Node *node : selected_nodes) {
		undo->add_undo_method(selection, SNAME("add_node"), node);
	}
	_clear_delete_plan();
	undo->commit_action();
	update_overlays();
}

void CrimsonLandscapeSplineEditorPlugin::_clear_delete_plan() {
	if (delete_plan) {
		memdelete(delete_plan);
		delete_plan = nullptr;
	}
	if (delete_join_dialog && delete_join_dialog->is_visible()) {
		delete_join_dialog->hide();
	}
}

void CrimsonLandscapeSplineEditorPlugin::_append(CrimsonTerrain *p_terrain, CrimsonLandscapeSpline *p_graph, const Vector3 &p_hit) {
	Node *owner = get_editor_interface()->get_edited_scene_root();
	if (!owner || (owner != p_terrain && !owner->is_ancestor_of(p_terrain))) {
		return;
	}
	const bool new_graph = !p_graph;
	if (new_graph) {
		p_graph = memnew(CrimsonLandscapeSpline);
		p_graph->set_name("LandscapeSpline");
		p_terrain->add_child(p_graph, true);
		p_graph->set_owner(owner);
	}
	const Vector<CrimsonLandscapeSplinePoint *> selected = selected_points(p_graph);
	CrimsonLandscapeSplinePoint *point = p_graph->add_control_point(p_graph->to_local(p_hit));
	if (!point) {
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Add Landscape Spline Control Point"), UndoRedo::MERGE_DISABLE, p_terrain);
	if (new_graph) {
		undo->add_do_method(p_terrain, SNAME("add_child"), p_graph, true);
		undo->add_do_method(p_graph, SNAME("set_owner"), owner);
		undo->add_undo_method(p_terrain, SNAME("remove_child"), p_graph);
		undo->add_do_reference(p_graph);
		undo->add_do_method(point, SNAME("set_owner"), owner);
	} else {
		record_added_node(undo, p_graph, point, owner);
	}
	if (!selected.is_empty()) {
		CrimsonLandscapeSplinePoint *first = selected[0];
		point->inherit_profile(*first);
		const Vector3 direction = point->get_position() - first->get_position();
		if (!direction.is_zero_approx()) {
			const Vector<CrimsonLandscapeSplineSegment *> links = p_graph->get_connections(first);
			const bool extend_forward = links.is_empty() || links[0]->get_endpoint(1) == first;
			const Vector3 forward = extend_forward ? direction : -direction;
			point->set_basis(Basis::looking_at(forward, Math::abs(forward.normalized().y) > 0.999 ? Vector3(0, 0, 1) : Vector3(0, 1, 0)));
		}
		for (CrimsonLandscapeSplinePoint *previous : selected) {
			const Vector<CrimsonLandscapeSplineSegment *> connections = p_graph->get_connections(previous);
			const bool extend_forward = connections.is_empty() || connections[0]->get_endpoint(1) == previous;
			CrimsonLandscapeSplineSegment *edge = extend_forward ? p_graph->connect_control_points(previous, point) : p_graph->connect_control_points(point, previous);
			if (!edge) {
				continue;
			}
			record_added_node(undo, p_graph, edge, owner);
			const Vector3 rotation = previous->get_rotation();
			p_graph->orient_control_point(previous);
			undo->add_do_property(previous, SNAME("rotation"), previous->get_rotation());
			undo->add_undo_property(previous, SNAME("rotation"), rotation);
		}
		p_graph->orient_control_point(point);
	}
	undo->commit_action(false);
	_select(point, false);
}

void CrimsonLandscapeSplineEditorPlugin::_connect(CrimsonLandscapeSpline *p_graph, CrimsonLandscapeSplinePoint *p_target) {
	const Vector<CrimsonLandscapeSplinePoint *> selected = selected_points(p_graph);
	Node *owner = get_editor_interface()->get_edited_scene_root();
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	const Vector3 target_rotation = p_target->get_rotation();
	bool changed = false;
	for (CrimsonLandscapeSplinePoint *from : selected) {
		CrimsonLandscapeSplineSegment *edge = p_graph->connect_control_points(from, p_target);
		if (!edge) {
			continue;
		}
		if (!changed) {
			undo->create_action(TTR("Connect Landscape Spline Points"), UndoRedo::MERGE_DISABLE, p_graph);
			changed = true;
		}
		record_added_node(undo, p_graph, edge, owner);
		const Vector3 rotation = from->get_rotation();
		p_graph->orient_control_point(from);
		undo->add_do_property(from, SNAME("rotation"), from->get_rotation());
		undo->add_undo_property(from, SNAME("rotation"), rotation);
	}
	if (changed) {
		p_graph->orient_control_point(p_target);
		undo->add_do_property(p_target, SNAME("rotation"), p_target->get_rotation());
		undo->add_undo_property(p_target, SNAME("rotation"), target_rotation);
		undo->commit_action(false);
	}
	_select(p_target, false);
}

void CrimsonLandscapeSplineEditorPlugin::_split(CrimsonLandscapeSpline *p_graph, CrimsonLandscapeSplineSegment *p_segment, const Vector3 &p_hit) {
	const NodePath previous_end = p_segment->get_end_path();
	const StringName previous_socket = p_segment->get_end_socket();
	const Vector2 previous_tangents = p_segment->get_tangent_lengths();
	CrimsonLandscapeSplineSegment *tail = nullptr;
	CrimsonLandscapeSplinePoint *point = p_graph->split_segment(p_segment, p_graph->to_local(p_hit), &tail);
	if (!point) {
		return;
	}
	Node *owner = get_editor_interface()->get_edited_scene_root();
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Split Landscape Spline Segment"), UndoRedo::MERGE_DISABLE, p_graph);
	record_added_node(undo, p_graph, point, owner);
	record_added_node(undo, p_graph, tail, owner);
	undo->add_do_property(p_segment, SNAME("end_path"), p_segment->get_end_path());
	undo->add_undo_property(p_segment, SNAME("end_path"), previous_end);
	undo->add_do_property(p_segment, SNAME("end_socket"), p_segment->get_end_socket());
	undo->add_undo_property(p_segment, SNAME("end_socket"), previous_socket);
	undo->add_do_property(p_segment, SNAME("tangent_lengths"), p_segment->get_tangent_lengths());
	undo->add_undo_property(p_segment, SNAME("tangent_lengths"), previous_tangents);
	undo->commit_action(false);
	EditorSelection *selection = EditorNode::get_singleton()->get_editor_selection();
	selection->clear();
	selection->add_node(p_graph);
	update_overlays();
}

bool CrimsonLandscapeSplineEditorPlugin::_begin_tangent(CrimsonLandscapeSpline *p_graph, Camera3D *p_camera, const Vector2 &p_mouse) {
	real_t closest = 64.0;
	CrimsonLandscapeSplineSegment *picked = nullptr;
	visit_tangent_handles(p_graph, p_camera, [&](CrimsonLandscapeSplineSegment *p_segment, int p_end, CrimsonLandscapeSplinePoint *, const Vector3 &p_axis, const Vector3 &p_at) {
		const real_t distance = p_camera->unproject_position(p_at).distance_squared_to(p_mouse);
		if (distance >= closest) {
			return;
		}
		const Vector3 axis = p_graph->get_global_basis().xform(p_axis).normalized();
		const Vector3 ray = p_camera->project_ray_normal(p_mouse);
		const Vector3 normal = (ray - axis * ray.dot(axis)).normalized();
		const Plane plane(normal, p_at);
		Vector3 hit;
		if (normal.is_zero_approx() || !plane.intersects_ray(p_camera->project_ray_origin(p_mouse), ray, &hit)) {
			return;
		}
		closest = distance;
		picked = p_segment;
		tangent_axis = p_axis;
		tangent_end = p_end;
		tangent_plane = plane;
		tangent_start = p_graph->to_local(hit);
	});
	if (!picked) {
		return false;
	}
	tangent_segment_id = picked->get_instance_id();
	tangent_before = picked->get_tangent_lengths();
	return true;
}

void CrimsonLandscapeSplineEditorPlugin::_update_tangent(Camera3D *p_camera, const Vector2 &p_mouse) {
	CrimsonLandscapeSplineSegment *segment = ObjectDB::get_instance<CrimsonLandscapeSplineSegment>(tangent_segment_id);
	CrimsonLandscapeSpline *graph = segment ? Object::cast_to<CrimsonLandscapeSpline>(segment->get_parent()) : nullptr;
	Vector3 hit;
	if (!graph || !tangent_plane.intersects_ray(p_camera->project_ray_origin(p_mouse), p_camera->project_ray_normal(p_mouse), &hit)) {
		return;
	}
	const real_t offset = tangent_axis.dot(graph->to_local(hit) - tangent_start) * 2.0;
	const real_t original = tangent_before[tangent_end];
	Vector2 tangents = tangent_before;
	const StringName socket = tangent_end == 0 ? segment->get_start_socket() : segment->get_end_socket();
	tangents[tangent_end] = original < 0.0 && socket.is_empty() ? MIN(original + offset, -0.000001) : MAX(original + offset, 0.000001);
	segment->set_tangent_lengths(tangents);
	update_overlays();
}

void CrimsonLandscapeSplineEditorPlugin::_finish_tangent(bool p_cancel) {
	CrimsonLandscapeSplineSegment *segment = ObjectDB::get_instance<CrimsonLandscapeSplineSegment>(tangent_segment_id);
	tangent_segment_id = ObjectID();
	if (!segment || segment->get_tangent_lengths() == tangent_before) {
		return;
	}
	if (p_cancel) {
		segment->set_tangent_lengths(tangent_before);
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Change Landscape Spline Tangent"), UndoRedo::MERGE_DISABLE, segment);
	undo->add_do_property(segment, SNAME("tangent_lengths"), segment->get_tangent_lengths());
	undo->add_undo_property(segment, SNAME("tangent_lengths"), tangent_before);
	undo->commit_action(false);
}

void CrimsonLandscapeSplineEditorPlugin::_apply() {
	CrimsonTerrain *terrain = _get_terrain();
	CrimsonLandscapeSpline *graph = terrain ? find_spline(terrain) : nullptr;
	if (!graph || graph->get_segments().is_empty()) {
		return;
	}
	const Dictionary paint_before = terrain->get_paint_weights();
	terrain->begin_height_stroke(true);
	graph->apply_to_terrain();
	const Dictionary height = terrain->finish_height_stroke();
	const Dictionary before = height.get("before", Dictionary());
	const Dictionary after = height.get("after", Dictionary());
	const Dictionary paint_after = terrain->get_paint_weights();
	if (after.is_empty() && paint_before == paint_after) {
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Apply Landscape Spline"), UndoRedo::MERGE_DISABLE, terrain);
	if (!after.is_empty()) {
		undo->add_do_method(terrain, SNAME("apply_height_patch"), after);
		undo->add_undo_method(terrain, SNAME("apply_height_patch"), before);
	}
	if (paint_before != paint_after) {
		undo->add_do_method(terrain, SNAME("set_paint_weights"), paint_after);
		undo->add_undo_method(terrain, SNAME("set_paint_weights"), paint_before);
	}
	undo->commit_action(false);
	update_overlays();
}

CrimsonLandscapeSplinePoint *CrimsonLandscapeSplineEditorPlugin::_pick_point(CrimsonLandscapeSpline *p_graph, Camera3D *p_camera, const Vector2 &p_pixel) const {
	CrimsonLandscapeSplinePoint *best = nullptr;
	real_t threshold = 100.0;
	const TypedArray<CrimsonLandscapeSplinePoint> points = p_graph->get_control_points();
	for (int i = 0; i < points.size(); ++i) {
		CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(points[i]);
		const Vector3 center = point->get_global_position();
		if (!p_camera->is_position_behind(center)) {
			const real_t distance = p_camera->unproject_position(center).distance_squared_to(p_pixel);
			if (distance < threshold) {
				threshold = distance;
				best = point;
			}
		}
	}
	return best;
}

CrimsonLandscapeSplineSegment *CrimsonLandscapeSplineEditorPlugin::_pick_segment(CrimsonLandscapeSpline *p_graph, Camera3D *p_camera, const Vector2 &p_pixel) const {
	CrimsonLandscapeSplineSegment *best = nullptr;
	real_t threshold = 49.0;
	const TypedArray<CrimsonLandscapeSplineSegment> graph = p_graph->get_segments();
	for (int i = 0; i < graph.size(); ++i) {
		CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(graph[i]);
		const PackedVector3Array samples = p_graph->sample_segment(segment);
		for (int j = 1; j < samples.size(); ++j) {
			const Vector3 a = p_graph->to_global(samples[j - 1]);
			const Vector3 b = p_graph->to_global(samples[j]);
			if (p_camera->is_position_behind(a) || p_camera->is_position_behind(b)) {
				continue;
			}
			const Vector2 edge[] = { p_camera->unproject_position(a), p_camera->unproject_position(b) };
			const real_t distance = Geometry2D::get_closest_point_to_segment(p_pixel, edge).distance_squared_to(p_pixel);
			if (distance < threshold) {
				threshold = distance;
				best = segment;
			}
		}
	}
	return best;
}

EditorPlugin::AfterGUIInput CrimsonLandscapeSplineEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!is_editing(terrain) || !p_camera) {
		return AFTER_GUI_INPUT_PASS;
	}
	update_overlays();
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && key->get_keycode() == Key::ESCAPE) {
		if (tangent_segment_id.is_valid()) {
			_finish_tangent(true);
			return AFTER_GUI_INPUT_STOP;
		}
		edit_button->set_pressed(false);
		return AFTER_GUI_INPUT_STOP;
	}
	if (key.is_valid() && key->is_pressed() && !key->is_echo() && !tangent_segment_id.is_valid()) {
		if (CrimsonLandscapeSpline *graph = find_spline(terrain)) {
			bool handled = false;
			switch (key->get_keycode()) {
				case Key::KEY_DELETE:
					if (!key->is_ctrl_pressed() && !key->is_alt_pressed() && !key->is_meta_pressed() && _delete_selection(graph)) {
						get_viewport()->set_input_as_handled();
						return AFTER_GUI_INPUT_STOP;
					}
					break;
				case Key::A: handled = key->is_ctrl_pressed() && _select_connected(graph); break;
				case Key::END: handled = _snap_to_ground(graph); break;
				case Key::F4: handled = key->get_keycode_with_modifiers() == Key::F4 && _show_spline_properties(graph); break;
				case Key::F: handled = _flip_selected_segments(graph); break;
				case Key::R: handled = _auto_rotate(graph); break;
				case Key::T: handled = _auto_flip_tangents(graph); break;
				default: break;
			}
			if (handled) {
				return AFTER_GUI_INPUT_STOP;
			}
		}
	}
	const Ref<InputEventMouseButton> mouse = p_event;
	if (tangent_segment_id.is_valid()) {
		const Ref<InputEventMouseMotion> motion = p_event;
		if (motion.is_valid()) {
			_update_tangent(p_camera, motion->get_position());
			return AFTER_GUI_INPUT_STOP;
		}
		if (mouse.is_valid() && !mouse->is_pressed() && mouse->get_button_index() == MouseButton::LEFT) {
			_finish_tangent();
			return AFTER_GUI_INPUT_STOP;
		}
	}
	if (mouse.is_null() || !mouse->is_pressed() || mouse->get_button_index() != MouseButton::LEFT || mouse->is_alt_pressed()) {
		return AFTER_GUI_INPUT_PASS;
	}
	CrimsonLandscapeSpline *graph = find_spline(terrain);
	if (graph) {
		if (!mouse->is_ctrl_pressed() && !mouse->is_shift_pressed() && _begin_tangent(graph, p_camera, mouse->get_position())) {
			return AFTER_GUI_INPUT_STOP;
		}
		if (CrimsonLandscapeSplinePoint *point = _pick_point(graph, p_camera, mouse->get_position())) {
			if (mouse->is_ctrl_pressed()) {
				_connect(graph, point);
			} else {
				if (selected_points(graph).has(point) && !mouse->is_shift_pressed()) {
					return AFTER_GUI_INPUT_PASS;
				}
				_select(point, mouse->is_shift_pressed());
			}
			return AFTER_GUI_INPUT_STOP;
		}
		if (CrimsonLandscapeSplineSegment *segment = _pick_segment(graph, p_camera, mouse->get_position())) {
			if (mouse->is_ctrl_pressed()) {
				Vector3 hit;
				const Vector2 at = mouse->get_position();
				if (terrain->raycast_height_editor(p_camera->project_ray_origin(at), p_camera->project_ray_normal(at), hit, false)) {
					_split(graph, segment, hit);
				}
			} else {
				_select(segment, mouse->is_shift_pressed());
			}
			return AFTER_GUI_INPUT_STOP;
		}
	}
	if (mouse->is_ctrl_pressed()) {
		Vector3 hit;
		const Vector2 at = mouse->get_position();
		if (terrain->raycast_height_editor(p_camera->project_ray_origin(at), p_camera->project_ray_normal(at), hit, false)) {
			_append(terrain, graph, hit);
			return AFTER_GUI_INPUT_STOP;
		}
	}
	return AFTER_GUI_INPUT_PASS;
}

void CrimsonLandscapeSplineEditorPlugin::forward_3d_force_draw_over_viewport(Control *p_overlay) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!is_editing(terrain)) {
		return;
	}
	CrimsonLandscapeSpline *graph = find_spline(terrain);
	if (!graph) {
		return;
	}
	Node3DEditor *editor = Node3DEditor::get_singleton();
	Camera3D *camera = nullptr;
	for (unsigned int i = 0; i < Node3DEditor::VIEWPORTS_COUNT; ++i) {
		Node3DEditorViewport *view = editor->get_editor_viewport(i);
		if (view->get_surface() == p_overlay) {
			camera = view->get_camera_3d();
			break;
		}
	}
	if (!camera) {
		return;
	}
	const auto draw_segment = [&](const Vector3 &p_from, const Vector3 &p_to, const Color &p_color, real_t p_width) {
		const Vector3 a = graph->to_global(p_from);
		const Vector3 b = graph->to_global(p_to);
		if (!camera->is_position_behind(a) && !camera->is_position_behind(b)) {
			p_overlay->draw_line(camera->unproject_position(a), camera->unproject_position(b), p_color, p_width, true);
		}
	};
	const TypedArray<CrimsonLandscapeSplineSegment> links = graph->get_segments();
	const auto &selection = EditorNode::get_singleton()->get_editor_selection()->get_selection();
	for (int i = 0; i < links.size(); ++i) {
		CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(links[i]);
		const Vector<CrimsonLandscapeSpline::Section> sections = graph->evaluate_segment(segment);
		const Color center = selection.has(segment->get_instance_id()) ? Color(1.0, 0.81, 0.42) : Color(0.40, 0.86, 1.0);
		for (int j = 1; j < sections.size(); ++j) {
			const auto &a = sections[j - 1];
			const auto &b = sections[j];
			draw_segment(a.center, b.center, center, 2.0);
			for (int edge = 0; edge < 4; ++edge) {
				const Color color = edge == 0 || edge == 3 ? Color(0.36, 0.60, 0.78, 0.65) : Color(0.72, 0.94, 1.0, 0.85);
				draw_segment(a.height_edges[edge], b.height_edges[edge], color, 1.0);
			}
		}
	}
	const TypedArray<CrimsonLandscapeSplinePoint> points = graph->get_control_points();
	for (int i = 0; i < points.size(); ++i) {
		CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(points[i]);
		const Vector3 at = point->get_global_position();
		if (!camera->is_position_behind(at)) {
			const Color color = selection.has(point->get_instance_id()) ? Color(1.0, 0.80, 0.34) : Color(0.53, 0.84, 1.0);
			p_overlay->draw_circle(camera->unproject_position(at), 5.0, color, true, -1, true);
		}
	}
	visit_tangent_handles(graph, camera, [&](CrimsonLandscapeSplineSegment *p_segment, int p_end, const CrimsonLandscapeSplinePoint *, const Vector3 &, const Vector3 &p_at) {
		const Vector3 origin = graph->to_global(p_segment->get_connection_transform(p_end).origin);
		const Vector2 handle = camera->unproject_position(p_at);
		const Color color = tangent_segment_id == p_segment->get_instance_id() && tangent_end == p_end ? Color(1, 0.81, 0.34) : Color(0.96, 0.96, 0.96);
		if (!camera->is_position_behind(origin)) {
			p_overlay->draw_line(camera->unproject_position(origin), handle, color, 1.0, true);
		}
		p_overlay->draw_circle(handle, 5.0, color, true, -1, true);
	});
}

#endif // TOOLS_ENABLED
