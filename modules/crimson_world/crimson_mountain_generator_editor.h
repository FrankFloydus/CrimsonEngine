#pragma once

#ifdef TOOLS_ENABLED

#include "core/object/script_language.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/plugins/editor_plugin.h"
#include "scene/resources/mesh.h"
#include "scene/resources/weather_material_3d.h"

class Button;
class Camera3D;
class CrimsonAuthoringPreviewCamera;
class EditorFileDialog;
class EditorResourcePicker;
class HSlider;
class Label;
class MeshInstance3D;
class Node3D;
class OptionButton;
class Timer;
class UndoRedo;
class VBoxContainer;
class Window;

class CrimsonMountainGeneratorEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonMountainGeneratorEditorPlugin, EditorPlugin);

	Window *window = nullptr;
	EditorFileDialog *save_dialog = nullptr;
	Ref<EditorInspectorPlugin> formation_inspector;
	EditorFileDialog *formation_save_dialog = nullptr;
	ObjectID formation_to_save;
	ObjectID density_pick_target;
	ObjectID density_pick_button;
	Ref<EditorInspectorPlugin> cliff_inspector;
	EditorFileDialog *cliff_save_dialog = nullptr;
	ObjectID cliff_to_save;
	ObjectID cliff_draw_target;
	ObjectID cliff_draw_button;
	ObjectID cliff_draw_camera;
	ObjectID cliff_draw_surface;
	ObjectID cliff_draw_preview;
	Vector<ObjectID> cliff_draw_terrains;
	PackedVector3Array cliff_samples;
	Vector2 cliff_sample_pixel;
	bool cliff_stroke_blocked = false;
	uint64_t cliff_preview_at = 0;
	OptionButton *preset = nullptr;
	HSlider *seed = nullptr;
	HSlider *dimensions[3] = {};
	VBoxContainer *erosion_fields = nullptr;
	VBoxContainer *boulder_fields = nullptr;
	VBoxContainer *scatter_fields = nullptr;
	VBoxContainer *rock_profile_fields = nullptr;
	VBoxContainer *rock_top_fields = nullptr;
	EditorResourcePicker *material_picker = nullptr;
	EditorResourcePicker *base_color_picker = nullptr;
	EditorInspector *material_inspector = nullptr;
	Camera3D *camera = nullptr;
	CrimsonAuthoringPreviewCamera *preview_panel = nullptr;
	MeshInstance3D *preview_mountain = nullptr;
	Timer *preview_timer = nullptr;
	Label *status = nullptr;
	Button *save_button = nullptr;
	Button *undo_button = nullptr;
	Button *redo_button = nullptr;
	UndoRedo *history = nullptr;

	Dictionary presets;
	Dictionary shape_options;
	Dictionary generated_options;
	Ref<ArrayMesh> generated;
	Ref<WeatherMaterial3D> default_material;
	Ref<WeatherMaterial3D> surface_material;
	Ref<ShaderMaterial> preview_render_material;
	Ref<Script> weather_material_bridge;
	Dictionary default_uv_state;

	struct ParameterField {
		StringName key;
		HSlider *input = nullptr;
	};
	Vector<ParameterField> parameters;

	HSlider *_add_parameter(VBoxContainer *p_container, const StringName &p_key, const StringName &p_name, const String &p_caption, double p_min, double p_max, double p_step, double p_default, const String &p_suffix = String());
	void _build_window();
	void _show_window();
	void _apply_preset();
	void _shape_input_changed(const StringName &p_key, const String &p_label);
	void _record_shape_options(const Dictionary &p_options, const String &p_action_name, bool p_merge = false);
	void _set_shape_options(const Dictionary &p_options);
	void _update_history_controls();
	void _settings_changed();
	Dictionary _settings() const;
	void _refresh_preview();
	void _load_default_material();
	void _update_default_uv_scale();
	void _select_material(const Ref<Resource> &p_resource);
	void _set_surface_material(const Ref<WeatherMaterial3D> &p_material, const Dictionary &p_default_uv_state);
	void _select_base_color(const Ref<Resource> &p_resource);
	void _refresh_base_color_picker();
	void _set_preview_background(const Color &p_color);
	void _store_preview_background();
	void _reroll_seed();
	void _choose_save_path();
	void _save_asset(const String &p_path);
	void _reroll_formation_seed(ObjectID p_formation);
	void _choose_formation_save_path(ObjectID p_formation);
	void _save_formation_scene(const String &p_path);
	void _toggle_density_picker(ObjectID p_formation, ObjectID p_button);
	void _cancel_density_picker();
	void _density_selection_changed();
	void _toggle_cliff_draw(ObjectID p_formation, ObjectID p_button);
	void _cancel_cliff_draw();
	void _clear_cliff_stroke(ObjectID p_formation);
	void _finish_cliff_stroke();
	void _sample_cliff_stroke(Node3D *p_surface, Camera3D *p_camera, const Vector2 &p_pixel, const Vector3 &p_hit);
	void _build_cliff_path(Node3D *p_surface, const Transform3D &p_placement, PackedVector3Array &r_points, PackedVector2Array &r_grades, PackedVector2Array &r_outer_grades) const;
	void _update_cliff_stroke_preview(Node3D *p_surface);
	AfterGUIInput _cliff_draw_input(Camera3D *p_camera, const Ref<InputEvent> &p_event);
	void _choose_cliff_save_path(ObjectID p_formation);
	void _save_cliff_scene(const String &p_path);
	void _apply_drift_footprint(ObjectID p_formation);

protected:
	void _notification(int p_what);

public:
	void input(const Ref<InputEvent> &p_event) override;
	AfterGUIInput forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) override;
	void forward_3d_force_draw_over_viewport(Control *p_overlay) override;
};

#endif // TOOLS_ENABLED
