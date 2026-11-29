extends "test_landscape_ramp_viewport.gd"

# Run with --headless --editor --fixed-fps 60 in a fresh Crimson Landscape Editor Test project.
const LAYER := &"layer_1"
const OUTER_EDGE := Vector3(64, 0, 32)


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	terrain.set_paint_layer_material(1, LegacySpecularMaterial3D.new())
	tabs.current_tab = 1
	await _frames(6)
	var palette := editor.find_child("TerrainPaintPalette", true, false) as ItemList
	var operation := editor.find_child("TerrainPaintTool", true, false) as OptionButton
	var direction := editor.find_child("TerrainPaintFlattenMode", true, false) as OptionButton
	if not _check(palette != null and operation != null and direction != null and history != null,
			"Find native weightmap Flatten and editor Undo"):
		quit(1)
		return
	var target_row := -1
	for item in palette.item_count:
		if StringName(palette.get_item_metadata(item)) == LAYER:
			target_row = item
			break
	if not _check(target_row >= 0, "Find the authored weight target"):
		quit(1)
		return
	palette.select(target_row)
	palette.item_selected.emit(target_row)
	_choose_option(operation, 2)
	_choose_option(direction, 0)
	(editor.find_child("TerrainPaintRadius", true, false) as SpinBox).value = 400
	(editor.find_child("TerrainPaintFalloff", true, false) as SpinBox).value = 0
	(editor.find_child("TerrainPaintStrength", true, false) as SpinBox).value = 1

	_test_fractional_reference()
	await _test_outer_reference()
	_test_zero_pressure_reference()
	_choose_option(operation, 0)
	await _test_paint_wheel()
	await _test_circle_paint_continuity()
	print("LANDSCAPE_PAINT_FLATTEN assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _test_fractional_reference() -> void:
	var image := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	for row in STRIDE:
		image.set_pixel(17, row, Color(1.0 / 255.0, 0, 0))
		image.set_pixel(18, row, Color(3.0 / 255.0, 0, 0))
	terrain.set_paint_target_image(LAYER, image)
	_check(_weight(17, 32) == 1 and _weight(18, 32) == 3, "Set exact 1 and 3 weightmap bytes on opposite sides of the pick")

	var reference := Vector3(17.5, 0, 32)
	var destination := Vector3(31, 0, 32)
	_place_camera(reference)
	var start := camera.unproject_position(reference)
	var picked: Variant = terrain.pick_surface(camera.project_ray_origin(start), camera.project_ray_normal(start))
	_check(picked is Vector3 and picked.x == reference.x, "Aim at the exact halfway point between the two samples")
	_drag(start, camera.unproject_position(destination))
	_check(_weight(31, 32) == 2, "Weightmap Flatten interpolates raw bytes before truncating its reference")


func _test_outer_reference() -> void:
	var image := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	image.fill(Color(19.0 / 255.0, 0, 0))
	image.set_pixel(64, 32, Color(230.0 / 255.0, 0, 0))
	terrain.set_paint_target_image(LAYER, image)
	var baseline := terrain.get_paint_target_image(LAYER).get_data()
	var action := history.get_current_action()
	_place_camera(OUTER_EDGE)
	var start := camera.unproject_position(OUTER_EDGE)
	var safe := camera.unproject_position(Vector3(55, 0, 32))
	var picked: Variant = terrain.pick_surface(camera.project_ray_origin(start), camera.project_ray_normal(start))
	_check(picked is Vector3 and picked.x == OUTER_EDGE.x, "Aim at the outermost positive edge")
	_drag(start, safe)
	_check(terrain.get_paint_target_image(LAYER).get_data() == baseline and history.get_current_action() == action,
			"An invalid first quad and flat later reference leave every paint byte and Undo unchanged")

	image.set_pixel(42, 32, Color.BLACK)
	terrain.set_paint_target_image(LAYER, image)
	baseline = terrain.get_paint_target_image(LAYER).get_data()
	_place_camera(OUTER_EDGE)
	start = camera.unproject_position(OUTER_EDGE)
	safe = camera.unproject_position(Vector3(55, 0, 32))
	_button(start, true)
	_move(start, safe, true)
	await _frames(2)
	_place_camera(OUTER_EDGE)
	var destination := camera.unproject_position(Vector3(42, 0, 32))
	_move(safe, destination, true)
	_button(destination, false)
	_check(_weight(42, 32) == 19 and _weight(64, 32) == 230,
			"The held brush captures its first valid reference and applies it to later dabs")
	if _check(history.get_current_action() == action + 1, "The recovered gesture creates one Undo action"):
		_check(history.undo() and terrain.get_paint_target_image(LAYER).get_data() == baseline, "Undo restores all paint bytes after recovery")


func _test_zero_pressure_reference() -> void:
	var image := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	image.fill_rect(Rect2i(21, 29, 7, 7), Color(80.0 / 255.0, 0, 0))
	terrain.set_paint_target_image(LAYER, image)
	var baseline := terrain.get_paint_target_image(LAYER).get_data()
	var reference := Vector3(24, 0, 32)
	_place_camera(reference)
	var start := camera.unproject_position(reference)
	var destination := camera.unproject_position(Vector3(40, 0, 32))
	var press := InputEventMouseButton.new()
	press.button_index = MOUSE_BUTTON_LEFT
	press.button_mask = MOUSE_BUTTON_MASK_LEFT
	press.pressed = true
	press.position = start
	press.global_position = viewport_input.get_global_rect().position + start
	press.pen_pressure = 0.0
	viewport_input.gui_input.emit(press)
	_check(terrain.get_paint_target_image(LAYER).get_data() == baseline, "Zero-pressure reference capture leaves every paint byte unchanged")

	var motion := InputEventMouseMotion.new()
	motion.button_mask = MOUSE_BUTTON_MASK_LEFT
	motion.position = destination
	motion.global_position = viewport_input.get_global_rect().position + destination
	motion.relative = destination - start
	motion.pen_pressure = 1.0
	motion.pressure = 1.0
	viewport_input.gui_input.emit(motion)
	var release := press.duplicate() as InputEventMouseButton
	release.pressed = false
	release.button_mask = 0
	release.position = destination
	release.global_position = motion.global_position
	viewport_input.gui_input.emit(release)
	_check(_weight(40, 32) == 80, "The brush uses the zero-pressure reference after the pen starts applying pressure")


func _test_paint_wheel() -> void:
	var brush_size := editor.find_child("TerrainPaintRadius", true, false) as SpinBox
	var stationary := editor.find_child("TerrainPaintApplyWithoutMoving", true, false) as CheckBox
	if not _check(brush_size != null and stationary != null, "Find the Paint brush controls for wheel adjustment"):
		return
	stationary.button_pressed = false
	var image := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	terrain.set_paint_target_image(LAYER, image)
	var center := Vector3(24, 0, 32)
	_place_camera(center)
	await _frames(8)
	var pixel := camera.unproject_position(center)
	var camera_before := camera.global_transform
	var camera_size := camera.size
	var paints_before := terrain.get_paint_weights()
	brush_size.value = 5
	_send_paint_wheel(pixel, MOUSE_BUTTON_WHEEL_DOWN, true, false)
	_check(is_equal_approx(brush_size.value, 4.0), "Shift and wheel can adjust a Paint brush below size 10")
	brush_size.value = 400
	_send_paint_wheel(pixel, MOUSE_BUTTON_WHEEL_UP, true, false)
	_check(brush_size.value > 400, "Shift and Wheel Up increases the idle Paint brush size")
	await _frames(8)
	_check(camera.global_transform.is_equal_approx(camera_before) and is_equal_approx(camera.size, camera_size),
			"Shift and wheel reserves the viewport gesture for the Paint brush")
	_check(terrain.get_paint_weights() == paints_before, "Resizing an idle Paint brush does not alter paint")

	_place_camera(center)
	pixel = camera.unproject_position(center)
	var old_size := brush_size.value
	var action := history.get_current_action()
	_button(pixel, true)
	_send_paint_wheel(pixel, MOUSE_BUTTON_WHEEL_DOWN, true, true)
	_check(brush_size.value < old_size, "Shift and Wheel Down resizes the Paint brush during a held stroke")
	_check(history.get_current_action() == action, "Resizing keeps the Paint stroke open until button release")
	var finish := camera.unproject_position(Vector3(35, 0, 32))
	_move(pixel, finish, true)
	_button(finish, false)
	if _check(history.get_current_action() == action + 1 and _weight(35, 32) > 0, "The resized gesture keeps painting and commits a single Undo action"):
		_check(history.undo() and terrain.get_paint_weights() == paints_before, "Undo restores the paint from before the resized gesture")

	await _frames(8)
	old_size = brush_size.value
	camera_before = camera.global_transform
	camera_size = camera.size
	_send_paint_wheel(pixel, MOUSE_BUTTON_WHEEL_UP, false, false)
	await _frames(10)
	_check(brush_size.value == old_size and (not camera.global_transform.is_equal_approx(camera_before) or not is_equal_approx(camera.size, camera_size)),
			"Unmodified wheel still zooms the viewport after release")


func _send_paint_wheel(pixel: Vector2, direction: MouseButton, shift: bool, held: bool) -> void:
	for pressed in [true, false]:
		var event := InputEventMouseButton.new()
		event.button_index = direction
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if held else 0
		event.pressed = pressed
		event.shift_pressed = shift
		event.factor = 1.0
		event.position = pixel
		event.global_position = viewport_input.get_global_rect().position + pixel
		viewport_input.gui_input.emit(event)


func _test_circle_paint_continuity() -> void:
	terrain.set_paint_target_image(LAYER, Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8))
	var before := terrain.get_paint_weights()
	var start := Vector3(20, 0, 32)
	var finish := Vector3(32, 0, 32)
	(editor.find_child("TerrainPaintRadius", true, false) as SpinBox).value = 400
	_place_camera(start.lerp(finish, 0.5))
	await _frames(6)
	var press := camera.unproject_position(start)
	var release := camera.unproject_position(finish)
	_button(press, true)
	await _frames(2)
	_move(press, release, true)
	await _frames(2)
	_button(release, false)
	_check(_weight(20, 32) > 0 and _weight(32, 32) > 0, "The first and last Paint contacts produce weight")
	_check(_weight(26, 32) > 0 and _weight(26, 37) == 0,
			"A fast Circle Paint stroke covers the gap between frames and stays within its brush")
	_check(history.undo() and terrain.get_paint_weights() == before,
			"Undo restores the exact pre-stroke paint after filling the cursor gap")


func _choose_option(option: OptionButton, id: int) -> void:
	var index := option.get_item_index(id)
	option.select(index)
	option.item_selected.emit(index)


func _place_camera(center: Vector3) -> void:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 72
	camera.global_position = center + Vector3.UP * 160
	camera.look_at(center, Vector3.FORWARD)


func _weight(x: int, z: int) -> int:
	return terrain.get_paint_target_image(LAYER).get_data()[z * STRIDE + x]
