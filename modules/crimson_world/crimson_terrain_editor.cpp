#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "editor/docks/editor_dock.h"
#include "editor/docks/editor_dock_manager.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/plugins/editor_plugin_list.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/spin_box.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"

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

			VBoxContainer *content = memnew(VBoxContainer);
			dock->add_child(content);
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

			sculpt_controls = memnew(VBoxContainer);
			content->add_child(sculpt_controls);
			sculpt_button = memnew(Button);
			sculpt_button->set_name("SculptTerrain");
			sculpt_button->set_text(TTRC("Sculpt"));
			sculpt_button->set_toggle_mode(true);
			sculpt_button->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_toggled));
			sculpt_controls->add_child(sculpt_button);

			GridContainer *brush_settings = memnew(GridContainer);
			brush_settings->set_columns(2);
			sculpt_controls->add_child(brush_settings);
			radius = add_terrain_control(brush_settings, TTRC("Radius"), SNAME("TerrainBrushRadius"), 4, 128, 1, 28);
			radius->set_suffix("m");
			strength = add_terrain_control(brush_settings, TTRC("Strength"), SNAME("TerrainBrushStrength"), 0.25, 10, 0.25, 2);
			strength->set_suffix("m");

			Label *help = memnew(Label);
			help->set_text(TTRC("Left-drag to raise. Shift + left-drag to lower. Ctrl + Shift + left-drag to flatten to the starting height.\nShift + wheel changes radius. Ctrl + wheel changes strength."));
			help->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			sculpt_controls->add_child(help);

			save_button = memnew(Button);
			save_button->set_name("SaveTerrain");
			save_button->set_text(TTRC("Save Terrain"));
			save_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_save_terrain));
			sculpt_controls->add_child(save_button);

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
			}
			_remove_brush_ring();
			remove_dock(dock);
			memdelete(dock);
			dock = nullptr;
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
	}
	_remove_brush_ring();
	terrain_id = next_id;
	sculpt_button->set_pressed_no_signal(false);
	EditorDockManager::get_singleton()->set_dock_enabled(dock, next != nullptr);
	if (next) {
		water_level->set_value_no_signal(next->get_water_level());
		next->connect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		next->connect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
		dock->make_visible();
	}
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
	sculpt_controls->set_visible(has_terrain);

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
	String terrain_status = dirty ? vformat(TTR("%d x %d cells  |  Unsaved terrain"), count.x, count.y) : vformat(TTR("%d x %d cells  |  Saved in %s"), count.x, count.y, terrain->get_storage_path());
	if (terrain->get_show_terrain_overview()) {
		terrain_status += "\n" + TTR("Load cells in World Cells to sculpt them.");
	}
	status->set_text(terrain_status);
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

void CrimsonTerrainEditorPlugin::_sculpt_toggled(bool p_enabled) {
	if (!p_enabled) {
		_finish_stroke();
		_hide_brush_ring();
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

	const real_t brush_radius = radius->get_value();
	if (brush_radius != ring_radius) {
		Ref<ImmediateMesh> mesh = ring->get_mesh();
		mesh->clear_surfaces();
		mesh->surface_begin(Mesh::PRIMITIVE_LINE_STRIP);
		for (int i = 0; i <= BRUSH_RING_SEGMENTS; i++) {
			const real_t angle = real_t(Math::TAU) * i / BRUSH_RING_SEGMENTS;
			mesh->surface_add_vertex(Vector3(Math::cos(angle) * brush_radius, 0.0, Math::sin(angle) * brush_radius));
		}
		mesh->surface_end();
		ring_radius = brush_radius;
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
	const real_t brush_radius = radius->get_value();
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
		const PackedFloat32Array after = terrain->get_heights();
		if (heights_before_stroke != after) {
			EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
			undo_redo->create_action(TTR("Sculpt Terrain"), UndoRedo::MERGE_DISABLE, terrain);
			undo_redo->add_do_method(terrain, SNAME("set_heights"), after);
			undo_redo->add_undo_method(terrain, SNAME("set_heights"), heights_before_stroke);
			undo_redo->commit_action(false);
		}
	}
	heights_before_stroke.clear();
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain() || !sculpt_button->is_pressed()) {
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
	const bool start_stroke = is_left_button && button->is_pressed() && (!control || shift);
	if (adjust_brush) {
		if (!button->is_pressed()) {
			return AFTER_GUI_INPUT_STOP;
		}
		const double steps = MAX(1.0, Math::round(double(button->get_factor()))) * (wheel_up ? 1.0 : -1.0);
		if (control) {
			strength->set_value(strength->get_value() + steps * strength->get_step());
		} else {
			const double increment = MAX(radius->get_step(), Math::round(radius->get_value() * 0.1));
			radius->set_value(radius->get_value() + steps * increment);
		}
	} else if (mouse->is_alt_pressed() || (!start_stroke && motion.is_null())) {
		has_last_stamp = false;
		_hide_brush_ring();
		return AFTER_GUI_INPUT_PASS;
	}

	const Vector2 pixel = mouse->get_position();
	Vector3 hit;
	if (!terrain->raycast_editor(p_camera->project_ray_origin(pixel), p_camera->project_ray_normal(pixel), hit)) {
		has_last_stamp = false;
		_hide_brush_ring();
		return adjust_brush || stroke_active ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	_show_brush_ring(terrain, hit);
	if (adjust_brush) {
		return AFTER_GUI_INPUT_STOP;
	}
	if (start_stroke) {
		_finish_stroke();
		stroke_active = true;
		heights_before_stroke = terrain->get_heights();
		brush_mode = shift ? (control ? BrushMode::FLATTEN : BrushMode::LOWER) : BrushMode::RAISE;
		flatten_height = hit.y;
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
	const real_t spacing = radius->get_value() * 0.25;
	const real_t distance = travel.length();
	if (distance >= spacing) {
		const int stamps = MIN(int(distance / spacing), MAX_STROKE_STAMPS);
		for (int i = 1; i <= stamps; i++) {
			const real_t t = real_t(i) / stamps;
			_apply_brush_stamp(terrain, last_stamp.lerp(hit, t));
		}
		last_stamp = hit;
	}
	return AFTER_GUI_INPUT_STOP;
}

#endif // TOOLS_ENABLED
