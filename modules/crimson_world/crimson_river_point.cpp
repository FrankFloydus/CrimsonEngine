#include "crimson_river.h"

#include "core/object/class_db.h"

void River::_validate_property(PropertyInfo &p_property) const {
	if (use_point_nodes && (p_property.name == SNAME("points") || p_property.name == SNAME("widths"))) {
		// Persist transforms through the scene-owned marker children in this mode.
		p_property.usage &= ~(PROPERTY_USAGE_STORAGE | PROPERTY_USAGE_EDITOR);
	}
}

void River::_course_changed() {
	_queue_rebuild();
	emit_signal(SNAME("course_changed"));
}

void River::set_use_point_nodes(bool p_enabled) {
	if (use_point_nodes == p_enabled) {
		return;
	}

	use_point_nodes = p_enabled;
	if (use_point_nodes) {
		// The original layout remains available if editor Undo removes the conversion.
		legacy_points = points;
		legacy_widths = widths;
		point_nodes_changed();
		if (points == legacy_points && widths == legacy_widths) {
			_course_changed();
		}
	} else {
		points = legacy_points;
		widths = legacy_widths;
		legacy_points.clear();
		legacy_widths.clear();
		_course_changed();
	}
	notify_property_list_changed();
}

RiverPoint *River::get_point_edit_node(int p_index) const {
	if (p_index < 0) {
		return nullptr;
	}
	for (int i = 0; i < get_child_count(); ++i) {
		RiverPoint *point = Object::cast_to<RiverPoint>(get_child(i));
		if (point && p_index-- == 0) {
			return point;
		}
	}
	return nullptr;
}

Vector<RiverPoint *> River::get_point_edit_nodes() const {
	Vector<RiverPoint *> markers;
	for (int i = 0; i < get_child_count(); ++i) {
		if (RiverPoint *point = Object::cast_to<RiverPoint>(get_child(i))) {
			markers.push_back(point);
		}
	}
	return markers;
}

void River::point_nodes_changed() {
	if (!use_point_nodes || setting_point_transforms) {
		return;
	}
	const Vector<RiverPoint *> markers = get_point_edit_nodes();
	if (markers.size() > MAX_CONTROL_POINTS) {
		return;
	}

	PackedVector3Array new_points;
	PackedFloat32Array new_widths;
	new_points.resize(markers.size());
	new_widths.resize(markers.size());
	for (int i = 0; i < markers.size(); ++i) {
		const Vector3 position = markers[i]->get_position();
		if (!position.is_finite() || (i > 0 && position.distance_to(new_points[i - 1]) > MAX_SEGMENT_LENGTH)) {
			return;
		}
		new_points.set(i, position);
		new_widths.set(i, markers[i]->get_section_width());
	}
	if (new_points == points && new_widths == widths) {
		return;
	}

	points = new_points;
	widths = new_widths;
	_course_changed();
}

RiverPoint::RiverPoint() {
	set_notify_local_transform(true);
}

void RiverPoint::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_river"), &RiverPoint::get_river);
	ClassDB::bind_method(D_METHOD("get_point_index"), &RiverPoint::get_point_index);
	ClassDB::bind_method(D_METHOD("get_section_width"), &RiverPoint::get_section_width);
	ClassDB::bind_method(D_METHOD("set_section_width", "width"), &RiverPoint::set_section_width);
}

River *RiverPoint::get_river() const {
	return Object::cast_to<River>(get_parent());
}

int RiverPoint::get_point_index() const {
	const River *river = get_river();
	if (!river) {
		return -1;
	}
	const Vector<RiverPoint *> markers = river->get_point_edit_nodes();
	for (int index = 0; index < markers.size(); ++index) {
		if (markers[index] == this) {
			return index;
		}
	}
	return -1;
}

real_t RiverPoint::_get_scale_width() const {
	const Vector3 scale = get_scale().abs();
	if (!scale.is_finite()) {
		return 0;
	}
	// Uniform scale changes width by its full factor. Each axis grip contributes equally.
	return scale.x / 3 + scale.y / 3 + scale.z / 3;
}

real_t RiverPoint::get_section_width() const {
	return MAX(MIN_SECTION_WIDTH, _get_scale_width());
}

void RiverPoint::set_section_width(real_t p_width) {
	ERR_FAIL_COND(!Math::is_finite(p_width) || p_width < MIN_SECTION_WIDTH);
	const real_t raw_width = _get_scale_width();
	if (!Math::is_equal_approx(raw_width, p_width)) {
		set_scale(raw_width > CMP_EPSILON ? get_scale() * (p_width / raw_width) : Vector3(p_width, p_width, p_width));
	}
}

void RiverPoint::_notification(int p_what) {
	if (p_what != NOTIFICATION_LOCAL_TRANSFORM_CHANGED) {
		return;
	}

	// Marker3D glyphs inherit the node transform. Keep the point icon easy to select
	// when its scale describes a very wide river section.
	set_gizmo_extents(real_t(0.25) / get_section_width());
	if (River *river = get_river()) {
		river->point_nodes_changed();
	}
}
