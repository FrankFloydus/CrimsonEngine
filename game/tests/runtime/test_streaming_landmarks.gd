extends RefCounted

const ARRIVAL_CELL := Vector2i(9, 7)
const OFF_ROUTE_CELL := Vector2i(3, 5)
const DETAIL_OFFSET := Vector3(0.0, 2.25, 0.0)


func run(tests) -> void:
	var prefix := "user://landmark-fixture-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var primary := prefix + "-primary.tscn"
	var replacement := prefix + "-replacement.tscn"
	var saved := _save_detail(primary, "PrimaryMarker") and _save_detail(replacement, "ReplacementMarker")
	tests.run_case("landmark fixture has reloadable authored scenes", func() -> void:
		tests.check(saved, "Save both detail scenes")
		tests.check(ResourceLoader.exists(primary, "PackedScene") and ResourceLoader.exists(replacement, "PackedScene"), "The detail paths resolve as packed scenes")
	)
	if saved:
		var layouts := [
			["compact", 16, Transform3D.IDENTITY],
			["translated", 32, Transform3D(Basis.IDENTITY, Vector3(-430, 18, 710))],
			["rotated", 64, Transform3D(Basis(Vector3.UP, PI / 3.0), Vector3(222, -12, -523))],
			["distant landscape", 96, Transform3D(Basis(Vector3.UP, -PI / 5.0), Vector3(7200, 30, -14678))],
		]
		for layout: Array in layouts:
			await _run_layout(tests, layout, primary, replacement)
	DirAccess.remove_absolute(primary)
	DirAccess.remove_absolute(replacement)


func _save_detail(path: String, marker_name: String) -> bool:
	var detail := Node3D.new()
	detail.position = DETAIL_OFFSET
	var marker := Marker3D.new()
	marker.name = marker_name
	detail.add_child(marker)
	marker.owner = detail
	var packed := PackedScene.new()
	var success := packed.pack(detail) == OK and ResourceSaver.save(packed, path) == OK
	detail.free()
	return success


func _run_layout(tests, layout: Array, path: String, replacement: String) -> void:
	var label := "landmark / %s / " % layout[0]
	var size: int = layout[1]
	var fixture := Node3D.new()
	var world := StreamingWorld.new()
	world.transform = layout[2]
	world.world_size = Vector2i(10 * size - 3, 8 * size - 5)
	world.cell_size = size
	world.load_distance = 0
	world.test_cells = PackedInt64Array([0, 0, ARRIVAL_CELL.x, ARRIVAL_CELL.y])
	world.streaming_source = ^"../Probe"
	var probe := Node3D.new()
	probe.name = "Probe"
	probe.position = world.transform * _inside_cell(Vector2i.ZERO, size)
	fixture.add_child(probe)
	fixture.add_child(world)
	var home_position := _inside_cell(Vector2i.ZERO, size) + Vector3(0, 3, 0)
	var arrival_position := _inside_cell(ARRIVAL_CELL, size) + Vector3(2, -9, 3)
	var home := StreamingWorldLandmark.new()
	home.name = "DepartureLandmark"
	home.position = home_position
	home.distant_mesh = BoxMesh.new()
	home.detailed_scene_path = path
	world.add_child(home)
	var arrival := StreamingWorldLandmark.new()
	arrival.name = "ArrivalLandmark"
	arrival.position = arrival_position
	arrival.distant_mesh = SphereMesh.new()
	arrival.detailed_scene_path = replacement
	world.add_child(arrival)
	tests.root.add_child(fixture)
	await _settle(tests)

	tests.run_case(label + "near detail loads from the authored path", func() -> void:
		var detail := _detail(home)
		tests.check(home.is_detail_loaded() and not home.is_using_distant_mesh() and detail != null, "The starting cell shows only the detailed landmark")
		if detail != null:
			tests.check(detail.has_node("PrimaryMarker") and detail.position == DETAIL_OFFSET, "The scene retains its content and local offset")
			tests.check(detail.global_position.is_equal_approx(home.to_global(DETAIL_OFFSET)), "The streamed scene inherits its landmark transform")
	)
	tests.run_case(label + "distant fallback is available before arrival", func() -> void:
		var distant := arrival.get_node_or_null("DistantMesh") as MeshInstance3D
		tests.check(not arrival.is_detail_loaded() and arrival.is_using_distant_mesh(), "Unloaded detail uses the distant mesh")
		tests.check(distant != null and distant.mesh == arrival.distant_mesh, "The fallback uses the authored resource")
		if distant != null:
			tests.check(distant.cast_shadow == GeometryInstance3D.SHADOW_CASTING_SETTING_OFF and distant.gi_mode == GeometryInstance3D.GI_MODE_DISABLED, "The distant placeholder does not participate in GI or shadow passes")
	)
	var original_detail := _detail(home)
	var original_id := original_detail.get_instance_id() if original_detail != null else 0
	_move_probe(probe, world, Vector3(5, 4, 6))
	await _settle(tests)
	tests.run_case(label + "movement inside a tile does not reload detail", func() -> void:
		var detail := _detail(home)
		tests.check(world.get_diagnostics().cell == Vector2i.ZERO, "The source remains in the starting cell")
		tests.check(detail != null and detail.get_instance_id() == original_id, "The existing detailed instance survives nearby movement")
	)

	home.detailed_scene_path = replacement
	tests.run_case(label + "changing a live detail path replaces its child", func() -> void:
		var detail := _detail(home)
		tests.check(detail != null and detail.has_node("ReplacementMarker"), "The new resource is instantiated immediately in a live cell")
		tests.check(detail != null and detail.get_instance_id() != original_id, "The new path does not retain the previous node")
		tests.check(home.get_child_count(true) == 2 and not home.is_using_distant_mesh(), "The existing fallback is hidden and only the new detail remains attached")
	)
	await tests.process_frame
	tests.run_case(label + "replaced detail is released", func() -> void:
		tests.check(original_id != 0 and not is_instance_id_valid(original_id), "Replacing detail releases detached nodes at frame end")
	)

	home.detailed_scene_path = ""
	tests.run_case(label + "clearing a live detail path restores fallback", func() -> void:
		tests.check(not home.is_detail_loaded() and _detail(home) == null, "Clearing the path removes the detailed child")
		tests.check(home.is_using_distant_mesh() and home.get_child_count(true) == 1, "The original fallback resumes without creating a duplicate")
	)
	home.detailed_scene_path = path
	tests.run_case(label + "restoring the path reopens the current detail", func() -> void:
		var detail := _detail(home)
		tests.check(detail != null and detail.has_node("PrimaryMarker"), "A previously cleared path can load a fresh detail without leaving the cell")
		tests.check(home.is_detail_loaded() and not home.is_using_distant_mesh(), "Detailed and distant representations remain mutually exclusive")
	)

	_move_probe(probe, world, _inside_cell(ARRIVAL_CELL, size))
	await _settle(tests)
	var arrival_origin := Vector3(ARRIVAL_CELL.x * size, 0, ARRIVAL_CELL.y * size)
	tests.run_case(label + "crossing to the partial edge tile switches visible detail", func() -> void:
		var diagnostics := world.get_diagnostics()
		tests.check(diagnostics.active_cells == 1 and diagnostics.cell == ARRIVAL_CELL, "The final partial cell is loaded and the departed cell is retired")
		tests.check(home.is_using_distant_mesh() and not home.is_detail_loaded(), "Retiring the starting cell restores its distant representation")
		var detail := _detail(arrival)
		tests.check(detail != null and detail.has_node("ReplacementMarker") and not arrival.is_using_distant_mesh(), "The newly active cell exposes its authored detailed scene")
	)
	tests.run_case(label + "rebase offsets current nodes and preserves authored positions", func() -> void:
		tests.check(world.get_origin_offset() == arrival_origin, "The origin moved to the newly reached cell")
		tests.check(home.get_authored_position() == home_position and arrival.get_authored_position() == arrival_position, "Authored positions remain available for future cell membership tests")
		tests.check(home.position == home_position - arrival_origin and arrival.position == arrival_position - arrival_origin, "Both visible LODs use the rebased coordinate frame")
	)

	_move_probe(probe, world, _inside_cell(OFF_ROUTE_CELL, size))
	await _settle(tests)
	tests.run_case(label + "travel through an unauthored tile keeps fallback only", func() -> void:
		tests.check(world.get_diagnostics().active_cells == 0, "An unauthored cell does not load a fabricated detailed tile")
		tests.check(not home.is_detail_loaded() and not arrival.is_detail_loaded(), "Both detailed scenes unload outside their cells")
		tests.check(home.is_using_distant_mesh() and arrival.is_using_distant_mesh(), "Distant landmarks remain present while no detailed cell is active")
	)

	var old_distant := home.get_node_or_null("DistantMesh")
	var distant_id := old_distant.get_instance_id() if old_distant != null else 0
	var new_mesh := CylinderMesh.new()
	home.distant_mesh = new_mesh
	tests.run_case(label + "changing a distant resource reuses its instance", func() -> void:
		var distant := home.get_node_or_null("DistantMesh") as MeshInstance3D
		tests.check(distant != null and distant.mesh == new_mesh, "The already visible fallback updates to the new mesh")
		tests.check(distant != null and distant.get_instance_id() == distant_id, "Resource changes do not duplicate distant nodes")
	)

	_move_probe(probe, world, _inside_cell(Vector2i.ZERO, size))
	await _settle(tests)
	tests.run_case(label + "returning restores detail after multiple origin shifts", func() -> void:
		var detail := _detail(home)
		tests.check(world.get_origin_offset() == Vector3.ZERO and home.position == home_position, "Returning restores the starting authored origin without drift")
		tests.check(detail != null and detail.has_node("PrimaryMarker") and not home.is_using_distant_mesh(), "Returning loads fresh detail and hides the updated fallback")
		tests.check(arrival.is_using_distant_mesh() and not arrival.is_detail_loaded(), "The other landmark remains distant")
	)
	fixture.free()


func _inside_cell(cell: Vector2i, size: int) -> Vector3:
	return Vector3(cell.x * size + 7, 4, cell.y * size + 7)


func _move_probe(probe: Node3D, world: StreamingWorld, authored_position: Vector3) -> void:
	probe.global_position = world.to_global(authored_position - world.get_origin_offset())


func _detail(landmark: StreamingWorldLandmark) -> Node3D:
	return landmark.get_node_or_null("DetailedScene") as Node3D


func _settle(tests) -> void:
	for frame in 3:
		await tests.physics_frame
	await tests.process_frame
