#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"
#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "scene/resources/mesh.h"

class Button;
class Camera3D;
class CrimsonAuthoringPreviewCamera;
class EditorFileDialog;
class EditorInspector;
class EditorResourcePicker;
class Label;
class MeshInstance3D;
class OptionButton;
class SpinBox;
class Timer;
class UndoRedo;
class VBoxContainer;
class Window;

class CrimsonMountainGeneratorEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonMountainGeneratorEditorPlugin, EditorPlugin);

	Window *window = nullptr;
	EditorFileDialog *save_dialog = nullptr;
	OptionButton *preset = nullptr;
	SpinBox *seed = nullptr;
	SpinBox *dimensions[3] = {};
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
	Ref<LegacySpecularMaterial3D> default_material;
	Ref<LegacySpecularMaterial3D> surface_material;

	struct ParameterField {
		StringName key;
		SpinBox *input = nullptr;
		double default_value = 0.0;
	};
	Vector<ParameterField> parameters;

	void _add_parameter(VBoxContainer *p_container, const StringName &p_key, const StringName &p_name, const String &p_caption, double p_min, double p_max, double p_step, double p_default);
	void _build_window();
	void _show_window();
	void _apply_preset();
	void _shape_input_changed(const String &p_label);
	void _record_shape_options(const Dictionary &p_options, const String &p_action_name, bool p_merge = false);
	void _set_shape_options(const Dictionary &p_options);
	void _update_history_controls();
	void _settings_changed();
	Dictionary _settings() const;
	void _refresh_preview();
	void _load_default_material();
	void _select_material(const Ref<Resource> &p_resource);
	void _set_surface_material(const Ref<LegacySpecularMaterial3D> &p_material);
	void _select_base_color(const Ref<Resource> &p_resource);
	void _refresh_base_color_picker();
	void _set_preview_background(const Color &p_color);
	void _store_preview_background();
	void _reroll_seed();
	void _choose_save_path();
	void _save_mountain(const String &p_path);

protected:
	void _notification(int p_what);
};

#endif // TOOLS_ENABLED
