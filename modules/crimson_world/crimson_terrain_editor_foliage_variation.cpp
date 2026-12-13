#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_foliage_type.h"
#include "crimson_terrain.h"

#include "core/object/callable_mp.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/inspector/editor_inspector.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/label.h"
#include "scene/gui/menu_button.h"
#include "scene/gui/popup_menu.h"

namespace {

enum VariationPreset {
	VARIATION_SUBTLE,
	VARIATION_BROAD,
	VARIATION_UPRIGHT,
	VARIATION_RESET,
};

} // namespace

Control *CrimsonTerrainEditorPlugin::_build_foliage_variation() {
	VBoxContainer *section = memnew(VBoxContainer);
	section->set_name("FoliageAssetDetails");
	HBoxContainer *header = memnew(HBoxContainer);
	section->add_child(header);
	foliage_variation_asset = memnew(Label);
	foliage_variation_asset->set_name("SelectedFoliageAsset");
	foliage_variation_asset->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	foliage_variation_asset->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	header->add_child(foliage_variation_asset);

	foliage_variation_presets = memnew(MenuButton(TTRC("Variation Presets")));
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

	remove_foliage_button = memnew(Button(TTRC("Remove")));
	remove_foliage_button->set_name("RemoveFoliageType");
	remove_foliage_button->set_tooltip_text(TTRC("Remove the selected type after its instances have been erased."));
	remove_foliage_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_remove_empty_foliage_type));
	header->add_child(remove_foliage_button);

	// Present Editor properties inline so the popup, palette, and current scene keep their context.
	foliage_type_inspector = memnew(EditorInspector);
	foliage_type_inspector->set_name("FoliageTypeProperties");
	foliage_type_inspector->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_type_inspector->set_show_categories(false, false);
	foliage_type_inspector->set_use_doc_hints(true);
	foliage_type_inspector->set_hide_script(true);
	foliage_type_inspector->set_hide_metadata(true);
	foliage_type_inspector->set_use_folding(true, false);
	foliage_type_inspector->set_use_wide_editors(true);
	section->add_child(foliage_type_inspector);
	return section;
}

Ref<FoliageType> CrimsonTerrainEditorPlugin::_get_foliage_variation_type() const {
	const Terrain *terrain = _get_terrain();
	if (!terrain || selected_foliage_type < 0) {
		return Ref<FoliageType>();
	}
	const TypedArray<FoliageType> types = terrain->get_foliage_types();
	return selected_foliage_type < types.size() ? Ref<FoliageType>(types[selected_foliage_type]) : Ref<FoliageType>();
}

void CrimsonTerrainEditorPlugin::_refresh_foliage_variation() {
	if (!foliage_type_details) {
		return;
	}
	const Ref<FoliageType> type = _get_foliage_variation_type();
	foliage_type_details->set_visible(type.is_valid());
	foliage_type_inspector->edit(type.ptr());
	const FoliageTile *tile = foliage_tiles.getptr(selected_foliage_type);
	const String name = tile ? tile->caption->get_text() : String();
	foliage_variation_asset->set_text(name);
	foliage_variation_asset->set_tooltip_text(name);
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
	values[SNAME("scale_mode")] = FoliageType::SCALE_UNIFORM;
	values[SNAME("scale_min")] = Vector3(1, 1, 1) * (1 - scale);
	values[SNAME("scale_max")] = Vector3(1, 1, 1) * (1 + scale);
	values[SNAME("yaw_range")] = yaw;
	values[SNAME("pitch_range")] = Vector2(-tilt, tilt);
	values[SNAME("roll_range")] = Vector2(-tilt, tilt);
	_commit_foliage_variation(values, TTR("Apply Foliage Variation Preset"));
}

void CrimsonTerrainEditorPlugin::_commit_foliage_variation(const Dictionary &p_values, const String &p_action) {
	const Ref<FoliageType> type = _get_foliage_variation_type();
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
