#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/object/callable_mp.h"
#include "crimson_terrain.h"
#include "crimson_terrain_auto_material.h"
#include "crimson_terrain_ground_material.h"
#include "editor/docks/editor_dock.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/settings/editor_settings.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/item_list.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/menu_button.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/tab_container.h"
#include "scene/resources/material.h"

#include <algorithm>

namespace {

enum PaintTargetOrder {
	ORDER_MATERIAL,
	ORDER_ALPHABETICAL,
	ORDER_BLEND_METHOD,
	ORDER_CUSTOM,
};

enum PaintTargetAction { TARGET_FILL, TARGET_CLEAR, TARGET_DELETE, TARGET_OPEN_MAP_TRANSFER };

String paint_target_label(const CrimsonTerrain &p_terrain, const StringName &p_target) {
	const Ref<Material> surface = p_terrain.get_paint_target_material(p_target);
	if (surface.is_valid()) {
		if (!surface->get_name().is_empty()) {
			return surface->get_name();
		}
		const String path = surface->get_path();
		if (!path.is_empty() && !path.contains("::")) {
			return path.get_file().get_basename();
		}
	}
	if (p_target == SNAME("base")) {
		return p_terrain.get_auto_terrain_material().is_valid() ? TTR("Automatic") : TTR("Base");
	}
	return String(p_target).capitalize();
}

struct PaintTargetSortEntry {
	String key;
	String group;
	int blend_method = 0;
	bool has_layer_info = false;
};

} // namespace

void CrimsonTerrainEditorPlugin::_build_paint_target_list(VBoxContainer *p_parent) {
	HBoxContainer *layer_actions = memnew(HBoxContainer);
	p_parent->add_child(layer_actions);

	add_material_button = memnew(Button(TTR("Add Layer")));
	add_material_button->set_name("AddTerrainMaterial");
	add_material_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	add_material_button->set_tooltip_text(TTR("Choose a terrain material for a new paint target."));
	add_material_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_choose_paint_material).bind(false));
	layer_actions->add_child(add_material_button);

	remove_material_button = memnew(Button(TTR("Remove Layer")));
	remove_material_button->set_name("RemoveTerrainMaterial");
	remove_material_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	remove_material_button->set_disabled(true);
	remove_material_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_perform_paint_target_action).bind(int(TARGET_DELETE)));
	layer_actions->add_child(remove_material_button);

	paint_target_filter = memnew(LineEdit);
	paint_target_filter->set_name("TerrainPaintTargetFilter");
	paint_target_filter->set_accessibility_name(TTR("Filter Target Layers"));
	paint_target_filter->set_placeholder(TTR("Filter layers"));
	paint_target_filter->set_clear_button_enabled(true);
	paint_target_filter->connect(SNAME("text_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_fill_paint_target_list).unbind(1));
	p_parent->add_child(paint_target_filter);

	paint_target_list = memnew(ItemList);
	paint_target_list->set_name("TerrainPaintPalette");
	paint_target_list->set_accessibility_name(TTR("Paint Target Layers"));
	paint_target_list->set_custom_minimum_size(Size2(0, 132) * EDSCALE);
	paint_target_list->set_fixed_icon_size(Size2i(Vector2(18, 18) * EDSCALE));
	paint_target_list->set_max_columns(1);
	paint_target_list->set_icon_mode(ItemList::ICON_MODE_LEFT);
	paint_target_list->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_paint_target_list_item));
	paint_target_list->set_drag_forwarding(callable_mp(this, &CrimsonTerrainEditorPlugin::_start_paint_target_drag),
			callable_mp(this, &CrimsonTerrainEditorPlugin::_can_drop_paint_target),
			callable_mp(this, &CrimsonTerrainEditorPlugin::_drop_paint_target));
	p_parent->add_child(paint_target_list);

	paint_target_filter_status = memnew(Label);
	paint_target_filter_status->set_name("TerrainPaintTargetFilterStatus");
	paint_target_filter_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	paint_target_filter_status->hide();
	p_parent->add_child(paint_target_filter_status);

	HBoxContainer *material_actions = memnew(HBoxContainer);
	p_parent->add_child(material_actions);

	replace_material_button = memnew(Button(TTR("Replace")));
	replace_material_button->set_name("ReplaceTerrainMaterial");
	replace_material_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	replace_material_button->set_tooltip_text(TTR("Change the selected layer's material and keep its painted coverage."));
	replace_material_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_choose_paint_material).bind(true));
	material_actions->add_child(replace_material_button);

	inspect_material_button = memnew(Button(TTR("Inspect")));
	inspect_material_button->set_name("InspectTerrainMaterial");
	inspect_material_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	inspect_material_button->set_tooltip_text(TTR("Open the selected material in the Inspector."));
	inspect_material_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_inspect_paint_material));
	material_actions->add_child(inspect_material_button);

	paint_target_actions = memnew(MenuButton(TTR("Actions")));
	paint_target_actions->set_accessibility_name(TTR("Paint Layer Actions"));
	paint_target_actions->set_name("TerrainPaintTargetActions");
	paint_target_actions->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	PopupMenu *actions = paint_target_actions->get_popup();
	actions->add_item(TTR("Fill Layer"), TARGET_FILL);
	actions->set_item_tooltip(0, TTR("Set this target to full weight on the loaded components of the current edit layer."));
	actions->add_item(TTR("Clear Paint"), TARGET_CLEAR);
	actions->set_item_tooltip(1, TTR("Clear this target from the current edit layer while preserving other targets and layers."));
	actions->add_item(TTR("Remove Layer"), TARGET_DELETE);
	actions->set_item_tooltip(2, TTR("Remove this target from the landscape and clear its paint on the selected edit layer."));
	actions->add_separator();
	actions->add_item(TTR("Import / Export Maps..."), TARGET_OPEN_MAP_TRANSFER);
	actions->set_item_tooltip(actions->get_item_index(TARGET_OPEN_MAP_TRANSFER), TTR("Open the map import and export controls in Manage."));
	actions->connect(SNAME("id_pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_perform_paint_target_action));
	material_actions->add_child(paint_target_actions);
	paint_target_delete = memnew(ConfirmationDialog);
	paint_target_delete->set_name("TerrainPaintDeleteLayerConfirmation");
	paint_target_delete->set_title(TTR("Remove Landscape Paint Layer"));
	paint_target_delete->set_ok_button_text(TTR("Remove Layer"));
	paint_target_delete->connect(SNAME("confirmed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_confirm_paint_target_delete));
	dock->add_child(paint_target_delete);
}

void CrimsonTerrainEditorPlugin::_build_paint_target_order_controls(VBoxContainer *p_parent) {
	HBoxContainer *sort = memnew(HBoxContainer);
	p_parent->add_child(sort);
	paint_target_order = memnew(OptionButton);
	paint_target_order->set_name("TerrainPaintTargetOrder");
	paint_target_order->set_accessibility_name(TTR("Target Layer Display Order"));
	paint_target_order->add_item(TTR("Material Order"), ORDER_MATERIAL);
	paint_target_order->add_item(TTR("Alphabetical"), ORDER_ALPHABETICAL);
	paint_target_order->add_item(TTR("By Blend Method"), ORDER_BLEND_METHOD);
	paint_target_order->add_item(TTR("Custom Order"), ORDER_CUSTOM);
	paint_target_order->set_tooltip_text(TTR("Sort the target list. Drag a target onto another row to set a custom order."));
	paint_target_order->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	paint_target_order->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_target_order));
	sort->add_child(paint_target_order);

	paint_target_descending = memnew(CheckBox(TTR("Descending")));
	paint_target_descending->set_name("TerrainPaintTargetDescending");
	paint_target_descending->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_target_order_descending));
	sort->add_child(paint_target_descending);

	paint_target_show_unused = memnew(CheckBox(TTR("Show Unused")));
	paint_target_show_unused->set_name("TerrainPaintShowUnusedTargets");
	paint_target_show_unused->set_tooltip_text(TTR("Include targets with no weight on loaded components."));
	paint_target_show_unused->set_pressed_no_signal(EditorSettings::get_singleton()->get_project_metadata("crimson_landscape", "show_unused_paint_targets", true));
	paint_target_show_unused->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_show_unused_paint_targets));
	sort->add_child(paint_target_show_unused);
}

PackedStringArray CrimsonTerrainEditorPlugin::_ordered_paint_targets(const CrimsonTerrain &p_terrain) const {
	PackedStringArray keys = p_terrain.get_paint_targets_in_material_order();
	const Dictionary display = p_terrain.get_paint_target_display();
	const int mode = display.get(SNAME("order"), ORDER_MATERIAL);
	if (mode == ORDER_ALPHABETICAL) {
		keys.sort();
	} else if (mode == ORDER_BLEND_METHOD) {
		Vector<PaintTargetSortEntry> entries;
		for (const String &key : keys) {
			const int method = p_terrain.get_paint_target_blend_mode(key);
			const String group = method == CrimsonTerrain::PAINT_BLEND_ADVANCED ? String(p_terrain.get_paint_target_blend_group(key)) : String();
			const bool defined = p_terrain.get_paint_target_material(key).is_valid() || p_terrain.has_paint_target_data(key);
			entries.push_back({ key, group, method, defined });
		}
		if (entries.size() > 1) {
			PaintTargetSortEntry *entries_begin = entries.ptrw();
			std::sort(entries_begin, entries_begin + entries.size(), [](const PaintTargetSortEntry &p_a, const PaintTargetSortEntry &p_b) {
				if (p_a.has_layer_info != p_b.has_layer_info) {
					return p_a.has_layer_info;
				}
				if (p_a.blend_method != p_b.blend_method) {
					return p_a.blend_method > p_b.blend_method;
				}
				if (p_a.group != p_b.group) {
					return p_a.group < p_b.group;
				}
				return p_a.key < p_b.key;
			});
		}
		keys.clear();
		for (const PaintTargetSortEntry &entry : entries) {
			keys.push_back(entry.key);
		}
	} else if (mode == ORDER_CUSTOM) {
		const PackedStringArray recorded = display.get(SNAME("custom"), PackedStringArray());
		PackedStringArray ordered;
		for (const String &key : recorded) {
			if (keys.has(key)) {
				ordered.push_back(key);
			}
		}
		for (const String &key : keys) {
			if (!ordered.has(key)) {
				ordered.push_back(key);
			}
		}
		keys = ordered;
	}
	if (bool(display.get(SNAME("descending"), false))) {
		keys.reverse();
	}
	return keys;
}

Button *CrimsonTerrainEditorPlugin::_build_clear_visibility_target(const StringName &p_name) {
	Button *action = memnew(Button(TTR("Clear Visibility Layer")));
	action->set_name(p_name);
	action->set_tooltip_text(TTR("Remove the holes painted on the selected edit layer in loaded components."));
	action->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_clear_selected_visibility_target));
	action->set_disabled(true);
	action->hide();
	return action;
}

void CrimsonTerrainEditorPlugin::_refresh_clear_visibility_targets() {
	const CrimsonTerrain *terrain = _get_terrain();
	const bool enabled = terrain && terrain->can_clear_active_visibility_layer();
	const bool reserved = terrain && terrain->get_landscape_spline_height_layer() != 0 && terrain->get_active_height_edit_layer() == terrain->get_landscape_spline_height_layer();
	for (Button *action : { sculpt_clear_visibility_target, paint_clear_visibility_target }) {
		if (action) {
			action->set_disabled(!enabled);
			action->set_tooltip_text(reserved ? TTR("The selected edit layer is reserved for Landscape Splines.") : TTR("Remove the holes painted on the selected edit layer in loaded components."));
		}
	}
}

void CrimsonTerrainEditorPlugin::_clear_selected_visibility_target() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->can_clear_active_visibility_layer()) {
		return;
	}
	_finish_stroke();
	height_visibility_before_stroke[SNAME("legacy")] = terrain->get_height_visibility();
	height_visibility_before_stroke[SNAME("vertices")] = terrain->get_visibility_edit_layer_state();
	if (terrain->clear_active_visibility_layer()) {
		_commit_height_visibility_stroke(terrain, TTR("Clear Landscape Visibility Layer"));
	} else {
		height_visibility_before_stroke = Dictionary();
	}
}

void CrimsonTerrainEditorPlugin::_fill_paint_target_list() {
	paint_target_refresh_pending = false;
	if (!paint_target_list) {
		return;
	}
	paint_target_list->clear();
	const CrimsonTerrain *terrain = _get_terrain();
	const Dictionary display = terrain ? terrain->get_paint_target_display() : Dictionary();
	paint_target_order->select(int(display.get(SNAME("order"), ORDER_MATERIAL)));
	paint_target_descending->set_pressed_no_signal(display.get(SNAME("descending"), false));
	if (terrain && terrain->has_terrain()) {
		const Vector<String> terms = paint_target_filter->get_text().strip_edges().split(" ", false);
		for (const String &key : _ordered_paint_targets(*terrain)) {
			const String label = paint_target_label(*terrain, key);
			const bool matches = std::all_of(terms.begin(), terms.end(), [&](const String &p_term) {
				return key.findn(p_term) >= 0 || label.findn(p_term) >= 0;
			});
			if (!matches || (!paint_target_show_unused->is_pressed() && !terrain->is_paint_target_used(key))) {
				continue;
			}
			const Ref<Texture2D> preview = get_crimson_terrain_material_preview_texture(terrain->get_paint_target_material(key));
			const int row = paint_target_list->add_item(label, preview);
			paint_target_list->set_item_metadata(row, StringName(key));
			paint_target_list->set_item_tooltip(row, key);
		}
	}
	_sync_paint_target_selection();
}

void CrimsonTerrainEditorPlugin::_sync_paint_target_selection() {
	if (!paint_target_list) {
		return;
	}
	const CrimsonTerrain *terrain = _get_terrain();
	const bool has_target = terrain && terrain->has_terrain() && terrain->get_paint_targets_in_material_order().has(selected_paint_target);
	const bool editable = has_target && terrain->can_edit_paint_targets();
	const bool reserved = terrain && terrain->get_landscape_spline_height_layer() != 0 && terrain->get_active_height_edit_layer() == terrain->get_landscape_spline_height_layer();
	paint_target_actions->set_disabled(!has_target);
	PopupMenu *actions = paint_target_actions->get_popup();
	actions->set_item_disabled(actions->get_item_index(TARGET_FILL), !editable);
	actions->set_item_disabled(actions->get_item_index(TARGET_CLEAR), !editable);
	const bool can_remove = editable && selected_paint_target != SNAME("base");
	actions->set_item_disabled(actions->get_item_index(TARGET_DELETE), !can_remove);
	remove_material_button->set_disabled(!can_remove);
	remove_material_button->set_tooltip_text(reserved ? TTR("Select an edit layer that allows material paint.") :
			TTR("Remove the selected paint target from the landscape."));
	paint_target_actions->set_tooltip_text(reserved ? TTR("The selected edit layer is reserved for Landscape Splines.") : TTR("Fill or clear paint, or transfer terrain maps."));
	for (int row = 0; row < paint_target_list->get_item_count(); ++row) {
		if (StringName(paint_target_list->get_item_metadata(row)) == selected_paint_target) {
			if (!paint_target_list->is_selected(row)) {
				paint_target_list->select(row);
			}
			paint_target_filter_status->hide();
			return;
		}
	}
	paint_target_list->deselect_all();
	paint_target_filter_status->set_visible(editable);
	if (editable) {
		paint_target_filter_status->set_text(vformat(TTR("Active target %s is hidden by the filters."), paint_target_label(*terrain, selected_paint_target)));
	}
}

void CrimsonTerrainEditorPlugin::_queue_filtered_paint_target_refresh() {
	if (!paint_target_list || paint_target_refresh_pending) {
		return;
	}
	if (paint_target_show_unused->is_pressed()) {
		_sync_paint_target_selection();
		return;
	}
	paint_target_refresh_pending = true;
	callable_mp(this, &CrimsonTerrainEditorPlugin::_fill_paint_target_list).call_deferred();
}

void CrimsonTerrainEditorPlugin::_select_paint_target_list_item(int p_index) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || p_index < 0 || p_index >= paint_target_list->get_item_count()) {
		return;
	}
	const StringName key = paint_target_list->get_item_metadata(p_index);
	const int layer = terrain->get_visible_paint_target_keys().find(key);
	if (layer >= 0) {
		_select_paint_layer(layer);
	}
}

void CrimsonTerrainEditorPlugin::_set_paint_target_order(int p_index) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	Dictionary display = terrain->get_paint_target_display();
	const int mode = paint_target_order->get_item_id(p_index);
	if (mode == ORDER_CUSTOM && !display.has(SNAME("custom"))) {
		PackedStringArray current = _ordered_paint_targets(*terrain);
		if (bool(display.get(SNAME("descending"), false))) {
			current.reverse();
		}
		display[SNAME("custom")] = current;
	}
	display[SNAME("order")] = mode;
	_set_terrain_property(SNAME("paint_target_display"), display, false);
}

void CrimsonTerrainEditorPlugin::_set_paint_target_order_descending(bool p_descending) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (terrain) {
		Dictionary display = terrain->get_paint_target_display();
		display[SNAME("descending")] = p_descending;
		_set_terrain_property(SNAME("paint_target_display"), display, false);
	}
}

void CrimsonTerrainEditorPlugin::_set_show_unused_paint_targets(bool p_show) {
	EditorSettings::get_singleton()->set_project_metadata("crimson_landscape", "show_unused_paint_targets", p_show);
	_fill_paint_target_list();
}

Variant CrimsonTerrainEditorPlugin::_start_paint_target_drag(const Vector2 &p_at) {
	const int row = paint_target_list->get_item_at_position(p_at, true);
	if (row < 0) {
		return Variant();
	}
	Label *preview = memnew(Label(paint_target_list->get_item_text(row)));
	paint_target_list->set_drag_preview(preview);
	Dictionary drag;
	drag[SNAME("crimson_paint_target")] = paint_target_list->get_item_metadata(row);
	drag[SNAME("terrain_id")] = uint64_t(terrain_id);
	return drag;
}

bool CrimsonTerrainEditorPlugin::_can_drop_paint_target(const Vector2 &p_at, const Variant &p_data) const {
	if (p_data.get_type() != Variant::DICTIONARY) {
		return false;
	}
	const int to = paint_target_list->get_item_at_position(p_at, true);
	const Dictionary drag = p_data;
	const StringName from = drag.get(SNAME("crimson_paint_target"), StringName());
	return to >= 0 && !from.is_empty() && uint64_t(drag.get(SNAME("terrain_id"), 0)) == uint64_t(terrain_id) &&
			from != StringName(paint_target_list->get_item_metadata(to));
}

void CrimsonTerrainEditorPlugin::_drop_paint_target(const Vector2 &p_at, const Variant &p_data) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !_can_drop_paint_target(p_at, p_data)) {
		return;
	}
	const Dictionary drag = p_data;
	const StringName from = drag[SNAME("crimson_paint_target")];
	const StringName to = paint_target_list->get_item_metadata(paint_target_list->get_item_at_position(p_at, true));
	PackedStringArray order = _ordered_paint_targets(*terrain);
	const int old_row = order.find(from);
	const int new_row = order.find(to);
	if (old_row < 0 || new_row < 0) {
		return;
	}
	order.remove_at(old_row);
	order.insert(new_row, from);
	Dictionary display = terrain->get_paint_target_display();
	if (bool(display.get(SNAME("descending"), false))) {
		order.reverse();
	}
	display[SNAME("order")] = ORDER_CUSTOM;
	display[SNAME("custom")] = order;
	_set_terrain_property(SNAME("paint_target_display"), display, false);
}

void CrimsonTerrainEditorPlugin::_perform_paint_target_action(int p_action) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	if (p_action == TARGET_OPEN_MAP_TRANSFER) {
		if (terrain->has_terrain() && terrain->get_paint_targets_in_material_order().has(selected_paint_target)) {
			_open_tab(TAB_SETTINGS);
			if (ScrollContainer *manage = Object::cast_to<ScrollContainer>(tabs->get_tab_control(TAB_SETTINGS))) {
				manage->set_v_scroll(0);
			}
		}
		return;
	}
	if (p_action == TARGET_DELETE) {
		if (selected_paint_target == SNAME("base") || !terrain->can_edit_paint_targets() || !terrain->get_paint_targets_in_material_order().has(selected_paint_target)) {
			return;
		}
		_finish_stroke();
		paint_target_delete_terrain = terrain->get_instance_id();
		paint_target_delete_key = selected_paint_target;
		paint_target_delete_layer = terrain->get_active_height_edit_layer();
		paint_target_delete->set_text(vformat(TTR("Remove %s from Target Layers? In loaded components, this clears its paint on the selected edit layer. Undo restores the layer and its paint."), paint_target_label(*terrain, selected_paint_target)));
		paint_target_delete->popup_centered();
		return;
	}
	if (p_action != TARGET_FILL && p_action != TARGET_CLEAR) {
		return;
	}
	_finish_stroke();
	const Dictionary before = terrain->get_paint_weights();
	const bool fill = p_action == TARGET_FILL;
	if (!terrain->fill_paint_target_layer(selected_paint_target, fill)) {
		return;
	}
	EditorUndoRedoManager *undo = get_undo_redo();
	undo->create_action(fill ? TTR("Fill Landscape Layer") : TTR("Clear Landscape Weight Layer"), UndoRedo::MERGE_DISABLE, terrain);
	undo->add_do_method(terrain, SNAME("set_paint_weights"), terrain->get_paint_weights());
	undo->add_undo_method(terrain, SNAME("set_paint_weights"), before);
	undo->commit_action(false);
}

void CrimsonTerrainEditorPlugin::_confirm_paint_target_delete() {
	CrimsonTerrain *terrain = _get_terrain();
	const StringName target = paint_target_delete_key;
	paint_target_delete_key = StringName();
	if (!terrain || target.is_empty() || terrain->get_instance_id() != paint_target_delete_terrain || terrain->get_active_height_edit_layer() != paint_target_delete_layer) {
		return;
	}
	_finish_stroke();
	const StringName properties[] = {
		SNAME("paint_layer_materials"), SNAME("named_paint_materials"), SNAME("named_paint_material_order"),
		SNAME("imported_paint_target_keys"), SNAME("deleted_paint_target_keys")
	};
	Dictionary before_properties;
	for (const StringName &property : properties) {
		before_properties[property] = terrain->get(property);
	}
	const Dictionary before = terrain->get_paint_weights();
	if (!terrain->delete_paint_target_layer(target)) {
		return;
	}
	EditorUndoRedoManager *undo = get_undo_redo();
	undo->create_action(TTR("Remove Landscape Paint Layer"), UndoRedo::MERGE_DISABLE, terrain);
	for (const StringName &property : properties) {
		const Variant after = terrain->get(property);
		if (before_properties[property] != after) {
			undo->add_do_property(terrain, property, after);
			undo->add_undo_property(terrain, property, before_properties[property]);
		}
	}
	undo->add_do_method(terrain, SNAME("set_paint_weights"), terrain->get_paint_weights());
	undo->add_undo_method(terrain, SNAME("set_paint_weights"), before);
	undo->commit_action(false);
}

#endif // TOOLS_ENABLED
