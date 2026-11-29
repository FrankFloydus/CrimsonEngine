extends RefCounted

const PLAYER := preload("res://player/player_character.tscn")
const TIME_TOLERANCE := 0.007
const CONTACT_TOLERANCE := 0.035


func run(tests) -> void:
	await _check_free_fall(tests)
	await _check_floor_landing(tests)
	await _check_layered_floors(tests)
	await _check_slope_contact(tests)


func _world(tests, name: String) -> Node3D:
	var world := Node3D.new()
	world.name = name
	tests.root.add_child(world)
	return world


func _player(world: Node3D, at: Vector3, gravity_factor := 1.0, mask := 1) -> PlayerCharacter:
	var player := PLAYER.instantiate() as PlayerCharacter
	player.capture_pointer_on_start = false
	player.gravity_scale = gravity_factor
	player.collision_mask = mask
	player.position = at
	world.add_child(player)
	return player


func _box(world: Node3D, at: Vector3, size: Vector3, layer := 1, orientation := Basis.IDENTITY) -> StaticBody3D:
	var ground := StaticBody3D.new()
	ground.transform = Transform3D(orientation, at)
	ground.collision_layer = layer
	var collider := CollisionShape3D.new()
	var shape := BoxShape3D.new()
	shape.size = size
	collider.shape = shape
	ground.add_child(collider)
	world.add_child(ground)
	return ground


func _sole_height(player: PlayerCharacter) -> float:
	var collider := player.get_node(player.collision_path) as CollisionShape3D
	var capsule := collider.shape as CapsuleShape3D
	return collider.global_position.y - capsule.height * 0.5


func _advance(tests, ticks: int) -> void:
	for tick in ticks:
		await tests.physics_frame


func _check_free_fall(tests) -> void:
	var world := _world(tests, "PlayerFallMatrix")
	var scenarios: Array[Dictionary] = []
	for gravity_factor: float in [0.0, 0.25, 0.5, 1.0, 2.0, 4.0]:
		for height: float in [-12.0, 3.0, 20.0, 80.0]:
			var origin := Vector3(float(scenarios.size() * 20), height, 0.0)
			var player := _player(world, origin, gravity_factor)
			scenarios.append({"player": player, "gravity": gravity_factor, "origin": origin})
	await _advance(tests, 3)
	for scenario: Dictionary in scenarios:
		var player: PlayerCharacter = scenario["player"]
		scenario["start_height"] = player.position.y
		scenario["start_speed"] = player.velocity.y
	var ticks := 22
	await _advance(tests, ticks)
	var gravity := ProjectSettings.get_setting("physics/3d/default_gravity", 9.8) as float
	var dt := 1.0 / Engine.physics_ticks_per_second
	for scenario: Dictionary in scenarios:
		var player: PlayerCharacter = scenario["player"]
		var gravity_factor: float = scenario["gravity"]
		var origin: Vector3 = scenario["origin"]
		var acceleration := -gravity * gravity_factor
		var speed := float(scenario["start_speed"]) + acceleration * dt * ticks
		var distance := float(scenario["start_speed"]) * dt * ticks + acceleration * dt * dt * ticks * (ticks + 1) * 0.5
		var expected_height := float(scenario["start_height"]) + distance
		tests.begin_case("Free fall at %.1f m integrates gravity scale %.2f without introducing lateral drift" % [origin.y, gravity_factor])
		tests.check(absf(player.velocity.y - speed) < TIME_TOLERANCE, "Final vertical velocity expected %.6f m/s, actual %.6f m/s" % [speed, player.velocity.y])
		tests.check(absf(player.position.y - expected_height) < TIME_TOLERANCE, "Discrete trajectory expected %.6f m, actual %.6f m" % [expected_height, player.position.y])
		tests.check(not player.is_on_floor() and player.position.x == origin.x and player.position.z == origin.z, "A body with no support stays airborne above the same horizontal point")
		tests.end_case()
	world.free()


func _check_floor_landing(tests) -> void:
	var world := _world(tests, "PlayerLandingMatrix")
	var scenarios: Array[Dictionary] = []
	for elevation: float in [-4.0, 0.0, 1.25, 31.0]:
		for fall_distance: float in [0.2, 2.0, 6.0]:
			for gravity_factor: float in [0.5, 1.5]:
				var at := Vector3(float(scenarios.size() * 20), elevation, 0.0)
				_box(world, at - Vector3.UP * 0.5, Vector3(8, 1, 8))
				var player := _player(world, at + Vector3.UP * fall_distance, gravity_factor)
				scenarios.append({"player": player, "elevation": elevation, "distance": fall_distance, "gravity": gravity_factor, "launch": at})
	await _advance(tests, ceili(Engine.physics_ticks_per_second * 1.95))
	for scenario: Dictionary in scenarios:
		var player: PlayerCharacter = scenario["player"]
		var launch: Vector3 = scenario["launch"]
		var floor: float = scenario["elevation"]
		tests.begin_case("A %.2f m fall settles on the %.2f m platform under gravity %.1f" % [scenario["distance"], floor, scenario["gravity"]])
		tests.check(player.is_on_floor() and player.get_floor_normal().is_equal_approx(Vector3.UP), "Move-and-slide identifies the platform as horizontal support")
		tests.check(absf(_sole_height(player) - floor) < CONTACT_TOLERANCE, "Capsule sole stops at the platform surface without penetration")
		tests.check(absf(player.velocity.y) < TIME_TOLERANCE and player.position.x == launch.x and player.position.z == launch.z, "On landing, gravity no longer accelerates the body down and the body keeps its horizontal position")
		tests.end_case()
	world.free()


func _check_layered_floors(tests) -> void:
	var world := _world(tests, "PlayerCollisionLayers")
	var scenarios: Array[Dictionary] = []
	for bit: int in [1, 2, 3, 7, 11, 15, 23, 30]:
		for include_upper: bool in [false, true]:
			var x := float(scenarios.size() * 20)
			var layer := 1 << bit
			_box(world, Vector3(x, -0.5, 0), Vector3(8, 1, 8))
			_box(world, Vector3(x, 2.5, 0), Vector3(6, 1, 6), layer)
			var collision_mask := 1 | layer if include_upper else 1
			var player := _player(world, Vector3(x, 5, 0), 1.0, collision_mask)
			scenarios.append({"player": player, "upper": include_upper, "layer": bit + 1})
	await _advance(tests, ceili(Engine.physics_ticks_per_second * 1.4))
	for scenario: Dictionary in scenarios:
		var player: PlayerCharacter = scenario["player"]
		var expected_floor := 3.0 if scenario["upper"] else 0.0
		tests.begin_case("Upper slab collision layer %d is selected=%s by the player mask" % [scenario["layer"], scenario["upper"]])
		tests.check(player.is_on_floor(), "The body finds one of the two possible support surfaces")
		tests.check(absf(_sole_height(player) - expected_floor) < CONTACT_TOLERANCE, "Collision filtering selects %.1f m support, observed %.4f m" % [expected_floor, _sole_height(player)])
		tests.end_case()
	world.free()


func _check_slope_contact(tests) -> void:
	var world := _world(tests, "PlayerSlopeContact")
	var scenarios: Array[Dictionary] = []
	for angle: float in [5.0, 15.0, 30.0, 40.0, 50.0, 65.0]:
		for yaw: float in [-135.0, -90.0, -45.0, 0.0, 45.0, 90.0, 135.0, 180.0]:
			var at := Vector3(float(scenarios.size() * 32), 0.0, 0.0)
			var orientation := Basis(Vector3.UP, deg_to_rad(yaw)) * Basis(Vector3.RIGHT, deg_to_rad(angle))
			var normal := orientation.y
			_box(world, at - normal * 0.5, Vector3(14, 1, 14), 1, orientation)
			var player := _player(world, at + Vector3.UP * 2.0)
			scenarios.append({"player": player, "at": at, "angle": angle, "yaw": yaw, "normal": normal})
	await _advance(tests, ceili(Engine.physics_ticks_per_second * 1.35))
	for scenario: Dictionary in scenarios:
		var player: PlayerCharacter = scenario["player"]
		var angle: float = scenario["angle"]
		var normal: Vector3 = scenario["normal"]
		var at: Vector3 = scenario["at"]
		var can_stand := deg_to_rad(angle) < player.floor_max_angle
		tests.begin_case("The player classifies a %.0f-degree slope facing %.0f degrees as walkable=%s" % [angle, scenario["yaw"], can_stand])
		tests.check(player.is_on_floor() == can_stand, "The slope classification respects the body's configured maximum floor angle")
		if can_stand:
			tests.check(player.get_floor_normal().dot(normal) > 0.997, "The body reports the slope's contact normal in the correct orientation")
		else:
			tests.check(player.position.y < at.y + 1.8, "The player falls toward or slides away from the steep surface without treating it as stable support")
		tests.end_case()
	world.free()
