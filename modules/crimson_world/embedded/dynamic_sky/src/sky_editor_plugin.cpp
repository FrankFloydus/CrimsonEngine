#include "sky_editor.hpp"
#include "sky_rig.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_toaster.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <array>

namespace dynamic_sky {

namespace {

constexpr const char *SKY_SCENE_PATH = "res://addons/dynamic_sky/dynamic_sky.tscn";
constexpr const char *DEMO_SCENE_PATH = "res://addons/dynamic_sky/demo/dynamic_sky_demo.tscn";
constexpr const char *COMPARISON_SCENE_PATH = "res://addons/dynamic_sky/demo/udw_comparison/udw_demo_map.tscn";
constexpr const char *ADD_SKY_MENU = "Add Dynamic Sky";
constexpr const char *OPEN_DEMO_MENU = "Open Dynamic Sky Demo";
constexpr const char *OPEN_COMPARISON_MENU = "Open UDW Comparison";
constexpr const char *REBUILD_DEMO_COLLISIONS_MENU = "Rebuild Dynamic Sky Demo Collisions";

template <typename T>
T *get_instance(ObjectID p_id) {
	return Object::cast_to<T>(ObjectDB::get_instance(p_id));
}

Node3D *find_sky_rig(Node *p_scene) {
	if (p_scene == nullptr) {
		return nullptr;
	}
	if (SkyRigNative *rig = Object::cast_to<SkyRigNative>(p_scene)) {
		return rig;
	}
	const Array children = p_scene->find_children("*", "Node3D", true, false);
	for (int64_t index = 0; index < children.size(); ++index) {
		if (SkyRigNative *rig = Object::cast_to<SkyRigNative>(children[index])) {
			return rig;
		}
	}
	return nullptr;
}

} // namespace

void SkyEditorPluginNative::_notification(int p_what) {
	if (p_what == NOTIFICATION_PROCESS) {
		advance(get_process_delta_time());
	}
}

void SkyEditorPluginNative::_enter_tree() {
	if (!ResourceLoader::get_singleton()->exists(SKY_SCENE_PATH, "PackedScene")) {
		return;
	}
	weather_modules_inspector.instantiate();
	add_inspector_plugin(weather_modules_inspector);
	live_weather_debugger.instantiate();
	add_debugger_plugin(live_weather_debugger);
	add_tool_menu_item(ADD_SKY_MENU, callable_mp(this, &SkyEditorPluginNative::add_dynamic_sky));
	add_tool_menu_item(OPEN_DEMO_MENU, callable_mp(this, &SkyEditorPluginNative::open_demo));
	add_tool_menu_item(OPEN_COMPARISON_MENU, callable_mp(this, &SkyEditorPluginNative::open_comparison));
	add_tool_menu_item(REBUILD_DEMO_COLLISIONS_MENU, callable_mp(this, &SkyEditorPluginNative::rebuild_demo_collisions));

	Button *button = memnew(Button);
	button->set_text("Weather Preview");
	button->set_tooltip_text("Show live weather and surface coverage from the scene's starting weather.");
	button->set_toggle_mode(true);
	button->set_pressed(true);
	button->hide();
	button->connect("toggled", callable_mp(this, &SkyEditorPluginNative::weather_preview_toggled));
	add_control_to_container(EditorPlugin::CONTAINER_SPATIAL_EDITOR_MENU, button);
	button_id = button->get_instance_id();

	const Callable on_tree_changed = callable_mp(this, &SkyEditorPluginNative::queue_preview_refresh);
	connect("scene_changed", on_tree_changed.unbind(1));
	get_tree()->connect("tree_changed", on_tree_changed);
	get_undo_redo()->connect("version_changed", callable_mp(this, &SkyEditorPluginNative::refresh_edited_sky));
	set_process(false);
	queue_preview_refresh();
}

void SkyEditorPluginNative::_exit_tree() {
	if (weather_modules_inspector.is_null()) {
		return;
	}
	remove_inspector_plugin(weather_modules_inspector);
	weather_modules_inspector.unref();
	live_weather_debugger->watch(nullptr, nullptr);
	remove_debugger_plugin(live_weather_debugger);
	live_weather_debugger.unref();
	remove_tool_menu_item(ADD_SKY_MENU);
	remove_tool_menu_item(OPEN_DEMO_MENU);
	remove_tool_menu_item(OPEN_COMPARISON_MENU);
	remove_tool_menu_item(REBUILD_DEMO_COLLISIONS_MENU);

	const Callable on_tree_changed = callable_mp(this, &SkyEditorPluginNative::queue_preview_refresh);
	disconnect("scene_changed", on_tree_changed.unbind(1));
	get_tree()->disconnect("tree_changed", on_tree_changed);
	get_undo_redo()->disconnect("version_changed", callable_mp(this, &SkyEditorPluginNative::refresh_edited_sky));
	set_process(false);
	Node3D *rig = get_instance<Node3D>(rig_id);
	if (rig != nullptr) {
		rig->call("end_editor_weather_preview");
	}
	Button *button = get_instance<Button>(button_id);
	if (button != nullptr) {
		remove_control_from_container(EditorPlugin::CONTAINER_SPATIAL_EDITOR_MENU, button);
		button->queue_free();
	}
	button_id = ObjectID();
	rig_id = ObjectID();
}

void SkyEditorPluginNative::advance(double p_delta) {
	Node3D *rig = get_instance<Node3D>(rig_id);
	if (rig == nullptr || !rig->is_inside_tree()) {
		return;
	}
	Button *button = get_instance<Button>(button_id);
	EditorInterface *editor = EditorInterface::get_singleton();
	SubViewport *viewport = editor->get_editor_viewport_3d();
	if (button != nullptr && button->is_visible_in_tree() && viewport != nullptr) {
		Camera3D *camera = viewport->get_camera_3d();
		if (camera != nullptr && camera->get_world_3d() == rig->get_world_3d()) {
			rig->call("update_editor_weather_preview", camera, p_delta, editor->get_edited_scene_root());
			return;
		}
	}
	rig->call("end_editor_weather_preview");
}

void SkyEditorPluginNative::queue_preview_refresh() {
	if (!refresh_queued) {
		refresh_queued = true;
		callable_mp(this, &SkyEditorPluginNative::refresh_preview_rig).call_deferred();
	}
}

void SkyEditorPluginNative::refresh_edited_sky() {
	Node3D *rig = get_instance<Node3D>(rig_id);
	if (rig != nullptr && rig->is_inside_tree()) {
		Callable(rig, "refresh_editor_sky_authoring").call_deferred();
	}
}

void SkyEditorPluginNative::refresh_preview_rig() {
	refresh_queued = false;
	Button *button = get_instance<Button>(button_id);
	if (button == nullptr || live_weather_debugger.is_null()) {
		return;
	}
	Node *scene_root = EditorInterface::get_singleton()->get_edited_scene_root();
	Node3D *next = find_sky_rig(scene_root);
	Node3D *previous = get_instance<Node3D>(rig_id);
	if (previous != next) {
		if (previous != nullptr) {
			previous->call("end_editor_weather_preview");
		}
		rig_id = next != nullptr ? ObjectID(next->get_instance_id()) : ObjectID();
		refresh_edited_sky();
	}
	live_weather_debugger->watch(scene_root, next);
	button->set_visible(next != nullptr);
	set_process(next != nullptr && button->is_pressed());
}

void SkyEditorPluginNative::weather_preview_toggled(bool p_enabled) {
	Node3D *rig = get_instance<Node3D>(rig_id);
	if (rig != nullptr) {
		set_process(p_enabled);
		if (!p_enabled) {
			rig->call("end_editor_weather_preview");
		}
	}
}

void SkyEditorPluginNative::add_dynamic_sky() {
	EditorInterface *editor = EditorInterface::get_singleton();
	Node3D *scene_root = Object::cast_to<Node3D>(editor->get_edited_scene_root());
	if (scene_root == nullptr) {
		editor->get_editor_toaster()->push_toast("Open a scene with a Node3D root to add Dynamic Sky.", EditorToaster::SEVERITY_WARNING);
		return;
	}
	if (Object::cast_to<DirectionalLight3D>(scene_root) != nullptr || !scene_root->find_children("*", "WorldEnvironment", true, false).is_empty() ||
			!scene_root->find_children("*", "DirectionalLight3D", true, false).is_empty()) {
		editor->get_editor_toaster()->push_toast("This scene already has a world environment or directional light.", EditorToaster::SEVERITY_WARNING);
		return;
	}
	const Ref<PackedScene> sky_scene = ResourceLoader::get_singleton()->load(SKY_SCENE_PATH, "PackedScene");
	Node *sky = sky_scene.is_valid() ? sky_scene->instantiate(PackedScene::GEN_EDIT_STATE_INSTANCE) : nullptr;
	if (sky == nullptr) {
		editor->get_editor_toaster()->push_toast("The Dynamic Sky scene could not be loaded.", EditorToaster::SEVERITY_ERROR);
		return;
	}
	EditorSelection *selection = editor->get_selection();
	EditorUndoRedoManager *undo = get_undo_redo();
	undo->create_action(ADD_SKY_MENU, UndoRedo::MERGE_DISABLE, scene_root);
	undo->add_do_method(scene_root, "add_child", sky, true);
	undo->add_do_method(sky, "set_owner", scene_root);
	undo->add_do_method(selection, "clear");
	undo->add_do_method(selection, "add_node", sky);
	undo->add_do_reference(sky);
	undo->add_undo_method(scene_root, "remove_child", sky);
	undo->commit_action();
}

void SkyEditorPluginNative::open_demo() {
	EditorInterface::get_singleton()->open_scene_from_path(DEMO_SCENE_PATH);
}

void SkyEditorPluginNative::open_comparison() {
	EditorInterface::get_singleton()->open_scene_from_path(COMPARISON_SCENE_PATH);
}

void SkyEditorPluginNative::rebuild_demo_collisions() {
	constexpr std::array<const char *, 3> paths = { "lookout_terrain", "details/ridge_outcrop", "details/ridge_outcrop_small" };
	std::array<Ref<ConcavePolygonShape3D>, paths.size()> shapes;
	std::array<String, paths.size()> destinations;
	EditorInterface *editor = EditorInterface::get_singleton();
	EditorToaster *toaster = editor->get_editor_toaster();
	for (size_t index = 0; index < paths.size(); ++index) {
		const String base = String("res://addons/dynamic_sky/demo/landscape/") + String(paths[index]);
		const String source = base + String(".obj");
		const Ref<Mesh> mesh = ResourceLoader::get_singleton()->load(source, "Mesh");
		if (mesh.is_valid()) {
			shapes[index] = mesh->create_trimesh_shape();
		}
		if (shapes[index].is_null()) {
			toaster->push_toast(String("Import the demo mesh before rebuilding its collision: ") + source, EditorToaster::SEVERITY_ERROR);
			return;
		}
		destinations[index] = base + String("_collision.res");
	}
	for (size_t index = 0; index < shapes.size(); ++index) {
		if (ResourceSaver::get_singleton()->save(shapes[index], destinations[index]) != OK) {
			toaster->push_toast(String("Could not save the demo collision: ") + destinations[index], EditorToaster::SEVERITY_ERROR);
			return;
		}
		editor->get_resource_filesystem()->update_file(destinations[index]);
	}
	toaster->push_toast("Rebuilt three Dynamic Sky demo collisions.", EditorToaster::SEVERITY_INFO);
}

void register_sky_editor_types() {
	ClassDB::register_internal_class<SkyWeatherModulesInspectorNative>();
	ClassDB::register_internal_class<SkyLiveWeatherDebuggerNative>();
	ClassDB::register_class<SkyEditorPluginNative>();
	EditorPlugins::add_by_type<SkyEditorPluginNative>();
}

void unregister_sky_editor_types() {
	EditorPlugins::remove_by_type<SkyEditorPluginNative>();
}

} // namespace dynamic_sky
