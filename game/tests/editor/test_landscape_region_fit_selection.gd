extends "test_landscape_region_viewport.gd"


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	_position_camera()
	var tools := editor.find_child("TerrainMoreSculptTools", true, false) as OptionButton
	var copy := editor.find_child("TerrainCopyRegion", true, false) as Button
	var paste := editor.find_child("TerrainApplyRegion", true, false) as Button
	var draw := editor.find_child("TerrainRegionDrawBounds", true, false) as Button
	var fit_heights := editor.find_child("TerrainRegionFitHeights", true, false) as Button
	var fit_area := editor.find_child("TerrainRegionFitSelection", true, false) as Button
	var all_targets := editor.find_child("TerrainApplyRegionToAllTargets", true, false) as CheckBox
	var smooth := editor.find_child("TerrainRegionSmoothGizmo", true, false) as CheckBox
	if not _check(tools != null and copy != null and paste != null and draw != null and fit_heights != null and fit_area != null
			and all_targets != null and smooth != null and history != null and _choose_item(tools, "Copy / Paste"),
			"Find the native Copy / Paste fitting actions."):
		quit(1)
		return
	var original := terrain.get_heights()
	original[11 * STRIDE + 14] = 8.0
	for z in range(35, 44):
		for x in range(34, 43):
			original[z * STRIDE + x] = 10.0
	terrain.set_heights(original)
	all_targets.button_pressed = false
	smooth.button_pressed = false
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	copy.pressed.emit()
	_check(not paste.disabled and not fit_heights.disabled, "Copy a source box with 8 m of relief and a 14 m height envelope.")
	fit_heights.pressed.emit()
	paste.pressed.emit()
	_check(_sample(14, 11) == 11.0 and _sample(12, 12) == -3.0, "Fit Heights maps the copied relief to the whole source envelope.")
	_check(history.undo() and terrain.get_heights() == original, "Undo the probe stamp while preserving fitted clipboard state.")

	terrain.set_height_region_mask(Rect2(34, 35, 8, 8), false)
	terrain.set_height_region_mask_enabled(true)
	var before_fit := history.get_current_action()
	fit_area.pressed.emit()
	_check(history.get_current_action() == before_fit + 1 and terrain.get_heights() == original,
			"Fit to Selection changes only the gizmo and remains undoable.")
	_check(not paste.disabled, "Fit to Selection preserves the copied data.")
	paste.pressed.emit()
	_check(_sample(38, 39) == 8.2890625 and _sample(40, 38) == 11.7109375,
			"Fit to Selection pastes original normalized heights into the new 6 m envelope.")
	_check(_sample(14, 11) == 8.0, "The fitted stamp leaves the copied source terrain alone.")
	var pasted := terrain.get_heights()
	_check(history.undo() and terrain.get_heights() == original, "Undo restores the terrain independently of the fitted gizmo.")
	_check(history.undo() and history.get_current_action() == before_fit, "Undo the Fit to Selection action.")
	_check(history.redo() and history.get_current_action() == before_fit + 1, "Redo restores the selection fit.")
	paste.pressed.emit()
	_check(terrain.get_heights() == pasted, "Redo restores the new gizmo's original clipboard height mapping.")
	if history.undo() and history.undo():
		terrain.set_height_region_mask_enabled(false)
		paste.pressed.emit()
		_check(_sample(14, 11) == 11.0 and _sample(12, 12) == -3.0,
				"Undo Fit to Selection restores the earlier Fit Heights mapping.")
	else:
		_check(false, "Restore the original clipboard state through editor Undo.")
	_test_signed_fit(copy, paste, draw, fit_area, original)
	print("REGION FIT RESET assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _test_signed_fit(copy: Button, paste: Button, draw: Button, fit: Button, initial: PackedFloat32Array) -> void:
	var rotation := editor.find_child("TerrainPasteRotation", true, false) as SpinBox
	var scale_x := editor.find_child("TerrainRegionScaleX", true, false) as SpinBox
	var scale_height := editor.find_child("TerrainRegionScaleY", true, false) as SpinBox
	var scale_z := editor.find_child("TerrainRegionScaleZ", true, false) as SpinBox
	var target := editor.find_child("TerrainRegionFileTarget", true, false) as OptionButton
	var width := editor.find_child("TerrainRegionFileWidth", true, false) as SpinBox
	var depth := editor.find_child("TerrainRegionFileDepth", true, false) as SpinBox
	var export_button := editor.find_child("TerrainRegionFileExport", true, false) as Button
	var import_button := editor.find_child("TerrainRegionFileImport", true, false) as Button
	var dialog := editor.find_child("TerrainRegionGizmoFileDialog", true, false) as Window
	if not _check(rotation != null and scale_x != null and scale_height != null and scale_z != null
			and target != null and width != null and depth != null and export_button != null and import_button != null and dialog != null,
			"Find the native signed transforms and RAW file controls."):
		return
	terrain.clear_height_region_mask()
	terrain.set_height_region_mask_enabled(false)
	var source := initial.duplicate()
	source[11 * STRIDE + 10] = 2.0
	source[13 * STRIDE + 12] = 6.0
	for z in range(35, 53):
		for x in range(34, 43):
			source[z * STRIDE + x] = 10.0
	terrain.set_heights(source)
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	copy.pressed.emit()
	_check(not paste.disabled, "Copy the asymmetric source before fitting a transformed gizmo.")

	rotation.value = 37.0
	scale_x.value = -2.0
	scale_height.value = 0.5
	scale_z.value = 1.5
	_check(rotation.value == 37.0 and scale_x.value == -2.0 and scale_height.value == 0.5 and scale_z.value == 1.5,
			"Set a pre-existing yaw and nonuniform scale with a negative X axis.")
	terrain.set_height_region_mask(Rect2(34, 35, 8, 17), false)
	terrain.set_height_region_mask_enabled(true)
	var before_fit := history.get_current_action()
	fit.pressed.emit()
	_check(rotation.value == 0.0, "Fit to Selection resets the yaw of the pre-existing gizmo.")
	_check(scale_x.value == -2.0, "Fit to Selection keeps the negative X scale.")
	_check(scale_height.value == 0.5, "Fit to Selection keeps the positive height scale.")
	_check(scale_z.value == 1.5, "Fit to Selection keeps the nonuniform Z scale.")
	_check(history.get_current_action() == before_fit + 1 and terrain.get_heights() == source,
			"The fit is one gizmo Undo action.")
	paste.pressed.emit()
	_check(_sample(36, 41) == 9.140625 and _sample(40, 41) == 11.7109375 and _sample(38, 45) == 10.859375,
			"The effective 9 by 6 by 18 metre box copies asymmetric markers in their original order.")
	_check(history.undo() and terrain.get_heights() == source, "Undo restores the terrain before changing the signed gizmo.")
	_check(history.undo() and rotation.value == 37.0 and scale_x.value == -2.0 and scale_height.value == 0.5 and scale_z.value == 1.5,
			"Undo Fit to Selection restores the pre-fit transform.")
	_check(history.redo() and rotation.value == 0.0 and scale_x.value == -2.0 and scale_height.value == 0.5 and scale_z.value == 1.5,
			"Redo restores the fitted geometry and retained scale fields together.")

	scale_z.value = -1.5
	fit.pressed.emit()
	_check(scale_x.value == -2.0 and scale_z.value == -1.5, "Fitting with both planar scales negative retains both signs.")
	paste.pressed.emit()
	_check(_sample(36, 41) == 9.140625 and _sample(40, 41) == 11.7109375 and _sample(38, 45) == 10.859375,
			"A fitted negative Z scale also keeps the source markers in order.")
	history.undo()
	copy.pressed.emit()
	_check(not paste.disabled and scale_x.value == -2.0 and scale_height.value == 0.5 and scale_z.value == -1.5,
			"Copy from the positive fitted footprint keeps the widget scale.")
	var stem := "user://region_signed_fit_%d" % OS.get_process_id()
	var output := stem + "_out.r16"
	_check(_choose_item(target, "Heightmap"), "Select the RAW heightmap target.")
	_send_file(export_button, dialog, output)
	_check(FileAccess.get_file_as_bytes(output).size() == 9 * 18 * 2, "RAW export uses the fitted box's positive sample dimensions.")
	var input := stem + "_in.r16"
	var packed := PackedByteArray()
	packed.resize(3 * 5 * 2)
	packed.fill(255)
	if _check(FileAccess.open(input, FileAccess.WRITE).store_buffer(packed), "Write a smaller RAW heightmap for import."):
		width.value = 3
		depth.value = 5
		_send_file(import_button, dialog, input)
		_check(is_equal_approx(scale_x.value, 3.0) and scale_height.value == 1.0 and is_equal_approx(scale_z.value, 3.6),
				"RAW import retains the physical box while adapting it to the new file dimensions.")
	for file in [input, output, output.get_basename() + ".json"]:
		if FileAccess.file_exists(file):
			DirAccess.remove_absolute(file)

