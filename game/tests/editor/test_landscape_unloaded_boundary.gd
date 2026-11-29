extends "test_landscape_ramp_viewport.gd"

# Run with --headless --editor --fixed-fps 60 in a fresh Crimson Landscape Editor Test project.
const QUADS := 63
const ROW := 32
const SAMPLE_WIDTH := QUADS * 2 + 1
const LEFT := Vector2i.ZERO
const RIGHT := Vector2i(1, 0)
const TARGET := &"layer_1"

var world: StreamingWorld


func _make_scene() -> String:
	var folder := "res://.godot/test-fixtures/unloaded-landscape-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := StreamingWorld.new()
	scene.name = "UnloadedBoundaryFixture"
	scene.cell_size = QUADS
	scene.world_size = Vector2i(QUADS * 2, QUADS)
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.sculpt_resolution = QUADS
	ground.storage_path = folder.path_join("terrain")
	ground.show_terrain_overview = true
	ground.water_enabled = false
	ground.set_paint_layer_material(1, LegacySpecularMaterial3D.new())
	scene.add_child(ground)
	ground.owner = scene
	root.add_child(scene)
	var packed := PackedScene.new()
	var ok := ground.create_flat(Vector2i(2, 1), QUADS, QUADS) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := folder.path_join("scene.tscn")
	return path if ok and ResourceSaver.save(packed, path) == OK else ""


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	world = terrain.get_parent() as StreamingWorld
	if not _check(world != null and terrain.get_height_segments_per_cell() == QUADS, "Open the matched streaming grid with 1 m sample spacing"):
		quit(1)
		return
	world.load_editor_region(Rect2i(LEFT, Vector2i(2, 1)))
	if not _check(world.is_editor_cell_loaded(LEFT) and world.is_editor_cell_loaded(RIGHT), "Both authored components are explicitly loaded"):
		quit(1)
		return
	if not _check(history != null, "Find the terrain's editor Undo history"):
		quit(1)
		return
	for painting: bool in [false, true]:
		await _exercise_brush(painting)
	await _exercise_visibility_brush()
	await _exercise_component_brush()
	await _exercise_flatten_slope_reference()
	print("LANDSCAPE_UNLOADED_BOUNDARY assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _prepare_brush(painting: bool) -> bool:
	tabs.current_tab = 1 if painting else 0
	await _frames(8)
	var radius := editor.find_child("TerrainPaintRadius" if painting else "TerrainBrushRadius", true, false) as SpinBox
	var strength := editor.find_child("TerrainPaintStrength" if painting else "TerrainBrushStrength", true, false) as SpinBox
	var falloff := editor.find_child("TerrainPaintFalloff" if painting else "TerrainSculptFalloff", true, false) as SpinBox
	if radius == null or strength == null or falloff == null:
		return false
	radius.value = 4.0 if radius.suffix.contains("m") else 400.0
	strength.value = 0.7 if painting else 0.3
	falloff.value = 0.5
	if painting:
		var targets := editor.find_child("TerrainPaintPalette", true, false) as ItemList
		if targets == null:
			return false
		for row in targets.item_count:
			if StringName(targets.get_item_metadata(row)) == TARGET:
				targets.select(row)
				targets.item_selected.emit(row)
				return true
	else:
		var tools := editor.find_child("TerrainSculptTools", true, false)
		if tools == null:
			return false
		for tool in tools.get_children():
			if tool is Button and tool.text == "Raise":
				tool.pressed.emit()
				return true
	return false


func _pose_boundary_camera() -> void:
	var center := terrain.to_global(Vector3(QUADS, 0, ROW))
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 42.0
	camera.global_position = center + Vector3.UP * 100.0
	camera.look_at(center, Vector3.FORWARD)


func _boundary_pixel(x: float) -> Vector2:
	return camera.unproject_position(terrain.to_global(Vector3(x, 0, ROW)))


func _click_at(x: float) -> void:
	_pose_boundary_camera()
	var pixel := _boundary_pixel(x)
	_move(pixel - Vector2(0, 1), pixel, false)
	_button(pixel, true)
	_button(pixel, false)


func _surface_data(painting: bool) -> Variant:
	return terrain.get_paint_target_image(TARGET).get_data() if painting else terrain.get_heights()


func _assert_rejected(painting: bool, x: float, baseline: Variant, message: String) -> void:
	var action := history.get_current_action()
	_click_at(x)
	_check(_surface_data(painting) == baseline, message)
	_check(history.get_current_action() == action, "A rejected brush creates no Undo action")
	if history.get_current_action() != action:
		history.undo()


func _assert_applied(painting: bool, x: float, sample: int, baseline: Variant,
		message: String, untouched_sample := -1) -> void:
	var action := history.get_current_action()
	_click_at(x)
	var changed: Variant = _surface_data(painting)
	var index := ROW * SAMPLE_WIDTH + sample
	_check(changed[index] > baseline[index], message)
	if untouched_sample >= 0:
		var absent_index := ROW * SAMPLE_WIDTH + untouched_sample
		_check(changed[absent_index] == baseline[absent_index], "The unavailable component's interior receives no contribution")
	if _check(history.get_current_action() == action + 1, "One accepted viewport stroke creates one Undo action"):
		_check(history.undo() and _surface_data(painting) == baseline, "Undo restores every sample affected by the stroke")


func _assert_recovers_while_held(painting: bool, baseline: Variant, tool: String) -> void:
	var action := history.get_current_action()
	_pose_boundary_camera()
	var start := _boundary_pixel(61.25)
	_move(start - Vector2(0, 1), start, false)
	_button(start, true)
	await _frames(3)
	_check(_surface_data(painting) == baseline, "%s begins over a rejected footprint without modifying the terrain" % tool)
	_pose_boundary_camera()
	var safe := _boundary_pixel(51.25)
	_move(start, safe, true)
	await _frames(3)
	_pose_boundary_camera()
	_button(_boundary_pixel(51.25), false)
	var changed: Variant = _surface_data(painting)
	_check(changed[ROW * SAMPLE_WIDTH + 51] > baseline[ROW * SAMPLE_WIDTH + 51]
			and changed[ROW * SAMPLE_WIDTH + QUADS] == baseline[ROW * SAMPLE_WIDTH + QUADS],
			"%s can resume in a loaded footprint during the same held stroke" % tool)
	if _check(history.get_current_action() == action + 1, "The recovered gesture produces one Undo action"):
		_check(history.undo() and _surface_data(painting) == baseline, "Undo restores the recovered gesture as one edit")


func _exercise_brush(painting: bool) -> void:
	var tool := "Paint" if painting else "Raise"
	if not _check(await _prepare_brush(painting), "Select ordinary circle %s controls" % tool):
		return
	var baseline: Variant = _surface_data(painting)
	world.unload_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	_check(world.is_editor_cell_loaded(LEFT) and not world.is_editor_cell_loaded(RIGHT)
			and terrain.has_terrain_component(RIGHT), "Unloading the east component preserves its authored topology")
	_assert_rejected(painting, 61.25, baseline, "%s rejects the entire loaded-side stamp that crosses into the east component" % tool)
	# The circle ends before x=63, but ceil(57.75 + 4) + 1 reaches that unloaded component.
	_assert_rejected(painting, 57.75, baseline, "%s rejects when only the exclusive stamp bound reaches the east component" % tool)
	_assert_applied(painting, 56.75, 57, baseline, "%s accepts a fresh stroke one grid sample away from the guarded boundary" % tool)
	await _assert_recovers_while_held(painting, baseline, tool)
	world.load_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	_check(world.is_editor_cell_loaded(RIGHT), "Loading the east component restores eligibility across the shared edge")
	_assert_applied(painting, 61.25, QUADS, baseline, "%s updates the exact shared vertex once both components are loaded" % tool)
	world.unload_editor_region(Rect2i(LEFT, Vector2i.ONE))
	# The stamp's lower bound x=63 includes the vertex owned by the west component.
	_assert_rejected(painting, 67.25, baseline, "%s guards shared lower-bound vertices against the unloaded west component" % tool)
	_assert_applied(painting, 68.25, 68, baseline, "%s accepts the next stroke with its lower bound beyond the shared vertex" % tool)
	world.load_editor_region(Rect2i(LEFT, Vector2i.ONE))
	terrain.set_inactive_terrain_components([RIGHT])
	world.unload_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	_check(not terrain.has_terrain_component(RIGHT), "Mark the east slot deleted before repeating the cross-boundary stroke")
	_assert_applied(painting, 61.25, QUADS, baseline, "%s can still update the shared edge bordering a deleted component" % tool, QUADS + 1)
	_check(_surface_data(painting) == baseline, "Deleting a component and undoing a neighboring stroke leave the original samples intact")
	terrain.set_inactive_terrain_components([])
	world.load_editor_region(Rect2i(RIGHT, Vector2i.ONE))


func _exercise_visibility_brush() -> void:
	if not _check(await _prepare_brush(false), "Find the circular Visibility brush settings"):
		return
	var tools := editor.find_child("TerrainSculptTools", true, false)
	var visibility: Button
	for tool in tools.get_children():
		if tool is Button and tool.text == "Visibility":
			visibility = tool
			break
	if not _check(visibility != null, "Find Visibility in the native Sculpt tools"):
		return
	visibility.pressed.emit()
	await _frames(3)
	var state := terrain.get_visibility_edit_layer_state()
	var action := history.get_current_action()
	world.unload_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	_click_at(61.25)
	_check(terrain.get_visibility_edit_layer_state() == state and history.get_current_action() == action,
			"Visibility rejects a stroke overlapping an unloaded component without writing samples or Undo")
	if history.get_current_action() != action:
		history.undo()
	_click_at(56.75)
	_check(terrain.is_height_quad_hidden(Vector2i(57, ROW)),
			"Visibility cuts the loaded footprint once its whole brush bound is eligible")
	if _check(history.get_current_action() == action + 1, "The allowed Visibility stroke is undoable"):
		_check(history.undo() and terrain.get_visibility_edit_layer_state() == state,
				"Visibility Undo restores the full authored visibility state")
	world.load_editor_region(Rect2i(RIGHT, Vector2i.ONE))


func _exercise_component_brush() -> void:
	if not _check(await _prepare_brush(false), "Return to Raise for the Component brush"):
		return
	var shape := editor.find_child("TerrainSculptBrushShape", true, false) as OptionButton
	var size := editor.find_child("TerrainSculptComponentBrushSize", true, false) as SpinBox
	if not _check(shape != null and size != null, "Find the Component brush and its grid footprint controls"):
		return
	var component_index := -1
	for index in shape.item_count:
		if shape.get_item_text(index) == "Component":
			component_index = index
			break
	if not _check(component_index >= 0, "Select the Component brush shape"):
		return
	shape.select(component_index)
	shape.item_selected.emit(component_index)
	size.value = 2
	var baseline: Variant = _surface_data(false)
	world.unload_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	await _frames(3)
	_assert_applied(false, 48.25, 25, baseline, "The Component brush edits the loaded member of a two-component footprint", 90)
	world.load_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	_assert_applied(false, 48.25, 90, baseline, "The same Component brush reaches the east interior after loading")


func _exercise_flatten_slope_reference() -> void:
	var tools := editor.find_child("TerrainSculptTools", true, false)
	var strength := editor.find_child("TerrainBrushStrength", true, false) as SpinBox
	var shape := editor.find_child("TerrainSculptBrushShape", true, false) as OptionButton
	var slope := editor.find_child("TerrainFlattenMatchSlope", true, false) as CheckBox
	var combined := editor.find_child("TerrainEditLayersCombined", true, false) as CheckBox
	if not _check(tools != null and strength != null and shape != null and slope != null and combined != null,
			"Find streamed raw Slope Flatten controls"):
		return
	for tool in tools.get_children():
		if tool is Button and tool.text == "Flatten":
			tool.pressed.emit()
			break
	shape.select(0)
	shape.item_selected.emit(0)
	strength.value = 1.0
	slope.button_pressed = true
	combined.button_pressed = false
	var baseline := terrain.get_heights()
	for z in QUADS + 1:
		for x in SAMPLE_WIDTH:
			baseline[z * SAMPLE_WIDTH + x] = 12.0 + 0.5 * maxf(0.0, x - QUADS)
	terrain.set_heights(baseline)
	terrain.enable_height_edit_layers()
	await _frames(3)
	world.unload_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	var action := history.get_current_action()
	_click_at(QUADS + 0.25)
	_check(terrain.get_heights() == baseline and history.get_current_action() == action,
			"An extrapolated Circle stroke cannot use an unloaded neighbor as its raw slope source")
	if history.get_current_action() != action:
		history.undo()

	world.load_editor_region(Rect2i(RIGHT, Vector2i.ONE))
	_click_at(QUADS + 0.25)
	var index := ROW * SAMPLE_WIDTH + QUADS - 1
	_check(terrain.get_heights()[index] < baseline[index],
			"The same raw slope reference extends the loaded east slope into the west footprint")
	if _check(history.get_current_action() == action + 1, "Only the loaded raw slope reference creates Undo"):
		_check(history.undo() and terrain.get_heights() == baseline, "Slope Flatten Undo restores the shared streamed edge")

	terrain.set_inactive_terrain_components([RIGHT])
	_click_at(QUADS + 0.25)
	_check(terrain.get_heights() == baseline and history.get_current_action() == action,
			"A deleted source component cannot supply a raw plane through its dormant height samples")
	terrain.set_inactive_terrain_components([])
