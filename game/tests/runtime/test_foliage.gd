extends RefCounted

const TILE_SIZE := 64
const CENTER := Vector3(32, 0, 32)
const SEEDS := [0, 1, 31, 1931, 1048573]
const SCALE_MODES := [
	CrimsonFoliageType.SCALE_UNIFORM,
	CrimsonFoliageType.SCALE_FREE,
	CrimsonFoliageType.SCALE_LOCK_XY,
	CrimsonFoliageType.SCALE_LOCK_XZ,
	CrimsonFoliageType.SCALE_LOCK_YZ,
]
const SCALE_NAMES := ["Uniform", "Free", "Lock XY", "Lock XZ", "Lock YZ"]
const NORMALS := [Vector3.UP, Vector3(0.2, 1, -0.3), Vector3(-0.75, 0.45, 0.4)]
const FILTER_RANGES := [
	{ "name": "exact flat", "range": Vector2.ZERO },
	{ "name": "gentle only", "range": Vector2(10, 40) },
	{ "name": "reversed steep", "range": Vector2(90, 40) },
]
const PROPERTY_RANGES := [
	[&"density", 0.0, 1000000.0, 175.0],
	[&"erase_density", 0.0, 1000000.0, 42.5],
	[&"min_spacing", 0.0, 10000.0, 2.25],
	[&"min_layer_weight", 0.0, 1.0, 0.7],
	[&"max_excluded_layer_weight", 0.0, 1.0, 0.3],
	[&"support_max_drop", 0.0, 1000.0, 0.25],
	[&"align_max_angle", 0.0, 90.0, 35.0],
	[&"cull_distance", 0.0, 1000000.0, 120.0],
	[&"lod_bias", 0.01, 100.0, 2.0],
	[&"collision_radius", 0.0, 1000.0, 0.35],
	[&"collision_height", 0.01, 1000.0, 1.4],
]


func run(tests) -> void:
	for mode in SCALE_MODES:
		for normal in NORMALS:
			for seed in SEEDS:
				tests.run_case("%s seeded transform %d on normal %s" % [SCALE_NAMES[mode], seed, normal],
						seeded_transform.bind(tests, mode, normal, seed))
	for settings in PROPERTY_RANGES:
		var name: StringName = settings[0]
		var minimum: float = settings[1]
		var maximum: float = settings[2]
		for value in [minimum - 1.0, settings[3], maximum + 1.0]:
			tests.run_case("Foliage %s validates %s" % [name, value],
					scalar_property.bind(tests, name, value, clampf(value, minimum, maximum)))
	for resolution in [64, 128, 256]:
		for position in [Vector2(0.0, 0.0), Vector2(12.13, 18.13), Vector2(12.42, 18.41), Vector2(32.0, 32.0), Vector2(64.0, 64.0)]:
			tests.run_case("Foliage ground at %s on %d samples" % [position, resolution],
					ground_probe.bind(tests, resolution, position))
	for water_placement in [CrimsonFoliageType.WATER_ANY, CrimsonFoliageType.WATER_ABOVE, CrimsonFoliageType.WATER_BELOW]:
		for height in [-1.5, 0.0, 1.5]:
			tests.run_case("Foliage water filter %d at relative height %s" % [water_placement, height],
					water_filter.bind(tests, water_placement, height, true))
		tests.run_case("Foliage water filter %d with water disabled" % water_placement,
				water_filter.bind(tests, water_placement, 0.0, false))
	for slope in [0, 25, 55]:
		for filter_profile in FILTER_RANGES:
			tests.run_case("Foliage slope %d with %s filter" % [slope, filter_profile.name],
					slope_filter.bind(tests, slope, filter_profile.range))
	for weight in [0.0, 0.35, 0.9]:
		for threshold in [0.2, 0.6]:
			tests.run_case("Foliage required Paint with weight %s and threshold %s" % [weight, threshold],
					paint_filter.bind(tests, true, weight, threshold))
			tests.run_case("Foliage excluded Paint with weight %s and threshold %s" % [weight, threshold],
					paint_filter.bind(tests, false, weight, threshold))
	for density in [11.0, 60.0]:
		for seed in SEEDS:
			tests.run_case("Foliage Paint at %s per 100 m², seed %d" % [density, seed],
					seeded_spray.bind(tests, CrimsonTerrain.FOLIAGE_PAINT, seed, density))
			tests.run_case("Foliage Fill at %s per 100 m², seed %d" % [density, seed],
					seeded_spray.bind(tests, CrimsonTerrain.FOLIAGE_FILL, seed, density))
	tests.run_case("Foliage hierarchy bounds, hidden surfaces and ground contact", packed_scene_contact.bind(tests))
	tests.run_case("Foliage Single respects spacing across chunk boundaries", spacing_across_chunks.bind(tests))
	tests.run_case("Foliage Single rejects a footprint straddling a terrain hole", reject_unsupported.bind(tests))
	tests.run_case("Foliage patch undo and redo restore multiple chunks and types", stroke_patch.bind(tests))
	tests.run_case("Foliage Reapply removes a site that no longer matches filters", reapply_filters.bind(tests))
	tests.run_case("Foliage records follow terrain heights without changing seed", follow_sculpted_ground.bind(tests))
	tests.run_case("Foliage mesh receiver retains its own editable buckets", mesh_receiver_patch.bind(tests))
	tests.run_case("Foliage resource duplicates retain independently editable settings", duplicate_resource.bind(tests))
	tests.run_case("Foliage source edits invalidate cached placement bounds", source_cache.bind(tests))
	tests.run_case("Foliage removes malformed patch records without losing a valid record", sanitize_patch.bind(tests))
	tests.run_case("A terrain hole suppresses foliage render and collision without destroying placements", visibility_batch.bind(tests))


func prototype() -> CrimsonFoliageType:
	var type := CrimsonFoliageType.new()
	var mesh := BoxMesh.new()
	mesh.size = Vector3(0.6, 2.5, 0.45)
	type.source = mesh
	type.yaw_range = Vector2.ZERO
	return type


func terrain_fixture(tests, type: CrimsonFoliageType, resolution: int = 64, cells: Vector2i = Vector2i.ONE) -> CrimsonTerrain:
	var terrain := CrimsonTerrain.new()
	terrain.water_enabled = false
	terrain.storage_path = "user://foliage-suite-%d" % terrain.get_instance_id()
	terrain.foliage_types = [type]
	tests.root.add_child(terrain)
	tests.check(terrain.create_flat(cells, TILE_SIZE, resolution), "Create a flat heightfield")
	return terrain


func seeded_transform(tests, mode: int, normal: Vector3, seed: int) -> void:
	var type := prototype()
	type.scale_mode = mode
	type.scale_min = Vector3(0.55, 0.75, 0.9)
	type.scale_max = Vector3(2.1, 1.45, 3.2)
	type.yaw_range = Vector2(-150, 120)
	type.align_to_normal = true
	type.align_max_angle = 24.0
	type.height_offset = Vector2(0.35, 0.35)
	var origin := Vector3(-3.5, 7.25, 17.0)
	var placement := type.make_transform(origin, normal, seed)
	tests.check(placement.is_finite() and placement.basis.determinant() > 0.0, "Placement has a valid, positive basis")
	tests.check(placement == type.make_transform(origin, normal, seed), "The same seed reproduces the complete transform")
	tests.check(placement != type.make_transform(origin, normal, seed + 1), "An adjacent seed changes the sampled transform")
	var expected_up := Vector3.UP
	var axis := Vector3.UP.cross(normal.normalized())
	if not axis.is_zero_approx():
		expected_up = Vector3.UP.rotated(axis.normalized(), minf(Vector3.UP.angle_to(normal), deg_to_rad(24.0)))
	tests.check(placement.basis.y.normalized().is_equal_approx(expected_up), "The normal caps placement tilt")
	tests.check((placement * type.get_contact_point()).is_equal_approx(origin + expected_up * 0.35),
			"The scaled anchor follows the surface plus a normal-relative offset")
	var scales := placement.basis.get_scale()
	if mode == CrimsonFoliageType.SCALE_UNIFORM:
		tests.check(scales.is_equal_approx(Vector3.ONE * scales.x) and scales.x >= type.scale_min.x and scales.x <= type.scale_max.x,
				"Uniform scaling uses the authored X range for every axis")
	else:
		var fractions := (scales - type.scale_min) / (type.scale_max - type.scale_min)
		tests.check(fractions.x >= 0.0 and fractions.y >= 0.0 and fractions.z >= 0.0 and fractions.x <= 1.0 and fractions.y <= 1.0 and fractions.z <= 1.0,
				"All sampled scales respect individual bounds")
		match mode:
			CrimsonFoliageType.SCALE_LOCK_XY:
				tests.check(is_equal_approx(fractions.x, fractions.y), "XY lock shares the random sample")
			CrimsonFoliageType.SCALE_LOCK_XZ:
				tests.check(is_equal_approx(fractions.x, fractions.z), "XZ lock shares the random sample")
			CrimsonFoliageType.SCALE_LOCK_YZ:
				tests.check(is_equal_approx(fractions.y, fractions.z), "YZ lock shares the random sample")
			_:
				tests.check(not is_equal_approx(fractions.x, fractions.y) and not is_equal_approx(fractions.y, fractions.z),
						"Free scaling samples the axes independently")


func scalar_property(tests, name: StringName, value: float, expected: float) -> void:
	var type := CrimsonFoliageType.new()
	var changes := [0]
	type.changed.connect(func() -> void: changes[0] += 1)
	var previous: float = type.get(name)
	type.set(name, value)
	tests.check(is_equal_approx(float(type.get(name)), expected), "The property stores the clamped value")
	var expected_emissions := 0 if is_equal_approx(previous, expected) else 1
	tests.check(changes[0] == expected_emissions, "A resource change emits one notification")
	type.set(name, value)
	tests.check(changes[0] == expected_emissions, "Repeating a value emits no redundant notification")


func set_height_plane(terrain: CrimsonTerrain, resolution: int, slope: Vector2, origin: float) -> void:
	var heights := PackedFloat32Array()
	var width := resolution + 1
	var step := float(TILE_SIZE) / resolution
	heights.resize(width * width)
	for z in width:
		for x in width:
			heights[z * width + x] = origin + slope.dot(Vector2(x, z) * step)
	terrain.set_heights(heights)


func ground_probe(tests, resolution: int, position: Vector2) -> void:
	var terrain := terrain_fixture(tests, prototype(), resolution)
	var slope := Vector2(0.38, -0.17)
	set_height_plane(terrain, resolution, slope, -1.5)
	var sample := terrain.sample_foliage_ground(position)
	var found: Vector3 = sample.get("position", Vector3.INF)
	var normal: Vector3 = sample.get("normal", Vector3.INF)
	tests.check(found.is_equal_approx(Vector3(position.x, -1.5 + slope.dot(position), position.y)), "Ground sampling recovers the plane at sub-grid and boundary positions")
	tests.check(normal.distance_to(Vector3(-slope.x, 1, -slope.y).normalized()) < 0.00002, "Ground sampling recovers the mesh normal")
	tests.check(terrain.sample_foliage_ground(Vector2(-0.001, position.y)).is_empty(), "Samples outside the terrain return no hit")
	terrain.free()


func single(terrain: CrimsonTerrain, point: Vector3 = CENTER, type_index: int = 0, seed: int = 31) -> int:
	return terrain.apply_foliage_brush(point, 1.0, 1.0, 0.5, type_index, CrimsonTerrain.FOLIAGE_SINGLE, seed)


func water_filter(tests, mode: int, height: float, enabled: bool) -> void:
	var type := prototype()
	type.water_placement = mode
	var terrain := terrain_fixture(tests, type)
	set_height_plane(terrain, 64, Vector2.ZERO, height)
	terrain.water_enabled = enabled
	terrain.water_level = 0.0
	var submerged := enabled and height < 0.0
	var expected := (mode == CrimsonFoliageType.WATER_ANY
			or (mode == CrimsonFoliageType.WATER_ABOVE and not submerged)
			or (mode == CrimsonFoliageType.WATER_BELOW and submerged))
	tests.check(single(terrain) == int(expected), "Single applies the water filter at the actual ground height")
	tests.check(terrain.get_foliage_instance_count(0) == int(expected), "The stored instance count follows the filter")
	terrain.free()


func slope_filter(tests, degrees: int, bounds: Vector2) -> void:
	var type := prototype()
	type.slope_range = bounds
	var terrain := terrain_fixture(tests, type)
	set_height_plane(terrain, 64, Vector2(tan(deg_to_rad(degrees)), 0), -3.0)
	var expected := degrees >= minf(bounds.x, bounds.y) and degrees <= maxf(bounds.x, bounds.y)
	tests.check(single(terrain) == int(expected), "Placement obeys the authored slope bounds in either order")
	terrain.free()


func paint_filter(tests, required: bool, weight: float, threshold: float) -> void:
	var type := prototype()
	if required:
		type.required_paint_layer = 1
		type.min_layer_weight = threshold
	else:
		type.excluded_paint_layer = 1
		type.max_excluded_layer_weight = threshold
	var terrain := terrain_fixture(tests, type)
	if weight > 0.0:
		terrain.apply_paint_brush(CENTER, 1.0, 1.0, 0.0, weight, 1)
	var expected := weight >= threshold if required else weight <= threshold
	tests.check(single(terrain) == int(expected), "Placement tests the individual painted layer at the candidate")
	tests.check(terrain.get_foliage_instance_count(0) == int(expected), "Rejected Paint candidates leave no placement records")
	terrain.free()


func records(terrain: CrimsonTerrain, type_index: int = 0) -> PackedVector3Array:
	var result := PackedVector3Array()
	var chunks := terrain.get_foliage_chunks()
	for bucket: Dictionary in chunks.values():
		result.append_array(bucket.get(type_index, PackedVector3Array()))
	return result


func seeded_spray(tests, mode: int, seed: int, density: float) -> void:
	var type := prototype()
	type.density = density
	type.min_spacing = 0.22
	var terrain := terrain_fixture(tests, type)
	var radius := 4.5
	var desired := PI * radius * radius * density / 100.0
	var added := terrain.apply_foliage_brush(CENTER, radius, 1.0, 0.65, 0, mode, seed)
	tests.check(added >= floori(desired) and added <= ceili(desired), "The brush reaches its area-and-density target")
	tests.check(terrain.get_foliage_statistics().instances == added, "Statistics count the authored records")
	var placements := records(terrain)
	var inside := true
	var ground_normals := true
	var spaced := true
	for index in range(0, placements.size(), 3):
		var position := placements[index]
		inside = inside and position.distance_to(CENTER) <= radius and is_zero_approx(position.y)
		ground_normals = ground_normals and placements[index + 1] == Vector3.UP
		for earlier in range(0, index, 3):
			spaced = spaced and position.distance_to(placements[earlier]) >= type.min_spacing - 0.00001
	tests.check(inside, "Seeded sites stay inside the brush on the terrain")
	tests.check(ground_normals, "Seeded sites retain the ground normal")
	tests.check(spaced, "Seeded sites respect spacing")
	var original := terrain.get_foliage_chunks()
	terrain.set_foliage_chunks({})
	terrain.apply_foliage_brush(CENTER, radius, 1.0, 0.65, 0, mode, seed)
	tests.check(terrain.get_foliage_chunks() == original, "Resetting and applying the same seed restores the exact chunks")
	var removed := terrain.apply_foliage_brush(CENTER, radius, 1.0, 0.0, 0, CrimsonTerrain.FOLIAGE_ERASE, seed)
	tests.check(removed == added and terrain.get_foliage_chunks().is_empty(), "An erase stroke removes every in-brush site")
	terrain.free()


func mesh_part(root: Node3D, parent: Node3D, center: Vector3, size: Vector3, visible_part: bool = true) -> MeshInstance3D:
	var part := MeshInstance3D.new()
	var mesh := BoxMesh.new()
	mesh.size = size
	part.mesh = mesh
	part.position = center
	part.visible = visible_part
	parent.add_child(part)
	part.owner = root
	return part


func packed_scene_contact(tests) -> void:
	var root_node := Node3D.new()
	var branch := Node3D.new()
	branch.position = Vector3(2, 1, -3)
	root_node.add_child(branch)
	branch.owner = root_node
	mesh_part(root_node, branch, Vector3(0, 1, 0), Vector3(1, 2, 1))
	mesh_part(root_node, branch, Vector3(3, 4, 0), Vector3(5, 4, 5))
	mesh_part(root_node, branch, Vector3(25, -10, 3), Vector3(10, 10, 10), false)
	var scene := PackedScene.new()
	tests.check(scene.pack(root_node) == OK, "Pack a two-tier plant with an invisible helper")
	root_node.free()
	var type := CrimsonFoliageType.new()
	type.source = scene
	var bounds := type.get_bounds()
	tests.check(bounds.position.is_equal_approx(Vector3(1.5, 1, -5.5)) and bounds.end.is_equal_approx(Vector3(7.5, 7, -0.5)),
			"Bounds include nested visible surfaces and omit hidden geometry")
	tests.check(type.get_contact_point().is_equal_approx(Vector3(2, 1, -3)), "Contact uses the trunk base rather than the offset canopy")
	type.auto_ground_contact = false
	tests.check(type.get_contact_point() == Vector3.ZERO, "Turning off automatic contact restores the authored pivot")


func spacing_across_chunks(tests) -> void:
	var type := prototype()
	type.min_spacing = 1.0
	var terrain := terrain_fixture(tests, type, 64, Vector2i(2, 1))
	tests.check(single(terrain, Vector3(63.75, 0, 32)) == 1, "Place on the first tile")
	tests.check(single(terrain, Vector3(64.25, 0, 32)) == 0, "Neighboring tile shares the minimum spacing constraint")
	tests.check(single(terrain, Vector3(65.0, 0, 32)) == 1, "A separated site in the neighboring tile remains valid")
	tests.check(terrain.get_foliage_chunks().size() == 2, "The placements are persisted in distinct chunks")
	terrain.free()


func reject_unsupported(tests) -> void:
	var type := prototype()
	var mesh := type.source as BoxMesh
	mesh.size = Vector3(4, 2, 4)
	type.support_max_drop = 0.15
	var terrain := terrain_fixture(tests, type)
	var hole := Vector3(33.5, 0, 33.5)
	terrain.apply_height_visibility_brush(hole, 0.1, true)
	var anchor := Vector3(32, 0, 32)
	tests.check(not terrain.sample_foliage_ground(Vector2(anchor.x, anchor.z)).is_empty(), "The center has ground above the foliage footprint")
	tests.check(single(terrain, anchor) == 0, "Support probes reject a footprint that exceeds the edge of a hole")
	terrain.apply_height_visibility_brush(hole, 0.1, false)
	tests.check(single(terrain, anchor) == 1, "Restoring the support lets the same asset place")
	terrain.free()


func stroke_patch(tests) -> void:
	var terrain := terrain_fixture(tests, prototype(), 64, Vector2i(2, 1))
	terrain.foliage_types = [terrain.foliage_types[0], prototype()]
	terrain.begin_foliage_stroke()
	tests.check(single(terrain, Vector3(20, 0, 20), 0) == 1, "Place one type in the first chunk")
	tests.check(single(terrain, Vector3(80, 0, 20), 1) == 1, "Place another type in the second chunk")
	var changes := terrain.finish_foliage_stroke()
	var painted := terrain.get_foliage_chunks()
	tests.check(painted.size() == 2 and changes.after.size() == 2, "The stroke records both chunks")
	terrain.apply_foliage_patch(changes.before)
	tests.check(terrain.get_foliage_chunks().is_empty() and terrain.get_foliage_statistics().instances == 0, "Undo removes both chunk records and counts")
	terrain.apply_foliage_patch(changes.after)
	tests.check(terrain.get_foliage_chunks() == painted and terrain.get_foliage_instance_count(0) == 1 and terrain.get_foliage_instance_count(1) == 1,
			"Redo restores both types and exact records")
	terrain.free()


func reapply_filters(tests) -> void:
	var type := prototype()
	var terrain := terrain_fixture(tests, type)
	tests.check(single(terrain) == 1, "Place while the elevation filter permits this site")
	type.elevation_range = Vector2(1, 10)
	tests.check(terrain.apply_foliage_brush(CENTER, 2.0, 1.0, 0.0, 0, CrimsonTerrain.FOLIAGE_REAPPLY, 1) == 1,
			"Reapply removes a placement after its type filter changes")
	tests.check(terrain.get_foliage_instance_count(0) == 0, "No stale foliage remains in the count")
	terrain.free()


func follow_sculpted_ground(tests) -> void:
	var terrain := terrain_fixture(tests, prototype())
	tests.check(single(terrain) == 1, "Place a seeded plant on flat ground")
	var before := records(terrain)
	var slope := Vector2(0.125, 0.0625)
	set_height_plane(terrain, 64, slope, 2.0)
	var afterward := records(terrain)
	tests.check(afterward.size() == 3 and afterward[0].is_equal_approx(Vector3(32, 8, 32)), "The anchor follows edited terrain heights")
	tests.check(afterward[1].is_equal_approx(Vector3(-slope.x, 1, -slope.y).normalized()), "The placement can realign to the edited surface")
	tests.check(afterward[2] == before[2], "Updating surface data preserves the original variation seed")
	terrain.free()


func mesh_receiver_patch(tests) -> void:
	var terrain := terrain_fixture(tests, prototype())
	var receiver := MeshInstance3D.new()
	receiver.mesh = BoxMesh.new()
	receiver.name = "Receiver"
	terrain.add_child(receiver)
	var path := terrain.get_path_to(receiver)
	var chunk := Vector2i.ZERO
	var placements := PackedVector3Array([Vector3(4, 5, 6), Vector3.UP, Vector3(19, 0, 0)])
	var seeded := {path: {chunk: {0: placements}}}
	terrain.begin_foliage_stroke()
	terrain.apply_foliage_patch(seeded)
	var snapshot := terrain.finish_foliage_stroke()
	tests.check(terrain.get_foliage_mesh_receivers() == seeded, "Mesh receiver placements retain their node path and local records")
	tests.check(terrain.get_foliage_chunks().is_empty() and terrain.get_foliage_instance_count(0) == 1,
			"Mesh records share instance counts without modifying terrain buckets")
	tests.check(terrain.get_foliage_statistics().render_instances == 1, "The mesh receiver creates an instance with the native batch renderer")
	terrain.begin_foliage_stroke()
	terrain.apply_foliage_patch(snapshot.before)
	terrain.finish_foliage_stroke()
	tests.check(terrain.get_foliage_mesh_receivers().is_empty() and terrain.get_foliage_instance_count(0) == 0,
			"Removing a receiver chunk updates persisted data and counts")
	tests.check(terrain.get_foliage_statistics().render_instances == 0, "Undo tears down the receiver render batch")
	terrain.free()


func duplicate_resource(tests) -> void:
	var type := prototype()
	type.resource_name = "Original"
	type.roll_range = Vector2(-5, 11)
	type.random_yaw = true
	type.random_pitch = 12.0
	type.collision_height = 2.1
	var copy := type.duplicate(true) as CrimsonFoliageType
	tests.check(copy.resource_name == type.resource_name and copy.roll_range == Vector2(-5, 11), "Duplicating a native resource retains authored rotation")
	tests.check(copy.yaw_range == Vector2(0, 360) and copy.pitch_range == Vector2(-12, 12), "Legacy rotation properties persist as current ranges")
	copy.collision_height = 0.8
	tests.check(is_equal_approx(type.collision_height, 2.1) and is_equal_approx(copy.collision_height, 0.8), "Duplicate properties are independently editable")


func source_cache(tests) -> void:
	var type := prototype()
	var old := type.get_bounds()
	var mesh := type.source as BoxMesh
	mesh.size = Vector3(2, 4, 3)
	var updated := type.get_bounds()
	tests.check(not old.is_equal_approx(updated) and updated.size.is_equal_approx(mesh.size), "A source mesh edit refreshes bounds")
	tests.check(type.get_contact_point().is_equal_approx(Vector3(0, -2, 0)), "The ground-contact cache is rebuilt with the resized mesh")
	type.source = null
	tests.check(not type.get_bounds().has_volume() and type.get_contact_point() == Vector3.ZERO, "Clearing the source clears previously cached geometry")


func sanitize_patch(tests) -> void:
	var terrain := terrain_fixture(tests, prototype())
	var valid := PackedVector3Array([CENTER, Vector3.UP, Vector3(31, 0, 0)])
	var chunk := Vector2i(1, 1)
	terrain.apply_foliage_patch({
		chunk: {0: valid, 1: PackedVector3Array([Vector3.ZERO]), -1: valid, "wrong type": valid},
		Vector2i(-1, 0): {0: valid},
		Vector2i(0, -1): {0: valid},
	})
	tests.check(terrain.get_foliage_chunks() == {chunk: {0: valid}}, "Invalid chunk keys, layer keys, and partial records are discarded")
	tests.check(terrain.get_foliage_statistics().instances == 1, "A rejected record never enters the native instance count")
	terrain.free()


func visibility_batch(tests) -> void:
	var type := prototype()
	type.collision_radius = 0.25
	type.collision_height = 1.25
	var terrain := terrain_fixture(tests, type)
	var point := CENTER + Vector3(0.5, 0, 0.5)
	terrain.begin_foliage_stroke()
	tests.check(single(terrain, point) == 1, "Place foliage with a collision proxy")
	terrain.finish_foliage_stroke()
	var base := terrain.get_foliage_statistics()
	tests.check(base.instances == 1 and base.render_instances == 1 and base.collision_instances == 1, "The native renderer creates the visible instance and proxy")
	terrain.begin_foliage_stroke()
	terrain.apply_height_visibility_brush(point, 0.15, true)
	terrain.finish_foliage_stroke()
	var hidden := terrain.get_foliage_statistics()
	tests.check(hidden.instances == 1 and hidden.render_instances == 0 and hidden.collision_instances == 0, "Cutting the ground hides render and collision while preserving the placement record")
	terrain.begin_foliage_stroke()
	terrain.apply_height_visibility_brush(point, 0.15, false)
	terrain.finish_foliage_stroke()
	var restored := terrain.get_foliage_statistics()
	tests.check(restored.instances == 1 and restored.render_instances == 1 and restored.collision_instances == 1, "Restoring the ground respawns both instance and proxy")
	terrain.free()
