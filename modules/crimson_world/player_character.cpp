// Copyright Francesco Di Blasi 2026 - All Rights Reserved
#include "player_character.h"

#include "core/config/engine.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#include "core/object/class_db.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "servers/physics_3d/direct_states/physics_direct_space_state_3d.h"

void PlayerCharacter::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_collision_path", "path"), &PlayerCharacter::set_collision_path);
	ClassDB::bind_method(D_METHOD("get_collision_path"), &PlayerCharacter::get_collision_path);
	ClassDB::bind_method(D_METHOD("set_look_path", "path"), &PlayerCharacter::set_look_path);
	ClassDB::bind_method(D_METHOD("get_look_path"), &PlayerCharacter::get_look_path);
	ClassDB::bind_method(D_METHOD("set_camera_path", "path"), &PlayerCharacter::set_camera_path);
	ClassDB::bind_method(D_METHOD("get_camera_path"), &PlayerCharacter::get_camera_path);
	ClassDB::bind_method(D_METHOD("set_move_speed", "speed"), &PlayerCharacter::set_move_speed);
	ClassDB::bind_method(D_METHOD("get_move_speed"), &PlayerCharacter::get_move_speed);
	ClassDB::bind_method(D_METHOD("set_slow_walk_scale", "scale"), &PlayerCharacter::set_slow_walk_scale);
	ClassDB::bind_method(D_METHOD("get_slow_walk_scale"), &PlayerCharacter::get_slow_walk_scale);
	ClassDB::bind_method(D_METHOD("set_acceleration", "acceleration"), &PlayerCharacter::set_acceleration);
	ClassDB::bind_method(D_METHOD("get_acceleration"), &PlayerCharacter::get_acceleration);
	ClassDB::bind_method(D_METHOD("set_deceleration", "deceleration"), &PlayerCharacter::set_deceleration);
	ClassDB::bind_method(D_METHOD("get_deceleration"), &PlayerCharacter::get_deceleration);
	ClassDB::bind_method(D_METHOD("set_ground_friction", "friction"), &PlayerCharacter::set_ground_friction);
	ClassDB::bind_method(D_METHOD("get_ground_friction"), &PlayerCharacter::get_ground_friction);
	ClassDB::bind_method(D_METHOD("set_air_control", "control"), &PlayerCharacter::set_air_control);
	ClassDB::bind_method(D_METHOD("get_air_control"), &PlayerCharacter::get_air_control);
	ClassDB::bind_method(D_METHOD("set_gravity_scale", "scale"), &PlayerCharacter::set_gravity_scale);
	ClassDB::bind_method(D_METHOD("get_gravity_scale"), &PlayerCharacter::get_gravity_scale);
	ClassDB::bind_method(D_METHOD("set_jump_speed", "speed"), &PlayerCharacter::set_jump_speed);
	ClassDB::bind_method(D_METHOD("get_jump_speed"), &PlayerCharacter::get_jump_speed);
	ClassDB::bind_method(D_METHOD("set_max_step_height", "height"), &PlayerCharacter::set_max_step_height);
	ClassDB::bind_method(D_METHOD("get_max_step_height"), &PlayerCharacter::get_max_step_height);
	ClassDB::bind_method(D_METHOD("set_stair_smoothing_time", "seconds"), &PlayerCharacter::set_stair_smoothing_time);
	ClassDB::bind_method(D_METHOD("get_stair_smoothing_time"), &PlayerCharacter::get_stair_smoothing_time);
	ClassDB::bind_method(D_METHOD("set_mouse_sensitivity", "sensitivity"), &PlayerCharacter::set_mouse_sensitivity);
	ClassDB::bind_method(D_METHOD("get_mouse_sensitivity"), &PlayerCharacter::get_mouse_sensitivity);
	ClassDB::bind_method(D_METHOD("set_pitch_limit", "degrees"), &PlayerCharacter::set_pitch_limit);
	ClassDB::bind_method(D_METHOD("get_pitch_limit"), &PlayerCharacter::get_pitch_limit);
	ClassDB::bind_method(D_METHOD("set_capture_pointer_on_start", "enabled"), &PlayerCharacter::set_capture_pointer_on_start);
	ClassDB::bind_method(D_METHOD("get_capture_pointer_on_start"), &PlayerCharacter::get_capture_pointer_on_start);
	ClassDB::bind_method(D_METHOD("set_crouched_height", "height"), &PlayerCharacter::set_crouched_height);
	ClassDB::bind_method(D_METHOD("get_crouched_height"), &PlayerCharacter::get_crouched_height);
	ClassDB::bind_method(D_METHOD("set_crouched_eye_height", "height"), &PlayerCharacter::set_crouched_eye_height);
	ClassDB::bind_method(D_METHOD("get_crouched_eye_height"), &PlayerCharacter::get_crouched_eye_height);
	ClassDB::bind_method(D_METHOD("set_crouch_transition_time", "seconds"), &PlayerCharacter::set_crouch_transition_time);
	ClassDB::bind_method(D_METHOD("get_crouch_transition_time"), &PlayerCharacter::get_crouch_transition_time);
	ClassDB::bind_method(D_METHOD("is_crouched"), &PlayerCharacter::is_crouched);

	ADD_GROUP("Player Rig", "");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "collision_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "CollisionShape3D"), "set_collision_path", "get_collision_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "look_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D"), "set_look_path", "get_look_path");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "camera_path", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Camera3D"), "set_camera_path", "get_camera_path");

	ADD_GROUP("Movement", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "move_speed", PROPERTY_HINT_RANGE, "0,1000,0.1,suffix:m/s"), "set_move_speed", "get_move_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "slow_walk_scale", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_slow_walk_scale", "get_slow_walk_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "acceleration", PROPERTY_HINT_RANGE, String::utf8("0,1000,0.1,suffix:m/s²")), "set_acceleration", "get_acceleration");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "deceleration", PROPERTY_HINT_RANGE, String::utf8("0,1000,0.1,suffix:m/s²")), "set_deceleration", "get_deceleration");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ground_friction", PROPERTY_HINT_RANGE, "0,100,0.1,suffix:1/s"), "set_ground_friction", "get_ground_friction");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "air_control", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_air_control", "get_air_control");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gravity_scale", PROPERTY_HINT_RANGE, "0,10,0.01"), "set_gravity_scale", "get_gravity_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "jump_speed", PROPERTY_HINT_RANGE, "0,1000,0.1,suffix:m/s"), "set_jump_speed", "get_jump_speed");

	ADD_GROUP("Stairs", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_step_height", PROPERTY_HINT_RANGE, "0,1,0.01,suffix:m"), "set_max_step_height", "get_max_step_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "stair_smoothing_time", PROPERTY_HINT_RANGE, "0,1,0.01,suffix:s"), "set_stair_smoothing_time", "get_stair_smoothing_time");

	ADD_GROUP("Crouch", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "crouched_height", PROPERTY_HINT_RANGE, "0.1,3,0.01,suffix:m"), "set_crouched_height", "get_crouched_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "crouched_eye_height", PROPERTY_HINT_RANGE, "0.1,3,0.01,suffix:m"), "set_crouched_eye_height", "get_crouched_eye_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "crouch_transition_time", PROPERTY_HINT_RANGE, "0,1,0.01,suffix:s"), "set_crouch_transition_time", "get_crouch_transition_time");

	ADD_GROUP("First Person Look", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mouse_sensitivity", PROPERTY_HINT_RANGE, "0,0.05,0.0001,or_greater,suffix:rad/px"), "set_mouse_sensitivity", "get_mouse_sensitivity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pitch_limit", PROPERTY_HINT_RANGE, "1,89.9,0.1,degrees"), "set_pitch_limit", "get_pitch_limit");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "capture_pointer_on_start"), "set_capture_pointer_on_start", "get_capture_pointer_on_start");
}

void PlayerCharacter::set_collision_path(const NodePath &p_path) {
	collision_path = p_path;
	update_configuration_warnings();
}

void PlayerCharacter::set_look_path(const NodePath &p_path) {
	look_path = p_path;
	update_configuration_warnings();
}

void PlayerCharacter::set_camera_path(const NodePath &p_path) {
	camera_path = p_path;
	update_configuration_warnings();
}

PackedStringArray PlayerCharacter::get_configuration_warnings() const {
	PackedStringArray warnings = CharacterBody3D::get_configuration_warnings();
	const CollisionShape3D *collision = Object::cast_to<CollisionShape3D>(get_node_or_null(collision_path));
	if (collision == nullptr || collision->get_parent() != this || Ref<CapsuleShape3D>(collision->get_shape()).is_null()) {
		warnings.push_back(RTR("Assign a direct child CollisionShape3D with a CapsuleShape3D to Player Rig > Collision Path."));
	}
	const Node3D *look = Object::cast_to<Node3D>(get_node_or_null(look_path));
	if (look == nullptr || look->get_parent() != this || look == collision) {
		warnings.push_back(RTR("Assign a direct child Node3D for the eye pivot to Player Rig > Look Path."));
	}
	const Camera3D *camera = Object::cast_to<Camera3D>(get_node_or_null(camera_path));
	if (camera == nullptr || look == nullptr || camera->get_parent() != look) {
		warnings.push_back(RTR("Assign a Camera3D under the eye pivot to Player Rig > Camera Path."));
	}
	if (get_motion_mode() != MOTION_MODE_GROUNDED) {
		warnings.push_back(RTR("PlayerCharacter uses Grounded motion mode."));
	}
	if (!Vector3(get(SNAME("up_direction"))).is_equal_approx(Vector3(0, 1, 0))) {
		warnings.push_back(RTR("PlayerCharacter requires an up direction of (0, 1, 0)."));
	}
	return warnings;
}

void PlayerCharacter::_notification(int p_what) {
	if (Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	switch (p_what) {
		case NOTIFICATION_READY:
			_ready_player();
			break;
		case NOTIFICATION_PHYSICS_PROCESS:
			_physics_tick(real_t(get_physics_process_delta_time()));
			break;
		case NOTIFICATION_APPLICATION_FOCUS_OUT:
			jump_requested = false;
			crouch_requested = false;
			break;
		case NOTIFICATION_EXIT_TREE:
			if (owns_mouse_capture) {
				_change_mouse_capture(false);
			}
			break;
	}
}

void PlayerCharacter::_ready_player() {
	CollisionShape3D *collision = Object::cast_to<CollisionShape3D>(get_node_or_null(collision_path));
	Node3D *look = Object::cast_to<Node3D>(get_node_or_null(look_path));
	Camera3D *camera = Object::cast_to<Camera3D>(get_node_or_null(camera_path));
	if (collision == nullptr || collision->get_parent() != this || look == nullptr || look->get_parent() != this ||
			look == collision || camera == nullptr || camera->get_parent() != look) {
		return;
	}
	const Ref<CapsuleShape3D> authored_shape = collision->get_shape();
	if (authored_shape.is_null()) {
		return;
	}

	// Each runtime player can crouch independently of its prefab and other instances.
	standing_shape = authored_shape;
	live_capsule = authored_shape->duplicate();
	standing_collision = collision->get_transform();
	standing_eye_height = look->get_position().y;
	eye_start_height = standing_eye_height;
	eye_target_height = standing_eye_height;
	camera_base_position = camera->get_position();
	collision->set_shape(live_capsule);
	collision_id = collision->get_instance_id();
	look_id = look->get_instance_id();
	camera_id = camera->get_instance_id();

	set_physics_process(true);
	set_process_unhandled_input(true);
	if (capture_pointer_on_start && camera->is_current()) {
		_change_mouse_capture(true);
	}
}

void PlayerCharacter::_change_mouse_capture(bool p_capture) {
	Input::get_singleton()->set_mouse_mode(p_capture ? Input::MouseMode::MOUSE_MODE_CAPTURED : Input::MouseMode::MOUSE_MODE_VISIBLE);
	owns_mouse_capture = p_capture;
	if (!p_capture) {
		jump_requested = false;
		crouch_requested = false;
	}
}

void PlayerCharacter::set_playtest_input_blocked(bool p_blocked) {
	playtest_input_blocked = p_blocked;
	if (p_blocked) {
		jump_requested = false;
		crouch_requested = false;
		set_velocity(Vector3(0, get_velocity().y, 0));
	}
}

void PlayerCharacter::unhandled_input(const Ref<InputEvent> &p_event) {
	if (playtest_input_blocked) {
		return;
	}
	const Camera3D *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_id));
	if (camera == nullptr || !camera->is_current()) {
		return;
	}
	const bool captured = Input::get_singleton()->get_mouse_mode() == Input::MouseMode::MOUSE_MODE_CAPTURED;
	const Ref<InputEventKey> key = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const Ref<InputEventMouseButton> button = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
		switch (key->get_physical_keycode()) {
			case Key::ESCAPE:
				if (captured) {
					_change_mouse_capture(false);
					get_viewport()->set_input_as_handled();
				}
				break;
			case Key::SPACE:
				jump_requested = captured;
				break;
			case Key::C:
				crouch_requested = captured;
				break;
			default:
				break;
		}
	} else if (captured && motion.is_valid()) {
		Node3D *look = Object::cast_to<Node3D>(ObjectDB::get_instance(look_id));
		if (look == nullptr) {
			return;
		}
		const Vector2 aim = motion->get_relative_screen_position() * mouse_sensitivity;
		rotate_y(-aim.x);
		Vector3 rotation = look->get_rotation();
		const real_t limit = Math::deg_to_rad(pitch_limit);
		rotation.x = CLAMP(rotation.x - aim.y, -limit, limit);
		look->set_rotation(rotation);
		get_viewport()->set_input_as_handled();
	} else if (!captured && button.is_valid() && button->is_pressed() && button->get_button_index() == MouseButton::LEFT) {
		_change_mouse_capture(true);
		get_viewport()->set_input_as_handled();
	}
}

bool PlayerCharacter::_can_stand() {
	PhysicsDirectSpaceState3D *space = PlayerMover::get_direct_space(*this);
	if (space == nullptr) {
		return false;
	}
	PS3DT::ShapeParameters query;
	query.shape_rid = standing_shape->get_rid();
	query.transform = get_global_transform() * standing_collision;
	query.collision_mask = get_collision_mask();
	PlayerMover::set_query_exclusions(*this, query.exclude);
	PS3DT::ShapeResult hit;
	return space->intersect_shape(query, &hit, 1) == 0;
}

void PlayerCharacter::_set_stance(CollisionShape3D &p_collision, Node3D &p_look, bool p_crouch) {
	crouched = p_crouch;
	stand_pending = false;
	const real_t standing_height = standing_shape->get_height();
	const real_t minimum_height = standing_shape->get_radius() * 2;
	const real_t height = crouched ? CLAMP(crouched_height, minimum_height, standing_height) : standing_height;
	live_capsule->set_height(height);
	p_collision.set_position(standing_collision.origin - Vector3(0, (standing_height - height) * real_t(0.5), 0));
	eye_start_height = p_look.get_position().y;
	eye_target_height = crouched ? MIN(MIN(crouched_eye_height, height), standing_eye_height) : standing_eye_height;
	eye_elapsed = 0.0;
}

void PlayerCharacter::_advance_eye(Node3D &p_look, const Camera3D &p_camera, real_t p_delta) {
	Vector3 position = p_look.get_position();
	if (Math::is_equal_approx(position.y, eye_target_height)) {
		return;
	}

	eye_elapsed += p_delta;
	real_t height = crouch_transition_time > 0.0 ? Math::lerp(eye_start_height, eye_target_height, Math::smoothstep(real_t(0), crouch_transition_time, eye_elapsed)) : eye_target_height;
	if (crouched && height > eye_target_height) {
		PhysicsDirectSpaceState3D *space = PlayerMover::get_direct_space(*this);
		if (space != nullptr) {
			const real_t padding = MAX(real_t(0.05), p_camera.get_near());
			PS3DT::RayParameters query;
			query.from = to_global(Vector3(position.x, eye_target_height, position.z));
			query.to = to_global(Vector3(position.x, height + padding, position.z));
			query.collision_mask = get_collision_mask();
			query.hit_from_inside = true;
			PlayerMover::set_query_exclusions(*this, query.exclude);
			PS3DT::RayResult hit;
			if (space->intersect_ray(query, hit)) {
				height = CLAMP(to_local(hit.position).y - padding, eye_target_height, height);
				eye_start_height = height;
				eye_elapsed = 0.0;
			}
		}
	}
	position.y = height;
	p_look.set_position(position);
}

void PlayerCharacter::_advance_stair_camera(Camera3D &p_camera, real_t p_step, real_t p_delta) {
	if ((stair_smoothing_time <= 0.0 || Math::is_zero_approx(p_step)) && stair_offset == 0.0) {
		return;
	}
	if (stair_smoothing_time <= 0.0) {
		stair_offset = 0.0;
		stair_velocity = 0.0;
	} else {
		// Match the MoverComponent's critically damped stair spring.
		stair_offset -= p_step;
		if (stair_offset * stair_velocity > 0.0) {
			stair_velocity = 0.0;
		}
		const real_t omega = real_t(2) / MAX(stair_smoothing_time, real_t(0.0001));
		const real_t combined = stair_velocity + omega * stair_offset;
		const real_t decay = Math::exp(-omega * p_delta);
		stair_velocity = (stair_velocity - omega * combined * p_delta) * decay;
		stair_offset = (stair_offset + combined * p_delta) * decay;
		if (Math::abs(stair_offset) < 0.000001 && Math::abs(stair_velocity) < 0.00001) {
			stair_offset = 0.0;
			stair_velocity = 0.0;
		}
	}

	real_t offset = stair_offset;
	const Vector3 up(0, 1, 0);
	const Node3D *pivot = p_camera.get_parent_node_3d();
	PhysicsDirectSpaceState3D *space = offset != 0.0 ? PlayerMover::get_direct_space(*this) : nullptr;
	if (space != nullptr) {
		const real_t padding = MAX(real_t(0.05), p_camera.get_near());
		const real_t direction = SIGN(offset);
		PS3DT::RayParameters query;
		query.from = pivot->to_global(camera_base_position);
		query.to = query.from + up * (offset + direction * padding);
		query.collision_mask = get_collision_mask();
		query.hit_from_inside = true;
		PlayerMover::set_query_exclusions(*this, query.exclude);
		PS3DT::RayResult hit;
		if (space->intersect_ray(query, hit)) {
			const real_t clearance = MAX(real_t(0), query.from.distance_to(hit.position) - padding);
			offset = direction * MIN(Math::abs(offset), clearance);
		}
	}
	p_camera.set_position(camera_base_position + pivot->get_global_basis().inverse().xform(up * offset));
}

void PlayerCharacter::_physics_tick(real_t p_delta) {
	Node3D *look = Object::cast_to<Node3D>(ObjectDB::get_instance(look_id));
	Camera3D *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_id));
	CollisionShape3D *collision = Object::cast_to<CollisionShape3D>(ObjectDB::get_instance(collision_id));
	if (look == nullptr || camera == nullptr || collision == nullptr) {
		return;
	}

	const bool jump = jump_requested;
	jump_requested = false;
	if (crouch_requested) {
		if (crouched) {
			stand_pending = true;
		} else if (!jump && mover.is_supported(*this)) {
			_set_stance(*collision, *look, true);
		}
		crouch_requested = false;
	}
	if (stand_pending && _can_stand()) {
		_set_stance(*collision, *look, false);
	}

	Vector3 target;
	const Input *input = Input::get_singleton();
	if (!playtest_input_blocked && camera->is_current() && input->get_mouse_mode() == Input::MouseMode::MOUSE_MODE_CAPTURED) {
		const Vector3 direction(
				int(input->is_physical_key_pressed(Key::D)) - int(input->is_physical_key_pressed(Key::A)),
				0,
				int(input->is_physical_key_pressed(Key::S)) - int(input->is_physical_key_pressed(Key::W)));
		const real_t speed = move_speed * playtest_speed_scale * (input->is_physical_key_pressed(Key::CTRL) ? slow_walk_scale : real_t(1));
		target = get_global_basis().orthonormalized().xform(direction.limit_length()) * speed;
	}

	const real_t stair_step = mover.step(*this, target, jump, p_delta);
	_advance_eye(*look, *camera, p_delta);
	_advance_stair_camera(*camera, stair_step, p_delta);
}
