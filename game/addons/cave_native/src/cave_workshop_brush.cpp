#include "cave_workshop_brush.h"

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

constexpr real_t min_size = 0.12f;
constexpr real_t max_size = 72.0f;
constexpr real_t min_profile_scale = 0.02f;
constexpr real_t max_profile_scale = 3.0f;
constexpr real_t max_profile_offset = 2.0f;
constexpr int64_t max_sections = 32;

struct Station {
	Vector3 ring;
	Vector2 center;
};

} // namespace

CaveWorkshopBrush::CaveWorkshopBrush() {
	sections.append(Vector3(0.25f, 1.0f, 1.0f));
	sections.append(Vector3(0.5f, 1.0f, 1.0f));
	sections.append(Vector3(0.75f, 1.0f, 1.0f));
	centers.resize(sections.size());
}

void CaveWorkshopBrush::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_cutter"), &CaveWorkshopBrush::is_cutter);
	ClassDB::bind_method(D_METHOD("set_shape", "shape"), &CaveWorkshopBrush::set_shape);
	ClassDB::bind_method(D_METHOD("get_shape"), &CaveWorkshopBrush::get_shape);
	ClassDB::bind_method(D_METHOD("set_size", "size"), &CaveWorkshopBrush::set_size);
	ClassDB::bind_method(D_METHOD("get_size"), &CaveWorkshopBrush::get_size);
	ClassDB::bind_method(D_METHOD("set_softness", "softness"), &CaveWorkshopBrush::set_softness);
	ClassDB::bind_method(D_METHOD("get_softness"), &CaveWorkshopBrush::get_softness);
	ClassDB::bind_method(D_METHOD("set_sections", "sections"), &CaveWorkshopBrush::set_sections);
	ClassDB::bind_method(D_METHOD("get_sections"), &CaveWorkshopBrush::get_sections);
	ClassDB::bind_method(D_METHOD("set_centers", "centers"), &CaveWorkshopBrush::set_centers);
	ClassDB::bind_method(D_METHOD("get_centers"), &CaveWorkshopBrush::get_centers);
	ClassDB::bind_method(D_METHOD("set_profile", "sections", "centers"), &CaveWorkshopBrush::set_profile);
	ClassDB::bind_method(D_METHOD("get_profile_radii", "height_fraction"), &CaveWorkshopBrush::get_profile_radii);
	ClassDB::bind_method(D_METHOD("get_profile_center", "height_fraction"), &CaveWorkshopBrush::get_profile_center);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", PROPERTY_HINT_ENUM, "Sphere,Box,Cylinder"), "set_shape", "get_shape");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "size", PROPERTY_HINT_RANGE, "0.12,72,0.05,suffix:m"), "set_size", "get_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "softness", PROPERTY_HINT_RANGE, "0,4,0.05,suffix:m"),
			"set_softness", "get_softness");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "sections", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE),
			"set_sections", "get_sections");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR2_ARRAY, "centers", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE),
			"set_centers", "get_centers");
	ADD_SIGNAL(MethodInfo("brush_changed"));

	BIND_ENUM_CONSTANT(SPHERE);
	BIND_ENUM_CONSTANT(BOX);
	BIND_ENUM_CONSTANT(CYLINDER);
}

void CaveWorkshopBrush::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_notify_transform(true);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
		changed(false);
	}
}

void CaveWorkshopBrush::changed(bool geometry) {
	if (!is_inside_tree()) {
		return;
	}
	if (geometry) {
		update_gizmos();
	}
	emit_signal("brush_changed");
}

void CaveWorkshopBrush::set_shape(int value) {
	const int next = std::clamp(value, int(SPHERE), int(CYLINDER));
	if (shape != next) {
		shape = next;
		changed(true);
	}
}

void CaveWorkshopBrush::set_size(const Vector3 &value) {
	if (!value.is_finite()) {
		return;
	}
	const Vector3 next = value.clampf(min_size, max_size);
	if (size != next) {
		size = next;
		changed(true);
	}
}

void CaveWorkshopBrush::set_softness(double value) {
	if (!std::isfinite(value)) {
		return;
	}
	const double next = std::clamp(value, 0.0, 4.0);
	if (softness != next) {
		softness = next;
		changed(false);
	}
}

void CaveWorkshopBrush::set_sections(const PackedVector3Array &value) {
	set_profile(value, centers);
}

void CaveWorkshopBrush::set_centers(const PackedVector2Array &value) {
	set_profile(sections, value);
}

void CaveWorkshopBrush::set_profile(const PackedVector3Array &p_sections, const PackedVector2Array &p_centers) {
	std::vector<Station> ordered;
	const int64_t count = std::min(p_sections.size(), max_sections);
	ordered.reserve(count);
	for (int64_t i = 0; i < count; ++i) {
		const Vector3 key = p_sections[i];
		if (!key.is_finite()) {
			continue;
		}
		Vector2 center = i < p_centers.size() ? p_centers[i] : Vector2();
		center = center.is_finite() ? center.clampf(-max_profile_offset, max_profile_offset) : Vector2();
		ordered.push_back({Vector3(std::clamp(key.x, real_t(0), real_t(1)),
								   std::clamp(key.y, min_profile_scale, max_profile_scale),
								   std::clamp(key.z, min_profile_scale, max_profile_scale)), center});
	}
	std::stable_sort(ordered.begin(), ordered.end(), [](const Station &a, const Station &b) { return a.ring.x < b.ring.x; });
	PackedVector3Array next_sections;
	PackedVector2Array next_centers;
	for (const Station &station : ordered) {
		const int64_t last = next_sections.size() - 1;
		if (last >= 0 && Math::is_equal_approx(next_sections[last].x, station.ring.x)) {
			next_sections.set(last, station.ring);
			next_centers.set(last, station.center);
		} else {
			next_sections.append(station.ring);
			next_centers.append(station.center);
		}
	}
	if (sections != next_sections || centers != next_centers) {
		sections = next_sections;
		centers = next_centers;
		changed(true);
	}
}

std::pair<Vector2, Vector2> CaveWorkshopBrush::profile_at(real_t t) const {
	const int64_t count = sections.size();
	if (count == 0) {
		return {Vector2(1, 1), Vector2()};
	}
	const auto radii = [&](int64_t i) { return Vector2(sections[i].y, sections[i].z); };
	if (t <= sections[0].x) {
		return {radii(0), centers[0]};
	}
	for (int64_t i = 1; i < count; ++i) {
		if (t <= sections[i].x) {
			const real_t fraction = (t - sections[i - 1].x) / (sections[i].x - sections[i - 1].x);
			return {radii(i - 1).lerp(radii(i), fraction), centers[i - 1].lerp(centers[i], fraction)};
		}
	}
	return {radii(count - 1), centers[count - 1]};
}

Vector2 CaveWorkshopBrush::get_profile_radii(double t) const {
	const real_t clamped = real_t(std::clamp(t, 0.0, 1.0));
	const real_t y = clamped * 2.0f - 1.0f;
	const real_t radial = shape == SPHERE ? std::sqrt(std::max(real_t(0), 1.0f - y * y)) : real_t(1);
	return Vector2(size.x, size.z) * profile_at(clamped).first * (radial * 0.5f);
}

Vector2 CaveWorkshopBrush::get_profile_center(double t) const {
	return Vector2(size.x, size.z) * profile_at(real_t(std::clamp(t, 0.0, 1.0))).second * 0.5f;
}

cave::RockEdit CaveWorkshopBrush::get_rock_edit(const Transform3D &cave_from_brush) const {
	cave::RockEdit edit;
	edit.operation = is_cutter() ? cave::CARVE : cave::ADD_ROCK;
	constexpr int shapes[] = {cave::WORKSHOP_SPHERE, cave::WORKSHOP_BOX, cave::WORKSHOP_CYLINDER};
	edit.shape = shapes[shape];
	edit.position = cave_from_brush.origin;
	const Basis &basis = cave_from_brush.basis;
	const Vector3 scale(basis.get_column(0).length(), basis.get_column(1).length(), basis.get_column(2).length());
	edit.size = (size * scale).max(Vector3(0.001f, 0.001f, 0.001f));
	edit.use_orientation = true;
	if (basis.is_finite() && std::abs(basis.determinant()) > 1e-9f) {
		edit.local_from_cave = basis.orthonormalized().transposed();
	}
	edit.blend = static_cast<float>(softness);
	edit.editor_owner = get_instance_id();
	edit.workshop_sections.reserve(sections.size());
	edit.workshop_centers.reserve(centers.size());
	for (int64_t i = 0; i < sections.size(); ++i) {
		edit.workshop_sections.push_back(sections[i]);
		edit.workshop_centers.push_back(centers[i]);
	}
	return edit;
}

} // namespace godot
