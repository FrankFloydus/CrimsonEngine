#pragma once

#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <array>
#include <cstdint>
#include <memory>

namespace godot {

class Button;
class Camera3D;
class CaveWorkshop;
class CaveWorkshopBrush;
class CaveWorkshopGizmos;
class CaveWorkshopPoint;
class Control;
class InputEvent;
class Label;
class MarginContainer;
class MeshInstance3D;
class Node3D;

class CaveWorkshopEditor : public EditorPlugin {
	GDCLASS(CaveWorkshopEditor, EditorPlugin)

	enum Tool { SELECT, DRAW, CUTTER, ADDER };
	enum BrushEdit { TRANSFORM, SIZE, PROFILE };

	Ref<CaveWorkshopGizmos> gizmos;
	Control *toolbar = nullptr;
	uint64_t toolbar_id = 0;
	bool toolbar_menu_registered = false;
	MarginContainer *toolbar_band = nullptr;
	Label *status = nullptr;
	Button *add_section = nullptr;
	Button *full_cave = nullptr;
	Button *cutaway = nullptr;
	Button *size_edit = nullptr;
	Button *profile_edit = nullptr;
	std::array<Button *, 4> tools{};
	std::array<Button *, 3> shapes{};
	uint64_t workshop_id = 0;
	uint64_t selected_id = 0;
	uint64_t anchor_id = 0;
	uint64_t path_id = 0;
	uint64_t cursor_id = 0;
	uint64_t native_select_id = 0;
	uint64_t previous_transform_id = 0;
	Tool tool = SELECT;
	BrushEdit brush_edit = TRANSFORM;
	int placement_shape = 0;
	double path_refresh = 0.0;
	String message;

	static CaveWorkshop *workshop_for(Object *object);
	CaveWorkshop *workshop() const;
	CaveWorkshopPoint *anchor() const;
	Node3D *selected() const;
	void setup();
	void teardown();
	void selection_changed();
	void scene_changed(Node *scene);
	void fit_terrain_panel();
	void refresh_toolbar();
	void preview_finished(bool ok, const String &detail);
	void request_tool(int next);
	void finish_tool();
	void choose_shape(int shape);
	void add_profile_section();
	void set_view(bool roof_cutaway);
	void request_brush_edit(int editing);
	void leave_brush_edit(bool restore_tool);
	void select_node(Node3D *item);
	void update_path();
	void update_cursor(Camera3D *camera, const Vector2 &screen);
	bool placement_at(Camera3D &camera, const Vector2 &screen, Vector3 &position) const;
	CaveWorkshopPoint *pick_point(Camera3D &camera, const Vector2 &screen) const;
	void draw_at(Camera3D &camera, const Vector2 &screen);
	void place_brush(Camera3D &camera, const Vector2 &screen);
	void add_node(Node3D *node, const String &action);

protected:
	static void _bind_methods() {}
	void _notification(int what);

public:
	~CaveWorkshopEditor() override;
	String _get_plugin_name() const override { return "Cave Workshop"; }
	bool _handles(Object *object) const override;
	void _edit(Object *object) override;
	void _make_visible(bool visible) override;
	void _shortcut_input(const Ref<InputEvent> &event) override;
	int32_t _forward_3d_gui_input(Camera3D *camera, const Ref<InputEvent> &event) override;
};

} // namespace godot
