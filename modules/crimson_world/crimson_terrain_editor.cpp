#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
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
#include "editor/plugins/editor_plugin_list.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/texture_rect.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

namespace {
constexpr int MAX_STROKE_STAMPS = 16;
constexpr int BRUSH_RING_SEGMENTS = 48;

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
			HBoxContainer *tools = memnew(HBoxContainer);
			terrain_controls->add_child(tools);
			sculpt_button = memnew(Button);
			sculpt_button->set_name("SculptTerrain");
			sculpt_button->set_text(TTRC("Sculpt"));
			sculpt_button->set_toggle_mode(true);
			sculpt_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			sculpt_button->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_brush_toggled).bind(false));
			tools->add_child(sculpt_button);

			paint_button = memnew(Button);
			paint_button->set_name("PaintTerrain");
			paint_button->set_text(TTRC("Paint"));
			paint_button->set_toggle_mode(true);
			paint_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			paint_button->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_brush_toggled).bind(true));
			tools->add_child(paint_button);

			sculpt_settings = memnew(VBoxContainer);
			terrain_controls->add_child(sculpt_settings);
			GridContainer *brush_settings = memnew(GridContainer);
			brush_settings->set_columns(2);
			sculpt_settings->add_child(brush_settings);
			radius = add_terrain_control(brush_settings, TTRC("Radius"), SNAME("TerrainBrushRadius"), 0, 128, 0, 28);
			radius->set_suffix("m");
			radius->set_allow_greater(true);
			radius->set_custom_arrow_step(1.0);
			strength = add_terrain_control(brush_settings, TTRC("Strength"), SNAME("TerrainBrushStrength"), 0, 10, 0, 2);
			strength->set_suffix("m");
			strength->set_allow_greater(true);
			strength->set_custom_arrow_step(0.25);

			Label *help = memnew(Label);
			help->set_text(TTRC("Left-drag to raise. Shift + left-drag to lower. Ctrl + Shift + left-drag to flatten to the starting height.\nShift + wheel changes radius. Ctrl + wheel changes strength."));
			help->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			sculpt_settings->add_child(help);

			paint_settings = memnew(VBoxContainer);
			paint_settings->hide();
			terrain_controls->add_child(paint_settings);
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

			HBoxContainer *textures = memnew(HBoxContainer);
			paint_settings->add_child(textures);
			add_texture_button = memnew(Button);
			add_texture_button->set_name("AddTerrainTexture");
			add_texture_button->set_text(TTRC("Add Texture"));
			add_texture_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			add_texture_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_choose_paint_texture).bind(false));
			textures->add_child(add_texture_button);
			replace_texture_button = memnew(Button);
			replace_texture_button->set_name("ReplaceTerrainTexture");
			replace_texture_button->set_text(TTRC("Replace Texture"));
			replace_texture_button->set_tooltip_text(TTRC("Change the selected layer everywhere on this terrain, keeping its painted coverage."));
			replace_texture_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
			replace_texture_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_choose_paint_texture).bind(true));
			textures->add_child(replace_texture_button);

			GridContainer *paint_brush = memnew(GridContainer);
			paint_brush->set_columns(2);
			paint_settings->add_child(paint_brush);
			paint_radius = add_terrain_control(paint_brush, TTRC("Radius"), SNAME("TerrainPaintRadius"), 0, 128, 0, 28);
			paint_radius->set_suffix("m");
			paint_radius->set_allow_greater(true);
			paint_radius->set_custom_arrow_step(1.0);
			paint_falloff = add_terrain_control(paint_brush, TTRC("Falloff"), SNAME("TerrainPaintFalloff"), 0, 100, 0, 60);
			paint_falloff->set_suffix("%");
			paint_falloff->set_custom_arrow_step(1.0);
			paint_falloff->set_tooltip_text(TTRC("Portion of the brush radius that feathers toward the edge."));
			paint_strength = add_terrain_control(paint_brush, TTRC("Strength"), SNAME("TerrainPaintStrength"), 0, 100, 0, 25);
			paint_strength->set_suffix("%");
			paint_strength->set_custom_arrow_step(1.0);
			paint_strength->set_tooltip_text(TTRC("How quickly each stamp builds the selected layer."));
			paint_opacity = add_terrain_control(paint_brush, TTRC("Max Opacity"), SNAME("TerrainPaintOpacity"), 0, 100, 0, 100);
			paint_opacity->set_suffix("%");
			paint_opacity->set_custom_arrow_step(1.0);
			paint_opacity->set_tooltip_text(TTRC("Maximum coverage the selected layer can reach from this brush."));

			Label *paint_help = memnew(Label);
			paint_help->set_text(TTRC("Left-drag to paint. Paint the base layer to blend back to it."));
			paint_help->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			paint_settings->add_child(paint_help);

			texture_dialog = memnew(EditorFileDialog);
			texture_dialog->set_name("TerrainTextureFileDialog");
			texture_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
			texture_dialog->set_file_mode(EditorFileDialog::FILE_MODE_OPEN_FILE);
			List<String> extensions;
			ResourceLoader::get_recognized_extensions_for_type("Texture2D", &extensions);
			for (const String &extension : extensions) {
				texture_dialog->add_filter("*." + extension, extension.to_upper());
			}
			texture_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_paint_texture_selected));
			dock->add_child(texture_dialog);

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
			}
			_remove_brush_ring();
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
	}
	_remove_brush_ring();
	terrain_id = next_id;
	sculpt_button->set_pressed_no_signal(false);
	paint_button->set_pressed_no_signal(false);
	_brush_toggled(false, false);
	EditorDockManager::get_singleton()->set_dock_enabled(dock, next != nullptr);
	if (next) {
		water_level->set_value_no_signal(next->get_water_level());
		next->connect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		next->connect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		next->connect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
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

void CrimsonTerrainEditorPlugin::_brush_toggled(bool p_enabled, bool p_paint) {
	_finish_stroke();
	if (p_enabled) {
		(p_paint ? sculpt_button : paint_button)->set_pressed_no_signal(false);
	}
	sculpt_settings->set_visible(!paint_button->is_pressed());
	paint_settings->set_visible(paint_button->is_pressed());
	_hide_brush_ring();
}

void CrimsonTerrainEditorPlugin::_refresh_paint_layers() {
	CrimsonTerrain *terrain = _get_terrain();
	bool has_free_layer = false;
	for (int layer = 0; layer < paint_layer_tiles.size(); ++layer) {
		const PaintLayerTile &tile = paint_layer_tiles[layer];
		const Ref<Texture2D> assigned = terrain ? terrain->get_paint_layer_texture(layer) : Ref<Texture2D>();
		const bool populated = terrain && (layer == 0 || assigned.is_valid());
		tile.button->set_visible(populated);
		tile.thumbnail->set_texture(populated ? terrain->get_paint_layer_preview_texture(layer) : Ref<Texture2D>());
		if (!populated) {
			has_free_layer = has_free_layer || layer > 0;
			continue;
		}
		String caption = assigned.is_valid() ? assigned->get_path().get_file().get_basename() : TTR("Forest Floor");
		if (caption.is_empty()) {
			caption = vformat(TTR("Layer %d"), layer);
		}
		const String title = layer == 0 ? vformat(TTR("Base (%s)"), caption) : caption;
		tile.caption->set_text(layer == 0 && assigned.is_null() ? TTR("Base") : caption);
		tile.button->set_tooltip_text(title);
		tile.button->set_accessibility_name(title);
	}
	add_texture_button->set_disabled(!terrain || !has_free_layer);
	replace_texture_button->set_disabled(!terrain);
	const int visible_layer = terrain && paint_layer_tiles[selected_paint_layer].button->is_visible() ? selected_paint_layer : 0;
	_select_paint_layer(visible_layer);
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
}

void CrimsonTerrainEditorPlugin::_choose_paint_texture(bool p_replace) {
	_finish_stroke();
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	int layer = selected_paint_layer;
	if (!p_replace) {
		layer = 1;
		while (layer < CrimsonTerrain::PAINT_LAYER_COUNT && terrain->get_paint_layer_texture(layer).is_valid()) {
			++layer;
		}
	}
	if (layer < 0 || layer >= CrimsonTerrain::PAINT_LAYER_COUNT) {
		return;
	}
	texture_dialog_terrain_id = terrain_id;
	texture_dialog_layer = layer;
	texture_dialog->set_title(p_replace ? TTR("Replace Terrain Texture") : TTR("Add Terrain Texture"));
	texture_dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_paint_texture_selected(const String &p_path) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain_id != texture_dialog_terrain_id || !terrain->has_terrain()) {
		return;
	}
	const Ref<Texture2D> texture = ResourceLoader::load(p_path, "Texture2D");
	if (texture.is_null()) {
		EditorNode::get_singleton()->show_warning(TTR("Select an imported 2D texture from the project."));
		return;
	}
	const int layer = texture_dialog_layer;
	const Ref<Texture2D> previous = terrain->get_paint_layer_texture(layer);
	if (texture == previous) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(previous.is_valid() || layer == 0 ? TTR("Replace Terrain Texture") : TTR("Add Terrain Texture"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_layer_texture"), layer, texture);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_layer_texture"), layer, previous);
	undo_redo->commit_action();
	_select_paint_layer(layer);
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

	const bool painting = paint_button->is_pressed();
	const real_t brush_radius = (painting ? paint_radius : radius)->get_value();
	const real_t inner_radius = painting ? brush_radius * (1.0 - paint_falloff->get_value() * 0.01) : 0.0;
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

void CrimsonTerrainEditorPlugin::_hide_brush_ring() {
	if (MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id)) {
		ring->hide();
	}
}

void CrimsonTerrainEditorPlugin::_remove_brush_ring() {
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
	const real_t amount = strength->get_value();
	if (brush_mode == BrushMode::FLATTEN) {
		p_terrain->flatten_height_brush(p_at, brush_radius, amount, flatten_height);
	} else {
		p_terrain->apply_height_brush(p_at, brush_radius, brush_mode == BrushMode::LOWER ? -amount : amount);
	}
}

void CrimsonTerrainEditorPlugin::_finish_stroke() {
	if (!stroke_active) {
		return;
	}
	stroke_active = false;
	has_last_stamp = false;
	if (CrimsonTerrain *terrain = _get_terrain()) {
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
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	CrimsonTerrain *terrain = _get_terrain();
	const bool painting = paint_button->is_pressed();
	if (!terrain || !terrain->has_terrain() || (!sculpt_button->is_pressed() && !painting)) {
		return AFTER_GUI_INPUT_PASS;
	}

	const Ref<InputEventMouse> mouse = p_event;
	if (mouse.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> button = p_event;
	const MouseButton button_index = button.is_valid() ? button->get_button_index() : MouseButton::NONE;
	const bool is_left_button = button_index == MouseButton::LEFT;
	if (is_left_button && !button->is_pressed() && stroke_active) {
		_finish_stroke();
		return AFTER_GUI_INPUT_STOP;
	}

	const Ref<InputEventMouseMotion> motion = p_event;
	if (motion.is_valid() && stroke_active && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT)) {
		_finish_stroke();
	}
	const bool shift = mouse->is_shift_pressed();
	const bool control = mouse->is_command_or_control_pressed();
	const bool wheel_up = button_index == MouseButton::WHEEL_UP;
	const bool wheel_down = button_index == MouseButton::WHEEL_DOWN;
	const bool adjust_brush = (wheel_up || wheel_down) && (shift || control) && !mouse->is_alt_pressed();
	const bool start_stroke = is_left_button && button->is_pressed() && (!control || (!painting && shift));
	SpinBox *active_radius = painting ? paint_radius : radius;
	SpinBox *active_strength = painting ? paint_strength : strength;
	if (adjust_brush) {
		if (!button->is_pressed()) {
			return AFTER_GUI_INPUT_STOP;
		}
		const double steps = MAX(1.0, Math::round(double(button->get_factor()))) * (wheel_up ? 1.0 : -1.0);
		if (control) {
			active_strength->set_value(active_strength->get_value() + steps * active_strength->get_custom_arrow_step());
		} else {
			const double increment = MAX(1.0, Math::round(active_radius->get_value() * 0.1));
			active_radius->set_value(active_radius->get_value() + steps * increment);
		}
	} else if (mouse->is_alt_pressed() || (!start_stroke && motion.is_null())) {
		has_last_stamp = false;
		_hide_brush_ring();
		return AFTER_GUI_INPUT_PASS;
	}

	const real_t brush_radius = active_radius->get_value();
	const real_t brush_strength = active_strength->get_value();
	if (brush_radius <= 0.0 || brush_strength <= 0.0 || !Math::is_finite(brush_radius) || !Math::is_finite(brush_strength) ||
			(painting && paint_opacity->get_value() <= 0.0)) {
		_finish_stroke();
		_hide_brush_ring();
		return adjust_brush || start_stroke ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	const Vector2 pixel = mouse->get_position();
	const Vector3 origin = p_camera->project_ray_origin(pixel);
	const Vector3 direction = p_camera->project_ray_normal(pixel);
	Vector3 hit;
	if (!terrain->raycast_editor(origin, direction, hit)) {
		has_last_stamp = false;
		_hide_brush_ring();
		return adjust_brush || stroke_active ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	if (start_stroke && terrain->ensure_editor_brush_detail(hit, brush_radius)) {
		Vector3 detailed_hit;
		if (terrain->raycast_editor(origin, direction, detailed_hit) && hit.distance_squared_to(detailed_hit) <= brush_radius * brush_radius) {
			hit = detailed_hit;
		}
	}
	_show_brush_ring(terrain, hit);
	if (adjust_brush) {
		return AFTER_GUI_INPUT_STOP;
	}
	if (start_stroke) {
		_finish_stroke();
		stroke_active = true;
		if (painting) {
			brush_mode = BrushMode::PAINT;
			paint_before_stroke = terrain->get_paint_weights();
		} else {
			brush_mode = shift ? (control ? BrushMode::FLATTEN : BrushMode::LOWER) : BrushMode::RAISE;
			heights_before_stroke = terrain->get_heights();
			flatten_height = hit.y;
		}
	}
	if (!stroke_active) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!has_last_stamp) {
		_apply_brush_stamp(terrain, hit);
		last_stamp = hit;
		has_last_stamp = true;
		return AFTER_GUI_INPUT_STOP;
	}

	const Vector2 travel(hit.x - last_stamp.x, hit.z - last_stamp.z);
	const real_t sample_spacing = real_t(terrain->get_cell_size()) / CrimsonTerrain::SEGMENTS_PER_CELL;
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
