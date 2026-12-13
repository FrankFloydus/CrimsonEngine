#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_fit.h"
#include "cave_graph.h"
#include "cave_node.h"
#include "cave_sculpt.h"
#include "cave_section.h"
#include "cave_shelf.h"
#include "cave_waypoint_edit.h"
#include "cave_workshop.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/accept_dialog.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_file_dialog.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/shortcut.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

const Vector3 up(0.0, 1.0, 0.0);
const Color tunnel_color(0.57, 0.83, 0.87);
const Color stair_color(1.0, 0.70, 0.32);
const Color chamber_color(0.69, 0.74, 0.96);
const Color module_color(0.91, 0.67, 0.70);
const Color entry_color(0.48, 0.91, 0.69);
const Color selection_color(1.0, 0.94, 0.66);
const Color active_waypoint_color(1.0, 0.48, 0.12);
const Color warning_color(1.0, 0.34, 0.23);
constexpr real_t guide_lift = 0.14;
constexpr real_t point_hit_radius = 17;
constexpr real_t segment_hit_radius = 9;
constexpr real_t minimum_run = 0.45;
constexpr real_t minimum_stair_rise = 0.12;

constexpr const char *placement_preview_shader = R"(
shader_type spatial;
render_mode unshaded, blend_mix, depth_draw_never, cull_back;
uniform vec4 guide_color : source_color = vec4(0.55, 0.80, 0.72, 0.50);
void fragment() {
	float silhouette = 1.0 - abs(dot(normalize(NORMAL), normalize(VIEW)));
	ALBEDO = guide_color.rgb;
	ALPHA = guide_color.a * smoothstep(0.65, 0.93, silhouette);
}
)";

Cave *first_cave(Node *root) {
	if (!root) {
		return nullptr;
	}
	if (auto *cave = Object::cast_to<Cave>(root)) {
		return cave;
	}
	for (int i = 0; i < root->get_child_count(); ++i) {
		if (Cave *cave = first_cave(root->get_child(i))) {
			return cave;
		}
	}
	return nullptr;
}

bool cave_entity(Node *node) {
	return Object::cast_to<CaveSculpt>(node) || Object::cast_to<CaveFit>(node) ||
			Object::cast_to<CaveSection>(node) || Object::cast_to<CaveShelf>(node);
}

constexpr const char *waypoint_shader = R"(
shader_type spatial;
render_mode unshaded, fog_disabled, depth_draw_never, cull_disabled;
varying vec3 marker_color;

void vertex() {
	vec4 center = PROJECTION_MATRIX * MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
	float radius = mix(5.5, 7.0, COLOR.a);
	POSITION = center;
	POSITION.xy += (UV * 2.0 - 1.0) * (2.0 * radius / VIEWPORT_SIZE) * center.w;
	marker_color = COLOR.rgb;
}

void fragment() {
	float edge = length(UV * 2.0 - 1.0);
	ALBEDO = mix(marker_color, vec3(0.025, 0.035, 0.045), smoothstep(0.65, 0.82, edge));
	ALPHA = 1.0 - smoothstep(0.84, 1.0, edge);
}
)";

Color route_color(int p_mode) {
	switch (p_mode) {
		case cave::STAIRS: return stair_color;
		case cave::CHAMBER: return chamber_color;
		case cave::SCENE: return module_color;
		default: return tunnel_color;
	}
}

Vector2 xz(const Vector3 &p_position) {
	return Vector2(p_position.x, p_position.z);
}

int64_t segment_key(int p_passage, int p_segment) {
	return int64_t(p_passage) * 4294967296LL + int64_t(p_segment);
}

real_t segment_fraction(const Vector2 &p_point, const Vector2 &p_start, const Vector2 &p_end) {
	const Vector2 segment = p_end - p_start;
	const real_t length_squared = segment.length_squared();
	return length_squared > 0.00001 ?
			std::clamp((p_point - p_start).dot(segment) / length_squared, real_t(0), real_t(1)) : real_t(0);
}

bool module_socket(const TypedArray<Dictionary> &p_passages, const String &p_id) {
	for (int index = 0; index < p_passages.size(); ++index) {
		const Dictionary passage = p_passages[index];
		if (int(passage.get("mode", 0)) == cave::SCENE && PackedStringArray(passage.get("points", PackedStringArray())).has(p_id)) {
			return true;
		}
	}
	return false;
}

bool point_profile_supported(const TypedArray<Dictionary> &p_passages, const String &p_id) {
	if (module_socket(p_passages, p_id)) {
		return false;
	}
	for (int index = 0; index < p_passages.size(); ++index) {
		const Dictionary passage = p_passages[index];
		const int mode = passage.get("mode", 0);
		if ((mode == cave::TUNNEL || mode == cave::CHAMBER) &&
				PackedStringArray(passage.get("points", PackedStringArray())).has(p_id)) {
			return true;
		}
	}
	return false;
}

bool entry_supported(const TypedArray<Dictionary> &p_passages, const String &p_id) {
	int connections = 0;
	for (int index = 0; index < p_passages.size(); ++index) {
		const Dictionary passage = p_passages[index];
		const PackedStringArray route = passage.get("points", PackedStringArray());
		const int occurrence = route.find(p_id);
		if (occurrence >= 0 &&
				(int(passage.get("mode", 0)) == cave::SCENE ||
						(occurrence != 0 && occurrence != route.size() - 1) ||
						route.find(p_id, occurrence + 1) >= 0 || ++connections > 1)) {
			return false;
		}
	}
	return true;
}

Vector2 point_profile(const TypedArray<Dictionary> &p_points, const TypedArray<Dictionary> &p_passages, const String &p_id) {
	if (!module_socket(p_passages, p_id)) {
		for (int index = 0; index < p_points.size(); ++index) {
			const Dictionary point = p_points[index];
			if (point.get("id", String()) == p_id) {
				return Vector2(point.get("width_scale", 1.0), point.get("ceiling_scale", 1.0));
			}
		}
	}
	return Vector2(1.0, 1.0);
}

Dictionary graph_positions(const TypedArray<Dictionary> &p_points) {
	Dictionary positions;
	for (int index = 0; index < p_points.size(); ++index) {
		const Dictionary point = p_points[index];
		positions[point.get("id", String())] = point.get("position", Vector3());
	}
	return positions;
}

void add_line(const Ref<ImmediateMesh> &p_mesh, const Vector3 &p_start, const Vector3 &p_end, const Color &p_color) {
	p_mesh->surface_set_color(p_color);
	p_mesh->surface_add_vertex(p_start);
	p_mesh->surface_set_color(p_color);
	p_mesh->surface_add_vertex(p_end);
}

bool planar_hit(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_height, Vector3 &r_hit) {
	if (std::abs(p_direction.y) < 0.0001) {
		return false;
	}
	const real_t distance = (p_height - p_origin.y) / p_direction.y;
	if (distance < 0.0) {
		return false;
	}
	r_hit = p_origin + p_direction * distance;
	return true;
}

real_t triangle_hit(const Vector3 &p_origin, const Vector3 &p_direction,
		const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c) {
	const Vector3 first = p_b - p_a;
	const Vector3 second = p_c - p_a;
	const Vector3 cross = p_direction.cross(second);
	const real_t determinant = first.dot(cross);
	if (std::abs(determinant) < 0.000001) {
		return -1.0;
	}
	const Vector3 relative = p_origin - p_a;
	const real_t u = relative.dot(cross) / determinant;
	const Vector3 perpendicular = relative.cross(first);
	const real_t v = p_direction.dot(perpendicular) / determinant;
	if (u < 0.0 || v < 0.0 || u + v > 1.0) {
		return -1.0;
	}
	return second.dot(perpendicular) / determinant;
}

Rect2 graph_bounds(const TypedArray<Dictionary> &p_points) {
	Rect2 bounds;
	for (int index = 0; index < p_points.size(); ++index) {
		const Dictionary point = p_points[index];
		const Vector2 at = xz(point.get("position", Vector3()));
		bounds = index == 0 ? Rect2(at, Vector2()) : bounds.expand(at);
	}
	return bounds.grow(1.3);
}

Ref<CaveGraph> copy_graph(const Ref<CaveGraph> &p_graph) {
	Ref<CaveGraph> copy;
	copy.instantiate();
	if (p_graph.is_valid()) {
		copy->set_points(TypedArray<Dictionary>(p_graph->get_points().duplicate(true)));
		copy->set_passages(TypedArray<Dictionary>(p_graph->get_passages().duplicate(true)));
		copy->set_rock_edits(TypedArray<Dictionary>(p_graph->get_rock_edits().duplicate(true)));
	}
	return copy;
}

} // namespace

CaveEditor::~CaveEditor() = default;

void CaveEditor::_bind_methods() {}

String CaveEditor::_get_plugin_name() const {
	return "Cave Authoring";
}

void CaveEditor::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE) {
		_setup();
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		_teardown();
	} else if (p_what == NOTIFICATION_PROCESS) {
		_poll_local_cutaway();
		_update_stock_selection_bounds();
		if (tool == SELECT) {
			Camera3D *camera = _marker_camera();
			_update_entity_markers(camera);
			_update_shape_handles(camera);
		}
		if (tool == SELECT || tool == SECTION) {
			volume_update_delay -= get_process_delta_time();
			if (volume_update_delay <= 0.0) {
				_update_volume_guides();
				volume_update_delay = 1.0 / 30.0;
			}
		}
	}
}

void CaveEditor::_setup() {
	set_input_event_forwarding_always_enabled();
	set_process_shortcut_input(true);
	EditorInterface *editor = EditorInterface::get_singleton();
	if (editor == nullptr) {
		return;
	}
	toolbar = memnew(CaveEditorUI);
	toolbar->attach_to_editor(this);
	toolbar->connect("tool_requested", callable_mp(this, &CaveEditor::_request_tool));
	toolbar->connect("generate_requested", callable_mp(this, &CaveEditor::_rebuild));
	toolbar->connect("live_changed", callable_mp(this, &CaveEditor::_set_live));
	toolbar->connect("cutaway_changed", callable_mp(this, &CaveEditor::_set_cutaway));
	toolbar->connect("action_requested", callable_mp(this, &CaveEditor::_run_action));
	toolbar->connect("local_cutaway_distance_changed", callable_mp(this, &CaveEditor::_set_local_cutaway_distance));
	sculpt_inspector.instantiate();
	add_inspector_plugin(sculpt_inspector);
	waypoint_inspector.instantiate();
	add_inspector_plugin(waypoint_inspector);
	scene_module_picker = memnew(EditorFileDialog);
	scene_module_picker->set_title("Attach Cave Scene Module");
	scene_module_picker->set_access(EditorFileDialog::ACCESS_RESOURCES);
	scene_module_picker->set_file_mode(EditorFileDialog::FILE_MODE_OPEN_FILE);
	scene_module_picker->add_filter("*.tscn,*.scn", "Godot scenes");
	scene_module_picker->hide();
	scene_module_picker->connect("file_selected", callable_mp(this, &CaveEditor::_attach_module_file));
	add_child(scene_module_picker);

	editor->get_selection()->connect("selection_changed", callable_mp(this, &CaveEditor::_selection_changed));
	if (Control *host = cave_workspace_tools(this)) {
		host->connect("visibility_changed", callable_mp(this, &CaveEditor::_selection_changed), CONNECT_DEFERRED);
	}
	connect("scene_changed", callable_mp(this, &CaveEditor::_scene_changed));
	get_undo_redo()->connect("history_changed", callable_mp(this, &CaveEditor::_history_changed));
	get_undo_redo()->connect("version_changed", callable_mp(this, &CaveEditor::_history_changed));
	callable_mp(this, &CaveEditor::_selection_changed).call_deferred();
}

void CaveEditor::_teardown() {
	_restore_stock_selection_bounds();
	_set_context(nullptr, nullptr);
	EditorInterface *editor = EditorInterface::get_singleton();
	if (editor != nullptr && toolbar != nullptr) {
		editor->get_selection()->disconnect("selection_changed", callable_mp(this, &CaveEditor::_selection_changed));
		if (Control *host = cave_workspace_tools(this)) {
			host->disconnect("visibility_changed", callable_mp(this, &CaveEditor::_selection_changed));
		}
		disconnect("scene_changed", callable_mp(this, &CaveEditor::_scene_changed));
		get_undo_redo()->disconnect("history_changed", callable_mp(this, &CaveEditor::_history_changed));
		get_undo_redo()->disconnect("version_changed", callable_mp(this, &CaveEditor::_history_changed));
	}
	if (sculpt_inspector.is_valid()) {
		remove_inspector_plugin(sculpt_inspector);
		sculpt_inspector.unref();
	}
	if (waypoint_inspector.is_valid()) {
		remove_inspector_plugin(waypoint_inspector);
		waypoint_inspector.unref();
	}
	if (graph_dock != nullptr) {
		remove_control_from_docks(graph_dock);
		graph_dock->queue_free();
		graph_dock = nullptr;
		graph_map = nullptr;
	}
	if (scene_module_picker != nullptr) {
		scene_module_picker->queue_free();
		scene_module_picker = nullptr;
	}
	if (bake_picker != nullptr) {
		bake_picker->queue_free();
		bake_picker = nullptr;
	}
	if (volume_settings_dialog != nullptr) {
		volume_settings_dialog->queue_free();
		volume_settings_dialog = nullptr;
	}
	if (toolbar != nullptr) {
		toolbar->detach_from_editor(this);
		toolbar->queue_free();
		toolbar = nullptr;
	}
}

Cave *CaveEditor::_cave_for(Object *p_object) {
	for (auto *node = Object::cast_to<Node3D>(p_object) ? Object::cast_to<Node>(p_object) : nullptr;
			node; node = node->get_parent()) {
		if (auto *cave = Object::cast_to<Cave>(node)) {
			return cave;
		}
	}
	return nullptr;
}

bool CaveEditor::_in_edited_scene(Node *p_node) const {
	EditorInterface *editor = EditorInterface::get_singleton();
	Node *root = editor != nullptr ? editor->get_edited_scene_root() : nullptr;
	return root != nullptr && p_node != nullptr && (p_node == root || root->is_ancestor_of(p_node));
}

bool CaveEditor::_handles(Object *p_object) const {
	return _in_edited_scene(_cave_for(p_object));
}

void CaveEditor::_edit(Object *p_object) {
	Cave *cave = _cave_for(p_object);
	const Control *host = cave_workspace_tools(this);
	if ((!host || host->is_visible()) && _in_edited_scene(cave)) {
		_set_context(cave, Object::cast_to<Node>(p_object));
	} else {
		_selection_changed();
	}
}

void CaveEditor::_make_visible(bool) {
	// The cave remains pickable when the editor switches the Inspector to another plugin.
	callable_mp(this, &CaveEditor::_selection_changed).call_deferred();
}

void CaveEditor::_selection_changed() {
	EditorInterface *editor = EditorInterface::get_singleton();
	if (editor == nullptr || toolbar == nullptr) {
		return;
	}
	const Control *host = cave_workspace_tools(this);
	if (host && !host->is_visible()) {
		_restore_stock_selection_bounds();
		_set_context(nullptr, nullptr);
		return;
	}
	const TypedArray<Node> nodes = editor->get_selection()->get_selected_nodes();
	_sync_stock_selection_bounds(nodes);
	Node *target = nodes.is_empty() ? nullptr : Object::cast_to<Node>(nodes[0]);
	for (Node *parent = target; parent && !Object::cast_to<Cave>(parent); parent = parent->get_parent()) {
		if (Object::cast_to<CaveWorkshop>(parent)) {
			_set_context(nullptr, nullptr);
			return;
		}
	}
	if (nodes.size() == 1) {
		Cave *cave = _cave_for(target);
		if (_in_edited_scene(cave)) {
			_set_context(cave, target);
			return;
		}
	}
	Cave *cave = host ? Object::cast_to<Cave>(cave_workspace_selected_cave(host)) : _cave();
	if (!host && !_in_edited_scene(cave)) {
		cave = first_cave(editor->get_edited_scene_root());
	}
	if (!_in_edited_scene(cave)) {
		cave = nullptr;
	}
	_set_context(cave, cave && target != cave ? target : nullptr);
}

void CaveEditor::_scene_changed(Node *) {
	_restore_stock_selection_bounds();
	_set_context(nullptr, nullptr);
	callable_mp(this, &CaveEditor::_selection_changed).call_deferred();
}

void CaveEditor::_history_changed() {
	if (Cave *cave = _cave()) {
		const TypedArray<Node> children = cave->get_children(true);
		for (int i = 0; i < children.size(); ++i) {
			if (auto *point = Object::cast_to<CaveWaypointEdit>(children[i])) {
				point->flush_transform();
			}
		}
	}
	_watch_graph();
	_graph_changed();
}

Cave *CaveEditor::_cave() const {
	return Object::cast_to<Cave>(ObjectDB::get_instance(cave_instance));
}

Node *CaveEditor::_target() const {
	return Object::cast_to<Node>(ObjectDB::get_instance(target_instance));
}

bool CaveEditor::_route_context() const {
	return cave_instance != 0 && (target_instance == 0 || target_instance == cave_instance ||
			Object::cast_to<CaveWaypointEdit>(_target()) || tool == DRAW || tool == INSERT ||
			tool == SECTION || tool == WALK_ROUTE);
}

Camera3D *CaveEditor::_marker_camera() const {
	if (auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(last_camera))) {
		return camera;
	}
	if (EditorInterface *editor = EditorInterface::get_singleton()) {
		if (SubViewport *viewport = editor->get_editor_viewport_3d(0)) {
			return viewport->get_camera_3d();
		}
	}
	return nullptr;
}

BaseButton *CaveEditor::_stock_tool_button(uint64_t &stored, const StringName &shortcut_name) const {
	if (auto *cached = Object::cast_to<BaseButton>(ObjectDB::get_instance(stored))) {
		return cached;
	}
	EditorInterface *editor = EditorInterface::get_singleton();
	Node *spatial = editor ? editor->get_editor_viewport_3d(0) : nullptr;
	while (spatial && !spatial->is_class("Node3DEditor")) {
		spatial = spatial->get_parent();
	}
	EditorSettings *settings = editor ? editor->get_editor_settings().ptr() : nullptr;
	if (!spatial || !settings || !settings->has_method("get_shortcut")) {
		return nullptr;
	}
	const Ref<Shortcut> shortcut = settings->call("get_shortcut", shortcut_name);
	if (shortcut.is_null()) {
		return nullptr;
	}
	// Match the editor's shortcut resource so labels and shortcut remapping don't matter.
	const TypedArray<Node> buttons = spatial->find_children("*", "BaseButton", true, false);
	for (int i = 0; i < buttons.size(); ++i) {
		if (auto *button = Object::cast_to<BaseButton>(buttons[i]); button && button->get_shortcut() == shortcut) {
			stored = button->get_instance_id();
			return button;
		}
	}
	return nullptr;
}

void CaveEditor::_use_stock_select(bool force) {
	auto *select = _stock_tool_button(stock_select_button, "spatial_editor/tool_select");
	auto *transform = _stock_tool_button(stock_transform_button, "spatial_editor/tool_transform");
	if (select && !select->is_pressed() && (force || (transform && transform->is_pressed()))) {
		select->emit_signal("pressed");
	}
}

void CaveEditor::_focus_route() {
	if (!_route_context() || Object::cast_to<CaveWaypointEdit>(_target())) {
		Cave *cave = _cave();
		EditorInterface::get_singleton()->get_selection()->clear();
		_set_context(cave, nullptr);
	}
	_use_stock_select(true);
}

MeshInstance3D *CaveEditor::_guide() const {
	return Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(guide_instance));
}

MeshInstance3D *CaveEditor::_ghost() const {
	return Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(ghost_instance));
}

void CaveEditor::_set_context(Cave *p_cave, Node *p_target) {
	const uint64_t next_cave = p_cave != nullptr ? p_cave->get_instance_id() : 0;
	const uint64_t next_target = p_target != nullptr ? p_target->get_instance_id() : 0;
	if (next_cave == cave_instance && next_target == target_instance) {
		return;
	}
	if (next_cave != cave_instance) {
		_clear_local_cutaway();
		_clear_entity_markers();
		_clear_volume_guides();
		_clear_ghost();
		_clear_clearance();
		_clear_shelf();
		_clear_walk();
		_clear_section_placement();
		tool = SELECT;
		draft_from = String();
		draft_passage = String();
		if (Cave *old_cave = _cave()) {
			old_cave->set_authoring_active(false);
			old_cave->disconnect("preview_finished", callable_mp(this, &CaveEditor::_preview_finished));
		}
		_clear_guide();
		selected_point = String();
		selected_passage = String();
		selected_segment = -1;
		last_camera = 0;
		scene_anchor = String();
		_fit_map();
		if (scene_module_picker != nullptr) {
			scene_module_picker->hide();
		}
		if (bake_picker != nullptr) {
			bake_picker->hide();
			bake_source = 0;
		}
	}
	map_panning = false;
	_finish_point_profile_drag(false);
	_clear_point_profile_guide();
	_clear_shape_handles();
	_finish_section_drag(false);
	_clear_section_guide();
	section_handles_visible = Object::cast_to<CaveSection>(p_target) != nullptr;
	if (tool == SELECT && Object::cast_to<CaveWaypointEdit>(_target())) {
		selected_point = String();
	}
	if (auto *old_section = Object::cast_to<CaveSection>(_target())) {
		old_section->disconnect("section_changed", callable_mp(this, &CaveEditor::_show_section_guide));
	}
	cave_instance = next_cave;
	target_instance = next_target;
	if (const auto *point = Object::cast_to<CaveWaypointEdit>(p_target)) {
		selected_point = point->get_waypoint_id();
		selected_passage = String();
		selected_segment = -1;
	} else if (p_target && p_target == p_cave) {
		selected_passage = String();
		selected_segment = -1;
	}
	if (auto *section = Object::cast_to<CaveSection>(p_target)) {
		section->connect("section_changed", callable_mp(this, &CaveEditor::_show_section_guide));
	}
	drag = PointDrag();
	if (p_cave != nullptr) {
		p_cave->set_authoring_active(true);
		if (Camera3D *camera = _marker_camera()) {
			p_cave->set_preview_camera(camera->get_global_transform());
		}
		if (!p_cave->is_connected("preview_finished", callable_mp(this, &CaveEditor::_preview_finished))) {
			p_cave->connect("preview_finished", callable_mp(this, &CaveEditor::_preview_finished));
		}
	}
	_watch_graph();
	_graph_changed();
	_update_toolbar();
	_show_section_guide();
	if (p_target && (p_target == p_cave || cave_entity(p_target))) {
		_use_stock_select();
	}
	set_process(p_cave != nullptr);
	if (tool == SELECT) {
		_update_entity_markers(_marker_camera());
		_update_shape_handles(_marker_camera());
	}
	_update_volume_guides();
	if (toolbar != nullptr && tool == SELECT) {
		const auto *sculpt = Object::cast_to<CaveSculpt>(p_target);
		const bool shape_grips = sculpt && (sculpt->get_shape() == cave::BOULDER || sculpt->get_shape() == cave::PILLAR);
		toolbar->set_status(shape_grips ? "Drag the shape grips. W, E, and R transform the object." : "");
	}
}

void CaveEditor::_watch_graph() {
	Cave *cave = _cave();
	const Ref<CaveGraph> graph = cave != nullptr ? cave->get_graph() : Ref<CaveGraph>();
	if (graph == watched_graph) {
		return;
	}
	if (watched_graph.is_valid()) {
		watched_graph->disconnect("changed", callable_mp(this, &CaveEditor::_graph_changed));
	}
	watched_graph = graph;
	if (watched_graph.is_valid()) {
		watched_graph->connect("changed", callable_mp(this, &CaveEditor::_graph_changed));
	}
}

void CaveEditor::_graph_changed() {
	segment_issues.clear();
	if (watched_graph.is_null()) {
		selected_point = String();
		selected_passage = String();
		selected_segment = -1;
	} else {
		if (watched_graph->has_method("get_segment_issues")) {
			const Array issues = watched_graph->call("get_segment_issues");
			for (int index = 0; index < issues.size(); ++index) {
				const Dictionary issue = issues[index];
				segment_issues[segment_key(issue.get("passage_index", -1), issue.get("segment_index", -1))] = issue;
			}
		}
		if (_find(watched_graph->get_points(), selected_point) < 0) {
			selected_point = String();
		}
		if (_find(watched_graph->get_passages(), selected_passage) < 0) {
			selected_passage = String();
			selected_segment = -1;
		}
	}
	_sync_waypoints();
	_update_guide();
	_sync_graph_dock();
	_update_toolbar();
	_show_section_guide();
	_refresh_local_cutaway();
}

void CaveEditor::_update_toolbar() {
	if (toolbar == nullptr) {
		return;
	}
	Cave *cave = _cave();
	Node *target = _target();
	toolbar->set_context(cave != nullptr, !_route_context(), tool);
	toolbar->set_live_preview(cave != nullptr && cave->is_live_preview());
	toolbar->set_cutaway_available(cave != nullptr);
	toolbar->set_cutaway(cave != nullptr && cave->get_cutaway());
	int actions = 0;
	if (cave) {
		actions |= (1 << CaveEditorUI::ROCK_SHELF) | (1 << CaveEditorUI::VOLUME_DISPLAY);
		if (_route_context()) {
			if (watched_graph.is_valid() && !watched_graph->get_passages().is_empty()) {
				actions |= (1 << CaveEditorUI::EDIT_SECTION) | (1 << CaveEditorUI::WALK_ROUTE) |
						(1 << CaveEditorUI::BAKE_TO_SCENE);
			}
			if (!selected_passage.is_empty()) {
				actions |= 1 << CaveEditorUI::LOCAL_CUTAWAY;
			}
		} else if (_cave_for(target) == cave && Object::cast_to<CaveSection>(target)) {
			actions |= 1 << CaveEditorUI::EDIT_SECTION;
		} else if (_cave_for(target) == cave && Object::cast_to<Node3D>(target) && target->get_owner() &&
				!Object::cast_to<CaveSculpt>(target) && !Object::cast_to<CaveFit>(target) &&
				!Object::cast_to<CaveSection>(target) && !Object::cast_to<CaveShelf>(target)) {
			actions |= 1 << CaveEditorUI::FIT_TO_SCENE;
		}
	}
	toolbar->set_actions_context(actions, _local_cutaway_active(), _local_cutaway_distance());
	int active_action = -1;
	if (tool == SHELF) {
		active_action = CaveEditorUI::ROCK_SHELF;
	} else if (tool == SECTION) {
		active_action = CaveEditorUI::EDIT_SECTION;
	} else if (tool == WALK_ROUTE) {
		active_action = CaveEditorUI::WALK_ROUTE;
	}
	toolbar->set_active_action(active_action);
}

void CaveEditor::_preview_finished(bool ok, const String &p_status) {
	if (toolbar != nullptr && tool == SELECT) {
		toolbar->set_status(p_status);
	}
	_update_guide();
	_show_section_guide();
	if (tool == SELECT) {
		_update_entity_markers(_marker_camera());
	}
	if (tool == SELECT || tool == SECTION) {
		_update_volume_guides();
	}
	_walk_ready(ok);
	_refresh_local_cutaway();
	if (graph_map != nullptr) {
		graph_map->queue_redraw();
	}
}

void CaveEditor::_request_tool(int p_tool) {
	if (tool != SELECT) {
		_update_toolbar();
		return;
	}
	_change_tool(p_tool);
}

void CaveEditor::_change_tool(int p_tool) {
	Cave *cave = _cave();
	if (cave == nullptr || p_tool < SELECT || p_tool > WALK_ROUTE) {
		return;
	}
	_finish_point_profile_drag(false);
	_clear_shape_handles();
	_clear_section_placement();
	const Tool previous = tool;
	tool = static_cast<Tool>(p_tool);
	if (tool != SHELF) {
		_clear_shelf();
	}
	if (tool != WALK_ROUTE) {
		_clear_walk();
	}
	_finish_section_drag(false);
	drag = PointDrag();
	draft_from = tool == DRAW ? selected_point : String();
	draft_passage = String();
	_clear_ghost();
	_clear_clearance();
	if (tool >= CARVE && tool <= DOORWAY) {
		if (auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(last_camera))) {
			_update_ghost(camera, last_cursor);
		}
	}
	_update_guide();
	_update_toolbar();
	_show_section_guide();
	if (tool == SELECT) {
		_update_entity_markers(_marker_camera());
		_update_shape_handles(_marker_camera());
	} else {
		_clear_entity_markers();
	}
	_update_volume_guides();
	if (toolbar != nullptr) {
		switch (tool) {
			case DRAW: {
				const TypedArray<Dictionary> points = watched_graph.is_valid() ?
						watched_graph->get_points() : TypedArray<Dictionary>();
				const int from = _find(points, draft_from);
				if (from >= 0) {
					const String title = Dictionary(points[from]).get("title", draft_from);
					toolbar->set_status("Drawing from " + title + ". Use Top view to draw level. Esc finishes.");
				} else {
					toolbar->set_status(points.is_empty() ? "Click to place Entry. Esc finishes." :
														 "Click a waypoint to start a passage. Esc finishes.");
				}
				break;
			}
			case INSERT:
				toolbar->set_status("Click a route segment to insert a waypoint. Esc to finish.");
				break;
			case SHELF:
				toolbar->set_status("Drag across a cave wall to draw a shelf. Esc to finish.");
				break;
			case SECTION:
				toolbar->set_status("Hover the cave surface and click to add a section. Esc to finish.");
				break;
			case WALK_ROUTE:
				toolbar->set_status("Choose two waypoints. Esc to finish.");
				break;
			case SELECT:
				_use_stock_select(true);
				toolbar->set_status(String());
				break;
			default:
				toolbar->set_status(tool == CLEARANCE ? "Hover to check clearance. Esc to finish." :
						"Click to place. Esc to finish.");
				break;
		}
	}
	if (tool == SELECT && (previous == DRAW || previous == INSERT)) {
		_inspect_waypoint(selected_point);
	}
}

void CaveEditor::_set_live(bool p_enabled) {
	if (Cave *cave = _cave()) {
		cave->set_live_preview(p_enabled);
	}
}

void CaveEditor::_set_cutaway(bool p_enabled) {
	if (Cave *cave = _cave()) {
		cave->set_cutaway(p_enabled);
		_refresh_local_cutaway();
	}
}

void CaveEditor::_run_action(int action) {
	if (tool != SELECT && action != CaveEditorUI::VOLUME_DISPLAY && action != CaveEditorUI::LOCAL_CUTAWAY) {
		_update_toolbar();
		return;
	}
	switch (action) {
		case CaveEditorUI::ROCK_SHELF: _change_tool(SHELF); break;
		case CaveEditorUI::EDIT_SECTION:
			_change_tool(SECTION);
			break;
		case CaveEditorUI::WALK_ROUTE: _change_tool(WALK_ROUTE); break;
		case CaveEditorUI::LOCAL_CUTAWAY: _toggle_local_cutaway(); break;
		case CaveEditorUI::FIT_TO_SCENE: _fit_selected_scene(); break;
		case CaveEditorUI::BAKE_TO_SCENE: _open_bake_picker(); break;
		case CaveEditorUI::VOLUME_DISPLAY: _open_volume_settings(); break;
	}
}

void CaveEditor::_rebuild() {
	if (Cave *cave = _cave()) {
		cave->request_preview(true);
	}
}

CaveEditor::Ray CaveEditor::_local_ray(const Cave *p_cave, const Camera3D *p_camera, const Vector2 &p_screen) {
	const Transform3D inverse = p_cave->get_global_transform().affine_inverse();
	return { inverse.xform(p_camera->project_ray_origin(p_screen)),
		inverse.basis.xform(p_camera->project_ray_normal(p_screen)).normalized() };
}

bool CaveEditor::_visible_at(Cave *p_cave, Camera3D *p_camera, const Vector3 &p_at) {
	const Vector3 world = p_cave->to_global(p_at);
	if (p_camera->is_position_behind(world)) {
		return false;
	}
	const Ray ray = _local_ray(p_cave, p_camera, p_camera->unproject_position(world));
	const Dictionary surface = p_cave->pick_surface(ray.origin, ray.direction);
	if (surface.is_empty()) {
		return true;
	}
	const Vector3 hit = surface["position"];
	return (hit - ray.origin).dot(ray.direction) + 0.16 >= (p_at - ray.origin).dot(ray.direction);
}

String CaveEditor::_pick_point(Camera3D *p_camera, const Vector2 &p_screen) const {
	Cave *cave = _cave();
	if (cave == nullptr || watched_graph.is_null()) {
		return String();
	}
	const TypedArray<Dictionary> points = watched_graph->get_points();
	const Transform3D camera_transform = p_camera->get_camera_transform();
	const Vector3 camera_backward = camera_transform.basis.get_column(2);
	real_t nearest_distance = point_hit_radius * point_hit_radius;
	real_t nearest_depth = p_camera->get_far();
	String result;
	for (int index = 0; index < points.size(); ++index) {
		const Dictionary point = points[index];
		const String id = point.get("id", String());
		const Vector3 at = Vector3(point.get("position", Vector3())) + up * guide_lift;
		if (id.is_empty() || !at.is_finite()) {
			continue;
		}
		const Vector3 world = cave->to_global(at);
		if (p_camera->is_position_behind(world)) {
			continue;
		}
		const real_t distance = p_camera->unproject_position(world).distance_squared_to(p_screen);
		const real_t depth = (camera_transform.origin - world).dot(camera_backward);
		if (depth > p_camera->get_far() || distance > point_hit_radius * point_hit_radius) {
			continue;
		}
		const bool better = result.is_empty() || (Math::is_equal_approx(distance, nearest_distance) ?
				depth < nearest_depth : distance < nearest_distance);
		if (better && _visible_at(cave, p_camera, at)) {
			nearest_distance = distance;
			nearest_depth = depth;
			result = id;
		}
	}
	return result;
}

void CaveEditor::_clear_guide() {
	if (MeshInstance3D *guide = _guide()) {
		guide->hide();
		guide->queue_free();
	}
	guide_instance = 0;
}

void CaveEditor::_update_guide() {
	Cave *cave = _cave();
	if (cave == nullptr || watched_graph.is_null() || (tool != SELECT && !_route_context()) ||
			(tool >= CARVE && tool != SECTION && tool != WALK_ROUTE)) {
		_clear_guide();
		_clear_point_profile_guide();
		return;
	}
	const TypedArray<Dictionary> points = watched_graph->get_points();
	if (points.is_empty()) {
		_clear_guide();
		_clear_point_profile_guide();
		return;
	}
	MeshInstance3D *guide = _guide();
	if (guide == nullptr) {
		guide = memnew(MeshInstance3D);
		guide->set_name("_CaveRouteGuides");
		guide->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		guide->set_extra_cull_margin(1.0);
		cave->add_child(guide, false, Node::INTERNAL_MODE_BACK);
		guide_instance = guide->get_instance_id();
	}
	if (guide_material.is_null()) {
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		guide_material = material;
	}

	Dictionary positions = graph_positions(points);
	if (drag.moved && !drag.id.is_empty()) {
		positions[drag.id] = drag.position;
	}
	Ref<ImmediateMesh> mesh;
	mesh.instantiate();
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	Dictionary warned_points;
	bool has_segments = false;
	for (int p = 0; p < passages.size(); ++p) {
		const Dictionary passage = passages[p];
		const PackedStringArray route = passage.get("points", PackedStringArray());
		const int mode = passage.get("mode", 0);
		const bool chosen = passage.get("id", String()) == selected_passage;
		for (int index = 0; index + 1 < route.size(); ++index) {
			if (positions.has(route[index]) && positions.has(route[index + 1])) {
				if (!has_segments) {
					mesh->surface_begin(Mesh::PRIMITIVE_LINES, guide_material);
					has_segments = true;
				}
				const bool warning = segment_issues.has(segment_key(p, index));
				const Color color = warning ? warning_color :
						(chosen && index == selected_segment ? selection_color : route_color(mode));
				if (warning) {
					warned_points[route[index]] = true;
					warned_points[route[index + 1]] = true;
				}
				add_line(mesh, Vector3(positions[route[index]]) + up * guide_lift,
						Vector3(positions[route[index + 1]]) + up * guide_lift, color);
			}
		}
	}
	if (has_segments) {
		mesh->surface_end();
	}
	// The final surface always contains the dots. Keep its compiled shader across graph edits.
	Ref<Material> dot_material;
	const Ref<Mesh> previous = guide->get_mesh();
	if (previous.is_valid() && previous->get_surface_count() > 0) {
		dot_material = previous->surface_get_material(previous->get_surface_count() - 1);
	}
	if (dot_material.is_null() || Object::cast_to<ShaderMaterial>(dot_material.ptr()) == nullptr) {
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(waypoint_shader);
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(shader);
		dot_material = material;
	}
	const Vector2 corners[] = {
		Vector2(0.0, 0.0), Vector2(1.0, 0.0), Vector2(1.0, 1.0),
		Vector2(0.0, 0.0), Vector2(1.0, 1.0), Vector2(0.0, 1.0),
	};
	bool has_dots = false;
	for (int index = 0; index < points.size(); ++index) {
		const Dictionary point = points[index];
		const String id = point.get("id", String());
		const Vector3 at = Vector3(positions.get(id, Vector3())) + up * guide_lift;
		if (id.is_empty() || !at.is_finite()) {
			continue;
		}
		if (!has_dots) {
			mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES, dot_material);
			has_dots = true;
		}
		const bool chosen = id == selected_point || id == draft_from;
		const bool entry = point.get("role", String()) == String("entry");
		Color color = chosen ? active_waypoint_color :
				(warned_points.has(id) ? warning_color : (entry ? entry_color : Color(0.84, 0.92, 0.98)));
		color.a = chosen ? 1.0 : 0.0;
		for (const Vector2 &corner : corners) {
			mesh->surface_set_color(color);
			mesh->surface_set_uv(corner);
			mesh->surface_add_vertex(at);
		}
	}
	if (has_dots) {
		mesh->surface_end();
	}
	guide->set_mesh(mesh);
	_update_point_profile_guide();
}

void CaveEditor::_clear_ghost() {
	if (MeshInstance3D *ghost = _ghost()) {
		ghost->queue_free();
	}
	ghost_instance = 0;
}

CaveSculpt *CaveEditor::_pick_sculpt(Camera3D *p_camera, const Vector2 &p_screen) const {
	Cave *cave = _cave();
	const Vector3 origin = p_camera->project_ray_origin(p_screen);
	const Vector3 direction = p_camera->project_ray_normal(p_screen);
	const Ray local = _local_ray(cave, p_camera, p_screen);
	const Dictionary surface = cave->pick_surface(local.origin, local.direction);
	const bool on_shell = !surface.is_empty();
	const real_t shell_distance = on_shell ? (cave->to_global(surface["position"]) - origin).dot(direction) :
			p_camera->get_far();
	real_t nearest = shell_distance + 0.18f;
	CaveSculpt *result = nullptr;
	const auto test = [&](CaveSculpt *sculpt) {
		const bool merged = sculpt->affects_cave();
		if (sculpt->get_operation() == cave::CARVE || (merged && !on_shell)) {
			return;
		}
		const Ref<ArrayMesh> mesh = sculpt->get_preview_mesh();
		if (mesh.is_null()) {
			return;
		}
		const Transform3D inverse = sculpt->get_global_transform().affine_inverse();
		const Vector3 start = inverse.xform(origin);
		const Vector3 ray = inverse.basis.xform(direction);
		if (!mesh->get_aabb().intersects_ray(start, ray)) {
			return;
		}
		const PackedVector3Array triangles = mesh->get_faces();
		for (int face = 0; face + 2 < triangles.size(); face += 3) {
			const real_t distance = triangle_hit(start, ray, triangles[face], triangles[face + 1], triangles[face + 2]);
			if (distance > 0.0 && distance < nearest && (!merged || std::abs(distance - shell_distance) <= 0.23f)) {
				nearest = distance;
				result = sculpt;
			}
		}
	};
	const auto visit = [&](auto &&self, Node *parent) -> void {
		for (int index = 0; index < parent->get_child_count(); ++index) {
			Node *child = parent->get_child(index);
			auto *spatial = Object::cast_to<Node3D>(child);
			if (child == cave->get_generated() || Object::cast_to<Cave>(child) || (spatial && !spatial->is_visible_in_tree())) {
				continue;
			}
			if (auto *sculpt = Object::cast_to<CaveSculpt>(child)) {
				test(sculpt);
			}
			self(self, child);
		}
	};
	visit(visit, cave);
	return result;
}

void CaveEditor::_select_entity(Node *entity) {
	EditorInterface *editor = EditorInterface::get_singleton();
	EditorSelection *selection = editor->get_selection();
	if (_target() != entity) {
		selection->clear();
		selection->add_node(entity);
		editor->edit_node(entity);
		_set_context(_cave_for(entity), entity);
	}
	_use_stock_select();
}

void CaveEditor::_configure_sculpt(CaveSculpt *p_sculpt, Tool p_tool) {
	p_sculpt->set_operation(p_tool == CARVE ? 0 : 1);
	switch (p_tool) {
		case PILLAR:
			p_sculpt->set_shape(1);
			p_sculpt->set_size(Vector3(1.05, 2.60, 1.00));
			p_sculpt->set_name("Pillar");
			break;
		case BOULDER:
			p_sculpt->set_shape(2);
			p_sculpt->set_size(Vector3(1.35, 0.92, 1.16));
			p_sculpt->set_name("Boulder");
			break;
		case DOORWAY:
			p_sculpt->set_shape(3);
			p_sculpt->set_size(Vector3(1.62, 2.38, 0.90));
			p_sculpt->set_name("Doorway");
			break;
		case CARVE:
			p_sculpt->set_size(Vector3(2.20, 2.00, 2.20));
			p_sculpt->set_name("Carve");
			break;
		default:
			p_sculpt->set_size(Vector3(1.68, 1.24, 1.62));
			p_sculpt->set_name("AddRock");
			break;
	}
}

Transform3D CaveEditor::_sculpt_transform(Tool p_tool, const Vector3 &p_size, const Dictionary &p_hit) {
	const Vector3 point = p_hit.get("position", Vector3());
	const Vector3 normal = Vector3(p_hit.get("normal", up)).normalized();
	if (p_tool == PILLAR || p_tool == DOORWAY) {
		Basis basis;
		if (p_tool == DOORWAY) {
			Vector3 forward = Vector3(normal.x, 0.0, normal.z);
			if (forward.length_squared() > 0.013) {
				forward.normalize();
				basis = Basis(up.cross(forward), up, forward);
			}
		}
		return Transform3D(basis, point + up * (p_size.y * 0.5));
	}
	const real_t depth = p_tool == CARVE ? 0.12 : (p_tool == BOULDER ? 0.33 : 0.19);
	return Transform3D(Basis(), point + normal * (p_size.y * depth));
}

void CaveEditor::_update_ghost(Camera3D *p_camera, const Vector2 &p_screen) {
	Cave *cave = _cave();
	if (cave == nullptr) {
		return;
	}
	const Ray ray = _local_ray(cave, p_camera, p_screen);
	Dictionary hit = cave->pick_surface(ray.origin, ray.direction);
	if (hit.is_empty() && tool == BOULDER) {
		Vector3 position;
		if (!planar_hit(ray.origin, ray.direction, 0.0, position) ||
				ray.origin.distance_squared_to(position) > 2500.0) {
			position = ray.origin + ray.direction * 6.0;
		}
		hit["position"] = position;
		hit["normal"] = up;
	}
	if (hit.is_empty()) {
		if (MeshInstance3D *ghost = _ghost()) {
			ghost->hide();
		}
		return;
	}
	if (tool == PILLAR || tool == DOORWAY) {
		const Vector3 pos = hit["position"];
		const Vector3 normal = hit.get("normal", up);
		if (normal.y < 0.40) {
			const Dictionary support = cave->find_support(pos + up * 0.50 + normal * 0.08, -up);
			if (!support.is_empty()) {
				hit["position"] = support["position"];
			}
		}
	}
	MeshInstance3D *ghost = _ghost();
	if (ghost == nullptr) {
		CaveSculpt *preset = memnew(CaveSculpt);
		_configure_sculpt(preset, tool);
		ghost = memnew(MeshInstance3D);
		ghost->set_name("_CaveSculptPreview");
		ghost->set_mesh(preset->get_preview_mesh());
		ghost->set_meta("_sculpt_size", preset->get_size());
		memdelete(preset);
		ghost->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		if (ghost_material.is_null()) {
			Ref<Shader> shader;
			shader.instantiate();
			shader->set_code(placement_preview_shader);
			ghost_material.instantiate();
			ghost_material->set_shader(shader);
		}
		ghost_material->set_shader_parameter("guide_color", tool == CARVE || tool == DOORWAY ?
				Color(0.61, 0.77, 0.88, 0.50) : Color(0.55, 0.80, 0.70, 0.50));
		ghost->set_material_override(ghost_material);
		cave->add_child(ghost, false, Node::INTERNAL_MODE_BACK);
		ghost_instance = ghost->get_instance_id();
	}
	const Vector3 preset_size = ghost->get_meta("_sculpt_size");
	Vector3 size = preset_size;
	Transform3D placement = _sculpt_transform(tool, size, hit);
	if (tool == PILLAR) {
		const Vector3 floor = hit["position"];
		const Vector3 probe = floor + up * 0.30;
		const Dictionary support = cave->find_support(probe, up);
		if (!support.is_empty() && Vector3(support.get("normal", -up)).y < -0.2) {
			const double headroom = Vector3(support["position"]).y - floor.y;
			if (headroom > 0.75 && headroom < 18.0) {
				size.y = headroom + 0.28;
				placement.origin = floor + up * (headroom * 0.5);
				placement.basis.set_column(1, up * (size.y / preset_size.y));
			}
		}
	}
	ghost->set_meta("_placement_size", size);
	ghost->set_transform(placement);
	ghost->show();
}

bool CaveEditor::_place_sculpt(Camera3D *p_camera, const Vector2 &p_screen) {
	Cave *cave = _cave();
	EditorInterface *editor = EditorInterface::get_singleton();
	if (cave == nullptr || editor == nullptr || !_in_edited_scene(cave)) {
		return false;
	}
	_update_ghost(p_camera, p_screen);
	MeshInstance3D *ghost = _ghost();
	if (ghost == nullptr || !ghost->is_visible()) {
		return false;
	}
	CaveSculpt *entity = memnew(CaveSculpt);
	_configure_sculpt(entity, tool);
	entity->set_size(ghost->get_meta("_placement_size"));
	const Transform3D placement = ghost->get_transform();
	entity->set_transform(Transform3D(placement.basis.orthonormalized(), placement.origin));
	Node *owner = editor->get_edited_scene_root();
	EditorUndoRedoManager *undo = get_undo_redo();
	undo->create_action("Place Cave Sculpt", UndoRedo::MERGE_DISABLE, cave);
	undo->add_do_method(cave, "add_child", entity, true);
	undo->add_do_method(entity, "set_owner", owner);
	undo->add_do_reference(entity);
	undo->add_undo_method(cave, "remove_child", entity);
	undo->commit_action();
	_select_entity(entity);
	if (toolbar) {
		toolbar->set_status("Click to place another. Esc to finish.");
	}
	return true;
}

int CaveEditor::_find(const TypedArray<Dictionary> &p_records, const String &p_id) {
	if (p_id.is_empty()) {
		return -1;
	}
	for (int index = 0; index < p_records.size(); ++index) {
		const Dictionary record = p_records[index];
		if (record.get("id", String()) == p_id) {
			return index;
		}
	}
	return -1;
}

String CaveEditor::_next_id(const TypedArray<Dictionary> &p_records, const String &p_prefix) {
	for (int index = 1; ; ++index) {
		const String candidate = p_prefix + String("_") + String::num_int64(index);
		if (_find(p_records, candidate) < 0) {
			return candidate;
		}
	}
}

Dictionary CaveEditor::_active_passage() const {
	if (watched_graph.is_null()) {
		return Dictionary();
	}
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	const int index = _find(passages, selected_passage);
	return index >= 0 ? Dictionary(passages[index]) : Dictionary();
}

void CaveEditor::_select_point(const String &p_id) {
	selected_point = p_id;
	selected_passage = String();
	selected_segment = -1;
	_update_guide();
	_sync_graph_dock();
	_clear_local_cutaway();
	_update_toolbar();
	if (toolbar != nullptr && tool == SELECT) {
		const bool can_resize = watched_graph.is_valid() && point_profile_supported(watched_graph->get_passages(), p_id);
		toolbar->set_status(can_resize ? "Use the Move gizmo for position, or the wall and ceiling grips for size." : "");
	}
	if (tool == SELECT) {
		_inspect_waypoint(p_id);
	}
}

void CaveEditor::_inspect_waypoint(const String &p_id) {
	Cave *cave = _cave();
	if (!cave || watched_graph.is_null() || _find(watched_graph->get_points(), p_id) < 0) {
		return;
	}
	const TypedArray<Node> children = cave->get_children(true);
	CaveWaypointEdit *proxy = nullptr;
	for (int i = 0; i < children.size(); ++i) {
		auto *point = Object::cast_to<CaveWaypointEdit>(children[i]);
		if (point && point->get_waypoint_id() == p_id) {
			proxy = point;
			break;
		}
	}
	if (!proxy) {
		proxy = memnew(CaveWaypointEdit);
		proxy->set_name("Waypoint");
		cave->add_child(proxy, true, Node::INTERNAL_MODE_BACK);
		const uint64_t id = proxy->get_instance_id();
		proxy->connect("waypoint_changed", callable_mp(this, &CaveEditor::_waypoint_edited).bind(id));
		proxy->connect("waypoint_moved", callable_mp(this, &CaveEditor::_waypoint_edited).bind(StringName("position"), id));
		proxy->connect("entry_requested", callable_mp(this, &CaveEditor::_waypoint_entry_requested).bind(id));
		const TypedArray<Dictionary> points = watched_graph->get_points();
		proxy->sync(points[_find(points, p_id)], point_profile(points, watched_graph->get_passages(), p_id));
	}
	_sync_waypoints();
	if (_target() == proxy) {
		return;
	}
	EditorInterface *editor = EditorInterface::get_singleton();
	EditorSelection *selection = editor->get_selection();
	selection->clear();
	selection->add_node(proxy);
	editor->edit_node(proxy);
	_set_context(cave, proxy);
	if (!module_socket(watched_graph->get_passages(), p_id)) {
		if (auto *move = _stock_tool_button(stock_move_button, "spatial_editor/tool_move"); move && !move->is_pressed()) {
			move->emit_signal("pressed");
		}
	}
}

void CaveEditor::_sync_waypoints() {
	Cave *cave = _cave();
	if (!cave || watched_graph.is_null()) {
		return;
	}
	const TypedArray<Dictionary> points = watched_graph->get_points();
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	const TypedArray<Node> children = cave->get_children(true);
	for (int i = 0; i < children.size(); ++i) {
		auto *proxy = Object::cast_to<CaveWaypointEdit>(children[i]);
		if (!proxy) {
			continue;
		}
		const String id = proxy->get_waypoint_id();
		const int index = _find(points, id);
		if (index >= 0) {
			proxy->sync(points[index], point_profile(points, passages, id));
		}
		proxy->set_editability(index >= 0 && !module_socket(passages, id),
				index >= 0 && point_profile_supported(passages, id), index >= 0 && entry_supported(passages, id));
	}
}

void CaveEditor::_waypoint_edited(const StringName &property, uint64_t p_instance) {
	auto *proxy = Object::cast_to<CaveWaypointEdit>(ObjectDB::get_instance(p_instance));
	Cave *cave = proxy ? _cave_for(proxy) : nullptr;
	if (!cave || !_in_edited_scene(cave)) {
		return;
	}
	const Ref<CaveGraph> graph = cave->get_graph();
	if (graph.is_null()) {
		return;
	}
	const String id = proxy->get_waypoint_id();
	TypedArray<Dictionary> points = graph->get_points();
	const int index = _find(points, id);
	if (index < 0) {
		return;
	}
	const Dictionary before = points[index];
	Dictionary point = before.duplicate();
	const TypedArray<Dictionary> passages = graph->get_passages();
	if (property == StringName("title")) {
		point["title"] = proxy->get_title();
	} else if (property == StringName("position") && !module_socket(passages, id)) {
		point["position"] = proxy->get_position();
	} else if (point_profile_supported(passages, id)) {
		if (property == StringName("width_scale")) {
			point["width_scale"] = proxy->get_width_scale();
		} else if (property == StringName("ceiling_scale")) {
			point["ceiling_scale"] = proxy->get_ceiling_scale();
		}
	}
	if (point == before) {
		return;
	}
	// The native Inspector or transform gizmo owns UndoRedo. Its transient point
	// receives undo/redo writes and mirrors them to a fresh graph resource here.
	Ref<CaveGraph> edited;
	edited.instantiate();
	edited->set_local_to_scene(graph->is_local_to_scene());
	points = points.duplicate(false);
	points[index] = point;
	edited->set_points(points);
	edited->set_passages(passages);
	edited->set_rock_edits(graph->get_rock_edits());
	cave->set_graph(edited);
	if (cave == _cave()) {
		_watch_graph();
		_graph_changed();
	}
}

void CaveEditor::_waypoint_entry_requested(uint64_t p_instance) {
	if (_target() && _target()->get_instance_id() == p_instance && tool == SELECT) {
		_set_point_role(1);
	}
}

void CaveEditor::_select_segment(int p_passage, int p_segment) {
	if (watched_graph.is_null()) {
		return;
	}
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	if (p_passage < 0 || p_passage >= passages.size()) {
		return;
	}
	const Dictionary passage = passages[p_passage];
	selected_point = String();
	selected_passage = passage.get("id", String());
	selected_segment = p_segment;
	_update_guide();
	_sync_graph_dock();
	_refresh_local_cutaway();
	_update_toolbar();
	if (toolbar != nullptr && tool == SELECT) {
		const Dictionary issue = segment_issues.get(segment_key(p_passage, p_segment), Dictionary());
		toolbar->set_status(issue.get("message", issue.get("error", String())));
	}
}

bool CaveEditor::_commit_graph(const String &p_action, const Ref<CaveGraph> &p_replacement) {
	Cave *cave = _cave();
	if (cave == nullptr || p_replacement.is_null()) {
		return false;
	}
	const Ref<CaveGraph> before = cave->get_graph();
	if (before.is_valid()) {
		p_replacement->set_local_to_scene(before->is_local_to_scene());
	}
	EditorUndoRedoManager *undo = get_undo_redo();
	undo->create_action(p_action, UndoRedo::MERGE_DISABLE, cave);
	undo->add_do_property(cave, "graph", p_replacement);
	undo->add_undo_property(cave, "graph", before);
	undo->commit_action();
	_watch_graph();
	_graph_changed();
	return true;
}

CaveEditor::SegmentHit CaveEditor::_pick_segment(Camera3D *p_camera, const Vector2 &p_screen) const {
	SegmentHit result;
	Cave *cave = _cave();
	if (cave == nullptr || watched_graph.is_null()) {
		return result;
	}
	const Dictionary points = graph_positions(watched_graph->get_points());
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	const bool perspective = p_camera->get_projection() != Camera3D::PROJECTION_ORTHOGONAL;
	const Transform3D camera_inverse = p_camera->get_camera_transform().affine_inverse();
	real_t nearest = segment_hit_radius * segment_hit_radius;
	for (int passage_index = 0; passage_index < passages.size(); ++passage_index) {
		const Dictionary passage = passages[passage_index];
		const PackedStringArray route = passage.get("points", PackedStringArray());
		for (int index = 0; index + 1 < route.size(); ++index) {
			if (!points.has(route[index]) || !points.has(route[index + 1])) {
				continue;
			}
			const Vector3 first = Vector3(points[route[index]]) + up * guide_lift;
			const Vector3 last = Vector3(points[route[index + 1]]) + up * guide_lift;
			const Vector3 world_first = cave->to_global(first);
			const Vector3 world_last = cave->to_global(last);
			if (p_camera->is_position_behind(world_first) || p_camera->is_position_behind(world_last)) {
				continue;
			}
			const Vector2 a = p_camera->unproject_position(world_first);
			const Vector2 b = p_camera->unproject_position(world_last);
			const real_t screen_fraction = segment_fraction(p_screen, a, b);
			const real_t distance = a.lerp(b, screen_fraction).distance_squared_to(p_screen);
			if (distance >= nearest) {
				continue;
			}
			real_t fraction = screen_fraction;
			if (perspective) {
				const real_t start_depth = -camera_inverse.xform(world_first).z;
				const real_t end_depth = -camera_inverse.xform(world_last).z;
				const real_t denominator = (1.0f - screen_fraction) * end_depth + screen_fraction * start_depth;
				if (denominator > 0.0f) {
					fraction = screen_fraction * start_depth / denominator;
				}
			}
			if (distance < nearest && _visible_at(cave, p_camera, first.lerp(last, fraction))) {
				nearest = distance;
				result = { passage_index, index, fraction };
			}
		}
	}
	return result;
}

bool CaveEditor::_draw_point(Camera3D *p_camera, const Vector2 &p_screen) {
	const String existing = _pick_point(p_camera, p_screen);
	if (!existing.is_empty()) {
		return _append_point(existing, Vector3());
	}
	Cave *cave = _cave();
	if (cave == nullptr) {
		return false;
	}
	const Ray ray = _local_ray(cave, p_camera, p_screen);
	// From Top, lay out the passage at the current waypoint's elevation even
	// when the click is over the roof or an existing passage on another level.
	const bool draw_on_plane = p_camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL &&
			ray.direction.y < -0.99;
	const Dictionary surface = draw_on_plane ? Dictionary() : cave->pick_surface(ray.origin, ray.direction);
	if (surface.is_empty()) {
		real_t floor = 0.0;
		if (watched_graph.is_valid()) {
			const TypedArray<Dictionary> points = watched_graph->get_points();
			const int from = _find(points, draft_from);
			if (from >= 0) {
				floor = Vector3(Dictionary(points[from]).get("position", Vector3())).y;
			}
		}
		Vector3 position;
		return planar_hit(ray.origin, ray.direction, floor, position) && _append_point(String(), position);
	}
	Vector3 position = surface["position"];
	const Vector3 normal = surface.get("normal", up);
	if (normal.y < 0.25) {
		const Dictionary support = cave->find_support(position + normal * 0.15 + up * 0.35, -up);
		if (support.is_empty()) {
			return false;
		}
		position = support["position"];
	}
	return _append_point(String(), position);
}

bool CaveEditor::_append_point(const String &p_target, const Vector3 &p_position) {
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	TypedArray<Dictionary> passages = edited->get_passages();
	const int source_index = _find(points, draft_from);
	const int target_index = _find(points, p_target);
	if (source_index < 0 && target_index >= 0) {
		draft_from = p_target;
		draft_passage = String();
		_select_point(p_target);
		if (toolbar != nullptr) {
			const String title = Dictionary(points[target_index]).get("title", p_target);
			toolbar->set_status("Drawing from " + title + ". Use Top view to draw level. Esc finishes.");
		}
		return true;
	}
	if (source_index < 0 && !points.is_empty()) {
		if (toolbar != nullptr) {
			toolbar->set_status("Choose an existing waypoint to start this passage.");
		}
		return false;
	}
	if (source_index >= 0 && p_target == draft_from) {
		return false;
	}
	const Vector3 position = target_index >= 0 ?
			Vector3(Dictionary(points[target_index]).get("position", Vector3())) : p_position;
	String target = p_target;
	if (source_index >= 0) {
		const Dictionary source = points[source_index];
		const Vector3 from = source.get("position", Vector3());
		if (xz(position - from).length() < minimum_run) {
			if (toolbar != nullptr) {
				toolbar->set_status("Space the two waypoints at least 0.45 m apart.");
			}
			return false;
		}
		const bool is_entry = source.get("role", String()) == String("entry");
		const bool target_is_entry = target_index >= 0 &&
				Dictionary(points[target_index]).get("role", String()) == String("entry");
		for (int index = 0; index < passages.size(); ++index) {
			const Dictionary passage = passages[index];
			const PackedStringArray route = passage.get("points", PackedStringArray());
			if ((is_entry && route.has(draft_from)) || (target_is_entry && route.has(target))) {
				if (toolbar != nullptr) {
					toolbar->set_status("Entry already has a passage. Start the branch one waypoint inside.");
				}
				return false;
			}
			for (int segment = 0; segment + 1 < route.size() && target_index >= 0; ++segment) {
				if ((route[segment] == draft_from && route[segment + 1] == target) ||
						(route[segment] == target && route[segment + 1] == draft_from)) {
					if (toolbar != nullptr) {
						toolbar->set_status("These waypoints are already connected.");
					}
					return false;
				}
			}
		}
	}
	if (target_index < 0) {
		target = _next_id(points, "point");
		Dictionary point;
		point["id"] = target;
		point["title"] = points.is_empty() ? String("Entry") : String("Waypoint ") + target.get_slice("_", 1);
		point["role"] = points.is_empty() ? "entry" : "poi";
		point["position"] = position;
		points.append(point);
	}
	if (source_index >= 0) {
		const int path = _find(passages, draft_passage);
		const Dictionary current = path >= 0 ? Dictionary(passages[path]) : Dictionary();
		PackedStringArray route = current.get("points", PackedStringArray());
		if (!route.is_empty() && route[route.size() - 1] == draft_from && !route.has(target)) {
			route.append(target);
			Dictionary passage = current;
			passage["points"] = route;
			passages[path] = passage;
		} else {
			Dictionary passage;
			draft_passage = _next_id(passages, "passage");
			route = PackedStringArray();
			route.append(draft_from);
			route.append(target);
			passage["id"] = draft_passage;
			passage["points"] = route;
			passage["mode"] = 0;
			passage["width_scale"] = 1.0;
			passage["ceiling_scale"] = 1.0;
			passage["stair_width"] = 1.65;
			passages.append(passage);
		}
	}
	edited->set_points(points);
	edited->set_passages(passages);
	if (!_commit_graph(source_index < 0 ? "Add Cave Entry" : "Draw Cave Passage", edited)) {
		return false;
	}
	draft_from = target;
	_select_point(target);
	if (toolbar != nullptr) {
		toolbar->set_status(draft_passage.is_empty() ? "Entry placed. Click to draw the first passage. Esc finishes." :
													"Click to extend the passage. Esc finishes.");
	}
	return true;
}

bool CaveEditor::_insert_point(const SegmentHit &p_hit) {
	if (watched_graph.is_null() || p_hit.passage_index < 0) {
		return false;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	TypedArray<Dictionary> passages = edited->get_passages();
	if (p_hit.passage_index >= passages.size()) {
		return false;
	}
	Dictionary passage = passages[p_hit.passage_index];
	const int mode = passage.get("mode", 0);
	if (mode == cave::SCENE) {
		if (toolbar != nullptr) {
			toolbar->set_status("Scene modules keep their authored sockets.");
		}
		return false;
	}
	PackedStringArray route = passage.get("points", PackedStringArray());
	if (p_hit.segment_index < 0 || p_hit.segment_index + 1 >= route.size()) {
		return false;
	}
	const Dictionary positions = graph_positions(points);
	const Vector3 start = positions.get(route[p_hit.segment_index], Vector3());
	const Vector3 end = positions.get(route[p_hit.segment_index + 1], Vector3());
	const Vector3 delta = end - start;
	const real_t run = xz(delta).length();
	const real_t rise = std::abs(delta.y);
	real_t margin = run > 0.0001 ? (minimum_run + 0.0001f) / run : real_t(1);
	if (mode == cave::STAIRS) {
		margin = rise > 0.0001 ? std::max(margin, (minimum_stair_rise + 0.0001f) / rise) : real_t(1);
	}
	if (margin > 0.5 || (mode == cave::STAIRS && route.size() != 2)) {
		if (toolbar != nullptr) {
			toolbar->set_status("The selected segment is too short to divide.");
		}
		return false;
	}
	const String id = _next_id(points, "point");
	Dictionary point;
	point["id"] = id;
	point["title"] = String("Waypoint ") + id.get_slice("_", 1);
	point["role"] = "poi";
	const real_t fraction = std::clamp(p_hit.fraction, margin, real_t(1) - margin);
	point["position"] = start.lerp(end, fraction);
	if (mode == cave::TUNNEL || mode == cave::CHAMBER) {
		const Vector2 profile = point_profile(points, passages, route[p_hit.segment_index]).lerp(
				point_profile(points, passages, route[p_hit.segment_index + 1]), fraction);
		if (!Math::is_equal_approx(profile.x, real_t(1))) {
			point["width_scale"] = profile.x;
		}
		if (!Math::is_equal_approx(profile.y, real_t(1))) {
			point["ceiling_scale"] = profile.y;
		}
	}
	points.append(point);
	if (mode == cave::STAIRS) {
		Dictionary second = passage.duplicate(true);
		second["id"] = _next_id(passages, "passage");
		PackedStringArray first_route;
		first_route.append(route[0]);
		first_route.append(id);
		PackedStringArray second_route;
		second_route.append(id);
		second_route.append(route[1]);
		passage["points"] = first_route;
		second["points"] = second_route;
		passages.append(second);
	} else {
		route.insert(p_hit.segment_index + 1, id);
		passage["points"] = route;
	}
	passages[p_hit.passage_index] = passage;
	edited->set_points(points);
	edited->set_passages(passages);
	if (!_commit_graph("Insert Cave Waypoint", edited)) {
		return false;
	}
	_select_point(id);
	return true;
}

void CaveEditor::_begin_drag(Camera3D *p_camera, const Vector2 &p_screen, const String &p_id) {
	if (watched_graph.is_null() || _cave() == nullptr) {
		return;
	}
	const TypedArray<Dictionary> points = watched_graph->get_points();
	const int index = _find(points, p_id);
	if (index < 0) {
		return;
	}
	if (module_socket(watched_graph->get_passages(), p_id)) {
		return;
	}
	const Vector3 position = Dictionary(points[index]).get("position", Vector3());
	const Ray ray = _local_ray(_cave(), p_camera, p_screen);
	Vector3 projected;
	if (planar_hit(ray.origin, ray.direction, position.y, projected)) {
		drag = { p_id, position, position - projected, p_screen, false };
	}
}

void CaveEditor::_drag_point(Camera3D *p_camera, const Vector2 &p_screen) {
	if (drag.id.is_empty() || _cave() == nullptr || (!drag.moved && p_screen.distance_squared_to(drag.press) < 16.0)) {
		return;
	}
	const Ray ray = _local_ray(_cave(), p_camera, p_screen);
	Vector3 position;
	if (planar_hit(ray.origin, ray.direction, drag.position.y, position)) {
		drag.position = position + drag.offset;
		drag.moved = true;
		_update_guide();
		if (graph_map != nullptr) {
			graph_map->queue_redraw();
		}
	}
}

void CaveEditor::_end_drag() {
	const String id = drag.id;
	const Vector3 position = drag.position;
	const bool moved = drag.moved;
	drag = PointDrag();
	if (moved && id == selected_point) {
		_set_point_position(position);
	}
	_update_guide();
}

void CaveEditor::_set_point_position(const Vector3 &p_position) {
	if (watched_graph.is_null() || !p_position.is_finite() ||
			module_socket(watched_graph->get_passages(), selected_point)) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	const int index = _find(points, selected_point);
	if (index < 0) {
		return;
	}
	Dictionary point = points[index];
	const Vector3 before = point.get("position", Vector3());
	if (before.is_equal_approx(p_position)) {
		return;
	}
	point["position"] = p_position;
	points[index] = point;
	edited->set_points(points);
	_commit_graph("Move Cave Waypoint", edited);
}

void CaveEditor::_shortcut_input(const Ref<InputEvent> &p_event) {
	const Control *host = cave_workspace_tools(this);
	if (host && !host->is_visible()) {
		return;
	}
	if (const Ref<InputEventKey> key = p_event; tool != SELECT && key.is_valid() &&
			key->is_pressed() && !key->is_echo() && key->get_keycode() == KEY_ESCAPE) {
		_change_tool(SELECT);
		get_viewport()->set_input_as_handled();
	}
}

int32_t CaveEditor::_forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	Cave *cave = _cave();
	const Control *host = cave_workspace_tools(this);
	if (cave == nullptr || p_camera == nullptr || (host && !host->is_visible())) {
		return AFTER_GUI_INPUT_PASS;
	}
	cave->set_preview_camera(p_camera->get_global_transform());
	if (const Ref<InputEventKey> key = p_event; tool != SELECT && key.is_valid() &&
			key->is_pressed() && !key->is_echo() && key->get_keycode() == KEY_ESCAPE) {
		_change_tool(SELECT);
		return AFTER_GUI_INPUT_STOP;
	}
	if (tool == SHELF) {
		return _shelf_input(p_camera, p_event);
	}
	if (const Ref<InputEventMouseButton> press = p_event; tool == SELECT && press.is_valid() &&
			press->is_pressed() && press->get_button_index() == MOUSE_BUTTON_LEFT &&
			!press->is_alt_pressed() && !press->is_ctrl_pressed() && !press->is_meta_pressed() &&
			!press->is_shift_pressed() && _stock_transform_at(*p_camera, press->get_position())) {
		// Godot still processes its transform handles with CUSTOM, but a near
		// miss cannot start ordinary selection underneath the visible gizmo.
		return AFTER_GUI_INPUT_CUSTOM;
	}
	if (tool == SELECT) {
		const int32_t handled = _shape_handle_input(p_camera, p_event);
		if (handled != AFTER_GUI_INPUT_PASS) {
			return handled;
		}
	}
	if (section_handles_visible && Object::cast_to<CaveSection>(_target()) && (tool == SELECT || tool == SECTION)) {
		const int32_t handled = _section_input(p_camera, p_event);
		if (handled != AFTER_GUI_INPUT_PASS) {
			return handled;
		}
	}
	if (tool == SELECT && _route_context()) {
		const int32_t handled = _point_profile_input(p_camera, p_event);
		if (handled != AFTER_GUI_INPUT_PASS) {
			return handled;
		}
	}
	if (const Ref<InputEventKey> key = p_event; key.is_valid() && key->is_pressed() && !key->is_echo()) {
		if (key->get_keycode() == KEY_ESCAPE && !drag.id.is_empty()) {
			_change_tool(SELECT);
			return AFTER_GUI_INPUT_STOP;
		}
		if (key->get_keycode() == KEY_DELETE && _route_context() && tool == SELECT &&
				EditorInterface::get_singleton()->get_selection()->get_selected_nodes().size() <= 1 &&
				(!selected_point.is_empty() || !selected_passage.is_empty())) {
			_delete_graph_selection();
			return AFTER_GUI_INPUT_STOP;
		}
	}
	if (const Ref<InputEventMouseMotion> motion = p_event; motion.is_valid()) {
		last_camera = p_camera->get_instance_id();
		last_cursor = motion->get_position();
		if (!drag.id.is_empty()) {
			_drag_point(p_camera, last_cursor);
			return AFTER_GUI_INPUT_STOP;
		}
		if (motion->get_button_mask() == 0 && !motion->is_alt_pressed() &&
				!motion->is_ctrl_pressed() && !motion->is_meta_pressed() && !motion->is_shift_pressed()) {
			if (tool == CLEARANCE) {
				_update_clearance(p_camera, last_cursor);
			} else if (tool == SECTION) {
				_update_section_placement(p_camera, last_cursor);
			} else if (tool >= CARVE && tool <= DOORWAY) {
				_update_ghost(p_camera, last_cursor);
			}
		}
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> mouse = p_event;
	if (mouse.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	last_camera = p_camera->get_instance_id();
	last_cursor = mouse->get_position();
	if (mouse->get_button_index() != MOUSE_BUTTON_LEFT) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!mouse->is_pressed()) {
		if (!drag.id.is_empty()) {
			_end_drag();
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	if (mouse->is_alt_pressed() || mouse->is_ctrl_pressed() || mouse->is_meta_pressed() ||
			mouse->is_shift_pressed() || mouse->get_button_mask().has_flag(MOUSE_BUTTON_MASK_RIGHT) ||
			mouse->get_button_mask().has_flag(MOUSE_BUTTON_MASK_MIDDLE)) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (tool == CLEARANCE) {
		_update_clearance(p_camera, last_cursor);
		return AFTER_GUI_INPUT_STOP;
	}
	if (tool >= CARVE && tool <= DOORWAY) {
		_place_sculpt(p_camera, last_cursor);
		return AFTER_GUI_INPUT_STOP;
	}
	if (!_route_context() && tool != SELECT) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (tool == DRAW) {
		_draw_point(p_camera, last_cursor);
		return AFTER_GUI_INPUT_STOP;
	}
	if (tool == INSERT) {
		_insert_point(_pick_segment(p_camera, last_cursor));
		return AFTER_GUI_INPUT_STOP;
	}
	if (tool == SECTION) {
		_place_section(_pick_section_surface(p_camera, last_cursor));
		return AFTER_GUI_INPUT_STOP;
	}
	if (tool == WALK_ROUTE) {
		_walk_click(_pick_point(p_camera, last_cursor));
		return AFTER_GUI_INPUT_STOP;
	}
	_update_entity_markers(p_camera);
	const String point = _pick_point(p_camera, last_cursor);
	if (!point.is_empty()) {
		_select_point(point);
		_begin_drag(p_camera, last_cursor, point);
		return AFTER_GUI_INPUT_STOP;
	}
	if (Node *entity = _pick_entity_marker(p_camera, last_cursor)) {
		_select_entity(entity);
		return AFTER_GUI_INPUT_STOP;
	}
	const String module = _pick_module_marker(p_camera, last_cursor);
	if (!module.is_empty() && watched_graph.is_valid()) {
		const int index = _find(watched_graph->get_passages(), module);
		if (index >= 0) {
			_focus_route();
			_select_segment(index, 0);
			return AFTER_GUI_INPUT_STOP;
		}
	}
	if (CaveSculpt *sculpt = _pick_sculpt(p_camera, last_cursor)) {
		_select_entity(sculpt);
		return AFTER_GUI_INPUT_STOP;
	}
	const SegmentHit segment = _pick_segment(p_camera, last_cursor);
	if (segment.passage_index >= 0) {
		_focus_route();
		_select_segment(segment.passage_index, segment.segment_index);
		return AFTER_GUI_INPUT_STOP;
	}
	return AFTER_GUI_INPUT_PASS;
}

void CaveEditor::_setup_graph_dock() {
	graph_dock = memnew(VBoxContainer);
	graph_dock->set_name("Cave Graph");
	auto *scroll = memnew(ScrollContainer);
	scroll->set_name("GraphScroll");
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
	scroll->set_follow_focus(true);
	scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	graph_dock->add_child(scroll);
	auto *contents = memnew(VBoxContainer);
	contents->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	contents->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->add_child(contents);
	auto *map_panel = memnew(VBoxContainer);
	map_panel->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	contents->add_child(map_panel);

	auto *fit = memnew(Button);
	fit->set_text("Fit");
	fit->set_tooltip_text("Fit the cave and its waypoints in the map.");
	fit->set_h_size_flags(Control::SIZE_SHRINK_END);
	fit->connect("pressed", callable_mp(this, &CaveEditor::_fit_map));
	map_panel->add_child(fit);
	graph_map = memnew(Control);
	graph_map->set_name("Map");
	graph_map->set_custom_minimum_size(Vector2(0, 170));
	graph_map->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	graph_map->set_clip_contents(true);
	graph_map->set_focus_mode(Control::FOCUS_CLICK);
	graph_map->set_tooltip_text("Click to select. Middle-drag to pan and scroll to zoom.");
	graph_map->connect("draw", callable_mp(this, &CaveEditor::_draw_map));
	graph_map->connect("gui_input", callable_mp(this, &CaveEditor::_map_input));
	graph_map->connect("resized", callable_mp(static_cast<CanvasItem *>(graph_map), &CanvasItem::queue_redraw));
	map_panel->add_child(graph_map);

	graph_selection_label = memnew(Label);
	graph_selection_label->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	contents->add_child(graph_selection_label);
	delete_selection = memnew(Button);
	delete_selection->set_text("Delete");
	delete_selection->connect("pressed", callable_mp(this, &CaveEditor::_delete_graph_selection));
	contents->add_child(delete_selection);
	VBoxContainer *points = memnew(VBoxContainer);
	VBoxContainer *passages = memnew(VBoxContainer);
	point_fields = points;
	passage_fields = passages;
	contents->add_child(points);
	contents->add_child(passages);
	point_title = memnew(LineEdit);
	point_title->set_placeholder("Waypoint name");
	point_title->set_tooltip_text("Press Enter to rename this waypoint.");
	point_title->connect("text_submitted", callable_mp(this, &CaveEditor::_rename_point));
	points->add_child(point_title);
	point_role = memnew(OptionButton);
	point_role->add_item("Waypoint", 0);
	point_role->add_item("Entry", 1);
	point_role->connect("item_selected", callable_mp(this, &CaveEditor::_set_point_role));
	points->add_child(point_role);
	const auto number = [](VBoxContainer *p_parent, const String &p_label, double p_min, double p_max, double p_step) {
		auto *row = memnew(HBoxContainer);
		auto *label = memnew(Label);
		label->set_text(p_label);
		label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		row->add_child(label);
		auto *input = memnew(SpinBox);
		input->set_min(p_min);
		input->set_max(p_max);
		input->set_step(p_step);
		input->set_custom_minimum_size(Vector2(83, 0));
		row->add_child(input);
		p_parent->add_child(row);
		return input;
	};
	point_x = number(points, "X", -10000, 10000, 0.01);
	point_y = number(points, "Elevation", -10000, 10000, 0.01);
	point_z = number(points, "Z", -10000, 10000, 0.01);
	point_x->connect("value_changed", callable_mp(this, &CaveEditor::_edit_point_coordinate).bind(0));
	point_y->connect("value_changed", callable_mp(this, &CaveEditor::_edit_point_coordinate).bind(1));
	point_z->connect("value_changed", callable_mp(this, &CaveEditor::_edit_point_coordinate).bind(2));
	auto *profiles = memnew(VBoxContainer);
	point_profile_fields = profiles;
	points->add_child(profiles);
	point_width = number(profiles, "Point width scale", 0.25, 12.0, 0.05);
	point_ceiling = number(profiles, "Point ceiling scale", 0.25, 12.0, 0.05);
	point_width->connect("value_changed", callable_mp(this, &CaveEditor::_edit_point_profile).bind(StringName("width_scale")));
	point_ceiling->connect("value_changed", callable_mp(this, &CaveEditor::_edit_point_profile).bind(StringName("ceiling_scale")));
	attach_module = memnew(Button);
	attach_module->set_text("Attach Scene Module");
	attach_module->set_tooltip_text("Join an authored module at this waypoint.");
	attach_module->connect("pressed", callable_mp(this, &CaveEditor::_open_module_picker));
	points->add_child(attach_module);

	terrain = memnew(OptionButton);
	terrain->add_item("Tunnel", cave::TUNNEL);
	terrain->add_item("Stairs", cave::STAIRS);
	terrain->add_item("Chamber", cave::CHAMBER);
	terrain->add_item("Scene Module", cave::SCENE);
	terrain->set_item_disabled(cave::SCENE, true);
	terrain->connect("item_selected", callable_mp(this, &CaveEditor::_edit_passage_mode));
	passages->add_child(terrain);
	width = number(passages, "Width scale", 0.25, 12.0, 0.05);
	ceiling = number(passages, "Ceiling scale", 0.25, 12.0, 0.05);
	stairs_width = number(passages, "Stair width (m)", 0.90, 12.0, 0.05);
	for (SpinBox *input : { width, ceiling, stairs_width }) {
		input->connect("value_changed", callable_mp(this, &CaveEditor::_edit_passage_dimension)
						.bind(input == width ? StringName("width_scale") :
								(input == ceiling ? StringName("ceiling_scale") : StringName("stair_width"))));
	}

	_sync_graph_dock();
	add_control_to_dock(DOCK_SLOT_LEFT_BR, graph_dock);
}

void CaveEditor::_sync_graph_dock() {
	if (graph_dock == nullptr) {
		return;
	}
	const bool route_context = _route_context();
	static_cast<Control *>(graph_map->get_parent())->set_visible(route_context);
	if (!route_context || watched_graph.is_null()) {
		point_fields->hide();
		passage_fields->hide();
		delete_selection->hide();
		graph_selection_label->set_text(route_context ? "Draw a passage" : "Select the Cave or a waypoint in the 3D view.");
		return;
	}
	graph_map->queue_redraw();
	graph_map->set_tooltip_text("Click to select. Middle-drag to pan and scroll to zoom.");
	const TypedArray<Dictionary> points = watched_graph->get_points();
	const int active = _find(points, selected_point);
	const Dictionary passage = active < 0 ? _active_passage() : Dictionary();
	point_fields->set_visible(active >= 0);
	passage_fields->set_visible(!passage.is_empty());
	delete_selection->set_visible(active >= 0 || !passage.is_empty());
	if (active >= 0) {
		const Dictionary point = points[active];
		const Vector3 position = point.get("position", Vector3());
		graph_selection_label->set_text(point.get("title", selected_point));
		if (!point_title->has_focus()) {
			point_title->set_text(point.get("title", selected_point));
		}
		const bool entry = point.get("role", String()) == String("entry");
		point_role->select(entry ? 1 : 0);
		point_x->set_value_no_signal(position.x);
		point_y->set_value_no_signal(position.y);
		point_z->set_value_no_signal(position.z);
		const TypedArray<Dictionary> passages = watched_graph->get_passages();
		const bool editable = !module_socket(passages, selected_point);
		point_role->set_disabled(!editable);
		attach_module->set_disabled(!editable || entry);
		for (SpinBox *box : { point_x, point_y, point_z }) {
			box->set_editable(editable);
		}
		const bool has_profile = editable && point_profile_supported(passages, selected_point);
		point_profile_fields->set_visible(has_profile);
		if (has_profile) {
			point_width->set_value_no_signal(point.get("width_scale", 1.0));
			point_ceiling->set_value_no_signal(point.get("ceiling_scale", 1.0));
		}
		delete_selection->set_text("Delete Waypoint");
		delete_selection->set_disabled(!editable);
		return;
	}
	if (passage.is_empty()) {
		graph_selection_label->set_text("Select a waypoint or segment");
		return;
	}
	String description = String(passage.get("id", String())) +
			String(" | Segment ") + String::num_int64(selected_segment + 1);
	const int passage_index = _find(watched_graph->get_passages(), selected_passage);
	const Dictionary issue = segment_issues.get(segment_key(passage_index, selected_segment), Dictionary());
	const String message = issue.get("message", issue.get("error", String()));
	if (!message.is_empty()) {
		description += String("\n") + message;
		graph_map->set_tooltip_text(message);
	}
	graph_selection_label->set_text(description);
	delete_selection->set_text("Delete Passage");
	delete_selection->set_disabled(false);
	const int mode = std::clamp(int(passage.get("mode", 0)), cave::TUNNEL, cave::SCENE);
	terrain->select(mode);
	terrain->set_disabled(mode == cave::SCENE);
	width->set_value_no_signal(passage.get("width_scale", 1.0));
	ceiling->set_value_no_signal(passage.get("ceiling_scale", 1.0));
	stairs_width->set_value_no_signal(passage.get("stair_width", 1.65));
	width->set_editable(mode != cave::SCENE);
	ceiling->set_editable(mode != cave::SCENE);
	stairs_width->get_parent()->set("visible", mode == cave::STAIRS);
}

CaveEditor::MapView CaveEditor::_map_view(const TypedArray<Dictionary> &p_points) const {
	const Vector2 size = graph_map->get_size();
	if (map_scale > 0.0) {
		return { size * 0.5 - map_center * map_scale, map_scale };
	}
	Rect2 bounds = graph_bounds(p_points);
	if (const Cave *cave = _cave(); cave != nullptr && cave->get_plan_mask().is_valid()) {
		const Rect2 footprint = cave->get_plan_bounds();
		if (footprint.has_area()) {
			bounds = p_points.is_empty() ? footprint : bounds.merge(footprint);
		}
	}
	const Vector2 usable = (size - Vector2(24, 34)).max(Vector2(1, 1));
	const real_t scale = std::min(usable.x / bounds.size.x, usable.y / bounds.size.y);
	return { size * 0.5 - bounds.get_center() * scale, scale };
}

void CaveEditor::_fit_map() {
	map_scale = 0.0;
	map_panning = false;
	if (graph_map != nullptr) {
		graph_map->queue_redraw();
	}
}

void CaveEditor::_draw_map() {
	const Vector2 size = graph_map->get_size();
	const Ref<Font> font = graph_map->get_theme_default_font();
	const Color background(0.105, 0.118, 0.14);
	graph_map->draw_rect(Rect2(Vector2(), size), background);
	const TypedArray<Dictionary> points = watched_graph.is_valid() ?
			watched_graph->get_points() : TypedArray<Dictionary>();
	const MapView view = _map_view(points);
	bool has_mask = false;
	if (const Cave *cave = _cave()) {
		const Ref<Texture2D> mask = cave->get_plan_mask();
		const Rect2 bounds = cave->get_plan_bounds();
		if (mask.is_valid() && bounds.has_area()) {
			const Rect2 mapped(view.offset + bounds.position * view.scale, bounds.size * view.scale);
			graph_map->draw_texture_rect(mask, mapped, false);
			has_mask = true;
		}
	}
	if (points.is_empty()) {
		if (has_mask) {
			return;
		}
		graph_map->draw_string(font, Vector2(10, 22), "Draw to add waypoints", HORIZONTAL_ALIGNMENT_LEFT, -1, 12);
		return;
	}
	Dictionary positions = graph_positions(points);
	if (drag.moved && !drag.id.is_empty()) {
		positions[drag.id] = drag.position;
	}
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	Dictionary warned_points;
	for (int index = 0; index < passages.size(); ++index) {
		const Dictionary passage = passages[index];
		const PackedStringArray route = passage.get("points", PackedStringArray());
		const bool active = passage.get("id", String()) == selected_passage;
		const Color color = route_color(passage.get("mode", 0));
		for (int segment = 0; segment + 1 < route.size(); ++segment) {
			if (positions.has(route[segment]) && positions.has(route[segment + 1])) {
				const Vector2 first = view.offset + xz(positions[route[segment]]) * view.scale;
				const Vector2 last = view.offset + xz(positions[route[segment + 1]]) * view.scale;
				const bool chosen = active && segment == selected_segment;
				const bool warning = segment_issues.has(segment_key(index, segment));
				if (warning) {
					warned_points[route[segment]] = true;
					warned_points[route[segment + 1]] = true;
				}
				graph_map->draw_line(first, last, warning ? warning_color : (chosen ? selection_color : color),
						warning ? 3.7f : (chosen ? 3.0f : 1.65f), true);
			}
		}
	}
	for (int index = 0; index < points.size(); ++index) {
		const Dictionary point = points[index];
		const String id = point.get("id", String());
		const Vector3 world = positions.get(id, Vector3());
		const Vector2 at = view.offset + xz(world) * view.scale;
		const bool entry = point.get("role", String()) == String("entry");
		const bool chosen = id == selected_point || id == draft_from;
		const Color color = chosen ? active_waypoint_color : (entry ? entry_color : tunnel_color);
		graph_map->draw_circle(at, 7.1f, background, true, -1, true);
		graph_map->draw_circle(at, chosen ? 5.4f : 4.3f, color, true, -1, true);
		if (warned_points.has(id)) {
			graph_map->draw_circle(at, 7.7f, warning_color, false, 1.7f, true);
		}
		if (chosen || entry) {
			graph_map->draw_string(font, at + Vector2(7, -6), point.get("title", id),
					HORIZONTAL_ALIGNMENT_LEFT, -1, 11, color);
		}
	}
}

void CaveEditor::_map_input(const Ref<InputEvent> &p_event) {
	if (const Ref<InputEventKey> key = p_event; key.is_valid() && key->is_pressed() && !key->is_echo()) {
		if (key->get_keycode() == KEY_DELETE && tool == SELECT) {
			_delete_graph_selection();
			graph_map->accept_event();
		} else if (key->get_keycode() == KEY_ESCAPE && tool != SELECT) {
			_change_tool(SELECT);
			graph_map->accept_event();
		}
		return;
	}
	if (const Ref<InputEventMouseMotion> motion = p_event; motion.is_valid() && map_panning) {
		if (motion->get_button_mask().has_flag(MOUSE_BUTTON_MASK_MIDDLE)) {
			map_center -= motion->get_relative() / map_scale;
			graph_map->queue_redraw();
			graph_map->accept_event();
		} else {
			map_panning = false;
		}
		return;
	}
	const Ref<InputEventMouseButton> click = p_event;
	if (click.is_null()) {
		return;
	}
	const MouseButton button = click->get_button_index();
	const TypedArray<Dictionary> points = watched_graph.is_valid() ?
			watched_graph->get_points() : TypedArray<Dictionary>();
	if (button == MOUSE_BUTTON_MIDDLE) {
		map_panning = click->is_pressed();
		if (map_panning) {
			const MapView view = _map_view(points);
			map_scale = view.scale;
			map_center = (graph_map->get_size() * 0.5 - view.offset) / view.scale;
		}
		graph_map->accept_event();
		return;
	}
	if (button == MOUSE_BUTTON_WHEEL_UP || button == MOUSE_BUTTON_WHEEL_DOWN) {
		if (click->is_pressed()) {
			const MapView view = _map_view(points);
			const Vector2 under_cursor = (click->get_position() - view.offset) / view.scale;
			const real_t factor = button == MOUSE_BUTTON_WHEEL_UP ? 1.17 : 1.0 / 1.17;
			map_scale = std::clamp(view.scale * factor, real_t(0.025), real_t(1024));
			map_center = under_cursor + (graph_map->get_size() * 0.5 - click->get_position()) / map_scale;
			graph_map->queue_redraw();
		}
		graph_map->accept_event();
		return;
	}
	if (!click->is_pressed() || !_route_context() ||
			(tool >= CARVE && tool != SECTION && tool != WALK_ROUTE) || map_panning) {
		return;
	}
	if (button != MOUSE_BUTTON_LEFT || click->is_alt_pressed() || click->is_ctrl_pressed() ||
			click->is_meta_pressed() || click->is_shift_pressed() ||
			click->get_button_mask().has_flag(MOUSE_BUTTON_MASK_RIGHT) ||
			click->get_button_mask().has_flag(MOUSE_BUTTON_MASK_MIDDLE)) {
		return;
	}
	graph_map->grab_focus();
	const Vector2 pointer = click->get_position();
	const MapView view = _map_view(points);
	real_t nearest = 12.0 * 12.0;
	String point;
	for (int index = 0; index < points.size(); ++index) {
		const Dictionary record = points[index];
		const Vector2 marker = view.offset + xz(record.get("position", Vector3())) * view.scale;
		const real_t distance = marker.distance_squared_to(pointer);
		if (distance < nearest) {
			nearest = distance;
			point = record.get("id", String());
		}
	}
	if (tool == DRAW) {
		const int index = _find(points, draft_from);
		const real_t height = index >= 0 ? Vector3(Dictionary(points[index]).get("position", Vector3())).y : 0.0;
		const Vector2 position = (pointer - view.offset) / view.scale;
		_append_point(point, Vector3(position.x, height, position.y));
		graph_map->accept_event();
		return;
	}
	if (tool == SELECT && !point.is_empty()) {
		_select_point(point);
		graph_map->accept_event();
		return;
	}
	if (tool == WALK_ROUTE) {
		_walk_click(point);
		graph_map->accept_event();
		return;
	}
	if (watched_graph.is_null()) {
		return;
	}
	const Dictionary positions = graph_positions(points);
	const TypedArray<Dictionary> passages = watched_graph->get_passages();
	SegmentHit hit;
	nearest = segment_hit_radius * segment_hit_radius;
	for (int index = 0; index < passages.size(); ++index) {
		const Dictionary passage = passages[index];
		const PackedStringArray route = passage.get("points", PackedStringArray());
		for (int segment = 0; segment + 1 < route.size(); ++segment) {
			if (!positions.has(route[segment]) || !positions.has(route[segment + 1])) {
				continue;
			}
			const Vector2 first = view.offset + xz(positions[route[segment]]) * view.scale;
			const Vector2 last = view.offset + xz(positions[route[segment + 1]]) * view.scale;
			const real_t amount = segment_fraction(pointer, first, last);
			const real_t distance = pointer.distance_squared_to(first.lerp(last, amount));
			if (distance < nearest) {
				nearest = distance;
				hit = { index, segment, amount };
			}
		}
	}
	if (hit.passage_index >= 0) {
		if (tool == SECTION) {
			_place_section(hit);
		} else if (tool == INSERT || click->is_double_click()) {
			_insert_point(hit);
		} else {
			_select_segment(hit.passage_index, hit.segment_index);
		}
		graph_map->accept_event();
	}
}

void CaveEditor::_edit_point_coordinate(double p_value, int p_axis) {
	if (watched_graph.is_null()) {
		return;
	}
	const TypedArray<Dictionary> points = watched_graph->get_points();
	const int index = _find(points, selected_point);
	if (index >= 0) {
		Vector3 position = Dictionary(points[index]).get("position", Vector3());
		position[p_axis] = p_value;
		_set_point_position(position);
	}
}

void CaveEditor::_edit_point_profile(double p_value, const StringName &p_property) {
	if (watched_graph.is_null() || !point_profile_supported(watched_graph->get_passages(), selected_point)) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	const int index = _find(points, selected_point);
	if (index >= 0) {
		Dictionary point = points[index];
		point[p_property] = p_value;
		points[index] = point;
		edited->set_points(points);
		_commit_graph("Change Cave Waypoint Section", edited);
	}
}

void CaveEditor::_edit_passage_dimension(double p_value, const StringName &p_property) {
	if (watched_graph.is_null()) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> passages = edited->get_passages();
	const int index = _find(passages, selected_passage);
	if (index >= 0) {
		Dictionary passage = passages[index];
		if (int(passage.get("mode", 0)) != cave::SCENE) {
			passage[p_property] = p_value;
			passages[index] = passage;
			edited->set_passages(passages);
			_commit_graph("Change Cave Passage Dimensions", edited);
		}
	}
}

void CaveEditor::_edit_passage_mode(int p_index) {
	if (watched_graph.is_null() || p_index < cave::TUNNEL || p_index >= cave::SCENE) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> passages = edited->get_passages();
	const int index = _find(passages, selected_passage);
	if (index >= 0) {
		Dictionary passage = passages[index];
		const int current = passage.get("mode", 0);
		if (current == cave::SCENE || current == p_index) {
			return;
		}
		const PackedStringArray route = passage.get("points", PackedStringArray());
		if (p_index == cave::STAIRS && route.size() != 2) {
			if (toolbar != nullptr) {
				toolbar->set_status("Use two waypoints for a stair flight.");
			}
			_sync_graph_dock();
			return;
		}
		passage["mode"] = p_index;
		passages[index] = passage;
		edited->set_passages(passages);
		_commit_graph("Change Cave Passage Terrain", edited);
	}
}


void CaveEditor::_rename_point(const String &p_title) {
	if (watched_graph.is_null()) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	const int index = _find(points, selected_point);
	if (index < 0) {
		return;
	}
	Dictionary point = points[index];
	const String title = p_title.strip_edges();
	if (title.is_empty()) {
		point_title->set_text(point.get("title", selected_point));
		return;
	}
	if (point.get("title", String()) != title) {
		point["title"] = title;
		points[index] = point;
		edited->set_points(points);
		_commit_graph("Rename Cave Waypoint", edited);
	}
}

void CaveEditor::_set_point_role(int p_role) {
	if (watched_graph.is_null()) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	const int selected = _find(points, selected_point);
	if (selected < 0) {
		return;
	}
	const Dictionary current = points[selected];
	const bool is_entry = current.get("role", String()) == String("entry");
	if (is_entry == (p_role == 1)) {
		return;
	}
	if (p_role != 1) {
		if (toolbar != nullptr) {
			toolbar->set_status("Set another waypoint as Entry to move the entrance.");
		}
		_sync_graph_dock();
		return;
	}
	if (!entry_supported(edited->get_passages(), selected_point)) {
		if (toolbar != nullptr) {
			toolbar->set_status("Entry belongs at the end of a single generated passage.");
		}
		return;
	}
	for (int index = 0; index < points.size(); ++index) {
		Dictionary point = points[index];
		if (index == selected || point.get("role", String()) == String("entry")) {
			point["role"] = index == selected ? "entry" : "poi";
			points[index] = point;
		}
	}
	edited->set_points(points);
	_commit_graph("Set Cave Entry", edited);
}

void CaveEditor::_delete_graph_selection() {
	if (watched_graph.is_null()) {
		return;
	}
	Ref<CaveGraph> edited = copy_graph(watched_graph);
	TypedArray<Dictionary> points = edited->get_points();
	TypedArray<Dictionary> passages = edited->get_passages();
	const int point_index = _find(points, selected_point);
	const int passage_index = _find(passages, selected_passage);
	if (point_index >= 0) {
		if (module_socket(passages, selected_point)) {
			if (toolbar != nullptr) {
				toolbar->set_status("A module socket stays attached to its scene passage.");
			}
			return;
		}
		const Dictionary point = points[point_index];
		if (point.get("role", String()) == String("entry") && points.size() > 1) {
			if (toolbar != nullptr) {
				toolbar->set_status("Set another waypoint as Entry first.");
			}
			return;
		}
		PackedInt32Array uses;
		for (int index = 0; index < passages.size(); ++index) {
			const Dictionary passage = passages[index];
			if (PackedStringArray(passage.get("points", PackedStringArray())).has(selected_point)) {
				uses.append(index);
			}
		}
		if (uses.size() == 2) {
			Dictionary first = passages[uses[0]];
			const Dictionary second = passages[uses[1]];
			const PackedStringArray a = first.get("points", PackedStringArray());
			const PackedStringArray b = second.get("points", PackedStringArray());
			const bool matched_stairs = int(first.get("mode", 0)) == cave::STAIRS &&
					int(second.get("mode", 0)) == cave::STAIRS && a.size() == 2 && b.size() == 2 &&
					first.get("width_scale", 1.0) == second.get("width_scale", 1.0) &&
					first.get("ceiling_scale", 1.0) == second.get("ceiling_scale", 1.0) &&
					first.get("stair_width", 1.65) == second.get("stair_width", 1.65);
			if (matched_stairs) {
				const String before = a[a[0] == selected_point ? 1 : 0];
				const String after = b[b[0] == selected_point ? 1 : 0];
				if (before == after) {
					return;
				}
				PackedStringArray joined;
				joined.append(a[1] == selected_point ? before : after);
				joined.append(a[1] == selected_point ? after : before);
				first["points"] = joined;
				passages[uses[0]] = first;
				passages.remove_at(uses[1]);
			} else {
				if (toolbar != nullptr) {
					toolbar->set_status("Keep this connection point until its passages are disconnected.");
				}
				return;
			}
		} else if (uses.size() > 2) {
			if (toolbar != nullptr) {
				toolbar->set_status("Keep this junction until its passages are disconnected.");
			}
			return;
		} else if (uses.size() == 1) {
			const int affected = uses[0];
			Dictionary passage = passages[affected];
			PackedStringArray route = passage.get("points", PackedStringArray());
			for (int index = route.size() - 1; index >= 0; --index) {
				if (route[index] == selected_point) {
					route.remove_at(index);
				}
			}
			if (route.size() >= 2) {
				passage["points"] = route;
				passages[affected] = passage;
			} else {
				passages.remove_at(affected);
			}
		}
		points.remove_at(point_index);
	} else if (passage_index >= 0) {
		passages.remove_at(passage_index);
	} else {
		return;
	}
	edited->set_points(points);
	edited->set_passages(passages);
	if (!passages.is_empty()) {
		const String problem = edited->validate_layout().get("error", String());
		const String previous_problem = watched_graph->validate_layout().get("error", String());
		if (!problem.is_empty() && problem != previous_problem) {
			if (toolbar != nullptr) {
				toolbar->set_status(problem);
			}
			return;
		}
	}
	if (_commit_graph(point_index >= 0 ? "Delete Cave Waypoint" : "Delete Cave Passage", edited)) {
		_select_point(String());
	}
}

} // namespace godot
