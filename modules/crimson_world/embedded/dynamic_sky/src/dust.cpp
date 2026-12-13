#include "dust.hpp"

#include "airborne.hpp"

#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <array>
#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double DEFAULT_WIND_VELOCITY = 14.0;

std::array<GPUParticles3D *, 2> source_dust_layers(const Node3D *source) {
	return { Object::cast_to<GPUParticles3D>(source->get_node_or_null(NodePath("DustCards"))),
		Object::cast_to<GPUParticles3D>(source->get_node_or_null(NodePath("DustSpots"))) };
}

void set_legacy_density(GPUParticles3D *particles, double amount) {
	if (!particles) {
		return;
	}
	if (!Math::is_equal_approx(double(particles->get_amount_ratio()), amount)) {
		particles->set_amount_ratio(amount);
		const Ref<ShaderMaterial> optics = particles->get_material_override();
		if (optics.is_valid()) {
			optics->set_shader_parameter("weather_weight", Math::smoothstep(0.0, 0.30, amount));
		}
	}
	const bool active = amount > 0.001;
	if (particles->is_emitting() != active) {
		particles->set_emitting(active);
	}
}

} // namespace

void SkySourceDustNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("apply_dust", "dust", "wind", "camera", "shelter", "sun_elevation", "ambient_radiance",
			"nominal_wind_speed", "collision_mask", "particle_alpha", "night_billow_opacity", "particle_tint",
			"sprite_sizes", "wind_velocity", "velocity_randomization", "time_scale"), &SkySourceDustNative::apply_dust,
			DEFVAL(0.60), DEFVAL(0.35), DEFVAL(Color(1, 1, 1, 1)), DEFVAL(Vector2(1, 1)), DEFVAL(DEFAULT_WIND_VELOCITY), DEFVAL(1.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("bind_roof", "box_from_world", "half_size"), &SkySourceDustNative::bind_roof);
	ClassDB::bind_method(D_METHOD("stop"), &SkySourceDustNative::stop);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("source_wind_fraction", "speed"), &SkyAirborneNative::source_wind_fraction);
	ClassDB::bind_method(D_METHOD("set_density_scale", "scale"), &SkySourceDustNative::set_density_scale);
	ClassDB::bind_method(D_METHOD("get_density_scale"), &SkySourceDustNative::get_density_scale);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "density_scale", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_density_scale", "get_density_scale");
}

void SkySourceDustNative::_ready() {
	set_physics_process(false);
}

void SkySourceDustNative::apply_dust(double dust, Vector2 wind, Camera3D *camera, double shelter, double sun_elevation,
		Color ambient_radiance, double nominal_wind_speed, uint32_t mask, double particle_alpha,
		double night_billow_opacity, Color tint, Vector2 sprite_sizes, double wind_velocity, double velocity_randomization,
		double time_scale) {
	const double uncovered = roof_mask ? 1.0 : 1.0 - Math::clamp(shelter, 0.0, 1.0);
	const double rate = Math::clamp(Math::inverse_lerp(0.30, 1.0, dust), 0.0, 1.0) * density_scale;
	if (!camera || rate * uncovered <= 0.001) {
		stop();
		return;
	}
	const auto layers = source_dust_layers(this);
	const Transform3D view = camera->get_camera_transform();
	if (cache.is_null()) {
		cache.instantiate();
		for (auto *particles : layers) {
			const Ref<ShaderMaterial> motion = particles ? Ref<ShaderMaterial>(particles->get_process_material()) : Ref<ShaderMaterial>();
			if (motion.is_valid()) {
				motion->set_shader_parameter("path_cache", cache->get_texture());
			}
		}
	}
	const uint32_t next_mask = camera->get_world_3d() == get_world_3d() ? mask : 0;
	if (camera_id != ObjectID(camera->get_instance_id()) || collision_mask != next_mask ||
			view.origin.distance_squared_to(camera_position) > 400.0) {
		reset_observer(camera);
	}
	camera_position = view.origin;
	forward = -view.basis.get_column(2);
	const double sampled_speed = wind.length();
	const double nominal_speed = nominal_wind_speed >= 0.0 ? nominal_wind_speed : sampled_speed;
	const double strength = SkyAirborneNative::source_wind_fraction(nominal_speed);
	const double gust_ratio = nominal_speed > 0.00001 ? sampled_speed / nominal_speed : 1.0;
	const double gust_scale = Math::min(gust_ratio * gust_ratio, 2.0);
	Vector3 direction = Vector3(wind.x, 0.0, wind.y).normalized();
	if (direction == Vector3()) {
		direction = velocity.normalized();
	}
	velocity = direction * (wind_velocity * strength * strength);
	randomness = Math::lerp(0.95, 0.20, strength) * velocity_randomization;
	origin = camera_position + forward * 0.5 - velocity * 0.3;
	collision_mask = next_mask;
	const double daylight = Math::smoothstep(-0.16, 0.32, sun_elevation);
	const Vector3 radiance(ambient_radiance.r, ambient_radiance.g, ambient_radiance.b);
	for (int index = 0; index < int(layers.size()); ++index) {
		auto *particles = layers[index];
		if (!particles) {
			continue;
		}
		// Move culling bounds with the observer. The cached trajectories stay in world coordinates.
		particles->set_global_position(camera_position);
		particles->set_amount_ratio(rate);
		if (!Math::is_equal_approx(particles->get_speed_scale(), time_scale)) {
			particles->set_speed_scale(time_scale);
		}
		const Ref<ShaderMaterial> motion = particles->get_process_material();
		const Ref<ShaderMaterial> optics = particles->get_material_override();
		if (motion.is_valid()) {
			motion->set_shader_parameter("camera_position", camera_position);
			motion->set_shader_parameter("spawn_origin", origin);
			motion->set_shader_parameter("gust_speed_scale", gust_scale);
		}
		if (optics.is_valid()) {
			optics->set_shader_parameter("dust_radiance", radiance);
			optics->set_shader_parameter("exposure", daylight);
			optics->set_shader_parameter("shelter", 1.0 - uncovered);
			optics->set_shader_parameter("dust_particle_alpha", particle_alpha);
			optics->set_shader_parameter("night_billow_opacity", night_billow_opacity);
			optics->set_shader_parameter("particle_tint", tint);
			optics->set_shader_parameter("draw_size_scale", sprite_sizes[index]);
		}
	}
	set_physics_process(true);
}

void SkySourceDustNative::bind_roof(const Transform3D &box_from_world, Vector3 half_size) {
	roof_mask = half_size.x > 0.0;
	for (auto *particles : source_dust_layers(this)) {
		const Ref<ShaderMaterial> optics = particles ? Ref<ShaderMaterial>(particles->get_material_override()) : Ref<ShaderMaterial>();
		if (optics.is_valid()) {
			optics->set_shader_parameter("roof_from_world", box_from_world);
			optics->set_shader_parameter("roof_half_size", half_size);
		}
	}
}

void SkySourceDustNative::stop() {
	camera_id = ObjectID();
	set_emitting(false);
}

void SkySourceDustNative::_physics_process(double delta) {
	if (!ObjectDB::get_instance(camera_id) || cache.is_null()) {
		set_emitting(false);
		return;
	}
	auto *space = collision_mask != 0 ? get_world_3d()->get_direct_space_state() : nullptr;
	cache->update(delta, space, origin, forward, velocity, randomness, collision_mask, excluded);
	const int path_count = cache->get_path_count();
	if (path_count != bound_paths) {
		bound_paths = path_count;
		for (auto *particles : source_dust_layers(this)) {
			const Ref<ShaderMaterial> motion = particles ? Ref<ShaderMaterial>(particles->get_process_material()) : Ref<ShaderMaterial>();
			if (motion.is_valid()) {
				motion->set_shader_parameter("path_count", bound_paths);
			}
		}
	}
	if (bound_paths > 0) {
		set_emitting(true);
	}
}

void SkySourceDustNative::reset_observer(Camera3D *camera) {
	set_emitting(false);
	cache->reset();
	camera_id = ObjectID(camera->get_instance_id());
	bound_paths = 0;
	excluded.clear();
	for (Node *node = camera; node; node = node->get_parent()) {
		if (const auto *body = Object::cast_to<CollisionObject3D>(node)) {
			excluded.push_back(body->get_rid());
		}
	}
	for (auto *particles : source_dust_layers(this)) {
		if (particles) {
			particles->restart();
		}
	}
}

void SkySourceDustNative::set_emitting(bool active) {
	if (!active) {
		set_physics_process(false);
	}
	for (auto *particles : source_dust_layers(this)) {
		if (particles) {
			if (particles->is_emitting() != active) {
				particles->set_emitting(active);
			}
			particles->set_visible(active);
		}
	}
}

void SkySandstormNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("apply_dust", "dust", "wind", "camera", "ground_height", "shelter", "sun_elevation",
			"use_surface_collision", "ambient_radiance", "particle_alpha", "night_billow_opacity", "particle_tint",
			"sprite_sizes", "velocity_randomization", "time_scale"), &SkySandstormNative::apply_dust,
			DEFVAL(0.7), DEFVAL(false), DEFVAL(Color(0.3413, 0.2471, 0.1626)), DEFVAL(0.60), DEFVAL(0.35),
			DEFVAL(Color(1, 1, 1, 1)), DEFVAL(Vector2(1, 1)), DEFVAL(1.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("set_density_scale", "scale"), &SkySandstormNative::set_density_scale);
	ClassDB::bind_method(D_METHOD("get_density_scale"), &SkySandstormNative::get_density_scale);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "density_scale", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_density_scale", "get_density_scale");
}

void SkySandstormNative::apply_dust(double dust, Vector2 wind, Camera3D *camera, double ground_height, double shelter,
		double sun_elevation, bool surface_collision, Color ambient_radiance, double particle_alpha,
		double night_billow_opacity, Color tint, Vector2 sprite_sizes, double randomness, double time_scale) {
	auto *grains = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("SuspendedGrains")));
	auto *saltation = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("GroundSaltation")));
	auto *billows = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("GustBillows")));
	if (!grains || !saltation || !billows) {
		return;
	}
	const double density = Math::clamp(dust, 0.0, 1.0) * density_scale * (1.0 - Math::clamp(shelter, 0.0, 1.0));
	if (!camera || density <= 0.001) {
		for (auto *particles : { grains, saltation, billows }) {
			set_legacy_density(particles, 0.0);
		}
		return;
	}
	const Vector3 position = camera->get_global_position();
	const Vector3 ground(position.x, ground_height, position.z);
	grains->set_global_position(position);
	saltation->set_global_position(ground);
	billows->set_global_position(ground + Vector3(0, 1.12, 0));
	const double speed = wind.length();
	const double strength = Math::smoothstep(3.0, 16.0, speed);
	const double exposure = Math::smoothstep(-0.16, 0.32, sun_elevation);
	if (surface_collision != uses_surface_collision) {
		const Ref<ShaderMaterial> motion = saltation->get_process_material();
		if (motion.is_valid()) {
			motion->set_shader_parameter("surface_collision", surface_collision);
		}
		uses_surface_collision = surface_collision;
	}
	const bool optical_weather_changed = !wind.is_equal_approx(last_wind) || !Math::is_equal_approx(exposure, last_exposure);
	for (auto *particles : { grains, saltation, billows }) {
		const Ref<ShaderMaterial> motion = particles->get_process_material();
		const Ref<ShaderMaterial> optics = particles->get_material_override();
		if (!Math::is_equal_approx(particles->get_speed_scale(), time_scale)) {
			particles->set_speed_scale(time_scale);
		}
		if (motion.is_valid()) {
			if (optical_weather_changed) {
				motion->set_shader_parameter("wind", wind);
			}
			motion->set_shader_parameter("velocity_randomization", randomness);
		}
		if (optics.is_valid()) {
			if (optical_weather_changed) {
				optics->set_shader_parameter("wind", wind);
				optics->set_shader_parameter("exposure", exposure);
			}
			optics->set_shader_parameter("dust_particle_alpha", particle_alpha);
			optics->set_shader_parameter("particle_tint", tint);
			optics->set_shader_parameter("draw_size_scale", particles == billows ? sprite_sizes.x : sprite_sizes.y);
		}
	}
	last_wind = wind;
	last_exposure = exposure;
	const Ref<ShaderMaterial> billow_optics = billows->get_material_override();
	if (billow_optics.is_valid()) {
		billow_optics->set_shader_parameter("dust_radiance", Vector3(ambient_radiance.r, ambient_radiance.g, ambient_radiance.b));
		billow_optics->set_shader_parameter("night_billow_opacity", night_billow_opacity);
	}
	set_legacy_density(grains, std::pow(density, 0.77) * Math::lerp(0.43, 1.0, strength));
	set_legacy_density(saltation, density * strength);
	set_legacy_density(billows, Math::smoothstep(0.15, 0.78, density) * Math::smoothstep(5.0, 15.0, speed));
}

void register_dust_types() {
	ClassDB::register_class<SkySourceDustNative>();
	ClassDB::register_class<SkySandstormNative>();
	ClassDB::register_class<DynamicSkySandstormParticles>();
}

} // namespace dynamic_sky
