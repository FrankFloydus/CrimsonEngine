#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"

class Button;
class Camera3D;
class CheckBox;
class ColorPickerButton;
class CrimsonAuthoringPreviewCamera;
class EditorFileDialog;
class EditorInspectorPlugin;
class EditorNode3DGizmoPlugin;
class HSlider;
class Label;
class Node3D;
class OptionButton;
class SubViewport;
class Timer;
class Window;

class CrimsonPlantVariationsEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonPlantVariationsEditorPlugin, EditorPlugin);

	Window *window = nullptr;
	EditorFileDialog *save_dialog = nullptr;
	Ref<EditorInspectorPlugin> formation_inspector;
	Ref<EditorNode3DGizmoPlugin> formation_gizmo;
	EditorFileDialog *formation_save_dialog = nullptr;
	ObjectID formation_to_save;
	OptionButton *season = nullptr;
	OptionButton *category = nullptr;
	OptionButton *preset = nullptr;
	OptionButton *form = nullptr;
	OptionButton *appearance = nullptr;
	Array catalogue;
	HSlider *seed = nullptr;
	HSlider *card_percentage = nullptr;
	HSlider *height = nullptr;
	HSlider *spread = nullptr;
	CheckBox *receive_weather = nullptr;
	CheckBox *wind_enabled = nullptr;
	SubViewport *preview = nullptr;
	CrimsonAuthoringPreviewCamera *preview_panel = nullptr;
	ColorPickerButton *preview_background = nullptr;
	Camera3D *camera = nullptr;
	Node3D *preview_plant = nullptr;
	Timer *preview_timer = nullptr;
	Label *status = nullptr;
	Button *save_button = nullptr;

	void _build_window();
	void _show_window();
	void _close_window();
	void _set_preview_background(const Color &p_color);
	void _store_preview_background();
	void _categories_changed();
	void _presets_changed();
	void _form_changed();
	void _settings_changed();
	Dictionary _settings() const;
	void _refresh_preview();
	void _reroll_seed();
	void _choose_save_path();
	void _save_plant(const String &p_path);
	void _reroll_formation_seed(ObjectID p_formation);
	void _choose_formation_save_path(ObjectID p_formation);
	void _save_formation_scene(const String &p_path);

protected:
	void _notification(int p_what);
};

#endif // TOOLS_ENABLED
