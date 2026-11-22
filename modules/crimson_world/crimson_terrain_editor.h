#pragma once

#ifdef TOOLS_ENABLED

#include "core/templates/vector.h"
#include "editor/plugins/editor_plugin.h"

class Button;
class ColorRect;
class CrimsonTerrain;
class EditorDock;
class EditorFileDialog;
class Label;
class MeshInstance3D;
class SpinBox;
class TextureRect;
class VBoxContainer;

class CrimsonTerrainEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonTerrainEditorPlugin, EditorPlugin);

	enum class BrushMode {
		RAISE,
		LOWER,
		FLATTEN,
		PAINT,
	};

	struct PaintLayerTile {
		Button *button = nullptr;
		TextureRect *thumbnail = nullptr;
		Label *caption = nullptr;
		ColorRect *selection = nullptr;
	};

	EditorDock *dock = nullptr;
	VBoxContainer *create_controls = nullptr;
	VBoxContainer *terrain_controls = nullptr;
	VBoxContainer *sculpt_settings = nullptr;
	VBoxContainer *paint_settings = nullptr;
	SpinBox *cells_x = nullptr;
	SpinBox *cells_z = nullptr;
	SpinBox *water_level = nullptr;
	SpinBox *radius = nullptr;
	SpinBox *strength = nullptr;
	SpinBox *paint_radius = nullptr;
	SpinBox *paint_strength = nullptr;
	SpinBox *paint_falloff = nullptr;
	SpinBox *paint_opacity = nullptr;
	Button *world_size_button = nullptr;
	Button *create_button = nullptr;
	Button *sculpt_button = nullptr;
	Button *paint_button = nullptr;
	Button *add_texture_button = nullptr;
	Button *replace_texture_button = nullptr;
	Button *save_button = nullptr;
	Vector<PaintLayerTile> paint_layer_tiles;
	EditorFileDialog *texture_dialog = nullptr;
	Label *status = nullptr;

	ObjectID terrain_id;
	ObjectID brush_ring_id;
	ObjectID texture_dialog_terrain_id;
	int texture_dialog_layer = 0;
	int selected_paint_layer = 0;
	PackedFloat32Array heights_before_stroke;
	Dictionary paint_before_stroke;
	Vector3 last_stamp;
	real_t ring_radius = 0.0;
	real_t ring_inner_radius = 0.0;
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
	void _brush_toggled(bool p_enabled, bool p_paint);
	void _refresh_paint_layers();
	void _select_paint_layer(int p_layer);
	void _choose_paint_texture(bool p_replace);
	void _paint_texture_selected(const String &p_path);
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
