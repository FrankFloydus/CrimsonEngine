#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_foliage_type.h"
#include "crimson_terrain.h"

#include "core/object/callable_mp.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_spin_slider.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/check_box.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/menu_button.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"

namespace {

enum VariationPreset {
	VARIATION_SUBTLE,
	VARIATION_BROAD,
	VARIATION_UPRIGHT,
	VARIATION_RESET,
};

EditorSpinSlider *add_variation_field(Container *p_container, const String &p_name, const String &p_suffix, double p_min, double p_max, double p_step) {
	EditorSpinSlider *field = memnew(EditorSpinSlider);
	field->set_name(p_name);
	field->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	field->set_custom_minimum_size(Size2(55, 0) * EDSCALE);
	field->set_control_state(EditorSpinSlider::CONTROL_STATE_HIDE);
	field->set_deferred_drag_mode_enabled(true);
	field->set_min(p_min);
	field->set_max(p_max);
	field->set_step(p_step);
	field->set_suffix(p_suffix);
	p_container->add_child(field);
	return field;
}

} // namespace

Control *CrimsonTerrainEditorPlugin::_build_foliage_variation() {
	VBoxContainer *section = memnew(VBoxContainer);
	section->set_name("TerrainFoliageVariation");
	HBoxContainer *header = memnew(HBoxContainer);
	section->add_child(header);
	foliage_variation_asset = memnew(Label);
	foliage_variation_asset->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	foliage_variation_asset->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	header->add_child(foliage_variation_asset);

	foliage_variation_presets = memnew(MenuButton(TTRC("Presets")));
	foliage_variation_presets->set_name("FoliageVariationPresets");
	foliage_variation_presets->set_tooltip_text(TTRC("Set scale and rotation ranges on the selected asset."));
	PopupMenu *presets = foliage_variation_presets->get_popup();
	presets->add_item(TTRC("Subtle Variation"), VARIATION_SUBTLE);
	presets->add_item(TTRC("Broad Variation"), VARIATION_BROAD);
	presets->add_item(TTRC("Upright Variation"), VARIATION_UPRIGHT);
	presets->add_separator();
	presets->add_item(TTRC("Reset Scale and Rotation"), VARIATION_RESET);
	presets->connect(SNAME("id_pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_foliage_variation_preset));
	header->add_child(foliage_variation_presets);

	VBoxContainer *content = memnew(VBoxContainer);
	section->add_child(content);
	foliage_variation_empty = memnew(Label(TTRC("Select an asset to edit its variation.")));
	foliage_variation_empty->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	content->add_child(foliage_variation_empty);
	foliage_variation_controls = memnew(VBoxContainer);
	content->add_child(foliage_variation_controls);

	HBoxContainer *mode_row = memnew(HBoxContainer);
	mode_row->add_child(memnew(Label(TTRC("Scale Mode"))));
	foliage_scale_mode = memnew(OptionButton);
	foliage_scale_mode->set_name("FoliageScaleMode");
	foliage_scale_mode->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_scale_mode->set_tooltip_text(TTRC("Uniform uses one scale on all axes. Linked axes use the same random sample within their own ranges."));
	foliage_scale_mode->add_item(TTRC("Uniform"), CrimsonFoliageType::SCALE_UNIFORM);
	foliage_scale_mode->add_item(TTRC("Independent Axes"), CrimsonFoliageType::SCALE_FREE);
	foliage_scale_mode->add_item(TTRC("Link X and Y"), CrimsonFoliageType::SCALE_LOCK_XY);
	foliage_scale_mode->add_item(TTRC("Link X and Z"), CrimsonFoliageType::SCALE_LOCK_XZ);
	foliage_scale_mode->add_item(TTRC("Link Y and Z"), CrimsonFoliageType::SCALE_LOCK_YZ);
	foliage_scale_mode->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_foliage_variation_scale_mode));
	mode_row->add_child(foliage_scale_mode);
	foliage_variation_controls->add_child(mode_row);

	GridContainer *grid = memnew(GridContainer);
	grid->set_columns(3);
	grid->add_theme_constant_override(SNAME("h_separation"), 8 * EDSCALE);
	grid->add_theme_constant_override(SNAME("v_separation"), 3 * EDSCALE);
	grid->add_child(memnew(Label));
	grid->add_child(memnew(Label(TTRC("Min"))));
	grid->add_child(memnew(Label(TTRC("Max"))));
	foliage_variation_controls->add_child(grid);

	const String scale_names[3] = { TTRC("Scale X"), TTRC("Scale Y"), TTRC("Scale Z") };
	const char *scale_axes[3] = { "X", "Y", "Z" };
	for (int axis = 0; axis < 3; ++axis) {
		foliage_scale_labels[axis] = memnew(Label(scale_names[axis]));
		grid->add_child(foliage_scale_labels[axis]);
		for (int endpoint = 0; endpoint < 2; ++endpoint) {
			const bool upper = endpoint == 1;
			EditorSpinSlider *field = add_variation_field(grid, vformat("FoliageScale%s%s", scale_axes[axis], upper ? "Max" : "Min"), "", 0.001, 1000.0, 0.001);
			field->set_tooltip_text(TTRC("Scale multiplier for this axis."));
			field->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_foliage_variation_field).bind(upper ? SNAME("scale_max") : SNAME("scale_min"), axis));
			foliage_scale_fields[axis][endpoint] = field;
		}
	}

	const String angle_labels[3] = { TTRC("Yaw (Y)"), TTRC("Pitch (X)"), TTRC("Roll (Z)") };
	const char *angle_names[3] = { "Yaw", "Pitch", "Roll" };
	const StringName angle_properties[3] = { SNAME("yaw_range"), SNAME("pitch_range"), SNAME("roll_range") };
	const String degrees = String::chr(0x00b0);
	for (int axis = 0; axis < 3; ++axis) {
		grid->add_child(memnew(Label(angle_labels[axis])));
		for (int endpoint = 0; endpoint < 2; ++endpoint) {
			EditorSpinSlider *field = add_variation_field(grid, vformat("Foliage%s%s", angle_names[axis], endpoint == 1 ? "Max" : "Min"), degrees, -360.0, 360.0, 0.1);
			field->set_tooltip_text(TTRC("Set equal endpoints for a fixed angle."));
			field->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_foliage_variation_field).bind(angle_properties[axis], endpoint));
			foliage_angle_fields[axis][endpoint] = field;
		}
	}

	grid->add_child(memnew(Label(TTRC("Height Offset"))));
	for (int endpoint = 0; endpoint < 2; ++endpoint) {
		EditorSpinSlider *field = add_variation_field(grid, endpoint == 1 ? "FoliageOffsetMax" : "FoliageOffsetMin", "m", -10000.0, 10000.0, 0.01);
		field->set_tooltip_text(TTRC("Negative offsets sink the asset below its ground contact."));
		field->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_foliage_variation_field).bind(SNAME("height_offset"), endpoint));
		foliage_offset_fields[endpoint] = field;
	}

	HBoxContainer *alignment = memnew(HBoxContainer);
	foliage_align_surface = memnew(CheckBox(TTRC("Align to Surface")));
	foliage_align_surface->set_name("FoliageAlignToSurface");
	foliage_align_surface->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_align_surface->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_foliage_variation_alignment));
	alignment->add_child(foliage_align_surface);
	foliage_alignment_angle = add_variation_field(alignment, "FoliageAlignmentMax", degrees, 0.0, 90.0, 0.1);
	foliage_alignment_angle->set_tooltip_text(TTRC("Maximum tilt toward the surface normal."));
	foliage_alignment_angle->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_foliage_variation_field).bind(SNAME("align_max_angle"), 0));
	foliage_variation_controls->add_child(alignment);
	_refresh_foliage_variation();
	return section;
}

Ref<CrimsonFoliageType> CrimsonTerrainEditorPlugin::_get_foliage_variation_type() const {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || selected_foliage_type < 0) {
		return Ref<CrimsonFoliageType>();
	}
	const TypedArray<CrimsonFoliageType> types = terrain->get_foliage_types();
	return selected_foliage_type < types.size() ? Ref<CrimsonFoliageType>(types[selected_foliage_type]) : Ref<CrimsonFoliageType>();
}

void CrimsonTerrainEditorPlugin::_refresh_foliage_variation() {
	if (!foliage_variation_controls) {
		return;
	}
	const Ref<CrimsonFoliageType> type = _get_foliage_variation_type();
	const ObjectID type_id = type.is_valid() ? type->get_instance_id() : ObjectID();
	if (foliage_variation_type_id != type_id) {
		const Callable changed = callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_variation);
		Resource *previous = ObjectDB::get_instance<Resource>(foliage_variation_type_id);
		if (previous && previous->is_connected(SNAME("changed"), changed)) {
			previous->disconnect_changed(changed);
		}
		foliage_variation_type_id = type_id;
		if (type.is_valid()) {
			type->connect_changed(changed);
		}
	}
	const bool valid = type.is_valid();
	foliage_variation_controls->set_visible(valid);
	foliage_variation_empty->set_visible(!valid);
	foliage_variation_presets->set_disabled(!valid);
	if (!valid) {
		foliage_variation_asset->set_text(String());
		return;
	}
	const Ref<Resource> source = type->get_source();
	const String asset_name = type->get_name().is_empty() && source.is_valid() ? source->get_path().get_file().get_basename() : type->get_name();
	foliage_variation_asset->set_text(asset_name.is_empty() ? TTRC("Selected Asset") : asset_name);

	const CrimsonFoliageType::ScaleMode scale_mode = type->get_scale_mode();
	foliage_scale_mode->select(foliage_scale_mode->get_item_index(scale_mode));
	const bool uniform = scale_mode == CrimsonFoliageType::SCALE_UNIFORM;
	foliage_scale_labels[0]->set_text(uniform ? TTRC("Scale") : TTRC("Scale X"));
	const Vector3 min_scale = type->get_scale_min();
	const Vector3 max_scale = type->get_scale_max();
	const Vector2 angles[3] = { type->get_yaw_range(), type->get_pitch_range(), type->get_roll_range() };
	for (int axis = 0; axis < 3; ++axis) {
		const bool show_axis = axis == 0 || !uniform;
		foliage_scale_labels[axis]->set_visible(show_axis);
		foliage_scale_fields[axis][0]->set_visible(show_axis);
		foliage_scale_fields[axis][0]->set_value_no_signal(min_scale[axis]);
		foliage_scale_fields[axis][1]->set_visible(show_axis);
		foliage_scale_fields[axis][1]->set_value_no_signal(max_scale[axis]);
		foliage_angle_fields[axis][0]->set_value_no_signal(angles[axis].x);
		foliage_angle_fields[axis][1]->set_value_no_signal(angles[axis].y);
	}
	foliage_offset_fields[0]->set_value_no_signal(type->get_height_offset().x);
	foliage_offset_fields[1]->set_value_no_signal(type->get_height_offset().y);
	foliage_align_surface->set_pressed_no_signal(type->get_align_to_normal());
	foliage_alignment_angle->set_read_only(!type->get_align_to_normal());
	foliage_alignment_angle->set_value_no_signal(type->get_align_max_angle());
}

void CrimsonTerrainEditorPlugin::_set_foliage_variation_field(double p_value, const StringName &p_property, int p_axis) {
	const Ref<CrimsonFoliageType> type = _get_foliage_variation_type();
	if (type.is_null()) {
		return;
	}
	Variant value = type->get(p_property);
	if (value.get_type() == Variant::VECTOR3) {
		Vector3 scale = value;
		scale[p_axis] = p_value;
		value = scale;
	} else if (value.get_type() == Variant::VECTOR2) {
		Vector2 range = value;
		range[p_axis] = p_value;
		value = range;
	} else {
		value = p_value;
	}
	Dictionary values;
	values[p_property] = value;
	_commit_foliage_variation(values, TTR("Change Foliage Variation"));
}

void CrimsonTerrainEditorPlugin::_set_foliage_variation_scale_mode(int p_index) {
	Dictionary values;
	values[SNAME("scale_mode")] = foliage_scale_mode->get_item_id(p_index);
	_commit_foliage_variation(values, TTR("Change Foliage Scale Mode"));
}

void CrimsonTerrainEditorPlugin::_set_foliage_variation_alignment(bool p_enabled) {
	Dictionary values;
	values[SNAME("align_to_normal")] = p_enabled;
	_commit_foliage_variation(values, TTR("Change Foliage Surface Alignment"));
}

void CrimsonTerrainEditorPlugin::_apply_foliage_variation_preset(int p_id) {
	real_t scale = 0;
	real_t tilt = 0;
	Vector2 yaw(0, 360);
	switch (p_id) {
		case VARIATION_SUBTLE:
			scale = 0.1;
			tilt = 3;
			break;
		case VARIATION_BROAD:
			scale = 0.25;
			tilt = 10;
			break;
		case VARIATION_UPRIGHT:
			scale = 0.15;
			break;
		case VARIATION_RESET:
			yaw = Vector2();
			break;
		default:
			return;
	}
	Dictionary values;
	values[SNAME("scale_mode")] = CrimsonFoliageType::SCALE_UNIFORM;
	values[SNAME("scale_min")] = Vector3(1, 1, 1) * (1 - scale);
	values[SNAME("scale_max")] = Vector3(1, 1, 1) * (1 + scale);
	values[SNAME("yaw_range")] = yaw;
	values[SNAME("pitch_range")] = Vector2(-tilt, tilt);
	values[SNAME("roll_range")] = Vector2(-tilt, tilt);
	_commit_foliage_variation(values, TTR("Apply Foliage Variation Preset"));
}

void CrimsonTerrainEditorPlugin::_commit_foliage_variation(const Dictionary &p_values, const String &p_action) {
	const Ref<CrimsonFoliageType> type = _get_foliage_variation_type();
	if (type.is_null()) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	bool changed = false;
	for (const KeyValue<Variant, Variant> &entry : p_values) {
		const StringName property = entry.key;
		const Variant old_value = type->get(property);
		if (old_value == entry.value) {
			continue;
		}
		if (!changed) {
			_finish_stroke();
			undo_redo->create_action(p_action, UndoRedo::MERGE_DISABLE, type.ptr());
			changed = true;
		}
		undo_redo->add_do_property(type.ptr(), property, entry.value);
		undo_redo->add_undo_property(type.ptr(), property, old_value);
	}
	if (changed) {
		undo_redo->commit_action();
	}
}

#endif // TOOLS_ENABLED
