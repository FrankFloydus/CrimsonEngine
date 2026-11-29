// Copyright Francesco Di Blasi 2026 - All Rights Reserved
#pragma once

#include "core/math/vector3.h"
#include "servers/physics_3d/physics_server_3d_types.h"

class CharacterBody3D;
class PhysicsDirectSpaceState3D;

// Native port of the grounded movement used by CrimsonCarnage's MoverComponent.
class PlayerMover {
	bool stair_supported = false;
	bool stair_ascending = false;
	bool has_previous_position = false;
	Vector3 previous_position;
	Vector3 simulation_velocity;

	static bool _sweep(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_motion, real_t p_margin, PS3DT::MotionResult &r_result);
	static bool _clears(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_motion, real_t p_margin, PS3DT::MotionResult &r_result);
	static real_t _find_lift(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_up, const Vector3 &p_motion, real_t p_step_height, real_t p_walkable_normal);
	static real_t _find_drop(CharacterBody3D &p_body, const Transform3D &p_from, const Vector3 &p_up, real_t p_step_height, real_t p_walkable_normal);
	Vector3 _steer(const Vector3 &p_current, const Vector3 &p_target, bool p_on_floor, real_t p_delta) const;

public:
	real_t acceleration = 40.0;
	real_t deceleration = 40.0;
	real_t ground_friction = 8.0;
	real_t air_control = 0.4;
	real_t gravity_scale = 1.5;
	real_t jump_speed = 6.0;
	real_t max_step_height = 0.3;

	static PhysicsDirectSpaceState3D *get_direct_space(CharacterBody3D &p_body);
	static void set_query_exclusions(CharacterBody3D &p_body, HashSet<RID> &r_exclude);
	bool is_supported(const CharacterBody3D &p_body) const;
	real_t step(CharacterBody3D &p_body, const Vector3 &p_target, bool p_jump, real_t p_delta);
};
