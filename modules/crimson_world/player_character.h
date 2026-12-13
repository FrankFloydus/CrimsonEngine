// Copyright Francesco Di Blasi 2026 - All Rights Reserved
#pragma once

#include "player_mover.h"

#include "scene/3d/physics/character_body_3d.h"

class Camera3D;
class CapsuleShape3D;
class CollisionShape3D;

class PlayerCharacter : public CharacterBody3D {
	GDCLASS(PlayerCharacter, CharacterBody3D);

	PlayerMover mover;
	NodePath collision_path = NodePath("CollisionShape3D");
	NodePath look_path = NodePath("Look");
	NodePath camera_path = NodePath("Look/Camera3D");
	ObjectID collision_id;
	ObjectID look_id;
	ObjectID camera_id;
	Ref<CapsuleShape3D> standing_shape;
	Ref<CapsuleShape3D> live_capsule;
	Transform3D standing_collision;
	Vector3 camera_base_position;
	real_t standing_eye_height = 0.0;
	real_t eye_start_height = 0.0;
	real_t eye_target_height = 0.0;
	real_t eye_elapsed = 0.0;
	real_t stair_offset = 0.0;
	real_t stair_velocity = 0.0;

	real_t move_speed = 6.0;
	real_t playtest_speed_scale = 1.0;
	real_t slow_walk_scale = 0.5;
	real_t mouse_sensitivity = 0.002;
	real_t pitch_limit = 89.0;
	real_t crouched_height = 1.1;
	real_t crouched_eye_height = 0.95;
	real_t crouch_transition_time = 0.2;
	real_t stair_smoothing_time = 0.1;
	bool capture_pointer_on_start = true;
	bool owns_mouse_capture = false;
	bool playtest_input_blocked = false;
	bool jump_requested = false;
	bool crouch_requested = false;
	bool crouched = false;
	bool stand_pending = false;

	void _ready_player();
	void _physics_tick(real_t p_delta);
	void _change_mouse_capture(bool p_capture);
	bool _can_stand();
	void _set_stance(CollisionShape3D &p_collision, Node3D &p_look, bool p_crouch);
	void _advance_eye(Node3D &p_look, const Camera3D &p_camera, real_t p_delta);
	void _advance_stair_camera(Camera3D &p_camera, real_t p_step, real_t p_delta);

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void unhandled_input(const Ref<InputEvent> &p_event) override;

public:
	void set_collision_path(const NodePath &p_path);
	NodePath get_collision_path() const { return collision_path; }
	void set_look_path(const NodePath &p_path);
	NodePath get_look_path() const { return look_path; }
	void set_camera_path(const NodePath &p_path);
	NodePath get_camera_path() const { return camera_path; }

	void set_move_speed(real_t p_value) { move_speed = CLAMP(p_value, real_t(0), real_t(1000)); }
	real_t get_move_speed() const { return move_speed; }
	void set_playtest_speed_scale(real_t p_value) { playtest_speed_scale = CLAMP(p_value, real_t(0.25), real_t(16)); }
	real_t get_playtest_speed_scale() const { return playtest_speed_scale; }
	void set_playtest_input_blocked(bool p_blocked);
	void set_slow_walk_scale(real_t p_value) { slow_walk_scale = CLAMP(p_value, real_t(0), real_t(1)); }
	real_t get_slow_walk_scale() const { return slow_walk_scale; }
	void set_acceleration(real_t p_value) { mover.acceleration = CLAMP(p_value, real_t(0), real_t(1000)); }
	real_t get_acceleration() const { return mover.acceleration; }
	void set_deceleration(real_t p_value) { mover.deceleration = CLAMP(p_value, real_t(0), real_t(1000)); }
	real_t get_deceleration() const { return mover.deceleration; }
	void set_ground_friction(real_t p_value) { mover.ground_friction = CLAMP(p_value, real_t(0), real_t(100)); }
	real_t get_ground_friction() const { return mover.ground_friction; }
	void set_air_control(real_t p_value) { mover.air_control = CLAMP(p_value, real_t(0), real_t(1)); }
	real_t get_air_control() const { return mover.air_control; }
	void set_gravity_scale(real_t p_value) { mover.gravity_scale = CLAMP(p_value, real_t(0), real_t(10)); }
	real_t get_gravity_scale() const { return mover.gravity_scale; }
	void set_jump_speed(real_t p_value) { mover.jump_speed = CLAMP(p_value, real_t(0), real_t(1000)); }
	real_t get_jump_speed() const { return mover.jump_speed; }
	void set_max_step_height(real_t p_value) { mover.max_step_height = CLAMP(p_value, real_t(0), real_t(1)); }
	real_t get_max_step_height() const { return mover.max_step_height; }
	void set_stair_smoothing_time(real_t p_value) { stair_smoothing_time = CLAMP(p_value, real_t(0), real_t(1)); }
	real_t get_stair_smoothing_time() const { return stair_smoothing_time; }
	void set_mouse_sensitivity(real_t p_value) { mouse_sensitivity = CLAMP(p_value, real_t(0), real_t(1)); }
	real_t get_mouse_sensitivity() const { return mouse_sensitivity; }
	void set_pitch_limit(real_t p_value) { pitch_limit = CLAMP(p_value, real_t(1), real_t(89.9)); }
	real_t get_pitch_limit() const { return pitch_limit; }
	void set_capture_pointer_on_start(bool p_enable) { capture_pointer_on_start = p_enable; }
	bool get_capture_pointer_on_start() const { return capture_pointer_on_start; }
	void set_crouched_height(real_t p_value) { crouched_height = CLAMP(p_value, real_t(0.1), real_t(3)); }
	real_t get_crouched_height() const { return crouched_height; }
	void set_crouched_eye_height(real_t p_value) { crouched_eye_height = CLAMP(p_value, real_t(0.1), real_t(3)); }
	real_t get_crouched_eye_height() const { return crouched_eye_height; }
	void set_crouch_transition_time(real_t p_value) { crouch_transition_time = CLAMP(p_value, real_t(0), real_t(1)); }
	real_t get_crouch_transition_time() const { return crouch_transition_time; }
	bool is_crouched() const { return crouched; }
	bool has_movement_support() const { return mover.is_supported(*this); }

	PackedStringArray get_configuration_warnings() const override;
};
