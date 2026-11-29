extends SceneTree

const SCENE_PATH := "res://vertex-visibility.tscn"
const TILE_SIZE := 63
const GRID := Vector2i(127, 64)
const BORDER := Vector2i(63, 32)
const BELOW_THRESHOLD := Vector2i(13, 18)
const ABOVE_THRESHOLD := Vector2i(11, 18)
const LAYER_GAP := Vector2i(17, 25)
const OWNED_LAYER_SAMPLE := Vector2i(22, 28)

var checks := 0
var failures := 0
var ground: CrimsonTerrain


func _initialize() -> void:
	if Engine.is_editor_hint():
		run_editor.call_deferred()
	else:
		run_game.call_deferred()


func check(condition: bool, message: String) -> bool:
	checks += 1
	if not condition:
		failures += 1
		printerr("FAIL landscape_vertex_visibility / " + message)
	return condition


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func source_at(sample: Vector2i, weight: int) -> Dictionary:
	var block := PackedByteArray()
	block.resize(64 * 64)
	block[(sample.y % 64) * 64 + (sample.x % 64)] = weight
	return {Vector2i(sample.x >> 6, sample.y >> 6): block}


func create_scene() -> bool:
	var stage := Node3D.new()
	stage.name = "VertexVisibilityFixture"
	root.add_child(stage)
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.storage_path = "res://vertex-visibility-data"
	terrain.water_enabled = false
	terrain.sculpt_resolution = TILE_SIZE
	stage.add_child(terrain)
	terrain.owner = stage
	var packed := PackedScene.new()
	var ok := terrain.create_flat(Vector2i(2, 1), TILE_SIZE, TILE_SIZE) and terrain.save_terrain() == OK
	ok = ok and packed.pack(stage) == OK and ResourceSaver.save(packed, SCENE_PATH) == OK
	stage.free()
	return ok


func run_editor() -> void:
	await frames(20)
	if check(create_scene(), "Save a clean native 63-quad landscape fixture"):
		EditorInterface.open_scene_from_path(SCENE_PATH)
		await frames(30)
		var stage := EditorInterface.get_edited_scene_root()
		ground = stage.get_node_or_null(^"Terrain") as CrimsonTerrain if stage != null else null
		if check(ground != null, "Open the saved landscape in the editor"):
			await test_brush()
			await test_layers()
	print("LANDSCAPE_VERTEX_VISIBILITY checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func tap(surface: Control, pixel: Vector2, shift: bool) -> void:
	for down: bool in [true, false]:
		var event := InputEventMouseButton.new()
		event.position = pixel
		event.global_position = surface.get_global_rect().position + pixel
		event.button_index = MOUSE_BUTTON_LEFT
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
		event.pressed = down
		event.shift_pressed = shift
		surface.gui_input.emit(event)


func test_brush() -> void:
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(ground)
	EditorInterface.edit_node(ground)
	EditorInterface.set_main_screen_editor("3D")
	await frames(16)
	var gui := EditorInterface.get_base_control()
	var tools := gui.find_child("TerrainSculptTools", true, false)
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	var radius := gui.find_child("TerrainBrushRadius", true, false) as SpinBox
	var strength := gui.find_child("TerrainBrushStrength", true, false) as SpinBox
	var edit := gui.find_child("EditTerrain", true, false) as Button
	if not check(tools != null and tabs != null and radius != null and strength != null and edit != null, "Find the native visibility and brush controls"):
		return
	tabs.current_tab = 0
	var chosen := false
	for tool in tools.get_children():
		if tool is Button and tool.text == "Visibility":
			tool.pressed.emit()
			chosen = true
			break
	if not check(chosen, "Choose Visibility through the Sculpt palette"):
		return
	radius.value = 0.4 if radius.suffix.contains("m") else 40.0
	strength.value = 0.0
	edit.button_pressed = true
	await frames(8)
	var view := EditorInterface.get_editor_viewport_3d(0)
	var camera := view.get_camera_3d()
	var parent := view.get_parent()
	var input := parent.get_parent().get_child(parent.get_index() + 1) as Control
	var target := ground.to_global(Vector3(BORDER.x, 0.0, BORDER.y))
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 90.0
	camera.global_position = target + Vector3.UP * 1000.0
	camera.look_at(target, Vector3.FORWARD)
	var pixel := camera.unproject_position(target)
	tap(input, pixel, false)
	await frames(4)
	check(ground.is_height_quad_hidden(BORDER) and not ground.is_height_quad_hidden(BORDER - Vector2i(1, 0)), "A narrow viewport stroke writes exactly its native vertex and ignores Strength")
	check(ground.get_height_visibility().is_empty(), "Native Visibility creates no legacy quad bits")
	var authored: Dictionary = ground.get_visibility_edit_layer_state()
	var block: PackedByteArray = authored.get("base", {}).get(Vector2i.ZERO, PackedByteArray())
	check(block.count(255) == 1 and block.count(0) == 4095, "The viewport writes binary 0/255 samples")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(ground))
	check(history.undo() and not ground.is_height_quad_hidden(BORDER), "Undo removes the native cut vertex")
	check(history.redo() and ground.is_height_quad_hidden(BORDER), "Redo restores the native cut vertex")
	tap(input, pixel, true)
	await frames(4)
	check(not ground.is_height_quad_hidden(BORDER), "Shift restores the painted vertex without needing any Strength")
	edit.button_pressed = false


func test_layers() -> void:
	var first := ground.add_height_edit_layer("Visibility A")
	var second := ground.add_height_edit_layer("Visibility B")
	var script := ground.add_height_edit_layer("Visibility Script", 1)
	if not check(first > 0 and second > first and script > second, "Create stable IDs in the shared Edit Layers stack"):
		return
	var raw_state := {"version": 1, "sample_size": GRID, "layers": {
		first: source_at(LAYER_GAP, 100), second: source_at(LAYER_GAP, 72), script: source_at(OWNED_LAYER_SAMPLE, 187),
	}}
	ground.set_visibility_edit_layer_state(raw_state)
	check(ground.is_height_quad_hidden(LAYER_GAP), "Visible edit-layer contributions saturate additively")
	ground.set_height_edit_layer_alpha(second, 0.0)
	check(ground.is_height_quad_hidden(LAYER_GAP), "Height alpha has no effect on visibility")
	ground.set_height_edit_layer_visible(second, false)
	check(not ground.is_height_quad_hidden(LAYER_GAP), "Hiding a layer removes its authored visibility contribution")
	ground.set_height_edit_layer_visible(second, true)
	var input: Image = ground.get_visibility_edit_layer_input(script)
	if not check(input != null and input.get_format() == Image.FORMAT_L8 and input.get_size() == GRID and not input.has_mipmaps(), "Script Brush gets the landscape’s native-size linear L8 surface"):
		return
	check(input.get_data()[LAYER_GAP.y * GRID.x + LAYER_GAP.x] == 172, "Script Brush input contains the layers composited below its stable ID")
	check(input.get_data()[OWNED_LAYER_SAMPLE.y * GRID.x + OWNED_LAYER_SAMPLE.x] == 187, "The owning layer's authored raster precedes the Script Brush")
	input.set_pixelv(LAYER_GAP, Color.BLACK)
	input.set_pixelv(BELOW_THRESHOLD, Color(170.0 / 255.0, 0, 0))
	input.set_pixelv(ABOVE_THRESHOLD, Color(171.0 / 255.0, 0, 0))
	input.set_pixelv(BORDER, Color.WHITE)
	check(ground.write_visibility_edit_layer_surface(script, Image.create_empty(12, 12, false, Image.FORMAT_L8)) == ERR_INVALID_PARAMETER, "Reject a Script Brush surface with mismatched dimensions")
	check(ground.write_visibility_edit_layer_surface(script, Image.create_empty(GRID.x, GRID.y, false, Image.FORMAT_RGBA8)) == ERR_INVALID_PARAMETER, "Reject a Script Brush surface with mismatched format")
	ground.set_height_edit_layer_locked(script, true)
	check(ground.write_visibility_edit_layer_surface(script, input) == ERR_UNAUTHORIZED, "A locked edit layer rejects generated visibility writes")
	ground.set_height_edit_layer_locked(script, false)
	ground.set_height_edit_layer_visible(script, false)
	check(ground.write_visibility_edit_layer_surface(script, input) == OK and ground.is_height_quad_hidden(LAYER_GAP), "Rebuild an unlocked hidden Script Brush layer without affecting the current composite")
	ground.set_height_edit_layer_visible(script, true)
	check(not ground.is_height_quad_hidden(LAYER_GAP), "Script Brush can clear a hole from its composed input")
	check(not ground.is_height_quad_hidden(BELOW_THRESHOLD) and ground.is_height_quad_hidden(ABOVE_THRESHOLD), "Collision uses the strict 170/171 boundary")
	check(ground.is_height_quad_hidden(OWNED_LAYER_SAMPLE), "Pass-through preserves the owning layer's authored visibility")
	var updates: Array[bool] = []
	var on_edit := func() -> void: updates.append(true)
	ground.terrain_edited.connect(on_edit)
	check(ground.write_visibility_edit_layer_surface(script, input) == OK and updates.is_empty(), "Identical generated results emit no terrain change")
	var snapshot: Dictionary = ground.get_visibility_edit_layer_state()
	var underneath := snapshot.duplicate(true)
	underneath.layers[first] = source_at(LAYER_GAP, 99)
	ground.set_visibility_edit_layer_state(underneath)
	check(not updates.is_empty() and not ground.is_height_quad_hidden(LAYER_GAP), "A lower authored edit still notifies its dependent brushes when the final cut is unchanged")
	ground.terrain_edited.disconnect(on_edit)
	ground.set_visibility_edit_layer_state(snapshot)
	ground.move_height_edit_layer(script, 1)
	check(ground.is_height_quad_hidden(LAYER_GAP), "Moving the Script Brush below additive layers restores their contribution")
	ground.move_height_edit_layer(script, 3)
	check(not ground.is_height_quad_hidden(LAYER_GAP), "Restoring stack order restores its authored override")
	var layers := ground.get_height_edit_layer_state()
	ground.remove_height_edit_layer(script)
	check(ground.is_height_quad_hidden(LAYER_GAP) and not ground.is_height_quad_hidden(ABOVE_THRESHOLD), "Removing a layer removes its native visibility")
	check(ground.set_height_edit_layer_state(layers) and ground.is_height_quad_hidden(ABOVE_THRESHOLD), "Restoring the edit-layer snapshot also restores procedural visibility")
	await frames(4)
	var before_heights := ground.get_heights()
	var before_visibility: Dictionary = ground.get_visibility_edit_layer_state()
	var refined := PackedFloat32Array()
	refined.resize(253 * 127)
	ground._replace_landscape_sampling(126, 126, refined)
	check(ground.get_visibility_edit_layer_input(script).get_size() == Vector2i(253, 127) and ground.is_height_quad_hidden(ABOVE_THRESHOLD * 2), "Resample moves native visibility to the same world coordinates")
	ground._replace_landscape_sampling(63, 63, before_heights, layers, before_visibility)
	check(ground.get_visibility_edit_layer_state() == before_visibility, "The original sparse visibility snapshot is exactly restorable")
	await frames(4)
	check(ground.save_terrain() == OK, "Bake native visual visibility and independent collision data")
	EditorInterface.save_scene_as(SCENE_PATH, false)
	var log := "res://vertex-visibility-runtime.log"
	var output: Array = []
	var arguments := ["--headless", "--fixed-fps", "60", "--quit-after", "180", "--path", ProjectSettings.globalize_path("res://"), "--script", get_script().resource_path, "--log-file", ProjectSettings.globalize_path(log)]
	var code := OS.execute(OS.get_executable_path(), arguments, output, true)
	var game_log := FileAccess.get_file_as_string(log)
	if not check(code == 0 and game_log.contains("visibility runtime checks=") and not game_log.contains("ERROR:"), "Verify the reopened game with real physics rays and populated visual mask textures"):
		printerr(game_log)
	else:
		for line in game_log.split("\n"):
			if line.begins_with("visibility runtime checks="):
				print(line)


func surface_at(sample: Vector2i) -> bool:
	var around := ground.to_global(Vector3(sample.x + 0.5, 0.0, sample.y + 0.5))
	var ray := PhysicsRayQueryParameters3D.create(around + Vector3.UP * 5.0, around + Vector3.DOWN * 5.0)
	return not ground.get_world_3d().direct_space_state.intersect_ray(ray).is_empty()


func run_game() -> void:
	var scene := (load(SCENE_PATH) as PackedScene).instantiate() as Node3D
	root.add_child(scene)
	ground = scene.get_node(^"Terrain") as CrimsonTerrain
	for frame in 3:
		await physics_frame
	check(surface_at(BELOW_THRESHOLD), "Baked collision retains the quad with weight 170")
	check(not surface_at(ABOVE_THRESHOLD), "Baked collision excludes the quad with weight 171")
	check(surface_at(LAYER_GAP), "The upper Script Brush restoration is baked into the collider")
	check(ground.get_visibility_edit_layer_state().get("version") == 1, "The authored format survives a cold game reopen")
	for cell in 2:
		var surface := ground.get_node(^"StandaloneTerrainCells").get_node("Cell_%d_0/Terrain" % cell) as MeshInstance3D
		var material := surface.get_surface_override_material(0) as ShaderMaterial
		check(has_exact_border_sample(material), "Both cells share native samples on the visibility texture border")
		check(surface.mesh.surface_get_array_index_len(0) == 63 * 63 * 6, "The visual mesh uses shader clipping and preserves its LOD topology")
	scene.free()
	await test_streamed_game()
	print("visibility runtime checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func has_exact_border_sample(material: ShaderMaterial) -> bool:
	if material == null or not material.get_shader_parameter(&"terrain_visibility_enabled"):
		return false
	var mask := material.get_shader_parameter(&"terrain_visibility_mask") as Texture2D
	if mask == null:
		return false
	var uv: Vector4 = material.get_shader_parameter(&"terrain_visibility_uv")
	var x := (BORDER.x * uv.x + uv.z) * mask.get_width() - 0.5
	return absf(x - roundf(x)) < 0.001 and x >= -0.001 and x <= mask.get_width() - 1.0 + 0.001


func test_streamed_game() -> void:
	var open_scene := (load(SCENE_PATH) as PackedScene).instantiate() as Node3D
	ground = open_scene.get_node(^"Terrain") as CrimsonTerrain
	open_scene.remove_child(ground)
	open_scene.free()
	var stage := Node3D.new()
	var streamer := StreamingWorld.new()
	streamer.world_size = Vector2i(126, 63)
	streamer.cell_size = 63
	streamer.load_distance = 0
	streamer.streaming_source = ^"../Source"
	stage.add_child(streamer)
	streamer.add_child(ground)
	var source := Node3D.new()
	source.name = "Source"
	source.position = Vector3(4, 9, 4)
	stage.add_child(source)
	root.add_child(stage)
	for frame in 5:
		await physics_frame
	await frames(2)
	var diagnostics := streamer.get_diagnostics()
	check(diagnostics.terrain_lod_ready and diagnostics.active_cells == 1 and diagnostics.terrain_lod_cell_count == 1, "Stream one detailed component and keep the neighboring distant surface")
	check(ground.get_height_segments_per_cell() == 63 and ground.is_height_quad_hidden(BORDER), "Near streamed terrain adopts the saved visibility grid and precise cut alignment")
	var near := streamer.get_node_or_null(^"LiveCells/Cell_0_0/Terrain") as MeshInstance3D
	check(near != null and has_exact_border_sample(near.get_surface_override_material(0) as ShaderMaterial), "The streamed detailed material samples the correct saved border")
	var far := streamer.get_node_or_null(^"DistantTerrain")
	var far_mask := false
	var compact_texture := false
	if far != null:
		for node in far.get_children(true):
			var instance := node as MeshInstance3D
			if instance != null and instance.mesh != null and instance.mesh.get_surface_count() > 0:
				var material := instance.mesh.surface_get_material(0) as ShaderMaterial
				far_mask = far_mask or has_exact_border_sample(material)
				var mask := material.get_shader_parameter(&"terrain_visibility_mask") as Texture2D
				compact_texture = compact_texture or (mask != null and mask.get_width() <= 65)
	check(far_mask, "The distant patch consumes the same versioned mask and meets the detailed border")
	check(compact_texture, "The distant patch allocates only the painted block and its sampling guard")
	stage.free()
