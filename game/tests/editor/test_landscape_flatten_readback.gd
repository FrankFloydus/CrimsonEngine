extends "test_landscape_ramp_viewport.gd"

# Run in a fresh Crimson Landscape Editor Test project with --editor --fixed-fps 60.
# A draw-capable RenderingDevice exercises publication. Headless and Compatibility
# exercise the synchronous fallback with the same editor input and layer fixture.
const FIRST := Vector3(10.25, 0, 32.25)
const SECOND := Vector3(12.25, 0, 32.25)
const DESTINATION := Vector2i(15, 32)
const ATLAS_CELLS := Vector2i(12, 1)
const ATLAS_QUADS := 63
const ATLAS_STRIDE := ATLAS_CELLS.x * ATLAS_QUADS + 1
const ATLAS_FIRST := Vector3(502.25, 0, 32.25)
const ATLAS_SECOND := Vector3(504.25, 0, 32.25)
const ATLAS_DESTINATION := Vector2i(507, 32)

var combined: CheckBox
var match_slope: CheckBox
var repick: CheckBox
var asynchronous := false
var completed_draws := 0
var active_layer := 0
var upper_layer := 0
var use_atlas_fixture := false


func _run() -> void:
	if not await _setup_fixture() or not _configure_flatten():
		quit(1)
		return
	asynchronous = RenderingServer.get_rendering_device() != null and DisplayServer.window_can_draw()
	RenderingServer.frame_post_draw.connect(_count_draw)
	print("FLATTEN_READBACK renderer=%s display=%s asynchronous=%s" % [
		RenderingServer.get_current_rendering_method(), DisplayServer.get_name(), asynchronous])

	await _test_immediate_repick(true)
	await _test_immediate_repick(false)
	await _test_initial_pick_after_stroke(true)
	await _test_initial_pick_after_stroke(false)
	await _test_published_repick()
	await _test_slope_reference()
	await _test_undo_redo_reference()
	use_atlas_fixture = true
	if await _setup_fixture() and _configure_flatten():
		await _test_atlas_boundary(false)
		await _test_atlas_boundary(true)
		if asynchronous and RenderingServer.get_current_rendering_driver_name() == "vulkan":
			await _test_atlas_idle_publication()
			await _test_atlas_reset_in_flight()

	print("LANDSCAPE_FLATTEN_READBACK assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)

func _make_scene() -> String:
	if not use_atlas_fixture:
		return super._make_scene()
	var scene := Node3D.new()
	var ground := CrimsonTerrain.new()
	scene.name = "FlattenAtlasFixture"
	ground.name = "Terrain"
	ground.storage_path = "res://flatten-atlas-%s" % Time.get_ticks_usec()
	ground.sculpt_resolution = ATLAS_QUADS
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var prepared := ground.create_flat(ATLAS_CELLS, ATLAS_QUADS, ATLAS_QUADS) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := "res://flatten-atlas.tscn"
	return path if prepared and ResourceSaver.save(packed, path) == OK else ""


func _configure_flatten() -> bool:
	combined = editor.find_child("TerrainEditLayersCombined", true, false) as CheckBox
	match_slope = editor.find_child("TerrainFlattenMatchSlope", true, false) as CheckBox
	repick = editor.find_child("TerrainFlattenPickEachApply", true, false) as CheckBox
	var reference := editor.find_child("TerrainFlattenReference", true, false) as Control
	var mode := editor.find_child("TerrainFlattenMode", true, false) as OptionButton
	var tools := editor.find_child("TerrainSculptTools", true, false)
	var radius := editor.find_child("TerrainBrushRadius", true, false) as SpinBox
	var falloff := editor.find_child("TerrainSculptFalloff", true, false) as SpinBox
	var strength := editor.find_child("TerrainBrushStrength", true, false) as SpinBox
	var auto := editor.find_child("TerrainSculptApplyWithoutMoving", true, false) as CheckBox
	if not _check(combined != null and match_slope != null and repick != null and reference != null
			and mode != null and tools != null and radius != null and falloff != null and strength != null
			and auto != null and history != null, "Find native Flatten, its repick settings, and Undo"):
		return false
	var flatten_button: Button
	for item in tools.get_children():
		if item is Button and item.text == "Flatten":
			flatten_button = item
			break
	if not _check(flatten_button != null, "Select Flatten through the Sculpt palette"):
		return false
	flatten_button.pressed.emit()
	_select_option(mode, 0)
	if reference is OptionButton:
		_select_option(reference, 0)
	else:
		(reference as BaseButton).button_pressed = false
	repick.button_pressed = true
	radius.value = 400.0
	falloff.value = 0.0
	strength.value = 1.0
	auto.button_pressed = false
	return true


func _select_option(option: OptionButton, id: int) -> void:
	var index := option.get_item_index(id)
	option.select(index)
	option.item_selected.emit(index)


func _make_layered_source(with_slope: bool = false) -> PackedFloat32Array:
	terrain.set_height_edit_layer_state({})
	var source := terrain.get_heights()
	source.fill(0.0)
	for z in [32, 33]:
		for x in [12, 13]:
			source[z * STRIDE + x] = 8.0
		source[z * STRIDE + DESTINATION.x] = 20.0
	terrain.set_heights(source)
	terrain.enable_height_edit_layers()
	active_layer = terrain.get_active_height_edit_layer()
	upper_layer = terrain.add_height_edit_layer("Upper contributions")
	terrain.begin_height_stroke()
	for z in [32, 33]:
		for x in [10, 11]:
			terrain.apply_height_brush(Vector3(x, 0, z), 0.3, 4.0)
		for x in [12, 13]:
			var amount := 10.0
			if with_slope:
				amount += 2.0 * (z - 32) + (x - 12) * (1.0 if z == 32 else 4.0)
			terrain.apply_height_brush(Vector3(x, 0, z), 0.3, amount)
		terrain.apply_height_brush(Vector3(DESTINATION.x, 0, z), 0.3, 6.0)
	terrain.finish_height_stroke()
	terrain.select_height_edit_layer(active_layer)
	_check(active_layer > 0 and upper_layer > active_layer and _sample(10, 32) == 4.0
			and _sample(12, 32) == 18.0 and _sample(DESTINATION.x, DESTINATION.y) == 26.0,
			"Set different heights in the active input and final visible stack")
	return terrain.get_heights()


func _test_immediate_repick(use_combined: bool) -> void:
	var original := _make_layered_source()
	combined.button_pressed = use_combined
	match_slope.button_pressed = false
	await _frames(3)
	var action := history.get_current_action()
	_press_first()
	_check(_sample(12, 32) == (14.0 if use_combined else 10.0) and _sample(DESTINATION.x, DESTINATION.y) == 26.0,
			"The first dab changes the next reference location while leaving the destination untouched")
	_finish_at_second()
	if use_combined:
		var expected := 24.0 if asynchronous else 20.0
		_assert_destination(expected, "Combined same-frame repick uses the last published value when readback is active")
	else:
		_assert_destination(6.0, "Raw same-frame repick reads the updated active layer immediately")
	_assert_undo(action, original)


func _test_published_repick() -> void:
	var original := _make_layered_source()
	combined.button_pressed = true
	await _frames(3)
	var action := history.get_current_action()
	_press_first()
	await _wait_for_render_progress()
	_check(_sample(12, 32) == 14.0 and _sample(DESTINATION.x, DESTINATION.y) == 26.0,
			"Waiting with the pointer held and stationary apply disabled makes no further changes")
	_finish_at_second()
	_assert_destination(20.0, "Combined repick uses the new final height after the renderer has progressed")
	_assert_undo(action, original)


func _test_initial_pick_after_stroke(first_combined: bool) -> void:
	var original := _make_layered_source()
	combined.button_pressed = first_combined
	repick.button_pressed = false
	await _frames(3)
	var action := history.get_current_action()
	var point := _press_first()
	_button(point, false)
	var first_edit := terrain.get_heights()
	_check(_sample(12, 32) == (14.0 if first_combined else 10.0), "The first stroke changes the next reference")
	combined.button_pressed = true
	_aim_camera(SECOND)
	_click(SECOND)
	var expected := 24.0 if asynchronous else (20.0 if first_combined else 16.0)
	_assert_destination(expected, "An initial Combined pick after a %s stroke reads the published surface" %
			("Combined" if first_combined else "Raw"))
	if _check(history.get_current_action() == action + 2, "Two strokes create two Undo actions"):
		_check(history.undo() and terrain.get_heights() == first_edit, "Undo restores the first stroke")
		_check(history.undo() and terrain.get_heights() == original, "A second Undo restores the entire original field")
	repick.button_pressed = true


func _test_slope_reference() -> void:
	var original := _make_layered_source(true)
	combined.button_pressed = true
	match_slope.button_pressed = true
	await _frames(3)
	var action := history.get_current_action()
	_press_first()
	_finish_at_second()
	var expected := 31.2265625 if asynchronous else 27.2265625
	_assert_destination(expected, "Slope repick constructs its plane from four corners in the same reference revision")
	_assert_undo(action, original)
	match_slope.button_pressed = false


func _test_undo_redo_reference() -> void:
	var original := _make_layered_source()
	combined.button_pressed = true
	await _frames(3)
	var action := history.get_current_action()
	var point := _press_first()
	_button(point, false)
	var authored := terrain.get_heights()
	_assert_undo(action, original)
	_check(history.redo() and terrain.get_heights() == authored, "Redo restores all composed samples exactly")
	_aim_camera(SECOND)
	_click(SECOND)
	_assert_destination(20.0, "An older pending revision cannot replace the reference after Undo and Redo")

func _atlas_boundary_heights(left: float, right: float) -> PackedFloat32Array:
	var source := terrain.get_heights()
	source.fill(0.0)
	for z in [32, 33]:
		for x in [502, 503]:
			source[z * ATLAS_STRIDE + x] = left
		for x in [504, 505]:
			source[z * ATLAS_STRIDE + x] = right
		source[z * ATLAS_STRIDE + ATLAS_DESTINATION.x] = 26.0
	return source


func _test_atlas_boundary(wait_for_publication: bool) -> void:
	terrain.set_height_edit_layer_state({})
	var source := _atlas_boundary_heights(4.0, 18.0)
	terrain.set_heights(source)
	terrain.enable_height_edit_layers()
	combined.button_pressed = true
	repick.button_pressed = true
	await _frames(3)
	var action := history.get_current_action()
	# Eight 63-quad components fill a stock Landscape atlas. These two real
	# viewport dabs span the positive-side sample ownership boundary at 504.
	_aim_camera(ATLAS_FIRST)
	var start := camera.unproject_position(ATLAS_FIRST)
	_button(start, true)
	var authored := terrain.get_heights()
	var base := 32 * ATLAS_STRIDE
	var destination := ATLAS_DESTINATION.y * ATLAS_STRIDE + ATLAS_DESTINATION.x
	_check(authored[base + 501] == 4.0 and authored[base + 504] == 4.0 and authored[destination] == 26.0,
			"A single dab changes both atlas sides and preserves the distant witness")
	if wait_for_publication:
		await _wait_for_render_progress()
	_aim_camera(ATLAS_SECOND)
	var finish := camera.unproject_position(ATLAS_SECOND)
	_move(camera.unproject_position(ATLAS_FIRST), finish, true)
	_button(finish, false)
	var expected := 18.0 if asynchronous and not wait_for_publication else 4.0
	var actual := terrain.get_heights()[destination]
	_check(actual == expected, "Combined pick across the 504-sample atlas seam uses the %s height (%.7f)" % [
			"pending" if expected == 18.0 else "published", actual])
	_assert_undo(action, source)

func _test_atlas_idle_publication() -> void:
	terrain.set_height_edit_layer_state({})
	var source := terrain.get_heights()
	source.fill(0.0)
	var row := 32 * ATLAS_STRIDE
	for z in [32, 33]:
		for x in [498, 499]:
			source[z * ATLAS_STRIDE + x] = 4.0
		for x in [502, 503]:
			source[z * ATLAS_STRIDE + x] = 8.0
		for x in [504, 505]:
			source[z * ATLAS_STRIDE + x] = 18.0
		source[z * ATLAS_STRIDE + ATLAS_DESTINATION.x] = 26.0
	terrain.set_heights(source)
	terrain.enable_height_edit_layers()
	_aim_camera(ATLAS_FIRST)
	var previous_low_processor := OS.low_processor_usage_mode
	OS.low_processor_usage_mode = true
	await _frames(90)
	var quiet := Engine.get_frames_drawn()
	await _frames(20)
	_check(Engine.get_frames_drawn() == quiet and not RenderingServer.has_changed(),
			"The Vulkan editor is idle in low-processor mode before the readback test")
	var action := history.get_current_action()
	var first_pixel := camera.unproject_position(Vector3(498.25, 0, 32.25))
	var second_pixel := camera.unproject_position(ATLAS_FIRST)
	var final_pixel := camera.unproject_position(ATLAS_SECOND)
	var before_draw := Engine.get_frames_drawn()
	_button(first_pixel, true)
	await process_frame
	_check(Engine.get_frames_drawn() == before_draw + 1 and terrain.get_heights()[row + 502] == 4.0,
			"The first dab draws and queues a Vulkan transfer")
	before_draw = Engine.get_frames_drawn()
	_move(first_pixel, second_pixel, true)
	await process_frame
	_check(Engine.get_frames_drawn() == before_draw + 1 and terrain.get_heights()[row + 504] == 8.0,
			"A second dab changes the other atlas on the next draw")
	await _frames(45)
	_move(second_pixel, final_pixel, true)
	_button(final_pixel, false)
	OS.low_processor_usage_mode = previous_low_processor
	var witness := terrain.get_heights()[row + ATLAS_DESTINATION.x]
	_check(witness == 8.0, "Vulkan publishes the second dab while the editor is idle (%.7f)" % witness)
	_assert_undo(action, source)


func _test_atlas_reset_in_flight() -> void:
	terrain.set_height_edit_layer_state({})
	terrain.set_heights(_atlas_boundary_heights(4.0, 18.0))
	terrain.enable_height_edit_layers()
	_aim_camera(ATLAS_FIRST)
	_click(ATLAS_FIRST)
	RenderingServer.force_draw(false)
	RenderingServer.force_draw(false)

	var source := _atlas_boundary_heights(7.0, 21.0)
	terrain.set_heights(source)
	var action := history.get_current_action()
	var start := camera.unproject_position(ATLAS_FIRST)
	_button(start, true)
	var index := ATLAS_DESTINATION.y * ATLAS_STRIDE
	_check(terrain.get_heights()[index + 504] == 7.0, "A new brush stroke uses the replacement heightfield across both pages")
	await _wait_for_render_progress()

	_aim_camera(ATLAS_SECOND)
	var finish := camera.unproject_position(ATLAS_SECOND)
	_move(camera.unproject_position(ATLAS_FIRST), finish, true)
	_button(finish, false)
	_check(terrain.get_heights()[index + ATLAS_DESTINATION.x] == 7.0,
			"An abandoned GPU transfer cannot overwrite a later revision of the same page")
	_assert_undo(action, source)


func _press_first() -> Vector2:
	_aim_camera(FIRST)
	var pixel := camera.unproject_position(FIRST)
	_button(pixel, true)
	return pixel


func _finish_at_second() -> void:
	_aim_camera(SECOND)
	var to := camera.unproject_position(SECOND)
	_move(camera.unproject_position(FIRST), to, true)
	_button(to, false)


func _aim_camera(point: Vector3) -> void:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 72.0
	camera.global_position = point + Vector3.UP * 150.0
	camera.look_at(point, Vector3.FORWARD)


func _count_draw() -> void:
	completed_draws += 1


func _wait_for_render_progress() -> void:
	if not asynchronous:
		await _frames(2)
		return
	var first_count := completed_draws
	if RenderingServer.get_current_rendering_driver_name() == "vulkan":
		# A held, stationary brush must publish its submitted edit during ordinary editor ticks.
		await _frames(60)
		_check(completed_draws > first_count, "The Vulkan edit submits during normal editor processing")
		return
	for frame in range(90):
		if completed_draws - first_count >= 10:
			break
		RenderingServer.force_draw(false)
		await process_frame
	_check(completed_draws - first_count >= 10, "The active RenderingDevice completed ten real draws")


func _assert_destination(expected: float, label: String) -> void:
	var visible := _sample(DESTINATION.x, DESTINATION.y)
	var through_active := terrain.get_height_edit_layer_input(upper_layer)[DESTINATION.y * STRIDE + DESTINATION.x]
	_check(visible == expected and through_active == expected - 6.0,
			"%s (visible %.7f, through active %.7f)" % [label, visible, through_active])


func _assert_undo(action: int, original: PackedFloat32Array) -> void:
	if _check(history.get_current_action() == action + 1, "The full gesture creates one Undo action"):
		_check(history.undo() and terrain.get_heights() == original, "Undo restores the entire composed heightfield")
