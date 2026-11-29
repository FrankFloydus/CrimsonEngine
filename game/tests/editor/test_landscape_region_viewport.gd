extends "test_landscape_ramp_viewport.gd"


func _choose_item(picker: OptionButton, label: String) -> bool:
	for index in picker.item_count:
		if picker.get_item_text(index) == label:
			picker.select(index)
			picker.item_selected.emit(index)
			return true
	return false


func _region_shortcut(keycode: Key) -> void:
	var event := InputEventKey.new()
	event.keycode = keycode
	event.pressed = true
	event.ctrl_pressed = not OS.has_feature("macos")
	event.meta_pressed = OS.has_feature("macos")
	viewport_input.gui_input.emit(event)


func _draw_region_bounds(draw: Button, from: Vector3, to: Vector3) -> void:
	draw.button_pressed = true
	_drag(camera.unproject_position(from), camera.unproject_position(to))


func _move_region_gizmo(from: Vector3, to: Vector3) -> void:
	_key(KEY_W)
	var at := from
	for axis in [Vector3.RIGHT, Vector3.BACK, Vector3.UP]:
		var offset: Vector3 = axis * (to - at).dot(axis)
		if not offset.is_zero_approx():
			_translate(at, offset, _gizmo_axis(at, axis) * 0.72)
			at += offset


func _pen_button(pixel: Vector2, pressed: bool, pressure: float) -> void:
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
	event.pressed = pressed
	event.position = pixel
	event.global_position = viewport_input.get_global_rect().position + pixel
	event.pen_pressure = pressure if pressed else 0.0
	viewport_input.gui_input.emit(event)


func _drag_paste_brush(from: Vector3, to: Vector3, pressure: float) -> void:
	var start := camera.unproject_position(from)
	var finish := camera.unproject_position(to)
	_pen_button(start, true, pressure)
	var event := InputEventMouseMotion.new()
	event.button_mask = MOUSE_BUTTON_MASK_LEFT
	event.position = finish
	event.global_position = viewport_input.get_global_rect().position + finish
	event.relative = finish - start
	event.pressure = pressure
	event.pen_pressure = pressure
	event.tilt = Vector2(0.2, 0.15)
	viewport_input.gui_input.emit(event)
	_pen_button(finish, false, 0.0)


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var tools := editor.find_child("TerrainMoreSculptTools", true, false) as OptionButton
	var mirror_direction := editor.find_child("TerrainMirrorDirection", true, false) as OptionButton
	var seam := editor.find_child("TerrainMirrorSeamWidth", true, false) as SpinBox
	var apply := editor.find_child("TerrainApplyRegion", true, false) as Button
	var center := editor.find_child("TerrainCancelRegion", true, false) as Button
	var copy := editor.find_child("TerrainCopyRegion", true, false) as Button
	var draw := editor.find_child("TerrainRegionDrawBounds", true, false) as Button
	if not _check(tools != null and mirror_direction != null and seam != null and apply != null and center != null and copy != null and draw != null,
			"Find the native Mirror and unified Copy / Paste controls."):
		quit(1)
		return
	if not _check(_choose_item(tools, "Mirror") or _choose_item(tools, "Mirror Region"), "Activate Mirror in the terrain dock."):
		quit(1)
		return
	await _frames(10)
	_position_camera()
	_test_gizmo_default_weights(tools, copy, draw)
	_choose_item(tools, "Mirror")

	var source := terrain.get_heights()
	source[21 * STRIDE + 5] = 7.0
	source[21 * STRIDE] = 1.25
	source[29 * STRIDE + 30] = 8.0
	terrain.set_heights(source)
	terrain.set_height_region_mask(Rect2(1, 18, 8, 6), false)
	terrain.set_height_region_mask_enabled(true)
	_check(not apply.disabled and not center.disabled, "Mirror initializes a whole-landscape plane without drawing a selection rectangle.")
	apply.pressed.emit()
	_check(_sample(59, 21) == 7.0, "The centered plane mirrors terrain beyond the painted selection.")
	if _check(history != null and history.has_undo(), "Mirroring terrain creates an Undo action."):
		history.undo()
		_check(terrain.get_heights() == source, "Undo restores the entire source landscape.")

	var pivot := Vector3(32, 10, 32)
	_translate(pivot, Vector3.LEFT * 6.66, _gizmo_axis(pivot, Vector3.RIGHT) * 0.72)
	_key(KEY_ENTER)
	_check(_sample(45, 21) == 7.0 and _sample(59, 21) != 7.0, "Dragging the Mirror widget changes the plane and rounds it to the nearest sample.")
	_check(_sample(63, 21) == 1.25, "An off-centre reflection extends the nearest valid source edge.")
	if history != null and history.has_undo():
		history.undo()

	center.pressed.emit()
	seam.value = 2
	_key(KEY_ENTER)
	_check(_sample(59, 21) == 7.0, "Center Mirror restores the landscape midpoint after the drag.")
	_check(absf(_sample(34, 29) - 7.4609375) < 0.01, "The cosine seam uses both sides of the selected plane.")
	if history != null and history.has_undo():
		history.undo()

	seam.value = 0
	_check(_choose_item(mirror_direction, "Negative Z to Positive Z (Rotate)"), "Select the rotated Z direction.")
	apply.pressed.emit()
	_check(_sample(59, 43) == 7.0, "Rotated Mirror flips the orthogonal coordinate across the whole terrain.")
	_test_copy_paste(tools, copy, apply, draw)
	_test_gizmo_files()
	_test_gizmo_grid(tools, copy, draw)
	await _test_region_shortcuts(tools, copy, apply)
	_test_mirror_edit_layer(tools, mirror_direction, apply, center, seam, source)
	print("REGION VIEWPORT assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _test_mirror_edit_layer(tools: OptionButton, direction: OptionButton, apply: Button, center: Button, seam: SpinBox, source: PackedFloat32Array) -> void:
	if not _check(_choose_item(tools, "Mirror") and _choose_item(direction, "Negative X to Positive X"), "Activate Mirror for a terrain with edit layers."):
		return
	center.pressed.emit()
	source[21 * STRIDE + 59] = 1.0
	terrain.set_heights(source)
	var layer := terrain.add_height_edit_layer("Mirror source", 0)
	var saved := terrain.get_height_edit_layer_state()
	var layer_records: Array = saved["layers"]
	var delta := PackedFloat32Array()
	delta.resize(source.size())
	delta[21 * STRIDE + 5] = 2.0
	layer_records.back()["imported"] = delta
	if not _check(layer > 0 and terrain.set_height_edit_layer_state(saved) and _sample(5, 21) == 9.0 and _sample(59, 21) == 1.0,
			"Seed asymmetric base heights and separate raw active-layer heights."):
		return
	apply.pressed.emit()
	_check(_sample(59, 21) == 3.0 and _sample(5, 21) == 9.0, "Mirror copies the selected edit layer's raw height contribution.")
	_check(terrain.get_height_edit_layer_input(layer) == source, "Mirror leaves the base layer unchanged.")
	if _check(history != null and history.undo(), "Undo the selected layer Mirror."):
		_check(_sample(59, 21) == 1.0, "Mirror Undo restores the active contribution.")
		_check(history.redo() and _sample(59, 21) == 3.0, "Mirror Redo restores the mirrored raw contribution.")
	seam.value = 1
	var paint_bytes := PackedByteArray()
	paint_bytes.resize(STRIDE * STRIDE)
	paint_bytes[26 * STRIDE + 31] = 1
	paint_bytes[27 * STRIDE + 31] = 255
	_check(terrain.set_paint_target_image(&"layer_1", Image.create_from_data(STRIDE, STRIDE, false, Image.FORMAT_R8, paint_bytes)),
			"Seed one-byte and full-byte active-layer paint values next to the Mirror seam.")
	apply.pressed.emit()
	var mirrored := terrain.get_active_paint_target_image(&"layer_1").get_data()
	_check(mirrored[26 * STRIDE + 33] == 0 and mirrored[27 * STRIDE + 33] == 217,
			"Mirror truncates fractional packed paint at the seam.")


func _test_copy_paste(tools: OptionButton, copy: Button, apply: Button, draw: Button) -> void:
	var scale_x := editor.find_child("TerrainRegionScaleX", true, false) as SpinBox
	var scale_y := editor.find_child("TerrainRegionScaleY", true, false) as SpinBox
	var scale_z := editor.find_child("TerrainRegionScaleZ", true, false) as SpinBox
	var rotation := editor.find_child("TerrainPasteRotation", true, false) as SpinBox
	var operation := editor.find_child("TerrainRegionGizmoOperation", true, false) as OptionButton
	var smooth := editor.find_child("TerrainRegionSmoothGizmo", true, false) as CheckBox
	var paste_mode := editor.find_child("TerrainPasteMode", true, false) as OptionButton
	var fit := editor.find_child("TerrainRegionFitSelection", true, false) as Button
	if not _check(scale_x != null and scale_y != null and scale_z != null and rotation != null and operation != null
			and smooth != null and paste_mode != null and fit != null, "Find the transfer gizmo controls."):
		return
	terrain.clear_height_region_mask()
	var source := terrain.get_heights()
	source.fill(0.0)
	source[11 * STRIDE + 14] = 8.0
	terrain.set_heights(source)
	var painted := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	painted.set_pixel(14, 11, Color.RED)
	_check(terrain.set_paint_target_image(&"layer_1", painted), "Author an independent paint weight at the copied peak.")
	var original_weights := terrain.get_paint_weights()
	if not _check(_choose_item(tools, "Copy / Paste"), "Activate the shared Copy / Paste tool in the terrain dock."):
		return
	_check(copy.is_visible_in_tree() and not copy.disabled and apply.is_visible_in_tree() and apply.disabled,
			"The default bounds and both actions appear immediately, with Paste waiting for clipboard data.")
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	_check(not draw.button_pressed and not copy.disabled and terrain.get_heights() == source,
			"Drawing the source bounds returns to the brush and leaves the terrain alone.")
	var before_copy := history.get_current_action()
	copy.pressed.emit()
	_check(tools.text == "Copy / Paste" and not apply.disabled, "Copy enables Paste without switching the active tool.")
	_check(history.get_current_action() == before_copy, "The panel Copy command does not add a terrain Undo action.")

	var destination := Vector3(38, 0, 39)
	_move_region_gizmo(Vector3(12, -3, 12), destination)
	_check(terrain.get_heights() == source, "Moving the gizmo with the transform handles leaves terrain untouched.")
	_translate(destination, Vector3.UP * 3.0, _gizmo_axis(destination, Vector3.UP) * 0.72)
	destination += Vector3.UP * 3.0
	_key(KEY_R)
	_check(operation.get_selected_id() == 2, "R selects the Scale operation for the copied gizmo.")
	scale_x.value = -1.0
	scale_y.value = 2.0
	scale_z.value = -1.0
	_translate(destination, Vector3.LEFT * 9.0, _gizmo_axis(destination, Vector3.RIGHT) * 0.72)
	_check(is_equal_approx(scale_x.value, -3.0), "Dragging the scale handle adjusts the signed horizontal axis.")
	_key(KEY_E)
	_check(operation.get_selected_id() == 1, "E selects the Rotate operation.")
	var center_pixel := camera.unproject_position(destination)
	var camera_right := camera.global_transform.basis.x.normalized()
	var pixels_per_metre := center_pixel.distance_to(camera.unproject_position(destination + camera_right))
	var radius := 61.0 * EditorInterface.get_editor_scale() / pixels_per_metre
	_drag(camera.unproject_position(destination + Vector3.RIGHT * radius), camera.unproject_position(destination + Vector3.BACK * radius))
	_check(is_equal_approx(rotation.value, 90.0), "Dragging the rotation ring turns the stamp in the XZ plane.")
	_key(KEY_W)
	smooth.button_pressed = false
	var brush_size := editor.find_child("TerrainBrushRadius", true, false)
	var brush_strength := editor.find_child("TerrainBrushStrength", true, false)
	var while_held := editor.find_child("TerrainSculptApplyWithoutMoving", true, false) as CheckBox
	if _check(brush_size != null and brush_strength != null and while_held != null and brush_size.is_visible_in_tree(),
			"Region Paste exposes the standard viewport brush settings."):
		brush_size.set("value", 180.0)
		brush_strength.set("value", 0.5)
		while_held.button_pressed = false
		var undo_before := history.get_current_action() if history != null else -1
		_drag_paste_brush(Vector3(3, 0, 52), Vector3(37, 0, 34), 0.5)
		_check(absf(_sample(37, 34) - 6.25) < 0.04, "Brush paste blends the transformed height by tool strength and pen pressure.")
		_check(absf(terrain.get_paint_target_image(&"layer_1").get_pixel(37, 34).r - 0.25) < 0.012,
				"All Targets uses the same brush weight and pressure for independent painting.")
		_check(_sample(38, 39) == 0.0 and _sample(3, 52) == 0.0, "Brush paste changes only the intersection between the brush and the fixed gizmo.")
		if _check(history != null and history.get_current_action() == undo_before + 1, "One completed brush stroke creates exactly one Undo action."):
			history.undo()
			_check(terrain.get_heights() == source and terrain.get_paint_weights() == original_weights, "One undo restores terrain and paint together.")
	_key(KEY_ENTER)
	_check(_sample(37, 34) == 25.0, "Pasting applies rotated signed scale, vertical scale and a relative height offset.")
	_check(terrain.get_paint_target_image(&"layer_1").get_pixel(37, 34).r == 1.0, "All Targets transforms independent weights with the same copied peak.")
	_check(_sample(38, 39) == 9.0, "A translated gizmo retains the fitted box's three-unit lower margin.")
	_check(_sample(14, 11) == 8.0, "The completed paste preserves the original source terrain.")
	if history != null and history.has_undo():
		history.undo()
		_check(terrain.get_heights() == source, "Undo removes the transformed paste without consuming its copied data.")
		_check(terrain.get_paint_weights() == original_weights, "Undo restores the original independent paint weights.")
	var shapes := editor.find_child("TerrainSculptBrushShape", true, false) as OptionButton
	if _check(shapes != null and shapes.is_item_disabled(3) and _choose_item(shapes, "Gizmo"), "Paste offers Gizmo and omits the Component brush."):
		_click(Vector3(3, 0, 52))
		_check(_sample(37, 34) == 25.0 and _sample(38, 39) == 9.0, "The Gizmo brush stamps the full transformed region from a viewport click.")
		if history != null and history.has_undo():
			history.undo()
			_check(terrain.get_heights() == source, "Undo also restores a full viewport Gizmo stamp.")
		_choose_item(shapes, "Circle")
	_check(_choose_item(paste_mode, "Lower Only"), "Select the Lower Only paste mode.")
	_key(KEY_ENTER)
	_check(terrain.get_heights() == source, "Lower-only mode skips the raised stamp.")
	_check(terrain.get_paint_weights() == original_weights, "The rejected raise also leaves painting targets unchanged.")
	_choose_item(tools, "Lower")
	_choose_item(tools, "Copy / Paste")
	_check(is_equal_approx(scale_x.value, -3.0) and is_equal_approx(scale_y.value, 2.0) and is_equal_approx(rotation.value, 90.0),
			"Returning from another sculpt tool keeps the live gizmo transform.")

	terrain.set_height_region_mask(Rect2(8, 8, 8, 8), false)
	terrain.set_height_region_mask_enabled(true)
	_choose_item(tools, "Copy / Paste")
	_check(not fit.disabled, "A painted terrain selection enables Fit to Selection.")
	var before_fit := history.get_current_action()
	fit.pressed.emit()
	_check(not copy.disabled and not apply.disabled, "Fit to Selection updates the box and retains copied samples.")
	_check(history.get_current_action() == before_fit + 1 and rotation.value == 0.0, "Fit to Selection creates one gizmo action and resets its yaw.")
	history.undo()
	_check(rotation.value == 90.0 and terrain.get_heights() == source, "Undo restores the previous gizmo transform without changing heights.")
	history.redo()
	_check(rotation.value == 0.0 and not apply.disabled, "Redo restores the fitted bounds and retains the copied samples.")
	terrain.clear_height_region_mask()
	rotation.value = 90.0
	var source_center := Vector3(12, -3, 12)
	_key(KEY_W)
	_translate(source_center, Vector3.UP * 5.0, _gizmo_axis(source_center, Vector3.UP) * 0.72)
	copy.pressed.emit()
	rotation.value = 0.0
	_choose_item(paste_mode, "Raise and Lower")
	_move_region_gizmo(Vector3(12, 2, 12), Vector3(47, 0, 45))
	_key(KEY_ENTER)
	_check(_sample(46, 43) == 6.0, "A rotated source is sampled in gizmo coordinates and clipped relative to its raised floor.")
	if history != null and history.has_undo():
		history.undo()
	var fit_heights := editor.find_child("TerrainRegionFitHeights", true, false) as Button
	if _check(fit_heights != null and not fit_heights.disabled, "The captured gizmo can fit its height range."):
		var before_height_fit := history.get_current_action()
		fit_heights.pressed.emit()
		_check(history.get_current_action() == before_height_fit + 1 and terrain.get_heights() == source,
				"Fit Heights creates a gizmo-only action.")
		history.undo()
		_key(KEY_ENTER)
		_check(_sample(46, 43) == 6.0, "Undo removes the fitted height range before pasting.")
		history.undo()
		fit_heights.pressed.emit()
		_key(KEY_ENTER)
		_check(_sample(46, 43) == 14.0, "Fit Heights expands the sampled height range to the authored box height.")


func _send_file(button: Button, dialog: Window, path: String) -> void:
	button.pressed.emit()
	dialog.emit_signal("file_selected", path)
	dialog.hide()


func _test_gizmo_default_weights(tools: OptionButton, copy: Button, draw: Button) -> void:
	var target := editor.find_child("TerrainRegionFileTarget", true, false) as OptionButton
	var export_button := editor.find_child("TerrainRegionFileExport", true, false) as Button
	var dialog := editor.find_child("TerrainRegionGizmoFileDialog", true, false) as Window
	var all_targets := editor.find_child("TerrainApplyRegionToAllTargets", true, false) as CheckBox
	var clear_data := editor.find_child("TerrainRegionClearData", true, false) as Button
	if not _check(target != null and export_button != null and dialog != null and all_targets != null and clear_data != null
			and _choose_item(tools, "Copy / Paste"), "Find RAW exports for pristine terrain paint."):
		return
	var restore_all := all_targets.button_pressed
	var original_paint := terrain.get_paint_weights()
	var stem := "user://gizmo_default_weights_%d" % OS.get_process_id()
	var base_out := stem + "_base.r8"
	var zero_out := stem + "_zero.r8"
	var masked_out := stem + "_masked.r8"
	var dense_out := stem + "_dense.r8"
	all_targets.button_pressed = true
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	copy.pressed.emit()
	_check(_choose_item(target, "Base") and not export_button.disabled, "The pristine base is a captured target.")
	_send_file(export_button, dialog, base_out)
	var base_bytes := FileAccess.get_file_as_bytes(base_out) if FileAccess.file_exists(base_out) else PackedByteArray()
	_check(base_bytes.size() == 81 and base_bytes.count(255) == 81, "Implicit base exports as full 8-bit weight.")
	_check(_choose_item(target, "Layer 1") and not export_button.disabled, "An unpainted registered layer is a captured target.")
	_send_file(export_button, dialog, zero_out)
	var zero_bytes := FileAccess.get_file_as_bytes(zero_out) if FileAccess.file_exists(zero_out) else PackedByteArray()
	_check(zero_bytes.size() == 81 and zero_bytes.count(0) == 81, "An implicit unpainted layer exports all zero bytes.")

	var mask := PackedFloat32Array()
	mask.resize(32 * 32)
	mask[8 * 32 + 8] = 1.0
	mask[8 * 32 + 9] = 0.5
	mask[10 * 32 + 10] = 1.0
	terrain.set_height_region_mask_state({
		"enabled": true, "inverted": false, "step": 1.0, "selection": {Vector2i.ZERO: mask},
	})
	copy.pressed.emit()
	_choose_item(target, "Base")
	_send_file(export_button, dialog, masked_out)
	var expected_mask := PackedByteArray([255, 255, 0, 0, 0, 0, 0, 0, 255])
	_check(FileAccess.file_exists(masked_out) and FileAccess.get_file_as_bytes(masked_out) == expected_mask,
			"Implicit base exports selected samples and zeroes holes inside the cropped RAW grid.")
	terrain.clear_height_region_mask()
	terrain.set_height_region_mask_enabled(false)
	all_targets.button_pressed = false
	copy.pressed.emit()
	_check(_choose_item(target, "Layer 1") and export_button.disabled, "A target absent from height-only Copy cannot export.")

	var dense := PackedByteArray()
	dense.resize(STRIDE * STRIDE)
	dense[9 * STRIDE + 9] = 123
	_check(terrain.set_paint_target_image(&"layer_1", Image.create_from_data(STRIDE, STRIDE, false, Image.FORMAT_R8, dense)),
			"Author one material sample for the dense clipboard control.")
	all_targets.button_pressed = true
	copy.pressed.emit()
	_send_file(export_button, dialog, dense_out)
	var expected_dense := PackedByteArray()
	expected_dense.resize(81)
	expected_dense[10] = 123
	_check(FileAccess.file_exists(dense_out) and FileAccess.get_file_as_bytes(dense_out) == expected_dense,
			"Dense captured RAW weights still export the exact authored byte.")
	terrain.set_paint_weights(original_paint)
	all_targets.button_pressed = restore_all
	clear_data.pressed.emit()
	for path in [base_out, zero_out, masked_out, dense_out]:
		for file in [path, path.get_basename() + ".json"]:
			if FileAccess.file_exists(file):
				DirAccess.remove_absolute(file)


func _test_gizmo_files() -> void:
	var target := editor.find_child("TerrainRegionFileTarget", true, false) as OptionButton
	var width := editor.find_child("TerrainRegionFileWidth", true, false) as SpinBox
	var depth := editor.find_child("TerrainRegionFileDepth", true, false) as SpinBox
	var import_button := editor.find_child("TerrainRegionFileImport", true, false) as Button
	var export_button := editor.find_child("TerrainRegionFileExport", true, false) as Button
	var status := editor.find_child("TerrainRegionFileStatus", true, false) as Label
	var dialog := editor.find_child("TerrainRegionGizmoFileDialog", true, false) as Window
	if not _check(target != null and width != null and depth != null and import_button != null and export_button != null
			and status != null and dialog != null, "Find the independent gizmo file controls and file dialog."):
		return
	var stem := "user://crimson_gizmo_%d_%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var bad_path := stem + "_bad.raw"
	var height_path := stem + "_height.raw"
	var paint_path := stem + "_layer.r8"
	var height_out := stem + "_height_out.r16"
	var paint_out := stem + "_layer_out.r8"
	var heights := PackedByteArray()
	heights.resize(24)
	for i in 12:
		heights.encode_u16(i * 2, 65535)
	heights.encode_u16(0, 4660)
	var paint := PackedByteArray()
	paint.resize(12)
	paint.fill(200)
	if not _check(FileAccess.open(bad_path, FileAccess.WRITE).store_buffer(PackedByteArray([0, 0]))
			and FileAccess.open(height_path, FileAccess.WRITE).store_buffer(heights)
			and FileAccess.open(paint_path, FileAccess.WRITE).store_buffer(paint), "Create independent rectangular RAW height and weight files without metadata."):
		return
	width.value = 4
	depth.value = 3
	var original := terrain.get_heights()
	var original_paint := terrain.get_paint_weights()
	_check(_choose_item(target, "Heightmap"), "Choose the heightmap target in the gizmo file controls.")
	_send_file(import_button, dialog, bad_path)
	_check("does not match" in status.text, "A malformed rectangular RAW is rejected before changing the gizmo.")
	_send_file(import_button, dialog, height_path)
	_check("Imported" in status.text and width.value == 4 and depth.value == 3, "Load stock-style rectangular RAW from explicit dimensions.")
	_check(_choose_item(target, "Layer 2"), "Choose one specific independent weight target.")
	_send_file(import_button, dialog, paint_path)
	_check("Imported" in status.text and terrain.get_heights() == original and terrain.get_paint_weights() == original_paint,
			"Import attaches a weight raster to the gizmo without changing terrain.")
	_send_file(export_button, dialog, paint_out)
	_check(FileAccess.get_file_as_bytes(paint_out) == paint, "Export preserves the exact imported 8-bit weightmap samples.")
	_choose_item(target, "Heightmap")
	_send_file(export_button, dialog, height_out)
	_check(FileAccess.get_file_as_bytes(height_out) == heights, "Export round-trips the normalized little-endian height samples exactly.")
	_move_region_gizmo(Vector3(47, 0, 45), Vector3(47, 0, 15))
	_key(KEY_ENTER)
	_check(_sample(47, 15) == 14.0, "Full-scale imported RAW samples use the active gizmo box height.")
	_check(absf(terrain.get_paint_target_image(&"layer_2").get_pixel(47, 15).r - 200.0 / 255.0) < 0.001,
			"The imported R8 changes its assigned paint target at the pasted position.")
	_check(terrain.get_paint_target_image(&"layer_1").get_pixel(14, 11).r == 1.0,
			"Import keeps other independent paint targets intact.")
	for path in [bad_path, height_path, paint_path, height_out, paint_out, height_out.get_basename() + ".json", paint_out.get_basename() + ".json"]:
		if FileAccess.file_exists(path):
			DirAccess.remove_absolute(path)


func _test_gizmo_grid(tools: OptionButton, copy: Button, draw: Button) -> void:
	var snap := editor.find_child("TerrainRegionGizmoSnap", true, false) as OptionButton
	var rotation := editor.find_child("TerrainPasteRotation", true, false) as SpinBox
	var fit := editor.find_child("TerrainRegionFitSelection", true, false) as Button
	if not _check(snap != null and rotation != null and fit != null and snap.get_item_text(snap.selected) == "None", "Find the stock grid choices with None selected by default."):
		return
	terrain.clear_height_region_mask()
	var components: Array[Vector2i] = [Vector2i.ZERO]
	terrain.set_selected_terrain_components(components)
	_choose_item(tools, "Copy / Paste")
	_check(not fit.disabled, "A selected component enables Fit to Selection without a painted mask.")
	fit.pressed.emit()
	_check(not copy.disabled, "Fit to Selection can construct a box around the selected component.")
	terrain.set_selected_terrain_components([])
	var flat := terrain.get_heights()
	flat.fill(0.0)
	flat[12 * STRIDE + 12] = 6.0
	terrain.set_heights(flat)
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	copy.pressed.emit()
	_move_region_gizmo(Vector3(12, -3, 12), Vector3(36, 0, 36))
	_choose_item(snap, "Texel")
	_translate(Vector3(36, 0, 36), Vector3.RIGHT * 2.4, _gizmo_axis(Vector3(36, 0, 36), Vector3.RIGHT) * 0.72)
	rotation.value = 67.0
	_check(rotation.value == 90.0, "Texel mode quantizes yaw to 90-degree steps.")
	_key(KEY_ENTER)
	_check(_sample(38, 36) == 9.0, "Texel mode moves the stamp by the nearest whole terrain sample.")
	if history != null and history.has_undo():
		history.undo()
	_choose_item(snap, "Component")
	_key(KEY_ENTER)
	_check(_sample(64, 64) == 9.0 and _sample(38, 36) == 0.0, "Component mode snaps the stamp to the nearest component grid crossing.")

	if history != null and history.has_undo():
		history.undo()
	_choose_item(snap, "None")


func _test_region_shortcuts(tools: OptionButton, copy: Button, paste: Button) -> void:
	var clear_data := editor.find_child("TerrainRegionClearData", true, false) as Button
	var rotation := editor.find_child("TerrainPasteRotation", true, false) as SpinBox
	var mode := editor.find_child("TerrainPasteMode", true, false) as OptionButton
	if not _check(clear_data != null and rotation != null and mode != null, "Find the clipboard controls and their text input."):
		return
	clear_data.pressed.emit()
	_check(not copy.disabled and paste.disabled, "Clear Gizmo Data empties the clipboard and retains the bounds.")
	var source := terrain.get_heights()
	source.fill(0.0)
	source[13 * STRIDE + 12] = 9.0
	terrain.set_heights(source)
	terrain.set_height_region_mask(Rect2(10, 11, 4, 4), false)
	terrain.set_height_region_mask_enabled(true)
	_choose_item(tools, "Lower")
	var before_copy := history.get_current_action()
	_region_shortcut(KEY_C)
	_check(tools.text == "Copy / Paste" and not paste.disabled, "Ctrl+C from another sculpt tool fits and copies, then activates Copy / Paste.")
	_check(terrain.get_heights() == source, "The clipboard shortcut never changes terrain heights.")
	_check(history.get_current_action() == before_copy + 1, "Ctrl+C records the fit and copy as one gizmo action.")
	history.undo()
	_check(paste.disabled and terrain.get_heights() == source, "Undo restores the empty clipboard without changing terrain.")
	history.redo()
	_check(not paste.disabled, "Redo restores the copied samples.")
	terrain.clear_height_region_mask()
	_choose_item(mode, "Raise and Lower")
	_move_region_gizmo(Vector3(12, -3, 13), Vector3(40, -3, 44))
	var history_before := history.get_current_action()
	var input := rotation.get_line_edit()
	input.grab_focus()
	await _frames(2)
	_check(input.has_focus(), "A text input owns editor focus while the viewport is visible.")
	_region_shortcut(KEY_C)
	_region_shortcut(KEY_V)
	_check(history.get_current_action() == history_before and terrain.get_heights() == source,
			"Landscape shortcuts leave text focus and terrain untouched.")
	input.release_focus()

	tabs.current_tab = 1
	await _frames(2)
	_check(tabs.current_tab == 1 and edit.button_pressed, "The Paint workspace is active in the same viewport.")
	_region_shortcut(KEY_V)
	_check(tools.text == "Copy / Paste" and tabs.current_tab == 0 and _sample(40, 44) == 9.0,
			"Ctrl+V from Paint uses the existing gizmo transform, then activates the Copy / Paste workspace.")
	_check(history.get_current_action() == history_before + 1, "The viewport-wide paste is a single undoable terrain action.")
	history.undo()
	_check(terrain.get_heights() == source, "Undo restores the pre-shortcut terrain and keeps the clipboard available.")
