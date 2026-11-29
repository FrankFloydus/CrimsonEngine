#pragma once

#ifdef TOOLS_ENABLED

#include "editor/plugins/editor_plugin.h"

class Button;
class Camera3D;
class ColorPickerButton;
class CrimsonAuthoringPreviewCamera;
class EditorFileDialog;
class Label;
class Node3D;
class OptionButton;
class SpinBox;
class SubViewport;
class Timer;
class Window;

class CrimsonPlantVariationsEditorPlugin : public EditorPlugin {
	GDCLASS(CrimsonPlantVariationsEditorPlugin, EditorPlugin);

	Window *window = nullptr;
	EditorFileDialog *save_dialog = nullptr;
	OptionButton *season = nullptr;
	OptionButton *category = nullptr;
	OptionButton *preset = nullptr;
	OptionButton *form = nullptr;
	OptionButton *appearance = nullptr;
	Array catalogue;
	SpinBox *seed = nullptr;
	SpinBox *card_percentage = nullptr;
	SpinBox *height = nullptr;
	SpinBox *spread = nullptr;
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
	void _settings_changed();
	Dictionary _settings() const;
	void _refresh_preview();
	void _reroll_seed();
	void _choose_save_path();
	void _save_plant(const String &p_path);

protected:
	void _notification(int p_what);
};

#endif // TOOLS_ENABLED
