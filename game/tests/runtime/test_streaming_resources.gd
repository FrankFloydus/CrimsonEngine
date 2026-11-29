extends RefCounted

const WaterFX := "res://world/environment/water-fx/"
const RIVER_POINTS := [Vector3(0.0, 5.0, 0.0), Vector3(0.0, 1.0, 96.0)]
const WATER_RANGES := {
	&"optical_fog_near": Vector2(-1000.0, 1000.0),
	&"optical_fog_far": Vector2(0.0, 1000.0),
	&"optical_fog_exponent": Vector2(0.1, 8.0),
	&"reflectivity": Vector2(0.0, 1.0),
	&"fresnel_f0": Vector2(0.0, 1.0),
	&"reflection_normal_strength": Vector2(0.0, 2.0),
	&"refraction_displacement": Vector2(0.0, 5.0),
	&"reflection_depth_weight": Vector2(0.0, 1.0),
	&"refraction_depth_weight": Vector2(0.0, 1.0),
	&"normal_depth_weight": Vector2(0.0, 1.0),
	&"specular_depth_weight": Vector2(0.0, 1.0),
	&"sun_specular_power": Vector2(1.0, 8192.0),
	&"sun_specular_magnitude": Vector2(0.0, 32.0),
	&"sparkle_power": Vector2(1.0, 8192.0),
	&"sparkle_magnitude": Vector2(0.0, 32.0),
}


func run(tests) -> void:
	_test_streaming_grid(tests)
	await _test_streaming_runtime(tests)
	_test_water_profiles(tests)
	_test_river_course(tests)
	_test_point_storage(tests)
	await _test_starter_scenes(tests)


func _test_streaming_grid(tests) -> void:
	var world := StreamingWorld.new()
	for size: int in [8, 32, 125, 256, 511, 2048]:
		for edges: Vector2i in [Vector2i(1, 1), Vector2i(size - 1, size), Vector2i(size, size + 1), Vector2i(size + 1, size - 1), Vector2i(size * 3, size * 2), Vector2i(size * 3 + 1, size * 2 - 1)]:
			tests.run_case("grid / %s with %d m cells" % [edges, size], func() -> void:
				world.world_size = edges
				world.cell_size = size
				var count := world.get_cell_count()
				var expected := Vector2i(ceili(float(edges.x) / size), ceili(float(edges.y) / size))
				tests.check(count == expected, "Partial cells cover the final metre on each axis")
				var last := count - Vector2i.ONE
				world.test_cells = PackedInt64Array([last.x, last.y, count.x, count.y])
				tests.check(world.has_test_cell(last) and world.has_authored_cell(last), "The last cell is usable, including partial cells")
				tests.check(not world.has_test_cell(count) and not world.has_authored_cell(count), "Coordinates just beyond the world do not load")
			)
	tests.run_case("grid / malformed world dimensions", func() -> void:
		world.world_size = Vector2i(-1, 1000050)
		world.cell_size = 0
		world.load_distance = -10
		tests.check(world.world_size == Vector2i(1, 1000000) and world.cell_size == 8 and world.load_distance == 0, "Streaming clamps unsupported dimensions")
		world.cell_size = 3000
		world.load_distance = 10000
		tests.check(world.cell_size == 2048 and world.load_distance == 8192, "Streaming clamps the upper cell and loading limits")
	)
	tests.run_case("grid / authored cells normalize and react to resizes", func() -> void:
		world.world_size = Vector2i(48, 32)
		world.cell_size = 16
		world.test_cells = PackedInt64Array([1, 0, 1, 0, -1, 2, 2, 1, 0])
		tests.check(world.test_cells == PackedInt64Array([1, 0, 2, 1]), "Duplicate pairs, negative coordinates and dangling values are removed")
		world.world_size = Vector2i(32, 32)
		tests.check(not world.has_authored_cell(Vector2i(2, 1)), "Shrinking immediately removes out-of-bounds authoring data from the active index")
		world.world_size = Vector2i(48, 32)
		tests.check(world.has_authored_cell(Vector2i(2, 1)), "Expanding restores existing authored cells")
	)
	tests.run_case("grid / adding a clipped rectangle preserves existing cells", func() -> void:
		world.world_size = Vector2i(48, 32)
		world.cell_size = 16
		world.test_cells = PackedInt64Array([1, 0, 2, 1])
		var selection := Rect2i(-1, -1, 3, 3)
		var expected := PackedInt64Array([1, 0, 2, 1, 0, 0, 0, 1, 1, 1])
		tests.check(world.get_test_cells_with_region(selection) == expected, "Region preview adds each in-bounds cell once")
		tests.check(world.test_cells.size() == 4, "Preview leaves saved coordinates available for undo")
		world.fill_test_cells(selection)
		world.fill_test_cells(selection)
		tests.check(world.test_cells == expected, "Applying the same region twice is idempotent")
	)
	world.free()


func _test_streaming_runtime(tests) -> void:
	var stage := Node3D.new()
	var world := StreamingWorld.new()
	world.name = "StreamingWorld"
	world.position = Vector3(100.0, 0.0, 200.0)
	world.world_size = Vector2i(192, 128)
	world.cell_size = 16
	world.load_distance = 0
	world.streaming_source = ^"../Player"
	world.test_cells = PackedInt64Array([0, 0, 5, 3])
	var source := Node3D.new()
	source.name = "Player"
	source.position = world.position + Vector3(5.0, 2.0, 8.0)
	stage.add_child(source)
	stage.add_child(world)

	tests.begin_case("streaming / initial authored tile loads in the game")
	tests.root.add_child(stage)
	await tests.physics_frame
	await tests.process_frame
	var diagnostics := world.get_diagnostics()
	tests.check(diagnostics.active_cells == 1 and diagnostics.cell == Vector2i.ZERO, "The starting tile loads at runtime with no heightfield")
	tests.check(diagnostics.origin_shifts == 0, "The origin stays at zero before the rebase threshold")
	tests.end_case()

	tests.begin_case("streaming / origin rebase preserves authored position and replaces the active tile")
	var shifts: Array[Vector3] = []
	world.origin_shifted.connect(func(offset: Vector3) -> void: shifts.append(offset))
	var authored := Vector3(85.0, 2.0, 55.0)
	source.global_position = world.to_global(authored)
	# Let the loader attach the next tile and retire the previous one.
	for frame in range(3):
		await tests.physics_frame
	await tests.process_frame
	diagnostics = world.get_diagnostics()
	tests.check(diagnostics.cell == Vector2i(5, 3) and diagnostics.origin_cell == Vector2i(5, 3), "Crossing the threshold shifts the origin to the current authored cell")
	tests.check(shifts == [Vector3(80.0, 0.0, 48.0)], "Rebase emits the world-local offset once")
	tests.check((world.to_local(source.global_position) + world.get_origin_offset()).is_equal_approx(authored), "World translation and rebasing preserve the authored player coordinates")
	tests.check(diagnostics.active_cells == 1 and diagnostics.loads == 2 and diagnostics.unloads == 1, "Moving between non-neighboring cells loads the new tile and unloads the old one")
	tests.end_case()
	stage.free()


func _test_water_profiles(tests) -> void:
	for field: StringName in WATER_RANGES:
		var bounds: Vector2 = WATER_RANGES[field]
		tests.run_case("water profile / %s bounds and change notification" % field, func() -> void:
			var profile := CrimsonWaterProfile.new()
			profile.set(field, bounds.x)
			var changes := [0]
			profile.changed.connect(func() -> void: changes[0] += 1)
			profile.set(field, bounds.y + 1.0)
			tests.check(is_equal_approx(profile.get(field), bounds.y), "The C++ property enforces its upper bound")
			profile.set(field, bounds.x - 1.0)
			tests.check(is_equal_approx(profile.get(field), bounds.x), "The C++ property enforces its lower bound")
			profile.set(field, lerpf(bounds.x, bounds.y, 0.5))
			profile.set(field, profile.get(field))
			tests.check(changes[0] == 3, "Each real change notifies listeners once, and repeating a value does not notify")
		)
	for field: StringName in [&"shallow_color", &"deep_color", &"reflection_tint"]:
		tests.run_case("water profile / %s color limits" % field, func() -> void:
			var profile := CrimsonWaterProfile.new()
			profile.set(field, Color(-0.2, 0.6, 1.3, 0.2))
			tests.check(profile.get(field).is_equal_approx(Color(0.0, 0.6, 1.0, 1.0)), "The resource clamps channels and ignores alpha for optical colors")
		)
	for path: String in ["res://world/environment/inland_river_water.tres", "res://world/environment/coast_water.tres", WaterFX + "waterfall/assets/materials/water-profile.tres"]:
		tests.run_case("water profile / loads %s" % path.get_file(), func() -> void:
			var profile := load(path) as CrimsonWaterProfile
			tests.check(profile != null, "The scene's profile retains its registered native resource type")
			if profile == null:
				return
			tests.check(profile.optical_fog_near < profile.optical_fog_far, "The authored fog distances describe a positive depth interval")
			var copy := profile.duplicate() as CrimsonWaterProfile
			for field: StringName in WATER_RANGES:
				tests.check(is_equal_approx(profile.get(field), copy.get(field)), "%s is preserved when making a reusable tuning copy" % field)
			copy.shallow_color = Color.MAGENTA
			tests.check(not profile.shallow_color.is_equal_approx(copy.shallow_color), "A tuning copy leaves the original resource intact")
		)


func _test_river_course(tests) -> void:
	var river := CrimsonRiver.new()
	river.points = PackedVector3Array(RIVER_POINTS)
	river.default_width = 14.0
	var transforms := [
		Transform3D.IDENTITY,
		Transform3D(Basis(Vector3.UP, PI / 3.0), Vector3(-42.0, 27.0, 188.0)),
		Transform3D(Basis(Vector3.UP, -PI / 4.0) * Basis.from_scale(Vector3(2.25, 1.5, 0.6)), Vector3(110.0, -8.0, 75.0)),
	]
	for transform: Transform3D in transforms:
		river.transform = transform
		for widths: PackedFloat32Array in [PackedFloat32Array([4.0, 12.0]), PackedFloat32Array([4.0]), PackedFloat32Array()]:
			river.widths = widths
			for progress: float in [-0.25, 0.0, 0.125, 0.5, 0.875, 1.0, 1.25]:
				tests.run_case("river / transform %d with %d widths at %0.3f" % [transforms.find(transform), widths.size(), progress], func() -> void:
					var outside := Vector3(3.25, 40.0, 0.0)
					var query := transform * (RIVER_POINTS[0].lerp(RIVER_POINTS[1], progress) + outside)
					var sample := river.sample_course(query)
					var along := clampf(progress, 0.0, 1.0)
					tests.check(not sample.is_empty(), "An open river has a usable course")
					if sample.is_empty():
						return
					var expected_center: Vector3 = transform * RIVER_POINTS[0].lerp(RIVER_POINTS[1], along)
					tests.check(sample.position.distance_to(expected_center) < 0.001, "Sampling finds the horizontal nearest point and preserves the profile elevation")
					tests.check(sample.direction.distance_to(transform.basis.z.normalized()) < 0.001, "Sample direction follows the transformed downstream path")
					tests.check(sample.segment == 0 and absf(sample.progress - along) < 0.001, "Course progress clips at the endpoints")
					var start_width := widths[0] if widths.size() > 0 else river.default_width
					var end_width := widths[1] if widths.size() > 1 else river.default_width
					var expected_width := lerpf(start_width, end_width, along) * transform.basis.x.length()
					tests.check(absf(sample.width - expected_width) < 0.001, "Section width interpolates explicit and fallback widths in world space")
				)
	tests.run_case("river / degenerate course and invalid query", func() -> void:
		tests.check(river.sample_course(Vector3(INF, 0.0, 0.0)).is_empty(), "A non-finite query does not produce a sample")
		river.points = PackedVector3Array([Vector3.ZERO])
		tests.check(river.sample_course(Vector3.ZERO).is_empty(), "One point has no downstream segment")
		river.points = PackedVector3Array([Vector3.ZERO, Vector3.UP * 10.0])
		tests.check(river.sample_course(Vector3.ZERO).is_empty(), "A zero-length plan-view section has no horizontal course")
	)
	river.free()


func _test_point_storage(tests) -> void:
	tests.run_case("river / normal point transforms persist in a packed scene", func() -> void:
		var river := CrimsonRiver.new()
		river.name = "RiverFixture"
		var first := CrimsonRiverPoint.new()
		var second := CrimsonRiverPoint.new()
		first.name = "Upstream"
		second.name = "Downstream"
		river.add_child(first)
		river.add_child(second)
		first.owner = river
		second.owner = river
		first.set_section_width(4.0)
		second.position = Vector3(0.0, 6.5, 24.0)
		second.scale = Vector3(6.0, 9.0, 12.0)
		river.use_point_nodes = true
		tests.check(first.get_point_index() == 0 and second.get_point_index() == 1, "Point order follows scene child order")
		tests.check(is_equal_approx(river.widths[1], 9.0), "Standard nonuniform scale sets the cross-section width")
		second.position.y += 2.0
		tests.check(is_equal_approx(river.points[1].y, 8.5), "A normal vertical move edits the river height")
		var packed := PackedScene.new()
		tests.check(packed.pack(river) == OK, "The designer's scene packs successfully")
		var copy := packed.instantiate() as CrimsonRiver
		tests.check(copy != null and copy.use_point_nodes, "The scene loads in authored point mode")
		if copy != null:
			var point := copy.get_point_edit_node(1) as Node3D
			tests.check(point != null and point.position.is_equal_approx(second.position) and point.scale.is_equal_approx(second.scale), "Point height and width survive a scene reload")
			copy.free()
		river.free()
	)


func _test_starter_scenes(tests) -> void:
	for path: String in ["res://world/streaming_world.tscn", "res://world/landscape_world.tscn"]:
		tests.run_case("scene / %s weather dependencies" % path.get_file(), func() -> void:
			var scene := load(path) as PackedScene
			tests.check(scene != null, "Saved world loads as a packed scene")
			if scene == null:
				return
			# Read the persisted scene structure without starting the full landscape.
			var state := scene.get_state()
			var paths := {}
			for index in range(state.get_node_count()):
				var path_from_root := String(state.get_node_path(index)).trim_prefix("./")
				paths[path_from_root] = state.get_node_type(index)
			for required: String in ["PlayerCharacter", "WorldEnvironment", "DirectionalLight3D", "Weather"]:
				tests.check(paths.has(required), "%s is an authored sibling of the weather controller" % required)
			if paths.has("StreamingWorld"):
				tests.check(paths["StreamingWorld"] == &"StreamingWorld", "The optional streaming sibling uses the native node type")
		)

	tests.run_case("scene / native river starter", func() -> void:
		var scene := load(WaterFX + "river/river-starter.tscn") as PackedScene
		var river := scene.instantiate() as CrimsonRiver
		tests.check(river.water_profile != null and river.cascade_foam_texture != null, "The river starter references the optical profile and foam texture")
		tests.check(river.points.size() > 2 and river.widths.size() == river.points.size(), "Every authored starter point has an editable section")
		tests.check(river.has_node("RockContactEffects"), "The river starter has an attach point for reusable rock effects")
		river.free()
	)

	tests.begin_case("scene / spline starter updates its generated runtime course")
	var spline := (load(WaterFX + "river/spline-river.tscn") as PackedScene).instantiate() as Path3D
	tests.root.add_child(spline)
	await tests.process_frame
	var generated: CrimsonRiver = spline.call("get_river_surface")
	tests.check(generated != null and generated.points.size() > spline.curve.point_count, "Runtime expands sparse path anchors into a sampled course")
	if generated != null:
		tests.check(generated.water_profile == spline.get("water_profile"), "Generated water uses the authored profile")
		spline.set("width", 7.0)
		await tests.process_frame
		tests.check(is_equal_approx(generated.default_width, 7.0) and is_equal_approx(generated.widths[0], 7.0), "Editing width reaches the native runtime course")
	spline.free()
	tests.end_case()

	tests.run_case("scene / waterfall starter exposes editable impact layers", func() -> void:
		var scene := load(WaterFX + "waterfall/waterfall-starter.tscn") as PackedScene
		var waterfall := scene.instantiate()
		var pool := waterfall.get_node_or_null("Impact/Pool/ReceivingPoolEffect") as Marker3D
		var splash := waterfall.get_node_or_null("Impact/ShortSplash") as GPUParticles3D
		tests.check(pool != null and pool.get("receiving_surface") != null and pool.get("waterfall_transition") != null, "The editable marker controls impact water and the transition surface")
		tests.check(splash != null and splash.amount > 0 and splash.draw_pass_1 != null, "Short splash has a dedicated particle layer and draw mesh")
		waterfall.free()
	)

	tests.begin_case("scene / rock contact independently controls surface and airborne effects")
	var rock := (load(WaterFX + "river/rock-contact.tscn") as PackedScene).instantiate() as Marker3D
	tests.root.add_child(rock)
	var foam := rock.get_node("SurfaceFoamAndWake") as MeshInstance3D
	var drops := rock.get_node("AirborneSplashDrops") as Node3D
	tests.check(foam.mesh != null and drops.visible, "Runtime builds the foam footprint and enables the authored splash layer")
	rock.set("rock_size", Vector2(2.4, 1.8))
	rock.set("flow_speed", 0.0)
	rock.set("splash_enabled", false)
	await tests.process_frame
	var material := foam.material_override as ShaderMaterial
	tests.check(material.get_shader_parameter(&"rock_radii").is_equal_approx(Vector2(1.2, 0.9)), "Rock dimensions reach the surface material in metres")
	tests.check(is_zero_approx(material.get_shader_parameter(&"flow_speed")), "Still water stops the contact film from scrolling")
	tests.check(not drops.visible and foam.mesh != null, "Disabling airborne splash keeps the independently editable foam footprint")
	rock.free()
	tests.end_case()
