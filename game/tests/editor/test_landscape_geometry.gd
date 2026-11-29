extends SceneTree

const PROJECT := "Crimson Landscape Editor Test"
const SEGMENTS := 64
const RAY_SAMPLE := Vector2(0.75, 0.25)

var failures := 0
var assertions := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(value: bool, description: String) -> bool:
	assertions += 1
	print("PASS " if value else "FAIL ", description)
	if not value:
		failures += 1
	return value


func _frames(count: int) -> void:
	for i in count:
		await process_frame


func _run() -> void:
	if not _check(Engine.is_editor_hint() and ProjectSettings.get_setting("application/config/name") == PROJECT, "Run as an isolated editor fixture"):
		quit(1)
		return
	await _frames(25)
	await _test_triangle_layout()
	await _test_overview_stitches(SEGMENTS)
	await _test_overview_stitches(63)
	await _test_exact_component_grids()
	print("LANDSCAPE_GEOMETRY assertions=%d failures=%d" % [assertions, failures])
	quit(1 if failures else 0)


func _new_terrain(count: Vector2i, parent: Node, segments: int = SEGMENTS) -> CrimsonTerrain:
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.water_enabled = false
	ground.sculpt_resolution = segments
	ground.show_terrain_overview = true
	parent.add_child(ground)
	if not _check(ground.create_flat(count, segments, segments), "Create an explicit one-metre sample grid with %d quads" % segments):
		ground.free()
		return null
	return ground


func _save_saddle_scene(folder: String) -> String:
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := Node3D.new()
	root.add_child(scene)
	var ground := _new_terrain(Vector2i(2, 1), scene)
	if ground == null:
		scene.free()
		return ""
	ground.owner = scene
	ground.storage_path = folder.path_join("terrain")
	var heights := ground.get_heights()
	heights[2 * SEGMENTS + 2] = 8.0 # The southeast corner of the first quad.
	ground.set_heights(heights)
	var packed := PackedScene.new()
	var scene_path := folder.path_join("landscape.tscn")
	var saved := ground.save_terrain() == OK and packed.pack(scene) == OK and ResourceSaver.save(packed, scene_path) == OK
	scene.free()
	return scene_path if saved else ""


func _test_triangle_layout() -> void:
	var folder := "res://.godot/test-fixtures/mesh-geometry-%d" % Time.get_ticks_usec()
	var scene_path := _save_saddle_scene(folder)
	if not _check(not scene_path.is_empty(), "Save a fresh terrain containing one nonplanar quad"):
		return
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	var ground := scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not _check(ground != null and scene.scene_file_path == scene_path and ground.get_heights().size() == 129 * 65, "Open the new terrain with its exact sample count"):
		return
	var first := ground.get_node_or_null("PreviewCell_0_0") as MeshInstance3D
	if not _check(first != null and first.mesh != null and first.mesh.get_surface_count() > 0, "Read native terrain geometry from the editor preview"):
		return
	var arrays := first.mesh.surface_get_arrays(0)
	var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
	_check(indices.slice(0, 6) == PackedInt32Array([0, 1, 66, 0, 66, 65]), "Both triangles use the northwest to southeast Landscape diagonal")
	var expected := (Vector3(0, 1, -8).normalized() + Vector3(-8, 1, 0).normalized()).normalized()
	_check(normals[0].distance_to(expected) < 0.002, "The corner normal is the normalized sum of both incident unit face normals")
	var foliage := ground.sample_foliage_ground(RAY_SAMPLE)
	var pick = ground.pick_surface(Vector3(RAY_SAMPLE.x, 80, RAY_SAMPLE.y), Vector3.DOWN)
	_check(not foliage.is_empty() and is_equal_approx(foliage.position.y, 2.0), "Foliage samples the same nonplanar triangle as the rendered terrain")
	_check(pick is Vector3 and is_equal_approx(pick.y, 2.0), "The editor's mesh pick intersects the same triangle")

	var baked_path := ground.get_cell_scene_path(Vector2i.ZERO)
	var baked := ResourceLoader.load(baked_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if _check(baked != null, "Read the native baked tile"):
		var tile := baked.instantiate()
		var shape := (tile.get_node("TerrainBody/TerrainCollision") as CollisionShape3D).shape as ConcavePolygonShape3D
		var faces := shape.get_faces()
		_check(faces.slice(0, 6).has(Vector3(1, 8, 1)) and faces.slice(0, 6).count(Vector3(1, 8, 1)) == 2, "The baked collider puts both faces on the same diagonal")
		tile.free()

	var distant := ResourceLoader.load(ground.get_distant_heightfield_path(), "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	if _check(distant != null and distant.get_meta(&"terrain_landscape_quad_diagonal", false), "Distant terrain retains the new topology in baked metadata"):
		var along_x: PackedVector3Array = distant.get_meta(&"terrain_edge_normals_x", PackedVector3Array())
		var along_z: PackedVector3Array = distant.get_meta(&"terrain_edge_normals_z", PackedVector3Array())
		_check(along_x.size() == 2 * 129 and along_z.size() == 3 * 65, "Distant stitching saves full-density normals along both component axes")
		_check(not along_x.is_empty() and along_x[0].distance_to(expected) < 0.0001 and along_z[0].distance_to(expected) < 0.0001, "Both distant edges agree with the detailed corner at their intersection")

	await _test_native_height_pick(ground)
	var height_path := ground.storage_path.path_join("heightfield.res")
	if not _check(EditorInterface.close_scene() == OK, "Close the new terrain before loading a legacy topology fixture"):
		return
	await _frames(4)
	var old_heightfield := ResourceLoader.load(height_path, "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	if not _check(old_heightfield != null, "Load the saved heightfield without the live-scene cache"):
		return
	old_heightfield.remove_meta(&"terrain_landscape_quad_diagonal")
	if not _check(ResourceSaver.save(old_heightfield, height_path) == OK, "Delete the topology marker to reproduce an older heightfield"):
		return
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(32)
	scene = EditorInterface.get_edited_scene_root()
	ground = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	var legacy := ground.sample_foliage_ground(RAY_SAMPLE) if ground != null else {}
	_check(not legacy.is_empty() and scene.scene_file_path == scene_path and is_zero_approx(legacy.position.y), "Legacy heightfields keep the original northeast to southwest triangle orientation")
	EditorInterface.close_scene()


func _test_native_height_pick(ground: CrimsonTerrain) -> void:
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(ground)
	EditorInterface.edit_node(ground)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(30)
	var gui := EditorInterface.get_base_control()
	var tools := gui.find_child("TerrainSculptTools", true, false)
	var edit := gui.find_child("EditTerrain", true, false) as Button
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	var reference := gui.find_child("TerrainFlattenReference", true, false) as OptionButton
	var picker := gui.find_child("TerrainFlattenPickTarget", true, false) as Button
	var height := gui.find_child("TerrainFlattenTarget", true, false) as SpinBox
	if not _check(tools != null and edit != null and tabs != null and reference != null and picker != null and height != null, "Find the editor controls for a native surface-height pick"):
		return
	tabs.current_tab = 0
	edit.button_pressed = true
	for tool in tools.get_children():
		if tool is Button and tool.text == "Flatten":
			tool.pressed.emit()
			break
	reference.select(reference.get_item_index(1))
	reference.item_selected.emit(reference.selected)
	await _frames(6)
	var view := EditorInterface.get_editor_viewport_3d(0)
	var camera := view.get_camera_3d()
	var container := view.get_parent()
	var input_surface := container.get_parent().get_child(container.get_index() + 1) as Control
	var target := Vector3(RAY_SAMPLE.x, 0, RAY_SAMPLE.y)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 24
	camera.global_position = target + Vector3.UP * 80
	camera.look_at(target, Vector3.FORWARD)
	var pixel := camera.unproject_position(target)
	if not _check(picker.is_visible_in_tree() and input_surface != null and Rect2(Vector2.ZERO, input_surface.size).has_point(pixel), "The eyedropper can pick the saddle through native viewport input"):
		return
	picker.button_pressed = true
	for down: bool in [true, false]:
		var event := InputEventMouseButton.new()
		event.button_index = MOUSE_BUTTON_LEFT
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
		event.pressed = down
		event.position = pixel
		event.global_position = input_surface.get_global_rect().position + pixel
		input_surface.gui_input.emit(event)
	_check(not picker.button_pressed and height.suffix.is_empty() and is_equal_approx(height.value, 200.0),
		"The sculpt height ray reports the same nonplanar rendered triangle in unitless landscape coordinates")


func _test_overview_stitches(segments: int) -> void:
	var ground := _new_terrain(Vector2i(33, 8), root, segments)
	if ground == null:
		return
	var edge := Vector2i(8 * segments, 4 * segments)
	var width := 33 * segments + 1
	var heights := ground.get_heights()
	for z in range(edge.y, edge.y + segments + 1):
		var phase := float(z - edge.y) * TAU / segments
		heights[z * width + edge.x] = 2.0 * sin(phase) + 0.6 * sin(phase * 3.0)
		# A different interior slope ensures the seam normals cannot pass by being flat.
		heights[z * width + edge.x + 1] = heights[z * width + edge.x] * 0.5
	ground.set_heights(heights)
	await _frames(4)
	ground.set_cell_preview_visible(Vector2i(8, 4), true)
	await _frames(4)
	var detailed := ground.get_node_or_null("PreviewCell_8_4") as MeshInstance3D
	var overview := ground.get_node_or_null("TerrainOverview") as Node3D
	if not _check(detailed != null and detailed.mesh != null and overview != null, "Promote a detailed tile at an overview patch boundary"):
		ground.free()
		return
	var detailed_arrays := detailed.mesh.surface_get_arrays(0)
	var seam_lengths := {}
	var stitched_positions := {}
	var stitched_normals := {}
	for patch in overview.get_children(true):
		var mesh := (patch as MeshInstance3D).mesh
		if mesh == null or mesh.get_surface_count() == 0:
			continue
		var bounds := mesh.get_aabb()
		if not is_equal_approx(bounds.end.x, float(edge.x)) or bounds.end.z < edge.y + segments:
			continue
		var arrays := mesh.surface_get_arrays(0)
		var positions: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
		var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
		for i in range(0, indices.size(), 3):
			var on_edge: Array[int] = []
			for vertex_index in indices.slice(i, i + 3):
				var point := positions[vertex_index]
				if is_equal_approx(point.x, float(edge.x)) and point.z >= edge.y and point.z <= edge.y + segments:
					on_edge.append(vertex_index)
			if on_edge.size() == 2:
				var a := positions[on_edge[0]]
				var b := positions[on_edge[1]]
				seam_lengths[roundi(minf(a.z, b.z))] = absf(a.z - b.z)
				for vertex_index in on_edge:
					var z := roundi(positions[vertex_index].z)
					stitched_positions[z] = positions[vertex_index]
					stitched_normals[z] = normals[vertex_index]
	_check(seam_lengths.size() == segments and not seam_lengths.values().any(func(length: float) -> bool: return not is_equal_approx(length, 1.0)), "The coarse triangles reuse every one-metre boundary edge of the %d-quad tile" % segments)
	var same_positions := stitched_positions.size() == segments + 1
	var same_normals := same_positions
	for i in range(segments + 1):
		var z := edge.y + i
		if not stitched_positions.has(z):
			continue
		var fine_position: Vector3 = detailed_arrays[Mesh.ARRAY_VERTEX][i * (segments + 1)]
		var fine_normal: Vector3 = detailed_arrays[Mesh.ARRAY_NORMAL][i * (segments + 1)]
		same_positions = same_positions and (fine_position + detailed.position).distance_to(stitched_positions[z]) < 0.001
		same_normals = same_normals and fine_normal.distance_to(stitched_normals[z]) < 0.002
	_check(same_positions, "Detail and overview meshes meet exactly on the non-flat border")
	_check(same_normals, "Detail and overview normals agree at all positions along the curved border")
	var pick = ground.pick_surface(Vector3(edge.x - 0.03, 40, edge.y + 3.3), Vector3.DOWN)
	_check(pick is Vector3 and pick.y > 1.0, "The overview raycast uses the stitched triangles instead of the original coarse edge")
	ground.free()


func _test_exact_component_grids() -> void:
	for segments: int in [7, 14, 15, 30, 31, 62, 63, 126, 127, 254, 255, 510]:
		var ground := _new_terrain(Vector2i.ONE, root, segments)
		if ground == null:
			continue
		_check(ground.get_heights().size() == (segments + 1) ** 2, "The %d-quad option keeps every authored vertex without a rounded sample count" % segments)
		if segments in [7, 63]:
			var height_data := ground.get_heights()
			for z in range(segments + 1):
				for x in range(segments + 1):
					height_data[z * (segments + 1) + x] = x * 0.25 + z * 0.5
			ground.set_heights(height_data)
			ground.storage_path = "res://.godot/test-fixtures/exact-resolution-%d-%d" % [segments, Time.get_ticks_usec()]
			if _check(ground.save_terrain() == OK, "Bake %d-quads into a valid coarse image and detailed borders" % segments):
				var distant := ResourceLoader.load(ground.get_distant_heightfield_path(), "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
				var resolution := 4 if segments == 7 else 8
				if _check(distant != null and distant.get_size().x == resolution + 1, "Small and odd components use only usable distant samples"):
					var mapped := 0
					for index in range(resolution + 1):
						var sample := roundi(float(index) * segments / resolution)
						mapped += int(is_equal_approx(distant.get_pixel(index, index).r, sample * 0.75))
					_check(mapped == resolution + 1, "Every coarse sample refers to the nearest original vertex and meets the exact endpoint")
		if segments == 63:
			ground.begin_height_stroke()
			ground.apply_height_brush(Vector3(21, 0, 18), 3, 2)
			var patch := ground.finish_height_stroke()
			var changed := ground.get_heights()[18 * 64 + 21]
			ground.sculpt_resolution = 252
			ground.prepare_height_edit()
			var sample := 72 * 253 + 84
			_check(ground.get_height_segments_per_cell() == 252 and is_equal_approx(ground.get_heights()[sample], changed), "Fourfold refinement preserves the original edited vertex exactly")
			ground.apply_height_patch(patch["before"])
			_check(is_equal_approx(ground.get_heights()[sample], 14.25), "An old brush patch undoes correctly after 63-to-252 refinement")
			ground.apply_height_patch(patch["after"])
			_check(is_equal_approx(ground.get_heights()[sample], changed), "The same brush patch can redo on the refined grid")
		ground.free()
		await _frames(2)
