#ifndef CAVE_NATIVE_EDITOR_H
#define CAVE_NATIVE_EDITOR_H

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace godot {

class BaseMaterial3D;
class AcceptDialog;
class Button;
class Cave;
class CaveEditorUI;
class CaveGraph;
class CaveSculpt;
class CaveSculptInspector;
class CaveSection;
class CaveWaypointEdit;
class CaveWaypointInspector;
struct CaveEditorMarkerState;
struct CaveEditorShapeHandleState;
struct CaveEditorSlice;
struct CaveEditorVolumeState;
class EditorFileDialog;
class BaseButton;
class Label;
class LineEdit;
class MeshInstance3D;
class OptionButton;
class ShaderMaterial;
class SpinBox;
class VBoxContainer;

class CaveEditor : public EditorPlugin {
	GDCLASS(CaveEditor, EditorPlugin)

	enum Tool {
		SELECT,
		DRAW,
		INSERT,
		CARVE,
		ADD_ROCK,
		PILLAR,
		BOULDER,
		DOORWAY,
		CLEARANCE,
		SHELF,
		SECTION,
		WALK_ROUTE,
	};

	struct SegmentHit {
		int passage_index = -1;
		int segment_index = -1;
		real_t fraction = 0.5;
	};

	struct PointDrag {
		String id;
		Vector3 position;
		Vector3 offset;
		Vector2 press;
		bool moved = false;
	};

	struct Ray {
		Vector3 origin;
		Vector3 direction;
	};

	struct MapView {
		Vector2 offset;
		real_t scale;
	};

	struct SectionDrag {
		int handle = -1;
		Vector3 origin;
		Vector3 direction;
		real_t initial_value = 0.0;
		real_t initial_parameter = 0.0;
	};

	struct PointProfileDrag {
		int axis = -1;
		String point;
		Vector3 origin, direction;
		Vector2 press, screen_direction;
		real_t initial_parameter = 0;
		real_t initial_value = 1;
		real_t metres_per_scale = 1;
		real_t metres_per_pixel = 0;
		Ref<CaveGraph> original, draft;
	};

	CaveEditorUI *toolbar = nullptr;
	Ref<CaveSculptInspector> sculpt_inspector;
	Ref<CaveWaypointInspector> waypoint_inspector;
	VBoxContainer *graph_dock = nullptr;
	Control *graph_map = nullptr;
	Vector2 map_center;
	real_t map_scale = 0.0;
	bool map_panning = false;
	Label *graph_selection_label = nullptr;
	LineEdit *point_title = nullptr;
	OptionButton *point_role = nullptr;
	Button *delete_selection = nullptr;
	Button *attach_module = nullptr;
	Control *point_fields = nullptr;
	Control *point_profile_fields = nullptr;
	Control *passage_fields = nullptr;
	SpinBox *point_x = nullptr;
	SpinBox *point_y = nullptr;
	SpinBox *point_z = nullptr;
	SpinBox *point_width = nullptr;
	SpinBox *point_ceiling = nullptr;
	OptionButton *terrain = nullptr;
	SpinBox *width = nullptr;
	SpinBox *ceiling = nullptr;
	SpinBox *stairs_width = nullptr;

	uint64_t cave_instance = 0;
	uint64_t target_instance = 0;
	uint64_t guide_instance = 0;
	uint64_t ghost_instance = 0;
	uint64_t clearance_instance = 0;
	uint64_t shelf_preview_instance = 0;
	uint64_t section_guide_instance = 0;
	uint64_t section_placement_instance = 0;
	uint64_t point_profile_guide_instance = 0;
	uint64_t walk_guide_instance = 0;
	uint64_t last_camera = 0;
	uint64_t stock_select_button = 0;
	uint64_t stock_move_button = 0;
	uint64_t stock_transform_button = 0;
	uint64_t stock_rotate_button = 0;
	uint64_t stock_scale_button = 0;
	uint64_t stock_local_button = 0;
	uint64_t stock_trackball_button = 0;
	struct StockBoundsCamera {
		uint64_t instance = 0;
		uint32_t configured_mask = 0;
	};
	std::array<StockBoundsCamera, 4> stock_bounds_cameras;
	bool stock_bounds_suppressed = false;
	Vector2 last_cursor;
	Tool tool = SELECT;
	Ref<CaveGraph> watched_graph;
	Ref<BaseMaterial3D> guide_material;
	Ref<ShaderMaterial> ghost_material;
	Dictionary segment_issues;
	String selected_point;
	String selected_passage;
	int selected_segment = -1;
	String draft_from;
	String draft_passage;
	String scene_anchor;
	EditorFileDialog *scene_module_picker = nullptr;
	EditorFileDialog *bake_picker = nullptr;
	AcceptDialog *volume_settings_dialog = nullptr;
	uint64_t bake_source = 0;
	PointDrag drag;
	SectionDrag section_drag;
	PointProfileDrag point_profile_drag;
	bool section_handles_visible = false;
	PackedVector3Array shelf_points, shelf_normals;
	float shelf_protrusion = 0.85f;
	bool shelf_drawing = false, shelf_pulling = false;
	String walk_from, walk_to;
	std::shared_ptr<CaveEditorSlice> local_slice;
	std::shared_ptr<CaveEditorMarkerState> entity_markers;
	std::shared_ptr<CaveEditorShapeHandleState> shape_handles;
	std::shared_ptr<CaveEditorVolumeState> volume_state;
	double volume_update_delay = 0.0;

	void _setup();
	void _teardown();
	void _selection_changed();
	void _sync_stock_selection_bounds(const TypedArray<Node> &selection);
	void _update_stock_selection_bounds();
	void _restore_stock_selection_bounds();
	void _scene_changed(Node *p_scene);
	void _history_changed();
	void _set_context(Cave *p_cave, Node *p_target);
	void _watch_graph();
	void _graph_changed();
	void _update_toolbar();
	void _preview_finished(bool p_ok, const String &p_status);
	bool _in_edited_scene(Node *p_node) const;

	Cave *_cave() const;
	Node *_target() const;
	bool _route_context() const;
	void _focus_route();
	BaseButton *_stock_tool_button(uint64_t &stored, const StringName &shortcut) const;
	bool _stock_transform_at(Camera3D &camera, const Vector2 &screen);
	void _use_stock_select(bool force = false);
	Camera3D *_marker_camera() const;
	MeshInstance3D *_guide() const;
	MeshInstance3D *_ghost() const;
	static Cave *_cave_for(Object *p_object);
	void _change_tool(int p_tool);
	void _request_tool(int p_tool);
	void _set_live(bool p_enabled);
	void _set_cutaway(bool p_enabled);
	void _rebuild();
	void _run_action(int action);
	void _toggle_local_cutaway();
	void _set_local_cutaway_distance(double distance);
	void _refresh_local_cutaway();
	void _clear_local_cutaway();
	void _poll_local_cutaway();
	bool _local_cutaway_active() const;
	double _local_cutaway_distance() const;
	void _fit_selected_scene();
	void _open_bake_picker();
	void _save_bake_file(const String &path);
	void _open_volume_settings();
	void _set_volume_setting(const Variant &value, const StringName &key);
	void _volume_settings_changed();
	void _update_volume_guides();
	void _clear_volume_guides();
	int32_t _shelf_input(Camera3D *camera, const Ref<InputEvent> &event);
	void _clear_shelf();
	void _walk_click(const String &point_id);
	void _clear_walk();
	void _walk_ready(bool ok);
	void _place_section(const SegmentHit &hit);
	SegmentHit _pick_section_surface(Camera3D *camera, const Vector2 &screen) const;
	void _update_section_placement(Camera3D *camera, const Vector2 &screen);
	void _clear_section_placement();
	void _show_section_guide();
	void _clear_section_guide();
	int32_t _section_input(Camera3D *camera, const Ref<InputEvent> &event);
	void _finish_section_drag(bool commit);
	void _update_point_profile_guide();
	void _clear_point_profile_guide();
	int32_t _point_profile_input(Camera3D *camera, const Ref<InputEvent> &event);
	void _finish_point_profile_drag(bool commit);

	static Ray _local_ray(const Cave *p_cave, const Camera3D *p_camera, const Vector2 &p_screen);
	static bool _visible_at(Cave *p_cave, Camera3D *p_camera, const Vector3 &p_at);
	String _pick_point(Camera3D *p_camera, const Vector2 &p_screen) const;
	SegmentHit _pick_segment(Camera3D *p_camera, const Vector2 &p_screen) const;
	void _update_guide();
	void _clear_guide();
	void _update_ghost(Camera3D *p_camera, const Vector2 &p_screen);
	void _clear_ghost();
	void _update_clearance(Camera3D *camera, const Vector2 &screen);
	void _clear_clearance();
	void _update_entity_markers(Camera3D *camera);
	void _clear_entity_markers();
	Node *_pick_entity_marker(Camera3D *camera, const Vector2 &screen) const;
	String _pick_module_marker(Camera3D *camera, const Vector2 &screen) const;
	void _update_shape_handles(Camera3D *camera);
	void _clear_shape_handles();
	int32_t _shape_handle_input(Camera3D *camera, const Ref<InputEvent> &event);
	CaveSculpt *_pick_sculpt(Camera3D *p_camera, const Vector2 &p_screen) const;
	void _select_entity(Node *entity);
	static void _configure_sculpt(CaveSculpt *p_sculpt, Tool p_tool);
	static Transform3D _sculpt_transform(Tool p_tool, const Vector3 &p_size, const Dictionary &p_hit);
	bool _place_sculpt(Camera3D *p_camera, const Vector2 &p_screen);

	static int _find(const TypedArray<Dictionary> &p_records, const String &p_id);
	static String _next_id(const TypedArray<Dictionary> &p_records, const String &p_prefix);
	Dictionary _active_passage() const;
	void _select_point(const String &p_id);
	void _inspect_waypoint(const String &p_id);
	void _sync_waypoints();
	void _waypoint_edited(const StringName &property, uint64_t p_instance);
	void _waypoint_entry_requested(uint64_t p_instance);
	void _select_segment(int p_passage, int p_segment);
	bool _draw_point(Camera3D *p_camera, const Vector2 &p_screen);
	bool _append_point(const String &p_target, const Vector3 &p_position);
	bool _insert_point(const SegmentHit &p_hit);
	void _begin_drag(Camera3D *p_camera, const Vector2 &p_screen, const String &p_id);
	void _drag_point(Camera3D *p_camera, const Vector2 &p_screen);
	void _end_drag();
	bool _commit_graph(const String &p_action, const Ref<CaveGraph> &p_replacement);
	void _set_point_position(const Vector3 &p_position);

	void _setup_graph_dock();
	MapView _map_view(const TypedArray<Dictionary> &p_points) const;
	void _fit_map();
	void _draw_map();
	void _map_input(const Ref<InputEvent> &p_event);
	void _sync_graph_dock();
	void _edit_point_coordinate(double p_value, int p_axis);
	void _edit_point_profile(double p_value, const StringName &p_property);
	void _rename_point(const String &p_title);
	void _set_point_role(int p_role);
	void _delete_graph_selection();
	void _edit_passage_dimension(double p_value, const StringName &p_property);
	void _edit_passage_mode(int p_index);
	void _open_module_picker();
	void _attach_module_file(const String &p_path);

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	~CaveEditor() override;
	String _get_plugin_name() const override;
	bool _handles(Object *p_object) const override;
	void _edit(Object *p_object) override;
	void _make_visible(bool p_visible) override;
	void _shortcut_input(const Ref<InputEvent> &p_event) override;
	int32_t _forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) override;
};

} // namespace godot

#endif
