#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"

class Button;
class CrimsonTerrain;
class EditorDock;
class Label;
class MeshInstance3D;
class SpinBox;
class VBoxContainer;

class CrimsonTerrainEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonTerrainEditorPlugin, EditorPlugin);

	enum class BrushMode {
		RAISE,
		LOWER,
		FLATTEN,
	};

	EditorDock *dock = nullptr;
	VBoxContainer *create_controls = nullptr;
	VBoxContainer *sculpt_controls = nullptr;
	SpinBox *cells_x = nullptr;
	SpinBox *cells_z = nullptr;
	SpinBox *water_level = nullptr;
	SpinBox *radius = nullptr;
	SpinBox *strength = nullptr;
	Button *world_size_button = nullptr;
	Button *create_button = nullptr;
	Button *sculpt_button = nullptr;
	Button *save_button = nullptr;
	Label *status = nullptr;

	ObjectID terrain_id;
	ObjectID brush_ring_id;
	PackedFloat32Array heights_before_stroke;
	Vector3 last_stamp;
	real_t ring_radius = 0.0;
	real_t flatten_height = 0.0;
	BrushMode brush_mode = BrushMode::RAISE;
	bool stroke_active = false;
	bool has_last_stamp = false;

	CrimsonTerrain *_get_terrain() const;
	void _update_selection();
	void _refresh();
	void _use_world_size();
	void _create_terrain();
	void _save_terrain();
	void _sculpt_toggled(bool p_enabled);
	void _show_brush_ring(CrimsonTerrain *p_terrain, const Vector3 &p_at);
	void _hide_brush_ring();
	void _remove_brush_ring();
	void _apply_brush_stamp(CrimsonTerrain *p_terrain, const Vector3 &p_at);
	void _finish_stroke();

protected:
	void _notification(int p_what);

public:
	EditorPlugin::AfterGUIInput forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) override;
};

#endif // TOOLS_ENABLED
