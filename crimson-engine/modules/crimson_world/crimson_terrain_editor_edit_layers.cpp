#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/object/callable_mp.h"
#include "crimson_terrain.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/foldable_container.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/menu_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/tree.h"
#include "scene/resources/theme.h"

namespace {
enum LayerRowButton { LAYER_VISIBLE, LAYER_LOCKED };

Ref<Texture2D> layer_icon(const StringName &p_name) {
	return EditorNode::get_singleton()->get_editor_theme()->get_icon(p_name, SNAME("EditorIcons"));
}

void describe_icon_button(Button *p_button, const StringName &p_icon, const String &p_description) {
	p_button->set_button_icon(layer_icon(p_icon));
	p_button->set_tooltip_text(p_description);
	p_button->set_accessibility_name(p_description);
}
} // namespace

void CrimsonTerrainEditorPlugin::_build_edit_layers_panel(VBoxContainer *p_parent) {
	edit_layers_panel = memnew(FoldableContainer);
	edit_layers_panel->set_name("TerrainEditLayers");
	edit_layers_panel->set_title(TTRC("Edit Layers"));
	edit_layers_panel->set_title_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	p_parent->add_child(edit_layers_panel);

	VBoxContainer *panel_content = memnew(VBoxContainer);
	edit_layers_panel->add_child(panel_content);
	enable_edit_layers_button = memnew(Button(TTRC("Enable Edit Layers")));
	enable_edit_layers_button->set_name("TerrainEnableEditLayers");
	enable_edit_layers_button->set_tooltip_text(TTRC("Use the existing terrain as the first edit layer. New edits can then be stored separately."));
	enable_edit_layers_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_enable_editor_edit_layers));
	panel_content->add_child(enable_edit_layers_button);

	edit_layers_content = memnew(VBoxContainer);
	panel_content->add_child(edit_layers_content);
	edit_layers_tree = memnew(Tree);
	edit_layers_tree->set_name("TerrainEditLayerStack");
	edit_layers_tree->set_accessibility_name(TTRC("Landscape Edit Layer Stack"));
	edit_layers_tree->set_hide_root(true);
	edit_layers_tree->set_custom_minimum_size(Size2(0, 126 * EDSCALE));
	edit_layers_tree->set_allow_reselect(false);
	edit_layers_tree->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_visible_edit_layer));
	edit_layers_tree->connect(SNAME("button_clicked"), callable_mp(this, &CrimsonTerrainEditorPlugin::_edit_layer_tree_button));
	edit_layers_content->add_child(edit_layers_tree);

	HBoxContainer *commands = memnew(HBoxContainer);
	edit_layers_content->add_child(commands);
	edit_layers_add = memnew(MenuButton);
	edit_layers_add->set_name("TerrainAddEditLayer");
	edit_layers_add->set_text(TTRC("Add Layer"));
	edit_layers_add->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	describe_icon_button(edit_layers_add, SNAME("Add"), TTRC("Add an edit layer"));
	edit_layers_add->get_popup()->add_item(TTRC("Sculpt and Paint Layer"), CrimsonTerrainHeightLayers::ADDITIVE);
	edit_layers_add->get_popup()->add_item(TTRC("Landscape Spline Layer"), CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND);
	edit_layers_add->get_popup()->connect(SNAME("id_pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_add_editor_edit_layer));
	commands->add_child(edit_layers_add);

	edit_layers_up = memnew(Button);
	edit_layers_up->set_name("TerrainEditLayerMoveUp");
	describe_icon_button(edit_layers_up, SNAME("MoveUp"), TTRC("Move the selected layer up"));
	edit_layers_up->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_move_editor_edit_layer).bind(1));
	commands->add_child(edit_layers_up);
	edit_layers_down = memnew(Button);
	edit_layers_down->set_name("TerrainEditLayerMoveDown");
	describe_icon_button(edit_layers_down, SNAME("MoveDown"), TTRC("Move the selected layer down"));
	edit_layers_down->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_move_editor_edit_layer).bind(-1));
	commands->add_child(edit_layers_down);
	edit_layers_remove = memnew(Button);
	edit_layers_remove->set_name("TerrainEditLayerRemove");
	describe_icon_button(edit_layers_remove, SNAME("Remove"), TTRC("Delete the selected edit layer"));
	edit_layers_remove->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_remove_editor_edit_layer));
	commands->add_child(edit_layers_remove);

	HBoxContainer *rename = memnew(HBoxContainer);
	edit_layers_content->add_child(rename);
	edit_layers_name = memnew(LineEdit);
	edit_layers_name->set_name("TerrainEditLayerName");
	edit_layers_name->set_accessibility_name(TTRC("Selected Edit Layer Name"));
	edit_layers_name->set_tooltip_text(TTRC("Each edit layer must have a unique name."));
	edit_layers_name->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	edit_layers_name->connect(SNAME("text_submitted"), callable_mp(this, &CrimsonTerrainEditorPlugin::_rename_editor_edit_layer).unbind(1));
	rename->add_child(edit_layers_name);
	edit_layers_rename = memnew(Button(TTRC("Rename")));
	edit_layers_rename->set_name("TerrainEditLayerRename");
	edit_layers_rename->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_rename_editor_edit_layer));
	rename->add_child(edit_layers_rename);

	GridContainer *blend = memnew(GridContainer);
	blend->set_columns(2);
	edit_layers_content->add_child(blend);
	const auto add_alpha = [&](const String &p_label, const StringName &p_name, const String &p_help, real_t p_min, bool p_paint) {
		Label *caption = memnew(Label(p_label));
		caption->set_tooltip_text(p_help);
		blend->add_child(caption);
		SpinBox *amount = memnew(SpinBox);
		amount->set_name(p_name);
		amount->set_accessibility_name(p_label);
		amount->set_min(p_min);
		amount->set_max(1.0);
		amount->set_step(0.01);
		amount->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		amount->set_tooltip_text(p_help);
		amount->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_editor_edit_layer_alpha).bind(p_paint));
		blend->add_child(amount);
		return amount;
	};
	edit_layers_height_alpha = add_alpha(TTRC("Height Alpha"), SNAME("TerrainEditLayerHeightAlpha"), TTRC("Scale this layer's effect on terrain elevation. Negative values invert additive height changes."), -1.0, false);
	edit_layers_paint_alpha = add_alpha(TTRC("Paint Alpha"), SNAME("TerrainEditLayerPaintAlpha"), TTRC("Scale this layer's effect on painted material weights."), 0.0, true);

	edit_layers_panel->set_folded(true);
}

void CrimsonTerrainEditorPlugin::_queue_edit_layers_refresh() {
	if (!edit_layers_refresh_queued) {
		edit_layers_refresh_queued = true;
		callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_edit_layers_panel).call_deferred();
	}
}

void CrimsonTerrainEditorPlugin::_refresh_edit_layers_panel() {
	edit_layers_refresh_queued = false;
	CrimsonTerrain *terrain = _get_terrain();
	const int tab = tabs->get_current_tab();
	VBoxContainer *page = tab == TAB_SCULPT ? edit_layers_sculpt_page : tab == TAB_PAINT ? edit_layers_paint_page : nullptr;
	const bool visible = terrain && terrain->has_terrain() && page;
	edit_layers_panel->set_visible(visible);
	if (!visible) {
		return;
	}
	if (edit_layers_panel->get_parent() != page) {
		edit_layers_panel->reparent(page, false);
		page->move_child(edit_layers_panel, 0);
	}
	const Array rows = terrain->get_height_edit_layers();
	const int64_t active = terrain->get_active_height_edit_layer();
	const ObjectID terrain_id = terrain->get_instance_id();
	enable_edit_layers_button->set_visible(rows.is_empty());
	edit_layers_content->set_visible(!rows.is_empty());
	if (rows.is_empty()) {
		edit_layers_panel->set_title(TTR("Edit Layers"));
		displayed_edit_layers = rows;
		displayed_edit_layers_terrain = terrain_id;
		displayed_active_edit_layer = 0;
		return;
	}

	int active_index = -1;
	Dictionary properties;
	for (int i = 0; i < rows.size(); ++i) {
		const Dictionary row = rows[i];
		if (int64_t(row["id"]) == active) {
			active_index = i;
			properties = row;
			break;
		}
	}
	const bool switched = displayed_active_edit_layer != active || displayed_edit_layers_terrain != terrain_id;
	const String name = properties.get("name", String());
	const bool locked = properties.get("locked", true);
	const int blend = properties.get("blend", int(CrimsonTerrainHeightLayers::ADDITIVE));
	syncing_edit_layers = true;
	if (switched || rows != displayed_edit_layers) {
		edit_layers_tree->clear();
		TreeItem *root = edit_layers_tree->create_item();
		for (int i = rows.size() - 1; i >= 0; --i) {
			const Dictionary row = rows[i];
			const bool row_visible = row["visible"];
			const bool row_locked = row["locked"];
			TreeItem *item = edit_layers_tree->create_item(root);
			item->set_text(0, row["name"]);
			item->set_text_overrun_behavior(0, TextServer::OVERRUN_TRIM_ELLIPSIS);
			item->set_metadata(0, row["id"]);
			item->add_button(0, layer_icon(row_visible ? SNAME("GuiVisibilityVisible") : SNAME("GuiVisibilityHidden")), LAYER_VISIBLE, false, row_visible ? TTR("Hide layer") : TTR("Show layer"));
			item->add_button(0, layer_icon(row_locked ? SNAME("Lock") : SNAME("Unlock")), LAYER_LOCKED, false, row_locked ? TTR("Unlock layer") : TTR("Lock layer"));
			if (i == active_index) {
				edit_layers_tree->set_selected(item, 0);
			}
		}
		displayed_edit_layers = rows;
		displayed_edit_layers_terrain = terrain_id;
		displayed_active_edit_layer = active;
		edit_layers_panel->set_title(name.is_empty() ? TTR("Edit Layers") : vformat(TTR("Edit Layers / %s"), name));
	}
	if (switched || !edit_layers_name->has_focus()) {
		edit_layers_name->set_text(name);
	}
	edit_layers_name->set_editable(!locked);
	edit_layers_rename->set_disabled(locked);
	edit_layers_up->set_disabled(active_index < 0 || active_index == rows.size() - 1);
	edit_layers_down->set_disabled(active_index <= 0);
	edit_layers_remove->set_disabled(locked || rows.size() <= 1);
	edit_layers_add->get_popup()->set_item_disabled(1, terrain->get_landscape_spline_height_layer() != 0);
	edit_layers_height_alpha->set_value_no_signal(properties.get("alpha", 1.0));
	edit_layers_height_alpha->set_editable(!locked && blend != CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND);
	edit_layers_paint_alpha->set_value_no_signal(terrain->get_paint_edit_layer_alpha(active));
	edit_layers_paint_alpha->set_editable(!locked && blend != CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND);
	syncing_edit_layers = false;
}

void CrimsonTerrainEditorPlugin::_apply_editor_edit_layer_change(const String &p_label, const std::function<bool(CrimsonTerrain &)> &p_change) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || syncing_edit_layers) {
		return;
	}
	_finish_stroke();
	const Dictionary before = terrain->get_height_edit_layer_state();
	if (!p_change(*terrain)) {
		_queue_edit_layers_refresh();
		return;
	}
	const Dictionary after = terrain->get_height_edit_layer_state();
	if (before != after) {
		EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
		undo->create_action(p_label, UndoRedo::MERGE_DISABLE, terrain);
		undo->add_do_method(terrain, SNAME("set_height_edit_layer_state"), after);
		undo->add_undo_method(terrain, SNAME("set_height_edit_layer_state"), before);
		undo->commit_action(false);
	}
	_queue_edit_layers_refresh();
}

void CrimsonTerrainEditorPlugin::_select_visible_edit_layer() {
	CrimsonTerrain *terrain = _get_terrain();
	TreeItem *item = edit_layers_tree->get_selected();
	if (!syncing_edit_layers && terrain && item) {
		_finish_stroke();
		terrain->select_height_edit_layer(item->get_metadata(0));
	}
}

void CrimsonTerrainEditorPlugin::_edit_layer_tree_button(TreeItem *p_item, int p_column, int p_id, int p_mouse_button) {
	if (!p_item || p_column != 0 || p_mouse_button != int(MouseButton::LEFT)) {
		return;
	}
	const int64_t id = p_item->get_metadata(0);
	_apply_editor_edit_layer_change(p_id == LAYER_VISIBLE ? TTR("Toggle Edit Layer Visibility") : TTR("Toggle Edit Layer Lock"), [id, p_id](CrimsonTerrain &p_terrain) {
		for (const Variant &entry : p_terrain.get_height_edit_layers()) {
			const Dictionary row = entry;
			if (int64_t(row["id"]) == id) {
				return p_id == LAYER_VISIBLE ? p_terrain.set_height_edit_layer_visible(id, !bool(row["visible"])) : p_terrain.set_height_edit_layer_locked(id, !bool(row["locked"]));
			}
		}
		return false;
	});
}

void CrimsonTerrainEditorPlugin::_enable_editor_edit_layers() {
	_apply_editor_edit_layer_change(TTR("Enable Terrain Edit Layers"), [](CrimsonTerrain &p_terrain) {
		return p_terrain.enable_height_edit_layers();
	});
}

void CrimsonTerrainEditorPlugin::_add_editor_edit_layer(int p_type) {
	const bool spline = p_type == CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND;
	const String title = spline ? TTR("Add Landscape Spline Layer") : TTR("Add Terrain Edit Layer");
	const String name = spline ? TTR("Splines") : TTR("Layer");
	_apply_editor_edit_layer_change(title, [name, p_type](CrimsonTerrain &p_terrain) {
		return p_terrain.add_height_edit_layer(name, p_type) != 0;
	});
}

void CrimsonTerrainEditorPlugin::_rename_editor_edit_layer() {
	const String name = edit_layers_name->get_text();
	_apply_editor_edit_layer_change(TTR("Rename Terrain Edit Layer"), [name](CrimsonTerrain &p_terrain) {
		return p_terrain.rename_height_edit_layer(p_terrain.get_active_height_edit_layer(), name);
	});
}

void CrimsonTerrainEditorPlugin::_move_editor_edit_layer(int p_offset) {
	_apply_editor_edit_layer_change(TTR("Reorder Terrain Edit Layers"), [p_offset](CrimsonTerrain &p_terrain) {
		const int64_t active = p_terrain.get_active_height_edit_layer();
		const Array layers = p_terrain.get_height_edit_layers();
		for (int i = 0; i < layers.size(); ++i) {
			const Dictionary row = layers[i];
			if (int64_t(row["id"]) == active) {
				return p_terrain.move_height_edit_layer(active, i + p_offset);
			}
		}
		return false;
	});
}

void CrimsonTerrainEditorPlugin::_remove_editor_edit_layer() {
	_apply_editor_edit_layer_change(TTR("Delete Terrain Edit Layer"), [](CrimsonTerrain &p_terrain) {
		return p_terrain.remove_height_edit_layer(p_terrain.get_active_height_edit_layer());
	});
}

void CrimsonTerrainEditorPlugin::_set_editor_edit_layer_alpha(double p_value, bool p_paint) {
	CrimsonTerrain *terrain = _get_terrain();
	if (syncing_edit_layers || !terrain || !displayed_active_edit_layer) {
		return;
	}
	_finish_stroke();
	const int64_t active = terrain->get_active_height_edit_layer();
	float previous = p_paint ? terrain->get_paint_edit_layer_alpha(active) : 1.0f;
	if (!p_paint) {
		for (const Variant &entry : terrain->get_height_edit_layers()) {
			const Dictionary row = entry;
			if (int64_t(row["id"]) == active) {
				previous = row["alpha"];
				break;
			}
		}
	}
	if (previous == float(p_value) || !(p_paint ? terrain->set_paint_edit_layer_alpha(active, p_value) : terrain->set_height_edit_layer_alpha(active, p_value))) {
		return;
	}
	const StringName method = p_paint ? SNAME("set_paint_edit_layer_alpha") : SNAME("set_height_edit_layer_alpha");
	const String action = p_paint ? TTR("Set Paint Layer Alpha") : TTR("Set Height Layer Alpha");
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(action, UndoRedo::MERGE_DISABLE, terrain);
	undo->add_do_method(terrain, method, active, p_value);
	undo->add_undo_method(terrain, method, active, previous);
	undo->commit_action(false);
}

#endif // TOOLS_ENABLED
