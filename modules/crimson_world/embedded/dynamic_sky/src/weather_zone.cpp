#include "spatial_weather.hpp"

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <cmath>
#include <limits>

namespace dynamic_sky {
namespace {
constexpr double POINT_EPSILON_SQUARED = 0.00000001;
constexpr double INFINITE_DISTANCE = std::numeric_limits<double>::infinity();
}

void SkyWeatherZoneNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("invalidate_footprint"), &SkyWeatherZoneNative::invalidate_footprint);
	ClassDB::bind_method(D_METHOD("update_footprint", "zone", "path"), &SkyWeatherZoneNative::update_footprint);
	ClassDB::bind_method(D_METHOD("sample", "zone", "mode", "region", "path", "height_range", "falloff", "world_position"), &SkyWeatherZoneNative::sample);
}

void SkyWeatherZoneNative::invalidate_footprint() {
	footprint_dirty = true;
}

bool SkyWeatherZoneNative::update_footprint(Node3D *zone, Path3D *path) {
	if (!zone || !path || !zone->is_inside_tree() || !path->is_inside_tree()) {
		return false;
	}
	const Ref<Curve3D> curve = path->get_curve();
	if (curve.is_null() || !curve->is_closed() || curve->get_point_count() < 3) {
		return false;
	}
	const Transform3D relative_transform = path->get_parent() == zone && !path->is_set_as_top_level() ?
			path->get_transform() : zone->get_global_transform().affine_inverse() * path->get_global_transform();
	if (footprint_dirty || !relative_transform.is_equal_approx(footprint_transform)) {
		footprint_dirty = false;
		footprint_transform = relative_transform;
		bake_footprint(curve, relative_transform);
	}
	return !footprint.is_empty();
}

void SkyWeatherZoneNative::bake_footprint(const Ref<Curve3D> &curve, const Transform3D &relative_transform) {
	footprint.clear();
	const PackedVector3Array points = curve->tessellate();
	for (int64_t index = 0; index < points.size(); ++index) {
		const Vector3 point = relative_transform.xform(points[index]);
		const Vector2 projected(point.x, point.z);
		if (!projected.is_finite()) {
			footprint.clear();
			return;
		}
		if (footprint.is_empty() || projected.distance_squared_to(footprint[footprint.size() - 1]) > POINT_EPSILON_SQUARED) {
			footprint.push_back(projected);
		}
	}
	if (footprint.size() >= 2 && footprint[0].distance_squared_to(footprint[footprint.size() - 1]) <= POINT_EPSILON_SQUARED) {
		footprint.remove_at(footprint.size() - 1);
	}
	if (footprint.size() < 3 || Geometry2D::get_singleton()->triangulate_polygon(footprint).is_empty() || has_crossing_edges()) {
		footprint.clear();
		return;
	}
	footprint_bounds = Rect2(footprint[0], Vector2());
	for (int64_t index = 1; index < footprint.size(); ++index) {
		footprint_bounds.expand_to(footprint[index]);
	}
}

bool SkyWeatherZoneNative::has_crossing_edges() const {
	Geometry2D *geometry = Geometry2D::get_singleton();
	const int64_t count = footprint.size();
	for (int64_t first = 0; first < count; ++first) {
		const Vector2 a = footprint[first];
		const Vector2 b = footprint[(first + 1) % count];
		const Rect2 first_bounds = Rect2(a, Vector2()).expand(b);
		// Adjacent edges share a vertex by construction.
		const int64_t limit = first == 0 ? count - 1 : count;
		for (int64_t second = first + 2; second < limit; ++second) {
			const Vector2 c = footprint[second];
			const Vector2 d = footprint[(second + 1) % count];
			if (!first_bounds.intersects(Rect2(c, Vector2()).expand(d), true)) {
				continue;
			}
			if (geometry->segment_intersects_segment(a, b, c, d).get_type() != Variant::NIL ||
					geometry->get_closest_point_to_segment(a, c, d).distance_squared_to(a) <= POINT_EPSILON_SQUARED ||
					geometry->get_closest_point_to_segment(b, c, d).distance_squared_to(b) <= POINT_EPSILON_SQUARED ||
					geometry->get_closest_point_to_segment(c, a, b).distance_squared_to(c) <= POINT_EPSILON_SQUARED ||
					geometry->get_closest_point_to_segment(d, a, b).distance_squared_to(d) <= POINT_EPSILON_SQUARED) {
				return true;
			}
		}
	}
	return false;
}

double SkyWeatherZoneNative::distance_outside_spline(Node3D *zone, Path3D *path, const Vector2 &height_range, double falloff, const Vector3 &local_position) {
	if (!height_range.is_finite() || height_range.y <= height_range.x || !update_footprint(zone, path)) {
		return INFINITE_DISTANCE;
	}
	const Vector2 point(local_position.x, local_position.z);
	const Basis basis = zone->get_global_basis();
	const Vector2 horizontal_scale(basis.get_column(0).length(), basis.get_column(2).length());
	const double outside_height = MAX(MAX(height_range.x - local_position.y, local_position.y - height_range.y), real_t(0.0)) *
			basis.get_column(1).length();
	const Vector2 in_bounds = point.clamp(footprint_bounds.position, footprint_bounds.get_end());
	const double bounds_distance_squared = ((point - in_bounds) * horizontal_scale).length_squared() + outside_height * outside_height;
	const double reach = MAX(falloff, 0.0);
	if (bounds_distance_squared > reach * reach) {
		return INFINITE_DISTANCE;
	}
	Geometry2D *geometry = Geometry2D::get_singleton();
	if (geometry->is_point_in_polygon(point, footprint)) {
		return outside_height;
	}

	const Vector2 point_metres = point * horizontal_scale;
	double nearest_squared = INFINITE_DISTANCE;
	Vector2 previous = footprint[footprint.size() - 1] * horizontal_scale;
	for (int64_t index = 0; index < footprint.size(); ++index) {
		const Vector2 current = footprint[index] * horizontal_scale;
		const Vector2 nearest = geometry->get_closest_point_to_segment(point_metres, previous, current);
		nearest_squared = MIN(nearest_squared, double(point_metres.distance_squared_to(nearest)));
		previous = current;
	}
	return std::sqrt(nearest_squared + outside_height * outside_height);
}

double SkyWeatherZoneNative::sample(Node3D *zone, int mode, const Ref<Shape3D> &region, Path3D *path,
		const Vector2 &height_range, double falloff, const Vector3 &world_position) {
	if (!zone || !world_position.is_finite()) {
		return 0.0;
	}
	const Vector3 local_position = zone->to_local(world_position);
	double distance = INFINITE_DISTANCE;
	if (mode == DynamicSkyWeatherZone::SPLINE) {
		distance = distance_outside_spline(zone, path, height_range, falloff, local_position);
	} else if (const auto *box = Object::cast_to<BoxShape3D>(region.ptr())) {
		distance = (local_position.abs() - box->get_size() * 0.5).max(Vector3()).length();
	} else if (const auto *sphere = Object::cast_to<SphereShape3D>(region.ptr())) {
		distance = MAX(0.0, double(local_position.length()) - sphere->get_radius());
	}
	if (distance == 0.0) {
		return 1.0;
	}
	if (!std::isfinite(distance) || falloff <= 0.0 || distance >= falloff) {
		return 0.0;
	}
	return 1.0 - Math::smoothstep(0.0, falloff, distance);
}

DynamicSkyWeatherZone::DynamicSkyWeatherZone() {
	spatial_zone.instantiate();
}

void DynamicSkyWeatherZone::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_weather", "weather"), &DynamicSkyWeatherZone::set_weather);
	ClassDB::bind_method(D_METHOD("get_weather"), &DynamicSkyWeatherZone::get_weather);
	ClassDB::bind_method(D_METHOD("set_climate", "climate"), &DynamicSkyWeatherZone::set_climate);
	ClassDB::bind_method(D_METHOD("get_climate"), &DynamicSkyWeatherZone::get_climate);
	ClassDB::bind_method(D_METHOD("set_region_mode", "mode"), &DynamicSkyWeatherZone::set_region_mode);
	ClassDB::bind_method(D_METHOD("get_region_mode"), &DynamicSkyWeatherZone::get_region_mode);
	ClassDB::bind_method(D_METHOD("set_region", "shape"), &DynamicSkyWeatherZone::set_region);
	ClassDB::bind_method(D_METHOD("get_region"), &DynamicSkyWeatherZone::get_region);
	ClassDB::bind_method(D_METHOD("set_spline_path", "path"), &DynamicSkyWeatherZone::set_spline_path);
	ClassDB::bind_method(D_METHOD("get_spline_path"), &DynamicSkyWeatherZone::get_spline_path);
	ClassDB::bind_method(D_METHOD("set_spline_height_range", "range"), &DynamicSkyWeatherZone::set_spline_height_range);
	ClassDB::bind_method(D_METHOD("get_spline_height_range"), &DynamicSkyWeatherZone::get_spline_height_range);
	ClassDB::bind_method(D_METHOD("set_falloff", "falloff"), &DynamicSkyWeatherZone::set_falloff);
	ClassDB::bind_method(D_METHOD("get_falloff"), &DynamicSkyWeatherZone::get_falloff);
	ClassDB::bind_method(D_METHOD("set_priority", "priority"), &DynamicSkyWeatherZone::set_priority);
	ClassDB::bind_method(D_METHOD("get_priority"), &DynamicSkyWeatherZone::get_priority);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DynamicSkyWeatherZone::set_enabled);
	ClassDB::bind_method(D_METHOD("get_enabled"), &DynamicSkyWeatherZone::get_enabled);
	ClassDB::bind_method(D_METHOD("get_weather_weight", "world_position"), &DynamicSkyWeatherZone::get_weather_weight);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "weather", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWeather"), "set_weather", "get_weather");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "climate", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyClimate"), "set_climate", "get_climate");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "region_mode", PROPERTY_HINT_ENUM, "Shape,Spline"), "set_region_mode", "get_region_mode");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "region", PROPERTY_HINT_RESOURCE_TYPE, "Shape3D"), "set_region", "get_region");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "spline_path", PROPERTY_HINT_NODE_TYPE, "Path3D"), "set_spline_path", "get_spline_path");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "spline_height_range"), "set_spline_height_range", "get_spline_height_range");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "falloff", PROPERTY_HINT_RANGE, "0.0,500.0,0.1,or_greater,suffix:m"), "set_falloff", "get_falloff");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "priority"), "set_priority", "get_priority");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");

	BIND_ENUM_CONSTANT(SHAPE);
	BIND_ENUM_CONSTANT(SPLINE);
}

void DynamicSkyWeatherZone::_notification(int p_what) {
	if (p_what == NOTIFICATION_ENTER_TREE && (!Engine::get_singleton()->is_editor_hint() || climate.is_valid())) {
		add_to_group("dynamic_sky_weather_zones");
	}
}

void DynamicSkyWeatherZone::_validate_property(PropertyInfo &p_property) const {
	if ((p_property.name == StringName("region") && region_mode == SPLINE) ||
			((p_property.name == StringName("spline_path") || p_property.name == StringName("spline_height_range")) && region_mode != SPLINE) ||
			(p_property.name == StringName("climate") && is_class("DynamicSkyRadialStorm"))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyWeatherZone::set_climate(const Ref<DynamicSkyClimate> &p_value) {
	if (climate == p_value) {
		return;
	}
	climate = p_value;
	if (is_inside_tree() && Engine::get_singleton()->is_editor_hint()) {
		if (climate.is_valid()) {
			add_to_group("dynamic_sky_weather_zones");
		} else {
			remove_from_group("dynamic_sky_weather_zones");
		}
	}
}

PackedStringArray DynamicSkyWeatherZone::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (region_mode == SPLINE) {
		if (!spatial_zone->update_footprint(const_cast<DynamicSkyWeatherZone *>(this), get_spline_path())) {
			warnings.push_back("Assign a closed Path3D with at least three points and a simple X/Z footprint.");
		}
		if (!spline_height_range.is_finite() || spline_height_range.y <= spline_height_range.x) {
			warnings.push_back("Set the spline ceiling height above the floor height.");
		}
	} else if (!Object::cast_to<BoxShape3D>(region.ptr()) && !Object::cast_to<SphereShape3D>(region.ptr())) {
		warnings.push_back("Assign a BoxShape3D or SphereShape3D to Region.");
	}
	return warnings;
}

void DynamicSkyWeatherZone::set_region_mode(RegionMode p_mode) {
	region_mode = p_mode;
	notify_property_list_changed();
	update_configuration_warnings();
}

void DynamicSkyWeatherZone::set_region(const Ref<Shape3D> &p_value) {
	region = p_value;
	update_configuration_warnings();
}

void DynamicSkyWeatherZone::set_spline_path(Path3D *p_path) {
	const Callable invalidated = callable_mp(this, &DynamicSkyWeatherZone::invalidate_footprint);
	if (Path3D *old_path = get_spline_path()) {
		old_path->disconnect("curve_changed", invalidated);
		old_path->disconnect("tree_entered", invalidated);
	}
	spline_path_id = p_path ? ObjectID(p_path->get_instance_id()) : ObjectID();
	if (p_path) {
		p_path->connect("curve_changed", invalidated);
		p_path->connect("tree_entered", invalidated);
	}
	invalidate_footprint();
}

Path3D *DynamicSkyWeatherZone::get_spline_path() const {
	return Object::cast_to<Path3D>(ObjectDB::get_instance(spline_path_id));
}

void DynamicSkyWeatherZone::set_spline_height_range(const Vector2 &p_range) {
	spline_height_range = p_range;
	update_configuration_warnings();
}

void DynamicSkyWeatherZone::invalidate_footprint() {
	spatial_zone->invalidate_footprint();
	update_configuration_warnings();
}

double DynamicSkyWeatherZone::get_weather_weight(const Vector3 &p_world_position) const {
	if (!enabled || (weather.is_null() && climate.is_null())) {
		return 0.0;
	}
	return spatial_zone->sample(const_cast<DynamicSkyWeatherZone *>(this), region_mode, region, get_spline_path(),
			spline_height_range, falloff, p_world_position);
}

void register_spatial_weather_types() {
	ClassDB::register_class<SkyWeatherZoneNative>();
	ClassDB::register_class<SkyRadialStormNative>();
	ClassDB::register_class<SkyRadialRayNative>();
	ClassDB::register_class<DynamicSkyWeatherZone>();
	ClassDB::register_class<DynamicSkyRadialStorm>();
	ClassDB::register_class<DynamicSkyRadialStormRayVisual>();
}

} // namespace dynamic_sky
