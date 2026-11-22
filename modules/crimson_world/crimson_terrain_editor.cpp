#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "crimson_terrain_ground_material.h"
#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "editor/docks/editor_dock.h"
#include "editor/docks/editor_dock_manager.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/inspector/editor_resource_picker.h"
#include "editor/inspector/editor_resource_preview.h"
#include "editor/plugins/editor_plugin_list.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/texture_rect.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "scene/resources/texture.h"

namespace {
constexpr int MAX_STROKE_STAMPS = 16;
constexpr int BRUSH_RING_SEGMENTS = 48;
constexpr double BRUSH_WHEEL_STEP = 0.1;

SpinBox *add_terrain_control(GridContainer *p_grid, const String &p_label, const StringName &p_name, double p_min, double p_max, double p_step, double p_value) {
	Label *label = memnew(Label);
	label->set_text(p_label);
	p_grid->add_child(label);

	SpinBox *number = memnew(SpinBox);
	number->set_name(p_name);
	number->set_min(p_min);
	number->set_max(p_max);
	number->set_step(p_step);
	number->set_value(p_value);
	number->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	p_grid->add_child(number);
	return number;
}
void show_terrain_control(Control *p_control, bool p_visible) {
	Control *label = Object::cast_to<Control>(p_control->get_parent()->get_child(p_control->get_index() - 1));
	if (label) {
		label->set_visible(p_visible);
	}
	p_control->set_visible(p_visible);
}
} // namespace

void CrimsonTerrainEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			dock = memnew(EditorDock);
			dock->set_name("TerrainAuthoringDock");
			dock->set_title(TTRC("Terrain"));
			dock->set_layout_key("CrimsonTerrain");
			dock->set_icon_name(SNAME("GridMap"));
			dock->set_default_slot(EditorDock::DOCK_SLOT_LEFT_BR);
			dock->set_transient(true);

			ScrollContainer *scroll = memnew(ScrollContainer);
			scroll->set_name("TerrainAuthoringScroll");
			scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
			scroll->set_follow_focus(true);
			dock->add_child(scroll);

			VBoxContainer *content = memnew(VBoxContainer);
			content->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			scroll->add_child(content);
			create_controls = memnew(VBoxContainer);
			content->add_child(create_controls);

			GridContainer *dimensions = memnew(GridContainer);
			dimensions->set_columns(2);
			create_controls->add_child(dimensions);
			cells_x = add_terrain_control(dimensions, TTRC("X cells"), SNAME("TerrainCellsX"), 1, CrimsonTerrain::MAX_CELLS_PER_AXIS, 1, 4);
			cells_z = add_terrain_control(dimensions, TTRC("Z cells"), SNAME("TerrainCellsZ"), 1, CrimsonTerrain::MAX_CELLS_PER_AXIS, 1, 4);
			water_level = add_terrain_control(dimensions, TTRC("Water Level"), SNAME("TerrainWaterLevel"), -10000, 10000, 0.1, -1.0);
			water_level->set_suffix("m");
			water_level->set_tooltip_text(TTRC("Water surface elevation. Flat ground starts at Y = 0 m."));

			world_size_button = memnew(Button);
			world_size_button->set_name("TerrainWorldSize");
			world_size_button->set_text(TTRC("Use World Size"));
			world_size_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_use_world_size));
			create_controls->add_child(world_size_button);

			create_button = memnew(Button);
			create_button->set_name("CreateTerrain");
			create_button->set_text(TTRC("Create Terrain"));
			create_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_create_terrain));
			create_controls->add_child(create_button);

			terrain_controls = memnew(VBoxContainer);
			content->add_child(terrain_controls);
			GridContainer *terrain_settings = memnew(GridContainer);
			terrain_settings->set_columns(2);
			terrain_controls->add_child(terrain_settings);
			edit_water_level = add_terrain_control(terrain_settings, TTRC("Water Level"), SNAME("EditTerrainWaterLevel"), -1000, 1000, 0.1, -1.0);
			edit_water_level->set_allow_lesser(true);
			edit_water_level->set_allow_greater(true);
			edit_water_level->set_suffix("m");
			edit_water_level->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_water_level));

			edit_button = memnew(Button);
			edit_button->set_name("EditTerrain");
			edit_button->set_text(TTRC("Edit Terrain"));
			edit_button->set_toggle_mode(true);
			edit_button->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_editing));
			terrain_controls->add_child(edit_button);

			done_button = memnew(Button);
			done_button->set_name("DoneEditingTerrain");
			done_button->set_text(TTRC("Done Editing Terrain"));
			done_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_editing).bind(false));
			done_button->hide();
			add_control_to_container(CONTAINER_SPATIAL_EDITOR_MENU, done_button);

			tabs = memnew(TabContainer);
			tabs->set_name("TerrainAuthoringTabs");
			terrain_controls->add_child(tabs);
			VBoxContainer *sculpt_settings = memnew(VBoxContainer);
			sculpt_settings->set_name(TTRC("Brush"));
			tabs->add_child(sculpt_settings);
			VBoxContainer *paint_settings = memnew(VBoxContainer);
			paint_settings->set_name(TTRC("Paint"));
			tabs->add_child(paint_settings);
			tabs->connect(SNAME("tab_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_tab_changed));
			tabs->connect(SNAME("tab_clicked"), callable_mp(this, &CrimsonTerrainEditorPlugin::_tab_clicked));

			sculpt_tool = memnew(OptionButton);
			sculpt_tool->set_name("TerrainSculptTool");
			sculpt_tool->add_item(TTRC("Raise"), int(BrushMode::RAISE));
			sculpt_tool->add_item(TTRC("Lower"), int(BrushMode::LOWER));
			sculpt_tool->add_item(TTRC("Flatten"), int(BrushMode::FLATTEN));
			sculpt_tool->add_item(TTRC("Smooth"), int(BrushMode::SMOOTH));
			sculpt_tool->add_item(TTRC("Mountain"), int(BrushMode::MOUNTAIN));
			sculpt_tool->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_tool_changed));
			sculpt_settings->add_child(sculpt_tool);

			GridContainer *brush_settings = memnew(GridContainer);
			brush_settings->set_columns(2);
			sculpt_settings->add_child(brush_settings);
			radius = add_terrain_control(brush_settings, TTRC("Radius"), SNAME("TerrainBrushRadius"), 0, 128, 0, 28);
			radius->set_suffix("m");
			radius->set_allow_greater(true);
			radius->set_custom_arrow_step(BRUSH_WHEEL_STEP);
			strength = add_terrain_control(brush_settings, TTRC("Strength"), SNAME("TerrainBrushStrength"), 0, 10, 0, 2);
			strength->set_suffix("m");
			strength->set_allow_greater(true);
			strength->set_custom_arrow_step(BRUSH_WHEEL_STEP);
			smooth_strength = add_terrain_control(brush_settings, TTRC("Strength"), SNAME("TerrainSmoothStrength"), 0, 100, 0, 40);
			smooth_strength->set_suffix("%");
			smooth_strength->set_custom_arrow_step(BRUSH_WHEEL_STEP);
			sculpt_falloff = add_terrain_control(brush_settings, TTRC("Falloff"), SNAME("TerrainSculptFalloff"), 0, 100, 0, 100);
			sculpt_falloff->set_suffix("%");
			mountain_width = add_terrain_control(brush_settings, TTRC("Width"), SNAME("TerrainMountainWidth"), 0, 1000, 0, 360);
			mountain_width->set_suffix("m");
			mountain_width->set_allow_greater(true);
			mountain_width->set_custom_arrow_step(BRUSH_WHEEL_STEP);
			mountain_rise = add_terrain_control(brush_settings, TTRC("Rise"), SNAME("TerrainMountainRise"), 0, 500, 0, 130);
			mountain_rise->set_suffix("m");
			mountain_rise->set_allow_greater(true);
			mountain_rise->set_custom_arrow_step(BRUSH_WHEEL_STEP);

			sculpt_spacing = memnew(Label);
			sculpt_settings->add_child(sculpt_spacing);

			Label *help = memnew(Label);
			help->set_text(TTRC("Drag to sculpt, or draw a ridgeline with Mountain. Shift + wheel changes size. Ctrl + wheel changes strength. Ctrl + Shift + drag flattens to the starting height."));
			help->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			sculpt_settings->add_child(help);
			_sculpt_tool_changed(0);

			Label *library_title = memnew(Label);
			library_title->set_text(TTRC("Material Library"));
			paint_settings->add_child(library_title);
			GridContainer *palette = memnew(GridContainer);
			palette->set_name("TerrainPaintPalette");
			palette->set_columns(2);
			paint_settings->add_child(palette);

			Ref<ButtonGroup> palette_group;
			palette_group.instantiate();
			for (int layer = 0; layer < CrimsonTerrain::PAINT_LAYER_COUNT; ++layer) {
				PaintLayerTile tile;
				tile.button = memnew(Button);
				tile.button->set_name(vformat("TerrainPaintLayer%d", layer));
				tile.button->set_toggle_mode(true);
				tile.button->set_button_group(palette_group);
				tile.button->set_custom_minimum_size(Size2(89, 113) * EDSCALE);
				tile.button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
				tile.button->set_clip_contents(true);
				tile.button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_paint_layer).bind(layer));
				palette->add_child(tile.button);

				VBoxContainer *tile_content = memnew(VBoxContainer);
				tile_content->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
				tile.button->add_child(tile_content);
				tile_content->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT, Control::PRESET_MODE_MINSIZE, 4 * EDSCALE);
				tile_content->set_offset(SIDE_BOTTOM, -12 * EDSCALE);

				tile.thumbnail = memnew(TextureRect);
				tile.thumbnail->set_name("TerrainPaintThumbnail");
				tile.thumbnail->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
				tile.thumbnail->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
				tile.thumbnail->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_COVERED);
				tile.thumbnail->set_custom_minimum_size(Size2(72, 72) * EDSCALE);
				tile.thumbnail->set_h_size_flags(Control::SIZE_SHRINK_CENTER);
				tile_content->add_child(tile.thumbnail);

				tile.caption = memnew(Label);
				tile.caption->set_name("TerrainPaintCaption");
				tile.caption->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
				tile.caption->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
				tile.caption->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
				tile_content->add_child(tile.caption);

				tile.selection = memnew(ColorRect);
				tile.selection->set_name("TerrainPaintSelection");
				tile.selection->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
				tile.button->add_child(tile.selection);
				tile.selection->set_anchors_and_offsets_preset(Control::PRESET_BOTTOM_WIDE);
				tile.selection->set_offset(SIDE_LEFT, 8 * EDSCALE);
				tile.selection->set_offset(SIDE_RIGHT, -8 * EDSCALE);
				tile.selection->set_offset(SIDE_TOP, -8 * EDSCALE);
				tile.selection->set_offset(SIDE_BOTTOM, -5 * EDSCALE);
				paint_layer_tiles.push_back(tile);
			}

			HBoxContainer *material_actions = memnew(HBoxContainer);
			paint_settings->add_child(material_actions);
			add_material_button = memnew(Button);
			add_material_button->set_name("AddTerrainMaterial");
			add_material_button->set_text(TTRC("Add Material"));
			add_material_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			add_material_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_choose_paint_material).bind(false));
			material_actions->add_child(add_material_button);
			replace_material_button = memnew(Button);
			replace_material_button->set_name("ReplaceTerrainMaterial");
			replace_material_button->set_text(TTRC("Replace"));
			replace_material_button->set_tooltip_text(TTRC("Change the selected layer while keeping its painted coverage."));
			replace_material_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_choose_paint_material).bind(true));
			material_actions->add_child(replace_material_button);
			inspect_material_button = memnew(Button);
			inspect_material_button->set_name("InspectTerrainMaterial");
			inspect_material_button->set_text(TTRC("Edit"));
			inspect_material_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_inspect_paint_material));
			material_actions->add_child(inspect_material_button);

			GridContainer *paint_brush = memnew(GridContainer);
			paint_brush->set_columns(2);
			paint_settings->add_child(paint_brush);
			paint_radius = add_terrain_control(paint_brush, TTRC("Radius"), SNAME("TerrainPaintRadius"), 0, 128, 0, 28);
			paint_radius->set_suffix("m");
			paint_radius->set_allow_greater(true);
			paint_radius->set_custom_arrow_step(BRUSH_WHEEL_STEP);
			paint_falloff = add_terrain_control(paint_brush, TTRC("Falloff"), SNAME("TerrainPaintFalloff"), 0, 100, 0, 60);
			paint_falloff->set_suffix("%");
			paint_falloff->set_custom_arrow_step(1.0);
			paint_falloff->set_tooltip_text(TTRC("Portion of the brush radius that feathers toward the edge."));
			paint_strength = add_terrain_control(paint_brush, TTRC("Strength"), SNAME("TerrainPaintStrength"), 0, 100, 0, 25);
			paint_strength->set_suffix("%");
			paint_strength->set_custom_arrow_step(BRUSH_WHEEL_STEP);
			paint_strength->set_tooltip_text(TTRC("How quickly each stamp builds the selected layer."));
			paint_opacity = add_terrain_control(paint_brush, TTRC("Max Opacity"), SNAME("TerrainPaintOpacity"), 0, 100, 0, 100);
			paint_opacity->set_suffix("%");
			paint_opacity->set_custom_arrow_step(1.0);
			paint_opacity->set_tooltip_text(TTRC("Maximum coverage the selected layer can reach from this brush."));

			restore_auto_button = memnew(Button);
			restore_auto_button->set_name("RestoreAutoTerrainMaterial");
			restore_auto_button->set_toggle_mode(true);
			restore_auto_button->set_text(TTRC("Restore Auto Brush"));
			restore_auto_button->set_tooltip_text(TTRC("Select this brush to remove hand-painted coverage."));
			restore_auto_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_paint_layer).bind(0));
			paint_settings->add_child(restore_auto_button);

			auto_enabled = memnew(CheckBox);
			auto_enabled->set_name("TerrainAutoMaterialEnabled");
			auto_enabled->set_text(TTRC("Auto Material"));
			auto_enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_enabled));
			paint_settings->add_child(auto_enabled);

			auto_settings = memnew(VBoxContainer);
			paint_settings->add_child(auto_settings);
			GridContainer *auto_grid = memnew(GridContainer);
			auto_grid->set_columns(2);
			auto_settings->add_child(auto_grid);
			const auto add_material_picker = [&](const String &p_label, bool p_rock) {
				Label *label = memnew(Label);
				label->set_text(p_label);
				auto_grid->add_child(label);
				EditorResourcePicker *picker = memnew(EditorResourcePicker);
				picker->set_name(p_rock ? "TerrainAutoRock" : "TerrainAutoMud");
				picker->set_base_type("StandardMaterial3D,ORMMaterial3D,ShaderMaterial");
				picker->set_h_size_flags(Control::SIZE_EXPAND_FILL);
				picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_material).bind(p_rock));
				auto_grid->add_child(picker);
				return picker;
			};
			auto_rock = add_material_picker(TTRC("Cliff Rock"), true);
			auto_mud = add_material_picker(TTRC("Shore Mud"), false);
			rock_start_slope = add_terrain_control(auto_grid, TTRC("Rock Start"), SNAME("TerrainRockStartSlope"), 0, 90, 0.1, 30);
			rock_full_slope = add_terrain_control(auto_grid, TTRC("Rock Full"), SNAME("TerrainRockFullSlope"), 0, 90, 0.1, 45);
			rock_start_slope->set_suffix(String::chr(0xb0));
			rock_full_slope->set_suffix(String::chr(0xb0));
			rock_start_slope->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_slope).bind(true));
			rock_full_slope->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_slope).bind(false));
			shore_height = add_terrain_control(auto_grid, TTRC("Mud Above Water"), SNAME("TerrainAutoShoreHeight"), 0, 50, 0.1, 1.5);
			shore_height->set_allow_greater(true);
			shore_height->set_suffix("m");
			shore_height->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_shore_height));

			material_dialog = memnew(EditorFileDialog);
			material_dialog->set_name("TerrainMaterialFileDialog");
			material_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
			material_dialog->set_file_mode(EditorFileDialog::FILE_MODE_OPEN_FILE);
			material_dialog->add_filter("*.tres,*.res,*.material,*.gdshader", TTRC("Materials and Terrain Shaders"));
			material_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_paint_material_selected));
			dock->add_child(material_dialog);

			save_button = memnew(Button);
			save_button->set_name("SaveTerrain");
			save_button->set_text(TTRC("Save Terrain"));
			save_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_save_terrain));
			terrain_controls->add_child(save_button);

			status = memnew(Label);
			status->set_name("TerrainStatus");
			status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			content->add_child(status);

			add_dock(dock);
			EditorDockManager::get_singleton()->set_dock_enabled(dock, false);
			set_input_event_forwarding_always_enabled();
			EditorNode::get_singleton()->get_editor_selection()->connect(SNAME("selection_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_update_selection));
			_update_selection();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			EditorNode::get_singleton()->get_editor_plugins_force_input_forwarding()->remove_plugin(this);
			EditorNode::get_singleton()->get_editor_selection()->disconnect(SNAME("selection_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_update_selection));
			if (CrimsonTerrain *terrain = _get_terrain()) {
				terrain->disconnect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
				terrain->disconnect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
				terrain->disconnect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
				terrain->disconnect(SNAME("water_settings_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			}
			_remove_brush_ring();
			remove_control_from_container(CONTAINER_SPATIAL_EDITOR_MENU, done_button);
			memdelete(done_button);
			done_button = nullptr;
			remove_dock(dock);
			memdelete(dock);
			dock = nullptr;
			paint_layer_tiles.clear();
		} break;
	}
}

CrimsonTerrain *CrimsonTerrainEditorPlugin::_get_terrain() const {
	return terrain_id.is_valid() ? ObjectDB::get_instance<CrimsonTerrain>(terrain_id) : nullptr;
}

void CrimsonTerrainEditorPlugin::_update_selection() {
	if (editing) {
		const Node *root = get_editor_interface()->get_edited_scene_root();
		if (_get_terrain() && root && root->get_instance_id() == locked_scene_id && root->is_ancestor_of(_get_terrain())) {
			return;
		}
		_set_editing(false);
		return;
	}
	const List<Node *> nodes = EditorNode::get_singleton()->get_editor_selection()->get_full_selected_node_list();
	CrimsonTerrain *next = nodes.size() == 1 ? Object::cast_to<CrimsonTerrain>(nodes.front()->get()) : nullptr;
	const ObjectID next_id = next ? next->get_instance_id() : ObjectID();
	if (terrain_id == next_id) {
		return;
	}

	_finish_stroke();
	if (CrimsonTerrain *previous = _get_terrain()) {
		previous->disconnect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		previous->disconnect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		previous->disconnect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
		previous->disconnect(SNAME("water_settings_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
	}
	_remove_brush_ring();
	terrain_id = next_id;
	EditorDockManager::get_singleton()->set_dock_enabled(dock, next != nullptr);
	if (next) {
		water_level->set_value_no_signal(next->get_water_level());
		next->connect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		next->connect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		next->connect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
		next->connect(SNAME("water_settings_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		dock->make_visible();
	}
	_refresh_paint_layers();
	_refresh();
}

void CrimsonTerrainEditorPlugin::_refresh() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		status->set_text(String());
		return;
	}
	const bool has_terrain = terrain->has_terrain();
	create_controls->set_visible(!has_terrain);
	terrain_controls->set_visible(has_terrain);

	if (!has_terrain) {
		const StreamingWorld *world = Object::cast_to<StreamingWorld>(terrain->get_parent());
		Vector2i max_cells;
		bool fills_world = false;
		if (world) {
			const Vector2i world_size = world->get_world_size();
			const int cell_size = world->get_cell_size();
			constexpr int max_axis = CrimsonTerrain::MAX_CELLS_PER_AXIS;
			max_cells = (world_size / cell_size).min(Vector2i(max_axis, max_axis));
			fills_world = max_cells * cell_size == world_size;
		}
		cells_x->set_max(MAX(max_cells.x, 1));
		cells_z->set_max(MAX(max_cells.y, 1));
		const bool can_create = max_cells.x > 0 && max_cells.y > 0;
		world_size_button->set_disabled(!can_create || !fills_world);
		create_button->set_disabled(!can_create);
		status->set_text(can_create ? vformat(TTR("Cells are %d m wide. Water shows where the ground is below the water level."), world->get_cell_size()) : TTR("Place Terrain inside a StreamingWorld with at least one full cell."));
		return;
	}

	edit_water_level->set_value_no_signal(terrain->get_water_level());
	sculpt_spacing->set_text(vformat(TTR("Height samples: %s m apart"), String::num(real_t(terrain->get_cell_size()) / CrimsonTerrain::SEGMENTS_PER_CELL, 2)));
	const Vector2i count = terrain->get_cell_count();
	const bool dirty = terrain->has_unsaved_changes();
	save_button->set_disabled(false);
	status->set_text(dirty ? vformat(TTR("%d x %d cells  |  Unsaved terrain"), count.x, count.y) : vformat(TTR("%d x %d cells  |  Saved in %s"), count.x, count.y, terrain->get_storage_path()));
}

void CrimsonTerrainEditorPlugin::_use_world_size() {
	cells_x->set_value(cells_x->get_max());
	cells_z->set_value(cells_z->get_max());
}

void CrimsonTerrainEditorPlugin::_create_terrain() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(terrain->get_parent());
	if (!world) {
		return;
	}
	const Vector2i count(int(cells_x->get_value()), int(cells_z->get_value()));
	if (terrain->create_flat(count, world->get_cell_size())) {
		terrain->set_water_level(water_level->get_value());
		terrain->set_water_enabled(true);
		get_editor_interface()->mark_scene_as_unsaved();
		_refresh();
	}
}

void CrimsonTerrainEditorPlugin::_save_terrain() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	const Node *root = get_editor_interface()->get_edited_scene_root();
	if (!root || root->get_scene_file_path().is_empty()) {
		EditorNode::get_singleton()->show_warning(TTR("Save the scene before saving its terrain."));
		return;
	}
	const Error err = terrain->save_terrain();
	if (err != OK) {
		EditorNode::get_singleton()->show_warning(vformat(TTR("Could not save terrain at %s."), terrain->get_storage_path()));
		return;
	}
	get_editor_interface()->save_scene();
	EditorFileSystem::get_singleton()->scan();
	_refresh();
}

bool CrimsonTerrainEditorPlugin::_is_painting() const {
	return tabs->get_current_tab() == 1;
}

void CrimsonTerrainEditorPlugin::_set_editing(bool p_enabled) {
	const Node *root = get_editor_interface()->get_edited_scene_root();
	const CrimsonTerrain *terrain = _get_terrain();
	p_enabled = p_enabled && terrain && terrain->has_terrain() && root && root->is_ancestor_of(terrain);
	_finish_stroke();
	editing = p_enabled;
	locked_scene_id = p_enabled ? root->get_instance_id() : ObjectID();
	edit_button->set_pressed_no_signal(editing);
	edit_button->set_text(editing ? TTR("Done Editing") : TTR("Edit Terrain"));
	done_button->set_visible(editing);
	_hide_brush_ring();
	if (!editing) {
		_update_selection();
	}
}

void CrimsonTerrainEditorPlugin::_tab_changed(int p_tab) {
	_finish_stroke();
	_hide_brush_ring();
}

void CrimsonTerrainEditorPlugin::_tab_clicked(int p_tab) {
	if (!editing) {
		_set_editing(true);
	}
}

void CrimsonTerrainEditorPlugin::_sculpt_tool_changed(int p_index) {
	_finish_stroke();
	_hide_brush_ring();
	const BrushMode mode = BrushMode(sculpt_tool->get_item_id(p_index));
	const bool mountain = mode == BrushMode::MOUNTAIN;
	show_terrain_control(radius, !mountain);
	show_terrain_control(strength, !mountain && mode != BrushMode::SMOOTH);
	show_terrain_control(smooth_strength, mode == BrushMode::SMOOTH);
	show_terrain_control(sculpt_falloff, !mountain);
	show_terrain_control(mountain_width, mountain);
	show_terrain_control(mountain_rise, mountain);
}

void CrimsonTerrainEditorPlugin::_set_terrain_property(const StringName &p_property, const Variant &p_value) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	const Variant previous = terrain->get(p_property);
	if (previous == p_value) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(vformat(TTR("Change Terrain %s"), String(p_property).capitalize()), UndoRedo::MERGE_ENDS, terrain);
	undo_redo->add_do_property(terrain, p_property, p_value);
	undo_redo->add_undo_property(terrain, p_property, previous);
	undo_redo->commit_action();
}

void CrimsonTerrainEditorPlugin::_set_water_level(double p_value) {
	_set_terrain_property(SNAME("water_level"), p_value);
}

void CrimsonTerrainEditorPlugin::_set_auto_enabled(bool p_enabled) {
	_set_terrain_property(SNAME("auto_material_enabled"), p_enabled);
}

void CrimsonTerrainEditorPlugin::_set_auto_material(const Ref<Resource> &p_resource, bool p_rock) {
	const Ref<Material> material = p_resource;
	if (p_resource.is_valid() && !is_crimson_terrain_material_supported(material)) {
		_refresh_auto_settings();
		EditorNode::get_singleton()->show_warning(TTR("Use a StandardMaterial3D, ORMMaterial3D, or a ShaderMaterial with a terrain_albedo texture uniform."));
		return;
	}
	_set_terrain_property(p_rock ? SNAME("auto_rock_material") : SNAME("auto_mud_material"), material);
}

void CrimsonTerrainEditorPlugin::_set_auto_slope(double p_value, bool p_start) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	Vector2 slope = terrain->get_auto_slope_degrees();
	if (p_start) {
		slope.x = p_value;
		slope.y = MAX(slope.x, slope.y);
	} else {
		slope.y = p_value;
		slope.x = MIN(slope.x, slope.y);
	}
	_set_terrain_property(SNAME("auto_slope_degrees"), slope);
}

void CrimsonTerrainEditorPlugin::_set_shore_height(double p_value) {
	_set_terrain_property(SNAME("auto_shore_height"), p_value);
}

void CrimsonTerrainEditorPlugin::_refresh_auto_settings() {
	const CrimsonTerrain *terrain = _get_terrain();
	const bool enabled = terrain && terrain->is_auto_material_enabled();
	auto_enabled->set_pressed_no_signal(enabled);
	auto_settings->set_visible(enabled);
	restore_auto_button->set_visible(enabled);
	if (terrain) {
		auto_rock->set_edited_resource(terrain->get_auto_rock_material());
		auto_mud->set_edited_resource(terrain->get_auto_mud_material());
		const Vector2 slope = terrain->get_auto_slope_degrees();
		rock_start_slope->set_value_no_signal(slope.x);
		rock_full_slope->set_value_no_signal(slope.y);
		shore_height->set_value_no_signal(terrain->get_auto_shore_height());
	}
}

void CrimsonTerrainEditorPlugin::_refresh_paint_layers() {
	const CrimsonTerrain *terrain = _get_terrain();
	bool has_free_layer = false;
	for (int layer = 0; layer < paint_layer_tiles.size(); ++layer) {
		const PaintLayerTile &tile = paint_layer_tiles[layer];
		const Ref<Material> assigned = terrain ? terrain->get_paint_layer_material(layer) : Ref<Material>();
		const bool populated = terrain && (layer == 0 || assigned.is_valid());
		tile.button->set_visible(populated);
		tile.thumbnail->set_texture(populated ? terrain->get_paint_layer_preview_texture(layer) : Ref<Texture2D>());
		if (!populated) {
			has_free_layer = has_free_layer || layer > 0;
			continue;
		}
		String caption = assigned.is_valid() ? assigned->get_name() : TTR("Forest Floor");
		if (caption.is_empty()) {
			const String path = assigned->get_path();
			caption = path.contains("::") ? String() : path.get_file().get_basename();
		}
		if (caption.is_empty()) {
			caption = vformat(TTR("Layer %d"), layer);
		}
		const String description = layer == 0 ? vformat(TTR("Base: %s"), caption) : caption;
		tile.caption->set_text(caption);
		tile.button->set_tooltip_text(description);
		tile.button->set_accessibility_name(description);
		if (assigned.is_valid()) {
			EditorResourcePreview::get_singleton()->queue_edited_resource_preview(assigned, callable_mp(this, &CrimsonTerrainEditorPlugin::_paint_material_preview_ready).bind(layer, assigned->get_instance_id()));
		}
	}
	add_material_button->set_disabled(!terrain || !has_free_layer);
	const int visible_layer = terrain && paint_layer_tiles[selected_paint_layer].button->is_visible() ? selected_paint_layer : 0;
	_select_paint_layer(visible_layer);
	_refresh_auto_settings();
}

void CrimsonTerrainEditorPlugin::_paint_material_preview_ready(const String &p_path, const Ref<Texture2D> &p_preview, const Ref<Texture2D> &p_small, int p_layer, ObjectID p_material) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || p_preview.is_null()) {
		return;
	}
	const Ref<Material> assigned = terrain->get_paint_layer_material(p_layer);
	if (assigned.is_valid() && assigned->get_instance_id() == p_material) {
		paint_layer_tiles[p_layer].thumbnail->set_texture(p_preview);
	}
}

void CrimsonTerrainEditorPlugin::_select_paint_layer(int p_layer) {
	if (p_layer != selected_paint_layer) {
		_finish_stroke();
		selected_paint_layer = p_layer;
	}
	for (int index = 0; index < paint_layer_tiles.size(); ++index) {
		const PaintLayerTile &tile = paint_layer_tiles[index];
		const bool selected = index == selected_paint_layer;
		tile.button->set_pressed_no_signal(selected);
		const Color accent = tile.button->get_theme_color(SNAME("accent_color"), EditorStringName(Editor));
		tile.selection->set_color(selected ? accent : Color(0, 0, 0, 0));
	}
	const CrimsonTerrain *terrain = _get_terrain();
	replace_material_button->set_disabled(!terrain);
	inspect_material_button->set_disabled(!terrain || terrain->get_paint_layer_material(p_layer).is_null());
	restore_auto_button->set_pressed_no_signal(p_layer == 0);
}

void CrimsonTerrainEditorPlugin::_choose_paint_material(bool p_replace) {
	_finish_stroke();
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	int layer = selected_paint_layer;
	if (!p_replace) {
		layer = 1;
		while (layer < CrimsonTerrain::PAINT_LAYER_COUNT && terrain->get_paint_layer_material(layer).is_valid()) {
			++layer;
		}
	}
	if (layer >= CrimsonTerrain::PAINT_LAYER_COUNT) {
		return;
	}
	material_dialog_terrain_id = terrain_id;
	material_dialog_layer = layer;
	material_dialog->set_title(p_replace ? TTR("Replace Terrain Material") : TTR("Add Terrain Material"));
	material_dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_paint_material_selected(const String &p_path) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain_id != material_dialog_terrain_id || !terrain->has_terrain()) {
		return;
	}
	const Ref<Resource> resource = ResourceLoader::load(p_path);
	Ref<Material> material = resource;
	const Ref<Shader> shader = resource;
	if (shader.is_valid()) {
		Ref<ShaderMaterial> wrapper;
		wrapper.instantiate();
		wrapper->set_shader(shader);
		wrapper->set_name(p_path.get_file().get_basename());
		material = wrapper;
	}
	if (!is_crimson_terrain_material_supported(material)) {
		EditorNode::get_singleton()->show_warning(TTR("Select a StandardMaterial3D, ORMMaterial3D, or a shader with a terrain_albedo texture uniform."));
		return;
	}
	const int layer = material_dialog_layer;
	const Ref<Material> previous = terrain->get_paint_layer_material(layer);
	if (material == previous) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(previous.is_valid() || layer == 0 ? TTR("Replace Terrain Material") : TTR("Add Terrain Material"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_layer_material"), layer, material);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_layer_material"), layer, previous);
	undo_redo->commit_action();
	_select_paint_layer(layer);
}

void CrimsonTerrainEditorPlugin::_inspect_paint_material() {
	const CrimsonTerrain *terrain = _get_terrain();
	if (terrain) {
		const Ref<Material> material = terrain->get_paint_layer_material(selected_paint_layer);
		if (material.is_valid()) {
			get_editor_interface()->edit_resource(material);
		}
	}
}

void CrimsonTerrainEditorPlugin::_show_brush_ring(CrimsonTerrain *p_terrain, const Vector3 &p_at) {
	MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id);
	if (!ring) {
		ring = memnew(MeshInstance3D);
		ring->set_name(SNAME("TerrainBrushPreview"));
		ring->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);

		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		material->set_albedo(Color(0.98, 0.96, 0.68));
		ring->set_material_override(material);

		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		ring->set_mesh(mesh);
		p_terrain->add_child(ring, false, Node::INTERNAL_MODE_BACK);
		brush_ring_id = ring->get_instance_id();
		ring_radius = 0.0;
	}

	const bool painting = _is_painting();
	const bool mountain = !painting && sculpt_tool->get_selected_id() == int(BrushMode::MOUNTAIN);
	const real_t brush_radius = mountain ? mountain_width->get_value() * 0.5 : (painting ? paint_radius : radius)->get_value();
	const real_t falloff = painting ? paint_falloff->get_value() : sculpt_falloff->get_value();
	const real_t inner_radius = mountain ? 0.0 : brush_radius * (1.0 - falloff * 0.01);
	if (brush_radius != ring_radius || inner_radius != ring_inner_radius) {
		Ref<ImmediateMesh> mesh = ring->get_mesh();
		mesh->clear_surfaces();
		const auto add_ring = [&mesh](real_t p_ring_radius) {
			mesh->surface_begin(Mesh::PRIMITIVE_LINE_STRIP);
			for (int i = 0; i <= BRUSH_RING_SEGMENTS; i++) {
				const real_t angle = real_t(Math::TAU) * i / BRUSH_RING_SEGMENTS;
				mesh->surface_add_vertex(Vector3(Math::cos(angle) * p_ring_radius, 0.0, Math::sin(angle) * p_ring_radius));
			}
			mesh->surface_end();
		};
		add_ring(brush_radius);
		if (inner_radius > 0.0 && inner_radius < brush_radius) {
			add_ring(inner_radius);
		}
		ring_radius = brush_radius;
		ring_inner_radius = inner_radius;
	}
	ring->set_global_transform(Transform3D(Basis(), p_at + Vector3(0, 0.15, 0)));
	ring->show();
}

void CrimsonTerrainEditorPlugin::_show_mountain_preview(CrimsonTerrain *p_terrain) {
	MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(mountain_preview_id);
	if (!preview) {
		preview = memnew(MeshInstance3D);
		preview->set_name(SNAME("TerrainMountainPreview"));
		preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		material->set_albedo(Color(0.98, 0.72, 0.38));
		preview->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		preview->set_mesh(mesh);
		p_terrain->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		mountain_preview_id = preview->get_instance_id();
	}

	const Vector3 center = mountain_points[0];
	const real_t rise = mountain_rise->get_value();
	const real_t half_width = mountain_width->get_value() * 0.5;
	const Vector3 up = Vector3(0, 0.2, 0);
	Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES);
	if (mountain_points.size() == 1) {
		mesh->surface_add_vertex(up);
		mesh->surface_add_vertex(up + Vector3(0, rise, 0));
	} else {
		for (int i = 1; i < mountain_points.size(); ++i) {
			const Vector3 previous = mountain_points[i - 1] - center + up;
			const Vector3 current = mountain_points[i] - center + up;
			const Vector3 crest(0, rise, 0);
			const Vector3 offset = Vector3(current.z - previous.z, 0.0, previous.x - current.x).normalized() * half_width;
			mesh->surface_add_vertex(previous + crest);
			mesh->surface_add_vertex(current + crest);
			mesh->surface_add_vertex(previous + offset);
			mesh->surface_add_vertex(current + offset);
			mesh->surface_add_vertex(previous - offset);
			mesh->surface_add_vertex(current - offset);
		}
	}
	mesh->surface_end();
	preview->set_global_transform(Transform3D(Basis(), center));
	preview->show();
}

void CrimsonTerrainEditorPlugin::_hide_brush_ring() {
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(mountain_preview_id)) {
		preview->hide();
	}
	if (MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id)) {
		ring->hide();
	}
}

void CrimsonTerrainEditorPlugin::_remove_brush_ring() {
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(mountain_preview_id)) {
		preview->hide();
		preview->queue_free();
	}
	mountain_preview_id = ObjectID();
	if (MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id)) {
		ring->hide();
		ring->queue_free();
	}
	brush_ring_id = ObjectID();
}

void CrimsonTerrainEditorPlugin::_apply_brush_stamp(CrimsonTerrain *p_terrain, const Vector3 &p_at) {
	const bool painting = brush_mode == BrushMode::PAINT;
	const real_t brush_radius = (painting ? paint_radius : radius)->get_value();
	p_terrain->ensure_editor_brush_detail(p_at, brush_radius);
	if (painting) {
		p_terrain->apply_paint_brush(p_at, brush_radius, paint_strength->get_value() * 0.01, paint_falloff->get_value() * 0.01, paint_opacity->get_value() * 0.01, selected_paint_layer);
		return;
	}
	const real_t falloff = sculpt_falloff->get_value() * 0.01;
	const real_t amount = strength->get_value();
	if (brush_mode == BrushMode::FLATTEN) {
		p_terrain->flatten_height_brush_with_falloff(p_at, brush_radius, amount, flatten_height, falloff);
	} else if (brush_mode == BrushMode::SMOOTH) {
		p_terrain->smooth_height_brush(p_at, brush_radius, smooth_strength->get_value() * 0.01, falloff);
	} else {
		p_terrain->apply_height_brush_with_falloff(p_at, brush_radius, brush_mode == BrushMode::LOWER ? -amount : amount, falloff);
	}
}

void CrimsonTerrainEditorPlugin::_finish_stroke() {
	if (!stroke_active) {
		return;
	}
	stroke_active = false;
	has_last_stamp = false;
	if (CrimsonTerrain *terrain = _get_terrain()) {
		if (brush_mode == BrushMode::MOUNTAIN && !mountain_points.is_empty()) {
			terrain->apply_mountain_ridge(mountain_points, mountain_width->get_value(), mountain_rise->get_value());
		}
		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		if (brush_mode == BrushMode::PAINT) {
			const Dictionary after = terrain->get_paint_weights();
			if (paint_before_stroke != after) {
				undo_redo->create_action(TTR("Paint Terrain"), UndoRedo::MERGE_DISABLE, terrain);
				undo_redo->add_do_method(terrain, SNAME("set_paint_weights"), after);
				undo_redo->add_undo_method(terrain, SNAME("set_paint_weights"), paint_before_stroke);
				undo_redo->commit_action(false);
			}
		} else {
			const PackedFloat32Array after = terrain->get_heights();
			if (heights_before_stroke != after) {
				undo_redo->create_action(TTR("Sculpt Terrain"), UndoRedo::MERGE_DISABLE, terrain);
				undo_redo->add_do_method(terrain, SNAME("set_heights"), after);
				undo_redo->add_undo_method(terrain, SNAME("set_heights"), heights_before_stroke);
				undo_redo->commit_action(false);
			}
		}
	}
	heights_before_stroke.clear();
	paint_before_stroke = Dictionary();
	mountain_points.clear();
	_hide_brush_ring();
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	if (!editing) {
		return AFTER_GUI_INPUT_PASS;
	}
	CrimsonTerrain *terrain = _get_terrain();
	const Node *root = get_editor_interface()->get_edited_scene_root();
	if (!terrain || !terrain->has_terrain() || !root || root->get_instance_id() != locked_scene_id || !root->is_ancestor_of(terrain)) {
		_set_editing(false);
		return AFTER_GUI_INPUT_PASS;
	}

	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo() && key->get_keycode() == Key::ESCAPE) {
		mountain_points.clear();
		_set_editing(false);
		return AFTER_GUI_INPUT_STOP;
	}

	const Ref<InputEventMouse> mouse = p_event;
	if (mouse.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const MouseButton button_index = button.is_valid() ? button->get_button_index() : MouseButton::NONE;
	const bool left_button = button_index == MouseButton::LEFT;
	if (left_button && !button->is_pressed() && stroke_active) {
		_finish_stroke();
		return AFTER_GUI_INPUT_STOP;
	}

	const bool navigating = mouse->is_alt_pressed() || (motion.is_valid() &&
			(motion->get_button_mask().has_flag(MouseButtonMask::MIDDLE) || motion->get_button_mask().has_flag(MouseButtonMask::RIGHT)));
	if (navigating) {
		_hide_brush_ring();
		return AFTER_GUI_INPUT_PASS;
	}
	if (motion.is_valid() && stroke_active && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT)) {
		_finish_stroke();
	}

	const bool painting = _is_painting();
	const bool shift = mouse->is_shift_pressed();
	const bool control = mouse->is_command_or_control_pressed();
	BrushMode mode = painting ? BrushMode::PAINT : BrushMode(sculpt_tool->get_selected_id());
	if (!painting && shift && control) {
		mode = BrushMode::FLATTEN;
	} else if (!painting && shift && mode == BrushMode::RAISE) {
		mode = BrushMode::LOWER;
	}
	const bool mountain = mode == BrushMode::MOUNTAIN;
	SpinBox *active_size = painting ? paint_radius : (mountain ? mountain_width : radius);
	SpinBox *active_strength = painting ? paint_strength : (mountain ? mountain_rise : (mode == BrushMode::SMOOTH ? smooth_strength : strength));
	const bool wheel_up = button_index == MouseButton::WHEEL_UP;
	const bool wheel_down = button_index == MouseButton::WHEEL_DOWN;
	const bool adjust_brush = (wheel_up || wheel_down) && (shift || control);
	if (adjust_brush && button->is_pressed()) {
		const double steps = MAX(1.0, Math::round(double(button->get_factor()))) * (wheel_up ? 1.0 : -1.0);
		SpinBox *setting = control ? active_strength : active_size;
		setting->set_value(setting->get_value() + steps * BRUSH_WHEEL_STEP);
	}
	const bool start_stroke = left_button && button->is_pressed() && (!control || (!painting && shift));
	if (!start_stroke && motion.is_null() && !adjust_brush) {
		return left_button ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	const real_t brush_radius = active_size->get_value() * (mountain ? 0.5 : 1.0);
	const real_t brush_strength = active_strength->get_value();
	if (brush_radius <= 0.0 || brush_strength <= 0.0 || !Math::is_finite(brush_radius) || !Math::is_finite(brush_strength) ||
			(painting && paint_opacity->get_value() <= 0.0)) {
		_finish_stroke();
		_hide_brush_ring();
		return adjust_brush || left_button ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	const Vector2 pixel = mouse->get_position();
	const Vector3 origin = p_camera->project_ray_origin(pixel);
	const Vector3 direction = p_camera->project_ray_normal(pixel);
	Vector3 hit;
	if (!terrain->raycast_editor(origin, direction, hit)) {
		has_last_stamp = false;
		_hide_brush_ring();
		return adjust_brush || left_button || stroke_active ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	if (start_stroke && terrain->ensure_editor_brush_detail(hit, brush_radius)) {
		Vector3 detailed_hit;
		if (terrain->raycast_editor(origin, direction, detailed_hit) && hit.distance_squared_to(detailed_hit) <= brush_radius * brush_radius) {
			hit = detailed_hit;
		}
	}
	_show_brush_ring(terrain, hit);
	if (adjust_brush) {
		if (stroke_active && brush_mode == BrushMode::MOUNTAIN) {
			_show_mountain_preview(terrain);
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (start_stroke) {
		_finish_stroke();
		stroke_active = true;
		brush_mode = mode;
		if (painting) {
			paint_before_stroke = terrain->get_paint_weights();
		} else {
			heights_before_stroke = terrain->get_heights();
			flatten_height = hit.y;
		}
	}
	if (!stroke_active) {
		return AFTER_GUI_INPUT_PASS;
	}

	const int segments = painting ? CrimsonTerrain::PAINT_SEGMENTS_PER_CELL : CrimsonTerrain::SEGMENTS_PER_CELL;
	const real_t sample_spacing = real_t(terrain->get_cell_size()) / segments;
	if (brush_mode == BrushMode::MOUNTAIN) {
		const real_t spacing = MAX(sample_spacing, mountain_width->get_value() * 0.025);
		if (mountain_points.is_empty() || mountain_points[mountain_points.size() - 1].distance_squared_to(hit) >= spacing * spacing) {
			mountain_points.push_back(hit);
		}
		_show_mountain_preview(terrain);
		return AFTER_GUI_INPUT_STOP;
	}
	if (!has_last_stamp) {
		_apply_brush_stamp(terrain, hit);
		last_stamp = hit;
		has_last_stamp = true;
		return AFTER_GUI_INPUT_STOP;
	}

	const Vector2 travel(hit.x - last_stamp.x, hit.z - last_stamp.z);
	const real_t spacing = MAX(brush_radius, sample_spacing) * 0.25;
	const real_t distance = travel.length();
	if (distance >= spacing) {
		const int stamps = int(MIN(distance / spacing, real_t(MAX_STROKE_STAMPS)));
		for (int i = 1; i <= stamps; i++) {
			const real_t t = real_t(i) / stamps;
			_apply_brush_stamp(terrain, last_stamp.lerp(hit, t));
		}
		last_stamp = hit;
	}
	return AFTER_GUI_INPUT_STOP;
}

#endif // TOOLS_ENABLED
