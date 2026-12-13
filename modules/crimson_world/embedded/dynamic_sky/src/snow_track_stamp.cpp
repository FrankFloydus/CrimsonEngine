#include "snow_tracks.hpp"

#include <cmath>

#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr double sample_interval = 1.0 / 15.0;
}

void SkySnowTrackStampNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("refresh", "stamp"), &SkySnowTrackStampNative::refresh);
	ClassDB::bind_method(D_METHOD("request", "stamp"), &SkySnowTrackStampNative::request);
	ClassDB::bind_method(D_METHOD("advance", "stamp", "delta"), &SkySnowTrackStampNative::advance);
}

void SkySnowTrackStampNative::refresh(Node3D *stamp) {
	had_previous = false;
	if (stamp) {
		stamp->set_physics_process(!Engine::get_singleton()->is_editor_hint() && (bool(stamp->get("continuous_contact")) || queued));
	}
}

void SkySnowTrackStampNative::request(Node3D *stamp) {
	if (stamp && stamp->is_inside_tree() && !Engine::get_singleton()->is_editor_hint()) {
		queued_position = stamp->get_global_position();
		queued = true;
		stamp->set_physics_process(true);
	}
}

void SkySnowTrackStampNative::advance(Node3D *stamp, double delta) {
	if (!stamp) {
		return;
	}
	if (queued) {
		queued = false;
		sample(stamp, queued_position, false);
	}
	if (bool(stamp->get("continuous_contact"))) {
		elapsed += delta;
		if (elapsed >= sample_interval) {
			elapsed = std::fmod(elapsed, sample_interval);
			sample(stamp, stamp->get_global_position(), true);
		}
	} else {
		stamp->set_physics_process(false);
	}
}

void SkySnowTrackStampNative::sample(Node3D *stamp, Vector3 point, bool swept) {
	Object *receiver = stamp->get("receiver");
	if (!receiver) {
		had_previous = false;
		return;
	}
	Object *actor = stamp->get("actor_body");
	auto *body = Object::cast_to<CollisionObject3D>(actor);
	const double diameter = stamp->get("diameter_meters");
	const Dictionary contact = receiver->call("resolve_contact", point, diameter, body ? body->get_rid() : RID());
	if (contact.is_empty()) {
		had_previous = false;
		return;
	}
	const Vector2 current = contact[StringName("position")];
	const Vector2 start = swept && had_previous && previous.distance_to(current) <= diameter * 1.6 ? previous : current;
	const double pressure = double(stamp->get("pressure")) * double(contact[StringName("pressure")]);
	receiver->call("write_contact", start, current, diameter, pressure);
	previous = current;
	had_previous = swept;
}

void DynamicSkySnowTrackStamp::_bind_methods() {
#define BIND_STAMP_PROPERTY(m_type, m_name, m_hint, m_hint_text) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkySnowTrackStamp::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkySnowTrackStamp::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_text), "set_" #m_name, "get_" #m_name)
	BIND_STAMP_PROPERTY(OBJECT, receiver, PROPERTY_HINT_NODE_TYPE, "DynamicSkySnowTrackReceiver");
	BIND_STAMP_PROPERTY(FLOAT, diameter_meters, PROPERTY_HINT_RANGE, "0.08,1.0,0.01,suffix:m");
	BIND_STAMP_PROPERTY(FLOAT, pressure, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_STAMP_PROPERTY(BOOL, continuous_contact, PROPERTY_HINT_NONE, "");
	BIND_STAMP_PROPERTY(OBJECT, actor_body, PROPERTY_HINT_NODE_TYPE, "CollisionObject3D");
#undef BIND_STAMP_PROPERTY
	ClassDB::bind_method(D_METHOD("stamp_contact"), &DynamicSkySnowTrackStamp::stamp_contact);
}

DynamicSkySnowTrackStamp::DynamicSkySnowTrackStamp() {
	native_stamp.instantiate();
}

void DynamicSkySnowTrackStamp::_ready() {
	native_stamp->refresh(this);
}

void DynamicSkySnowTrackStamp::_physics_process(double p_delta) {
	native_stamp->advance(this, p_delta);
}

void DynamicSkySnowTrackStamp::stamp_contact() {
	native_stamp->request(this);
}

void DynamicSkySnowTrackStamp::set_receiver(DynamicSkySnowTrackReceiver *p_receiver) {
	receiver = p_receiver != nullptr ? ObjectID(p_receiver->get_instance_id()) : ObjectID();
}

DynamicSkySnowTrackReceiver *DynamicSkySnowTrackStamp::get_receiver() const {
	return Object::cast_to<DynamicSkySnowTrackReceiver>(ObjectDB::get_instance(receiver));
}

void DynamicSkySnowTrackStamp::set_actor_body(CollisionObject3D *p_body) {
	actor_body = p_body != nullptr ? ObjectID(p_body->get_instance_id()) : ObjectID();
}

CollisionObject3D *DynamicSkySnowTrackStamp::get_actor_body() const {
	return Object::cast_to<CollisionObject3D>(ObjectDB::get_instance(actor_body));
}

void DynamicSkySnowTrackStamp::set_continuous_contact(bool p_active) {
	continuous_contact = p_active;
	if (is_node_ready()) {
		native_stamp->refresh(this);
	}
}

} // namespace dynamic_sky
