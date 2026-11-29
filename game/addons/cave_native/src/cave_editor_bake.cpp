#include "cave_editor.h"

#include "cave_editor_ui.h"
#include "cave_node.h"

#include <godot_cpp/classes/editor_file_dialog.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace godot {

void CaveEditor::_open_bake_picker() {
	Cave *cave = _cave();
	if (!cave) {
		return;
	}
	if (!bake_picker) {
		bake_picker = memnew(EditorFileDialog);
		bake_picker->set_name("CaveBakeDialog");
		bake_picker->set_title("Bake Cave to Scene");
		bake_picker->set_access(EditorFileDialog::ACCESS_RESOURCES);
		bake_picker->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
		bake_picker->add_filter("*.scn", "Binary Godot scene");
		bake_picker->add_filter("*.tscn", "Text Godot scene");
		bake_picker->connect("file_selected", callable_mp(this, &CaveEditor::_save_bake_file));
		add_child(bake_picker);
	}
	bake_source = cave->get_instance_id();
	const Node *edited = EditorInterface::get_singleton()->get_edited_scene_root();
	const String path = edited ? edited->get_scene_file_path() : String();
	bake_picker->set_current_dir(path.is_empty() ? String("res://") : path.get_base_dir());
	bake_picker->set_current_file(String(cave->get_name()).to_snake_case() + String("_baked.scn"));
	bake_picker->popup_centered_ratio(0.7);
}

void CaveEditor::_save_bake_file(const String &path) {
	auto *cave = Object::cast_to<Cave>(ObjectDB::get_instance(bake_source));
	bake_source = 0;
	if (!cave || !_in_edited_scene(cave)) {
		return;
	}
	const Dictionary result = cave->bake_to_scene(path);
	if (result.has("error")) {
		toolbar->set_status(result["error"]);
		return;
	}
	toolbar->set_status(String("Baked ") + String(result["path"]).get_file());
	EditorInterface::get_singleton()->get_resource_filesystem()->scan();
}

} // namespace godot
