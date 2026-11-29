extends SceneTree

# Run with the Crimson editor at --fixed-fps 60 in a headless project.
const CENTER := Vector2(64.0, 32.0)
const WIDTH := 129
const HEIGHT_UNIT := 1.0 / 128.0
const SCULPT_DOSE := 15.0 * HEIGHT_UNIT

var failures := 0
var assertions := 0
var terrain: CrimsonTerrain
var editor: Control
var input_surface: Control
var camera: Camera3D
var history: UndoRedo
var tools: Node
var radius: SpinBox
var strength: SpinBox
var falloff: SpinBox


func _initialize() -> void:
	_run.call_deferred()


func _check(condition: bool, message: String) -> bool:
	assertions += 1
	print("PASS " if condition else "FAIL ", message)
	if not condition:
		failures += 1
	return condition


func _frames(count: int) -> void:
	for i in count:
		await process_frame


func _make_scene() -> String:
	var folder := "res://.godot/test-fixtures/sculpt-smooth-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := Node3D.new()
	scene.name = "LandscapeSculptSmoothFixture"
	root.add_child(scene)
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = folder.path_join("terrain")
	ground.sculpt_resolution = 64
	ground.water_enabled = false
	ground.show_terrain_overview = true
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var prepared := ground.create_flat(Vector2i(2, 1), 64, 64) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := folder.path_join("scene.tscn")
	return path if prepared and ResourceSaver.save(packed, path) == OK else ""


func _control(name: String) -> Node:
	return editor.find_child(name, true, false)


func _select_tool(label: String) -> bool:
	for tool in tools.get_children():
		if tool is Button and tool.text == label:
			tool.pressed.emit()
			return true
	return false


func _select_option(option: OptionButton, index: int) -> void:
	option.select(index)
	option.item_selected.emit(index)


func _set_brush_size(meters: float) -> void:
	radius.value = meters if radius.suffix.contains("m") else meters * 100.0


func _pixel(at: Vector2) -> Vector2:
	var target := terrain.to_global(Vector3(at.x, 0.0, at.y))
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 90.0
	camera.global_position = target + Vector3.UP * 1000.0
	camera.look_at(target, Vector3.FORWARD)
	return camera.unproject_position(target)


func _tap(lower := false, at := CENTER, control := false) -> void:
	for down: bool in [true, false]:
		_button(down, at, MOUSE_BUTTON_LEFT, lower, control)


func _button(down: bool, at: Vector2, index: MouseButton, shift := false, control := false, alt := false, pen_pressure := -1.0, held_mask := 0) -> void:
	var event := InputEventMouseButton.new()
	event.position = _pixel(at)
	event.global_position = input_surface.get_global_rect().position + event.position
	event.button_index = index
	event.button_mask = held_mask | (1 << (index - 1) if down else 0)
	event.pressed = down
	event.shift_pressed = shift
	event.ctrl_pressed = control
	event.alt_pressed = alt
	event.pen_pressure = pen_pressure
	input_surface.gui_input.emit(event)


func _mouse_motion(at: Vector2, held := false) -> void:
	var event := InputEventMouseMotion.new()
	event.position = _pixel(at)
	event.global_position = input_surface.get_global_rect().position + event.position
	event.relative = Vector2(0.0, 1.0)
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if held else 0
	input_surface.gui_input.emit(event)


func _hover(at: Vector2) -> void:
	_mouse_motion(at)


func _sample(offset := Vector2i.ZERO) -> float:
	var sample := Vector2i(CENTER) + offset
	return terrain.get_heights()[sample.y * WIDTH + sample.x]


func _filled(value: float) -> PackedFloat32Array:
	var heights := terrain.get_heights()
	heights.fill(value)
	return heights


func _run() -> void:
	if not _check(Engine.is_editor_hint() and DisplayServer.get_name() == "headless", "Running Crimson's editor without a display"):
		quit(1)
		return
	await _frames(25)
	var path := _make_scene()
	if not _check(not path.is_empty(), "Save a clean two-cell heightfield fixture"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not _check(terrain != null, "Open the freshly saved terrain scene"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(30)
	editor = EditorInterface.get_base_control()
	tools = _control("TerrainSculptTools")
	radius = _control("TerrainBrushRadius") as SpinBox
	strength = _control("TerrainBrushStrength") as SpinBox
	falloff = _control("TerrainSculptFalloff") as SpinBox
	var edit := _control("EditTerrain") as Button
	var tabs := _control("TerrainAuthoringTabs") as TabContainer
	if not _check(edit != null and tabs != null and tools != null and radius != null and strength != null and falloff != null, "Find the terrain authoring controls"):
		quit(1)
		return
	tabs.current_tab = 0
	edit.button_pressed = true
	await _frames(8)
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	input_surface = container.get_parent().get_child(container.get_index() + 1) as Control
	var editor_history := EditorInterface.get_editor_undo_redo()
	history = editor_history.get_history_undo_redo(editor_history.get_object_history_id(terrain))
	if not _check(input_surface != null and history != null, "Connect the native viewport input and editor undo"):
		quit(1)
		return
	await _test_circle_and_clay()
	await _test_packed_clay()
	await _test_actor_scale_and_height_range()
	await _test_erase()
	await _test_packed_smooth()
	await _test_gestures()
	await _test_stock_sculpt_viewport()
	await _test_pen_pressure()
	await _test_mixed_pointer_strokes()
	await _test_captured_sculpt_navigation()
	await _test_captured_sculpt_wheel()
	await _test_captured_sculpt_focus_loss()
	await _test_held_brush_trace_miss()
	await _test_brush_edge_projection()
	await _test_typed_brush_precision()
	await _test_textured_brushes()
	await _test_height_edit_layers(path)
	_test_packed_landscape_resample()
	await _test_alpha_refinement_direction()
	print("LANDSCAPE_SCULPT_SMOOTH assertions=%d failures=%d" % [assertions, failures])
	quit(1 if failures else 0)


func _test_circle_and_clay() -> void:
	var curve := _control("TerrainSculptFalloffCurve") as OptionButton
	var clay := _control("TerrainSculptClay") as CheckBox
	if not _check(_select_tool("Raise") and curve != null and clay != null, "Find Sculpt's circular falloff and Clay settings"):
		return
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	var original := _filled(0.0)
	terrain.set_heights(original)
	await _frames(2)
	for mode in 4:
		_select_option(curve, mode)
		_tap()
		var name := curve.get_item_text(mode)
		var includes_rim := mode == CrimsonTerrain.SCULPT_FALLOFF_SPHERICAL or mode == CrimsonTerrain.SCULPT_FALLOFF_TIP
		_check(_sample() == SCULPT_DOSE, "%s Sculpt uses 15 height units at 0.3 strength, size 800 and 60 fps" % name)
		_check(_sample(Vector2i(8, 0)) == (SCULPT_DOSE if includes_rim else 0.0), "%s handles a sample exactly on the zero-falloff rim" % name)
		_check(_sample(Vector2i(9, 0)) == 0.0, "%s leaves the first sample beyond the rim unchanged" % name)
		history.undo()
		_check(terrain.get_heights() == original, "%s restores every sample on Undo" % name)

	_select_option(curve, CrimsonTerrain.SCULPT_FALLOFF_SMOOTH)
	clay.button_pressed = true
	for is_lower: bool in [false, true]:
		_tap(is_lower)
		var delta := -SCULPT_DOSE if is_lower else SCULPT_DOSE
		_check(_sample(Vector2i(-3, 0)) == delta and _sample() == delta and _sample(Vector2i(3, 0)) == delta, "Clay applies a level signed plane across the shared tile edge, lower=%s" % is_lower)
		history.undo()
		_check(terrain.get_heights() == original, "Undo restores the entire Clay footprint, lower=%s" % is_lower)
	clay.button_pressed = false
	_tap(true, CENTER, true)
	_check(_sample() == -SCULPT_DOSE, "Ctrl+Shift preserves the selected Sculpt tool and Shift's negative dose")
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores a modified Sculpt stroke")
	_tap(false, CENTER, true)
	_check(_sample() == SCULPT_DOSE, "With Unreal's default Ctrl behavior, Ctrl+LMB still sculpts")
	history.undo()


func _test_packed_clay() -> void:
	var clay := _control("TerrainSculptClay") as CheckBox
	if not _check(_select_tool("Raise") and clay != null, "Find the Clay brush for the packed-height test"):
		return
	var authored := _filled(0.0)
	for index in authored.size():
		var x := index % WIDTH
		var z := floori(float(index) / WIDTH)
		var ripple := (37 * x + 53 * z + 3 * x * z) % 401 - 200
		var plateau := ((floori(x / 11.0) + floori(z / 13.0)) % 4) * 192
		authored[index] = (2 * ripple + plateau + floori((x + z) / 3.0) - 280) * HEIGHT_UNIT
	terrain.set_heights(authored)
	clay.button_pressed = true
	strength.value = 0.3
	falloff.value = 0.5
	_set_brush_size(20.48)
	await _frames(2)
	# Packed-height thresholds from the native Landscape Clay
	# calculation at a fractional center on a non-flat source heightfield.
	var checkpoints := [
		[Vector3i(66, 21, 243), Vector3i(75, 24, 630), Vector3i(74, 34, 710), Vector3i(56, 40, -337)],
		[Vector3i(61, 17, 71), Vector3i(69, 24, 342), Vector3i(52, 30, -627), Vector3i(58, 50, -140)],
	]
	for lower in 2:
		_tap(bool(lower), Vector2(63.25, 32.5))
		var painted := terrain.get_heights()
		for point: Vector3i in checkpoints[lower]:
			var packed := roundi(painted[point.y * WIDTH + point.x] / HEIGHT_UNIT)
			_check(packed == point.z, "Clay packed sample (%d, %d), lower=%s, is %d, expected %d" % [point.x, point.y, bool(lower), packed, point.z])
		history.undo()
		_check(terrain.get_heights() == authored, "Undo restores the rugged packed Clay input")

	# Older heightfields can contain heights between packed sample levels.
	var fractional := _filled(HEIGHT_UNIT * 0.5)
	terrain.set_heights(fractional)
	await _frames(2)
	_tap()
	_check(_sample() == (39.0 + 0.5) * HEIGHT_UNIT, "Clay retains a fractional legacy height offset")
	history.undo()
	_check(terrain.get_heights() == fractional, "Undo restores the fractional Clay input")
	terrain.set_heights(_filled(0.0))
	clay.button_pressed = false
	_set_brush_size(8.0)
	falloff.value = 0.0


func _test_actor_scale_and_height_range() -> void:
	terrain.scale = Vector3(2.0, 2.0, 1.0)
	var original := _filled(0.0)
	terrain.set_heights(original)
	await _frames(2)
	_tap()
	_check(_sample() == 8.0 * HEIGHT_UNIT, "Sculpt converts its world-space dose into the scaled actor's height units")
	_check(_sample(Vector2i(3, 0)) == 8.0 * HEIGHT_UNIT and _sample(Vector2i(5, 0)) == 0.0, "The brush footprint uses landscape X scale to convert its world size to samples")
	history.undo()
	_check(terrain.get_heights() == original, "Scaled brush stroke restores the full heightfield on Undo")
	var clay := _control("TerrainSculptClay") as CheckBox
	if clay != null:
		terrain.rotation_degrees.z = 18.0
		clay.button_pressed = true
		await _frames(2)
		_tap()
		_check(_sample() == 8.0 * HEIGHT_UNIT, "Clay uses the scale-adjusted heightmap plane when the terrain actor is tilted")
		history.undo()
		_check(terrain.get_heights() == original, "Tilted Clay restores the authored plane on Undo")
		clay.button_pressed = false
	terrain.rotation_degrees.z = 0.0
	terrain.scale = Vector3.ONE

	for test_case: Vector3 in [Vector3(255.96875, 255.9921875, 0.0), Vector3(-255.96875, -256.0, 1.0), Vector3(332.125, 332.125 + SCULPT_DOSE, 0.0)]:
		original.fill(test_case.x)
		terrain.set_heights(original)
		await _frames(2)
		_tap(bool(test_case.z))
		_check(_sample() == test_case.y, "Height-range stroke from %.8f m reaches %.8f m, observed %.8f m" % [test_case.x, test_case.y, _sample()])
		history.undo()
		_check(terrain.get_heights() == original, "Undo restores the starting height %.8f m exactly" % test_case.x)


func _select_erase() -> bool:
	var menu := _control("TerrainMoreSculptTools") as OptionButton
	if menu == null:
		return false
	for index in menu.item_count:
		if menu.get_item_text(index) == "Erase":
			_select_option(menu, index)
			return true
	return false


func _test_erase() -> void:
	var shape := _control("TerrainSculptBrushShape") as OptionButton
	var curve := _control("TerrainSculptFalloffCurve") as OptionButton
	if not _check(_select_tool("Raise") and shape != null and curve != null, "Find the shared Sculpt controls before selecting Erase"):
		return
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_ALPHA)
	strength.value = 0.3
	if not _check(_select_erase(), "Select Erase from the native Sculpt tool menu"):
		return
	await _frames(2)
	_check(strength.is_visible_in_tree() and is_equal_approx(strength.value, 0.3), "Erase keeps the same strength control and value as Sculpt")
	_check(not shape.is_visible_in_tree() and curve.is_visible_in_tree(), "Erase restricts its brush to the circular falloffs")
	_select_option(curve, CrimsonTerrain.SCULPT_FALLOFF_LINEAR)
	_set_brush_size(8.0)
	falloff.value = 0.0
	var original := _filled(4.0 * HEIGHT_UNIT)
	var center := int(CENTER.y) * WIDTH + int(CENTER.x)
	original[center - 1] = -4.0 * HEIGHT_UNIT
	original[center + 1] = HEIGHT_UNIT
	original[center + 2] = -HEIGHT_UNIT
	terrain.set_heights(original)
	await _frames(2)
	_tap(true)
	_check(_sample() == 2.0 * HEIGHT_UNIT and _sample(Vector2i(-1, 0)) == -2.0 * HEIGHT_UNIT,
		"Erase rounds positive and negative packed samples toward zero even with Shift held")
	_check(_sample(Vector2i(1, 0)) == 0.0 and _sample(Vector2i(2, 0)) == 0.0,
		"One packed height unit above or below neutral clears at partial strength")
	_check(_sample(Vector2i(9, 0)) == 4.0 * HEIGHT_UNIT, "Erase leaves samples outside the brush unchanged")
	var erased := terrain.get_heights()
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores the packed Erase stroke")
	history.redo()
	_check(terrain.get_heights() == erased, "Redo reapplies the same packed Erase stroke")
	_select_tool("Raise")
	_check(shape.get_selected_id() == CrimsonTerrain.SCULPT_BRUSH_ALPHA, "Leaving Erase restores the previous Sculpt brush family")
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_CIRCLE)


func _test_packed_smooth() -> void:
	var filter := _control("TerrainSmoothFilterRadius") as SpinBox
	var detail := _control("TerrainSmoothDetailEnabled") as CheckBox
	var detail_scale := _control("TerrainSmoothDetail") as SpinBox
	if not _check(_select_tool("Smooth") and filter != null and detail != null and detail_scale != null, "Find the Smooth tool and both filter controls"):
		return
	_check(detail_scale.max_value == 0.99 and detail_scale.value == 0.3, "Detail Scale exposes Unreal's normalized default and upper limit")
	filter.value = 4.0
	strength.value = 0.3
	_set_brush_size(8.0)
	var i := int(CENTER.y) * WIDTH + int(CENTER.x)
	for height_offset: float in [0.0, 0.00390625]:
		var feature := _filled(height_offset)
		feature[i] += 8.0
		terrain.set_heights(feature)
		await _frames(2)
		_tap()
		_check(_sample() == 5.625 + height_offset, "Smooth matches the packed integer result and preserves the authored %.8f m offset" % height_offset)
		_check(_sample(Vector2i(1, 0)) == 3.0 * HEIGHT_UNIT + height_offset and _sample(Vector2i(9, 0)) == height_offset, "Smooth diffuses into an adjacent sample while the exterior preserves its height")
		history.undo()
		_check(terrain.get_heights() == feature, "Smooth restores the original feature and offsets on Undo")

	detail.button_pressed = true
	detail_scale.value = detail_scale.max_value
	strength.value = 1.0
	# Keep floor/ceil grid bounds stable under tiny viewport ray-rounding offsets.
	_set_brush_size(7.75)
	var impulse := _filled(0.0)
	impulse[i] = 9.0
	terrain.set_heights(impulse)
	await _frames(2)
	_tap()
	# The centered impulse contributes equally to every spectral bin. Sum the
	# measured frequency response directly to avoid depending on an FFT library.
	var expected_peak := _detail_impulse(0, 17, 1152.0, 0.99)
	var expected_neighbor := _detail_impulse(3, 17, 1152.0, 0.99)
	_check(_sample() == expected_peak and _sample(Vector2i(3, 0)) == expected_neighbor, "Detail Smoothing matches the quantized frequency response at the peak and a nearby sample")
	_check(_sample(Vector2i(9, 0)) == 0.0, "Detail Smoothing keeps the exterior unchanged")
	history.undo()
	_check(terrain.get_heights() == impulse, "Detail Smoothing restores the impulse exactly on Undo")

	# This packed sample lands immediately below an integer threshold in the
	# installed Unreal 5.8 KISS FFT 1.29 reference and rounds differently
	# under the prior double-precision transform.
	strength.value = 0.3
	var seeded := _filled(0.0)
	var random := 0xda92e72c
	for _discard in 9 * 19:
		random = (random * 1664525 + 1013904223) & 0xffffffff
	for z in range(-8, 9):
		for x in range(-8, 9):
			random = (random * 1664525 + 1013904223) & 0xffffffff
			seeded[i + z * WIDTH + x] = ((random >> 8) % 2048 - 1024) * HEIGHT_UNIT
	terrain.set_heights(seeded)
	await _frames(2)
	_tap()
	var packed_neighbor := roundi(_sample(Vector2i(0, -6)) / HEIGHT_UNIT) + 32768
	_check(packed_neighbor == 32622, "Detail Smooth preserves the reference rounding boundary of 32622, observed %d" % packed_neighbor)
	history.undo()
	_check(terrain.get_heights() == seeded, "Undo preserves the deterministic source samples after Detail Smoothing")


func _detail_impulse(offset_x: int, side: int, units: float, detail_scale: float) -> float:
	var gain := 0.0
	var cutoff_squared := pow(side * (1.0 - detail_scale), 2.0)
	var center := side >> 1
	for y in side:
		var fy := y if y < center else y - side
		for x in side:
			var fx := x if x < center else x - side
			var phase := TAU * x * offset_x / side
			gain += cos(phase) / (1.0 + (fx * fx + fy * fy) / cutoff_squared)
	return floorf(units * gain / (side * side)) * HEIGHT_UNIT


func _right_drag(delta: Vector2, left_held := false) -> void:
	var event := InputEventMouseMotion.new()
	event.position = _pixel(CENTER)
	event.global_position = input_surface.get_global_rect().position + event.position
	event.relative = delta
	event.button_mask = MOUSE_BUTTON_MASK_RIGHT | (MOUSE_BUTTON_MASK_LEFT if left_held else 0)
	event.ctrl_pressed = true
	event.alt_pressed = true
	input_surface.gui_input.emit(event)


func _test_gestures() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find continuous Sculpt controls for viewport gesture tests"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.5
	await _frames(2)
	_hover(CENTER)
	_button(true, CENTER, MOUSE_BUTTON_RIGHT, false, true, true)
	_right_drag(Vector2(12.0, 2.0))
	_check(radius.value == 840.0 and is_equal_approx(falloff.value, 0.5), "Ctrl+Alt right-drag on the horizontal axis increases size by five percent")
	_right_drag(Vector2(1.0, -12.0))
	_check(radius.value == 840.0 and is_equal_approx(falloff.value, 0.55), "The upward right-drag adjusts falloff alone")
	_button(false, CENTER, MOUSE_BUTTON_RIGHT)
	_right_drag(Vector2(-12.0, 1.0))
	_check(radius.value == 840.0 and is_equal_approx(falloff.value, 0.55), "Releasing the right button ends brush adjustment")
	_check(terrain.get_heights() == original, "Changing brush settings leaves the terrain untouched")

	_set_brush_size(8.0)
	falloff.value = 0.5
	stationary.button_pressed = false
	var adjusted_stroke_version := history.get_version()
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	_button(true, CENTER, MOUSE_BUTTON_RIGHT, false, true, true, -1.0, MOUSE_BUTTON_MASK_LEFT)
	_right_drag(Vector2(12.0, 2.0), true)
	_right_drag(Vector2(1.0, -12.0), true)
	_check(radius.value == 840.0 and is_equal_approx(falloff.value, 0.55), "Adjusting a held Sculpt stroke updates Size and Falloff")
	_button(false, CENTER, MOUSE_BUTTON_RIGHT, false, false, false, -1.0, MOUSE_BUTTON_MASK_LEFT)
	_check(history.get_version() == adjusted_stroke_version, "Releasing brush adjustment preserves the active Sculpt transaction")
	var travel := Vector2(16, 0)
	_mouse_motion(CENTER + travel, true)
	await _frames(2)
	_button(false, CENTER + travel, MOUSE_BUTTON_LEFT)
	_check(_sample() == SCULPT_DOSE and _sample(Vector2i(travel)) == 16.0 * HEIGHT_UNIT, "Sculpt continues at the new size after adjustment without a second left press")
	history.undo()
	_check(terrain.get_heights() == original, "The original and resized Sculpt dabs undo together")

	_set_brush_size(8.0)
	stationary.button_pressed = false
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	stationary.button_pressed = true
	await _frames(23)
	_button(false, CENTER, MOUSE_BUTTON_LEFT)
	_check(_sample() == SCULPT_DOSE, "A stroke started without continuous application does not repeat if the option changes during the stroke")
	history.undo()
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	stationary.button_pressed = false
	await _frames(23)
	_button(false, CENTER, MOUSE_BUTTON_LEFT)
	_check(_sample() > SCULPT_DOSE, "A stroke started with continuous application repeats after 0.25 seconds")
	history.undo()
	_check(terrain.get_heights() == original, "A continuous stroke keeps all samples in one undo group")
	stationary.button_pressed = true


func _pen_motion(pressure: float, held := true) -> void:
	var event := InputEventMouseMotion.new()
	event.position = _pixel(CENTER)
	event.global_position = input_surface.get_global_rect().position + event.position
	event.pen_pressure = pressure
	event.pressure = pressure
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if held else 0
	input_surface.gui_input.emit(event)


func _pen_button(pressed: bool, pressure: float, alt := false) -> void:
	_button(pressed, CENTER, MOUSE_BUTTON_LEFT, false, false, alt, pressure)


func _send_viewport_key(code: Key, echo := false) -> void:
	var event := InputEventKey.new()
	event.keycode = code
	event.physical_keycode = code
	event.pressed = true
	event.echo = echo
	input_surface.gui_input.emit(event)


func _active_sculpt_tool_name() -> String:
	for control in tools.get_children():
		if control is OptionButton and control.selected > 0:
			return control.get_item_text(control.selected)
		if control is Button and not control is OptionButton and control.button_pressed:
			return control.text
	return ""


func _brush_preview() -> MeshInstance3D:
	for child in terrain.get_children(true):
		if child is MeshInstance3D and child.name == "TerrainBrushPreview":
			return child
	return null


func _test_stock_sculpt_viewport() -> void:
	if not _check(_select_tool("Raise"), "Start the viewport tool cycle on Sculpt"):
		return
	var order: Array[String] = ["Raise", "Erase", "Smooth", "Flatten", "Ramp", "Noise", "Erosion", "Hydro Erosion", "Visibility", "Region Selection", "Copy / Paste", "Mirror"]
	_send_viewport_key(KEY_COMMA)
	_check(_active_sculpt_tool_name() == order[0], "Comma clamps at the first Sculpt tool")
	_send_viewport_key(KEY_PERIOD, true)
	_check(_active_sculpt_tool_name() == order[0], "Key-repeat does not advance the Sculpt tool")
	for index in range(1, order.size()):
		_send_viewport_key(KEY_PERIOD)
		_check(_active_sculpt_tool_name() == order[index], "Period advances Sculpt to " + order[index])
	_send_viewport_key(KEY_PERIOD)
	_check(_active_sculpt_tool_name() == order[-1], "Period clamps at the last Sculpt tool")
	for index in range(order.size() - 2, -1, -1):
		_send_viewport_key(KEY_COMMA)
		_check(_active_sculpt_tool_name() == order[index], "Comma returns Sculpt to " + order[index])

	var tabs := _control("TerrainAuthoringTabs") as TabContainer
	var operation := _control("TerrainPaintTool") as OptionButton
	if _check(tabs != null and operation != null, "Find Paint's native viewport tool selector"):
		tabs.current_tab = 1
		_select_option(operation, 0)
		var paint_order: Array[String] = ["Paint", "Smooth", "Flatten", "Noise", "Visibility", "Region Selection"]
		for index in range(1, paint_order.size()):
			_send_viewport_key(KEY_PERIOD)
			_check(operation.text == paint_order[index], "Period advances Paint to " + paint_order[index])
		_send_viewport_key(KEY_PERIOD)
		_check(operation.text == paint_order[-1], "Period clamps at the last Paint tool")
		_send_viewport_key(KEY_COMMA)
		_check(operation.text == "Visibility", "Comma returns Paint to Visibility")
		_select_option(operation, 0)
		tabs.current_tab = 0

	_select_tool("Raise")
	var authored := _filled(0.0)
	terrain.set_heights(authored)
	strength.value = 0.0
	_set_brush_size(8.0)
	await _frames(2)
	_hover(CENTER)
	var ring := _brush_preview()
	_check(ring != null and ring.visible, "Zero Strength still shows the Sculpt footprint")
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	_send_viewport_key(KEY_PERIOD)
	_check(_active_sculpt_tool_name() == "Raise", "A held zero-strength gesture keeps its original tool")
	_check(terrain.get_heights() == authored, "A zero-strength start leaves every sample untouched")
	strength.value = 0.3
	var next := CENTER + Vector2(2.0, 0.0)
	_mouse_motion(next, true)
	await _frames(1)
	_button(false, next, MOUSE_BUTTON_LEFT)
	_check(_sample(Vector2i(2, 0)) > 0.0, "A held Sculpt stroke applies once strength becomes positive")
	history.undo()
	_check(terrain.get_heights() == authored, "Undo restores the entire mixed-strength Sculpt stroke")


func _test_pen_pressure() -> void:
	var mouse_click := InputEventMouseButton.new()
	_check(mouse_click.pen_pressure == -1.0, "Ordinary mouse input has no pen pressure sample")
	mouse_click.pen_pressure = 0.0
	var localized_click := mouse_click.xformed_by(Transform2D(0.0, Vector2(64.0, 12.0))) as InputEventMouseButton
	_check(localized_click.pen_pressure == 0.0, "Transforming a button event preserves a genuine zero-pressure contact")
	var first := InputEventMouseMotion.new()
	first.pen_pressure = 0.75
	first.pressure = 0.75
	first.relative = Vector2(5.0, 0.0)
	var second := InputEventMouseMotion.new()
	second.pen_pressure = 0.0
	second.pressure = 0.0
	second.relative = Vector2(0.0, 4.0)
	_check(first.accumulate(second) and first.pen_pressure == 0.0 and first.pressure == 0.0 and first.relative == Vector2(5.0, 4.0), "Accumulated tablet motion keeps the latest sampled pressure, including zero")
	_check(not first.accumulate(InputEventMouseMotion.new()) and first.pen_pressure == 0.0, "A physical mouse motion does not overwrite a queued tablet sample")

	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find stock Sculpt controls for tablet pressure tests"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	stationary.button_pressed = false
	await _frames(2)
	_pen_button(true, 0.25)
	_check(_sample() == 4.0 * HEIGHT_UNIT, "The attached quarter-pressure sample scales the first Sculpt application")
	_pen_button(false, 0.0)
	_check(_sample() == 4.0 * HEIGHT_UNIT, "Lifting the pen commits the original stroke without an extra stamp")
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores the quarter-pressure stroke in one step")

	var version := history.get_version()
	terrain.sculpt_resolution = 128
	_pen_button(true, 0.0)
	await _frames(20)
	_pen_button(false, 0.0)
	_check(terrain.get_heights() == original and history.get_version() == version, "A zero-pressure touch and release changes no height samples and records no Undo action")
	_check(terrain.get_height_segments_per_cell() == 64, "A zero-pressure touch also leaves grid refinement pending")
	terrain.sculpt_resolution = 64

	_pen_button(true, 0.0)
	_pen_motion(0.5)
	await _frames(2)
	_check(_sample() == 8.0 * HEIGHT_UNIT, "The first positive pressure at the same screen point applies the new half-pressure sample")
	_pen_button(false, 0.0)
	history.undo()

	stationary.button_pressed = true
	_pen_button(true, 0.25)
	await _frames(12)
	_check(_sample() == 4.0 * HEIGHT_UNIT, "A held tablet stroke waits through the normal stationary threshold")
	await _frames(13)
	var held_height := _sample()
	_check(held_height > 4.0 * HEIGHT_UNIT, "A steady quarter-pressure contact continues to sculpt without motion events")
	_pen_motion(0.0)
	await _frames(24)
	_check(_sample() == held_height, "Changing pressure to zero pauses a held stroke after the stationary delay")
	_pen_motion(0.125)
	await _frames(25)
	_check(_sample() > held_height, "Pressure can resume within the same held stroke without moving the pen")
	_pen_button(false, 0.0)
	history.undo()
	_check(terrain.get_heights() == original, "Continuous pressure changes share the original sculpt Undo group")

	stationary.button_pressed = false
	_pen_motion(0.125, false)
	_tap()
	_check(_sample() == SCULPT_DOSE, "An ordinary mouse click uses full strength after a low-pressure pen hover")
	history.undo()
	_button(true, CENTER, MOUSE_BUTTON_LEFT, false, false, true)
	_button(false, CENTER, MOUSE_BUTTON_LEFT, false, false, true)
	_check(terrain.get_heights() == original, "Alt and an ordinary mouse button remain reserved for navigation")
	_pen_button(true, 0.25, true)
	_pen_button(false, 0.0, true)
	_check(_sample() == 4.0 * HEIGHT_UNIT, "A positive pen contact can start Sculpt under the viewport navigation modifier")
	history.undo()
	stationary.button_pressed = true


func _test_captured_sculpt_navigation() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find Sculpt controls for captured viewport input"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.5
	stationary.button_pressed = false
	var travel := Vector2(16, 0)
	for navigation in [{"name": "Alt", "button": MOUSE_BUTTON_NONE, "mask": 0},
			{"name": "Right mouse", "button": MOUSE_BUTTON_RIGHT, "mask": MOUSE_BUTTON_MASK_RIGHT},
			{"name": "Middle mouse", "button": MOUSE_BUTTON_MIDDLE, "mask": MOUSE_BUTTON_MASK_MIDDLE}]:
		var version := history.get_version()
		var label: String = navigation.name
		var side_button: MouseButton = navigation.button
		var alt := side_button == MOUSE_BUTTON_NONE
		_button(true, CENTER, MOUSE_BUTTON_LEFT)
		if not alt:
			_button(true, CENTER, side_button, false, false, false, -1.0, MOUSE_BUTTON_MASK_LEFT)
		var motion := InputEventMouseMotion.new()
		motion.position = _pixel(CENTER + travel)
		motion.global_position = input_surface.get_global_rect().position + motion.position
		motion.relative = travel
		motion.button_mask = MOUSE_BUTTON_MASK_LEFT | navigation.mask
		motion.alt_pressed = alt
		input_surface.gui_input.emit(motion)
		await _frames(2)
		if not alt:
			_button(false, CENTER + travel, side_button, false, false, false, -1.0, MOUSE_BUTTON_MASK_LEFT)
		_check(history.get_version() == version, label + " leaves the Sculpt stroke active before the left button is released")
		_check(_sample() == SCULPT_DOSE and _sample(Vector2i(travel)) == SCULPT_DOSE,
				label + " while captured preserves the exact raise and drag doses")
		_button(false, CENTER + travel, MOUSE_BUTTON_LEFT)
		_check(history.get_version() != version, label + " stroke commits on the initiating button release")
		history.undo()
		_check(terrain.get_heights() == original, label + " drag remains one Undo operation")
	stationary.button_pressed = true


func _test_captured_sculpt_wheel() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find Sculpt controls for wheel capture"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.5
	stationary.button_pressed = false
	var version := history.get_version()
	var pixel := _pixel(CENTER)
	await _frames(7)
	var idle_camera := camera.global_transform
	var idle_size := camera.size
	_check_sculpt_wheel_settings(pixel, false)
	await _frames(10)
	_check(camera.global_transform.is_equal_approx(idle_camera) and is_equal_approx(camera.size, idle_size),
			"Modified wheel keeps the idle Sculpt camera fixed")
	_check(history.get_version() == version and terrain.get_heights() == original,
			"Idle Sculpt wheel adjustments leave the terrain and Undo history untouched")

	_set_brush_size(8.0)
	strength.value = 0.3
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	await _frames(7)
	var held_camera := camera.global_transform
	var held_size := camera.size
	_check_sculpt_wheel_settings(pixel, true)
	await _frames(10)
	_check(camera.global_transform.is_equal_approx(held_camera) and is_equal_approx(camera.size, held_size),
			"Modified wheel keeps the captured Sculpt camera fixed")
	for direction: MouseButton in [MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_DOWN]:
		var before := camera.global_transform
		var before_size := camera.size
		_send_sculpt_wheel(pixel, direction, true)
		await _frames(10)
		_check(camera.global_transform.is_equal_approx(before) and is_equal_approx(camera.size, before_size),
				"Wheel %s keeps the captured Sculpt camera fixed" % ("up" if direction == MOUSE_BUTTON_WHEEL_UP else "down"))
	_check(history.get_version() == version, "Wheel input keeps the Sculpt stroke open")
	_button(false, CENTER, MOUSE_BUTTON_LEFT)
	_check(_sample() == SCULPT_DOSE and history.get_version() != version, "After wheel input, left-button release commits only the original Sculpt dab")
	history.undo()
	_check(terrain.get_heights() == original, "The captured dab restores exactly on Undo")
	await _frames(7)
	idle_camera = camera.global_transform
	idle_size = camera.size
	_send_sculpt_wheel(pixel, MOUSE_BUTTON_WHEEL_UP, false)
	await _frames(10)
	_check(not camera.global_transform.is_equal_approx(idle_camera) or not is_equal_approx(camera.size, idle_size),
			"Wheel zoom works again after releasing Sculpt")
	stationary.button_pressed = true


func _check_sculpt_wheel_settings(pixel: Vector2, held: bool) -> void:
	var context := "during a held stroke" if held else "while idle"
	var original_size := radius.value
	var original_strength := strength.value
	var original_falloff := falloff.value
	_send_sculpt_wheel(pixel, MOUSE_BUTTON_WHEEL_UP, held, true)
	_check(radius.value > original_size and is_equal_approx(strength.value, original_strength),
			"Shift+Wheel Up increases Sculpt Size alone " + context)
	var increased_size := radius.value
	_send_sculpt_wheel(pixel, MOUSE_BUTTON_WHEEL_DOWN, held, true)
	_check(radius.value < increased_size and is_equal_approx(strength.value, original_strength),
			"Shift+Wheel Down decreases Sculpt Size alone " + context)

	var adjusted_size := radius.value
	_send_sculpt_wheel(pixel, MOUSE_BUTTON_WHEEL_UP, held, false, true)
	_check(strength.value > original_strength and is_equal_approx(radius.value, adjusted_size),
			"Ctrl+Wheel Up increases Sculpt Strength alone " + context)
	var increased_strength := strength.value
	_send_sculpt_wheel(pixel, MOUSE_BUTTON_WHEEL_DOWN, held, false, true)
	_check(strength.value < increased_strength and is_equal_approx(radius.value, adjusted_size),
			"Ctrl+Wheel Down decreases Sculpt Strength alone " + context)
	_check(is_equal_approx(falloff.value, original_falloff), "Shift and Ctrl wheel preserve Sculpt Falloff " + context)


func _send_sculpt_wheel(pixel: Vector2, direction: MouseButton, left_held: bool, shift := false, control := false) -> void:
	for down: bool in [true, false]:
		var event := InputEventMouseButton.new()
		event.button_index = direction
		event.pressed = down
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if left_held else 0
		event.factor = 1.0
		event.shift_pressed = shift
		event.ctrl_pressed = control
		event.position = pixel
		event.global_position = input_surface.get_global_rect().position + pixel
		input_surface.gui_input.emit(event)


func _test_captured_sculpt_focus_loss() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find the native continuous Sculpt controls for focus loss"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.5
	stationary.button_pressed = true
	await _frames(2)
	input_surface.grab_focus()
	_check(input_surface.has_focus(), "3D viewport owns focus when Sculpt starts")
	var version := history.get_version()
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	await _frames(2)
	_check(_sample() == SCULPT_DOSE and history.get_version() == version, "Starting Sculpt applies its first dab and keeps the transaction open")
	var editor_field := strength.get_line_edit()
	editor_field.grab_focus()
	_check(editor_field.has_focus() and not input_surface.has_focus(), "The Sculpt Strength field takes focus from the active viewport")
	await _frames(32)
	_check(_sample() == SCULPT_DOSE, "A continuous Sculpt stroke stops when its 3D viewport loses focus")
	_check(history.get_version() != version, "Viewport focus loss commits the stroke without an LMB release")
	var committed_version := history.get_version()
	_button(false, CENTER, MOUSE_BUTTON_LEFT)
	_check(history.get_version() == committed_version, "Late LMB release leaves the committed stroke intact")
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores the whole focus-ended stroke")

	input_surface.grab_focus()
	_tap()
	_check(_sample() == SCULPT_DOSE, "Regaining viewport focus starts a fresh ordinary stroke")
	history.undo()
	input_surface.release_focus()


func _test_mixed_pointer_strokes() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find stock Sculpt controls for mixed pointer input"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	stationary.button_pressed = false
	await _frames(2)

	var version := history.get_version()
	_pen_button(true, 0.25)
	_button(true, CENTER, MOUSE_BUTTON_LEFT, true)
	_mouse_motion(CENTER + Vector2(12, 0))
	_button(false, CENTER, MOUSE_BUTTON_LEFT, true)
	_check(_sample() == 4.0 * HEIGHT_UNIT and _sample(Vector2i(12, 0)) == 0.0,
			"Interleaved mouse movement, press and Shift leave the tablet stroke's path and pressure intact")
	_check(history.get_version() == version, "Releasing the mouse keeps the tablet transaction open")
	_pen_motion(0.5)
	await _frames(2)
	_check(_sample() == 12.0 * HEIGHT_UNIT, "The same tablet stroke accepts the next pressure sample after interleaved mouse input")
	_pen_button(false, 0.0)
	_check(history.get_version() != version, "A tagged tablet release closes its own transaction")
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores the entire tablet stroke after mixed input")

	version = history.get_version()
	_button(true, CENTER, MOUSE_BUTTON_LEFT)
	_pen_motion(0.0, false)
	_pen_button(true, 0.25)
	_pen_button(false, 0.0)
	_check(_sample() == SCULPT_DOSE and history.get_version() == version,
			"Pen hover, press and release leave the full-strength mouse stroke and its open transaction intact")
	_mouse_motion(CENTER + Vector2(12, 0), true)
	await _frames(2)
	_check(_sample(Vector2i(12, 0)) == SCULPT_DOSE, "The mouse still applies full strength at the next screen point after pen input")
	_button(false, CENTER + Vector2(12, 0), MOUSE_BUTTON_LEFT)
	_check(history.get_version() != version, "A mouse release closes its own transaction")
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores both samples of the mouse stroke after mixed input")
	stationary.button_pressed = true


func _test_held_brush_trace_miss() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null, "Find Sculpt controls for a held stroke beyond terrain reach"):
		return
	var original := _filled(0.0)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	var last_offset := Vector2i(12, 0)
	var last_hit := CENTER + Vector2(last_offset)
	var beyond_reach := Vector2(-40, 32)
	for apply_while_held: bool in [false, true]:
		terrain.set_heights(original)
		stationary.button_pressed = apply_while_held
		await _frames(2)
		var version := history.get_version()
		_button(true, CENTER, MOUSE_BUTTON_LEFT)
		_mouse_motion(last_hit, true)
		await _frames(10)
		_check(_sample() == SCULPT_DOSE and _sample(last_offset) == SCULPT_DOSE,
				"Raise applies once at the press and once at the last valid hit with Apply While Held %s" % apply_while_held)
		var preview := terrain.get_node_or_null("TerrainBrushPreview") as MeshInstance3D
		_mouse_motion(beyond_reach, true)
		await _frames(3)
		_check(_sample(last_offset) == SCULPT_DOSE,
				"A complete trace miss adds no immediate stamp with Apply While Held %s" % apply_while_held)
		_check(preview != null and preview.visible,
				"The last valid brush footprint stays visible through a trace miss with Apply While Held %s" % apply_while_held)
		await _frames(8)
		var expected_repeat := _sample(last_offset) > SCULPT_DOSE if apply_while_held else _sample(last_offset) == SCULPT_DOSE
		_check(expected_repeat and _sample() == SCULPT_DOSE,
				"At 0.25 seconds since the last hit only the last valid footprint follows Apply While Held %s" % apply_while_held)
		_check(history.get_version() == version,
				"The trace miss leaves the Sculpt transaction open with Apply While Held %s" % apply_while_held)
		_button(false, beyond_reach, MOUSE_BUTTON_LEFT)
		var released := terrain.get_heights()
		await _frames(20)
		_check(terrain.get_heights() == released and history.get_version() != version,
				"Release outside the terrain stops Sculpt and commits once with Apply While Held %s" % apply_while_held)
		history.undo()
		_check(terrain.get_heights() == original, "Undo restores the full stroke with Apply While Held %s" % apply_while_held)
	stationary.button_pressed = true


func _test_brush_edge_projection() -> void:
	var stationary := _control("TerrainSculptApplyWithoutMoving") as CheckBox
	var filter := _control("TerrainSmoothFilterRadius") as SpinBox
	var detail := _control("TerrainSmoothDetailEnabled") as CheckBox
	if not _check(_select_tool("Raise") and stationary != null and filter != null and detail != null,
			"Find Sculpt and Smooth controls for terrain edge tracing"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	stationary.button_pressed = false
	await _frames(2)

	var edges: Array[Vector2i] = [Vector2i(0, 32), Vector2i(WIDTH - 1, 32), Vector2i(64, 0), Vector2i(64, 64)]
	var directions: Array[Vector2i] = [Vector2i.LEFT, Vector2i.RIGHT, Vector2i.UP, Vector2i.DOWN]
	for index in edges.size():
		var edge := edges[index]
		var outward := directions[index]
		var outside := edge + outward * 2
		var interior := edge - outward * 7
		var version := history.get_version()
		_tap(false, Vector2(outside))
		var values := terrain.get_heights()
		var edited := _check(values[edge.y * WIDTH + edge.x] == SCULPT_DOSE,
				"A brush centered beyond edge %s still applies Sculpt to that edge" % edge)
		_check(values[interior.y * WIDTH + interior.x] == 0.0,
				"The Sculpt footprint remains centered outside edge %s" % edge)
		if edited and history.get_version() != version:
			history.undo()
		_check(terrain.get_heights() == original, "Undo restores the complete Sculpt stroke at edge %s" % edge)

	var version := history.get_version()
	_tap(false, Vector2(-10, 32))
	_check(terrain.get_heights() == original and history.get_version() == version,
			"A brush too far outside the terrain changes no samples and records no Undo action")

	_select_tool("Smooth")
	filter.value = 2
	detail.button_pressed = false
	var spike := original.duplicate()
	var spike_index := 32 * WIDTH + 1
	spike[spike_index] = 1.0
	terrain.set_heights(spike)
	await _frames(2)
	version = history.get_version()
	_tap(false, Vector2(-2, 32))
	_check(terrain.get_heights()[spike_index] < 1.0 and history.get_version() != version,
			"Smooth reduces a near-edge spike while its brush center is outside the terrain")
	if history.get_version() != version:
		history.undo()
	_check(terrain.get_heights() == spike, "Undo restores the samples from the projected Smooth stroke")
	stationary.button_pressed = true


func _check_projection(alpha: bool, expected_rotation: Vector2) -> void:
	var projection := terrain.get_node_or_null("TerrainBrushProjection") as MeshInstance3D
	if not _check(projection != null and projection.visible and projection.mesh.get_surface_count() > 0, "The textured brush shows a draped mesh on terrain"):
		return
	var material := projection.material_override as ShaderMaterial
	if not _check(material != null and material.get_shader_parameter("mask_texture") is Texture2D, "The projection uses the loaded brush mask"):
		return
	var rotation: Vector2 = material.get_shader_parameter("mask_rotation")
	_check(bool(material.get_shader_parameter("alpha_stamp")) == alpha and rotation.is_equal_approx(expected_rotation), "Viewport projection uses the same brush mode and rotation as the stroke")


func _submit_brush_number(field: SpinBox, value: String) -> void:
	var line := field.get_line_edit()
	line.text = value
	line.text_submitted.emit(value)


func _test_typed_brush_precision() -> void:
	var shape := _control("TerrainSculptBrushShape") as OptionButton
	var picker := _control("TerrainSculptBrushTexture") as EditorResourcePicker
	var channel := _control("TerrainSculptBrushTextureChannel") as OptionButton
	var use_world := _control("TerrainSculptBrushUseWorldSpace") as CheckBox
	var scale := _control("TerrainSculptBrushPatternScale") as SpinBox
	var rotation := _control("TerrainSculptBrushRotation") as SpinBox
	var pan_u := _control("TerrainSculptBrushPanU") as SpinBox
	var pan_v := _control("TerrainSculptBrushPanV") as SpinBox
	if not _check(_select_tool("Raise") and not [shape, picker, channel, use_world, scale, rotation, pan_u, pan_v].has(null), "Find the native scalar and Pattern controls"):
		return
	var original := _filled(0.0)
	terrain.set_heights(original)
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_CIRCLE)
	_set_brush_size(8.0)
	_submit_brush_number(strength, "0.004")
	_submit_brush_number(falloff, "0.4675")
	await _frames(2)
	_check(is_equal_approx(strength.value, 0.004) and is_equal_approx(falloff.value, 0.4675), "Typed Sculpt Strength and Falloff retain fine values")
	var version := history.get_version()
	_tap()
	_check(_sample() == HEIGHT_UNIT, "Typed 0.004 Sculpt Strength raises the center by one packed unit")
	if history.get_version() != version:
		history.undo()

	var mask := Image.create_empty(16, 16, false, Image.FORMAT_RGBA8)
	mask.fill_rect(Rect2i(0, 0, 8, 16), Color.WHITE)
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_PATTERN)
	_select_option(channel, 3)
	picker.edited_resource = ImageTexture.create_from_image(mask)
	use_world.button_pressed = false
	strength.value = 0.3
	falloff.value = 0.5
	rotation.value = 0.0
	pan_u.value = 0.5
	pan_v.value = 0.5
	_submit_brush_number(scale, "0.127")
	await _frames(2)
	version = history.get_version()
	_tap()
	var projection := terrain.get_node("TerrainBrushProjection") as MeshInstance3D
	var material := projection.material_override as ShaderMaterial
	var mask_scale: Vector2 = material.get_shader_parameter("mask_scale")
	_check(is_equal_approx(mask_scale.x, 1.0 / 0.127) and _sample(Vector2i(2, 2)) == 11.0 * HEIGHT_UNIT,
			"Typed Pattern Scale drives the preview and exact packed height sample")
	if history.get_version() != version:
		history.undo()
	_submit_brush_number(rotation, "12.375")
	_submit_brush_number(pan_u, "0.127")
	_submit_brush_number(pan_v, "0.376")
	await _frames(2)
	_check(is_equal_approx(rotation.value, 12.375) and is_equal_approx(pan_u.value, 0.127) and is_equal_approx(pan_v.value, 0.376),
			"Typed texture rotation and pan retain fine values")
	var scale_slider := _control("TerrainSculptBrushPatternScaleSlider") as HSlider
	var rotation_slider := _control("TerrainSculptBrushRotationSlider") as HSlider
	if _check(scale_slider != null and rotation_slider != null, "Pattern Scale and Rotation provide adjustable sliders"):
		scale_slider.value = 0.875
		rotation_slider.value = 0.25
		_check(is_equal_approx(scale.value, 2.5025) and is_equal_approx(rotation.value, -90.0), "Pattern slider uses exponent three and rotation slider uses the editable 180-degree limits")
		rotation.value = 270.0
		_check(is_equal_approx(rotation.value, 270.0) and rotation_slider.value == 1.0, "Numeric rotation retains its wider typed range")
	rotation.value = 0.0
	pan_u.value = 0.5
	pan_v.value = 0.5
	scale.value = 0.5
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_CIRCLE)
	_check(terrain.get_heights() == original, "Precision fixtures restore the original terrain on Undo")


func _test_textured_brushes() -> void:
	var shape := _control("TerrainSculptBrushShape") as OptionButton
	var picker := _control("TerrainSculptBrushTexture") as EditorResourcePicker
	var channel := _control("TerrainSculptBrushTextureChannel") as OptionButton
	var auto_rotate := _control("TerrainSculptBrushAutoRotate") as CheckBox
	var angle := _control("TerrainSculptBrushRotation") as SpinBox
	if not _check(_select_tool("Raise") and shape != null and picker != null and channel != null and auto_rotate != null and angle != null, "Find the native controls for textured Sculpt brushes"):
		return
	var image := Image.create_empty(64, 64, false, Image.FORMAT_RGB8)
	image.fill_rect(Rect2i(0, 0, 32, 64), Color.RED)
	var asymmetric := ImageTexture.create_from_image(image)
	var original := _filled(0.0)
	terrain.set_heights(original)
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_ALPHA)
	_select_option(channel, 0)
	auto_rotate.button_pressed = true
	picker.edited_resource = asymmetric
	await _frames(2)
	var version := history.get_version()
	_pen_button(true, 0.0)
	_check(terrain.get_heights() == original and history.get_version() == version, "Zero pressure initializes the Alpha brush without editing or opening Undo")
	_check_projection(true, Vector2.RIGHT)
	_pen_motion(0.5)
	await _frames(2)
	_pen_button(false, 0.0)
	_check(_sample(Vector2i(-1, 3)) == 8.0 * HEIGHT_UNIT and _sample(Vector2i(1, -3)) == 0.0, "Changing pen pressure without cursor travel preserves the Alpha stamp direction")
	_check_projection(true, Vector2.RIGHT)
	history.undo()
	_check(terrain.get_heights() == original, "Undo restores the stationary Alpha pressure stamp")
	_tap()
	_check(_sample(Vector2i(-3, 0)) == SCULPT_DOSE and _sample(Vector2i(3, 0)) == 0.0, "The next mouse press stamps along the initialized unrotated axis")
	history.undo()
	_check(terrain.get_heights() == original, "Undo independently restores the next Alpha stamp")

	OS.delay_msec(110)
	_hover(CENTER + Vector2(0, 4))
	_check_projection(true, Vector2.UP)
	_tap(false, CENTER + Vector2(0, 4))
	_check(_sample(Vector2i(0, 1)) == SCULPT_DOSE and _sample(Vector2i(0, 7)) == 0.0, "After the hover points along Z, the asymmetric mask rotates toward the direction of motion")
	history.undo()

	auto_rotate.button_pressed = false
	angle.value = 0.0
	_select_option(channel, 3)
	_tap()
	_check(_sample(Vector2i(-3, 0)) == SCULPT_DOSE and _sample(Vector2i(3, 0)) == 0.0, "An Alpha channel request on an RGB texture samples red")
	history.undo()

	picker.edited_resource = null
	_tap()
	_check(_sample() == SCULPT_DOSE and _sample(Vector2i(8, 0)) == 0.0, "Clearing the Alpha texture picker restores a working built-in stamp")
	_check_projection(true, Vector2.RIGHT)
	history.undo()
	_check(terrain.get_heights() == original, "The built-in brush uses the same undo path")

	var world_space := _control("TerrainSculptBrushUseWorldSpace") as CheckBox
	var repeat_size := _control("TerrainSculptBrushPatternSize") as SpinBox
	var origin_x := _control("TerrainSculptBrushOriginX") as SpinBox
	var origin_z := _control("TerrainSculptBrushOriginZ") as SpinBox
	if not _check(world_space != null and repeat_size != null and origin_x != null and origin_z != null, "Find Pattern world-space repeat controls"):
		return
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_PATTERN)
	_select_option(channel, 0)
	picker.edited_resource = asymmetric
	world_space.button_pressed = true
	repeat_size.value = 8.0
	origin_x.value = CENTER.x
	origin_z.value = CENTER.y
	_set_brush_size(16.0)
	_tap()
	_check(_sample(Vector2i(2, 0)) == 31.0 * HEIGHT_UNIT and _sample(Vector2i(10, 0)) == _sample(Vector2i(2, 0)), "The world-aligned pattern repeats after exactly 8 m")
	_check(_sample(Vector2i(6, 0)) == 0.0, "The repeat's dark band leaves the heightfield untouched")
	_check_projection(false, Vector2.RIGHT)
	history.undo()
	_test_textured_brush_midtones(shape, picker, channel, original)
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_CIRCLE)
	_hover(CENTER)
	var projection := terrain.get_node_or_null("TerrainBrushProjection") as MeshInstance3D
	_check(projection != null and not projection.visible, "Switching to Circle hides the textured projection")


func _test_alpha_refinement_direction() -> void:
	var path := _make_scene()
	if not _check(not path.is_empty(), "Save a fresh terrain for the Alpha refinement fixture"):
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(15)
	terrain = EditorInterface.get_edited_scene_root().get_node("Terrain") as CrimsonTerrain
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	await _frames(5)
	(_control("TerrainAuthoringTabs") as TabContainer).current_tab = 0
	(_control("EditTerrain") as Button).button_pressed = true
	var shape := _control("TerrainSculptBrushShape") as OptionButton
	var picker := _control("TerrainSculptBrushTexture") as EditorResourcePicker
	var channel := _control("TerrainSculptBrushTextureChannel") as OptionButton
	var auto_rotate := _control("TerrainSculptBrushAutoRotate") as CheckBox
	if not _check(_select_tool("Raise") and shape != null and picker != null and channel != null and auto_rotate != null, "Find Alpha controls on the fresh terrain"):
		return
	var image := Image.create_empty(64, 64, false, Image.FORMAT_RGB8)
	image.fill_rect(Rect2i(0, 0, 32, 64), Color.RED)
	picker.edited_resource = ImageTexture.create_from_image(image)
	_select_option(shape, CrimsonTerrain.SCULPT_BRUSH_ALPHA)
	_select_option(channel, 0)
	auto_rotate.button_pressed = true
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	_hover(CENTER - Vector2(4, 0))
	OS.delay_msec(110)
	_hover(CENTER)
	_check_projection(true, Vector2.RIGHT)
	terrain.sculpt_resolution = 128
	OS.delay_msec(110)
	_pen_button(true, 0.5)
	_check(terrain.get_height_segments_per_cell() == 128, "A positive Alpha contact refines the pending height grid")
	_pen_motion(0.75)
	await _frames(2)
	_pen_button(false, 0.0)
	_check_projection(true, Vector2.RIGHT)
	var width := 2 * 128 + 1
	var samples := terrain.get_heights()
	var bright_point := Vector2i(CENTER + Vector2(-1, 3)) * 2
	var dark_point := Vector2i(CENTER + Vector2(1, -3)) * 2
	_check(samples[bright_point.y * width + bright_point.x] == 20.0 * HEIGHT_UNIT and
			samples[dark_point.y * width + dark_point.x] == 0.0, "Pressure-only motion after refinement applies the same Alpha footprint")


func _test_textured_brush_midtones(shape: OptionButton, picker: EditorResourcePicker, channel: OptionButton, original: PackedFloat32Array) -> void:
	var rgb := PackedByteArray()
	rgb.resize(8 * 8 * 3)
	rgb.fill(128)
	var rgba := PackedByteArray()
	rgba.resize(8 * 8 * 4)
	rgba.fill(128)
	var linear_float := Image.create_empty(8, 8, false, Image.FORMAT_RGBF)
	linear_float.fill(Color(0.5, 0.5, 0.5))
	var linear_red := PackedByteArray()
	linear_red.resize(8 * 8)
	linear_red.fill(128)
	var cases := [
		{"name": "RGB color", "image": Image.create_from_data(8, 8, false, Image.FORMAT_RGB8, rgb), "channel": 0, "coverage": 55, "dose": 3},
		{"name": "RGBA color", "image": Image.create_from_data(8, 8, false, Image.FORMAT_RGBA8, rgba), "channel": 1, "coverage": 55, "dose": 3},
		{"name": "RGBA alpha", "image": Image.create_from_data(8, 8, false, Image.FORMAT_RGBA8, rgba), "channel": 3, "coverage": 128, "dose": 8},
		{"name": "linear float", "image": linear_float, "channel": 0, "coverage": 128, "dose": 8},
		{"name": "linear red mask", "image": Image.create_from_data(8, 8, false, Image.FORMAT_R8, linear_red), "channel": 0, "coverage": 128, "dose": 8},
	]
	_set_brush_size(8.0)
	for brush_shape in [CrimsonTerrain.SCULPT_BRUSH_ALPHA, CrimsonTerrain.SCULPT_BRUSH_PATTERN]:
		_select_option(shape, brush_shape)
		var brush_name := shape.get_item_text(shape.selected)
		for sample: Dictionary in cases:
			_select_option(channel, sample.channel)
			picker.edited_resource = ImageTexture.create_from_image(sample.image)
			_tap()
			var projection := terrain.get_node_or_null("TerrainBrushProjection") as MeshInstance3D
			var material := projection.material_override as ShaderMaterial
			var mask_texture := material.get_shader_parameter("mask_texture") as Texture2D
			var coverage := roundi(mask_texture.get_image().get_pixel(0, 0).r * 255.0)
			_check(coverage == sample.coverage and _sample() == sample.dose * HEIGHT_UNIT, "%s uses matching preview and Sculpt coverage for %s midtones" % [brush_name, sample.name])
			history.undo()
		_check(terrain.get_heights() == original, "Undo restores the terrain after every %s midtone stroke" % brush_name)


func _test_height_edit_layers(scene_path: String) -> void:
	var authored := _filled(8.0)
	authored[0] = 332.0
	authored[1] = 8.001234
	terrain.set_heights(authored)
	var original := terrain.get_heights()
	var layer_panel := _control("TerrainEditLayers") as FoldableContainer
	var enable := _control("TerrainEnableEditLayers") as Button
	if not _check(layer_panel != null and enable != null, "Find the native Edit Layers panel and explicit enable control"):
		return
	layer_panel.folded = false
	enable.pressed.emit()
	await _frames(2)
	if not _check(terrain.get_height_edit_layers().size() == 1, "Enable independent edit layers through the terrain panel"):
		return
	_check(terrain.get_heights() == original, "Migrating an existing terrain preserves its full heightfield")
	var base := terrain.get_active_height_edit_layer()
	history.undo()
	_check(terrain.get_height_edit_layers().is_empty() and terrain.get_heights() == original, "Undoing Edit Layers activation preserves the original unlayered terrain")
	history.redo()
	_check(terrain.get_active_height_edit_layer() == base and terrain.get_heights() == original, "Redo restores the same authored base layer and its stable ID")
	await _frames(2)
	var add := _control("TerrainAddEditLayer") as MenuButton
	var stack := _control("TerrainEditLayerStack") as Tree
	if not _check(add != null and stack != null, "The Edit Layers panel exposes the ordered stack and add menu"):
		return
	add.get_popup().id_pressed.emit(0)
	await _frames(2)
	var ridge := terrain.get_active_height_edit_layer()
	if not _check(base > 0 and ridge > base and terrain.get_active_height_edit_layer() == ridge, "A fresh Sculpt layer has an independent, stable active ID"):
		return
	_check(stack.get_selected() != null and stack.get_selected().get_metadata(0) == ridge, "The panel highlights the new active layer")
	_select_tool("Raise")
	_set_brush_size(8.0)
	strength.value = 0.3
	falloff.value = 0.0
	_tap()
	var sculpted := terrain.get_heights()
	_check(_sample() == 8.0 + SCULPT_DOSE and _sample(Vector2i(9, 0)) == 8.0, "Viewport Sculpt adds height only in the selected layer's brush footprint")
	_check(terrain.get_height_edit_layer_input(ridge) == original, "The active ridge leaves the lower layer surface untouched")
	terrain.select_height_edit_layer(base)
	history.undo()
	_check(terrain.get_heights() == original, "Viewport Undo follows the original layer ID after switching active layers")
	history.redo()
	_check(terrain.get_heights() == sculpted, "Viewport Redo restores only the original layer's sculpted footprint")
	terrain.select_height_edit_layer(ridge)
	terrain.set_height_edit_layer_alpha(ridge, 0.5)
	_check(_sample() == 8.0 + 8.0 * HEIGHT_UNIT, "A half-strength layer rounds a native packed height halfway to even")
	terrain.set_height_edit_layer_alpha(ridge, -0.5)
	_check(_sample() == 8.0 - 8.0 * HEIGHT_UNIT, "Negative height layer strength subtracts the same packed Sculpt amount")
	terrain.set_height_edit_layer_alpha(ridge, 1.0)
	terrain.set_height_edit_layer_visible(ridge, false)
	var version := history.get_version()
	_tap()
	_check(terrain.get_heights() == original and history.get_version() == version, "A hidden edit layer blocks viewport writes and adds no Undo action")
	terrain.set_height_edit_layer_visible(ridge, true)
	terrain.set_height_edit_layer_locked(ridge, true)
	_tap()
	_check(terrain.get_heights() == sculpted and history.get_version() == version, "A locked edit layer keeps its visible result and blocks viewport Sculpt")
	_check(not terrain.rename_height_edit_layer(ridge, "Blocked") and not terrain.remove_height_edit_layer(ridge), "Layer locks protect names and layer deletion")
	terrain.set_height_edit_layer_locked(ridge, false)
	if _check(_select_erase(), "Select Erase on an active edit layer"):
		strength.value = 1.0
		_tap()
		_check(_sample() == 8.0 and terrain.get_height_edit_layer_input(ridge) == original,
			"Erase clears the active layer's contribution and preserves the composed layers below it")
		history.undo()
		_check(terrain.get_heights() == sculpted, "Undo restores the erased active layer samples")
	var surface := terrain.add_height_edit_layer("Scripted Surface", 1)
	_check(terrain.get_height_edit_layer_input(surface) == sculpted, "A procedural layer receives the complete stack below its position")
	_check(terrain.write_height_edit_layer_surface(surface, _filled(6.0)) == OK, "Apply a complete absolute-height procedural surface to an alpha layer")
	_check(_sample() == 6.0, "A top alpha layer replaces the composite beneath it")
	terrain.move_height_edit_layer(surface, 1)
	_check(terrain.get_active_height_edit_layer() == surface and _sample() == 6.0 + SCULPT_DOSE, "Moving an alpha layer changes merge order without changing its active ID")
	terrain.set_height_edit_layer_visible(surface, false)
	_check(terrain.get_heights() == sculpted, "Hiding a procedural layer reveals the original non-destructive edit")
	terrain.select_height_edit_layer(ridge)
	var flatten_reference := _control("TerrainFlattenReference") as OptionButton
	var flatten_mode := _control("TerrainFlattenMode") as OptionButton
	var flatten_target := _control("TerrainFlattenTarget") as SpinBox
	var combined := _control("TerrainEditLayersCombined") as CheckBox
	if _check(_select_tool("Flatten") and flatten_reference != null and flatten_mode != null and flatten_target != null and combined != null, "Find the native Flatten controls on an active height edit layer"):
		_select_option(flatten_reference, 1)
		_select_option(flatten_mode, 0)
		strength.value = 1.0
		flatten_target.value = 1000.0
		_tap()
		_check(_sample() == 10.0 and terrain.get_height_edit_layer_input(ridge) == original, "Combined Flatten writes the difference from the layers below the selected layer")
		history.undo()
		combined.button_pressed = false
		flatten_target.value = 100.0
		_tap()
		_check(_sample() == 9.0, "Raw Flatten edits the selected layer's own height without flattening the base")
		history.undo()
		combined.button_pressed = true
		_check(terrain.get_heights() == sculpted, "Undo restores the ridge after both modes of Flatten")
	_test_reserved_height_layer(ridge, sculpted)
	await _test_edit_layer_panel_controls(ridge, surface, base)
	_check(terrain.has_unsaved_changes() and terrain.save_terrain() == OK and not terrain.has_unsaved_changes(), "Save the composed terrain and editable layers in one bake")
	var expected := terrain.get_height_edit_layer_state()
	var stored := ResourceLoader.load(terrain.storage_path.path_join("heightfield.res"), "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	_check(stored != null and stored.get_data().to_float32_array() == sculpted, "The baked heightfield itself contains the rendered composite")
	_check(stored != null and stored.get_meta(&"terrain_height_edit_layers", {}).get("selected") == ridge, "The baked metadata retains the selected layer ID")
	if not _check(EditorInterface.close_scene() == OK, "Close the layered terrain before reopening the authored fixture"):
		return
	await _frames(10)
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(25)
	var reopened := EditorInterface.get_edited_scene_root().get_node_or_null("Terrain") as CrimsonTerrain
	if _check(reopened != null and reopened.get_height_edit_layer_state() == expected and reopened.get_heights() == sculpted, "Reopening restores all independent edits and the baked surface"):
		await _test_height_edit_layer_refinement(reopened, ridge, base)


func _test_reserved_height_layer(ridge: int, sculpted: PackedFloat32Array) -> void:
	var spline := terrain.add_height_edit_layer("Spline Height", 2)
	if not _check(spline != 0 and terrain.get_landscape_spline_height_layer() == spline, "Create a dedicated legacy alpha height layer for Landscape Splines"):
		return
	_check(terrain.add_height_edit_layer("Duplicate Spline Height", 2) == 0 and not terrain.set_height_edit_layer_alpha(spline, 0.5), "The Landscape Spline height layer is unique and its layer alpha stays at one")
	var heights := PackedFloat32Array()
	var alpha_and_flags := PackedInt32Array()
	heights.resize(32 * 32)
	alpha_and_flags.resize(32 * 32)
	heights[0] = 7.0
	alpha_and_flags[0] = 1
	var key := Vector2i(2, 1)
	var block := {"heights": heights, "alpha_and_flags": alpha_and_flags}
	_check(terrain.write_height_edit_layer_alpha_blocks(spline, {key: block}) == OK and _sample() == 7.0 and _sample(Vector2i(1, 0)) == 8.0 + SCULPT_DOSE, "Premultiplied spline height and Lower flags affect only a covered vertex")
	alpha_and_flags[0] = 2
	block.alpha_and_flags = alpha_and_flags
	_check(terrain.write_height_edit_layer_alpha_blocks(spline, {key: block}) == OK and terrain.get_heights() == sculpted, "Raise-only spline flags reject a target below the stack")
	heights[0] = 1.0
	alpha_and_flags[0] = (8192 << 2) | 1
	block.heights = heights
	block.alpha_and_flags = alpha_and_flags
	_check(terrain.write_height_edit_layer_alpha_blocks(spline, {key: block}) == OK and _sample() == 5.0625, "Spline coverage retains its packed share of the height below the layer")
	var previous := terrain.get_heights()
	_check(terrain.write_height_edit_layer_alpha_blocks(spline, {key: block, Vector2i(99, 99): block}) != OK and terrain.get_heights() == previous, "An invalid block leaves the saved spline contribution intact")
	_check(terrain.write_height_edit_layer_alpha_blocks(spline, {}) == OK and terrain.get_heights() == sculpted, "Clearing a spline raster restores the complete authored surface beneath it")
	terrain.remove_height_edit_layer(spline)
	terrain.select_height_edit_layer(ridge)


func _test_edit_layer_panel_controls(ridge: int, surface: int, base: int) -> void:
	await _frames(2)
	var stack := _control("TerrainEditLayerStack") as Tree
	var name := _control("TerrainEditLayerName") as LineEdit
	var rename_button := _control("TerrainEditLayerRename") as Button
	var move_up := _control("TerrainEditLayerMoveUp") as Button
	var move_down := _control("TerrainEditLayerMoveDown") as Button
	var remove := _control("TerrainEditLayerRemove") as Button
	var paint_alpha := _control("TerrainEditLayerPaintAlpha") as SpinBox
	var height_alpha := _control("TerrainEditLayerHeightAlpha") as SpinBox
	var combined := _control("TerrainEditLayersCombined") as CheckBox
	if not _check(stack != null and name != null and rename_button != null and move_up != null and move_down != null and remove != null and paint_alpha != null and height_alpha != null and combined != null, "Find all layer editing controls in the Sculpt panel"):
		return
	name.text = "Raised Banks"
	rename_button.pressed.emit()
	await _frames(2)
	_check(stack.get_selected().get_text(0) == "Raised Banks", "Renaming applies to the selected layer and updates its visible row")
	var row := stack.get_selected()
	stack.button_clicked.emit(row, 0, 1, MOUSE_BUTTON_LEFT)
	await _frames(2)
	_check(not name.editable and remove.disabled and not height_alpha.editable, "Locking a layer disables destructive and alpha changes in the panel")
	history.undo()
	await _frames(2)
	_check(name.editable and not remove.disabled and height_alpha.editable, "Undoing the row lock restores its editing controls")
	var original := terrain.get_heights()
	stack.button_clicked.emit(stack.get_selected(), 0, 0, MOUSE_BUTTON_LEFT)
	await _frames(2)
	_check(_sample() == 8.0, "The row visibility action recomposes the live terrain")
	history.undo()
	await _frames(2)
	_check(terrain.get_heights() == original, "Undoing the row visibility action restores the live ridge")
	var rows := terrain.get_height_edit_layers()
	move_down.pressed.emit()
	await _frames(2)
	_check(terrain.get_height_edit_layers()[1].id == ridge and stack.get_selected().get_metadata(0) == ridge, "Moving the active row down reorders the stack and keeps selection")
	move_up.pressed.emit()
	await _frames(2)
	_check(terrain.get_height_edit_layers() == rows, "Moving the layer back up restores the prior order")
	paint_alpha.value = 0.55
	_check(is_equal_approx(terrain.get_paint_edit_layer_alpha(ridge), 0.55) and _sample() == 8.0 + SCULPT_DOSE, "Paint Alpha edits only the layer's weight composition")
	history.undo()
	var layer_state := terrain.get_height_edit_layer_state()
	var undo_version := history.get_version()
	_check(combined.is_visible_in_tree() and combined.button_pressed, "Flatten shows the default enabled Combined Layers setting")
	combined.button_pressed = false
	_check(terrain.get_height_edit_layer_state() == layer_state and history.get_version() == undo_version, "Changing Combined Layers affects the tool without editing scene data or Undo")
	_select_tool("Raise")
	_check(not combined.is_visible_in_tree(), "Raise hides Combined Layers")
	_select_tool("Smooth")
	_check(combined.is_visible_in_tree() and not combined.button_pressed, "Smooth uses the same project setting as Flatten")
	combined.button_pressed = true
	_check(is_equal_approx(terrain.get_paint_edit_layer_alpha(ridge), 1.0), "Combined Layers leaves the independently undone paint opacity intact")
	var surface_row := stack.get_root().get_first_child().get_next()
	_check(surface_row != null and surface_row.get_metadata(0) == surface, "The layer stack displays the higher layers above the authored base")
	if surface_row != null:
		stack.set_selected(surface_row, 0)
		stack.item_selected.emit()
		await _frames(2)
		_check(terrain.get_active_height_edit_layer() == surface, "Selecting a row targets that stable layer ID")
		remove.pressed.emit()
		await _frames(2)
		_check(terrain.get_height_edit_layers().size() == 2, "Deleting the selected row removes that layer")
		history.undo()
		await _frames(2)
		_check(terrain.get_height_edit_layers() == rows and terrain.get_active_height_edit_layer() == surface, "Undo restores the deleted layer in its original position")
		_check(base == terrain.get_height_edit_layers()[0].id, "Layer actions preserve the original base layer")
	terrain.select_height_edit_layer(ridge)
	var tabs := _control("TerrainAuthoringTabs") as TabContainer
	var layer_panel := _control("TerrainEditLayers") as FoldableContainer
	if tabs != null and layer_panel != null:
		var sculpt_page := layer_panel.get_parent()
		_check(sculpt_page.get_parent().get_parent() is ScrollContainer, "The expanded layer stack scrolls with Sculpt tools in a short dock")
		tabs.current_tab = 1
		await _frames(3)
		_check(layer_panel.is_visible_in_tree() and layer_panel.get_parent() != sculpt_page and stack.get_selected().get_metadata(0) == ridge, "Paint shares the same layer selection and scrollable panel")
		tabs.current_tab = 0
		await _frames(3)


func _test_height_edit_layer_refinement(ground: CrimsonTerrain, ridge: int, base: int) -> void:
	ground.begin_height_stroke()
	ground.apply_height_brush(ground.to_global(Vector3(64.0, 0.0, 32.0)), 4.0, 0.5)
	var patch := ground.finish_height_stroke()
	var centre_before: float = ground.get_heights()[32 * WIDTH + 64]
	_check(patch.after.get("height_edit_layer") == ridge and centre_before == 8.5 + SCULPT_DOSE, "The native brush stores a patch in the enabled layer before a grid refinement")
	ground.sculpt_resolution = 128
	ground.prepare_height_edit()
	var refined_centre := 64 * 257 + 128
	if not _check(ground.get_height_segments_per_cell() == 128 and ground.get_heights()[refined_centre] == centre_before, "Grid refinement keeps the same height at an existing edited sample"):
		return
	ground.select_height_edit_layer(base)
	ground.apply_height_patch(patch.before)
	_check(ground.get_heights()[refined_centre] == 8.0 + SCULPT_DOSE, "Refined Undo applies the coarse patch to its original layer at the new sample density")
	ground.apply_height_patch(patch.after)
	_check(ground.get_heights()[refined_centre] == centre_before, "Redo reapplies the coarse contribution through the refined independent layer")
	ground.set_height_edit_layer_visible(ridge, false)
	_check(ground.get_heights()[refined_centre] == 8.0, "A resized authored layer remains independent of the base surface")
	ground.set_height_edit_layer_visible(ridge, true)
	await _test_height_edit_layer_resize_tools(ground, ridge)


func _test_height_edit_layer_resize_tools(ground: CrimsonTerrain, ridge: int) -> void:
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(ground)
	EditorInterface.edit_node(ground)
	await _frames(10)
	var mode := _control("TerrainResizeMode") as OptionButton
	var resolution := _control("TerrainResizeResolution") as OptionButton
	var apply := _control("TerrainResizeApply") as Button
	if not _check(mode != null and resolution != null and apply != null, "Find the native Resize tool controls with edit layers enabled"):
		return
	var history_manager := EditorInterface.get_editor_undo_redo()
	var resize_history := history_manager.get_history_undo_redo(history_manager.get_object_history_id(ground))
	var original := ground.get_height_edit_layer_state()
	var expected: float = ground.get_heights()[64 * 257 + 128]
	var candidate := resolution.get_item_index(64)
	if not _check(candidate >= 0, "The Resize tool offers the fixture's original 64-quad resolution"):
		return
	for mode_index in [0, 2]:
		_select_option(mode, mode_index)
		_select_option(resolution, candidate)
		var label := mode.get_item_text(mode_index)
		if not _check(not apply.disabled, "%s is available for the terrain's layered grid" % label):
			continue
		apply.pressed.emit()
		var count := ground.get_cell_count()
		var width := count.x * 64 + 1
		var centre := count.y * 32 * width + count.x * 32
		_check(ground.get_height_segments_per_cell() == 64 and count == (Vector2i(4, 2) if mode_index == 0 else Vector2i(2, 1)), "%s applies its own component counts and sample spacing" % label)
		_check(ground.get_heights()[centre] == expected, "%s preserves the ridge's composite height at the grid centre" % label)
		ground.set_height_edit_layer_visible(ridge, false)
		_check(ground.get_heights()[centre] == 8.0, "%s keeps the ridge contribution in its own layer" % label)
		ground.set_height_edit_layer_visible(ridge, true)
		resize_history.undo()
		_check(ground.get_height_segments_per_cell() == 128 and ground.get_height_edit_layer_state() == original, "Undo restores every layer's original grid and metadata after %s" % label)


func _test_packed_landscape_resample() -> void:
	var ground := CrimsonTerrain.new()
	ground.water_enabled = false
	ground.sculpt_resolution = 63
	root.add_child(ground)
	if not _check(ground.create_flat(Vector2i.ONE, 63, 63), "Create a stock 63-quad test grid for Landscape resampling"):
		ground.queue_free()
		return
	var source := ground.get_heights()
	source[0] = -HEIGHT_UNIT
	source[65] = HEIGHT_UNIT
	source[20 * 64 + 21] = HEIGHT_UNIT
	source[21 * 64 + 20] = HEIGHT_UNIT
	source[21 * 64 + 21] = 2.0 * HEIGHT_UNIT
	source[3 * 64 + 3] = 0.003
	source[14 * 64 + 14] = 330.0
	ground.set_heights(source)
	ground.enable_height_edit_layers()
	var target := PackedFloat32Array()
	target.resize(127 * 127)
	ground.call("_replace_landscape_sampling", 126, 126, target)
	var samples := ground.get_heights()
	if _check(samples.size() == 127 * 127 and ground.get_height_segments_per_cell() == 126, "Resample a layered stock 63-quad grid to 126 quads"):
		_check(samples[127 + 1] == -HEIGHT_UNIT, "The packed Landscape kernel truncates both lerps for a signed half-sample")
		_check(samples[41 * 127 + 41] == 0.0, "The packed Landscape kernel does not introduce a unit at an internal half-sample")
		_check(samples[6 * 127 + 6] == source[3 * 64 + 3] and samples[28 * 127 + 28] == 330.0, "Resampling preserves existing Crimson float and tall heights at authored vertices")
	ground.queue_free()
