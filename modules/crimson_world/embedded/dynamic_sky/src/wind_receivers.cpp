#include "weather_receivers.hpp"

#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/physics_direct_body_state3d.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/physics_server3d.hpp>
#include <godot_cpp/classes/rigid_body3d.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

using namespace godot;

namespace receiver {

Camera3D *camera_override(Node *p_owner) {
	auto *camera = Object::cast_to<Camera3D>(p_owner->get("camera_override"));
	return camera && camera->is_inside_tree() ? camera : nullptr;
}

Camera3D *viewport_camera(Node *p_owner) {
	auto *viewport = p_owner->get_viewport();
	return viewport ? viewport->get_camera_3d() : nullptr;
}

TypedArray<RID> camera_exclusions(Camera3D *p_camera) {
	TypedArray<RID> excluded;
	for (Node *ancestor = p_camera; ancestor != nullptr; ancestor = ancestor->get_parent()) {
		if (auto *collision = Object::cast_to<CollisionObject3D>(ancestor)) {
			excluded.append(collision->get_rid());
		}
	}
	return excluded;
}

bool blocked(Node3D *p_context, Vector3 p_from, Vector3 p_to, uint32_t p_mask,
		const TypedArray<RID> &p_excluded, bool p_hit_from_inside) {
	const Ref<World3D> world = p_context->get_world_3d();
	auto *space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	if (!space) {
		return false;
	}
	const Ref<PhysicsRayQueryParameters3D> ray = PhysicsRayQueryParameters3D::create(p_from, p_to, p_mask, p_excluded);
	ray->set_hit_from_inside(p_hit_from_inside);
	return !space->intersect_ray(ray).is_empty();
}

void write_shader(const Ref<ShaderMaterial> &p_material, const StringName &p_key, const Variant &p_value) {
	if (p_material.is_valid() && p_material->get_shader_parameter(p_key) != p_value) {
		p_material->set_shader_parameter(p_key, p_value);
	}
}

} // namespace receiver

void SkyWindSourceNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("resolve", "context", "explicit_sky", "cached_sky"), &SkyWindSourceNative::resolve);
}

Node3D *SkyWindSourceNative::resolve(Node3D *p_context, Object *p_explicit, Object *p_cached) {
	if (!p_context || !p_context->is_inside_tree()) {
		return nullptr;
	}
	const Ref<World3D> world = p_context->get_world_3d();
	const auto in_world = [&world](Object *p_object) -> Node3D * {
		auto *node = Object::cast_to<Node3D>(p_object);
		return node && node->is_inside_tree() && node->get_world_3d() == world ? node : nullptr;
	};
	if (p_explicit) {
		return in_world(p_explicit);
	}
	if (auto *cached = in_world(p_cached)) {
		return cached;
	}
	const Array candidates = p_context->get_tree()->get_nodes_in_group("dynamic_sky_worlds");
	for (int64_t index = 0; index < candidates.size(); ++index) {
		if (auto *candidate = in_world(candidates[index])) {
			return candidate;
		}
	}
	return nullptr;
}

void SkyFoliageWindNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta"), &SkyFoliageWindNative::advance);
	ClassDB::bind_method(D_METHOD("clear", "owner"), &SkyFoliageWindNative::clear);
}

void SkyFoliageWindNative::advance(Node3D *p_owner, double p_delta) {
	auto *geometry = Object::cast_to<GeometryInstance3D>(p_owner->get_parent());
	if (!geometry) {
		return;
	}
	Object *previous = ObjectDB::get_instance(sky_id);
	Node3D *sky = SkyWindSourceNative::resolve(p_owner, p_owner->get("sky_rig"), previous);
	sky_id = receiver::id(sky);
	const Ref<Resource> source_settings = sky ? Ref<Resource>(sky->get("wind_settings")) : Ref<Resource>();
	const double sample_period = source_settings.is_valid() ? double(source_settings->get("directional_source_update_period")) : 0.0;
	Vector3 velocity = applied_velocity;
	sample_remaining -= p_delta;
	if (!sky || (source_settings.is_valid() && !bool(source_settings->get("directional_source_enabled")))) {
		sample_remaining = 0.0;
		velocity = Vector3();
	} else if (sky != previous || sample_remaining <= 0.0 || sample_period == 0.0) {
		sample_remaining = sample_period;
		velocity = sky->call("get_directional_wind_at", p_owner->get_global_position());
	}
	const Vector4 settings(p_owner->get("root_height"), p_owner->get("flexible_height"),
			p_owner->get("bend_per_wind_speed"), p_owner->get("flutter"));
	if (!settings.is_equal_approx(applied_settings)) {
		geometry->set_instance_shader_parameter("dynamic_sky_foliage_settings", settings);
		applied_settings = settings;
	}
	if (!velocity.is_equal_approx(applied_velocity)) {
		geometry->set_instance_shader_parameter("dynamic_sky_wind_velocity", velocity);
		applied_velocity = velocity;
	}
}

void SkyFoliageWindNative::clear(Node3D *p_owner) {
	if (auto *geometry = Object::cast_to<GeometryInstance3D>(p_owner->get_parent())) {
		geometry->set_instance_shader_parameter("dynamic_sky_wind_velocity", Variant());
		geometry->set_instance_shader_parameter("dynamic_sky_foliage_settings", Variant());
	}
	applied_velocity = Vector3();
	applied_settings = Vector4();
	sample_remaining = 0.0;
}

void SkyRigidBodyWindNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta"), &SkyRigidBodyWindNative::advance);
}

void SkyRigidBodyWindNative::advance(Node3D *p_owner, double p_delta) {
	constexpr double AIR_DENSITY = 1.225;
	auto *body = Object::cast_to<RigidBody3D>(p_owner->get_parent());
	const double drag_area = MAX(double(p_owner->get("drag_coefficient")), 0.0) *
			MAX(double(p_owner->get("exposed_area")), 0.0) *
			Math::clamp(double(p_owner->get("exposure")), 0.0, 1.0);
	if (!body || body->is_freeze_enabled() || drag_area <= 0.0) {
		return;
	}
	Node3D *sky = SkyWindSourceNative::resolve(p_owner, p_owner->get("sky_rig"), ObjectDB::get_instance(sky_id));
	sky_id = receiver::id(sky);
	if (!sky) {
		return;
	}

	const Vector3 origin = p_owner->get_global_position();
	const RID body_rid = body->get_rid();
	Vector3 wind = sky->call("get_wind_at", origin);
	const uint32_t shelter_mask = p_owner->get("shelter_mask");
	if (shelter_mask && !wind.is_zero_approx()) {
		TypedArray<RID> excluded;
		excluded.append(body_rid);
		const Vector3 upwind = origin - wind.normalized() * double(p_owner->get("shelter_distance"));
		if (receiver::blocked(p_owner, origin, upwind, shelter_mask, excluded, false)) {
			wind = Vector3();
		}
	}

	auto *state = PhysicsServer3D::get_singleton()->body_get_direct_state(body_rid);
	if (!state) {
		return;
	}
	const Vector3 offset = origin - state->get_transform().origin;
	const Vector3 relative_air = wind - state->get_velocity_at_local_position(offset);
	const double speed = relative_air.length();
	if (speed < 0.001) {
		return;
	}

	// Average quadratic drag over this tick, using the inverse mass at the force point.
	const double force_per_speed = 0.5 * AIR_DENSITY * drag_area * speed;
	const Vector3 leverage = (offset - state->get_center_of_mass()).cross(relative_air / speed);
	const double inverse_mass_at_point = state->get_inverse_mass() + leverage.dot(state->get_inverse_inertia_tensor().xform(leverage));
	const double effective_drag = force_per_speed / (1.0 + force_per_speed * inverse_mass_at_point * p_delta);
	body->apply_force(relative_air * effective_drag, offset);
}

void SkyWindShakeNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("sample", "owner", "delta"), &SkyWindShakeNative::sample);
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta"), &SkyWindShakeNative::advance);
	ClassDB::bind_method(D_METHOD("reset"), &SkyWindShakeNative::reset);
}

void SkyWindShakeNative::sample(Node3D *p_owner, double p_delta) {
	const Ref<Resource> settings = p_owner->get("settings");
	if (settings.is_null()) {
		target_strength = 0.0;
		return;
	}
	auto *camera = receiver::camera_override(p_owner);
	if (!camera) {
		camera = Object::cast_to<Camera3D>(p_owner->get_parent());
	}
	if (!camera || !camera->is_inside_tree()) {
		camera = receiver::viewport_camera(p_owner);
	}
	if (camera && camera->get_world_3d() != p_owner->get_world_3d()) {
		camera = nullptr;
	}
	if (receiver::id(camera) != camera_id) {
		reset();
		camera_id = receiver::id(camera);
	}
	if (!camera) {
		target_strength = 0.0;
		return;
	}

	Node3D *sky = SkyWindSourceNative::resolve(p_owner, p_owner->get("sky_rig"), ObjectDB::get_instance(sky_id));
	sky_id = receiver::id(sky);
	const Vector3 point = camera->get_global_position();
	const Vector3 wind = sky ? Vector3(sky->call("get_wind_at", point)) : Vector3();
	probe_remaining -= p_delta;
	if (probe_remaining <= 0.0) {
		openness = 1.0;
		const uint32_t mask = settings->get("shelter_mask");
		if (mask) {
			const TypedArray<RID> excluded = receiver::camera_exclusions(camera);
			const Vector3 roof = point + Vector3(0, 1, 0) * double(settings->get("roof_probe_distance"));
			const Vector3 upwind = point - wind.normalized() * double(settings->get("upwind_probe_distance"));
			if (receiver::blocked(p_owner, point, roof, mask, excluded, true) ||
					(!wind.is_zero_approx() && receiver::blocked(p_owner, point, upwind, mask, excluded, true))) {
				openness = 0.0;
			}
		}
		probe_remaining = MAX(double(settings->get("shelter_sample_interval")), 0.05);
	}
	const double start = settings->get("start_wind_speed");
	const double full = MAX(double(settings->get("full_wind_speed")), start + 0.01);
	target_strength = Math::smoothstep(start, full, double(wind.length())) * openness;
}

void SkyWindShakeNative::advance(Node3D *p_owner, double p_delta) {
	const Ref<Resource> settings = p_owner->get("settings");
	auto *camera = receiver::object<Camera3D>(camera_id);
	if (settings.is_null() || !camera) {
		reset();
		return;
	}
	remove_offset();
	const double rate = MAX(double(settings->get("response_rate")), 0.1);
	strength = Math::lerp(strength, target_strength, 1.0 - Math::exp(-rate * p_delta));
	time += p_delta * MAX(double(settings->get("frequency_hz")), 0.01) * Math::TAU;
	time = Math::fposmod(time, Math::TAU * 100.0);
	const Vector2 broad(Math::sin(time), Math::sin(time * 1.13 + 1.6));
	const Vector2 flutter(Math::sin(time * 2.31 + 0.7), Math::sin(time * 2.07 + 2.3));
	const Vector2 maximum_offset = settings->get("maximum_offset_meters");
	applied_offset = (broad * 0.72 + flutter * 0.28) * maximum_offset * strength;
	camera->set_h_offset(camera->get_h_offset() + applied_offset.x);
	camera->set_v_offset(camera->get_v_offset() + applied_offset.y);
}

void SkyWindShakeNative::remove_offset() {
	if (auto *camera = receiver::object<Camera3D>(camera_id)) {
		camera->set_h_offset(camera->get_h_offset() - applied_offset.x);
		camera->set_v_offset(camera->get_v_offset() - applied_offset.y);
	}
	applied_offset = Vector2();
}

void SkyWindShakeNative::reset() {
	remove_offset();
	strength = 0.0;
	target_strength = 0.0;
	probe_remaining = 0.0;
}

#define BIND_WIND_PROPERTY(m_class, m_type, m_name, m_hint, m_options) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_options), "set_" #m_name, "get_" #m_name)

void DynamicSkyFoliageWind::_bind_methods() {
	BIND_WIND_PROPERTY(DynamicSkyFoliageWind, OBJECT, sky_rig, PROPERTY_HINT_NODE_TYPE, "DynamicSky");
	BIND_WIND_PROPERTY(DynamicSkyFoliageWind, FLOAT, root_height, PROPERTY_HINT_RANGE, "-20.0,20.0,0.01,or_greater,or_less,suffix:m");
	BIND_WIND_PROPERTY(DynamicSkyFoliageWind, FLOAT, flexible_height, PROPERTY_HINT_RANGE, "0.01,30.0,0.01,or_greater,suffix:m");
	BIND_WIND_PROPERTY(DynamicSkyFoliageWind, FLOAT, bend_per_wind_speed, PROPERTY_HINT_RANGE, "0.0,0.2,0.001,or_greater");
	BIND_WIND_PROPERTY(DynamicSkyFoliageWind, FLOAT, flutter, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
}

void DynamicSkyFoliageWind::_ready() {
	driver.instantiate();
	set_process(!Engine::get_singleton()->is_editor_hint());
}

void DynamicSkyFoliageWind::_process(double p_delta) {
	driver->advance(this, p_delta);
}

void DynamicSkyFoliageWind::_exit_tree() {
	if (driver.is_valid() && !Engine::get_singleton()->is_editor_hint()) {
		driver->clear(this);
	}
}

PackedStringArray DynamicSkyFoliageWind::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (!Object::cast_to<GeometryInstance3D>(get_parent())) {
		warnings.append("Place Foliage Wind directly under a MeshInstance3D or MultiMeshInstance3D.");
	}
	return warnings;
}

void DynamicSkyRigidBodyWind::_bind_methods() {
	BIND_WIND_PROPERTY(DynamicSkyRigidBodyWind, OBJECT, sky_rig, PROPERTY_HINT_NODE_TYPE, "DynamicSky");
	BIND_WIND_PROPERTY(DynamicSkyRigidBodyWind, FLOAT, exposed_area, PROPERTY_HINT_RANGE, String::utf8("0.0,40.0,0.01,or_greater,suffix:m²"));
	BIND_WIND_PROPERTY(DynamicSkyRigidBodyWind, FLOAT, drag_coefficient, PROPERTY_HINT_RANGE, "0.0,3.0,0.01,or_greater");
	BIND_WIND_PROPERTY(DynamicSkyRigidBodyWind, FLOAT, exposure, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ADD_GROUP("Shelter", "");
	BIND_WIND_PROPERTY(DynamicSkyRigidBodyWind, INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_WIND_PROPERTY(DynamicSkyRigidBodyWind, FLOAT, shelter_distance, PROPERTY_HINT_RANGE, "0.1,40.0,0.1,or_greater,suffix:m");
}

void DynamicSkyRigidBodyWind::_ready() {
	driver.instantiate();
	set_physics_process(!Engine::get_singleton()->is_editor_hint());
}

void DynamicSkyRigidBodyWind::_physics_process(double p_delta) {
	driver->advance(this, p_delta);
}

PackedStringArray DynamicSkyRigidBodyWind::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (!Object::cast_to<RigidBody3D>(get_parent())) {
		warnings.append("Place Wind Receiver directly under the RigidBody3D it should move.");
	}
	return warnings;
}

void DynamicSkyWindCameraShake::_bind_methods() {
	BIND_WIND_PROPERTY(DynamicSkyWindCameraShake, BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_WIND_PROPERTY(DynamicSkyWindCameraShake, OBJECT, camera_override, PROPERTY_HINT_NODE_TYPE, "Camera3D");
	BIND_WIND_PROPERTY(DynamicSkyWindCameraShake, OBJECT, sky_rig, PROPERTY_HINT_NODE_TYPE, "DynamicSky");
	BIND_WIND_PROPERTY(DynamicSkyWindCameraShake, OBJECT, settings, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyWindShakeSettings");
	ClassDB::bind_method(D_METHOD("_reset_motion"), &DynamicSkyWindCameraShake::reset_motion);
}

#undef BIND_WIND_PROPERTY

void DynamicSkyWindCameraShake::_ready() {
	driver.instantiate();
	set_process_priority(100);
	update_processing();
}

void DynamicSkyWindCameraShake::set_enabled(bool p_value) {
	enabled = p_value;
	if (is_node_ready()) {
		update_processing();
		if (!enabled) {
			reset_motion();
		}
	}
}

void DynamicSkyWindCameraShake::set_settings(const Ref<DynamicSkyWindShakeSettings> &p_value) {
	settings = p_value;
	update_configuration_warnings();
}

void DynamicSkyWindCameraShake::update_processing() {
	const bool active = enabled && !Engine::get_singleton()->is_editor_hint();
	set_physics_process(active);
	set_process(active);
}

void DynamicSkyWindCameraShake::reset_motion() {
	if (driver.is_valid()) {
		driver->reset();
	}
}

void DynamicSkyWindCameraShake::_physics_process(double p_delta) {
	driver->sample(this, p_delta);
}

void DynamicSkyWindCameraShake::_process(double p_delta) {
	driver->advance(this, p_delta);
}

void DynamicSkyWindCameraShake::_exit_tree() {
	reset_motion();
}

PackedStringArray DynamicSkyWindCameraShake::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (settings.is_null()) {
		warnings.append("Assign Wind Shake Settings to author the camera response.");
	}
	return warnings;
}

void register_weather_receiver_types() {
	ClassDB::register_class<SkyWindSourceNative>();
	ClassDB::register_class<SkyFoliageWindNative>();
	ClassDB::register_class<SkyRigidBodyWindNative>();
	ClassDB::register_class<SkyWindShakeNative>();
	ClassDB::register_class<SkyWindDebrisNative>();
	ClassDB::register_class<SkyScreenWeatherNative>();
	ClassDB::register_class<DynamicSkyFoliageWind>();
	ClassDB::register_class<DynamicSkyRigidBodyWind>();
	ClassDB::register_class<DynamicSkyWindCameraShake>();
	ClassDB::register_class<DynamicSkyWindDebris>();
	ClassDB::register_class<DynamicSkyScreenWeather>();
}

} // namespace dynamic_sky
