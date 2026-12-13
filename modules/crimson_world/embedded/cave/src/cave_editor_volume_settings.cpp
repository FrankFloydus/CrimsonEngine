#include "cave_editor.h"

#include "cave_editor_ui.h"

#include <godot_cpp/classes/accept_dialog.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/color_picker_button.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

constexpr char VISIBILITY[] = "cave/volume_display/visibility";
constexpr char FILL_OPACITY[] = "cave/volume_display/fill_opacity";
constexpr char OUTLINE_OPACITY[] = "cave/volume_display/outline_opacity";
constexpr char HIDDEN_OPACITY[] = "cave/volume_display/hidden_outline_opacity";
constexpr char ADD_COLOR[] = "cave/volume_display/add_color";
constexpr char CARVE_COLOR[] = "cave/volume_display/carve_color";

Ref<EditorSettings> editor_settings() {
	const EditorInterface *editor = EditorInterface::get_singleton();
	return editor != nullptr ? editor->get_editor_settings() : Ref<EditorSettings>();
}

Variant setting(const Ref<EditorSettings> &settings, const String &key) {
	return settings->has_setting(key) ? settings->get_setting(key) : Variant();
}

float opacity(const Variant &value, float fallback) {
	if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
		return fallback;
	}
	const double number = value;
	return std::isfinite(number) ? static_cast<float>(std::clamp(number, 0.0, 1.0)) : fallback;
}

Color color(const Variant &value, const Color &fallback) {
	if (value.get_type() != Variant::COLOR) {
		return fallback;
	}
	const Color input = value;
	if (!std::isfinite(input.r) || !std::isfinite(input.g) || !std::isfinite(input.b)) {
		return fallback;
	}
	return Color(std::clamp(input.r, 0.0f, 1.0f), std::clamp(input.g, 0.0f, 1.0f),
			std::clamp(input.b, 0.0f, 1.0f));
}

void append_field(VBoxContainer *body, const String &name, Control *field, float width) {
	auto *row = memnew(HBoxContainer);
	auto *label = memnew(Label);
	label->set_text(name);
	label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(label);
	field->set_custom_minimum_size(Vector2(width, 0));
	field->set("accessibility_name", name);
	row->add_child(field);
	body->add_child(row);
}

} // namespace

CaveVolumeStyle CaveVolumeStyle::read() {
	CaveVolumeStyle style;
	const auto settings = editor_settings();
	if (settings.is_null()) {
		return style;
	}
	const Variant visibility = setting(settings, VISIBILITY);
	if (visibility.get_type() == Variant::INT) {
		// Both legacy "All" and "Selected" now use selection-only display.
		style.enabled = int64_t(visibility) != 2;
	}
	style.fill_opacity = opacity(setting(settings, FILL_OPACITY), style.fill_opacity);
	style.outline_opacity = opacity(setting(settings, OUTLINE_OPACITY), style.outline_opacity);
	style.hidden_outline_opacity = opacity(setting(settings, HIDDEN_OPACITY), style.hidden_outline_opacity);
	style.add_color = color(setting(settings, ADD_COLOR), style.add_color);
	style.carve_color = color(setting(settings, CARVE_COLOR), style.carve_color);
	return style;
}

void CaveEditor::_open_volume_settings() {
	if (_cave() == nullptr || toolbar == nullptr) {
		return;
	}
	const float scale = toolbar->get_theme_default_base_scale();
	if (volume_settings_dialog == nullptr) {
		volume_settings_dialog = memnew(AcceptDialog);
		volume_settings_dialog->set_name("CaveVolumeDisplayDialog");
		volume_settings_dialog->set_title("Cave Volume Display");
		volume_settings_dialog->set_ok_button_text("Done");
		add_child(volume_settings_dialog);
		auto *body = memnew(VBoxContainer);
		body->add_theme_constant_override("separation", int(7 * scale));
		volume_settings_dialog->add_child(body);

		auto *visibility = memnew(CheckButton);
		visibility->set_name("VolumeVisibility");
		visibility->connect("toggled", callable_mp(this, &CaveEditor::_set_volume_setting).bind(StringName(VISIBILITY)));
		append_field(body, "Show selected shapes", visibility, 115 * scale);

		const auto append_opacity = [&](const char *name, const char *label, const char *key) {
			auto *control = memnew(SpinBox);
			control->set_name(name);
			control->set_min(0.0);
			control->set_max(100.0);
			control->set_step(0.5);
			control->set_suffix("%");
			control->connect("value_changed", callable_mp(this, &CaveEditor::_set_volume_setting).bind(StringName(key)));
			append_field(body, label, control, 115 * scale);
		};
		append_opacity("FillOpacity", "Fill opacity", FILL_OPACITY);
		append_opacity("OutlineOpacity", "Visible outline opacity", OUTLINE_OPACITY);
		append_opacity("HiddenOutlineOpacity", "Hidden outline opacity", HIDDEN_OPACITY);

		const auto append_color = [&](const char *name, const char *label, const char *key) {
			auto *button = memnew(ColorPickerButton);
			button->set_name(name);
			button->set_edit_alpha(false);
			button->connect("color_changed", callable_mp(this, &CaveEditor::_set_volume_setting).bind(StringName(key)));
			append_field(body, label, button, 115 * scale);
		};
		append_color("AddColor", "Add rock color", ADD_COLOR);
		append_color("CarveColor", "Carve color", CARVE_COLOR);
	}

	const CaveVolumeStyle style = CaveVolumeStyle::read();
	Object::cast_to<CheckButton>(volume_settings_dialog->find_child("VolumeVisibility", true, false))->set_pressed_no_signal(style.enabled);
	const auto display_opacity = [&](const char *name, float value) {
		Object::cast_to<SpinBox>(volume_settings_dialog->find_child(name, true, false))->set_value_no_signal(value * 100.0);
	};
	display_opacity("FillOpacity", style.fill_opacity);
	display_opacity("OutlineOpacity", style.outline_opacity);
	display_opacity("HiddenOutlineOpacity", style.hidden_outline_opacity);
	Object::cast_to<ColorPickerButton>(volume_settings_dialog->find_child("AddColor", true, false))->set_pick_color(style.add_color);
	Object::cast_to<ColorPickerButton>(volume_settings_dialog->find_child("CarveColor", true, false))->set_pick_color(style.carve_color);
	volume_settings_dialog->popup_centered(Vector2i(int(370 * scale), 0));
}

void CaveEditor::_set_volume_setting(const Variant &value, const StringName &setting_name) {
	const auto settings = editor_settings();
	if (settings.is_null()) {
		return;
	}
	const String key = setting_name;
	const CaveVolumeStyle defaults;
	Variant stored;
	if (key == VISIBILITY) {
		stored = bool(value) ? 1 : 2;
	} else if (key == ADD_COLOR || key == CARVE_COLOR) {
		stored = color(value, key == ADD_COLOR ? defaults.add_color : defaults.carve_color);
	} else if (key == FILL_OPACITY || key == OUTLINE_OPACITY || key == HIDDEN_OPACITY) {
		const double percent = value;
		if (!std::isfinite(percent)) {
			return;
		}
		stored = std::clamp(percent * 0.01, 0.0, 1.0);
	} else {
		return;
	}
	if (setting(settings, key) != stored) {
		settings->set_setting(key, stored);
		_volume_settings_changed();
	}
}

} // namespace godot
