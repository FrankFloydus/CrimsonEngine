#include "sky_editor.hpp"
#include "live_weather.hpp"

#include <godot_cpp/classes/editor_debugger_session.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

namespace {

ObjectID get_id(Object *p_object) {
	return p_object == nullptr ? ObjectID() : ObjectID(p_object->get_instance_id());
}

} // namespace

void SkyLiveWeatherDebuggerNative::watch(Node *p_scene, Node3D *p_rig) {
	if (scene_id == get_id(p_scene) && rig_id == get_id(p_rig)) {
		return;
	}
	const Callable on_weather = callable_mp(this, &SkyLiveWeatherDebuggerNative::weather_authored);
	const Callable on_hour = callable_mp(this, &SkyLiveWeatherDebuggerNative::hour_authored);
	Object *previous = ObjectDB::get_instance(rig_id);
	if (previous != nullptr) {
		previous->disconnect("editor_weather_authored", on_weather);
		previous->disconnect("editor_hour_authored", on_hour);
	}
	scene_id = get_id(p_scene);
	rig_id = get_id(p_rig);
	last_weather.clear();
	if (p_rig != nullptr) {
		last_weather = SkyLiveWeatherNative::pack(p_rig->call("_starting_profile"));
		p_rig->connect("editor_weather_authored", on_weather);
		p_rig->connect("editor_hour_authored", on_hour);
	}
}

void SkyLiveWeatherDebuggerNative::_setup_session(int p_session_id) {
	const Ref<EditorDebuggerSession> session = get_session(p_session_id);
	if (session.is_valid()) {
		session->connect("stopped", callable_mp(this, &SkyLiveWeatherDebuggerNative::clear_session).bind(p_session_id));
	}
}

bool SkyLiveWeatherDebuggerNative::_has_capture(const String &p_capture) const {
	return p_capture == LIVE_WEATHER_CHANNEL;
}

bool SkyLiveWeatherDebuggerNative::_capture(const String &p_message, const Array &, int p_session_id) {
	if (p_message != String(LIVE_WEATHER_CHANNEL) + ":ready") {
		return false;
	}
	ready_sessions.insert(p_session_id);
	schedule_flush();
	return true;
}

void SkyLiveWeatherDebuggerNative::weather_authored(const Ref<Resource> &p_profile) {
	const Dictionary payload = SkyLiveWeatherNative::pack(p_profile);
	if (payload != last_weather) {
		last_weather = payload;
		queue("weather", payload);
	}
}

void SkyLiveWeatherDebuggerNative::hour_authored(double p_hour) {
	queue("hour", p_hour);
}

void SkyLiveWeatherDebuggerNative::queue(const String &p_kind, const Variant &p_payload) {
	Node *scene = Object::cast_to<Node>(ObjectDB::get_instance(scene_id));
	Node *rig = Object::cast_to<Node>(ObjectDB::get_instance(rig_id));
	if (!EditorInterface::get_singleton()->is_playing_scene() || scene == nullptr || rig == nullptr || scene->get_scene_file_path().is_empty()) {
		return;
	}
	const String path = scene->get_scene_file_path();
	const NodePath rig_path = scene->get_path_to(rig);
	const Array data = Array::make(path, rig_path, p_payload);
	const Array key = Array::make(path, rig_path, p_kind);
	const Array sessions = get_sessions();
	for (int index = 0; index < sessions.size(); ++index) {
		const Ref<EditorDebuggerSession> session = get_session(index);
		if (session.is_valid() && session->is_active()) {
			queued_by_session[index][key] = data;
		}
	}
	schedule_flush();
}

void SkyLiveWeatherDebuggerNative::schedule_flush() {
	if (!flush_queued) {
		flush_queued = true;
		callable_mp(this, &SkyLiveWeatherDebuggerNative::flush).call_deferred();
	}
}

void SkyLiveWeatherDebuggerNative::flush() {
	flush_queued = false;
	for (auto iterator = queued_by_session.begin(); iterator != queued_by_session.end();) {
		const int id = iterator->first;
		if (ready_sessions.find(id) == ready_sessions.end()) {
			++iterator;
			continue;
		}
		const Ref<EditorDebuggerSession> session = get_session(id);
		if (session.is_null() || !session->is_active()) {
			++iterator;
			continue;
		}
		const Dictionary &pending = iterator->second;
		const Array keys = pending.keys();
		for (int64_t index = 0; index < keys.size(); ++index) {
			const Array key = keys[index];
			session->send_message(String(LIVE_WEATHER_CHANNEL) + ":" + String(key[2]), pending[key]);
		}
		iterator = queued_by_session.erase(iterator);
	}
}

void SkyLiveWeatherDebuggerNative::clear_session(int p_id) {
	ready_sessions.erase(p_id);
	queued_by_session.erase(p_id);
}

} // namespace dynamic_sky
