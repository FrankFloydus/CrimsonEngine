#include "cave_waypoint_edit.h"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

constexpr float MIN_PROFILE_SCALE = 0.25f;
constexpr float MAX_PROFILE_SCALE = 12.0f;

float profile_scale(real_t value) {
	return std::isfinite(value) ? std::clamp(static_cast<float>(value), MIN_PROFILE_SCALE, MAX_PROFILE_SCALE) : 1.0f;
}

} // namespace

void CaveWaypointEdit::_bind_methods() {
	ClassDB::bind_method(D_METHOD("sync", "point", "scales"), &CaveWaypointEdit::sync);
	ClassDB::bind_method(D_METHOD("set_editability", "movable", "has_profile", "can_be_entry"), &CaveWaypointEdit::set_editability);
	ClassDB::bind_method(D_METHOD("get_waypoint_id"), &CaveWaypointEdit::get_waypoint_id);
	ClassDB::bind_method(D_METHOD("set_title", "value"), &CaveWaypointEdit::set_title);
	ClassDB::bind_method(D_METHOD("get_title"), &CaveWaypointEdit::get_title);
	ClassDB::bind_method(D_METHOD("get_role"), &CaveWaypointEdit::get_role);
	ClassDB::bind_method(D_METHOD("get_role_label"), &CaveWaypointEdit::get_role_label);
	ClassDB::bind_method(D_METHOD("set_width_scale", "value"), &CaveWaypointEdit::set_width_scale);
	ClassDB::bind_method(D_METHOD("get_width_scale"), &CaveWaypointEdit::get_width_scale);
	ClassDB::bind_method(D_METHOD("set_ceiling_scale", "value"), &CaveWaypointEdit::set_ceiling_scale);
	ClassDB::bind_method(D_METHOD("get_ceiling_scale"), &CaveWaypointEdit::get_ceiling_scale);
	ClassDB::bind_method(D_METHOD("can_request_entry"), &CaveWaypointEdit::can_request_entry);
	ClassDB::bind_method(D_METHOD("request_entry"), &CaveWaypointEdit::request_entry);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "title", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR), "set_title", "get_title");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "role", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_READ_ONLY),
			"", "get_role_label");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width_scale", PROPERTY_HINT_RANGE, "0.25,12,0.05", PROPERTY_USAGE_EDITOR),
			"set_width_scale", "get_width_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ceiling_scale", PROPERTY_HINT_RANGE, "0.25,12,0.05", PROPERTY_USAGE_EDITOR),
			"set_ceiling_scale", "get_ceiling_scale");
	ADD_SIGNAL(MethodInfo("waypoint_changed", PropertyInfo(Variant::STRING_NAME, "property")));
	ADD_SIGNAL(MethodInfo("waypoint_moved"));
	ADD_SIGNAL(MethodInfo("entry_requested"));
}

void CaveWaypointEdit::_validate_property(PropertyInfo &property) const {
	const String name = property.name;
	if (name == "position" && !movable) {
		property.usage |= PROPERTY_USAGE_READ_ONLY;
	} else if ((!has_profile && (name == "width_scale" || name == "ceiling_scale")) ||
			name == "rotation" || name == "rotation_degrees" || name == "quaternion" || name == "scale" ||
			name == "rotation_edit_mode" || name == "rotation_order" || name == "top_level") {
		property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void CaveWaypointEdit::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
		flush_transform();
	}
}

void CaveWaypointEdit::flush_transform() {
	const Vector3 position = get_position();
	if (waypoint_id.is_empty() || position == observed_position) {
		return;
	}
	if (!movable || !position.is_finite()) {
		set_position(observed_position);
		return;
	}
	observed_position = position;
	emit_signal("waypoint_moved");
}

void CaveWaypointEdit::sync(const Dictionary &point, const Vector2 &scales) {
	const bool could_request_entry = can_request_entry();
	const String old_role = role;
	waypoint_id = point.get("id", String());
	title = point.get("title", waypoint_id);
	role = String(point.get("role", "poi")) == "entry" ? "entry" : "poi";
	width_scale = profile_scale(scales.x);
	ceiling_scale = profile_scale(scales.y);
	const Vector3 position = point.get("position", Vector3());
	// Transform notifications may arrive after sync has returned.
	observed_position = position.is_finite() ? position : Vector3();
	if (get_position() != observed_position) {
		set_position(observed_position);
	}
	if (role != old_role || could_request_entry != can_request_entry()) {
		notify_property_list_changed();
	}
}

void CaveWaypointEdit::set_editability(bool p_movable, bool p_has_profile, bool p_can_be_entry) {
	if (movable != p_movable || has_profile != p_has_profile || can_be_entry != p_can_be_entry) {
		movable = p_movable;
		has_profile = p_has_profile;
		can_be_entry = p_can_be_entry;
		notify_property_list_changed();
	}
}

String CaveWaypointEdit::get_waypoint_id() const { return waypoint_id; }
String CaveWaypointEdit::get_title() const { return title; }
String CaveWaypointEdit::get_role() const { return role; }
String CaveWaypointEdit::get_role_label() const { return role == "entry" ? "Entry" : "Point of Interest"; }
float CaveWaypointEdit::get_width_scale() const { return width_scale; }
float CaveWaypointEdit::get_ceiling_scale() const { return ceiling_scale; }

void CaveWaypointEdit::set_title(const String &value) {
	const String accepted = value.strip_edges();
	if (!accepted.is_empty() && title != accepted) {
		title = accepted;
		emit_signal("waypoint_changed", StringName("title"));
	}
}

void CaveWaypointEdit::set_profile_scale(float &target, float value, const StringName &property) {
	if (!has_profile || !std::isfinite(value)) {
		return;
	}
	const float accepted = profile_scale(value);
	if (accepted != target) {
		target = accepted;
		emit_signal("waypoint_changed", property);
	}
}

void CaveWaypointEdit::set_width_scale(float value) { set_profile_scale(width_scale, value, "width_scale"); }
void CaveWaypointEdit::set_ceiling_scale(float value) { set_profile_scale(ceiling_scale, value, "ceiling_scale"); }

bool CaveWaypointEdit::can_request_entry() const {
	return can_be_entry && !waypoint_id.is_empty() && role != "entry";
}

void CaveWaypointEdit::request_entry() {
	if (can_request_entry()) {
		emit_signal("entry_requested");
	}
}

bool CaveWaypointInspector::_can_handle(Object *object) const {
	return Object::cast_to<CaveWaypointEdit>(object) != nullptr;
}

void CaveWaypointInspector::_parse_begin(Object *object) {
	auto *waypoint = Object::cast_to<CaveWaypointEdit>(object);
	if (waypoint == nullptr || !waypoint->can_request_entry()) {
		return;
	}
	auto *button = memnew(Button);
	button->set_text("Set as Cave Entry");
	button->set_tooltip_text("Move the cave entrance to this waypoint.");
	button->connect("pressed", callable_mp(waypoint, &CaveWaypointEdit::request_entry));
	add_custom_control(button);
}

} // namespace godot
