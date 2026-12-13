#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_foliage_asset_picker.h"
#include "crimson_foliage_type.h"
#include "crimson_plant_variation_library.h"
#include "crimson_terrain.h"

#include "core/input/input.h"
#include "core/io/dir_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "editor/docks/editor_dock.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/gui/editor_spin_slider.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/foldable_container.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/scroll_bar.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/split_container.h"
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
constexpr int PALETTE_CARD_WIDTH = 89;
constexpr int PALETTE_CARD_HEIGHT = 93;
constexpr int PALETTE_PREVIEW_HEIGHT = 52;
constexpr int PALETTE_CARD_PADDING = 4;

enum SinglePlacement {
	SINGLE_ALL_ENABLED,
	SINGLE_CYCLE,
};

EditorSpinSlider *add_brush_number(GridContainer *p_grid, const String &p_label, const StringName &p_name, double p_min, double p_max, double p_step, double p_value, const String &p_suffix) {
	Label *label = memnew(Label(p_label));
	p_grid->add_child(label);
	EditorSpinSlider *number = memnew(EditorSpinSlider);
	number->set_name(p_name);
	number->set_accessibility_name(p_label);
	number->set_control_state(EditorSpinSlider::CONTROL_STATE_PREFER_SLIDER);
	number->set_min(p_min);
	number->set_max(p_max);
	number->set_step(p_step);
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

void show_brush_field(Control *p_field, bool p_visible) {
	Object::cast_to<Control>(p_field->get_parent()->get_child(p_field->get_index() - 1))->set_visible(p_visible);
	p_field->set_visible(p_visible);
}

bool is_foliage_asset_path(const String &p_path) {
	const String extension = p_path.get_extension().to_lower();
	return extension == "tscn" || extension == "scn" || extension == "gltf" || extension == "glb" ||
			extension == "fbx" || extension == "blend" || extension == "obj" || extension == "mesh" ||
			extension == "tres" || extension == "res";
}

String get_foliage_type_name(const FoliageType *p_type, const String &p_manifest_name = String()) {
	if (!p_type->get_name().is_empty()) {
		return p_type->get_name();
	}
	if (!p_manifest_name.is_empty()) {
		return p_manifest_name;
	}
	const Ref<Resource> source = p_type->get_source();
	if (source.is_valid() && !source->get_path().is_empty()) {
		return source->get_path().get_file().get_basename().capitalize();
	}
	if (!p_type->get_path().is_empty()) {
		return p_type->get_path().get_file().get_basename().capitalize();
	}
	return TTR("Unnamed Foliage Type");
}

Dictionary get_foliage_source_metadata(const String &p_path) {
	const String path = p_path.simplify_path();
	const String stem = CrimsonPlantVariationLibrary::source_asset_stem(path);
	if (stem.is_empty()) {
		return Dictionary();
	}
	Dictionary matching_stem;
	for (const Variant &item : CrimsonPlantVariationLibrary::source_assets()) {
		if (item.get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary row = item;
		const String catalogue_path = CrimsonPlantVariationLibrary::resolve_source_path(row.get("relativePath", ""));
		const String imported_path = CrimsonPlantVariationLibrary::resolve_source_path(row.get("sourceRelativePath", ""));
		if (catalogue_path == path || imported_path == path) {
			return row;
		}
		if (matching_stem.is_empty() && CrimsonPlantVariationLibrary::source_asset_stem(catalogue_path) == stem) {
			matching_stem = row;
		}
	}
	return matching_stem;
}
} // namespace

Control *CrimsonTerrainEditorPlugin::_build_foliage_tab() {
	VBoxContainer *surface = memnew(VBoxContainer);
	surface->set_name("Foliage");
	surface->set_v_size_flags(Control::SIZE_EXPAND_FILL);

	FoldableContainer *brush_panel = memnew(FoldableContainer);
	brush_panel->set_name("TerrainFoliageSettings");
	brush_panel->set_title(TTRC("Brush"));
	surface->add_child(brush_panel);

	VSplitContainer *split = memnew(VSplitContainer);
	split->set_name("FoliagePaletteAndDetails");
	split->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	split->set_drag_area_margin_begin(4 * EDSCALE);
	split->set_drag_area_margin_end(4 * EDSCALE);
	surface->add_child(split);

	VBoxContainer *library = memnew(VBoxContainer);
	library->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	split->add_child(library);

	HBoxContainer *filters = memnew(HBoxContainer);
	library->add_child(filters);
	add_foliage_button = memnew(Button(TTRC("+ Foliage")));
	add_foliage_button->set_name("BrowseFoliageAssets");
	add_foliage_button->set_tooltip_text(TTRC("Add a foliage preset, mesh, or static scene."));
	add_foliage_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_foliage));
	filters->add_child(add_foliage_button);

	foliage_search = memnew(LineEdit);
	foliage_search->set_name("FilterFoliageAssets");
	foliage_search->set_placeholder(TTRC("Search palette"));
	foliage_search->set_accessibility_name(TTRC("Search foliage palette"));
	foliage_search->set_clear_button_enabled(true);
	foliage_search->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_search->connect(SNAME("text_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_filter_foliage_tiles));
	filters->add_child(foliage_search);

	foliage_tag_filter = memnew(OptionButton);
	foliage_tag_filter->set_name("FilterFoliageTag");
	foliage_tag_filter->set_accessibility_name(TTRC("Filter foliage by tag"));
	foliage_tag_filter->set_fit_to_longest_item(false);
	foliage_tag_filter->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	foliage_tag_filter->set_custom_minimum_size(Size2(68, 0) * EDSCALE);
	foliage_tag_filter->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_tag_changed));
	filters->add_child(foliage_tag_filter);

	foliage_palette_count = memnew(Label);
	foliage_palette_count->set_theme_type_variation(SNAME("SmallLabel"));
	foliage_palette_count->set_tooltip_text(TTRC("Enabled types are included when you paint with the foliage brush."));
	library->add_child(foliage_palette_count);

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
	foliage_palette->add_theme_constant_override(SNAME("h_separation"), 4 * EDSCALE);
	foliage_palette->add_theme_constant_override(SNAME("v_separation"), 4 * EDSCALE);
	assets->add_child(foliage_palette);
	foliage_palette_scroll->set_drag_forwarding(Callable(), callable_mp(this, &CrimsonTerrainEditorPlugin::_can_drop_foliage_assets), callable_mp(this, &CrimsonTerrainEditorPlugin::_drop_foliage_assets));
	foliage_palette_scroll->connect(SceneStringName(visibility_changed), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_foliage_preview));
	foliage_palette_scroll->connect(SceneStringName(tree_exiting), callable_mp(this, &CrimsonTerrainEditorPlugin::_stop_foliage_previews));

	VBoxContainer *settings = memnew(VBoxContainer);
	brush_panel->add_child(settings);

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

	brush->add_child(memnew(Label(TTRC("Single Placement"))));
	foliage_single_mode = memnew(OptionButton);
	foliage_single_mode->set_name("TerrainFoliageSinglePlacement");
	foliage_single_mode->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_single_mode->set_fit_to_longest_item(false);
	foliage_single_mode->add_item(TTRC("All Enabled"), SINGLE_ALL_ENABLED);
	foliage_single_mode->add_item(TTRC("Cycle Through"), SINGLE_CYCLE);
	foliage_single_mode->set_tooltip_text(TTRC("Place one of each enabled type, or advance through enabled types in palette order."));
	foliage_single_mode->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_single_mode_changed));
	brush->add_child(foliage_single_mode);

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

	foliage_radius = add_brush_number(brush, TTRC("Radius"), SNAME("TerrainFoliageRadius"), 0.1, 512.0, 0.1, 12.0, "m");
	foliage_paint_density = add_brush_number(brush, TTRC("Paint Density"), SNAME("TerrainFoliagePaintDensity"), 0.0, 1.0, 0.01, 0.5, "");
	foliage_paint_density->set_tooltip_text(TTRC("Fraction of each enabled type's density to paint."));
	foliage_erase_density = add_brush_number(brush, TTRC("Erase Density"), SNAME("TerrainFoliageEraseDensity"), 0.0, 1.0, 0.01, 0.0, "");
	foliage_erase_density->set_tooltip_text(TTRC("Fraction of each enabled type's base density to leave behind."));

	foliage_selection_actions = memnew(HBoxContainer);
	settings->add_child(foliage_selection_actions);
	Button *select_all = memnew(Button(TTRC("All")));
	select_all->set_name("SelectAllFoliage");
	select_all->set_tooltip_text(TTRC("Select all instances of the enabled foliage types."));
	select_all->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_all_enabled_foliage));
	foliage_selection_actions->add_child(select_all);
	delete_selected_foliage_button = memnew(Button(TTRC("Delete Selected")));
	delete_selected_foliage_button->set_name("DeleteSelectedFoliage");
	delete_selected_foliage_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_delete_selected_foliage));
	foliage_selection_actions->add_child(delete_selected_foliage_button);
	clear_foliage_selection_button = memnew(Button(TTRC("Deselect")));
	clear_foliage_selection_button->set_name("ClearFoliageSelection");
	clear_foliage_selection_button->set_tooltip_text(TTRC("Clear the viewport selection."));
	clear_foliage_selection_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_clear_foliage_selection));
	foliage_selection_actions->add_child(clear_foliage_selection_button);

	foliage_summary = memnew(Label);
	foliage_summary->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	settings->add_child(foliage_summary);
	foliage_type_details = _build_foliage_variation();
	foliage_type_details->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	foliage_type_details->set_stretch_ratio(1.4);
	foliage_type_details->set_custom_minimum_size(Size2(0, 135) * EDSCALE);
	split->add_child(foliage_type_details);
	foliage_type_details->hide();

	foliage_asset_picker = memnew(CrimsonFoliageAssetPicker(
			callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_files_selected),
			callable_mp(this, &CrimsonTerrainEditorPlugin::_open_foliage_files),
			callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_foliage_preview)));
	foliage_dock->add_child(foliage_asset_picker);

	foliage_dialog = memnew(EditorFileDialog);
	foliage_dialog->set_name("TerrainFoliageFileDialog");
	foliage_dialog->set_title(TTRC("Add Foliage Assets"));
	foliage_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	foliage_dialog->set_file_mode(EditorFileDialog::FILE_MODE_OPEN_FILES);
	foliage_dialog->add_filter("*.tscn,*.scn,*.gltf,*.glb,*.fbx,*.blend,*.obj,*.mesh,*.tres,*.res", TTRC("Mesh, Scene, or Foliage Type"));
	foliage_dialog->connect(SNAME("files_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_files_selected));
	foliage_dock->add_child(foliage_dialog);
	_build_foliage_context_menu();
	_refresh_foliage_tags();
	_foliage_tool_changed(0);
	return surface;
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
	show_brush_field(foliage_single_mode, mode == BrushMode::FOLIAGE_SINGLE);
	show_brush_field(foliage_radius, mode != BrushMode::FOLIAGE_SINGLE && mode != BrushMode::FOLIAGE_SELECT);
	show_brush_field(foliage_paint_density, paint || mode == BrushMode::FOLIAGE_FILL);
	show_brush_field(foliage_erase_density, paint || mode == BrushMode::FOLIAGE_ERASE);
	foliage_selection_actions->set_visible(selection);
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_foliage_single_mode_changed(int p_index) {
	_finish_stroke();
	next_single_foliage_type = 0;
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
	foliage_replace_type_id = ObjectID();
	foliage_dialog_terrain_id = terrain_id;
	foliage_asset_picker->open(add_foliage_button);
}

void CrimsonTerrainEditorPlugin::_open_foliage_files() {
	if (!_get_terrain() || terrain_id != foliage_dialog_terrain_id) {
		return;
	}
	if (foliage_dialog->get_current_dir() == "res://" && DirAccess::dir_exists_absolute("res://vegetation")) {
		foliage_dialog->set_current_dir("res://vegetation");
	}
	foliage_dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_foliage_files_selected(const PackedStringArray &p_paths) {
	if (terrain_id != foliage_dialog_terrain_id || !_get_terrain()) {
		return;
	}
	if (_replace_foliage_from_paths(p_paths)) {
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
		return resource.is_valid() && (Object::cast_to<Mesh>(resource.ptr()) || Object::cast_to<PackedScene>(resource.ptr()) || Object::cast_to<FoliageType>(resource.ptr()));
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
	Terrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	const TypedArray<FoliageType> before = terrain->get_foliage_types();
	TypedArray<FoliageType> after = before.duplicate();
	HashSet<Ref<FoliageType>> types;
	HashSet<Ref<Resource>> sources;
	Vector<int> empty_slots;
	for (int i = 0; i < after.size(); ++i) {
		const Ref<FoliageType> type = after[i];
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
		Ref<FoliageType> type = resource;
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
			const Dictionary source_info = get_foliage_source_metadata(resource->get_path());
			type->set_auto_ground_contact(source_info.get("autoGroundContact", true));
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
		if (FoliageType *type = ObjectDB::get_instance<FoliageType>(tile.type_id)) {
			const Callable changed = callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_tile_preview).bind(entry.key, tile.type_id, true);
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
	Terrain *terrain = _get_terrain();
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
		const TypedArray<FoliageType> types = terrain->get_foliage_types();
		Ref<ButtonGroup> group;
		group.instantiate();
		for (int i = 0; i < types.size(); ++i) {
			const Ref<FoliageType> type = types[i];
			if (type.is_null()) {
				continue;
			}
			FoliageTile tile;
			tile.type_id = type->get_instance_id();
			palette_types.insert(tile.type_id);
			const Ref<Resource> source = type->get_source();
			const String name = get_foliage_type_name(type.ptr());
			const String source_path = source.is_valid() ? source->get_path() : String();

			tile.button = memnew(Button);
			tile.button->set_name(vformat("FoliageAsset%d", i));
			tile.button->set_toggle_mode(true);
			tile.button->set_button_group(group);
			tile.button->set_custom_minimum_size(Size2(PALETTE_CARD_WIDTH, PALETTE_CARD_HEIGHT) * EDSCALE);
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
			tile.button->connect(SceneStringName(gui_input), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_tile_context_input).bind(i));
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
			footer->set_custom_minimum_size(Size2(0, 28) * EDSCALE);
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
			tile.caption = caption;

			tile.enabled = memnew(CheckBox);
			tile.enabled->set_name("Enabled");
			tile.enabled->set_tooltip_text(TTRC("Include this type when painting with the brush."));
			tile.enabled->set_accessibility_name(vformat(TTR("Enable %s for painting"), name));
			tile.enabled->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
			tile.enabled->set_pressed_no_signal(!inactive_foliage_types.has(i));
			tile.enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_toggle_foliage_type).bind(i));
			tile.enabled->connect(SceneStringName(gui_input), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_tile_context_input).bind(i));
			footer->add_child(tile.enabled);
			foliage_tiles.insert(i, tile);
			const Callable changed = callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_tile_preview).bind(i, tile.type_id, true);
			type->connect_changed(changed, CONNECT_DEFERRED);
			_refresh_foliage_tile_preview(i, tile.type_id, false);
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
		selected_foliage_type = -1;
	}
	_refresh_foliage_tags();
	_filter_foliage_tiles(foliage_search->get_text());
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_update_foliage_selection() {
	const FoliageTile *selected = foliage_tiles.getptr(selected_foliage_type);
	int active = 0;
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		entry.value.button->set_pressed_no_signal(entry.key == selected_foliage_type);
		const bool enabled = !inactive_foliage_types.has(entry.key);
		entry.value.enabled->set_pressed_no_signal(enabled);
		active += enabled;
	}
	foliage_palette_count->set_text(vformat(TTR("%d/%d enabled"), active, foliage_tiles.size()));
	remove_foliage_button->set_disabled(selected == nullptr);
	delete_selected_foliage_button->set_disabled(foliage_selection_count == 0);
	clear_foliage_selection_button->set_disabled(foliage_selection_count == 0);
	const BrushMode mode = BrushMode(foliage_tool->get_selected_id());
	if (foliage_tiles.is_empty()) {
		foliage_summary->set_text(String());
	} else if (mode == BrushMode::FOLIAGE_SINGLE) {
		if (active == 0) {
			foliage_summary->set_text(TTR("Enable a foliage type in the palette to place it."));
		} else if (foliage_single_mode->get_selected_id() == SINGLE_CYCLE) {
			foliage_summary->set_text(TTR("Click a surface to place the next enabled type."));
		} else {
			foliage_summary->set_text(TTR("Click a surface to place one instance of each enabled type."));
		}
	} else if (mode == BrushMode::FOLIAGE_FILL) {
		foliage_summary->set_text(TTR("Click a surface to fill the brush area with enabled types."));
	} else if (mode == BrushMode::FOLIAGE_REAPPLY) {
		foliage_summary->set_text(TTR("Drag to reapply placement settings."));
	} else if (_is_foliage_selection_mode(mode)) {
		foliage_summary->set_text(mode == BrushMode::FOLIAGE_SELECT ? vformat(TTR("%d selected. Ctrl-click toggles, Shift-click adds."), foliage_selection_count) : vformat(TTR("%d selected. Shift adds, Ctrl removes."), foliage_selection_count));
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
	const int tag_index = foliage_tag_filter->get_selected();
	const String tag = tag_index >= 0 ? String(foliage_tag_filter->get_item_metadata(tag_index)) : String();
	const Vector<String> words = p_filter.to_lower().split(" ", false);
	int visible_count = 0;
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		bool visible = tag.is_empty() || entry.value.tags.has(tag);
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

void CrimsonTerrainEditorPlugin::_foliage_tag_changed(int p_index) {
	_filter_foliage_tiles(foliage_search->get_text());
}

void CrimsonTerrainEditorPlugin::_refresh_foliage_tags() {
	const int selected = foliage_tag_filter->get_selected();
	const String previous = selected >= 0 ? String(foliage_tag_filter->get_item_metadata(selected)) : String();
	PackedStringArray tags;
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		for (const String &tag : entry.value.tags) {
			if (!tags.has(tag)) {
				tags.push_back(tag);
			}
		}
	}
	tags.sort_custom<NaturalNoCaseComparator>();
	foliage_tag_filter->clear();
	foliage_tag_filter->add_item(TTRC("All Tags"));
	foliage_tag_filter->set_item_metadata(0, String());
	int next_selected = 0;
	for (const String &tag : tags) {
		const int index = foliage_tag_filter->get_item_count();
		foliage_tag_filter->add_item(tag);
		foliage_tag_filter->set_item_metadata(index, tag);
		if (tag == previous) {
			next_selected = index;
		}
	}
	foliage_tag_filter->select(next_selected);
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

void CrimsonTerrainEditorPlugin::_refresh_foliage_tile_preview(int p_index, ObjectID p_type_id, bool p_refresh_filters) {
	FoliageTile *tile = foliage_tiles.getptr(p_index);
	const FoliageType *type = ObjectDB::get_instance<FoliageType>(p_type_id);
	if (!tile || tile->type_id != p_type_id || !type) {
		return;
	}
	const Ref<Resource> source = type->get_source();
	const String source_path = source.is_valid() ? source->get_path() : String();
	const Dictionary source_info = get_foliage_source_metadata(source_path);
	String manifest_name;
	if (!source_info.is_empty()) {
		manifest_name = CrimsonFoliageAssetPicker::make_catalogue_name(source_info);
		if (String(source_info.get("relativePath", "")).get_extension() != source_path.get_extension()) {
			manifest_name = vformat(TTR("%s (Imported)"), manifest_name);
		}
	}
	const String name = get_foliage_type_name(type, manifest_name);
	tile->caption->set_text(name);
	tile->button->set_accessibility_name(name);
	tile->button->set_tooltip_text(source_path.is_empty() ? name : name + "\n" + source_path);
	tile->enabled->set_accessibility_name(vformat(TTR("Enable %s for painting"), name));

	PackedStringArray tags = source_info.get("tags", PackedStringArray());
	for (const String &raw_tag : type->get_tags()) {
		const String tag = raw_tag.strip_edges();
		if (!tag.is_empty() && !tags.has(tag)) {
			tags.push_back(tag);
		}
	}
	tags.sort_custom<NaturalNoCaseComparator>();
	const String search_text = (name + " " + source_path + " " + String(" ").join(tags)).to_lower();
	const bool tags_changed = tile->tags != tags;
	const bool search_changed = tile->search_text != search_text;
	tile->tags = tags;
	tile->search_text = search_text;
	if (p_refresh_filters && tags_changed) {
		_refresh_foliage_tags();
	}
	if (p_refresh_filters && search_changed) {
		_filter_foliage_tiles(foliage_search->get_text());
		if (p_index == selected_foliage_type) {
			_refresh_foliage_variation();
		}
	}

	const FoliagePreview *cached = foliage_previews.getptr(p_type_id);
	if (cached && (source.is_null() || cached->source_id != source->get_instance_id() || cached->source_version != source->get_edited_version())) {
		foliage_previews.erase(p_type_id);
		cached = nullptr;
	}
	tile->preview->set_texture(cached && cached->texture.is_valid() ? cached->texture : tile->preview->get_editor_theme_icon(SNAME("Mesh")));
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
	if (foliage_preview_type.is_valid() || !foliage_preview_picker_path.is_empty() || !foliage_palette_scroll ||
			DisplayServer::get_singleton()->get_name() == "headless") {
		return;
	}
	while (foliage_asset_picker) {
		const String path = foliage_asset_picker->get_next_preview_path();
		if (path.is_empty()) {
			break;
		}
		const Ref<Resource> resource = ResourceLoader::load(path);
		Ref<FoliageType> type = resource;
		if (type.is_null() && resource.is_valid()) {
			type.instantiate();
			type->set_source(resource);
		}
		if (type.is_valid() && _render_foliage_preview(type)) {
			foliage_preview_picker_path = path;
			return;
		}
		foliage_asset_picker->set_preview(path, Ref<Texture2D>());
	}
	if (!foliage_palette_scroll->is_visible_in_tree()) {
		return;
	}
	const Rect2 visible = foliage_palette_scroll->get_global_rect();
	for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
		const FoliageTile &tile = entry.value;
		if (!tile.button->is_visible_in_tree() || !visible.intersects(tile.button->get_global_rect()) || foliage_previews.has(tile.type_id)) {
			continue;
		}
		const Ref<FoliageType> type = ObjectDB::get_instance<FoliageType>(tile.type_id);
		if (type.is_null()) {
			continue;
		}
		const Ref<Resource> source = type->get_source();
		if (source.is_null()) {
			continue;
		}
		if (!_render_foliage_preview(type)) {
			foliage_previews.insert(tile.type_id, { source->get_instance_id(), source->get_edited_version(), Ref<Texture2D>() });
			continue;
		}
		foliage_preview_type = tile.type_id;
		foliage_preview_source = source->get_instance_id();
		foliage_preview_source_version = source->get_edited_version();
		return;
	}
}

bool CrimsonTerrainEditorPlugin::_render_foliage_preview(const Ref<FoliageType> &p_type) {
	const Vector<FoliageType::VisualPart> &parts = p_type->get_visual_parts();
	AABB bounds;
	bool found = false;
	for (const FoliageType::VisualPart &part : parts) {
		if (part.shadow_casting == RSE::SHADOW_CASTING_SETTING_SHADOWS_ONLY) {
			continue;
		}
		const AABB visible_bounds = part.transform.xform(part.mesh->get_aabb());
		bounds = found ? bounds.merge(visible_bounds) : visible_bounds;
		found = true;
	}
	const real_t extent = bounds.get_longest_axis_size();
	if (!found || !bounds.is_finite() || extent <= CMP_EPSILON) {
		return false;
	}
	if (!foliage_preview_viewport) {
		// Capture one visible asset at a time in the shared thumbnail stage.
		foliage_preview_viewport = memnew(SubViewport);
		foliage_preview_viewport->set_name("FoliageThumbnailStage");
		foliage_preview_viewport->set_size(Size2i(PREVIEW_SIZE, PREVIEW_SIZE));
		foliage_preview_viewport->set_use_own_world_3d(true);
		foliage_preview_viewport->set_transparent_background(true);
		foliage_preview_viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
		foliage_dock->add_child(foliage_preview_viewport, false, Node::INTERNAL_MODE_BACK);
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
	for (const FoliageType::VisualPart &part : parts) {
		// Disabling shadows on a shadow-only surface would expose its caster mask.
		if (part.shadow_casting == RSE::SHADOW_CASTING_SETTING_SHADOWS_ONLY) {
			continue;
		}
		MeshInstance3D *thumbnail_mesh = memnew(MeshInstance3D);
		thumbnail_mesh->set_mesh(part.mesh);
		thumbnail_mesh->set_material_override(part.material_override);
		thumbnail_mesh->set_material_overlay(part.material_overlay);
		thumbnail_mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		thumbnail_mesh->set_transform(fit * part.transform);
		foliage_preview_model->add_child(thumbnail_mesh);
	}
	RenderingServer::get_singleton()->connect(SNAME("frame_post_draw"), callable_mp(this, &CrimsonTerrainEditorPlugin::_finish_foliage_preview), CONNECT_ONE_SHOT);
	foliage_preview_viewport->set_update_mode(SubViewport::UPDATE_ONCE);
	return true;
}

void CrimsonTerrainEditorPlugin::_finish_foliage_preview() {
	if ((!foliage_preview_type.is_valid() && foliage_preview_picker_path.is_empty()) || !foliage_preview_viewport) {
		return;
	}
	const Ref<Image> image = foliage_preview_viewport->get_texture()->get_image();
	FoliagePreview preview{ foliage_preview_source, foliage_preview_source_version, Ref<Texture2D>() };
	if (image.is_valid() && !image->is_empty()) {
		preview.texture = ImageTexture::create_from_image(image);
	}
	if (!foliage_preview_picker_path.is_empty()) {
		foliage_asset_picker->set_preview(foliage_preview_picker_path, preview.texture);
	} else {
		for (const KeyValue<int, FoliageTile> &entry : foliage_tiles) {
			if (entry.value.type_id == foliage_preview_type) {
				foliage_previews.insert(foliage_preview_type, preview);
				_refresh_foliage_tile_preview(entry.key, entry.value.type_id, false);
			}
		}
	}
	foliage_preview_type = ObjectID();
	foliage_preview_picker_path = String();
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
	foliage_preview_picker_path = String();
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
	foliage_asset_picker = nullptr;
	foliage_palette_scroll = nullptr;
	foliage_preview_viewport = nullptr;
	foliage_preview_camera = nullptr;
	foliage_preview_model = nullptr;
}

void CrimsonTerrainEditorPlugin::_remove_empty_foliage_type() {
	Terrain *terrain = _get_terrain();
	if (!terrain || selected_foliage_type < 0) {
		return;
	}
	_finish_stroke();
	const TypedArray<FoliageType> before = terrain->get_foliage_types();
	if (selected_foliage_type >= before.size()) {
		return;
	}
	if (terrain->get_foliage_instance_count(selected_foliage_type) > 0) {
		EditorNode::get_singleton()->show_warning(TTR("Erase the instances of this type before removing it from the palette."));
		return;
	}
	TypedArray<FoliageType> after = before.duplicate();
	after[selected_foliage_type] = Variant();
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(TTR("Remove Foliage Type"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_foliage_types"), after);
	undo_redo->add_undo_method(terrain, SNAME("set_foliage_types"), before);
	undo_redo->commit_action();
}

bool CrimsonTerrainEditorPlugin::_begin_foliage_stroke(Terrain *p_terrain, Camera3D *p_camera, BrushMode p_mode) {
	foliage_stroke_types.clear();
	const TypedArray<FoliageType> types = p_terrain->get_foliage_types();
	for (int i = 0; i < types.size(); ++i) {
		const Ref<FoliageType> type = types[i];
		if (!inactive_foliage_types.has(i) && type.is_valid()) {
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

void CrimsonTerrainEditorPlugin::_apply_foliage_stamp(Terrain *p_terrain, const Vector3 &p_at, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	Terrain::FoliageBrushMode mode;
	switch (brush_mode) {
		case BrushMode::FOLIAGE_PAINT:
			mode = Terrain::FOLIAGE_PAINT;
			break;
		case BrushMode::FOLIAGE_ERASE:
			mode = Terrain::FOLIAGE_ERASE;
			break;
		case BrushMode::FOLIAGE_SINGLE:
			mode = Terrain::FOLIAGE_SINGLE;
			break;
		case BrushMode::FOLIAGE_REAPPLY:
			mode = Terrain::FOLIAGE_REAPPLY;
			break;
		case BrushMode::FOLIAGE_FILL:
			mode = Terrain::FOLIAGE_FILL;
			break;
		default:
			return;
	}
	const real_t brush_radius = foliage_radius->get_value();
	const Terrain::FoliageBrushDensity density = { real_t(foliage_paint_density->get_value()), real_t(foliage_erase_density->get_value()) };
	constexpr real_t pressure = 1.0;
	constexpr real_t falloff = 0.0;
	const bool cycle = mode == Terrain::FOLIAGE_SINGLE && foliage_single_mode->get_selected_id() == SINGLE_CYCLE;
	Span<int> stroke_types = foliage_stroke_types.span();
	int cycle_type = 0;
	if (cycle && !stroke_types.is_empty()) {
		cycle_type = stroke_types[0];
		for (int index : stroke_types) {
			if (index >= next_single_foliage_type) {
				cycle_type = index;
				break;
			}
		}
		stroke_types = Span<int>(&cycle_type, 1);
	}
	for (int index : stroke_types) {
		const int applied = p_mesh_hit
				? p_terrain->apply_foliage_mesh_brush(foliage_mesh_query, *p_mesh_hit, brush_radius, pressure, falloff, index, mode, Math::rand(), &density)
				: p_terrain->apply_foliage_editor_brush(p_at, brush_radius, pressure, falloff, index, mode, Math::rand(), density.paint, density.erase);
		if (cycle && applied > 0) {
			next_single_foliage_type = index + 1;
		}
	}
	next_foliage_stamp_time = OS::get_singleton()->get_ticks_msec() + FOLIAGE_STATIONARY_STAMP_INTERVAL_MSEC;
}

void CrimsonTerrainEditorPlugin::_process_foliage_stroke() {
	Terrain *terrain = _get_terrain();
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

void CrimsonTerrainEditorPlugin::_finish_foliage_stroke(Terrain *p_terrain) {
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
			action = TTR("Place Foliage");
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
