#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_foliage_type.h"
#include "crimson_terrain.h"

#include "core/input/input.h"
#include "core/io/dir_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "editor/docks/editor_dock.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/scroll_bar.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/split_container.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/texture_rect.h"
#include "scene/main/viewport.h"
#include "scene/resources/environment.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"
#include "scene/resources/style_box_flat.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"

namespace {
constexpr uint64_t FOLIAGE_STATIONARY_STAMP_INTERVAL_MSEC = 125;
constexpr int PREVIEW_SIZE = 256;
constexpr int PALETTE_CARD_WIDTH = 148;
constexpr int PALETTE_CARD_HEIGHT = 192;
constexpr int PALETTE_PREVIEW_HEIGHT = 116;
constexpr int PALETTE_CARD_PADDING = 6;

SpinBox *add_brush_number(GridContainer *p_grid, const String &p_label, const StringName &p_name, double p_min, double p_max, double p_value, const String &p_suffix) {
	Label *label = memnew(Label(p_label));
	p_grid->add_child(label);
	SpinBox *number = memnew(SpinBox);
	number->set_name(p_name);
	number->set_min(p_min);
	number->set_max(p_max);
	number->set_step(0.1);
	number->set_value(p_value);
	number->set_suffix(p_suffix);
	number->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	p_grid->add_child(number);
	return number;
}

Ref<StyleBoxFlat> make_foliage_card_style(const Color &p_surface, const Color &p_border, int p_border_width) {
	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(p_surface);
	style->set_border_color(p_border);
	style->set_border_width_all(Math::round(p_border_width * EDSCALE));
	style->set_corner_radius_all(Math::round(PALETTE_CARD_PADDING * EDSCALE));
	return style;
}

void show_brush_number(SpinBox *p_number, bool p_visible) {
	Object::cast_to<Control>(p_number->get_parent()->get_child(p_number->get_index() - 1))->set_visible(p_visible);
	p_number->set_visible(p_visible);
}

bool is_foliage_asset_path(const String &p_path) {
	const String extension = p_path.get_extension().to_lower();
	return extension == "tscn" || extension == "scn" || extension == "gltf" || extension == "glb" ||
			extension == "fbx" || extension == "blend" || extension == "obj" || extension == "mesh" ||
			extension == "tres" || extension == "res";
}

String get_foliage_type_name(const Ref<CrimsonFoliageType> &p_type) {
	if (!p_type->get_name().is_empty()) {
		return p_type->get_name();
	}
	const Ref<Resource> source = p_type->get_source();
	if (source.is_valid() && !source->get_path().is_empty()) {
		return source->get_path().get_file().get_basename();
	}
	if (!p_type->get_path().is_empty()) {
		return p_type->get_path().get_file().get_basename();
	}
	return TTR("Unnamed Foliage Type");
}
} // namespace

Control *CrimsonTerrainEditorPlugin::_build_foliage_tab() {
	VSplitContainer *split = memnew(VSplitContainer);
	split->set_name("Foliage");
	split->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	split->set_drag_area_margin_begin(4 * EDSCALE);
	split->set_drag_area_margin_end(4 * EDSCALE);

	VBoxContainer *library = memnew(VBoxContainer);
	library->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	split->add_child(library);

	HBoxContainer *actions = memnew(HBoxContainer);
	library->add_child(actions);
	Button *browse = memnew(Button(TTRC("Add Assets")));
	browse->set_name("BrowseFoliageAssets");
	browse->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	browse->set_tooltip_text(TTRC("Add a mesh, static scene, or foliage preset. You can also drag files into the asset grid."));
	browse->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_foliage));
	actions->add_child(browse);

	inspect_foliage_button = memnew(Button(TTRC("Inspect")));
	inspect_foliage_button->set_name("InspectFoliageType");
	inspect_foliage_button->set_tooltip_text(TTRC("Open the selected type in the Inspector for density, placement, and rendering settings."));
	inspect_foliage_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_inspect_foliage_type));
	actions->add_child(inspect_foliage_button);
	remove_foliage_button = memnew(Button(TTRC("Remove")));
	remove_foliage_button->set_name("RemoveFoliageType");
	remove_foliage_button->set_tooltip_text(TTRC("Remove the selected type after its instances have been erased."));
	remove_foliage_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_remove_empty_foliage_type));
	actions->add_child(remove_foliage_button);

	HBoxContainer *filters = memnew(HBoxContainer);
	library->add_child(filters);
	foliage_search = memnew(LineEdit);
	foliage_search->set_name("FilterFoliageAssets");
	foliage_search->set_placeholder(TTRC("Search foliage assets"));
	foliage_search->set_accessibility_name(TTRC("Search foliage assets"));
	foliage_search->set_clear_button_enabled(true);
	foliage_search->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_search->connect(SNAME("text_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_filter_foliage_tiles));
	filters->add_child(foliage_search);
	foliage_palette_count = memnew(Label);
	foliage_palette_count->set_theme_type_variation(SNAME("SmallLabel"));
	foliage_palette_count->set_tooltip_text(TTRC("Enabled types are included when you paint with the foliage brush."));
	filters->add_child(foliage_palette_count);

	foliage_palette_scroll = memnew(ScrollContainer);
	foliage_palette_scroll->set_name("TerrainFoliageAssetScroll");
	// Old columns must release their width before the resize signal can reflow the grid.
	foliage_palette_scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_SHOW_NEVER);
	foliage_palette_scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_RESERVE);
	foliage_palette_scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_palette_scroll->set_custom_minimum_size(Size2(0, PALETTE_CARD_HEIGHT) * EDSCALE);
	foliage_palette_scroll->set_follow_focus(true);
	foliage_palette_scroll->connect(SceneStringName(resized), callable_mp(this, &CrimsonTerrainEditorPlugin::_layout_foliage_tiles));
	foliage_palette_scroll->get_v_scroll_bar()->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_foliage_preview).unbind(1));
	library->add_child(foliage_palette_scroll);
	VBoxContainer *assets = memnew(VBoxContainer);
	assets->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_palette_scroll->add_child(assets);
	foliage_palette_empty = memnew(Label);
	foliage_palette_empty->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	foliage_palette_empty->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
	foliage_palette_empty->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	assets->add_child(foliage_palette_empty);
	foliage_palette = memnew(GridContainer);
	foliage_palette->set_name("TerrainFoliagePalette");
	foliage_palette->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_palette->add_theme_constant_override(SNAME("h_separation"), 8 * EDSCALE);
	foliage_palette->add_theme_constant_override(SNAME("v_separation"), 8 * EDSCALE);
	assets->add_child(foliage_palette);
	foliage_palette_scroll->set_drag_forwarding(Callable(), callable_mp(this, &CrimsonTerrainEditorPlugin::_can_drop_foliage_assets), callable_mp(this, &CrimsonTerrainEditorPlugin::_drop_foliage_assets));
	foliage_palette_scroll->connect(SceneStringName(visibility_changed), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_foliage_preview));
	foliage_palette_scroll->connect(SceneStringName(tree_exiting), callable_mp(this, &CrimsonTerrainEditorPlugin::_stop_foliage_previews));

	TabContainer *settings_tabs = memnew(TabContainer);
	settings_tabs->set_name("TerrainFoliageSettingsTabs");
	settings_tabs->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	settings_tabs->set_stretch_ratio(1.15);
	settings_tabs->set_custom_minimum_size(Size2(0, 136) * EDSCALE);
	settings_tabs->set_use_hidden_tabs_for_min_size(false);
	split->add_child(settings_tabs);
	split->move_child(settings_tabs, 0);
	ScrollContainer *settings_scroll = memnew(ScrollContainer);
	settings_scroll->set_name("TerrainFoliageSettings");
	settings_scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	settings_scroll->set_follow_focus(true);
	settings_tabs->add_child(settings_scroll);
	settings_tabs->set_tab_title(0, TTRC("Brush"));
	VBoxContainer *settings = memnew(VBoxContainer);
	settings->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	settings_scroll->add_child(settings);

	GridContainer *brush = memnew(GridContainer);
	brush->set_columns(2);
	settings->add_child(brush);
	brush->add_child(memnew(Label(TTRC("Tool"))));
	foliage_tool = memnew(OptionButton);
	foliage_tool->set_name("TerrainFoliageTool");
	foliage_tool->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_tool->set_fit_to_longest_item(false);
	foliage_tool->add_item(TTRC("Paint"), int(BrushMode::FOLIAGE_PAINT));
	foliage_tool->add_item(TTRC("Erase"), int(BrushMode::FOLIAGE_ERASE));
	foliage_tool->add_item(TTRC("Single"), int(BrushMode::FOLIAGE_SINGLE));
	foliage_tool->add_item(TTRC("Reapply"), int(BrushMode::FOLIAGE_REAPPLY));
	foliage_tool->add_item(TTRC("Fill Brush"), int(BrushMode::FOLIAGE_FILL));
	foliage_tool->add_item(TTRC("Select"), int(BrushMode::FOLIAGE_SELECT));
	foliage_tool->add_item(TTRC("Lasso"), int(BrushMode::FOLIAGE_LASSO));
	foliage_tool->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_tool_changed));
	brush->add_child(foliage_tool);

	brush->add_child(memnew(Label(TTRC("Paint On"))));
	foliage_receiver_filter = memnew(OptionButton);
	foliage_receiver_filter->set_name("TerrainFoliageReceivers");
	foliage_receiver_filter->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_receiver_filter->set_fit_to_longest_item(false);
	foliage_receiver_filter->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	foliage_receiver_filter->add_item(TTRC("Terrain and Meshes"), 0);
	foliage_receiver_filter->add_item(TTRC("Terrain Only"), 1);
	foliage_receiver_filter->add_item(TTRC("Meshes Only"), 2);
	foliage_receiver_filter->set_tooltip_text(TTRC("Choose which surfaces can receive foliage."));
	foliage_receiver_filter->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_receiver_changed));
	brush->add_child(foliage_receiver_filter);

	foliage_radius = add_brush_number(brush, TTRC("Radius"), SNAME("TerrainFoliageRadius"), 0.1, 512.0, 12.0, "m");
	foliage_strength = add_brush_number(brush, TTRC("Strength"), SNAME("TerrainFoliageStrength"), 0.0, 100.0, 50.0, "%");
	foliage_strength->set_tooltip_text(TTRC("Percentage of each enabled type's density to place."));
	foliage_erase_strength = add_brush_number(brush, TTRC("Erase Strength"), SNAME("TerrainFoliageEraseStrength"), 0.0, 100.0, 100.0, "%");
	foliage_erase_strength->set_tooltip_text(TTRC("How quickly the brush thins each enabled type toward its erase density."));
	foliage_falloff = add_brush_number(brush, TTRC("Falloff"), SNAME("TerrainFoliageFalloff"), 0.0, 100.0, 30.0, "%");
	foliage_falloff->set_tooltip_text(TTRC("How much of the brush radius feathers toward the edge."));

	foliage_selection_actions = memnew(HBoxContainer);
	settings->add_child(foliage_selection_actions);
	delete_selected_foliage_button = memnew(Button(TTRC("Delete Selected")));
	delete_selected_foliage_button->set_name("DeleteSelectedFoliage");
	delete_selected_foliage_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_delete_selected_foliage));
	foliage_selection_actions->add_child(delete_selected_foliage_button);
	clear_foliage_selection_button = memnew(Button(TTRC("Clear")));
	clear_foliage_selection_button->set_name("ClearFoliageSelection");
	clear_foliage_selection_button->set_tooltip_text(TTRC("Clear the viewport selection."));
	clear_foliage_selection_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_clear_foliage_selection));
	foliage_selection_actions->add_child(clear_foliage_selection_button);

	foliage_summary = memnew(Label);
	foliage_summary->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	settings->add_child(foliage_summary);
	ScrollContainer *variation_scroll = memnew(ScrollContainer);
	variation_scroll->set_name("TerrainFoliageVariationScroll");
	variation_scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	variation_scroll->set_follow_focus(true);
	settings_tabs->add_child(variation_scroll);
	settings_tabs->set_tab_title(1, TTRC("Variation"));
	Control *variation = _build_foliage_variation();
	variation->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	variation_scroll->add_child(variation);

	foliage_dialog = memnew(EditorFileDialog);
	foliage_dialog->set_name("TerrainFoliageFileDialog");
	foliage_dialog->set_title(TTRC("Add Foliage Assets"));
	foliage_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	foliage_dialog->set_file_mode(EditorFileDialog::FILE_MODE_OPEN_FILES);
	foliage_dialog->add_filter("*.tscn,*.scn,*.gltf,*.glb,*.fbx,*.blend,*.obj,*.mesh,*.tres,*.res", TTRC("Mesh, Scene, or Foliage Type"));
	foliage_dialog->connect(SNAME("files_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_files_selected));
	dock->add_child(foliage_dialog);
	_foliage_tool_changed(0);
	return split;
}

void CrimsonTerrainEditorPlugin::_foliage_tool_changed(int p_index) {
	_finish_stroke();
	_hide_brush_ring();
	const BrushMode mode = BrushMode(foliage_tool->get_item_id(p_index));
	const bool selection = _is_foliage_selection_mode(mode);
	if (!selection) {
		_clear_foliage_selection();
	}
	const bool paint = mode == BrushMode::FOLIAGE_PAINT;
	show_brush_number(foliage_radius, mode != BrushMode::FOLIAGE_SINGLE && mode != BrushMode::FOLIAGE_SELECT);
	show_brush_number(foliage_strength, paint);
	show_brush_number(foliage_erase_strength, paint || mode == BrushMode::FOLIAGE_ERASE);
	show_brush_number(foliage_falloff, !selection && mode != BrushMode::FOLIAGE_SINGLE && mode != BrushMode::FOLIAGE_FILL);
	foliage_selection_actions->set_visible(selection);
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_foliage_receiver_changed(int p_index) {
	_finish_stroke();
	_hide_brush_ring();
}

bool CrimsonTerrainEditorPlugin::_is_foliage_mode(BrushMode p_mode) {
	return p_mode >= BrushMode::FOLIAGE_PAINT && p_mode <= BrushMode::FOLIAGE_LASSO;
}

bool CrimsonTerrainEditorPlugin::_is_foliage_click_mode(BrushMode p_mode) {
	return p_mode == BrushMode::FOLIAGE_SINGLE || p_mode == BrushMode::FOLIAGE_FILL || p_mode == BrushMode::FOLIAGE_SELECT;
}

bool CrimsonTerrainEditorPlugin::_is_foliage_selection_mode(BrushMode p_mode) {
	return p_mode == BrushMode::FOLIAGE_SELECT || p_mode == BrushMode::FOLIAGE_LASSO;
}

void CrimsonTerrainEditorPlugin::_browse_foliage() {
	if (!_get_terrain()) {
		return;
	}
	foliage_dialog_terrain_id = terrain_id;
	if (foliage_dialog->get_current_dir() == "res://" && DirAccess::dir_exists_absolute("res://vegetation")) {
		foliage_dialog->set_current_dir("res://vegetation");
	}
	foliage_dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_foliage_files_selected(const PackedStringArray &p_paths) {
	if (terrain_id != foliage_dialog_terrain_id || !_get_terrain()) {
		return;
	}
	Vector<Ref<Resource>> resources;
	for (const String &path : p_paths) {
		resources.push_back(ResourceLoader::load(path));
	}
	_add_foliage_assets(resources);
}

bool CrimsonTerrainEditorPlugin::_can_drop_foliage_assets(const Point2 &p_at, const Variant &p_data) const {
	if (!_get_terrain() || p_data.get_type() != Variant::DICTIONARY) {
		return false;
	}
	const Dictionary payload = p_data;
	const String kind = payload.get("type", String());
	if (kind == "resource") {
		const Ref<Resource> resource = payload.get("resource", Variant());
		return resource.is_valid() && (Object::cast_to<Mesh>(resource.ptr()) || Object::cast_to<PackedScene>(resource.ptr()) || Object::cast_to<CrimsonFoliageType>(resource.ptr()));
	}
	if (kind == "files" || kind == "files_and_dirs") {
		const PackedStringArray files = payload.get("files", PackedStringArray());
		for (const String &file : files) {
			if (is_foliage_asset_path(file)) {
				return true;
			}
		}
	}
	return false;
}

void CrimsonTerrainEditorPlugin::_drop_foliage_assets(const Point2 &p_at, const Variant &p_data) {
	if (!_can_drop_foliage_assets(p_at, p_data)) {
		return;
	}
	const Dictionary payload = p_data;
	if (String(payload.get("type", String())) == "resource") {
		_add_foliage_assets({ payload["resource"] });
		return;
	}
	Vector<Ref<Resource>> resources;
	const PackedStringArray files = payload.get("files", PackedStringArray());
	for (const String &file : files) {
		if (is_foliage_asset_path(file)) {
			resources.push_back(ResourceLoader::load(file));
		}
	}
	_add_foliage_assets(resources);
}

void CrimsonTerrainEditorPlugin::_add_foliage_assets(const Vector<Ref<Resource>> &p_resources) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	const TypedArray<CrimsonFoliageType> before = terrain->get_foliage_types();
	TypedArray<CrimsonFoliageType> after = before.duplicate();
	HashSet<Ref<CrimsonFoliageType>> types;
	HashSet<Ref<Resource>> sources;
	Vector<int> empty_slots;
	for (int i = 0; i < after.size(); ++i) {
		const Ref<CrimsonFoliageType> type = after[i];
		if (type.is_null()) {
			empty_slots.push_back(i);
			continue;
		}
		types.insert(type);
		sources.insert(type->get_source());
	}

	int first_added = -1;
	int slots_reused = 0;
	int invalid = 0;
	for (const Ref<Resource> &resource : p_resources) {
		if (resource.is_null()) {
			++invalid;
			continue;
		}
		Ref<CrimsonFoliageType> type = resource;
		if (type.is_valid()) {
			if (types.has(type)) {
				continue;
			}
		} else {
			if (sources.has(resource)) {
				continue;
			}
			if (!Object::cast_to<Mesh>(resource.ptr()) && !Object::cast_to<PackedScene>(resource.ptr())) {
				++invalid;
				continue;
			}
			type.instantiate();
			type->set_source(resource);
		}
		if (type->get_visual_parts().is_empty()) {
			++invalid;
			continue;
		}
		types.insert(type);
		sources.insert(type->get_source());
		const int index = slots_reused < empty_slots.size() ? empty_slots[slots_reused++] : after.size();
		if (index < after.size()) {
			after[index] = type;
		} else {
			after.push_back(type);
		}
		inactive_foliage_types.erase(index);
		if (first_added < 0) {
			first_added = index;
		}
	}
	if (first_added >= 0) {
		selected_foliage_type = first_added;
		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		undo_redo->create_action(TTR("Add Foliage Types"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("set_foliage_types"), after);
		undo_redo->add_undo_method(terrain, SNAME("set_foliage_types"), before);
		undo_redo->commit_action();
	}
	if (invalid > 0) {
		EditorNode::get_singleton()->show_warning(vformat(TTRN("Skipped %d asset without a supported static mesh.", "Skipped %d assets without supported static meshes.", invalid), invalid));
	}
}

void CrimsonTerrainEditorPlugin::_clear_foliage_tiles() {
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		const FoliageTile &tile = entry.value;
		if (CrimsonFoliageType *type = ObjectDB::get_instance<CrimsonFoliageType>(tile.type_id)) {
			const Callable changed = callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_tile_preview).bind(entry.key, tile.type_id);
			if (type->is_connected(CoreStringName(changed), changed)) {
				type->disconnect_changed(changed);
			}
		}
		foliage_palette->remove_child(tile.button);
		tile.button->queue_free();
	}
	foliage_tiles.clear();
}

void CrimsonTerrainEditorPlugin::_refresh_foliage_palette() {
	_clear_foliage_tiles();
	HashSet<ObjectID> palette_types;
	int first_type = -1;
	CrimsonTerrain *terrain = _get_terrain();
	if (terrain) {
		const Ref<Theme> theme = EditorNode::get_singleton()->get_editor_theme();
		const Color surface = theme->get_color(SNAME("dark_color_1"), SNAME("Editor"));
		const Color preview_surface = theme->get_color(SNAME("dark_color_3"), SNAME("Editor"));
		const Color border = theme->get_color(SNAME("contrast_color_1"), SNAME("Editor"));
		const Color accent = theme->get_color(SNAME("accent_color"), SNAME("Editor"));
		const Ref<StyleBoxFlat> idle_style = make_foliage_card_style(surface, border, 1);
		const Ref<StyleBoxFlat> hover_style = make_foliage_card_style(surface.lerp(accent, 0.08f), border.lerp(accent, 0.4f), 1);
		const Ref<StyleBoxFlat> selected_style = make_foliage_card_style(surface.lerp(accent, 0.14f), accent, 2);
		const Ref<StyleBoxFlat> selected_hover_style = make_foliage_card_style(surface.lerp(accent, 0.22f), accent, 2);
		const Ref<StyleBoxFlat> preview_style = make_foliage_card_style(preview_surface, preview_surface, 0);
		preview_style->set_content_margin_all(2 * EDSCALE);
		const TypedArray<CrimsonFoliageType> types = terrain->get_foliage_types();
		Ref<ButtonGroup> group;
		group.instantiate();
		for (int i = 0; i < types.size(); ++i) {
			const Ref<CrimsonFoliageType> type = types[i];
			if (type.is_null()) {
				continue;
			}
			if (first_type < 0) {
				first_type = i;
			}
			FoliageTile tile;
			tile.type_id = type->get_instance_id();
			palette_types.insert(tile.type_id);
			const Ref<Resource> source = type->get_source();
			const String name = get_foliage_type_name(type);
			const String source_path = source.is_valid() ? source->get_path() : String();
			tile.search_text = (name + " " + source_path).to_lower();

			tile.button = memnew(Button);
			tile.button->set_name(vformat("FoliageAsset%d", i));
			tile.button->set_toggle_mode(true);
			tile.button->set_button_group(group);
			tile.button->set_custom_minimum_size(Size2(100, PALETTE_CARD_HEIGHT) * EDSCALE);
			tile.button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			tile.button->set_clip_contents(true);
			tile.button->add_theme_style_override(SNAME("normal"), idle_style);
			tile.button->add_theme_style_override(SNAME("hover"), hover_style);
			tile.button->add_theme_style_override(SNAME("pressed"), selected_style);
			tile.button->add_theme_style_override(SNAME("hover_pressed"), selected_hover_style);
			tile.button->set_tooltip_text(source_path.is_empty() ? name : name + "\n" + source_path);
			tile.button->set_accessibility_name(name);
			tile.button->set_drag_forwarding(Callable(), callable_mp(this, &CrimsonTerrainEditorPlugin::_can_drop_foliage_assets), callable_mp(this, &CrimsonTerrainEditorPlugin::_drop_foliage_assets));
			tile.button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_foliage_type).bind(i));
			foliage_palette->add_child(tile.button);

			VBoxContainer *tile_content = memnew(VBoxContainer);
			tile_content->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
			tile_content->add_theme_constant_override(SNAME("separation"), PALETTE_CARD_PADDING * EDSCALE);
			tile.button->add_child(tile_content);
			tile_content->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT, Control::PRESET_MODE_MINSIZE, PALETTE_CARD_PADDING * EDSCALE);

			PanelContainer *preview_well = memnew(PanelContainer);
			preview_well->set_name("PreviewWell");
			preview_well->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
			preview_well->set_v_size_flags(Control::SIZE_EXPAND_FILL);
			preview_well->set_custom_minimum_size(Size2(0, PALETTE_PREVIEW_HEIGHT) * EDSCALE);
			preview_well->add_theme_style_override(SNAME("panel"), preview_style);
			tile_content->add_child(preview_well);
			tile.preview = memnew(TextureRect);
			tile.preview->set_name("Thumbnail");
			tile.preview->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
			tile.preview->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
			tile.preview->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_CENTERED);
			preview_well->add_child(tile.preview);

			HBoxContainer *footer = memnew(HBoxContainer);
			footer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
			footer->set_custom_minimum_size(Size2(0, 36) * EDSCALE);
			tile_content->add_child(footer);
			Label *caption = memnew(Label(name));
			caption->set_name("AssetName");
			caption->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
			caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			caption->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
			caption->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			caption->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
			caption->set_max_lines_visible(2);
			footer->add_child(caption);

			tile.enabled = memnew(CheckBox);
			tile.enabled->set_name("Enabled");
			tile.enabled->set_tooltip_text(TTRC("Include this type when painting with the brush."));
			tile.enabled->set_accessibility_name(vformat(TTR("Enable %s for painting"), name));
			tile.enabled->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
			tile.enabled->set_pressed_no_signal(!inactive_foliage_types.has(i));
			tile.enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_toggle_foliage_type).bind(i));
			footer->add_child(tile.enabled);
			foliage_tiles.insert(i, tile);
			const Callable changed = callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_tile_preview).bind(i, tile.type_id);
			type->connect_changed(changed, CONNECT_DEFERRED);
			_refresh_foliage_tile_preview(i, tile.type_id);
		}
	}
	for (auto preview = foliage_previews.begin(); preview != foliage_previews.end();) {
		const auto current = preview;
		++preview;
		if (!palette_types.has(current->key)) {
			foliage_previews.remove(current);
		}
	}
	if (!foliage_tiles.has(selected_foliage_type)) {
		selected_foliage_type = first_type;
	}
	_filter_foliage_tiles(foliage_search->get_text());
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_update_foliage_selection() {
	const FoliageTile *selected = foliage_tiles.getptr(selected_foliage_type);
	int active = 0;
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		entry.value.button->set_pressed_no_signal(entry.key == selected_foliage_type);
		active += !inactive_foliage_types.has(entry.key);
	}
	foliage_palette_count->set_text(vformat(TTR("%d/%d enabled"), active, foliage_tiles.size()));
	inspect_foliage_button->set_disabled(selected == nullptr);
	remove_foliage_button->set_disabled(selected == nullptr);
	delete_selected_foliage_button->set_disabled(foliage_selection_count == 0);
	clear_foliage_selection_button->set_disabled(foliage_selection_count == 0);
	const BrushMode mode = BrushMode(foliage_tool->get_selected_id());
	if (!selected) {
		foliage_summary->set_text(String());
	} else if (mode == BrushMode::FOLIAGE_SINGLE) {
		foliage_summary->set_text(TTR("Click a surface to place the selected type."));
	} else if (mode == BrushMode::FOLIAGE_FILL) {
		foliage_summary->set_text(TTR("Click a surface to fill the brush area with enabled types."));
	} else if (mode == BrushMode::FOLIAGE_REAPPLY) {
		foliage_summary->set_text(TTR("Drag to reapply placement settings."));
	} else if (_is_foliage_selection_mode(mode)) {
		foliage_summary->set_text(vformat(TTR("%d selected. Shift adds, Ctrl removes."), foliage_selection_count));
	} else {
		foliage_summary->set_text(mode == BrushMode::FOLIAGE_PAINT ? TTR("Drag to paint. Shift + drag erases.") : TTR("Drag to erase enabled types."));
	}
	foliage_summary->set_visible(!foliage_summary->get_text().is_empty());
	_refresh_foliage_variation();
}

void CrimsonTerrainEditorPlugin::_select_foliage_type(int p_index) {
	selected_foliage_type = p_index;
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_toggle_foliage_type(bool p_enabled, int p_index) {
	_finish_stroke();
	if (p_enabled) {
		inactive_foliage_types.erase(p_index);
	} else {
		inactive_foliage_types.insert(p_index);
	}
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_filter_foliage_tiles(const String &p_filter) {
	const Vector<String> words = p_filter.to_lower().split(" ", false);
	int visible_count = 0;
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		bool visible = true;
		for (const String &word : words) {
			if (!entry.value.search_text.contains(word)) {
				visible = false;
				break;
			}
		}
		entry.value.button->set_visible(visible);
		visible_count += visible;
	}
	foliage_palette_empty->set_visible(visible_count == 0);
	if (visible_count == 0) {
		foliage_palette_empty->set_text(foliage_tiles.is_empty() ? TTR("Add assets or drop meshes and scenes here.") : TTR("No assets match the filter."));
	}
	_layout_foliage_tiles();
}

void CrimsonTerrainEditorPlugin::_layout_foliage_tiles() {
	if (!foliage_palette_scroll) {
		return;
	}
	const int spacing = foliage_palette->get_theme_constant(SNAME("h_separation"));
	const real_t width = foliage_palette_scroll->get_size().x - foliage_palette_scroll->get_v_scroll_bar()->get_combined_minimum_size().x - 3 * EDSCALE;
	foliage_palette->set_columns(MAX(1, int((width + spacing) / (PALETTE_CARD_WIDTH * EDSCALE + spacing))));
	_queue_foliage_preview();
}

void CrimsonTerrainEditorPlugin::_refresh_foliage_tile_preview(int p_index, ObjectID p_type_id) {
	const FoliageTile *tile = foliage_tiles.getptr(p_index);
	const CrimsonFoliageType *type = ObjectDB::get_instance<CrimsonFoliageType>(p_type_id);
	if (!tile || tile->type_id != p_type_id || !type) {
		return;
	}
	const Ref<Resource> source = type->get_source();
	const FoliagePreview *cached = foliage_previews.getptr(p_type_id);
	if (cached && (source.is_null() || cached->source_id != source->get_instance_id() || cached->source_version != source->get_edited_version())) {
		foliage_previews.erase(p_type_id);
		cached = nullptr;
	}
	tile->preview->set_texture(cached ? cached->texture : Ref<Texture2D>());
	if (!cached && source.is_valid()) {
		_queue_foliage_preview();
	}
}

void CrimsonTerrainEditorPlugin::_queue_foliage_preview() {
	if (!foliage_preview_queued) {
		foliage_preview_queued = true;
		callable_mp(this, &CrimsonTerrainEditorPlugin::_begin_foliage_preview).call_deferred();
	}
}

void CrimsonTerrainEditorPlugin::_begin_foliage_preview() {
	foliage_preview_queued = false;
	if (foliage_preview_type.is_valid() || !foliage_palette_scroll || !foliage_palette_scroll->is_visible_in_tree() ||
			DisplayServer::get_singleton()->get_name() == "headless") {
		return;
	}
	const Rect2 visible = foliage_palette_scroll->get_global_rect();
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		const FoliageTile &tile = entry.value;
		if (!tile.button->is_visible_in_tree() || !visible.intersects(tile.button->get_global_rect()) || foliage_previews.has(tile.type_id)) {
			continue;
		}
		const CrimsonFoliageType *type = ObjectDB::get_instance<CrimsonFoliageType>(tile.type_id);
		if (!type) {
			continue;
		}
		const Ref<Resource> source = type->get_source();
		if (source.is_null()) {
			continue;
		}
		const Vector<CrimsonFoliageType::VisualPart> &parts = type->get_visual_parts();
		const AABB bounds = type->get_bounds();
		const real_t extent = bounds.get_longest_axis_size();
		if (parts.is_empty() || !bounds.is_finite() || extent <= CMP_EPSILON) {
			foliage_previews.insert(tile.type_id, { source->get_instance_id(), source->get_edited_version(), Ref<Texture2D>() });
			continue;
		}
		if (!foliage_preview_viewport) {
			// A shared stage captures one visible asset at a time and sleeps between jobs.
			foliage_preview_viewport = memnew(SubViewport);
			foliage_preview_viewport->set_name("FoliageThumbnailStage");
			foliage_preview_viewport->set_size(Size2i(PREVIEW_SIZE, PREVIEW_SIZE));
			foliage_preview_viewport->set_use_own_world_3d(true);
			foliage_preview_viewport->set_transparent_background(true);
			foliage_preview_viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
			dock->add_child(foliage_preview_viewport, false, Node::INTERNAL_MODE_BACK);
			foliage_preview_camera = memnew(Camera3D);
			foliage_preview_viewport->add_child(foliage_preview_camera);
			foliage_preview_camera->set_transform(Transform3D(Basis(), Vector3(1.9, 1.15, 2.7)).looking_at(Vector3()));
			foliage_preview_camera->set_current(true);
			Ref<Environment> lighting;
			lighting.instantiate();
			lighting->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
			lighting->set_ambient_light_color(Color(0.92, 0.95, 1.0));
			lighting->set_ambient_light_energy(0.65);
			foliage_preview_camera->set_environment(lighting);
			DirectionalLight3D *key = memnew(DirectionalLight3D);
			key->set_rotation_degrees(Vector3(-38, -28, 0));
			key->set_param(Light3D::PARAM_ENERGY, 1.3);
			foliage_preview_viewport->add_child(key);
			DirectionalLight3D *fill = memnew(DirectionalLight3D);
			fill->set_rotation_degrees(Vector3(-22, 152, 0));
			fill->set_param(Light3D::PARAM_ENERGY, 0.55);
			foliage_preview_viewport->add_child(fill);
			foliage_preview_model = memnew(Node3D);
			foliage_preview_viewport->add_child(foliage_preview_model);
		}
		const Vector3 uniform = Vector3(1, 1, 1) / extent;
		const Transform3D fit(Basis::from_scale(uniform), -bounds.get_center() / extent);
		const AABB framed = (foliage_preview_camera->get_transform().affine_inverse() * fit).xform(bounds);
		foliage_preview_camera->set_orthogonal(MAX(framed.size.x, framed.size.y) * 1.13, 0.01, 8);
		for (const CrimsonFoliageType::VisualPart &part : parts) {
			MeshInstance3D *instance = memnew(MeshInstance3D);
			instance->set_mesh(part.mesh);
			instance->set_material_override(part.material_override);
			instance->set_material_overlay(part.material_overlay);
			instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
			instance->set_transform(fit * part.transform);
			foliage_preview_model->add_child(instance);
		}
		foliage_preview_type = tile.type_id;
		foliage_preview_source = source->get_instance_id();
		foliage_preview_source_version = source->get_edited_version();
		RenderingServer::get_singleton()->connect(SNAME("frame_post_draw"), callable_mp(this, &CrimsonTerrainEditorPlugin::_finish_foliage_preview), CONNECT_ONE_SHOT);
		foliage_preview_viewport->set_update_mode(SubViewport::UPDATE_ONCE);
		return;
	}
}

void CrimsonTerrainEditorPlugin::_finish_foliage_preview() {
	if (!foliage_preview_type.is_valid() || !foliage_preview_viewport) {
		return;
	}
	const Ref<Image> image = foliage_preview_viewport->get_texture()->get_image();
	FoliagePreview preview{ foliage_preview_source, foliage_preview_source_version, Ref<Texture2D>() };
	if (image.is_valid() && !image->is_empty()) {
		preview.texture = ImageTexture::create_from_image(image);
	}
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		if (entry.value.type_id == foliage_preview_type) {
			foliage_previews.insert(foliage_preview_type, preview);
			_refresh_foliage_tile_preview(entry.key, entry.value.type_id);
		}
	}
	foliage_preview_type = ObjectID();
	while (foliage_preview_model->get_child_count() > 0) {
		memdelete(foliage_preview_model->get_child(-1));
	}
	_queue_foliage_preview();
}

void CrimsonTerrainEditorPlugin::_stop_foliage_previews() {
	const Callable callback = callable_mp(this, &CrimsonTerrainEditorPlugin::_finish_foliage_preview);
	if (RenderingServer *rendering = RenderingServer::get_singleton()) {
		if (rendering->is_connected(SNAME("frame_post_draw"), callback)) {
			rendering->disconnect(SNAME("frame_post_draw"), callback);
		}
	}
	foliage_preview_type = ObjectID();
	if (foliage_preview_model) {
		while (foliage_preview_model->get_child_count() > 0) {
			memdelete(foliage_preview_model->get_child(-1));
		}
	}
}

void CrimsonTerrainEditorPlugin::_dispose_foliage_tab() {
	_stop_foliage_previews();
	_clear_foliage_tiles();
	foliage_previews.clear();
	foliage_palette_scroll = nullptr;
	foliage_preview_viewport = nullptr;
	foliage_preview_camera = nullptr;
	foliage_preview_model = nullptr;
}

void CrimsonTerrainEditorPlugin::_inspect_foliage_type() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || selected_foliage_type < 0) {
		return;
	}
	const TypedArray<CrimsonFoliageType> types = terrain->get_foliage_types();
	if (selected_foliage_type < types.size()) {
		const Ref<CrimsonFoliageType> type = types[selected_foliage_type];
		if (type.is_valid()) {
			get_editor_interface()->edit_resource(type);
		}
	}
}

void CrimsonTerrainEditorPlugin::_remove_empty_foliage_type() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || selected_foliage_type < 0) {
		return;
	}
	_finish_stroke();
	const TypedArray<CrimsonFoliageType> before = terrain->get_foliage_types();
	if (selected_foliage_type >= before.size()) {
		return;
	}
	if (terrain->get_foliage_instance_count(selected_foliage_type) > 0) {
		EditorNode::get_singleton()->show_warning(TTR("Erase the instances of this type before removing it from the palette."));
		return;
	}
	TypedArray<CrimsonFoliageType> after = before.duplicate();
	after[selected_foliage_type] = Variant();
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(TTR("Remove Foliage Type"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_foliage_types"), after);
	undo_redo->add_undo_method(terrain, SNAME("set_foliage_types"), before);
	undo_redo->commit_action();
}

bool CrimsonTerrainEditorPlugin::_begin_foliage_stroke(CrimsonTerrain *p_terrain, Camera3D *p_camera, BrushMode p_mode) {
	foliage_stroke_types.clear();
	const TypedArray<CrimsonFoliageType> types = p_terrain->get_foliage_types();
	for (int i = 0; i < types.size(); ++i) {
		const bool active = p_mode == BrushMode::FOLIAGE_SINGLE ? selected_foliage_type == i : !inactive_foliage_types.has(i);
		const Ref<CrimsonFoliageType> type = types[i];
		if (active && type.is_valid()) {
			foliage_stroke_types.push_back(i);
		}
	}
	if (foliage_stroke_types.is_empty()) {
		return false;
	}
	if (!_is_foliage_selection_mode(p_mode)) {
		p_terrain->begin_foliage_stroke();
	}
	foliage_stroke_camera_id = p_camera->get_instance_id();
	foliage_cursor_valid = false;
	set_process(p_mode == BrushMode::FOLIAGE_PAINT || p_mode == BrushMode::FOLIAGE_ERASE);
	return true;
}

void CrimsonTerrainEditorPlugin::_apply_foliage_stamp(CrimsonTerrain *p_terrain, const Vector3 &p_at, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	CrimsonTerrain::FoliageBrushMode mode;
	real_t amount = 1.0;
	switch (brush_mode) {
		case BrushMode::FOLIAGE_PAINT:
			mode = CrimsonTerrain::FOLIAGE_PAINT;
			amount = foliage_strength->get_value() * 0.01;
			break;
		case BrushMode::FOLIAGE_ERASE:
			mode = CrimsonTerrain::FOLIAGE_ERASE;
			amount = foliage_erase_strength->get_value() * 0.01;
			break;
		case BrushMode::FOLIAGE_SINGLE:
			mode = CrimsonTerrain::FOLIAGE_SINGLE;
			break;
		case BrushMode::FOLIAGE_REAPPLY:
			mode = CrimsonTerrain::FOLIAGE_REAPPLY;
			break;
		case BrushMode::FOLIAGE_FILL:
			mode = CrimsonTerrain::FOLIAGE_FILL;
			break;
		default:
			return;
	}
	const real_t brush_radius = foliage_radius->get_value();
	const real_t falloff = foliage_falloff->get_value() * 0.01;
	for (int index : foliage_stroke_types) {
		if (p_mesh_hit) {
			p_terrain->apply_foliage_mesh_brush(foliage_mesh_query, *p_mesh_hit, brush_radius, amount, falloff, index, mode, Math::rand());
		} else {
			p_terrain->apply_foliage_brush(p_at, brush_radius, amount, falloff, index, mode, Math::rand());
		}
	}
	next_foliage_stamp_time = OS::get_singleton()->get_ticks_msec() + FOLIAGE_STATIONARY_STAMP_INTERVAL_MSEC;
}

void CrimsonTerrainEditorPlugin::_process_foliage_stroke() {
	CrimsonTerrain *terrain = _get_terrain();
	const Camera3D *camera = ObjectDB::get_instance<Camera3D>(foliage_stroke_camera_id);
	const Input *input = Input::get_singleton();
	if (!terrain || !camera || !camera->is_inside_tree() || !input->is_mouse_button_pressed(MouseButton::LEFT)) {
		_finish_stroke();
		return;
	}
	if (foliage_cursor_valid && OS::get_singleton()->get_ticks_msec() >= next_foliage_stamp_time) {
		const Viewport *viewport = camera->get_viewport();
		if (viewport->get_visible_rect().has_point(viewport->get_mouse_position()) &&
				!input->is_physical_key_pressed(Key::ALT) && !input->is_mouse_button_pressed(MouseButton::MIDDLE) &&
				!input->is_mouse_button_pressed(MouseButton::RIGHT)) {
			const CrimsonFoliageMeshQuery::Hit *mesh_hit = foliage_cursor_mesh_hit.receiver.is_valid() ? &foliage_cursor_mesh_hit : nullptr;
			_apply_foliage_stamp(terrain, foliage_cursor_hit, mesh_hit);
		}
	}
}

void CrimsonTerrainEditorPlugin::_finish_foliage_stroke(CrimsonTerrain *p_terrain) {
	set_process(false);
	foliage_stroke_types.clear();
	foliage_stroke_camera_id = ObjectID();
	foliage_cursor_valid = false;
	if (_is_foliage_selection_mode(brush_mode)) {
		foliage_selection_stroke_chunks.clear();
		return;
	}
	if (!p_terrain) {
		return;
	}
	Dictionary before;
	Dictionary after;
	p_terrain->end_foliage_stroke(before, after);
	if (before.is_empty() || before == after) {
		return;
	}
	String action;
	switch (brush_mode) {
		case BrushMode::FOLIAGE_ERASE:
			action = TTR("Erase Foliage");
			break;
		case BrushMode::FOLIAGE_SINGLE:
			action = TTR("Place Foliage Instance");
			break;
		case BrushMode::FOLIAGE_REAPPLY:
			action = TTR("Reapply Foliage Settings");
			break;
		case BrushMode::FOLIAGE_FILL:
			action = TTR("Fill Terrain with Foliage");
			break;
		default:
			action = TTR("Paint Foliage");
			break;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(action, UndoRedo::MERGE_DISABLE, p_terrain);
	undo_redo->add_do_method(p_terrain, SNAME("apply_foliage_patch"), after);
	undo_redo->add_undo_method(p_terrain, SNAME("apply_foliage_patch"), before);
	undo_redo->commit_action(false);
}

#endif // TOOLS_ENABLED
