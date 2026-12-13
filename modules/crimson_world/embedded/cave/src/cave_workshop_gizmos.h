#pragma once

#include <godot_cpp/classes/editor_node3d_gizmo_plugin.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace godot {

class CaveWorkshopBrush;
class Node3D;

class CaveWorkshopGizmos : public EditorNode3DGizmoPlugin {
	GDCLASS(CaveWorkshopGizmos, EditorNode3DGizmoPlugin)

public:
	enum BrushMode { TRANSFORM, SIZE, PROFILE };
	void set_authoring_target(Node3D *node);
	void set_brush_mode(CaveWorkshopBrush *brush, BrushMode mode, int preferred_section = -1);
	int get_active_section() const { return active_section; }
	bool is_drag_active() const { return drag.node != 0; }
	void end_handle_gesture() { drag = {}; }

private:
	struct Drag {
		uint64_t node = 0;
		int id = -1;
		Vector3 at;
		Vector3 axis;
		Variant before;
		double units_per_metre = 1.0;
	};

	Drag drag;
	uint64_t authoring_target = 0;
	uint64_t brush_instance = 0;
	BrushMode brush_mode = TRANSFORM;
	int active_section = -1;
	bool materials_ready = false;
	void _prepare_materials();

protected:
	static void _bind_methods();

public:
	String _get_gizmo_name() const override;
	bool _has_gizmo(Node3D *node) const override;
	void _redraw(const Ref<EditorNode3DGizmo> &gizmo) override;
	String _get_handle_name(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary) const override;
	Variant _get_handle_value(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary) const override;
	void _begin_handle_action(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary) override;
	void _set_handle(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary, Camera3D *camera,
			const Vector2 &screen_position) override;
	void _commit_handle(const Ref<EditorNode3DGizmo> &gizmo, int32_t id, bool secondary, const Variant &restore,
			bool cancel) override;
};

} // namespace godot
