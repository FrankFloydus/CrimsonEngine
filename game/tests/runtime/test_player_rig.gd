extends RefCounted

const PLAYER := preload("res://player/player_character.tscn")
const NUMERIC_LIMITS := {
	"move_speed": Vector2(0.0, 1000.0),
	"slow_walk_scale": Vector2(0.0, 1.0),
	"acceleration": Vector2(0.0, 1000.0),
	"deceleration": Vector2(0.0, 1000.0),
	"ground_friction": Vector2(0.0, 100.0),
	"air_control": Vector2(0.0, 1.0),
	"gravity_scale": Vector2(0.0, 10.0),
	"jump_speed": Vector2(0.0, 1000.0),
	"max_step_height": Vector2(0.0, 1.0),
	"stair_smoothing_time": Vector2(0.0, 1.0),
	"mouse_sensitivity": Vector2(0.0, 1.0),
	"pitch_limit": Vector2(1.0, 89.9),
	"crouched_height": Vector2(0.1, 3.0),
	"crouched_eye_height": Vector2(0.1, 3.0),
	"crouch_transition_time": Vector2(0.0, 1.0),
}
const INVALID_RIGS := [
	["missing collision path", "collision_path", NodePath("Missing")],
	["collision path points to eye pivot", "collision_path", NodePath("Look")],
	["missing eye pivot path", "look_path", NodePath("Missing")],
	["eye pivot points to collision", "look_path", NodePath("CollisionShape3D")],
	["eye pivot points to nested camera", "look_path", NodePath("Look/Camera3D")],
	["missing camera path", "camera_path", NodePath("Missing")],
	["camera path points to collision", "camera_path", NodePath("CollisionShape3D")],
	["camera path points to eye pivot", "camera_path", NodePath("Look")],
]
const PLAYER_KEYS := [
	KEY_W, KEY_A, KEY_S, KEY_D, KEY_UP, KEY_LEFT, KEY_DOWN, KEY_RIGHT, KEY_CTRL,
	KEY_SHIFT, KEY_SPACE, KEY_C, KEY_ESCAPE, KEY_E, KEY_TAB,
]


func run(tests) -> void:
	tests.run_case("The player's packaged scene exposes the native first-person rig", _check_prefab.bind(tests))
	tests.run_case("Runtime players own separate live capsules and leave the scene resource unchanged", _check_instance_isolation.bind(tests))

	for property: String in NUMERIC_LIMITS:
		var limits: Vector2 = NUMERIC_LIMITS[property]
		var span := limits.y - limits.x
		tests.run_case("%s rejects underflow" % property, _check_property.bind(tests, property, limits.x - span * 0.5, limits.x))
		tests.run_case("%s preserves a lower-range authored value" % property, _check_property.bind(tests, property, limits.x + span * 0.125, limits.x + span * 0.125))
		tests.run_case("%s preserves an upper-range authored value" % property, _check_property.bind(tests, property, limits.y - span * 0.125, limits.y - span * 0.125))
		tests.run_case("%s rejects overflow" % property, _check_property.bind(tests, property, limits.y + span * 0.5, limits.y))

	for profile: float in [0.1, 0.25, 0.5, 0.75, 0.9]:
		tests.run_case("PackedScene reconnects the authored player rig and preserves the %.2f profile" % profile, _check_profile_round_trip.bind(tests, profile))

	for variant: Array in INVALID_RIGS:
		tests.run_case("Player refuses the incomplete rig when %s" % variant[0], _check_invalid_rig.bind(tests, variant[1], variant[2]))
	for change: String in ["box", "missing_shape", "nested_collision", "nested_pivot", "sibling_camera"]:
		tests.run_case("Player refuses the structural rig defect %s" % change, _check_rig_structure.bind(tests, change))

	await _check_input_without_capture(tests)


func _player() -> PlayerCharacter:
	return PLAYER.instantiate() as PlayerCharacter


func _check_prefab(tests) -> void:
	var player := _player()
	var collider := player.get_node_or_null(player.collision_path) as CollisionShape3D
	var eye := player.get_node_or_null(player.look_path) as Node3D
	var camera := player.get_node_or_null(player.camera_path) as Camera3D
	tests.check(collider != null and collider.get_parent() == player and collider.shape is CapsuleShape3D, "The player's collision is a direct capsule child")
	tests.check(eye != null and eye.get_parent() == player and camera != null and camera.get_parent() == eye, "The camera is mounted under the direct eye pivot")
	if collider != null and collider.shape is CapsuleShape3D:
		var capsule := collider.shape as CapsuleShape3D
		tests.check(is_equal_approx(collider.position.y, 0.9) and is_equal_approx(capsule.radius, 0.35), "The capsule keeps the authored center and first-person clearance")
	if eye != null and camera != null:
		tests.check(eye.position.y > 1.5 and camera.current, "The scene authors a standing first-person eye and selects the camera")
	tests.check(player.motion_mode == CharacterBody3D.MOTION_MODE_GROUNDED and player.up_direction == Vector3.UP, "The native mover receives the expected grounded, world-up body")
	player.free()


func _check_instance_isolation(tests) -> void:
	var first := _player()
	var second := _player()
	var first_collision := first.get_node(first.collision_path) as CollisionShape3D
	var second_collision := second.get_node(second.collision_path) as CollisionShape3D
	var prefab_capsule := first_collision.shape as CapsuleShape3D
	var original_height := prefab_capsule.height
	first.capture_pointer_on_start = false
	second.capture_pointer_on_start = false
	second.position.x = 16.0
	tests.root.add_child(first)
	tests.root.add_child(second)
	tests.check(first_collision.shape != prefab_capsule and second_collision.shape != prefab_capsule, "Ready duplicates the capsule before runtime stance can modify it")
	tests.check(first_collision.shape != second_collision.shape, "The two live capsules are separate resources")
	var live_capsule := first_collision.shape as CapsuleShape3D
	live_capsule.height = 1.1
	tests.check(is_equal_approx((second_collision.shape as CapsuleShape3D).height, original_height), "Changing one live capsule leaves the other instance untouched")
	tests.check(is_equal_approx(prefab_capsule.height, original_height), "Changing a live capsule leaves the authored PackedScene resource untouched")
	first.free()
	second.free()


func _check_property(tests, property: String, value: float, expected: float) -> void:
	var player := _player()
	var baseline := {}
	for other: String in NUMERIC_LIMITS:
		if other != property:
			baseline[other] = player.get(other)
	player.set(property, value)
	tests.check(is_equal_approx(float(player.get(property)), expected), "Requested %.5f, expected %.5f, observed %.5f" % [value, expected, player.get(property)])
	var isolated := true
	for other: String in baseline:
		isolated = isolated and player.get(other) == baseline[other]
	tests.check(isolated, "Changing this tuning value leaves all the other movement and camera settings untouched")
	player.free()


func _check_profile_round_trip(tests, profile: float) -> void:
	var original := _player()
	var expected := {}
	for property: String in NUMERIC_LIMITS:
		var limits: Vector2 = NUMERIC_LIMITS[property]
		original.set(property, lerpf(limits.x, limits.y, profile))
		expected[property] = original.get(property)
	original.capture_pointer_on_start = profile > 0.5
	var saved := PackedScene.new()
	var result := saved.pack(original)
	original.free()
	tests.check(result == OK, "Pack the edited native PlayerCharacter")
	if result != OK:
		return
	var restored := saved.instantiate() as PlayerCharacter
	tests.check(restored != null, "Packed scene restores the native player type")
	if restored == null:
		return
	for property: String in expected:
		tests.check(restored.get(property) == expected[property], "Round-trip keeps authored " + property)
	tests.check(restored.capture_pointer_on_start == (profile > 0.5), "Round-trip keeps the pointer preference")
	tests.check(restored.has_node(restored.camera_path) and restored.has_node(restored.collision_path) and restored.has_node(restored.look_path), "Round-trip recreates the authored node paths")
	restored.free()


func _check_disabled_rig(tests, player: PlayerCharacter) -> void:
	player.capture_pointer_on_start = false
	tests.root.add_child(player)
	tests.check(not player.is_physics_processing(), "Invalid rig does not activate the native movement process")
	tests.check(not player.is_processing_unhandled_input(), "Invalid rig does not intercept gameplay input")
	tests.check(not player.is_crouched(), "Invalid rig does not change stance")
	player.free()


func _check_invalid_rig(tests, property: String, path: NodePath) -> void:
	var player := _player()
	player.set(property, path)
	_check_disabled_rig(tests, player)


func _check_rig_structure(tests, change: String) -> void:
	var player := _player()
	var collider := player.get_node(player.collision_path) as CollisionShape3D
	var eye := player.get_node(player.look_path) as Node3D
	var camera := player.get_node(player.camera_path) as Camera3D
	match change:
		"box":
			collider.shape = BoxShape3D.new()
		"missing_shape":
			collider.shape = null
		"nested_collision":
			collider.owner = null
			player.remove_child(collider)
			eye.add_child(collider)
			player.collision_path = player.get_path_to(collider)
		"nested_pivot":
			var mount := Node3D.new()
			player.add_child(mount)
			eye.owner = null
			camera.owner = null
			player.remove_child(eye)
			mount.add_child(eye)
			player.look_path = player.get_path_to(eye)
			player.camera_path = player.get_path_to(camera)
		"sibling_camera":
			camera.owner = null
			eye.remove_child(camera)
			player.add_child(camera)
			player.camera_path = player.get_path_to(camera)
	_check_disabled_rig(tests, player)


func _key(code: Key, down: bool, echo := false) -> InputEventKey:
	var event := InputEventKey.new()
	event.keycode = code
	event.physical_keycode = code
	event.pressed = down
	event.echo = echo
	return event


func _check_input_without_capture(tests) -> void:
	var previous_mode := Input.mouse_mode
	Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
	var player := _player()
	player.capture_pointer_on_start = false
	player.gravity_scale = 0.0
	tests.root.add_child(player)
	var initial_position := player.global_position
	var initial_basis := player.global_basis
	var eye := player.get_node(player.look_path) as Node3D
	var initial_eye := eye.transform
	var camera := player.get_node(player.camera_path) as Camera3D

	for code: Key in PLAYER_KEYS:
		tests.begin_case("Physical %s press, repeat and release respect released pointer capture" % OS.get_keycode_string(code))
		Input.parse_input_event(_key(code, true))
		Input.flush_buffered_events()
		var pressed := Input.is_physical_key_pressed(code)
		Input.parse_input_event(_key(code, true, true))
		Input.flush_buffered_events()
		await tests.physics_frame
		await tests.physics_frame
		Input.parse_input_event(_key(code, false))
		Input.flush_buffered_events()
		tests.check(pressed, "The physical keyboard press reaches Godot's actual input state")
		tests.check(not Input.is_physical_key_pressed(code), "The release clears the state after the echo")
		tests.check(player.global_position == initial_position and player.velocity == Vector3.ZERO, "Walking and jumping wait for captured input")
		tests.check(player.global_basis == initial_basis and eye.transform == initial_eye and not player.is_crouched(), "Key repeat leaves aim and stance unchanged")
		tests.end_case()

	var pointer_deltas: Array[Vector2] = [
		Vector2(1, 0), Vector2(-1, 0), Vector2(0, 1), Vector2(0, -1),
		Vector2(600, -300), Vector2(-600, 300), Vector2(300, 600), Vector2(-300, -600),
	]
	for delta: Vector2 in pointer_deltas:
		tests.begin_case("Uncaptured mouse movement %s cannot rotate the current player camera" % delta)
		var motion := InputEventMouseMotion.new()
		motion.relative = delta
		motion.screen_relative = delta
		tests.root.push_input(motion, true)
		tests.check(camera.current and player.global_basis == initial_basis and eye.transform == initial_eye, "Raw relative mouse motion remains available for UI")
		tests.end_case()

	for index: MouseButton in [MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_DOWN, MOUSE_BUTTON_XBUTTON1, MOUSE_BUTTON_XBUTTON2]:
		tests.begin_case("Non-primary mouse button %d leaves gameplay pointer released" % index)
		var button := InputEventMouseButton.new()
		button.button_index = index
		button.pressed = true
		tests.root.push_input(button, true)
		button.pressed = false
		tests.root.push_input(button, true)
		tests.check(Input.mouse_mode == Input.MOUSE_MODE_VISIBLE and eye.transform == initial_eye, "A non-primary click does not capture the pointer or move the eye")
		tests.end_case()

	player.free()
	Input.mouse_mode = previous_mode
