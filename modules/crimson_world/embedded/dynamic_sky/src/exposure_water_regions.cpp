#include "exposure.hpp"

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <cmath>

namespace dynamic_sky {

void SkyWeatherExposureNative::enter_water_region(Node3D *p_owner) {
	if (p_owner != nullptr && !Engine::get_singleton()->is_editor_hint()) {
		p_owner->add_to_group("dynamic_sky_water_regions");
	}
}

void SkyWeatherExposureNative::update_water_region(Node3D *p_owner, const Ref<Shape3D> &p_shape) {
	if (p_owner == nullptr) {
		return;
	}
	CollisionShape3D *marker = Object::cast_to<CollisionShape3D>(p_owner->get_node_or_null("Region"));
	if (marker != nullptr) {
		marker->set_shape(p_shape);
		marker->set_disabled(true);
	}
	p_owner->update_configuration_warnings();
}

PackedStringArray SkyWeatherExposureNative::water_region_warnings(Node3D *p_owner, const Ref<Shape3D> &p_shape) {
	PackedStringArray warnings;
	if (Object::cast_to<BoxShape3D>(p_shape.ptr()) == nullptr && Object::cast_to<SphereShape3D>(p_shape.ptr()) == nullptr) {
		warnings.append("Assign a BoxShape3D or SphereShape3D footprint for the water surface.");
	} else if (p_owner != nullptr && p_owner->is_inside_tree() && p_owner->get_global_basis().get_column(1).normalized().y < 0.9999) {
		warnings.append("Water regions use horizontal surfaces. Keep rotation around the world Y axis.");
	}
	return warnings;
}

double SkyWeatherExposureNative::water_region_level(Node3D *p_owner, const Ref<Shape3D> &p_shape,
		bool p_enabled, const Vector3 &p_world_position) {
	if (!p_enabled || !p_world_position.is_finite() || p_owner == nullptr || !p_owner->is_inside_tree()) {
		return -Math::INF;
	}
	const Basis basis = p_owner->get_global_basis();
	if (std::abs(basis.determinant()) < 0.000001 || basis.get_column(1).normalized().y < 0.9999) {
		return -Math::INF;
	}
	const double surface_y = p_owner->get_global_position().y;
	const Vector3 point = p_owner->to_local(Vector3(p_world_position.x, surface_y, p_world_position.z));
	const BoxShape3D *box = Object::cast_to<BoxShape3D>(p_shape.ptr());
	if (box != nullptr) {
		const Vector3 size = box->get_size();
		return std::abs(point.x) <= size.x * 0.5 && std::abs(point.z) <= size.z * 0.5 ? surface_y : -Math::INF;
	}
	const SphereShape3D *sphere = Object::cast_to<SphereShape3D>(p_shape.ptr());
	if (sphere != nullptr) {
		const double radius = sphere->get_radius();
		if (Vector2(point.x, point.z).length_squared() <= radius * radius) {
			return surface_y;
		}
	}
	return -Math::INF;
}

void DynamicSkyWaterRegion::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DynamicSkyWaterRegion::set_enabled);
	ClassDB::bind_method(D_METHOD("get_enabled"), &DynamicSkyWaterRegion::get_enabled);
	ClassDB::bind_method(D_METHOD("set_region", "shape"), &DynamicSkyWaterRegion::set_region);
	ClassDB::bind_method(D_METHOD("get_region"), &DynamicSkyWaterRegion::get_region);
	ClassDB::bind_method(D_METHOD("get_water_level_at", "world_position"), &DynamicSkyWaterRegion::get_water_level_at);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "region", PROPERTY_HINT_RESOURCE_TYPE, "Shape3D"), "set_region", "get_region");
}

void DynamicSkyWaterRegion::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
			SkyWeatherExposureNative::enter_water_region(this);
			break;
		case NOTIFICATION_READY:
			SkyWeatherExposureNative::update_water_region(this, region);
			break;
	}
}

void DynamicSkyWaterRegion::set_region(const Ref<Shape3D> &p_value) {
	region = p_value;
	if (is_node_ready()) {
		SkyWeatherExposureNative::update_water_region(this, region);
	}
}

double DynamicSkyWaterRegion::get_water_level_at(const Vector3 &p_world_position) {
	return SkyWeatherExposureNative::water_region_level(this, region, enabled, p_world_position);
}

PackedStringArray DynamicSkyWaterRegion::_get_configuration_warnings() const {
	return SkyWeatherExposureNative::water_region_warnings(const_cast<DynamicSkyWaterRegion *>(this), region);
}

} // namespace dynamic_sky
