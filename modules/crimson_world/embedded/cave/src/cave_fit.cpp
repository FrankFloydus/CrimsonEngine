#include "cave_fit.h"

#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {
constexpr real_t MIN_DIMENSION = 0.05f;
const Vector3 min_dimensions(MIN_DIMENSION, MIN_DIMENSION, MIN_DIMENSION);
} // namespace

void CaveFit::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_dimensions", "dimensions"), &CaveFit::set_dimensions);
	ClassDB::bind_method(D_METHOD("get_dimensions"), &CaveFit::get_dimensions);
	ClassDB::bind_method(D_METHOD("set_padding", "padding"), &CaveFit::set_padding);
	ClassDB::bind_method(D_METHOD("get_padding"), &CaveFit::get_padding);
	ClassDB::bind_method(D_METHOD("set_falloff", "falloff"), &CaveFit::set_falloff);
	ClassDB::bind_method(D_METHOD("get_falloff"), &CaveFit::get_falloff);
	ClassDB::bind_method(D_METHOD("get_clearance_size"), &CaveFit::get_clearance_size);
	ClassDB::bind_method(D_METHOD("get_preview_mesh"), &CaveFit::get_preview_mesh);

	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "dimensions", PROPERTY_HINT_RANGE, "0.05,64.0,0.05,or_greater,suffix:m"),
			"set_dimensions", "get_dimensions");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "padding", PROPERTY_HINT_RANGE, "0.0,8.0,0.05,or_greater,suffix:m"),
			"set_padding", "get_padding");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "falloff", PROPERTY_HINT_RANGE, "0.0,1.5,0.01,suffix:m"),
			"set_falloff", "get_falloff");
	ADD_SIGNAL(MethodInfo("fit_changed"));
}

void CaveFit::_notification(int what) {
	if (what == NOTIFICATION_READY) {
		set_notify_transform(true);
	} else if (what == NOTIFICATION_TRANSFORM_CHANGED && is_node_ready()) {
		changed(false);
	}
}

void CaveFit::set_dimensions(const Vector3 &value) {
	if (!value.is_finite()) {
		return;
	}
	const Vector3 next = value.max(min_dimensions);
	if (dimensions != next) {
		dimensions = next;
		changed(true);
	}
}

Vector3 CaveFit::get_dimensions() const { return dimensions; }

void CaveFit::set_padding(const Vector3 &value) {
	if (!value.is_finite()) {
		return;
	}
	const Vector3 next = value.max(Vector3());
	if (padding != next) {
		padding = next;
		changed(true);
	}
}

Vector3 CaveFit::get_padding() const { return padding; }

void CaveFit::set_falloff(float value) {
	if (!std::isfinite(value)) {
		return;
	}
	const float next = std::clamp(value, 0.0f, 1.5f);
	if (falloff != next) {
		falloff = next;
		changed(false);
	}
}

float CaveFit::get_falloff() const { return falloff; }

Vector3 CaveFit::get_clearance_size() const {
	return dimensions + padding * 2.0f;
}

Ref<Mesh> CaveFit::get_preview_mesh() const {
	if (preview_mesh.is_null()) {
		preview_mesh.instantiate();
		preview_mesh->set_size(get_clearance_size());
	}
	return preview_mesh;
}

cave::RockEdit CaveFit::get_rock_edit(const Transform3D &cave_from_fit) const {
	cave::RockEdit edit;
	edit.operation = cave::CARVE;
	edit.shape = cave::DOORWAY;
	edit.doorway_form = cave::SQUARE;
	edit.position = cave_from_fit.origin;
	edit.blend = falloff;
	edit.use_orientation = true;

	const Basis &basis = cave_from_fit.basis;
	const Basis rotation = std::abs(basis.determinant()) > 1e-10f ? basis.orthonormalized() : Basis();
	edit.local_from_cave = rotation.transposed();
	const Basis local_axes = edit.local_from_cave * basis;
	const Vector3 size = get_clearance_size();
	// Enclose the transformed asset even if nested nonuniform scales shear its local box.
	edit.size = (
			local_axes.get_column(0).abs() * size.x +
			local_axes.get_column(1).abs() * size.y +
			local_axes.get_column(2).abs() * size.z).max(min_dimensions);
	return edit;
}

void CaveFit::changed(bool geometry) {
	if (geometry && preview_mesh.is_valid()) {
		preview_mesh->set_size(get_clearance_size());
	}
	if (is_inside_tree()) {
		if (geometry) {
			update_gizmos();
		}
		emit_signal("fit_changed");
	}
}

} // namespace godot

