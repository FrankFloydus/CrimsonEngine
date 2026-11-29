#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/io/resource_loader.h"
#include "editor/inspector/editor_resource_picker.h"
#include "editor/settings/editor_settings.h"
#include "scene/gui/check_box.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/resources/texture.h"

namespace {

constexpr const char *PREFERENCE_SECTION = "crimson_landscape";
constexpr const char *PREFERENCE_KEY = "tool_preferences";

bool is_finite_number(const Variant &p_value) {
	return (p_value.get_type() == Variant::FLOAT || p_value.get_type() == Variant::INT) && Math::is_finite(double(p_value));
}

bool has_custom_legacy_texture_setting(const Control *p_control, const Variant &p_value) {
	if (const SpinBox *number = Object::cast_to<SpinBox>(p_control)) {
		return is_finite_number(p_value) && double(p_value) != number->get_value();
	}
	if (const OptionButton *option = Object::cast_to<OptionButton>(p_control)) {
		return p_value.get_type() == Variant::INT && option->get_item_index(p_value) >= 0 && int(p_value) != option->get_selected_id();
	}
	if (const CheckBox *toggle = Object::cast_to<CheckBox>(p_control)) {
		return p_value.get_type() == Variant::BOOL && bool(p_value) != toggle->is_pressed();
	}
	const String path = p_value.get_type() == Variant::STRING ? String(p_value) : String();
	return path.begins_with("res://") && ResourceLoader::exists(path, "Texture2D");
}

} // namespace

Vector<Control *> CrimsonTerrainEditorPlugin::_landscape_preference_controls() const {
	// These tool settings apply throughout this project. Scene data, transient
	// selections, and the current New Landscape form have their own state.
	Vector<Control *> controls{
		radius, strength, sculpt_falloff, sculpt_clay, sculpt_apply_without_moving,
		paint_radius, paint_strength, paint_falloff, paint_opacity, paint_use_target_value, paint_apply_without_moving,
		paint_exclusive_mode, sculpt_combined_layers,
		component_brush_size, sculpt_brush_profile.component_include_border,
		flatten_direction, flatten_reference, flatten_target, flatten_show_target, flatten_match_slope, flatten_pick_each_apply,
		terrace_interval, terrace_smoothness, ramp_width, ramp_side_falloff,
		smooth_filter_radius, smooth_detail_enabled, smooth_preserve_detail,
		erosion_iterations, erosion_talus_angle, erosion_surface_thickness, erosion_noise_direction, erosion_noise_scale, erosion_use_layer_hardness,
		hydro_iterations, hydro_rainfall, hydro_sediment_capacity, hydro_rain_wavelength, hydro_rain_direction, hydro_detail_smoothing, hydro_detail_scale,
		noise_wavelength, noise_direction,
		region_mirror_direction, region_apply_to_all_targets, region_paste_mode, region_smooth_gizmo,
		terrain_map_transform, terrain_map_loaded, terrain_resize_mode,
		sculpt_brush_profile.texture, sculpt_brush_profile.channel, sculpt_brush_profile.auto_rotate,
		sculpt_brush_profile.rotation, sculpt_brush_profile.scale, sculpt_brush_profile.pan_u, sculpt_brush_profile.pan_v,
		sculpt_brush_profile.world_space, sculpt_brush_profile.origin_x, sculpt_brush_profile.origin_z,
		sculpt_brush_profile.world_rotation, sculpt_brush_profile.center_on_origin, sculpt_brush_profile.repeat_size,
	};
	return controls;
}

void CrimsonTerrainEditorPlugin::_load_landscape_preferences() {
	const EditorSettings *settings = EditorSettings::get_singleton();
	if (!settings) {
		return;
	}
	const Variant stored = settings->get_project_metadata(PREFERENCE_SECTION, PREFERENCE_KEY, Dictionary());
	if (stored.get_type() != Variant::DICTIONARY || Dictionary(stored).is_empty()) {
		return;
	}
	const Dictionary values = stored;
	const bool uses_flatten_units = values.get(SNAME("flatten_numeric_units"), false);
	const bool has_shared_textured_brush = values.get(SNAME("shared_textured_brush"), false);
	const Pair<Control *, Control *> legacy_textured_brush[] = {
		{ sculpt_brush_profile.texture, paint_brush_profile.texture },
		{ sculpt_brush_profile.channel, paint_brush_profile.channel },
		{ sculpt_brush_profile.auto_rotate, paint_brush_profile.auto_rotate },
		{ sculpt_brush_profile.rotation, paint_brush_profile.rotation },
		{ sculpt_brush_profile.scale, paint_brush_profile.scale },
		{ sculpt_brush_profile.pan_u, paint_brush_profile.pan_u },
		{ sculpt_brush_profile.pan_v, paint_brush_profile.pan_v },
		{ sculpt_brush_profile.world_space, paint_brush_profile.world_space },
		{ sculpt_brush_profile.origin_x, paint_brush_profile.origin_x },
		{ sculpt_brush_profile.origin_z, paint_brush_profile.origin_z },
		{ sculpt_brush_profile.world_rotation, paint_brush_profile.world_rotation },
		{ sculpt_brush_profile.center_on_origin, paint_brush_profile.center_on_origin },
		{ sculpt_brush_profile.repeat_size, paint_brush_profile.repeat_size },
	};
	const Pair<Control *, Control *> legacy_controls[] = {
		{ noise_wavelength, paint_noise_wavelength },
		{ noise_direction, paint_noise_direction },
		{ flatten_direction, paint_flatten_direction },
		{ smooth_filter_radius, paint_filter_radius },
		{ smooth_preserve_detail, paint_detail_scale },
		{ smooth_detail_enabled, paint_detail_smoothing },
	};
	const auto get_legacy_value = [&](const Control *p_control) -> Variant {
		for (const auto &entry : legacy_controls) {
			if (entry.first == p_control) {
				return values.get(entry.second->get_name(), Variant());
			}
		}
		return Variant();
	};
	for (Control *control : _landscape_preference_controls()) {
		if (!control) {
			continue;
		}
		Variant variant = values.get(control->get_name(), Variant());
		if (!has_shared_textured_brush) {
			for (const auto &field : legacy_textured_brush) {
				if (field.first == control && !has_custom_legacy_texture_setting(control, variant)) {
					// Older projects saved defaults in both panels. Keep a Paint-only edit.
					const Variant paint_value = values.get(field.second->get_name(), Variant());
					if (has_custom_legacy_texture_setting(control, paint_value)) {
						variant = paint_value;
					}
					break;
				}
			}
		}
		if (SpinBox *spin = Object::cast_to<SpinBox>(control)) {
			if (spin == hydro_detail_scale && !is_finite_number(variant)) {
				const Variant legacy_percent = values.get(SNAME("TerrainHydroDetailScale"), Variant());
				if (is_finite_number(legacy_percent)) {
					variant = double(legacy_percent) * 0.01;
				}
			}
			if (!is_finite_number(variant)) {
				variant = get_legacy_value(spin);
			}
			if (is_finite_number(variant)) {
				double number = variant;
				if (!uses_flatten_units) {
					if (spin == flatten_target || spin == terrace_interval) {
						number *= 100.0;
					} else if (spin == terrace_smoothness) {
						number /= 100.0;
					}
				}
				if (Math::is_finite(number)) {
					const bool zero_ramp_width = spin == ramp_width && number == 0.0;
					if (zero_ramp_width) {
						spin->set_allow_lesser(true);
					}
					spin->set_value(number);
					if (zero_ramp_width) {
						spin->set_allow_lesser(false);
					}
				}
			}
		} else if (OptionButton *option = Object::cast_to<OptionButton>(control)) {
			int index = variant.get_type() == Variant::INT ? option->get_item_index(variant) : -1;
			if (index < 0) {
				variant = get_legacy_value(option);
				index = variant.get_type() == Variant::INT ? option->get_item_index(variant) : -1;
			}
			if (index >= 0) {
				option->select(index);
			}
		} else if (CheckBox *check = Object::cast_to<CheckBox>(control)) {
			if (variant.get_type() != Variant::BOOL) {
				variant = get_legacy_value(check);
			}
			if (variant.get_type() == Variant::BOOL) {
				check->set_pressed_no_signal(variant);
			}
		} else if (EditorResourcePicker *picker = Object::cast_to<EditorResourcePicker>(control)) {
			if (variant.get_type() == Variant::STRING) {
				const String path = variant;
				if (path.begins_with("res://") && ResourceLoader::exists(path, "Texture2D")) {
					picker->set_edited_resource(ResourceLoader::load(path, "Texture2D"));
				}
			}
		}
	}
	paint_brush_profile.texture->set_edited_resource(sculpt_brush_profile.texture->get_edited_resource());
	paint_brush_profile.channel->select(sculpt_brush_profile.channel->get_selected());
	paint_brush_profile.auto_rotate->set_pressed_no_signal(sculpt_brush_profile.auto_rotate->is_pressed());
	paint_brush_profile.world_space->set_pressed_no_signal(sculpt_brush_profile.world_space->is_pressed());
	paint_brush_profile.center_on_origin->set_pressed_no_signal(sculpt_brush_profile.center_on_origin->is_pressed());
	paint_noise_direction->select(noise_direction->get_selected());
	paint_flatten_direction->select(flatten_direction->get_selected());
	paint_detail_smoothing->set_pressed_no_signal(smooth_detail_enabled->is_pressed());
	_set_component_brush_border(sculpt_brush_profile.component_include_border->is_pressed());
	paint_mask_apply_without_moving->set_pressed_no_signal(sculpt_apply_without_moving->is_pressed());
	_refresh_sculpt_controls();
	_refresh_paint_operation_controls();
	_refresh_terrain_map_fields();
}

void CrimsonTerrainEditorPlugin::_save_landscape_preferences() const {
	EditorSettings *settings = EditorSettings::get_singleton();
	if (!settings || !dock) {
		return;
	}
	Dictionary values;
	values[SNAME("flatten_numeric_units")] = true;
	values[SNAME("shared_textured_brush")] = true;
	for (Control *control : _landscape_preference_controls()) {
		if (!control) {
			continue;
		}
		const StringName name = control->get_name();
		if (const SpinBox *spin = Object::cast_to<SpinBox>(control)) {
			values[name] = spin->get_value();
		} else if (const OptionButton *option = Object::cast_to<OptionButton>(control)) {
			values[name] = option->get_selected_id();
		} else if (const CheckBox *check = Object::cast_to<CheckBox>(control)) {
			values[name] = check->is_pressed();
		} else if (EditorResourcePicker *picker = Object::cast_to<EditorResourcePicker>(control)) {
			const Ref<Resource> texture = picker->get_edited_resource();
			values[name] = texture.is_valid() ? texture->get_path() : String();
		}
	}
	if (values != settings->get_project_metadata(PREFERENCE_SECTION, PREFERENCE_KEY, Dictionary())) {
		settings->set_project_metadata(PREFERENCE_SECTION, PREFERENCE_KEY, values);
		settings->save_project_metadata();
	}
}

#endif // TOOLS_ENABLED
