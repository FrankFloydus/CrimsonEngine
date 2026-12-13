#include "cave_shelf.h"

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

constexpr int MAX_STROKE_POINTS = 256;
constexpr int MAX_STAMPS = 180;
constexpr float MIN_ANCHOR_SPACING = 0.04f;
const Vector3 UP(0, 1, 0);

struct Anchor {
	Vector3 point;
	Vector3 normal;
	float station;
};

} // namespace

void CaveShelf::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_stroke", "points", "normals"), &CaveShelf::set_stroke);
	ClassDB::bind_method(D_METHOD("set_stroke_points", "points"), &CaveShelf::set_stroke_points);
	ClassDB::bind_method(D_METHOD("get_stroke_points"), &CaveShelf::get_stroke_points);
	ClassDB::bind_method(D_METHOD("set_stroke_normals", "normals"), &CaveShelf::set_stroke_normals);
	ClassDB::bind_method(D_METHOD("get_stroke_normals"), &CaveShelf::get_stroke_normals);
	ClassDB::bind_method(D_METHOD("set_width", "value"), &CaveShelf::set_width);
	ClassDB::bind_method(D_METHOD("get_width"), &CaveShelf::get_width);
	ClassDB::bind_method(D_METHOD("set_height_offset", "value"), &CaveShelf::set_height_offset);
	ClassDB::bind_method(D_METHOD("get_height_offset"), &CaveShelf::get_height_offset);
	ClassDB::bind_method(D_METHOD("set_protrusion", "value"), &CaveShelf::set_protrusion);
	ClassDB::bind_method(D_METHOD("get_protrusion"), &CaveShelf::get_protrusion);
	ClassDB::bind_method(D_METHOD("set_thickness", "value"), &CaveShelf::set_thickness);
	ClassDB::bind_method(D_METHOD("get_thickness"), &CaveShelf::get_thickness);
	ClassDB::bind_method(D_METHOD("set_falloff", "value"), &CaveShelf::set_falloff);
	ClassDB::bind_method(D_METHOD("get_falloff"), &CaveShelf::get_falloff);
	ClassDB::bind_method(D_METHOD("set_material", "value"), &CaveShelf::set_material);
	ClassDB::bind_method(D_METHOD("get_material"), &CaveShelf::get_material);

	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "stroke_points", PROPERTY_HINT_NONE, "",
			PROPERTY_USAGE_STORAGE), "set_stroke_points", "get_stroke_points");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "stroke_normals", PROPERTY_HINT_NONE, "",
			PROPERTY_USAGE_STORAGE), "set_stroke_normals", "get_stroke_normals");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", PROPERTY_HINT_RANGE, "0.45,4.00,0.05,suffix:m"), "set_width", "get_width");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "height_offset", PROPERTY_HINT_RANGE, "-4.00,4.00,0.05,suffix:m"), "set_height_offset", "get_height_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "protrusion", PROPERTY_HINT_RANGE, "0.15,4.00,0.05,suffix:m"), "set_protrusion", "get_protrusion");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "thickness", PROPERTY_HINT_RANGE, "0.24,2.50,0.02,suffix:m"), "set_thickness", "get_thickness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "falloff", PROPERTY_HINT_RANGE, "0.00,0.80,0.01,suffix:m"), "set_falloff", "get_falloff");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_material", "get_material");
	ADD_SIGNAL(MethodInfo("shelf_changed"));
}

void CaveShelf::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
		changed();
	}
}

void CaveShelf::changed() {
	if (is_inside_tree()) {
		emit_signal("shelf_changed");
	}
}

void CaveShelf::set_stroke(const PackedVector3Array &points, const PackedVector3Array &normals) {
	stroke_points = points;
	stroke_normals = normals;
	changed();
}

void CaveShelf::set_stroke_points(const PackedVector3Array &value) {
	stroke_points = value;
	changed();
}

PackedVector3Array CaveShelf::get_stroke_points() const { return stroke_points; }

void CaveShelf::set_stroke_normals(const PackedVector3Array &value) {
	stroke_normals = value;
	changed();
}

PackedVector3Array CaveShelf::get_stroke_normals() const { return stroke_normals; }

void CaveShelf::set_dimension(float &dimension, float value, float minimum, float maximum) {
	if (!std::isfinite(value)) {
		return;
	}
	const float accepted = std::clamp(value, minimum, maximum);
	if (accepted != dimension) {
		dimension = accepted;
		changed();
	}
}

void CaveShelf::set_width(float value) { set_dimension(width, value, 0.45f, 4.0f); }
float CaveShelf::get_width() const { return width; }
void CaveShelf::set_height_offset(float value) { set_dimension(height_offset, value, -4.0f, 4.0f); }
float CaveShelf::get_height_offset() const { return height_offset; }
void CaveShelf::set_protrusion(float value) { set_dimension(protrusion, value, 0.15f, 4.0f); }
float CaveShelf::get_protrusion() const { return protrusion; }
void CaveShelf::set_thickness(float value) { set_dimension(thickness, value, 0.24f, 2.5f); }
float CaveShelf::get_thickness() const { return thickness; }
void CaveShelf::set_falloff(float value) { set_dimension(falloff, value, 0.0f, 0.8f); }
float CaveShelf::get_falloff() const { return falloff; }

void CaveShelf::set_material(const Ref<Material> &value) {
	if (value != material) {
		material = value;
		changed();
	}
}

Ref<Material> CaveShelf::get_material() const { return material; }

void CaveShelf::append_rock_edits(const Transform3D &cave_from_shelf, std::vector<cave::RockEdit> &edits,
		int material_slot) const {
	const real_t determinant = cave_from_shelf.basis.determinant();
	if (!cave_from_shelf.is_finite() || !std::isfinite(determinant) || std::abs(determinant) < 1e-8f ||
			stroke_points.is_empty() || stroke_points.size() != stroke_normals.size()) {
		return;
	}

	std::vector<Anchor> anchors;
	const int64_t point_count = std::min<int64_t>(stroke_points.size(), MAX_STROKE_POINTS);
	anchors.reserve(static_cast<size_t>(point_count));
	for (int64_t index = 0; index < point_count; ++index) {
		const Vector3 point = stroke_points[index];
		const Vector3 source_normal = stroke_normals[index];
		const Vector3 normal = source_normal.normalized();
		if (!point.is_finite() || !normal.is_finite() || normal.is_zero_approx()) {
			return;
		}
		const float length = anchors.empty() ? 0.0f : point.distance_to(anchors.back().point);
		if (!std::isfinite(length)) {
			return;
		}
		if (!anchors.empty() && length < MIN_ANCHOR_SPACING) {
			continue;
		}
		anchors.push_back({point, normal, anchors.empty() ? 0.0f : anchors.back().station + length});
	}
	const float length = anchors.back().station;
	if (!std::isfinite(length)) {
		return;
	}
	const float target_spacing = std::clamp(std::min(width, thickness) * 0.58f, 0.14f, 0.45f);
	const int intervals = static_cast<int>(std::clamp(std::ceil(length / target_spacing), 0.0f, float(MAX_STAMPS - 1)));
	const float spacing = intervals > 0 ? length / intervals : 0.0f;
	const float embed = 0.28f + falloff * 0.60f + thickness * 0.14f;
	const Basis &basis = cave_from_shelf.basis;
	const size_t first_edit = edits.size();
	edits.reserve(first_edit + intervals + 1);
	size_t next_anchor = 1;
	for (int index = 0; index <= intervals; ++index) {
		const float station = index == intervals ? length : index * spacing;
		while (next_anchor + 1 < anchors.size() && anchors[next_anchor].station < station) {
			++next_anchor;
		}
		const Anchor &first = anchors[next_anchor - 1];
		const Anchor &second = anchors[std::min(next_anchor, anchors.size() - 1)];
		const float mix = second.station > first.station ? (station - first.station) / (second.station - first.station) : 0.0f;
		const Vector3 wall = first.point.lerp(second.point, mix);
		Vector3 inward = first.normal.lerp(second.normal, mix).normalized();
		if (inward.is_zero_approx()) {
			inward = first.normal;
		}
		Vector3 along = (second.point - first.point).slide(inward).normalized();
		if (along.is_zero_approx()) {
			const Vector3 support = std::abs(inward.dot(UP)) < 0.9f ? UP : Vector3(1, 0, 0);
			along = support.cross(inward).normalized();
		}
		const Vector3 up = inward.cross(along).normalized();
		const Basis transformed_axes(basis.xform(along), basis.xform(up), basis.xform(inward));

		const float end_blend = std::clamp(std::min(station, length - station) / 0.68f, 0.0f, 1.0f);
		const float organic_variation = 0.96f + 0.04f * std::sin(station * 5.3f + 0.65f);
		const float lip = protrusion * (0.76f + 0.24f * end_blend) * organic_variation;
		const float lobe_width = std::max(width * (0.80f + 0.20f * end_blend), spacing * 1.55f);
		const Vector3 size(lobe_width, thickness * organic_variation, lip + embed);
		cave::RockEdit edit;
		edit.operation = cave::ADD_ROCK;
		edit.shape = cave::ELLIPSOID;
		edit.position = cave_from_shelf.xform(wall + UP * height_offset + inward * ((lip - embed) * 0.5f));
		edit.size = (size * Vector3(transformed_axes.get_column(0).length(), transformed_axes.get_column(1).length(),
				transformed_axes.get_column(2).length())).clampf(0.18f, 24.0f);
		edit.blend = falloff;
		edit.use_orientation = true;
		edit.local_from_cave = transformed_axes.orthonormalized().transposed();
		edit.material_slot = material_slot;
		if (!edit.position.is_finite() || !edit.size.is_finite() || !edit.local_from_cave.is_finite()) {
			edits.resize(first_edit);
			return;
		}
		edits.push_back(std::move(edit));
	}
}

} // namespace godot
