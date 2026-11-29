#include "crimson_terrain_cave_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/undo_redo.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/editor_data.h"
#include "scene/3d/camera_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/flow_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/spin_box.h"
#include "scene/main/viewport.h"

namespace {
Node *first_selection(EditorInterface *p_editor) {
	if (!p_editor) {
		return nullptr;
	}
	const List<Node *> nodes = p_editor->get_selection()->get_full_selected_node_list();
	return nodes.is_empty() ? nullptr : nodes.front()->get();
}

Node3D *cave_from(Node *p_node) {
	for (Node *node = p_node; node; node = node->get_parent()) {
		if (node->is_class(SNAME("CaveWorkshop")) || node->is_class(SNAME("Cave"))) {
			return Object::cast_to<Node3D>(node);
		}
	}
	return nullptr;
}

void select_cave(Node3D *p_cave) {
	EditorInterface *editor = EditorInterface::get_singleton();
	EditorSelection *selection = editor->get_selection();
	selection->clear();
	selection->add_node(p_cave);
	editor->edit_node(p_cave);
}

SpinBox *make_dimension_field(VBoxContainer *p_parent, const String &p_label, double p_minimum, double p_maximum) {
	HBoxContainer *row = memnew(HBoxContainer);
	p_parent->add_child(row);
	Label *label = memnew(Label(p_label));
	label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(label);
	SpinBox *input = memnew(SpinBox);
	input->set_min(p_minimum);
	input->set_max(p_maximum);
	input->set_step(0.05);
	input->set_suffix("m");
	input->set_accessibility_name(p_label);
	row->add_child(input);
	return input;
}
} // namespace

void CrimsonTerrainCaveEditor::build(VBoxContainer *p_parent) {
	HFlowContainer *actions = memnew(HFlowContainer);
	p_parent->add_child(actions);
	new_workshop = memnew(Button(TTRC("New Cave Workshop")));
	new_workshop->set_name(SNAME("TerrainCaveNewWorkshop"));
	new_workshop->set_tooltip_text(TTRC("Draw cave passages in the viewport and shape the rock with adders and cutters."));
	new_workshop->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainCaveEditor::_create_cave).bind(true));
	actions->add_child(new_workshop);
	new_graph = memnew(Button(TTRC("New Cave Graph")));
	new_graph->set_name(SNAME("TerrainCaveNewGraph"));
	new_graph->set_tooltip_text(TTRC("Create a cave with connected waypoints, stairs, chambers, and scene modules."));
	new_graph->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainCaveEditor::_create_cave).bind(false));
	actions->add_child(new_graph);

	cave_picker = memnew(OptionButton);
	cave_picker->set_name(SNAME("TerrainCaveExisting"));
	cave_picker->set_accessibility_name(TTRC("Cave in the current scene"));
	cave_picker->set_fit_to_longest_item(false);
	cave_picker->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	cave_picker->get_popup()->set_max_size(Size2i(440, 340));
	cave_picker->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainCaveEditor::_open_cave));
	p_parent->add_child(cave_picker);

	status = memnew(Label);
	status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	p_parent->add_child(status);

	selection_fields = memnew(VBoxContainer);
	selection_fields->hide();
	p_parent->add_child(selection_fields);
	point_width = make_dimension_field(selection_fields, TTRC("Passage Width"), 0.6, 32.0);
	point_height = make_dimension_field(selection_fields, TTRC("Passage Height"), 0.65, 24.0);
	point_width->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainCaveEditor::_change_point_dimension).bind(SNAME("width")));
	point_height->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainCaveEditor::_change_point_dimension).bind(SNAME("height")));

	VBoxContainer *tool_host = memnew(VBoxContainer);
	tool_host->set_name(SNAME("TerrainCaveToolHost"));
	tool_host->add_to_group(SNAME("crimson_terrain_cave_workshop_toolbar"));
	p_parent->add_child(tool_host);
	selection_changed();
}

CrimsonTerrain *CrimsonTerrainCaveEditor::_get_terrain() const {
	return Object::cast_to<CrimsonTerrain>(ObjectDB::get_instance(terrain_id));
}

Node3D *CrimsonTerrainCaveEditor::_selected_cave() const {
	EditorInterface *editor = EditorInterface::get_singleton();
	return cave_from(first_selection(editor));
}

void CrimsonTerrainCaveEditor::set_terrain(CrimsonTerrain *p_terrain) {
	const ObjectID next = p_terrain ? p_terrain->get_instance_id() : ObjectID();
	if (terrain_id == next) {
		return;
	}
	terrain_id = next;
	selection_changed();
}

void CrimsonTerrainCaveEditor::set_active(bool p_active) {
	if (active == p_active) {
		return;
	}
	active = p_active;
	selection_changed();
}

void CrimsonTerrainCaveEditor::_collect_caves(Node *p_node) {
	if (p_node->is_class(SNAME("Cave")) || p_node->is_class(SNAME("CaveWorkshop"))) {
		cave_picker->add_item(p_node->get_name());
		cave_picker->set_item_metadata(cave_picker->get_item_count() - 1, uint64_t(p_node->get_instance_id()));
	}
	for (int index = 0; index < p_node->get_child_count(); index++) {
		_collect_caves(p_node->get_child(index));
	}
}

void CrimsonTerrainCaveEditor::selection_changed() {
	if (!cave_picker) {
		return;
	}
	EditorInterface *editor = EditorInterface::get_singleton();
	Node *scene = editor ? editor->get_edited_scene_root() : nullptr;
	const bool available = ClassDB::class_exists(SNAME("CaveWorkshop")) && ClassDB::class_exists(SNAME("Cave"));
	new_workshop->set_disabled(scene == nullptr || !available);
	new_graph->set_disabled(scene == nullptr || !available);
	cave_picker->clear();
	cave_picker->add_item(TTRC("Select a cave in this scene"));
	cave_picker->set_item_disabled(0, true);
	if (scene && active && available) {
		_collect_caves(scene);
	}
	cave_picker->set_disabled(cave_picker->get_item_count() == 1);
	cave_picker->select(0);

	Node3D *cave = _selected_cave();
	if (cave) {
		for (int index = 1; index < cave_picker->get_item_count(); index++) {
			if (uint64_t(cave_picker->get_item_metadata(index)) == uint64_t(cave->get_instance_id())) {
				cave_picker->select(index);
				break;
			}
		}
	}

	Node *selected = first_selection(editor);
	const bool editing_point = selected && selected->is_class(SNAME("CaveWorkshopPoint"));
	const ObjectID selected_id = editing_point ? selected->get_instance_id() : ObjectID();
	if (point_id != selected_id) {
		const Callable refresh = callable_mp(this, &CrimsonTerrainCaveEditor::_sync_selected_point);
		if (Object *previous = ObjectDB::get_instance(point_id)) {
			previous->disconnect(SNAME("point_changed"), refresh);
		}
		point_id = selected_id;
		if (editing_point) {
			selected->connect(SNAME("point_changed"), refresh);
		}
	}
	selection_fields->set_visible(editing_point);
	_sync_selected_point();

	if (!available) {
		status->set_text(TTRC("The Cave Tools extension must be loaded to create caves."));
	} else if (!cave) {
		status->set_text(TTRC("Create a cave or select one already in this scene."));
	} else {
		status->set_text(String());
	}
	status->set_visible(!status->get_text().is_empty());
}

void CrimsonTerrainCaveEditor::_open_cave(int p_index) {
	if (p_index > 0 && p_index < cave_picker->get_item_count()) {
		const ObjectID id(uint64_t(cave_picker->get_item_metadata(p_index)));
		Node3D *cave = Object::cast_to<Node3D>(ObjectDB::get_instance(id));
		if (cave && cave->is_inside_tree()) {
			select_cave(cave);
		}
	}
}

void CrimsonTerrainCaveEditor::_create_cave(bool p_workshop) {
	EditorInterface *editor = EditorInterface::get_singleton();
	Node *scene = editor ? editor->get_edited_scene_root() : nullptr;
	if (!scene) {
		return;
	}
	const StringName class_name = p_workshop ? SNAME("CaveWorkshop") : SNAME("Cave");
	Node3D *cave = Object::cast_to<Node3D>(ClassDB::instantiate(class_name));
	if (!cave) {
		return;
	}
	cave->set_name(class_name);
	CrimsonTerrain *terrain = _get_terrain();
	Node *parent = terrain && terrain != scene ? terrain->get_parent() : scene;
	if (!p_workshop) {
		const Ref<Resource> graph(Object::cast_to<Resource>(ClassDB::instantiate(SNAME("CaveGraph"))));
		if (graph.is_valid()) {
			cave->set(SNAME("graph"), graph);
		}
	}
	if (terrain) {
		SubViewport *viewport = editor->get_editor_viewport_3d(0);
		Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
		if (camera) {
			const Vector2 centre = viewport->get_visible_rect().get_center();
			Vector3 hit;
			if (terrain->raycast_editor(camera->project_ray_origin(centre), camera->project_ray_normal(centre), hit)) {
				Node3D *parent_3d = Object::cast_to<Node3D>(parent);
				cave->set_position(parent_3d ? parent_3d->to_local(hit) : hit);
			}
		}
	}

	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(p_workshop ? TTR("Create Cave Workshop") : TTR("Create Cave Graph"), UndoRedo::MERGE_DISABLE, parent);
	undo->add_do_method(parent, SNAME("add_child"), cave, true);
	undo->add_do_method(cave, SNAME("set_owner"), scene);
	undo->add_do_reference(cave);
	undo->add_undo_method(parent, SNAME("remove_child"), cave);
	undo->commit_action();
	select_cave(cave);
}

void CrimsonTerrainCaveEditor::_sync_selected_point() {
	const Object *point = ObjectDB::get_instance(point_id);
	if (point) {
		point_width->set_value_no_signal(point->get(SNAME("width")));
		point_height->set_value_no_signal(point->get(SNAME("height")));
	}
}

void CrimsonTerrainCaveEditor::_change_point_dimension(double p_value, const StringName &p_property) {
	Node *point = first_selection(EditorInterface::get_singleton());
	if (!point || !point->is_class(SNAME("CaveWorkshopPoint"))) {
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Change Cave Passage Size"), UndoRedo::MERGE_ENDS, point);
	undo->add_do_property(point, p_property, p_value);
	undo->add_undo_property(point, p_property, point->get(p_property));
	undo->commit_action();
}

#endif // TOOLS_ENABLED
