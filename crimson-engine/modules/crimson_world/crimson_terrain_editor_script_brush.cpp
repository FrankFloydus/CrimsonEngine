#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "crimson_terrain_script_brush.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"

void CrimsonTerrainEditorPlugin::_add_landscape_script_brush() {
	CrimsonTerrain *terrain = _get_terrain();
	Node *root = get_editor_interface()->get_edited_scene_root();
	if (!terrain || !terrain->has_terrain() || !root || (terrain != root && !root->is_ancestor_of(terrain))) {
		return;
	}

	CrimsonTerrainScriptBrush *brush = memnew(CrimsonTerrainScriptBrush);
	brush->set_name("LandscapeScriptBrush");
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Add Landscape Script Brush"), UndoRedo::MERGE_DISABLE, terrain);
	undo->add_do_method(terrain, SNAME("add_child"), brush, true);
	undo->add_do_method(brush, SNAME("set_owner"), root);
	undo->add_undo_method(terrain, SNAME("remove_child"), brush);
	undo->add_do_reference(brush);
	undo->commit_action();
	get_editor_interface()->edit_node(brush);
}

#endif
