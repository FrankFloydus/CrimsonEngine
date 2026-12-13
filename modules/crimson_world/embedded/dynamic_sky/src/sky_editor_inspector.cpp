#include "sky_editor.hpp"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/menu_button.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <iterator>

namespace dynamic_sky {

namespace {

struct WeatherModule {
	const char *field;
	const char *type;
};

constexpr WeatherModule MODULES[] = {
	{ "clouds", "DynamicSkyWeatherClouds" },
	{ "fog", "DynamicSkyWeatherFog" },
	{ "rain_module", "DynamicSkyWeatherRain" },
	{ "snow_module", "DynamicSkyWeatherSnow" },
	{ "dust_module", "DynamicSkyWeatherDust" },
	{ "wind_module", "DynamicSkyWeatherWind" },
	{ "lightning", "DynamicSkyWeatherLightning" },
	{ "sky_modifier", "DynamicSkyModifier" },
};

} // namespace

bool SkyWeatherModulesInspectorNative::_can_handle(Object *p_object) const {
	return p_object != nullptr && p_object->is_class("DynamicSkyWeather") && !p_object->is_class("DynamicSkyStartWeatherOverrides");
}

void SkyWeatherModulesInspectorNative::_parse_begin(Object *p_object) {
	const Ref<Resource> profile(Object::cast_to<Resource>(p_object));
	if (profile.is_null()) {
		return;
	}
	MenuButton *button = memnew(MenuButton);
	button->set_text("Add Module");
	const Ref<Theme> theme = EditorInterface::get_singleton()->get_editor_theme();
	if (theme.is_valid()) {
		button->set_button_icon(theme->get_icon("Add", "EditorIcons"));
	}
	button->set_flat(false);
	button->set_h_size_flags(Control::SIZE_SHRINK_BEGIN);
	button->set_tooltip_text("Add a weather module. To remove an existing module, open its resource menu and choose Clear.");
	PopupMenu *popup = button->get_popup();
	for (int index = 0; index < int(std::size(MODULES)); ++index) {
		const WeatherModule &module = MODULES[index];
		const Ref<Resource> existing = profile->get(module.field);
		if (existing.is_null()) {
			popup->add_item(String(module.field).trim_suffix("_module").capitalize());
			popup->set_item_metadata(popup->get_item_count() - 1, index);
		}
	}
	button->set_disabled(popup->get_item_count() == 0);
	popup->connect("index_pressed", callable_mp(this, &SkyWeatherModulesInspectorNative::add_module).bind(profile, popup));
	add_custom_control(button);
}

void SkyWeatherModulesInspectorNative::add_module(int p_index, const Ref<Resource> &p_profile, PopupMenu *p_popup) {
	if (p_profile.is_null() || p_popup == nullptr || p_index < 0 || p_index >= p_popup->get_item_count()) {
		return;
	}
	const int module_index = p_popup->get_item_metadata(p_index);
	if (module_index < 0 || module_index >= int(std::size(MODULES))) {
		return;
	}
	const WeatherModule &definition = MODULES[module_index];
	if (Ref<Resource>(p_profile->get(definition.field)).is_valid()) {
		return;
	}
	const Ref<Resource> module = ClassDBSingleton::get_singleton()->instantiate(definition.type);
	if (module.is_null()) {
		return;
	}
	EditorUndoRedoManager *undo = EditorInterface::get_singleton()->get_editor_undo_redo();
	undo->create_action(String("Add Weather Module: ") + p_popup->get_item_text(p_index), UndoRedo::MERGE_DISABLE, p_profile.ptr());
	undo->add_do_property(p_profile.ptr(), definition.field, module);
	undo->add_undo_property(p_profile.ptr(), definition.field, Variant());
	undo->commit_action();
}

} // namespace dynamic_sky
