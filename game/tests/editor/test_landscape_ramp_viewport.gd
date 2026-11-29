extends SceneTree

const PROJECT_NAME := "Crimson Landscape Editor Test"
const STRIDE := 65
const START := Vector3(14, 0, 26)
const FINISH := Vector3(38, 0, 26)

var checks := 0
var failures := 0
var terrain: CrimsonTerrain
var camera: Camera3D
var viewport_input: Control
var editor: Control
var edit: Button
var tabs: TabContainer
var history: UndoRedo


func _initialize() -> void:
	_run.call_deferred()


func _check(condition: bool, label: String) -> bool:
	checks += 1
	print("PASS " if condition else "FAIL ", label)
	if not condition:
		failures += 1
	return condition


func _frames(count: int) -> void:
	for frame in count:
		await process_frame


func _make_scene() -> String:
	var scene := Node3D.new()
	var ground := CrimsonTerrain.new()
	scene.name = "RampViewportFixture"
	ground.name = "Terrain"
	ground.storage_path = "res://ramp-viewport-%s" % Time.get_ticks_usec()
	ground.sculpt_resolution = 64
	ground.show_terrain_overview = true
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var prepared := ground.create_flat(Vector2i.ONE, 64, 64) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := "res://ramp-viewport.tscn"
	return path if prepared and ResourceSaver.save(packed, path) == OK else ""


func _button(pixel: Vector2, enabled: bool) -> void:
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if enabled else 0
	event.pressed = enabled
	event.position = pixel
	event.global_position = viewport_input.get_global_rect().position + pixel
	viewport_input.gui_input.emit(event)


func _move(from: Vector2, to: Vector2, held: bool, extra_buttons := 0, alt := false) -> void:
	var event := InputEventMouseMotion.new()
	event.button_mask = (MOUSE_BUTTON_MASK_LEFT if held else 0) | extra_buttons
	event.alt_pressed = alt
	event.position = to
	event.global_position = viewport_input.get_global_rect().position + to
	event.relative = to - from
	viewport_input.gui_input.emit(event)


func _key(keycode: int, echo := false) -> void:
	var event := InputEventKey.new()
	event.keycode = keycode
	event.pressed = true
	event.echo = echo
	viewport_input.gui_input.emit(event)


func _drag(start: Vector2, finish: Vector2) -> void:
	_button(start, true)
	_move(start, finish, true)
	_button(finish, false)


func _click(position: Vector3) -> void:
	var pixel := camera.unproject_position(position)
	_button(pixel, true)
	_button(pixel, false)


func _gizmo_axis(position: Vector3, direction: Vector3) -> Vector2:
	var pixel := camera.unproject_position(position)
	var right := camera.global_transform.basis.x.normalized()
	var pixels_per_metre := pixel.distance_to(camera.unproject_position(position + right))
	var length := 66.0 * EditorInterface.get_editor_scale() / pixels_per_metre
	return camera.unproject_position(position + direction * length) - pixel


func _translate(position: Vector3, offset: Vector3, handle: Vector2) -> void:
	var center := camera.unproject_position(position)
	var finish := camera.unproject_position(position + offset)
	_drag(center + handle, finish + handle)


func _sample(x: int, z: int) -> float:
	return terrain.get_heights()[z * STRIDE + x]


func _setup_fixture() -> bool:
	if not Engine.is_editor_hint() or ProjectSettings.get_setting("application/config/name") != PROJECT_NAME:
		printerr("Run the terrain viewport fixture in a temporary Crimson Landscape Editor Test project with --editor.")
		return false
	await _frames(24)
	var path := _make_scene()
	if not _check(not path.is_empty(), "Create a one-metre terrain fixture."):
		return false
	EditorInterface.open_scene_from_path(path)
	await _frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not _check(terrain != null, "Open that terrain in the native editor."):
		return false
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(35)
	editor = EditorInterface.get_base_control()
	edit = editor.find_child("EditTerrain", true, false) as Button
	tabs = editor.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	if not _check(edit != null and tabs != null, "Find the terrain editing controls."):
		return false
	edit.button_pressed = true
	tabs.current_tab = 0
	await _frames(10)
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	viewport_input = container.get_parent().get_child(container.get_index() + 1) as Control
	if not _check(camera != null and viewport_input != null, "Find the real editor viewport and camera."):
		return false
	var manager := EditorInterface.get_editor_undo_redo()
	history = manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	return true


func _position_camera() -> void:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 72
	camera.global_position = Vector3(49, 52, 94)
	camera.look_at(Vector3(28, 0, 29))


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var apply := editor.find_child("TerrainApplyRamp", true, false) as Button
	var reset := editor.find_child("TerrainCancelRamp", true, false) as Button
	var width := editor.find_child("TerrainRampWidth", true, false) as SpinBox
	var falloff := editor.find_child("TerrainRampFalloff", true, false) as SpinBox
	var palette := editor.find_child("TerrainSculptTools", true, false)
	var ramp: Button
	if palette != null:
		for tool in palette.get_children():
			if tool is Button and tool.text == "Ramp":
				ramp = tool
				break
	if not _check(ramp != null and apply != null and reset != null and width != null and falloff != null, "Find the active native Ramp controls."):
		quit(1)
		return
	ramp.pressed.emit()
	await _frames(10)
	_check(is_equal_approx(width.value, 2000.0) and is_equal_approx(falloff.value, 0.4), "Ramp displays the stock width and side falloff values.")
	width.get_line_edit().text = "1245.375"
	width.get_line_edit().text_submitted.emit("1245.375")
	falloff.get_line_edit().text = "0.4675"
	falloff.get_line_edit().text_submitted.emit("0.4675")
	await _frames(2)
	_check(is_equal_approx(width.value, 1245.375), "Ramp accepts fractional typed widths.")
	_check(is_equal_approx(falloff.value, 0.4675), "Ramp accepts the typed side falloff without snapping it to hundredths.")
	width.get_line_edit().text = "0"
	width.get_line_edit().text_submitted.emit("0")
	await _frames(2)
	_check(width.value == 1.0, "The typed Ramp width minimum is one landscape unit.")
	var width_slider := editor.find_child("TerrainRampWidthSlider", true, false) as HSlider
	if _check(width_slider != null, "Ramp width has a slider with the stock soft limits."):
		width_slider.value = 0.0
		_check(width.value == 1.0, "The slider starts at one landscape unit.")
		width_slider.value = 1.0
		_check(width.value == 8192.0, "The slider ends at 8192 landscape units.")
	width.value = 2000.0
	_position_camera()
	var start_pixel := camera.unproject_position(START)
	var finish_pixel := camera.unproject_position(FINISH)
	if not _check(viewport_input != null and Rect2(Vector2.ZERO, viewport_input.size).has_point(start_pixel)
			and Rect2(Vector2.ZERO, viewport_input.size).has_point(finish_pixel), "Endpoints fit inside the real editor viewport."):
		quit(1)
		return
	_key(KEY_BRACKETRIGHT)
	_check(is_equal_approx(width.value, 2100.0), "Right Bracket raises width by five percent.")
	_key(KEY_BRACKETLEFT, true)
	_check(is_equal_approx(width.value, 1995.0), "Repeated Left Bracket uses five percent and centimetre precision.")
	width.value = 1.0
	_key(KEY_BRACKETLEFT)
	_check(is_zero_approx(width.value), "Small widths change by at least one centimetre and clamp at zero.")
	_key(KEY_BRACKETRIGHT)
	_check(is_equal_approx(width.value, 1.0), "A zero-width ramp can grow by one centimetre.")
	width.value = 9100.0
	_key(KEY_BRACKETRIGHT)
	_check(is_equal_approx(width.value, 8192.0), "Keyboard width stops at the Unreal slider maximum.")
	width.value = 800.0
	falloff.value = 0.5

	var blank := terrain.get_heights()
	for extra_button in [0, MOUSE_BUTTON_MASK_MIDDLE, MOUSE_BUTTON_MASK_RIGHT]:
		_button(start_pixel, true)
		_move(start_pixel, finish_pixel, true, extra_button, extra_button == 0)
		_button(finish_pixel, false)
		_check(not apply.disabled and terrain.get_heights() == blank, "A placed Ramp drag keeps tracking Left Mouse while Alt or another mouse button is held (%d)." % extra_button)
		_key(KEY_ESCAPE)
	_click(START)
	_move(start_pixel, finish_pixel, false)
	_check(apply.disabled and not reset.disabled, "A single click places the start and passive hover does not add a second endpoint.")
	_key(KEY_ESCAPE)
	_check(apply.disabled and reset.disabled and edit.button_pressed, "Escape clears the endpoints while staying in Ramp.")
	_drag(start_pixel, finish_pixel)
	_check(not apply.disabled and terrain.get_heights() == blank, "A single drag places both endpoints before changing any heights.")
	if history != null:
		_check(not history.has_undo(), "Moving transient endpoints does not create terrain Undo entries.")

	_translate(FINISH, Vector3.UP * 8.0, _gizmo_axis(FINISH, Vector3.UP) * 0.72)
	_key(KEY_ENTER)
	_check(absf(_sample(26, 26) - 4.0) < 0.05, "The active endpoint's vertical handle raises its authored grade.")
	_check(absf(_sample(26, 29) - 2.0) < 0.05, "Changing side falloff changes the actual ramp shoulder.")
	_check(not apply.disabled and not reset.disabled, "Apply leaves both ramp endpoints editable.")
	if _check(history != null and history.has_undo(), "Applying the ramp creates one useful Undo entry."):
		history.undo()
		_check(terrain.get_heights() == blank and not apply.disabled, "Undo restores the surface and leaves the endpoints available.")

	var raised := FINISH + Vector3.UP * 8.0
	_translate(raised, Vector3.RIGHT * 7.0, _gizmo_axis(raised, Vector3.RIGHT) * 0.72)
	apply.pressed.emit()
	_check(_sample(43, 26) > 7.0, "The horizontal handle moves the end and preserves its elevation.")
	if history != null and history.has_undo():
		history.undo()

	var extended := raised + Vector3.RIGHT * 7.0
	var plane := (_gizmo_axis(extended, Vector3.RIGHT) + _gizmo_axis(extended, Vector3.BACK)) * 0.37
	_translate(extended, Vector3(3, 0, 8), plane)
	_key(KEY_ENTER)
	_check(_sample(46, 33) > 7.0 and _sample(46, 26) == 0.0, "The planar handle translates both selected axes without lowering the end.")
	if history != null and history.has_undo():
		history.undo()

	var surface := blank.duplicate()
	surface.fill(2.0)
	terrain.set_heights(surface)
	_key(KEY_END)
	_key(KEY_ENTER)
	_check(absf(_sample(31, 30) - 1.0) < 0.05, "End snaps the selected endpoint to the terrain at its translated position.")
	reset.pressed.emit()
	_check(apply.disabled and reset.disabled, "Reset Ramp clears the setup after an application.")
	terrain.set_heights(blank)
	_click(START)
	_click(Vector3(36, 0, 40))
	_check(not apply.disabled, "Two independent clicks also place the endpoints.")
	var layer := terrain.add_height_edit_layer("Ramp editability", 0)
	var last_action := history.get_current_action()
	_check(layer > 0 and terrain.set_height_edit_layer_locked(layer, true), "Lock the active Ramp edit layer.")
	_check(apply.disabled and not reset.disabled, "Apply Ramp is disabled while the active layer is locked and Reset still works.")
	_key(KEY_ENTER)
	_check(history.get_current_action() == last_action, "Enter does not create a Ramp action on the locked layer.")
	terrain.set_height_edit_layer_locked(layer, false)
	_check(not apply.disabled, "Unlocking the active layer enables Ramp without replacing its endpoints.")
	_check(terrain.set_height_edit_layer_visible(layer, false) and apply.disabled, "A hidden active layer disables Apply Ramp.")
	terrain.set_height_edit_layer_visible(layer, true)
	_check(not apply.disabled, "Showing the layer enables the existing Ramp.")

	print("RAMP VIEWPORT assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)
