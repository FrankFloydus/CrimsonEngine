#pragma once

#ifdef TOOLS_ENABLED

#include "core/templates/vector.h"
#include "editor/plugins/editor_plugin.h"

class Button;
class CheckBox;
class ColorRect;
class CrimsonTerrain;
class EditorDock;
class EditorFileDialog;
class EditorResourcePicker;
class Label;
class MeshInstance3D;
class OptionButton;
class Resource;
class SpinBox;
class TabContainer;
class Texture2D;
class TextureRect;
class VBoxContainer;

class CrimsonTerrainEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonTerrainEditorPlugin, EditorPlugin);

	enum class BrushMode {
		RAISE,
		LOWER,
		FLATTEN,
		SMOOTH,
		MOUNTAIN,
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
	TabContainer *tabs = nullptr;
	OptionButton *sculpt_tool = nullptr;
	SpinBox *cells_x = nullptr;
	SpinBox *cells_z = nullptr;
	SpinBox *water_level = nullptr;
	SpinBox *edit_water_level = nullptr;
	SpinBox *sculpt_falloff = nullptr;
	SpinBox *smooth_strength = nullptr;
	SpinBox *mountain_width = nullptr;
	SpinBox *mountain_rise = nullptr;
	SpinBox *radius = nullptr;
	SpinBox *strength = nullptr;
	SpinBox *paint_radius = nullptr;
	SpinBox *paint_strength = nullptr;
	SpinBox *paint_falloff = nullptr;
	SpinBox *paint_opacity = nullptr;
	Button *world_size_button = nullptr;
	Button *create_button = nullptr;
	Button *edit_button = nullptr;
	Button *done_button = nullptr;
	Button *add_material_button = nullptr;
	Button *replace_material_button = nullptr;
	Button *inspect_material_button = nullptr;
	Button *restore_auto_button = nullptr;
	Label *sculpt_spacing = nullptr;
	CheckBox *auto_enabled = nullptr;
	VBoxContainer *auto_settings = nullptr;
	EditorResourcePicker *auto_rock = nullptr;
	EditorResourcePicker *auto_mud = nullptr;
	SpinBox *rock_start_slope = nullptr;
	SpinBox *rock_full_slope = nullptr;
	SpinBox *shore_height = nullptr;
	Button *save_button = nullptr;
	Vector<PaintLayerTile> paint_layer_tiles;
	EditorFileDialog *material_dialog = nullptr;
	Label *status = nullptr;

	ObjectID terrain_id;
	ObjectID brush_ring_id;
	ObjectID mountain_preview_id;
	ObjectID locked_scene_id;
	ObjectID material_dialog_terrain_id;
	int material_dialog_layer = 0;
	int selected_paint_layer = 0;
	PackedFloat32Array heights_before_stroke;
	Dictionary paint_before_stroke;
	Vector3 last_stamp;
	Vector<Vector3> mountain_points;
	real_t ring_radius = 0.0;
	real_t ring_inner_radius = 0.0;
	real_t flatten_height = 0.0;
	BrushMode brush_mode = BrushMode::RAISE;
	bool editing = false;
	bool stroke_active = false;
	bool has_last_stamp = false;

	CrimsonTerrain *_get_terrain() const;
	void _update_selection();
	void _refresh();
	void _use_world_size();
	void _create_terrain();
	void _save_terrain();
	void _set_editing(bool p_enabled);
	void _tab_changed(int p_tab);
	void _tab_clicked(int p_tab);
	void _sculpt_tool_changed(int p_index);
	bool _is_painting() const;
	void _set_water_level(double p_value);
	void _set_auto_enabled(bool p_enabled);
	void _set_auto_material(const Ref<Resource> &p_resource, bool p_rock);
	void _set_auto_slope(double p_value, bool p_start);
	void _set_shore_height(double p_value);
	void _set_terrain_property(const StringName &p_property, const Variant &p_value);
	void _refresh_auto_settings();
	void _refresh_paint_layers();
	void _select_paint_layer(int p_layer);
	void _choose_paint_material(bool p_replace);
	void _paint_material_selected(const String &p_path);
	void _inspect_paint_material();
	void _paint_material_preview_ready(const String &p_path, const Ref<Texture2D> &p_preview, const Ref<Texture2D> &p_small, int p_layer, ObjectID p_material);
	void _show_mountain_preview(CrimsonTerrain *p_terrain);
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
