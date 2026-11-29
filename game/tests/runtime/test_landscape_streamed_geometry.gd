extends RefCounted

const CELLS := Vector2i(3, 2)
const STITCH_NORMAL := Vector3(-0.2, 1, -0.12)


func run(tests) -> void:
	for quads: int in [7, 63]:
		await _test_streamed_seam(tests, quads)
	await _test_standalone_runtime(tests)


func _height(x: int, z: int) -> float:
	return x * 0.1 + 2.0 * sin(z * 0.28)


func _write_synthetic_bake(ground: CrimsonTerrain, quads: int, coarse: int) -> bool:
	var directory := ground.storage_path
	if DirAccess.make_dir_recursive_absolute(directory) != OK:
		return false
	var image := Image.create_empty(CELLS.x * coarse + 1, CELLS.y * coarse + 1, false, Image.FORMAT_RF)
	for z in image.get_height():
		for x in image.get_width():
			var sample_x := roundi(float(x) * quads / coarse)
			var sample_z := roundi(float(z) * quads / coarse)
			image.set_pixel(x, z, Color(_height(sample_x, sample_z), 0, 0))
	var horizontal := PackedFloat32Array()
	var vertical := PackedFloat32Array()
	for line in range(CELLS.y + 1):
		for x in range(CELLS.x * quads + 1):
			horizontal.append(_height(x, line * quads))
	for line in range(CELLS.x + 1):
		for z in range(CELLS.y * quads + 1):
			vertical.append(_height(line * quads, z))
	var normals_x := PackedVector3Array()
	var normals_z := PackedVector3Array()
	normals_x.resize(horizontal.size())
	normals_z.resize(vertical.size())
	normals_x.fill(STITCH_NORMAL.normalized())
	normals_z.fill(STITCH_NORMAL.normalized())
	image.set_meta(&"terrain_height_segments_per_cell", quads)
	image.set_meta(&"terrain_distant_segments_per_cell", coarse)
	image.set_meta(&"terrain_landscape_quad_diagonal", true)
	image.set_meta(&"terrain_edge_x", horizontal)
	image.set_meta(&"terrain_edge_z", vertical)
	image.set_meta(&"terrain_edge_normals_x", normals_x)
	image.set_meta(&"terrain_edge_normals_z", normals_z)
	image.set_meta(&"terrain_inactive_components", [Vector2i(2, 1)])
	var tile := Node3D.new()
	tile.name = "LoadedDetail"
	var packed := PackedScene.new()
	var ready := packed.pack(tile) == OK and ResourceSaver.save(packed, ground.get_cell_scene_path(Vector2i.ZERO)) == OK
	tile.free()
	return ready and ResourceSaver.save(image, ground.get_distant_heightfield_path()) == OK


func _test_streamed_seam(tests, quads: int) -> void:
	var stage := Node3D.new()
	var world := StreamingWorld.new()
	var cell_size := quads * 2
	world.world_size = CELLS * cell_size
	world.cell_size = cell_size
	world.load_distance = 0
	world.streaming_source = ^"../Source"
	stage.add_child(world)
	var source := Node3D.new()
	source.name = "Source"
	source.position = Vector3(1, 18, 1)
	stage.add_child(source)
	var ground := CrimsonTerrain.new()
	ground.water_enabled = false
	ground.storage_path = "user://crimson-lod-fixture-%d-%d" % [quads, Time.get_ticks_usec()]
	world.add_child(ground)
	var created := ground.create_flat(CELLS, cell_size, quads)
	var coarse := 4 if quads < 8 else 8
	var prepared := created and _write_synthetic_bake(ground, quads, coarse)
	tests.run_case("streamed terrain / prepare %d-quad height data" % quads, func() -> void:
		tests.check(prepared, "Write an exact-sized coarse image and full-density edge metadata")
	)
	if not prepared:
		stage.free()
		return
	var inactive: Array[Vector2i] = [Vector2i(2, 1)]
	ground.set_inactive_terrain_components(inactive)
	tests.root.add_child(stage)
	for frame in range(3):
		await tests.physics_frame
	await tests.process_frame

	tests.run_case("streamed terrain / %d-quad detail and coarse placement" % quads, func() -> void:
		var diagnostics := world.get_diagnostics()
		tests.check(diagnostics.terrain_lod_ready and diagnostics.terrain_lod_height_segments_per_cell == quads, "The runtime reads the native section dimensions")
		tests.check(diagnostics.active_cells == 1 and diagnostics.terrain_lod_cell_count == 4, "One detailed cell replaces its proxy and an inactive component emits no proxy")
		tests.check(diagnostics.terrain_lod_stitched_edges == 2, "The two neighbor edges stitch to the active cell")
		var distant := world.get_node_or_null(^"DistantTerrain")
		tests.check(distant != null, "Find the actual runtime geometry")
		if distant == null:
			return
		var edge_lengths := {}
		var normals_match := true
		var heights_match := true
		var occupies_gap := false
		for patch in distant.get_children(true):
			var instance := patch as MeshInstance3D
			if instance.mesh == null or instance.mesh.get_surface_count() == 0:
				continue
			var arrays := instance.mesh.surface_get_arrays(0)
			var positions: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
			var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
			var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
			for index in range(0, indices.size(), 3):
				var on_edge: Array[Vector3] = []
				var center := Vector3.ZERO
				for vertex_index in indices.slice(index, index + 3):
					var point := instance.to_global(positions[vertex_index])
					center += point / 3.0
					if is_equal_approx(point.x, cell_size) and point.z >= 0 and point.z <= cell_size:
						on_edge.append(point)
						normals_match = normals_match and normals[vertex_index].distance_to(STITCH_NORMAL.normalized()) < 0.002
						heights_match = heights_match and is_equal_approx(point.y, _height(quads, roundi(point.z * 0.5)))
				if on_edge.size() == 2:
					var start := roundi(minf(on_edge[0].z, on_edge[1].z))
					edge_lengths[start] = absf(on_edge[0].z - on_edge[1].z)
				occupies_gap = occupies_gap or (center.x > cell_size * 2 and center.z > cell_size)
		tests.check(edge_lengths.size() == quads and not edge_lengths.values().any(func(length: float) -> bool: return not is_equal_approx(length, 2.0)), "The coarse patch includes every two-metre detailed boundary segment")
		tests.check(normals_match and heights_match and not edge_lengths.is_empty(), "The stitched vertices preserve both stored edge heights and detailed normals")
		tests.check(not occupies_gap, "Actual stitched mesh triangles avoid the inactive component")
	)
	stage.free()


func _write_standalone_fixture(ground: CrimsonTerrain) -> bool:
	if DirAccess.make_dir_recursive_absolute(ground.storage_path) != OK:
		return false
	var flat := ground.get_heights()
	flat.fill(2.0)
	var heightfield := Image.create_from_data(127, 64, false, Image.FORMAT_RF, flat.to_byte_array())
	heightfield.set_meta(&"terrain_height_segments_per_cell", 63)
	heightfield.set_meta(&"terrain_landscape_quad_diagonal", true)
	if ResourceSaver.save(heightfield, ground.storage_path.path_join("heightfield.res")) != OK:
		return false
	for cell in range(2):
		var tile := Node3D.new()
		tile.name = "Cell_%d_0" % cell
		var visual := MeshInstance3D.new()
		visual.name = "Terrain"
		var plane := PlaneMesh.new()
		plane.size = Vector2(63, 63)
		visual.mesh = plane
		visual.position = Vector3(31.5, 2, 31.5)
		tile.add_child(visual)
		visual.owner = tile
		var body := StaticBody3D.new()
		body.name = "TerrainBody"
		tile.add_child(body)
		body.owner = tile
		var collision := CollisionShape3D.new()
		collision.name = "TerrainCollision"
		var shape := ConcavePolygonShape3D.new()
		var nw := Vector3(0, 2, 0)
		var ne := Vector3(63, 2, 0)
		var sw := Vector3(0, 2, 63)
		var se := Vector3(63, 2, 63)
		shape.set_faces(PackedVector3Array([nw, ne, se, nw, se, sw]))
		shape.backface_collision = true
		collision.shape = shape
		body.add_child(collision)
		collision.owner = tile
		var packed := PackedScene.new()
		var saved := packed.pack(tile) == OK and ResourceSaver.save(packed, ground.get_cell_scene_path(Vector2i(cell, 0))) == OK
		tile.free()
		if not saved:
			return false
	return true


func _test_standalone_runtime(tests) -> void:
	var authored := CrimsonTerrain.new()
	authored.name = "StandaloneLandscape"
	authored.water_enabled = false
	authored.storage_path = "user://crimson-standalone-fixture-%d" % Time.get_ticks_usec()
	authored.transform = Transform3D(Basis(Vector3.UP, 0.35).scaled(Vector3(1.0, 1.5, 1.0)), Vector3(-63, 10, 41))
	var scene := PackedScene.new()
	var prepared := authored.create_flat(Vector2i(2, 1), 63, 63) and _write_standalone_fixture(authored) and scene.pack(authored) == OK
	authored.free()
	tests.run_case("standalone terrain / saved landscape fixture", func() -> void:
		tests.check(prepared, "Save only a scene description, baked height data and reusable cell scenes")
	)
	if not prepared:
		return
	var ground := scene.instantiate() as CrimsonTerrain
	tests.root.add_child(ground)
	for frame in range(3):
		await tests.physics_frame
	tests.run_case("standalone terrain / runtime tile attachment and physics", func() -> void:
		var tiles := ground.get_node_or_null(^"StandaloneTerrainCells")
		tests.check(tiles != null and tiles.get_child_count() == 2, "A scene with no StreamingWorld mounts both baked components")
		if tiles == null:
			return
		var right := tiles.get_node_or_null(^"Cell_1_0") as Node3D
		tests.check(right != null and right.position.is_equal_approx(Vector3(63, 0, 0)), "The second component starts after exactly 63 metres")
		var mesh := tiles.get_node_or_null(^"Cell_1_0/Terrain") as MeshInstance3D
		tests.check(mesh != null and mesh.mesh != null and mesh.get_surface_override_material(0) is ShaderMaterial, "The mounted surface uses the native terrain material")
		var target := ground.to_global(Vector3(100, 2, 17))
		var query := PhysicsRayQueryParameters3D.create(target + Vector3.UP * 7, target + Vector3.DOWN * 7)
		var hit := ground.get_world_3d().direct_space_state.intersect_ray(query)
		tests.check(not hit.is_empty() and (hit.position as Vector3).is_equal_approx(target) and hit.collider.name == "TerrainBody", "The transformed baked collider stops a real physics ray at the terrain height")
	)
	ground.free()
