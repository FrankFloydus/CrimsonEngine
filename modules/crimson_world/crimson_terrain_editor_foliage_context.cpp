#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_foliage_asset_picker.h"
#include "crimson_terrain.h"

#include "core/input/input_event.h"
#include "core/io/file_access.h"
#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "editor/docks/editor_dock.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "scene/gui/button.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/packed_scene.h"

namespace {

enum FoliageContextAction {
	CONTEXT_SAVE,
	CONTEXT_TOGGLE,
	CONTEXT_REMOVE,
	CONTEXT_REPLACE,
	CONTEXT_SHOW_SOURCE,
	CONTEXT_SELECT_ALL,
	CONTEXT_DESELECT_ALL,
	CONTEXT_SELECT_INVALID,
};

Ref<FoliageType> resolve_foliage_type(Terrain *p_terrain, ObjectID p_terrain_id, int p_index, ObjectID p_type_id) {
	if (!p_terrain || p_terrain->get_instance_id() != p_terrain_id || p_index < 0) {
		return Ref<FoliageType>();
	}
	const TypedArray<FoliageType> types = p_terrain->get_foliage_types();
	const Ref<FoliageType> type = p_index < types.size() ? Ref<FoliageType>(types[p_index]) : Ref<FoliageType>();
	return type.is_valid() && type->get_instance_id() == p_type_id ? type : Ref<FoliageType>();
}

String reveal_path(const Ref<FoliageType> &p_type) {
	const String type_path = p_type->get_path();
	if (!p_type->is_built_in() && type_path.begins_with("res://") && FileAccess::exists(type_path)) {
		return type_path;
	}
	const Ref<Resource> source = p_type->get_source();
	const String source_path = source.is_valid() ? source->get_path().get_slice("::", 0) : String();
	return source_path.begins_with("res://") && FileAccess::exists(source_path) ? source_path : String();
}

template <typename RemapRecords>
void build_type_patches(const Dictionary &p_chunks, int p_type, int p_destination, RemapRecords p_remap, Dictionary &r_before, Dictionary &r_removed, Dictionary &r_replaced) {
	for (const KeyValue<Variant, Variant> &chunk : p_chunks) {
		const Dictionary original = chunk.value;
		const Variant *bucket = original.getptr(p_type);
		if (!bucket) {
			continue;
		}
		Dictionary without_type = original.duplicate();
		without_type.erase(p_type);
		r_before[chunk.key] = original;
		r_removed[chunk.key] = without_type;
		if (p_destination >= 0) {
			PackedVector3Array records = without_type.get(p_destination, PackedVector3Array());
			records.append_array(p_remap(PackedVector3Array(*bucket)));
			Dictionary merged = without_type.duplicate();
			merged[p_destination] = records;
			r_replaced[chunk.key] = merged;
		}
	}
}

} // namespace

void CrimsonTerrainEditorPlugin::_build_foliage_context_menu() {
	foliage_type_menu = memnew(PopupMenu);
	foliage_type_menu->set_name("TerrainFoliageTypeMenu");
	foliage_type_menu->connect(SNAME("id_pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_foliage_type_menu_pressed));
	foliage_dock->add_child(foliage_type_menu);

	remove_foliage_type_dialog = memnew(ConfirmationDialog);
	remove_foliage_type_dialog->set_title(TTRC("Remove Foliage Type"));
	remove_foliage_type_dialog->set_ok_button_text(TTRC("Remove"));
	remove_foliage_type_dialog->connect(SNAME("confirmed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_confirm_remove_foliage_type));
	foliage_dock->add_child(remove_foliage_type_dialog);
}

void CrimsonTerrainEditorPlugin::_foliage_tile_context_input(const Ref<InputEvent> &p_event, int p_index) {
	const Ref<InputEventMouseButton> button = p_event;
	if (button.is_null() || button->get_button_index() != MouseButton::RIGHT || !button->is_pressed()) {
		return;
	}
	Terrain *terrain = _get_terrain();
	const FoliageTile *tile = foliage_tiles.getptr(p_index);
	if (!terrain || !tile) {
		return;
	}
	const ObjectID type_id = tile->type_id;
	const Ref<FoliageType> type = resolve_foliage_type(terrain, terrain->get_instance_id(), p_index, type_id);
	if (type.is_null()) {
		return;
	}
	// The event can also come from the checkbox, whose local origin differs from the tile.
	const Vector2 menu_position = tile->button->get_screen_transform().xform(tile->button->get_local_mouse_position());
	tile->button->accept_event();
	_select_foliage_type(p_index);
	foliage_menu_terrain_id = terrain->get_instance_id();
	foliage_menu_type_id = type_id;
	foliage_menu_type_index = p_index;
	const bool has_instances = terrain->get_foliage_instance_count(p_index) > 0;
	foliage_type_menu->clear();
	foliage_type_menu->add_item(type->is_built_in() ? TTR("Save Foliage Type As...") : TTR("Save Foliage Type"), CONTEXT_SAVE);
	foliage_type_menu->add_item(inactive_foliage_types.has(p_index) ? TTR("Activate for Painting") : TTR("Deactivate for Painting"), CONTEXT_TOGGLE);
	foliage_type_menu->add_item(TTR("Replace With..."), CONTEXT_REPLACE);
	foliage_type_menu->add_item(TTR("Show in FileSystem"), CONTEXT_SHOW_SOURCE);
	foliage_type_menu->set_item_disabled(foliage_type_menu->get_item_index(CONTEXT_SHOW_SOURCE), reveal_path(type).is_empty());
	foliage_type_menu->add_item(TTR("Remove Foliage Type"), CONTEXT_REMOVE);
	foliage_type_menu->add_separator();
	foliage_type_menu->add_item(TTR("Select All Instances"), CONTEXT_SELECT_ALL);
	foliage_type_menu->add_item(TTR("Deselect All Instances"), CONTEXT_DESELECT_ALL);
	foliage_type_menu->add_item(TTR("Select Invalid Instances"), CONTEXT_SELECT_INVALID);
	foliage_type_menu->set_item_disabled(foliage_type_menu->get_item_index(CONTEXT_SELECT_ALL), !has_instances);
	foliage_type_menu->set_item_disabled(foliage_type_menu->get_item_index(CONTEXT_DESELECT_ALL), !has_instances || foliage_selection_count == 0);
	foliage_type_menu->set_item_disabled(foliage_type_menu->get_item_index(CONTEXT_SELECT_INVALID), !has_instances);
	foliage_type_menu->set_position(menu_position);
	foliage_type_menu->reset_size();
	foliage_type_menu->popup();
}

void CrimsonTerrainEditorPlugin::_foliage_type_menu_pressed(int p_id) {
	Terrain *terrain = _get_terrain();
	const int index = foliage_menu_type_index;
	const Ref<FoliageType> type = resolve_foliage_type(terrain, foliage_menu_terrain_id, index, foliage_menu_type_id);
	if (type.is_null()) {
		return;
	}
	switch (p_id) {
		case CONTEXT_SAVE:
			if (type->is_built_in()) {
				EditorNode::get_singleton()->save_resource_as(type);
			} else {
				EditorNode::get_singleton()->save_resource(type);
			}
			break;
		case CONTEXT_TOGGLE:
			_toggle_foliage_type(inactive_foliage_types.has(index), index);
			break;
		case CONTEXT_REMOVE: {
			const int64_t instance_count = terrain->get_foliage_instance_count(index);
			if (instance_count == 0) {
				_edit_foliage_type_slot(terrain, index, Ref<FoliageType>());
				break;
			}
			foliage_remove_terrain_id = foliage_menu_terrain_id;
			foliage_remove_type_id = foliage_menu_type_id;
			foliage_remove_type_index = index;
			remove_foliage_type_dialog->set_text(vformat(TTRN("Remove this type and its %d painted instance?", "Remove this type and its %d painted instances?", instance_count), instance_count));
			remove_foliage_type_dialog->popup_centered();
		} break;
		case CONTEXT_REPLACE: {
			const FoliageTile *tile = foliage_tiles.getptr(index);
			if (tile) {
				foliage_dialog_terrain_id = foliage_menu_terrain_id;
				foliage_replace_type_id = foliage_menu_type_id;
				foliage_replace_type_index = index;
				foliage_asset_picker->open(tile->button);
			}
		} break;
		case CONTEXT_SHOW_SOURCE: {
			const String path = reveal_path(type);
			if (!path.is_empty()) {
				get_editor_interface()->select_file(path);
			}
		} break;
		case CONTEXT_SELECT_ALL:
		case CONTEXT_SELECT_INVALID:
			if (!_is_foliage_selection_mode(BrushMode(foliage_tool->get_selected_id()))) {
				const int select = foliage_tool->get_item_index(int(BrushMode::FOLIAGE_SELECT));
				foliage_tool->select(select);
				_foliage_tool_changed(select);
			}
			_select_foliage_type_instances(index, p_id == CONTEXT_SELECT_INVALID);
			break;
		case CONTEXT_DESELECT_ALL:
			_deselect_foliage_type_instances(index);
			break;
	}
}

void CrimsonTerrainEditorPlugin::_confirm_remove_foliage_type() {
	Terrain *terrain = _get_terrain();
	const Ref<FoliageType> type = resolve_foliage_type(terrain, foliage_remove_terrain_id, foliage_remove_type_index, foliage_remove_type_id);
	if (type.is_valid()) {
		_edit_foliage_type_slot(terrain, foliage_remove_type_index, Ref<FoliageType>());
	}
}

bool CrimsonTerrainEditorPlugin::_replace_foliage_from_paths(const PackedStringArray &p_paths) {
	if (foliage_replace_type_id.is_null()) {
		return false;
	}
	Terrain *terrain = _get_terrain();
	const int index = foliage_replace_type_index;
	const Ref<FoliageType> source = resolve_foliage_type(terrain, foliage_dialog_terrain_id, index, foliage_replace_type_id);
	foliage_replace_type_id = ObjectID();
	if (source.is_null() || p_paths.is_empty()) {
		return true;
	}
	if (p_paths.size() != 1) {
		EditorNode::get_singleton()->show_warning(TTR("Choose one foliage replacement asset."));
		return true;
	}
	const Ref<Resource> resource = ResourceLoader::load(p_paths[0]);
	Ref<FoliageType> replacement = resource;
	if (replacement.is_null() && resource.is_valid() && (Object::cast_to<Mesh>(resource.ptr()) || Object::cast_to<PackedScene>(resource.ptr()))) {
		// A raw source supplies geometry. Retain the old type's placement and collision settings.
		if (resource == source->get_source()) {
			return true;
		}
		replacement = source->duplicate();
		replacement->set_source(resource);
		replacement->set_name(p_paths[0].get_file().get_basename().capitalize());
	}
	if (replacement.is_null() || replacement->get_visual_parts().is_empty()) {
		EditorNode::get_singleton()->show_warning(TTR("That asset has no supported foliage meshes."));
		return true;
	}
	if (replacement == source) {
		return true;
	}
	const TypedArray<FoliageType> types = terrain->get_foliage_types();
	const int destination = types.find(replacement);
	_edit_foliage_type_slot(terrain, index, replacement, destination);
	return true;
}

void CrimsonTerrainEditorPlugin::_edit_foliage_type_slot(Terrain *p_terrain, int p_index, const Ref<FoliageType> &p_replacement, int p_merge_index) {
	_finish_stroke();
	const TypedArray<FoliageType> before = p_terrain->get_foliage_types();
	TypedArray<FoliageType> after = before.duplicate();
	after[p_index] = p_merge_index >= 0 || p_replacement.is_null() ? Variant() : Variant(p_replacement);

	Dictionary placed;
	Dictionary removed;
	Dictionary replaced;
	Dictionary preserved_transforms;
	Dictionary undo_transforms;
	bool transforms_valid = true;
	const Ref<FoliageType> previous = before[p_index];
	const int destination = p_replacement.is_valid() ? (p_merge_index >= 0 ? p_merge_index : p_index) : -1;
	auto preserve_transforms = [&](const Node3D *p_receiver, PackedVector3Array p_records) {
		const Transform3D inverse = (p_receiver ? p_receiver : p_terrain)->get_global_transform().affine_inverse();
		constexpr int stride = CrimsonFoliageRenderer::PLACEMENT_STRIDE;
		Vector3 *records = p_records.ptrw();
		for (int64_t i = 0; i + stride <= p_records.size(); i += stride) {
			const int previous_id = CrimsonFoliageRenderer::get_placement_transform_id(records[i + 2]);
			const real_t seed = records[i + 2].x;
			if ((previous_id && p_terrain->get_foliage_instance_transforms().has(previous_id)) || !records[i].is_finite() || !Math::is_finite(seed) || seed < 0 || seed > 0xffffff) {
				continue;
			}
			Transform3D transform = inverse * _get_foliage_world_transform(*p_terrain, p_receiver, *previous.ptr(), records + i);
			transform.origin -= records[i];
			if (!transform.is_finite() || Math::is_zero_approx(transform.basis.determinant())) {
				continue;
			}
			const int id = p_terrain->allocate_foliage_transform_id();
			if (!id) {
				transforms_valid = false;
				break;
			}
			records[i + 2].y = id;
			preserved_transforms[id] = transform;
			undo_transforms[id] = Variant();
		}
		return p_records;
	};
	if (p_terrain->get_foliage_instance_count(p_index) > 0) {
		build_type_patches(p_terrain->get_foliage_chunks(), p_index, destination, [&](const PackedVector3Array &p_records) {
			return preserve_transforms(nullptr, p_records);
		}, placed, removed, replaced);
		for (const KeyValue<Variant, Variant> &receiver : p_terrain->get_foliage_mesh_receivers()) {
			const MeshInstance3D *node = Object::cast_to<MeshInstance3D>(p_terrain->get_node_or_null(receiver.key));
			Dictionary mesh_placed;
			Dictionary mesh_removed;
			Dictionary mesh_replaced;
			build_type_patches(receiver.value, p_index, destination, [&](const PackedVector3Array &p_records) {
				return node ? preserve_transforms(node, p_records) : p_records;
			}, mesh_placed, mesh_removed, mesh_replaced);
			if (!mesh_placed.is_empty()) {
				placed[receiver.key] = mesh_placed;
				removed[receiver.key] = mesh_removed;
				replaced[receiver.key] = mesh_replaced;
			}
		}
	}
	if (!transforms_valid) {
		return;
	}
	if (!preserved_transforms.is_empty()) {
		placed[SNAME("foliage_instance_transforms")] = undo_transforms;
		replaced[SNAME("foliage_instance_transforms")] = preserved_transforms;
	}
	_clear_foliage_selection();
	selected_foliage_type = p_merge_index >= 0 ? p_merge_index : p_index;
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(p_replacement.is_null() ? TTR("Remove Foliage Type") : TTR("Replace Foliage Type"), UndoRedo::MERGE_DISABLE, p_terrain);
	if (!removed.is_empty()) {
		// The Terrain palette protects occupied slots. Free the old slot before swapping its type.
		undo->add_do_method(p_terrain, SNAME("apply_foliage_patch"), removed);
		undo->add_undo_method(p_terrain, SNAME("apply_foliage_patch"), removed);
	}
	undo->add_do_method(p_terrain, SNAME("set_foliage_types"), after);
	undo->add_undo_method(p_terrain, SNAME("set_foliage_types"), before);
	if (!placed.is_empty()) {
		if (p_replacement.is_valid()) {
			undo->add_do_method(p_terrain, SNAME("apply_foliage_patch"), replaced);
		}
		undo->add_undo_method(p_terrain, SNAME("apply_foliage_patch"), placed);
	}
	undo->commit_action();
}

#endif // TOOLS_ENABLED
