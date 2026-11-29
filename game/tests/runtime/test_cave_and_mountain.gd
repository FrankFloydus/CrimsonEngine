extends RefCounted

const CAVE_EXTENSION := "res://addons/cave_native/cave_native.gdextension"
const MOUNTAIN_PRESETS := [
	"spire", "twin", "ridge", "massif", "horn", "alpineRange", "cirque", "glacialValley", "mesa",
]


func run(tests) -> void:
	var presets := CrimsonMountainGenerator.get_presets()
	var fingerprints := {}
	for preset: String in MOUNTAIN_PRESETS:
		tests.run_case("mountain preset " + preset, _mountain_preset.bind(tests, presets, fingerprints, preset))
	tests.run_case("mountain height, footprint and resolution", _mountain_dimensions.bind(tests))
	tests.run_case("mountain seed and retired snow geometry", _mountain_seed_and_snow.bind(tests))
	tests.run_case("mountain resource round trip", _mountain_resource_round_trip.bind(tests))
	tests.run_case("bundled mountains use projected snow", _bundled_mountain_snow.bind(tests))

	if not ClassDB.class_exists(&"CaveGraph"):
		GDExtensionManager.load_extension(CAVE_EXTENSION)
	var cave_available := ClassDB.class_exists(&"CaveGraph") and ClassDB.class_exists(&"CaveWorkshop") and ClassDB.class_exists(&"CaveWorkshopPoint")
	if not cave_available:
		tests.run_case("cave extension loads", func(): tests.check(false, "The cave native classes must be available."))
		return

	tests.run_case("cave graph connects a branching route", _cave_graph_branch.bind(tests))
	tests.run_case("cave graph rejects invalid topology", _cave_graph_topology_errors.bind(tests))
	tests.run_case("cave graph identifies the invalid segment and geometry", _cave_graph_segment_errors.bind(tests))
	tests.run_case("cave graph resource round trip", _cave_graph_round_trip.bind(tests))
	tests.run_case("cave workshop section dimensions change the shell", _cave_workshop_dimensions.bind(tests))
	tests.run_case("cave workshop stores transforms and point links", _cave_workshop_round_trip.bind(tests))
	tests.run_case("cave workshop rejects disconnected points", _cave_workshop_disconnected.bind(tests))


func _mountain_preset(tests, presets: Dictionary, fingerprints: Dictionary, preset: String) -> void:
	var size := Vector3(120, 74, 96)
	tests.check(presets.has(preset), "Preset is available to the generator.")
	var mesh := CrimsonMountainGenerator.generate({"preset": preset, "size": size, "resolution": 30, "seed": 14027})
	tests.check(mesh != null and mesh.get_surface_count() == 1, "Preset builds one mountain surface.")
	if mesh == null or mesh.get_surface_count() != 1:
		return
	var arrays := mesh.surface_get_arrays(0)
	var points: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
	var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	var uv: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV]
	tests.check(points.size() > 100 and points.size() == uv.size() and points.size() == normals.size(),
			"Mesh exports positions, normals and UVs for every vertex.")
	tests.check(arrays[Mesh.ARRAY_COLOR] == null, "New mountain meshes have no baked snow color array.")
	var valid_indices := indices.size() > 0 and indices.size() % 3 == 0
	for index in indices:
		valid_indices = valid_indices and index >= 0 and index < points.size()
	tests.check(valid_indices, "All triangle indices address valid vertices.")
	var valid_vertices := true
	for i in mini(points.size(), normals.size()):
		valid_vertices = valid_vertices and points[i].is_finite() and normals[i].is_normalized()
	tests.check(valid_vertices, "Positions are finite and physical normals are normalized.")
	var box := mesh.get_aabb()
	tests.check(box.size.is_equal_approx(size) and is_zero_approx(box.position.y), "Preset honors the requested XYZ dimensions and grounds its base.")
	var signature := hash(points)
	tests.check(not fingerprints.has(signature), "Geometry is distinct from other presets at the same seed, size and resolution.")
	fingerprints[signature] = preset


func _mountain_dimensions(tests) -> void:
	var options := {"preset": "ridge", "size": Vector3(94, 38, 121), "resolution": 24, "seed": 171}
	var coarse := CrimsonMountainGenerator.generate(options)
	options.resolution = 48
	var fine := CrimsonMountainGenerator.generate(options)
	options.size = Vector3(184, 89, 34)
	var scaled := CrimsonMountainGenerator.generate(options)
	tests.check(coarse != null and fine != null and scaled != null, "Coarse, fine and nonuniform configurations generate a mesh.")
	if coarse == null or fine == null or scaled == null:
		return
	tests.check(coarse.get_aabb().size.is_equal_approx(fine.get_aabb().size), "Increasing resolution leaves the dimensions intact.")
	tests.check(fine.surface_get_array_index_len(0) > coarse.surface_get_array_index_len(0), "Increasing resolution adds actual geometry.")
	tests.check(scaled.get_aabb().size.is_equal_approx(options.size), "Nonuniform dimensions are applied independently to all axes.")
	var defaults: Dictionary = CrimsonMountainGenerator.get_presets()["spire"]
	var fallback := CrimsonMountainGenerator.generate({"preset": "missing preset", "size": Vector3(-2, NAN, 43), "resolution": 24})
	var original_size: Vector3 = defaults.size
	tests.check(fallback != null and fallback.get_aabb().size.is_equal_approx(Vector3(original_size.x, original_size.y, 43)),
			"Missing presets and individual invalid dimensions use the generator's defaults.")


func _mountain_seed_and_snow(tests) -> void:
	var options := {"preset": "horn", "resolution": 30, "seed": 14027}
	var bare_mesh := CrimsonMountainGenerator.generate(options)
	var identical_mesh := CrimsonMountainGenerator.generate(options)
	options.seed = 14028
	var new_seed_mesh := CrimsonMountainGenerator.generate(options)
	options.snow = 1.0
	options.snowline = 0.8
	options.snow_slide_angle = 30.0
	var snowy_mesh := CrimsonMountainGenerator.generate(options)
	tests.check(bare_mesh != null and identical_mesh != null and new_seed_mesh != null and snowy_mesh != null, "All seed and snow variants generate geometry.")
	if bare_mesh == null or identical_mesh == null or new_seed_mesh == null or snowy_mesh == null:
		return
	var bare := bare_mesh.surface_get_arrays(0)
	var new_seed := new_seed_mesh.surface_get_arrays(0)
	var snowy := snowy_mesh.surface_get_arrays(0)
	tests.check(bare == identical_mesh.surface_get_arrays(0), "Identical settings generate repeatable full mesh arrays.")
	tests.check(bare[Mesh.ARRAY_VERTEX] != new_seed[Mesh.ARRAY_VERTEX], "Changing the seed changes the actual geometry.")
	tests.check(snowy == new_seed, "Retired snow settings do not alter generated geometry.")
	var preset: Dictionary = CrimsonMountainGenerator.get_presets()["horn"]
	tests.check(not preset.has("snow") and not preset.has("snowline") and not preset.has("snow_slide_angle"),
			"Shape presets contain only geometry controls.")


func _mountain_resource_round_trip(tests) -> void:
	var mesh := CrimsonMountainGenerator.generate({"preset": "mesa", "resolution": 24, "size": Vector3(89, 51, 33), "seed": 7})
	tests.check(mesh != null, "The source mountain generates a mesh.")
	if mesh == null:
		return
	var node := MeshInstance3D.new()
	node.mesh = mesh
	var material := LegacySpecularMaterial3D.new()
	var projection := SnowProjection.new()
	projection.coverage = 0.64
	projection.maximum_slope_degrees = 58.0
	material.snow_projection = projection
	mesh.surface_set_material(0, material)
	node.material_override = material
	node.transform = Transform3D(Basis.from_euler(Vector3(0.1, -0.4, 0.3)).scaled(Vector3(1.2, 0.9, 0.8)), Vector3(35, 8, -20))
	var packed := PackedScene.new()
	tests.check(packed.pack(node) == OK, "A generated mountain can be packed into its authoring scene.")
	var loaded := _round_trip(tests, packed, "mountain.tscn") as PackedScene
	if loaded != null:
		var clone := loaded.instantiate() as MeshInstance3D
		tests.check(clone != null and clone.transform.is_equal_approx(node.transform), "Reloading the scene preserves placement, orientation and scale.")
		if clone != null:
			tests.check(clone.mesh != null and clone.mesh.surface_get_arrays(0) == mesh.surface_get_arrays(0),
					"Geometry, normals and UVs survive serialization.")
			var saved_material := clone.material_override as LegacySpecularMaterial3D
			tests.check(saved_material != null and saved_material.next_pass == null, "The authored mountain has one Legacy material.")
			if saved_material != null:
				var saved_projection := saved_material.snow_projection
				tests.check(saved_projection != null and is_equal_approx(saved_projection.coverage, 0.64)
						and is_equal_approx(saved_projection.maximum_slope_degrees, 58.0), "Projection controls survive serialization.")
			clone.free()
	node.free()


func _bundled_mountain_snow(tests) -> void:
	for variant: String in ["spire-1", "spire-2", "massif-1"]:
		var path := "res://world/mountains/mountain-%s.tscn" % variant
		var scene := ResourceLoader.load(path, "PackedScene") as PackedScene
		tests.check(scene != null, "%s scene loads." % variant.capitalize())
		if scene == null:
			continue
		var mountain := scene.instantiate() as MeshInstance3D
		tests.check(mountain != null, "The authored mountain is directly placeable.")
		if mountain == null:
			continue
		var material := mountain.material_override as LegacySpecularMaterial3D
		tests.check(material != null and mountain.mesh != null and mountain.mesh.surface_get_material(0) == material
				and material.next_pass == null, "Scene and mesh share the same opaque Legacy material.")
		if material != null:
			var projection := material.snow_projection
			tests.check(projection != null and projection.coverage > 0.0
					and projection.albedo_texture != null and projection.normal_texture != null
					and projection.detail_normal_texture != null and projection.noise_repeat_metres > 0.0
					and projection.noise_repeat_metres < projection.texture_repeat_metres,
					"Projected snow has coverage, its three textures, and finer breakup than its base repeat.")
		mountain.free()


func _round_trip(tests, resource: Resource, filename: String) -> Resource:
	var path := "user://crimson_native_test_%s_%s_%s" % [OS.get_process_id(), Time.get_ticks_usec(), filename]
	var saved := ResourceSaver.save(resource, path)
	tests.check(saved == OK, "Resource can be saved to a temporary test file.")
	if saved != OK:
		return null
	var loaded := ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE)
	tests.check(loaded != null, "Saved resource can be loaded from disk.")
	tests.check(DirAccess.remove_absolute(path) == OK, "Temporary test file was removed.")
	return loaded


func _new_graph() -> Resource:
	var graph := ClassDB.instantiate(&"CaveGraph") as Resource
	var points: Array[Dictionary] = [
		{"id": "entry", "role": "entry", "position": Vector3(-7, 0, 0)},
		{"id": "fork", "position": Vector3(0, 0.4, 0), "width_scale": 1.2},
		{"id": "east", "position": Vector3(7, 0.9, 0)},
		{"id": "branch", "position": Vector3(2, 0.4, 6), "ceiling_scale": 1.3},
	]
	var passages: Array[Dictionary] = [
		{"id": "main", "points": PackedStringArray(["east", "fork", "entry"]), "mode": 0},
		{"id": "room", "points": PackedStringArray(["fork", "branch"]), "mode": 2},
	]
	graph.set(&"points", points)
	graph.set(&"passages", passages)
	return graph


func _cave_graph_branch(tests) -> void:
	var graph := _new_graph()
	var validation: Dictionary = graph.call(&"validate_layout")
	tests.check(validation.get("valid", false), "The connected tunnel and chamber accept an entry authored in reverse order. " + str(validation))
	tests.check(graph.call(&"get_segment_issues").is_empty(), "The connected routes report no invalid sections.")


func _cave_graph_topology_errors(tests) -> void:
	var graph := _new_graph()
	var passages: Array[Dictionary] = graph.get(&"passages")
	passages[1]["points"] = PackedStringArray(["fork", "missing"])
	graph.set(&"passages", passages)
	var validation: Dictionary = graph.call(&"validate_layout")
	tests.check("missing point 'missing'" in validation.get("error", ""), "Validation identifies the missing waypoint by ID.")

	graph = _new_graph()
	var points: Array[Dictionary] = graph.get(&"points")
	points.append({"id": "isolated", "position": Vector3(9, 0, 6)})
	graph.set(&"points", points)
	passages = graph.get(&"passages")
	passages[1]["points"] = PackedStringArray(["branch", "isolated"])
	graph.set(&"passages", passages)
	validation = graph.call(&"validate_layout")
	tests.check("does not connect to Entry" in validation.get("error", ""), "Validation rejects an isolated chamber passage.")

	graph = _new_graph()
	passages = graph.get(&"passages")
	passages[0]["points"] = PackedStringArray(["fork", "entry", "east"])
	graph.set(&"passages", passages)
	validation = graph.call(&"validate_layout")
	tests.check("endpoint" in validation.get("error", ""), "An entry point in the middle of a passage is rejected.")


func _cave_graph_segment_errors(tests) -> void:
	var graph := _new_graph()
	var points: Array[Dictionary] = graph.get(&"points")
	points[3]["position"] = Vector3(0.1, 6.0, 0.1)
	graph.set(&"points", points)
	var issues: Array[Dictionary] = graph.call(&"get_segment_issues")
	var by_code := {}
	for issue in issues:
		by_code[issue.code] = issue
	tests.check(by_code.has("short_segment") and by_code.has("steep_segment"), "One steep, short passage reports both constraints.")
	if by_code.has("steep_segment"):
		var steep: Dictionary = by_code.steep_segment
		tests.check(steep.passage_id == "room" and steep.from_id == "fork" and steep.to_id == "branch", "The issue identifies the affected route and endpoints.")
		tests.check(steep.slope_degrees > steep.limit_degrees and steep.required_run_m > steep.run_m, "The issue quantifies the grade and the run needed to fix it.")
	var result: Dictionary = graph.call(&"validate_layout")
	tests.check(not result.get("valid", false), "The full compiler rejects the same invalid geometry.")

	graph = _new_graph()
	var stairs: Array[Dictionary] = [{"id": "stairs", "points": PackedStringArray(["entry", "east"]), "mode": 1}]
	points = graph.get(&"points")
	points[2]["position"] = Vector3(7, 0, 0)
	graph.set(&"points", points)
	graph.set(&"passages", stairs)
	issues = graph.call(&"get_segment_issues")
	tests.check(issues.any(func(issue: Dictionary) -> bool: return issue.code == "stair_rise" and issue.rise_m < issue.required_rise_m),
			"A flat stair route reports the required landing rise.")


func _cave_graph_round_trip(tests) -> void:
	var graph := _new_graph()
	var restored := _round_trip(tests, graph, "cave_graph.tres")
	if restored == null:
		return
	tests.check(restored.is_class(&"CaveGraph"), "The restored resource uses the native CaveGraph class.")
	tests.check(restored.get(&"points") == graph.get(&"points") and restored.get(&"passages") == graph.get(&"passages"),
			"Point roles, dimensions, positions, passage modes and links survive serialization.")
	var validation: Dictionary = restored.call(&"validate_layout")
	tests.check(validation.get("valid", false), "The loaded graph compiles into the same connected route.")


func _workshop(width: float, height: float, connected := true) -> Node3D:
	var workshop := ClassDB.instantiate(&"CaveWorkshop") as Node3D
	workshop.name = "Workshop"
	workshop.set(&"seed", 138)
	workshop.set(&"rock_material", LegacySpecularMaterial3D.new())
	var first := ClassDB.instantiate(&"CaveWorkshopPoint") as Node3D
	first.name = "Start"
	first.set(&"width", width)
	first.set(&"height", height)
	workshop.add_child(first)
	first.owner = workshop
	var second := ClassDB.instantiate(&"CaveWorkshopPoint") as Node3D
	second.name = "Bend"
	second.position = Vector3(0, 0.25, 5)
	second.set(&"width", width)
	second.set(&"height", height)
	if connected:
		second.set(&"previous", NodePath("../Start"))
	workshop.add_child(second)
	second.owner = workshop
	return workshop


func _cave_workshop_dimensions(tests) -> void:
	var tight := _workshop(2.2, 2.0)
	var wide := _workshop(4.8, 3.5)
	tests.root.add_child(tight)
	tests.root.add_child(wide)
	var tight_mesh := tight.call(&"get_full_mesh") as ArrayMesh
	var wide_mesh := wide.call(&"get_full_mesh") as ArrayMesh
	tests.check(tight_mesh != null and wide_mesh != null, "Both authored passage dimensions generate a complete shell.")
	if tight_mesh != null and wide_mesh != null:
		var tight_box := tight_mesh.get_aabb()
		var wide_box := wide_mesh.get_aabb()
		tests.check(wide_box.size.x > tight_box.size.x + 1.0 and wide_box.size.y > tight_box.size.y + 1.0,
				"Wider and taller points enlarge the actual shell in the cross section.")
		var hit: Dictionary = wide.call(&"pick_surface", Vector3(0, 1.2, 2.5), Vector3.DOWN)
		tests.check(hit.has("position") and hit.has("normal"), "A ray inside the generated shell can pick the floor.")
		if hit.has("normal"):
			tests.check(hit.normal.y > 0.5 and hit.distance > 0.0, "Floor pick returns an upward-facing surface below the ray origin.")
	tight.free()
	wide.free()


func _cave_workshop_round_trip(tests) -> void:
	var workshop := _workshop(3.1, 2.7)
	workshop.transform = Transform3D(Basis(Vector3.UP, 0.65), Vector3(12, 3, -15))
	var packed := PackedScene.new()
	tests.check(packed.pack(workshop) == OK, "Authored Workshop and owned points can be packed.")
	var loaded := _round_trip(tests, packed, "workshop.tscn") as PackedScene
	if loaded != null:
		var clone := loaded.instantiate() as Node3D
		tests.check(clone != null, "The saved scene instantiates a workshop node.")
		if clone == null:
			workshop.free()
			return
		tests.root.add_child(clone)
		var end := clone.get_node_or_null("Bend") as Node3D
		tests.check(clone.transform.is_equal_approx(workshop.transform), "Workshop placement and orientation survive serialization.")
		tests.check(end != null and end.get(&"previous") == NodePath("../Start") and is_equal_approx(end.get(&"width"), 3.1)
				and is_equal_approx(end.get(&"height"), 2.7), "The reloaded point retains its route link and dimensions.")
		var generated := clone.call(&"get_generated") as Node3D
		tests.check(clone.call(&"is_preview_current") and generated != null, "Reentering the scene rebuilds geometry from the authored points.")
		if generated != null:
			tests.check(generated.global_transform.is_equal_approx(clone.global_transform), "Generated shell inherits the authored transform.")
			var collision := generated.get_node_or_null("CaveCollision") as StaticBody3D
			tests.check(collision != null and collision.get_child_count() == 1 and collision.get_child(0) is CollisionShape3D
					and collision.get_child(0).shape != null,
					"Runtime shell has collision built from the generated mesh.")
		clone.free()
	workshop.free()


func _cave_workshop_disconnected(tests) -> void:
	var workshop := _workshop(3.0, 2.5, false)
	tests.root.add_child(workshop)
	tests.check(not workshop.call(&"is_preview_current") and workshop.call(&"get_full_mesh") == null,
			"Unconnected points create no cave geometry.")
	tests.check("connected points" in workshop.call(&"get_preview_error"), "The native workshop reports why it cannot build the passage.")
	workshop.free()
