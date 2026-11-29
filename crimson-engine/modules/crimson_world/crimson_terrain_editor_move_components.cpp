#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/object/callable_mp.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"

namespace {

Node3D *get_visible_level(Node *p_candidate) {
	Node3D *level = Object::cast_to<Node3D>(p_candidate);
	return level && level->is_inside_tree() && !level->is_queued_for_deletion() && level->is_visible_in_tree() ? level : nullptr;
}

bool is_available_level(Node *p_candidate, const Node *p_scene, const CrimsonTerrain &p_terrain) {
	const Node3D *level = get_visible_level(p_candidate);
	if (!level || level == &p_terrain || level->get_owner() != p_scene || level->is_ancestor_of(&p_terrain) ||
			p_terrain.is_ancestor_of(level) || Object::cast_to<StreamingWorld>(level) ||
			Math::is_zero_approx(level->get_global_basis().determinant())) {
		return false;
	}
	const String extension = level->get_scene_file_path().get_extension().to_lower();
	return extension == "tscn" || extension == "scn";
}

// Only scene instances owned by this scene can act as independently loaded levels.
void collect_level_instances(Node *p_root, Node *p_parent, const CrimsonTerrain &p_terrain, Vector<Node *> &r_levels) {
	for (int i = 0; i < p_parent->get_child_count(); ++i) {
		Node *child = p_parent->get_child(i);
		if (child->get_owner() != p_root || child == &p_terrain || Object::cast_to<StreamingWorld>(child)) {
			continue;
		}
		if (is_available_level(child, p_root, p_terrain)) {
			r_levels.push_back(child);
		}
		collect_level_instances(p_root, child, p_terrain, r_levels);
	}
}

} // namespace

void CrimsonTerrainEditorPlugin::_build_component_move_tools(VBoxContainer *p_parent) {
	component_move_controls = memnew(VBoxContainer);
	p_parent->add_child(component_move_controls);
	component_move_controls->hide();

	Label *label = memnew(Label);
	label->set_text(TTR("Active Level"));
	component_move_controls->add_child(label);
	component_level_picker = memnew(OptionButton);
	component_level_picker->set_name("TerrainComponentDestination");
	component_level_picker->set_tooltip_text(TTR("Choose a loaded, visible scene instance as the active level. Main Scene loads its components with this landscape."));
	component_level_picker->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_component_move_tools).unbind(1));
	component_level_picker->get_popup()->connect(SNAME("about_to_popup"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_component_move_tools));
	component_move_controls->add_child(component_level_picker);

	component_move_selected = memnew(Button);
	component_move_selected->set_name("TerrainMoveSelectedComponents");
	component_move_selected->set_text(TTR("Move Selected Components"));
	component_move_selected->set_tooltip_text(TTR("Move the current selection. With no selection, click terrain in the viewport to move the brush footprint."));
	component_move_selected->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_move_selected_components));
	component_move_controls->add_child(component_move_selected);
}

void CrimsonTerrainEditorPlugin::_refresh_component_move_tools() {
	if (!component_move_controls) {
		return;
	}
	CrimsonTerrain *terrain = _get_terrain();
	Node *root = get_editor_interface()->get_edited_scene_root();
	const bool available = terrain && root && terrain->has_terrain() && !Object::cast_to<StreamingWorld>(terrain->get_parent());
	const int move_tool = int(ComponentTool::MOVE_TO_LEVEL);
	component_tool_picker->set_item_disabled(move_tool, !available);
	if (!available && component_tool == ComponentTool::MOVE_TO_LEVEL) {
		component_tool = ComponentTool::SELECT;
		component_tool_picker->select(int(component_tool));
	}
	const bool moving = component_tool == ComponentTool::MOVE_TO_LEVEL;
	const bool show = available && (moving || component_tool == ComponentTool::ADD);
	component_move_controls->set_visible(show);
	if (!show) {
		return;
	}

	Vector<Node *> levels;
	collect_level_instances(root, root, *terrain, levels);
	const StringName scene_key = SNAME("component_level_scene");
	const uint64_t scene_id = uint64_t(root->get_instance_id());
	const bool new_scene = uint64_t(component_level_picker->get_meta(scene_key, 0)) != scene_id;
	const int previous_index = component_level_picker->get_selected();
	const NodePath previous = previous_index >= 0 ? NodePath(component_level_picker->get_item_metadata(previous_index)) : NodePath();
	component_level_picker->set_meta(scene_key, scene_id);
	component_level_picker->clear();
	component_level_picker->add_item(TTR("Main Scene"));
	component_level_picker->set_item_metadata(0, NodePath());
	int selection = new_scene || (previous_index >= 0 && previous.is_empty()) ? 0 : -1;
	for (Node *level : levels) {
		const NodePath path = terrain->get_path_to(level);
		const int index = component_level_picker->get_item_count();
		component_level_picker->add_item(String(root->get_path_to(level)));
		component_level_picker->set_item_metadata(index, path);
		component_level_picker->set_item_tooltip(index, level->get_scene_file_path());
		if (!new_scene && path == previous) {
			selection = index;
		}
	}
	component_level_picker->select(selection);
	if (selection < 0) {
		component_level_picker->set_text(TTR("Choose Active Level"));
	}
	component_move_selected->set_visible(moving);
	component_move_selected->set_disabled(selection < 0 || terrain->get_selected_terrain_components().is_empty());
	update_overlays();
}

bool CrimsonTerrainEditorPlugin::_get_active_component_level(const CrimsonTerrain *p_terrain, NodePath &r_active_level) const {
	const int index = component_level_picker->get_selected();
	if (index < 0) {
		return false;
	}
	r_active_level = component_level_picker->get_item_metadata(index);
	if (r_active_level.is_empty()) {
		return true;
	}
	return is_available_level(p_terrain->get_node_or_null(r_active_level), EditorInterface::get_singleton()->get_edited_scene_root(), *p_terrain);
}

TypedArray<Vector2i> CrimsonTerrainEditorPlugin::_get_component_move_brush(const CrimsonTerrain *p_terrain, const Rect2i &p_area) const {
	TypedArray<Vector2i> cells;
	NodePath destination;
	if (!p_area.has_area() || !_get_active_component_level(p_terrain, destination)) {
		return cells;
	}

	const Dictionary owners = p_terrain->get_landscape_component_levels();
	const Vector2i end = p_area.get_end();
	for (int z = p_area.position.y; z < end.y; ++z) {
		for (int x = p_area.position.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			const NodePath source = owners.get(cell, NodePath());
			if (source != destination && p_terrain->has_terrain_component(cell) &&
					(source.is_empty() || get_visible_level(p_terrain->get_node_or_null(source)))) {
				cells.push_back(cell);
			}
		}
	}
	return cells;
}

void CrimsonTerrainEditorPlugin::_move_selected_components() {
	if (CrimsonTerrain *terrain = _get_terrain()) {
		_move_components_to_level(terrain, Rect2i());
	}
}

void CrimsonTerrainEditorPlugin::_move_components_to_level(CrimsonTerrain *p_terrain, const Rect2i &p_area) {
	if (component_tool != ComponentTool::MOVE_TO_LEVEL || Object::cast_to<StreamingWorld>(p_terrain->get_parent())) {
		return;
	}
	NodePath path;
	if (!_get_active_component_level(p_terrain, path)) {
		_refresh_component_move_tools();
		return;
	}
	const TypedArray<Vector2i> selection = p_terrain->get_selected_terrain_components();
	const TypedArray<Vector2i> affected = selection.is_empty() ? _get_component_move_brush(p_terrain, p_area) : selection;
	if (affected.is_empty()) {
		return;
	}
	const Dictionary before = p_terrain->get_landscape_component_levels();
	Dictionary after = before.duplicate();
	TypedArray<Vector2i> moved;
	for (const Vector2i cell : affected) {
		const NodePath owner = before.get(cell, NodePath());
		if (path != owner) {
			moved.push_back(cell);
		}
		if (path.is_empty()) {
			after.erase(cell);
		} else {
			after[cell] = path;
		}
	}
	const bool changed_level = before != after;
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(changed_level ? TTR("Move Terrain Components") : TTR("Clear Terrain Component Selection"),
			UndoRedo::MERGE_DISABLE, p_terrain, false, changed_level);
	undo->add_do_method(p_terrain, SNAME("set_selected_terrain_components"), TypedArray<Vector2i>());
	undo->add_undo_method(p_terrain, SNAME("set_selected_terrain_components"), selection);
	if (changed_level) {
		undo->add_do_method(p_terrain, SNAME("set_landscape_component_levels"), after);
		undo->add_undo_method(p_terrain, SNAME("set_landscape_component_levels"), before);
		const Dictionary previous_heightmaps = p_terrain->get_landscape_heightmap_layout();
		const Dictionary next_heightmaps = p_terrain->build_moved_landscape_heightmap_layout(moved);
		if (previous_heightmaps != next_heightmaps) {
			undo->add_do_method(p_terrain, SNAME("_set_landscape_heightmap_layout"), next_heightmaps);
			undo->add_undo_method(p_terrain, SNAME("_set_landscape_heightmap_layout"), previous_heightmaps);
		}
	}
	UndoRedo *history = undo->get_history_for_object(p_terrain).undo_redo;
	history->add_do_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_component_move_tools));
	history->add_undo_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_component_move_tools));
	undo->commit_action();
}

#endif // TOOLS_ENABLED
