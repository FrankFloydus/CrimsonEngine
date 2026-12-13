#include "post_processing_preview.h"

#ifdef TOOLS_ENABLED

#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "editor/editor_interface.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/menu_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/main/canvas_layer.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"

namespace {

constexpr const char *POST_PROCESSING_SCENE = "res://scenes/effects/post_processing.tscn";

} // namespace

void PostProcessingPreviewEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			menu = memnew(MenuButton);
			menu->set_text(TTR("Post Processing"));
			menu->hide();
			PopupMenu *popup = menu->get_popup();
			popup->add_check_item(TTR("Preview in 3D"), PREVIEW_IN_3D);
			popup->add_item(TTR("Edit Material"), EDIT_MATERIAL);
			popup->connect(SNAME("id_pressed"), callable_mp(this, &PostProcessingPreviewEditorPlugin::_on_menu_action));
			add_control_to_container(CONTAINER_SPATIAL_EDITOR_MENU, menu);
			connect(SNAME("scene_changed"), callable_mp(this, &PostProcessingPreviewEditorPlugin::_queue_refresh).unbind(1));
			get_tree()->connect(SNAME("tree_changed"), callable_mp(this, &PostProcessingPreviewEditorPlugin::_queue_refresh));
			set_process(false);
			_queue_refresh();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			disconnect(SNAME("scene_changed"), callable_mp(this, &PostProcessingPreviewEditorPlugin::_queue_refresh).unbind(1));
			get_tree()->disconnect(SNAME("tree_changed"), callable_mp(this, &PostProcessingPreviewEditorPlugin::_queue_refresh));
			_clear_previews();
			remove_control_from_container(CONTAINER_SPATIAL_EDITOR_MENU, menu);
			menu->queue_free();
			menu = nullptr;
			source_pass = ObjectID();
			preview_enabled = false;
		} break;
		case NOTIFICATION_PROCESS: {
			_sync_previews();
		} break;
	}
}

void PostProcessingPreviewEditorPlugin::_on_menu_action(int p_id) {
	if (p_id == PREVIEW_IN_3D) {
		preview_enabled = !preview_enabled;
		PopupMenu *popup = menu->get_popup();
		popup->set_item_checked(popup->get_item_index(PREVIEW_IN_3D), preview_enabled);
		_update_previews();
	} else if (p_id == EDIT_MATERIAL) {
		ColorRect *pass = ObjectDB::get_instance<ColorRect>(source_pass);
		if (pass && pass->get_material().is_valid()) {
			get_editor_interface()->inspect_object(pass->get_material().ptr());
		}
	}
}

void PostProcessingPreviewEditorPlugin::_queue_refresh() {
	if (!refresh_queued) {
		refresh_queued = true;
		callable_mp(this, &PostProcessingPreviewEditorPlugin::_refresh_source).call_deferred();
	}
}

void PostProcessingPreviewEditorPlugin::_refresh_source() {
	refresh_queued = false;
	if (!menu) {
		return;
	}
	ColorRect *pass = _find_source_pass(get_editor_interface()->get_edited_scene_root());
	menu->set_visible(pass != nullptr);
	const ObjectID next = pass ? pass->get_instance_id() : ObjectID();
	if (next != source_pass) {
		source_pass = next;
		_update_previews();
	}
}

ColorRect *PostProcessingPreviewEditorPlugin::_find_source_pass(Node *p_scene) {
	if (!p_scene) {
		return nullptr;
	}
	const NodePath pass_path("Pass");
	if (p_scene->get_scene_file_path() == POST_PROCESSING_SCENE) {
		return Object::cast_to<ColorRect>(p_scene->get_node_or_null(pass_path));
	}
	const TypedArray<Node> controls = p_scene->find_children("*", "Control", true, false);
	for (int64_t index = 0; index < controls.size(); index++) {
		Node *control = Object::cast_to<Node>(controls[index]);
		if (control && control->get_scene_file_path() == POST_PROCESSING_SCENE) {
			return Object::cast_to<ColorRect>(control->get_node_or_null(pass_path));
		}
	}
	return nullptr;
}

void PostProcessingPreviewEditorPlugin::_update_previews() {
	_clear_previews();
	ColorRect *pass = ObjectDB::get_instance<ColorRect>(source_pass);
	if (!preview_enabled || !pass) {
		return;
	}
	const Ref<PackedScene> prefab = ResourceLoader::load(POST_PROCESSING_SCENE, "PackedScene");
	if (prefab.is_null()) {
		return;
	}
	const Ref<Material> material = pass->get_material();
	for (int index = 0; index < static_cast<int>(Node3DEditor::VIEWPORTS_COUNT); index++) {
		SubViewport *viewport = get_editor_interface()->get_editor_viewport_3d(index);
		if (!viewport) {
			continue;
		}
		Node *instance = prefab->instantiate();
		if (!instance) {
			continue;
		}
		ColorRect *preview_pass = Object::cast_to<ColorRect>(instance->get_node_or_null(NodePath("Pass")));
		if (!preview_pass) {
			memdelete(instance);
			continue;
		}
		CanvasLayer *layer = memnew(CanvasLayer);
		layer->set_name("PostProcessingPreview");
		layer->set_visible(false);
		preview_pass->set_material(material);
		layer->add_child(instance);
		viewport->add_child(layer);
		previews.push_back({ layer->get_instance_id(), preview_pass->get_instance_id() });
	}
	set_process(!previews.is_empty());
	_sync_previews();
}

void PostProcessingPreviewEditorPlugin::_sync_previews() {
	ColorRect *pass = ObjectDB::get_instance<ColorRect>(source_pass);
	if (!pass) {
		return;
	}
	const Ref<Material> material = pass->get_material();
	const bool visible = material.is_valid() && pass->is_visible_in_tree();
	for (const Preview &preview : previews) {
		if (ColorRect *rect = ObjectDB::get_instance<ColorRect>(preview.pass)) {
			if (rect->get_material() != material) {
				rect->set_material(material);
			}
		}
		if (CanvasLayer *layer = ObjectDB::get_instance<CanvasLayer>(preview.layer)) {
			layer->set_visible(visible);
		}
	}
}

void PostProcessingPreviewEditorPlugin::_clear_previews() {
	set_process(false);
	for (const Preview &preview : previews) {
		if (CanvasLayer *layer = ObjectDB::get_instance<CanvasLayer>(preview.layer)) {
			memdelete(layer);
		}
	}
	previews.clear();
}

#endif // TOOLS_ENABLED
