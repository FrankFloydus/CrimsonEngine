#include "cave_section.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/char_string.hpp>

#include <algorithm>
#include <cmath>

namespace godot {

void CaveSection::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_passage_id", "value"), &CaveSection::set_passage_id);
	ClassDB::bind_method(D_METHOD("get_passage_id"), &CaveSection::get_passage_id);
	ClassDB::bind_method(D_METHOD("set_left_wall_offset", "value"), &CaveSection::set_left_wall_offset);
	ClassDB::bind_method(D_METHOD("get_left_wall_offset"), &CaveSection::get_left_wall_offset);
	ClassDB::bind_method(D_METHOD("set_right_wall_offset", "value"), &CaveSection::set_right_wall_offset);
	ClassDB::bind_method(D_METHOD("get_right_wall_offset"), &CaveSection::get_right_wall_offset);
	ClassDB::bind_method(D_METHOD("set_floor_offset", "value"), &CaveSection::set_floor_offset);
	ClassDB::bind_method(D_METHOD("get_floor_offset"), &CaveSection::get_floor_offset);
	ClassDB::bind_method(D_METHOD("set_ceiling_offset", "value"), &CaveSection::set_ceiling_offset);
	ClassDB::bind_method(D_METHOD("get_ceiling_offset"), &CaveSection::get_ceiling_offset);
	ClassDB::bind_method(D_METHOD("set_length", "value"), &CaveSection::set_length);
	ClassDB::bind_method(D_METHOD("get_length"), &CaveSection::get_length);
	ClassDB::bind_method(D_METHOD("set_fade", "value"), &CaveSection::set_fade);
	ClassDB::bind_method(D_METHOD("get_fade"), &CaveSection::get_fade);

	ADD_PROPERTY(PropertyInfo(Variant::STRING, "passage_id"), "set_passage_id", "get_passage_id");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "left_wall_offset", PROPERTY_HINT_RANGE, "-24,24,0.05,suffix:m"),
			"set_left_wall_offset", "get_left_wall_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "right_wall_offset", PROPERTY_HINT_RANGE, "-24,24,0.05,suffix:m"),
			"set_right_wall_offset", "get_right_wall_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "floor_offset", PROPERTY_HINT_RANGE, "-24,24,0.05,suffix:m"),
			"set_floor_offset", "get_floor_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ceiling_offset", PROPERTY_HINT_RANGE, "-24,24,0.05,suffix:m"),
			"set_ceiling_offset", "get_ceiling_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "length", PROPERTY_HINT_RANGE, "0,96,0.05,suffix:m"), "set_length", "get_length");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "fade", PROPERTY_HINT_RANGE, "0,24,0.05,suffix:m"), "set_fade", "get_fade");
	ADD_SIGNAL(MethodInfo("section_changed"));
}

void CaveSection::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
		changed();
	}
}

void CaveSection::changed() {
	if (is_inside_tree()) {
		update_gizmos();
		emit_signal("section_changed");
	}
}

void CaveSection::set_dimension(float &dimension, float value, float minimum, float maximum) {
	if (!std::isfinite(value)) {
		return;
	}
	const float accepted = std::clamp(value, minimum, maximum);
	if (accepted != dimension) {
		dimension = accepted;
		changed();
	}
}

void CaveSection::set_passage_id(const String &value) {
	if (value != passage_id) {
		passage_id = value;
		changed();
	}
}
String CaveSection::get_passage_id() const { return passage_id; }

void CaveSection::set_left_wall_offset(float value) { set_dimension(dimensions.left_wall_offset, value, -24.0f, 24.0f); }
float CaveSection::get_left_wall_offset() const { return dimensions.left_wall_offset; }
void CaveSection::set_right_wall_offset(float value) { set_dimension(dimensions.right_wall_offset, value, -24.0f, 24.0f); }
float CaveSection::get_right_wall_offset() const { return dimensions.right_wall_offset; }
void CaveSection::set_floor_offset(float value) { set_dimension(dimensions.floor_offset, value, -24.0f, 24.0f); }
float CaveSection::get_floor_offset() const { return dimensions.floor_offset; }
void CaveSection::set_ceiling_offset(float value) { set_dimension(dimensions.ceiling_offset, value, -24.0f, 24.0f); }
float CaveSection::get_ceiling_offset() const { return dimensions.ceiling_offset; }
void CaveSection::set_length(float value) { set_dimension(dimensions.length, value, 0.0f, 96.0f); }
float CaveSection::get_length() const { return dimensions.length; }
void CaveSection::set_fade(float value) { set_dimension(dimensions.fade, value, 0.0f, 24.0f); }
float CaveSection::get_fade() const { return dimensions.fade; }

cave::SectionEdit CaveSection::get_section_edit(const Transform3D &cave_from_section) const {
	cave::SectionEdit edit = dimensions;
	edit.passage_id = passage_id.utf8().get_data();
	edit.position = cave_from_section.origin;
	return edit;
}

} // namespace godot
