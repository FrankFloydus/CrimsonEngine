#include "rain_runoff.hpp"

#include "weather_receivers.hpp"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double WEATHER_SAMPLE_PERIOD = 0.15;
constexpr double COLLISION_SAMPLE_SPACING = 0.22;
constexpr int MAX_COLLISION_SAMPLES = 128;
constexpr size_t COLLISION_TRACES_PER_TICK = 4;
constexpr double MAX_DROPS_PER_TICK = 16.0;
constexpr double CONTACT_LIFT = 0.004;
constexpr uint32_t EMIT_FLAGS = GPUParticles3D::EMIT_FLAG_POSITION | GPUParticles3D::EMIT_FLAG_CUSTOM;
constexpr uint32_t IMPACT_FLAGS = GPUParticles3D::EMIT_FLAG_POSITION | GPUParticles3D::EMIT_FLAG_ROTATION_SCALE;
const Color WHITE(1.0, 1.0, 1.0, 1.0);
const Color BLACK(0.0, 0.0, 0.0, 1.0);

} // namespace

void SkyRainRunoffNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "owner"), &SkyRainRunoffNative::setup);
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta"), &SkyRainRunoffNative::advance);
	ClassDB::bind_method(D_METHOD("invalidate_cache"), &SkyRainRunoffNative::invalidate_cache);
	ClassDB::bind_method(D_METHOD("set_sprite_scale", "scale"), &SkyRainRunoffNative::set_sprite_scale);
}

void SkyRainRunoffNative::setup(Path3D *p_owner) {
	random.instantiate();
	drops_id = receiver::id(p_owner->get_node_or_null(NodePath("Drops")));
	splashes_id = receiver::id(p_owner->get_node_or_null(NodePath("RainSplashes")));
	if (auto *drops = receiver::object<GPUParticles3D>(drops_id)) {
		const Ref<ShaderMaterial> material = drops->get_process_material();
		if (material.is_valid()) {
			fall_settings = material->get_shader_parameter("fall_settings");
			set_sprite_scale(p_owner->get("drop_sprite_scale"));
		}
	}
}

void SkyRainRunoffNative::advance(Path3D *p_owner, double p_delta) {
	elapsed += p_delta;
	emit_due_impacts();
	update_runoff(p_owner, p_delta);

	const double rate = runoff * double(p_owner->get("drop_rate_per_meter")) + wetness * double(p_owner->get("wet_drop_rate_per_meter"));
	auto *camera = receiver::viewport_camera(p_owner);
	auto *drops = receiver::object<GPUParticles3D>(drops_id);
	if (rate <= 0.001 || !drops || !camera ||
			camera->get_global_position().distance_to(p_owner->get_global_position()) > double(p_owner->get("cull_distance"))) {
		spawn_credit = 0.0;
		return;
	}
	if (cache_dirty || !cached_transform.is_equal_approx(p_owner->get_global_transform()) ||
			cached_collision_mask != uint32_t(p_owner->get("collision_mask")) ||
			cached_fall_distance != double(p_owner->get("maximum_fall_distance")) ||
			cached_collision_head_start != double(p_owner->get("collision_head_start"))) {
		rebuild_sample_points(p_owner);
	}
	sample_contacts(p_owner);
	if (contacts.empty()) {
		return;
	}
	spawn_credit = MIN(spawn_credit + rate * path_length * p_delta, MAX_DROPS_PER_TICK);
	const int spawn_count = int(Math::floor(spawn_credit));
	spawn_credit -= spawn_count;
	const double splash_frequency = p_owner->get("splash_frequency");
	for (int index = 0; index < spawn_count; ++index) {
		const double along = random->randf() * double(contacts.size() - 1);
		const size_t sample = size_t(Math::round(along));
		const Vector3 origin = sample_drop_origin(along, sample);
		const Color contact = contacts[sample];
		const double water_level = get_water_level_at(origin);
		if (origin.y <= water_level) {
			continue;
		}
		const bool can_splash = contact.b > 0.01 && contact.r > water_level;
		Color stop = contact;
		if (Math::is_finite(water_level) && !can_splash) {
			stop.r = water_level;
			stop.b = 1.0;
		}
		drops->emit_particle(Transform3D(Basis(), origin), Vector3(), WHITE, stop, EMIT_FLAGS);
		if (can_splash && random->randf() < splash_frequency) {
			schedule_impact(origin, contact, drops->get_lifetime());
		}
	}
}

void SkyRainRunoffNative::set_sprite_scale(double p_scale) {
	if (auto *drops = receiver::object<GPUParticles3D>(drops_id)) {
		receiver::write_shader(Ref<ShaderMaterial>(drops->get_process_material()), "sprite_scale", p_scale);
	}
}

void SkyRainRunoffNative::update_runoff(Path3D *p_owner, double p_delta) {
	weather_sample_left -= p_delta;
	if (weather_sample_left <= 0.0) {
		weather_sample_left = WEATHER_SAMPLE_PERIOD;
		Node3D *sky = SkyWindSourceNative::resolve(p_owner, p_owner->get("sky_override"), ObjectDB::get_instance(sky_id));
		sky_id = receiver::id(sky);
		rain = 0.0;
		wetness = 0.0;
		if (sky && !bool(sky->call("is_space_mode"))) {
			const Dictionary weather = sky->call("get_weather_at", p_owner->get_global_position());
			rain = weather.get(StringName("rain"), 0.0);
			Object *surface = p_owner->get("wet_surface");
			if (surface && Ref<World3D>(surface->call("get_surface_world")) == p_owner->get_world_3d()) {
				wetness = Vector3(surface->call("get_accumulation")).x;
			}
		}
	}
	const double rate = rain > runoff ? 3.0 : 1.0 / MAX(double(p_owner->get("drain_seconds")), 0.1);
	runoff = Math::move_toward(runoff, rain, p_delta * rate);
}

Vector3 SkyRainRunoffNative::sample_drop_origin(double p_along, size_t p_nearest) const {
	const size_t lower = size_t(Math::floor(p_along));
	const size_t upper = size_t(Math::ceil(p_along));
	// Interpolate only on a shared receiver. A ledge keeps the cached sample it hits.
	if (contacts[lower].is_equal_approx(contacts[upper])) {
		return samples[lower].lerp(samples[upper], p_along - double(lower));
	}
	return samples[p_nearest];
}

void SkyRainRunoffNative::schedule_impact(Vector3 p_origin, Color p_contact, double p_lifetime) {
	const double distance = p_origin.y - p_contact.r;
	const double initial_speed = fall_settings.x;
	const double gravity = fall_settings.y;
	const double terminal_speed = fall_settings.z;
	if (distance <= 0.0 || gravity <= 0.0 || terminal_speed <= 0.0) {
		return;
	}
	const double acceleration_time = (terminal_speed - initial_speed) / gravity;
	const double acceleration_distance = (initial_speed + terminal_speed) * 0.5 * acceleration_time;
	const double flight_time = distance < acceleration_distance
			? (Math::sqrt(initial_speed * initial_speed + 2.0 * gravity * distance) - initial_speed) / gravity
			: acceleration_time + (distance - acceleration_distance) / terminal_speed;
	if (flight_time > p_lifetime) {
		return;
	}
	const Vector3 normal = Vector3(p_contact.g, p_contact.b, p_contact.a).normalized();
	const Vector3 tangent = normal.cross(Vector3(0.0, 0.0, 1.0)).normalized();
	const Vector3 position = Vector3(p_origin.x, p_contact.r, p_origin.z) + normal * CONTACT_LIFT;
	pending_impacts.push_back({ elapsed + flight_time, Transform3D(Basis(tangent, normal, tangent.cross(normal)), position) });
}

void SkyRainRunoffNative::emit_due_impacts() {
	auto *splashes = receiver::object<GPUParticles3D>(splashes_id);
	for (size_t count = pending_impacts.size(); count > 0; --count) {
		const size_t index = count - 1;
		const Impact &impact = pending_impacts[index];
		if (impact.time > elapsed) {
			continue;
		}
		const Vector3 receiver = impact.transform.origin - impact.transform.basis.get_column(1) * CONTACT_LIFT;
		if (splashes && receiver.y > get_water_level_at(receiver)) {
			splashes->emit_particle(impact.transform, Vector3(), WHITE, BLACK, IMPACT_FLAGS);
		}
		pending_impacts.erase(pending_impacts.begin() + index);
	}
}

double SkyRainRunoffNative::get_water_level_at(Vector3 p_point) const {
	auto *sky = receiver::object<Node3D>(sky_id);
	auto *exposure = sky ? sky->get_node_or_null(NodePath("WeatherExposure")) : nullptr;
	return exposure ? double(exposure->call("get_water_level_at", p_point)) : -Math::INF;
}

void SkyRainRunoffNative::rebuild_sample_points(Path3D *p_owner) {
	cache_dirty = false;
	cached_transform = p_owner->get_global_transform();
	cached_collision_mask = p_owner->get("collision_mask");
	cached_fall_distance = p_owner->get("maximum_fall_distance");
	cached_collision_head_start = p_owner->get("collision_head_start");
	samples.clear();
	contacts.clear();
	path_length = 0.0;
	const Ref<Curve3D> curve = p_owner->get_curve();
	if (curve.is_null() || curve->get_point_count() < 2) {
		return;
	}
	const double local_length = curve->get_baked_length();
	if (Math::is_zero_approx(local_length)) {
		return;
	}
	const int intervals = Math::clamp(int(Math::ceil(local_length / COLLISION_SAMPLE_SPACING)), 1, MAX_COLLISION_SAMPLES - 1);
	samples.reserve(intervals + 1);
	contacts.reserve(intervals + 1);
	for (int index = 0; index <= intervals; ++index) {
		const Vector3 point = p_owner->to_global(curve->sample_baked(local_length * double(index) / intervals));
		if (!samples.empty()) {
			path_length += point.distance_to(samples.back());
		}
		samples.push_back(point);
	}
}

void SkyRainRunoffNative::sample_contacts(Path3D *p_owner) {
	if (contacts.size() >= samples.size()) {
		return;
	}
	auto *space = p_owner->get_world_3d()->get_direct_space_state();
	const size_t count = MIN(samples.size() - contacts.size(), COLLISION_TRACES_PER_TICK);
	const double head_start = Math::clamp(cached_collision_head_start, 0.0, cached_fall_distance * 0.5);
	const Vector3 up(0.0, 1.0, 0.0);
	for (size_t index = 0; index < count; ++index) {
		const Vector3 point = samples[contacts.size()];
		Color contact(0.0, 0.0, 0.0, 0.0);
		if (space && cached_collision_mask) {
			const Ref<PhysicsRayQueryParameters3D> ray = PhysicsRayQueryParameters3D::create(
					point - up * head_start, point - up * cached_fall_distance, cached_collision_mask);
			const Dictionary hit = space->intersect_ray(ray);
			if (!hit.is_empty()) {
				const Vector3 position = hit["position"];
				const Vector3 normal = hit["normal"];
				contact = Color(position.y, normal.x, normal.y, normal.z);
			}
		}
		contacts.push_back(contact);
	}
}

void DynamicSkyRainRunoff::_bind_methods() {
#define BIND_RUNOFF_VALUE(m_type, m_name, m_hint, m_options) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyRainRunoff::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyRainRunoff::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_options), "set_" #m_name, "get_" #m_name)
	BIND_RUNOFF_VALUE(OBJECT, sky_override, PROPERTY_HINT_NODE_TYPE, "DynamicSky");
	BIND_RUNOFF_VALUE(FLOAT, drop_rate_per_meter, PROPERTY_HINT_RANGE, "0.0,100.0,0.1,or_greater");
	BIND_RUNOFF_VALUE(OBJECT, wet_surface, PROPERTY_HINT_NODE_TYPE, "DynamicSkySurface");
	BIND_RUNOFF_VALUE(FLOAT, wet_drop_rate_per_meter, PROPERTY_HINT_RANGE, "0.0,10.0,0.01,or_greater");
	BIND_RUNOFF_VALUE(FLOAT, drop_sprite_scale, PROPERTY_HINT_RANGE, "0.1,4.0,0.05");
	BIND_RUNOFF_VALUE(FLOAT, splash_frequency, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_RUNOFF_VALUE(FLOAT, drain_seconds, PROPERTY_HINT_RANGE, "0.1,30.0,0.1,suffix:s");
	BIND_RUNOFF_VALUE(INT, collision_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_RUNOFF_VALUE(FLOAT, maximum_fall_distance, PROPERTY_HINT_RANGE, "0.5,12.0,0.1,suffix:m");
	BIND_RUNOFF_VALUE(FLOAT, collision_head_start, PROPERTY_HINT_RANGE, "0.0,1.0,0.005,suffix:m");
	BIND_RUNOFF_VALUE(FLOAT, cull_distance, PROPERTY_HINT_RANGE, "3.0,90.0,0.5,or_greater,suffix:m");
#undef BIND_RUNOFF_VALUE
	ClassDB::bind_method(D_METHOD("_invalidate_cache"), &DynamicSkyRainRunoff::invalidate_cache);
}

void DynamicSkyRainRunoff::_ready() {
	const Callable invalidated = callable_mp(this, &DynamicSkyRainRunoff::invalidate_cache);
	if (!is_connected("curve_changed", invalidated)) {
		connect("curve_changed", invalidated);
	}
	if (driver.is_null()) {
		driver.instantiate();
	}
	driver->setup(this);
	set_physics_process(!Engine::get_singleton()->is_editor_hint());
}

void DynamicSkyRainRunoff::_physics_process(double p_delta) {
	driver->advance(this, p_delta);
}

PackedStringArray DynamicSkyRainRunoff::_get_configuration_warnings() const {
	PackedStringArray warnings;
	const Ref<Curve3D> path = get_curve();
	if (path.is_null() || path->get_point_count() < 2) {
		warnings.append("Draw at least two points along the exposed roof edge.");
	}
	return warnings;
}

void DynamicSkyRainRunoff::invalidate_cache() {
	if (driver.is_valid()) {
		driver->invalidate_cache();
	}
	update_configuration_warnings();
}

void DynamicSkyRainRunoff::set_sky_override(Node3D *p_sky) {
	sky_override = receiver::id(p_sky);
}

Node3D *DynamicSkyRainRunoff::get_sky_override() const {
	return receiver::object<Node3D>(sky_override);
}

void DynamicSkyRainRunoff::set_wet_surface(Node *p_surface) {
	wet_surface = receiver::id(p_surface);
}

Node *DynamicSkyRainRunoff::get_wet_surface() const {
	return receiver::object<Node>(wet_surface);
}

void DynamicSkyRainRunoff::set_drop_sprite_scale(double p_scale) {
	drop_sprite_scale = MAX(p_scale, 0.1);
	if (is_node_ready() && driver.is_valid()) {
		driver->set_sprite_scale(drop_sprite_scale);
	}
}

void register_rain_runoff_types() {
	ClassDB::register_class<SkyRainRunoffNative>();
	ClassDB::register_class<DynamicSkyRainRunoff>();
}

} // namespace dynamic_sky
