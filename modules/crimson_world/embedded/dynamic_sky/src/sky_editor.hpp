#pragma once

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/editor_debugger_plugin.hpp>
#include <godot_cpp/classes/editor_inspector_plugin.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/core/object.hpp>

#include <map>
#include <unordered_set>

namespace dynamic_sky {

using namespace godot;

class SkyWeatherModulesInspectorNative : public EditorInspectorPlugin {
	GDCLASS(SkyWeatherModulesInspectorNative, EditorInspectorPlugin)

	void add_module(int p_index, const Ref<Resource> &p_profile, PopupMenu *p_popup);

protected:
	static void _bind_methods() {}

public:
	bool _can_handle(Object *p_object) const override;
	void _parse_begin(Object *p_object) override;
};

class SkyLiveWeatherDebuggerNative : public EditorDebuggerPlugin {
	GDCLASS(SkyLiveWeatherDebuggerNative, EditorDebuggerPlugin)

	ObjectID scene_id;
	ObjectID rig_id;
	Dictionary last_weather;
	std::unordered_set<int> ready_sessions;
	std::map<int, Dictionary> queued_by_session;
	bool flush_queued = false;

	void weather_authored(const Ref<Resource> &p_profile);
	void hour_authored(double p_hour);
	void queue(const String &p_kind, const Variant &p_payload);
	void schedule_flush();
	void flush();
	void clear_session(int p_id);

protected:
	static void _bind_methods() {}

public:
	void watch(Node *p_scene, Node3D *p_rig);
	void _setup_session(int p_session_id) override;
	bool _has_capture(const String &p_capture) const override;
	bool _capture(const String &p_message, const Array &p_data, int p_session_id) override;
};

class SkyEditorPluginNative : public EditorPlugin {
	GDCLASS(SkyEditorPluginNative, EditorPlugin)

	ObjectID button_id;
	ObjectID rig_id;
	Ref<SkyWeatherModulesInspectorNative> weather_modules_inspector;
	Ref<SkyLiveWeatherDebuggerNative> live_weather_debugger;
	bool refresh_queued = false;

	void queue_preview_refresh();
	void refresh_edited_sky();
	void refresh_preview_rig();
	void weather_preview_toggled(bool p_enabled);
	void add_dynamic_sky();
	void open_demo();
	void open_comparison();
	void rebuild_demo_collisions();
	void advance(double p_delta);

protected:
	static void _bind_methods() {}
	void _notification(int p_what);

public:
	void _enter_tree() override;
	void _exit_tree() override;
};

void register_sky_editor_types();
void unregister_sky_editor_types();

} // namespace dynamic_sky
