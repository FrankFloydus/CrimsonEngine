// Copyright Francesco Di Blasi 2026 - All Rights Reserved
#include "player_mover.h"

#include "scene/3d/physics/character_body_3d.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/physics_3d/direct_states/physics_direct_space_state_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

#include <array>
#include <limits>

namespace {

constexpr int CONTACT_LIMIT = 8;
constexpr real_t FRACTION_TOLERANCE = 0.0001;

struct Riser {
	Vector3 point;
	Vector3 inward;
	RID collider;
};

real_t capsule_bottom(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_up, Vector3 *r_sole = nullptr) {
	real_t bottom = std::numeric_limits<real_t>::infinity();
	List<uint32_t> owners;
	p_body.get_shape_owners(&owners);
	for (uint32_t owner : owners) {
		if (p_body.is_shape_owner_disabled(owner)) {
			continue;
		}
		const Transform3D pose = p_from * p_body.shape_owner_get_transform(owner);
		for (int shape = 0; shape < p_body.shape_owner_get_shape_count(owner); ++shape) {
			const Ref<CapsuleShape3D> capsule = p_body.shape_owner_get_shape(owner, shape);
			if (capsule.is_null()) {
				return std::numeric_limits<real_t>::infinity();
			}
			const Vector3 local_up = pose.basis.transposed().xform(p_up);
			const real_t radius = capsule->get_radius();
			const real_t segment = MAX(real_t(0), real_t(capsule->get_height()) * real_t(0.5) - radius);
			const real_t extent = local_up.length() * radius + Math::abs(local_up.y) * segment;
			const real_t height = pose.origin.dot(p_up) - extent;
			if (height < bottom) {
				bottom = height;
				if (r_sole != nullptr) {
					*r_sole = pose.origin - p_up * extent;
				}
			}
		}
	}
	return bottom;
}

bool lock_prevents_step(const CharacterBody3D &p_body) {
	return p_body.get_axis_lock(PS3DE::BODY_AXIS_LINEAR_X) ||
			p_body.get_axis_lock(PS3DE::BODY_AXIS_LINEAR_Y) ||
			p_body.get_axis_lock(PS3DE::BODY_AXIS_LINEAR_Z);
}

bool trace_tread(CharacterBody3D &p_body, const Vector3 &p_from, const Vector3 &p_to, PS3DT::RayResult &r_hit) {
	PhysicsDirectSpaceState3D *space = PlayerMover::get_direct_space(p_body);
	if (space == nullptr) {
		return false;
	}
	PS3DT::RayParameters query;
	query.from = p_from;
	query.to = p_to;
	query.collision_mask = p_body.get_collision_mask();
	PlayerMover::set_query_exclusions(p_body, query.exclude);
	return space->intersect_ray(query, r_hit);
}

bool has_capsule_tread(CharacterBody3D &p_body, real_t p_foot, const Vector3 &p_up, const Riser &p_riser, real_t p_height, real_t p_walkable_normal, real_t p_margin) {
	const Vector3 inside = p_riser.point + p_riser.inward * MAX(real_t(0.005), p_margin * 4);
	const real_t distance = p_height + p_margin * 2;
	PS3DT::RayResult hit;
	if (!trace_tread(p_body, inside + p_up * distance, inside - p_up * distance, hit) || hit.rid != p_riser.collider) {
		return false;
	}
	const real_t rise = hit.position.dot(p_up) - p_foot;
	return hit.normal.dot(p_up) >= p_walkable_normal && rise > p_margin && rise <= distance;
}

} // namespace

PhysicsDirectSpaceState3D *PlayerMover::get_direct_space(CharacterBody3D &p_body) {
	const Ref<World3D> world = p_body.get_world_3d();
	return world.is_valid() ? world->get_direct_space_state() : nullptr;
}

void PlayerMover::set_query_exclusions(CharacterBody3D &p_body, HashSet<RID> &r_exclude) {
	List<RID> exceptions;
	PhysicsServer3D::get_singleton()->body_get_collision_exceptions(p_body.get_rid(), &exceptions);
	r_exclude.insert(p_body.get_rid());
	for (const RID &exception : exceptions) {
		r_exclude.insert(exception);
	}
}

bool PlayerMover::_sweep(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_motion, real_t p_margin, PS3DT::MotionResult &r_result) {
	PS3DT::MotionParameters parameters(p_from, p_motion, p_margin);
	parameters.max_collisions = CONTACT_LIMIT;
	parameters.recovery_as_collision = true;
	return PhysicsServer3D::get_singleton()->body_test_motion(p_body.get_rid(), parameters, &r_result);
}

bool PlayerMover::_clears(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_motion, real_t p_margin, PS3DT::MotionResult &r_result) {
	if (!_sweep(p_body, p_from, p_motion, p_margin, r_result)) {
		return true;
	}
	if (r_result.collision_safe_fraction < real_t(1) - FRACTION_TOLERANCE) {
		return false;
	}
	for (int i = 0; i < r_result.collision_count; ++i) {
		if (r_result.collisions[i].normal.dot(p_motion) < -FRACTION_TOLERANCE * p_motion.length()) {
			return false;
		}
	}
	return true;
}

real_t PlayerMover::_find_lift(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_up, const Vector3 &p_motion, real_t p_step_height, real_t p_walkable_normal) {
	const Vector3 planar = p_motion.slide(p_up);
	const real_t margin = MAX(p_body.get_safe_margin(), real_t(0.0001));
	if (p_step_height <= margin || planar.length_squared() <= FRACTION_TOLERANCE * FRACTION_TOLERANCE || lock_prevents_step(p_body)) {
		return 0.0;
	}

	PS3DT::MotionResult result;
	if (!_sweep(p_body, p_from, planar, margin, result)) {
		return 0.0;
	}

	std::array<Riser, CONTACT_LIMIT> risers;
	int riser_count = 0;
	const Vector3 direction = planar.normalized();
	for (int i = 0; i < result.collision_count; ++i) {
		const PS3DT::MotionCollision &contact = result.collisions[i];
		const Vector3 inward = -contact.normal.slide(p_up).normalized();
		if (inward.dot(direction) <= FRACTION_TOLERANCE || contact.normal.dot(p_up) >= p_walkable_normal ||
				!contact.collider.is_valid() || Object::cast_to<CharacterBody3D>(ObjectDB::get_instance(contact.collider_id)) != nullptr) {
			continue;
		}
		risers[riser_count++] = { contact.position, inward, contact.collider };
	}
	if (riser_count == 0) {
		return 0.0;
	}

	real_t lift = p_step_height;
	if (_sweep(p_body, p_from, p_up * lift, margin, result)) {
		lift = CLAMP(result.travel.dot(p_up), real_t(0), p_step_height);
	}
	if (lift <= margin) {
		return 0.0;
	}

	Transform3D raised = p_from;
	raised.origin += p_up * lift;
	if (!_clears(p_body, raised, planar, margin, result)) {
		return 0.0;
	}
	Transform3D ahead = raised;
	ahead.origin += planar;
	if (!_sweep(p_body, ahead, -p_up * (lift + margin * 2), margin, result)) {
		return 0.0;
	}

	const real_t landing_rise = lift + result.travel.dot(p_up);
	const real_t foot = capsule_bottom(p_body, p_from, p_up);
	bool supported = false;
	for (int i = 0; i < result.collision_count && !supported; ++i) {
		const PS3DT::MotionCollision &contact = result.collisions[i];
		const real_t support = contact.normal.dot(p_up);
		if (support <= 0.0) {
			continue;
		}
		for (int j = 0; j < riser_count && !supported; ++j) {
			const Riser &riser = risers[j];
			if (riser.collider == contact.collider) {
				supported = Math::is_finite(foot) ? has_capsule_tread(p_body, foot, p_up, riser, p_step_height, p_walkable_normal, margin) : landing_rise > margin && support >= p_walkable_normal;
			}
		}
	}
	if (!supported || !_clears(p_body, raised, p_motion, margin, result) || !_clears(p_body, p_from, p_up * lift, margin, result)) {
		return 0.0;
	}

	// Use only as much lift as the rounded edge needs, including the pending downward motion.
	real_t minimum = CLAMP(landing_rise + margin * 2 - p_motion.dot(p_up), margin, lift);
	raised.origin = p_from.origin + p_up * minimum;
	if (_clears(p_body, raised, p_motion, margin, result)) {
		return minimum;
	}
	for (int i = 0; i < 7 && lift - minimum > margin; ++i) {
		const real_t midpoint = (minimum + lift) * real_t(0.5);
		raised.origin = p_from.origin + p_up * midpoint;
		if (_clears(p_body, raised, p_motion, margin, result)) {
			lift = midpoint;
		} else {
			minimum = midpoint;
		}
	}
	return lift;
}

real_t PlayerMover::_find_drop(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_up, real_t p_step_height, real_t p_walkable_normal) {
	const real_t margin = MAX(p_body.get_safe_margin(), real_t(0.0001));
	if (p_step_height <= margin || lock_prevents_step(p_body)) {
		return -1.0;
	}

	Vector3 sole;
	const real_t foot = capsule_bottom(p_body, p_from, p_up, &sole);
	if (!Math::is_finite(foot)) {
		return -1.0;
	}

	// Trace below the capsule center, past the previous tread's rounded contact.
	PS3DT::RayResult tread;
	if (!trace_tread(p_body, sole + p_up * margin, sole - p_up * p_step_height, tread)) {
		return -1.0;
	}
	const real_t drop = foot - tread.position.dot(p_up);
	if (tread.normal.dot(p_up) < p_walkable_normal || drop <= margin || drop > p_step_height) {
		return -1.0;
	}

	PS3DT::MotionResult result;
	if (!_sweep(p_body, p_from, -p_up * drop, margin, result)) {
		return drop;
	}
	if (result.travel.slide(p_up).length_squared() > margin * margin) {
		return -1.0;
	}
	for (int i = 0; i < result.collision_count; ++i) {
		if (result.collisions[i].normal.dot(p_up) > 0.0) {
			return CLAMP(-result.travel.dot(p_up), real_t(0), drop);
		}
	}
	return -1.0;
}

Vector3 PlayerMover::_steer(const Vector3 &p_current, const Vector3 &p_target, bool p_on_floor, real_t p_delta) const {
	const real_t desired_speed = p_target.length();
	const real_t speed = p_current.length();
	if (!p_on_floor) {
		if (desired_speed <= CMP_EPSILON || air_control == 0.0) {
			return p_current;
		}
		const Vector3 direction = p_target / desired_speed;
		const real_t headroom = MAX(desired_speed - p_current.dot(direction), real_t(0));
		const real_t change = MIN(acceleration * air_control * p_delta, headroom);
		return (p_current + direction * change).limit_length(MAX(speed, desired_speed));
	}

	Vector3 next = p_current;
	if (desired_speed > CMP_EPSILON) {
		next = next.lerp(p_target * (speed / desired_speed), MIN(ground_friction * p_delta, real_t(1)));
	}
	const real_t adjusted_speed = next.length();
	if (adjusted_speed > desired_speed) {
		const real_t braking = (deceleration + ground_friction * adjusted_speed) * p_delta;
		return next * (MAX(desired_speed, adjusted_speed - braking) / adjusted_speed);
	}
	if (desired_speed > CMP_EPSILON) {
		next = next.move_toward(p_target, acceleration * p_delta);
	}
	return next;
}

bool PlayerMover::is_supported(const CharacterBody3D &p_body) const {
	return p_body.is_on_floor() || (stair_supported && p_body.get_global_position().is_equal_approx(previous_position));
}

real_t PlayerMover::step(CharacterBody3D &p_body, const Vector3 &p_target, bool p_jump, real_t p_delta) {
	const Vector3 up(0, 1, 0);
	const Transform3D from = p_body.get_global_transform();
	const bool repositioned = has_previous_position && !from.origin.is_equal_approx(previous_position);
	const bool previous_stair_support = stair_supported && !repositioned;
	const bool on_floor = p_body.is_on_floor() || previous_stair_support;
	const bool takeoff = p_jump && on_floor && jump_speed > 0.0;
	const real_t gravity = p_body.get_gravity().dot(up) * gravity_scale;
	const real_t rise = takeoff ? jump_speed : simulation_velocity.dot(up) + gravity * p_delta;
	const Vector3 planar = _steer(simulation_velocity.slide(up), p_target.slide(up), on_floor && !takeoff, p_delta);
	const Vector3 velocity = planar + up * rise;
	const bool follow_stairs = on_floor && !repositioned && !takeoff && rise <= 0.0 && max_step_height > 0.0 && !planar.is_zero_approx();
	const real_t floor_snap = p_body.get_floor_snap_length();
	const Vector3 previous_floor_normal = p_body.is_on_floor() ? p_body.get_floor_normal() : up;
	const real_t walkable_normal = Math::cos(p_body.get_floor_max_angle());
	real_t lift = 0.0;

	if (follow_stairs) {
		lift = _find_lift(p_body, from, up, velocity * p_delta, max_step_height, walkable_normal);
		if (lift > 0.0) {
			p_body.set_global_position(from.origin + up * lift);
		}
		p_body.set_floor_snap_length(MAX(floor_snap, max_step_height));
	}

	p_body.set_velocity(velocity);
	p_body.move_and_slide();

	real_t drop = -1.0;
	if (follow_stairs && !p_body.is_on_floor()) {
		if (previous_stair_support) {
			p_body.apply_floor_snap();
		}
		if (lift <= 0.0 && !p_body.is_on_floor()) {
			drop = _find_drop(p_body, p_body.get_global_transform(), up, max_step_height, walkable_normal);
			if (drop > 0.0) {
				p_body.set_global_position(p_body.get_global_position() - up * drop);
				p_body.apply_floor_snap();
			}
		}
	}

	previous_position = p_body.get_global_position();
	has_previous_position = true;
	stair_supported = (lift > 0.0 || drop >= 0.0) && !p_body.is_on_floor();
	simulation_velocity = stair_supported ? p_body.get_velocity().slide(up) : p_body.get_velocity();
	if (!follow_stairs) {
		stair_ascending = false;
		return 0.0;
	}

	p_body.set_floor_snap_length(floor_snap);
	const Vector3 travel = previous_position - from.origin;
	const real_t height_change = travel.dot(up);
	const real_t tolerance = p_body.get_safe_margin() * 2;
	const bool supported = p_body.is_on_floor() || stair_supported;
	const bool was_ascending = stair_ascending;
	const bool rounded_ascent = was_ascending && (previous_stair_support || (p_body.is_on_floor() && previous_floor_normal.distance_squared_to(p_body.get_floor_normal()) > 0.000001));
	stair_ascending = (lift > 0.0 || rounded_ascent) && supported && height_change > CMP_EPSILON;
	const bool stair_drop = drop >= 0.0 || previous_stair_support ||
			travel.dot(previous_floor_normal) < -tolerance * previous_floor_normal.dot(up);
	if (supported && ((stair_ascending && height_change > tolerance) || (!was_ascending && stair_drop && height_change < -tolerance))) {
		return height_change;
	}
	return 0.0;
}
