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
	var all_targets := editor.find_child("TerrainApplyRegionToAllTargets", true, false) as CheckBox
	var scale_y := editor.find_child("TerrainRegionScaleY", true, false) as SpinBox
	var smooth := editor.find_child("TerrainRegionSmoothGizmo", true, false) as CheckBox
	var shape := editor.find_child("TerrainSculptBrushShape", true, false) as OptionButton
	var radius := editor.find_child("TerrainBrushRadius", true, false) as SpinBox
	var strength := editor.find_child("TerrainBrushStrength", true, false) as SpinBox
	var held := editor.find_child("TerrainSculptApplyWithoutMoving", true, false) as CheckBox
	var export_button := editor.find_child("TerrainRegionFileExport", true, false) as Button
	var file_target := editor.find_child("TerrainRegionFileTarget", true, false) as OptionButton
	var dialog := editor.find_child("TerrainRegionGizmoFileDialog", true, false) as Window
	if not _check(tools != null and copy != null and paste != null and draw != null and all_targets != null
			and scale_y != null and smooth != null and shape != null and radius != null and strength != null
			and held != null and export_button != null and file_target != null and dialog != null and history != null,
			"Find native region transfer controls and scene history."):
		quit(1)
		return
	_check(_choose_item(tools, "Copy / Paste"), "Activate native Copy / Paste.")
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	scale_y.value = 8.0
	smooth.button_pressed = false
	radius.value = 180.0
	strength.value = 1.0
	held.button_pressed = false

	var base := terrain.get_heights()
	base.fill(1.0)
	var active := PackedFloat32Array()
	active.resize(base.size())
	var paint := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	for z in range(8, 17):
		for x in range(8, 17):
			base[z * STRIDE + x] = 9.0
			active[z * STRIDE + x] = 4.0
			paint.set_pixel(x, z, Color.RED)
	terrain.set_heights(base)
	var layer := terrain.add_height_edit_layer("Half alpha transfer", 0)
	var state := terrain.get_height_edit_layer_state()
	var records: Array = state["layers"]
	records.back()["imported"] = active
	records.back()["alpha"] = 0.5
	if not _check(layer > 0 and terrain.set_height_edit_layer_state(state) and _sample(12, 12) == 11.0
			and _sample(36, 36) == 1.0, "Seed unequal base heights and a half-alpha active layer."):
		quit(1)
		return
	_check(terrain.set_paint_target_image(&"layer_1", paint), "Seed selected-layer paint in the copied area.")

	var initial := terrain.get_heights()
	var initial_paint := terrain.get_paint_weights()
	var from := Vector3(12, -3, 12)
	var to := Vector3(36, -3, 36)
	var path := "user://region_active_layer_%d.r16" % OS.get_process_id()
	_check(_choose_item(file_target, "Heightmap"), "Select height export for independent clipboard verification.")
	for use_all in [false, true]:
		var target_label := "All Targets" if use_all else "Height-only"
		var expected_paint := 1.0 if use_all else 0.0
		all_targets.button_pressed = use_all
		copy.pressed.emit()
		_send_file(export_button, dialog, path)
		var bytes := FileAccess.get_file_as_bytes(path)
		var center := (bytes.size() >> 2) * 2
		var encoded := bytes.decode_u16(center) if bytes.size() > center + 1 else -1
		# The flat source bounds place the box at -3 m and its 8x vertical scale gives it a 48 m range.
		var copied_height := -3.0 + 48.0 * encoded / 65535.0
		_check(absf(copied_height - 4.0) < 0.01, "%s export contains the raw active height." % target_label)
		_move_region_gizmo(from, to)
		paste.pressed.emit()
		_check(_sample(36, 36) == 3.0 and terrain.get_height_edit_layer_input(layer) == base,
				"%s gizmo paste sets raw height and preserves the base layer." % target_label)
		_check(_active_paint(36, 36) == expected_paint, "%s gizmo paste applies its paint scope." % target_label)
		_check(history.undo() and terrain.get_heights() == initial and terrain.get_paint_weights() == initial_paint,
				"%s gizmo Undo restores height and paint." % target_label)
		_check(history.redo() and _sample(36, 36) == 3.0 and _active_paint(36, 36) == expected_paint,
				"%s gizmo Redo restores height and paint." % target_label)
		history.undo()

		_check(_choose_item(shape, "Circle"), "Use the viewport circle brush with the copied bounds.")
		var undo_before := history.get_current_action()
		_drag_paste_brush(Vector3(3, 1, 52), Vector3(34, 1, 39), 1.0)
		_check(_sample(34, 39) == 3.0 and terrain.get_height_edit_layer_input(layer) == base,
				"%s brush paste also sets raw height." % target_label)
		_check(_active_paint(34, 39) == expected_paint and _sample(36, 36) == 1.0,
				"%s brush paint stays inside the stroke." % target_label)
		if _check(history.get_current_action() == undo_before + 1, "%s brush paste has one Undo action." % target_label):
			_check(history.undo() and terrain.get_heights() == initial and terrain.get_paint_weights() == initial_paint,
					"%s brush Undo restores height and paint." % target_label)
			_check(history.redo() and _sample(34, 39) == 3.0 and _active_paint(34, 39) == expected_paint,
					"%s brush Redo restores height and paint." % target_label)
			history.undo()
		elif history.get_current_action() > undo_before:
			while history.get_current_action() > undo_before and history.undo():
				pass

		_check(terrain.set_height_edit_layer_locked(layer, true), "Lock the active layer between paste operations.")
		var locked_history := history.get_current_action()
		paste.pressed.emit()
		_drag_paste_brush(Vector3(3, 1, 52), Vector3(34, 1, 39), 1.0)
		_check(terrain.get_heights() == initial and terrain.get_paint_weights() == initial_paint and history.get_current_action() == locked_history,
				"%s locked layer rejects gizmo and brush writes." % target_label)
		terrain.set_height_edit_layer_locked(layer, false)
		_move_region_gizmo(to, from)

	var destination_paint := PackedByteArray()
	destination_paint.resize(STRIDE * STRIDE)
	for z in range(32, 41):
		for x in range(32, 41):
			destination_paint[z * STRIDE + x] = 200
	var painted_destination := Image.create_from_data(STRIDE, STRIDE, false, Image.FORMAT_R8, destination_paint)
	_check(terrain.set_paint_target_image(&"layer_1", painted_destination), "Paint the paste destination before copying only height.")
	var before_destination_weights := terrain.get_paint_weights()
	all_targets.button_pressed = false
	copy.pressed.emit()
	_move_region_gizmo(from, to)
	all_targets.button_pressed = true
	paste.pressed.emit()
	_check(_sample(36, 36) == 3.0 and terrain.get_paint_weights() == before_destination_weights,
			"Enabling All Targets after copying height preserves uncopied material weights during gizmo paste.")
	_check(history.undo() and terrain.get_heights() == initial and terrain.get_paint_weights() == before_destination_weights,
			"Undo restores the height independently of the uncopied paint.")
	_drag_paste_brush(Vector3(3, 1, 52), Vector3(34, 1, 39), 1.0)
	_check(_sample(34, 39) == 3.0 and terrain.get_paint_weights() == before_destination_weights,
			"Changing the paste scope preserves uncopied material weights during circle paste too.")
	_check(history.undo() and terrain.get_heights() == initial and terrain.get_paint_weights() == before_destination_weights,
			"Undo restores the matching circle height stamp.")
	_move_region_gizmo(to, from)
	copy.pressed.emit()
	_check(terrain.set_paint_target_image(&"added_after_copy", painted_destination), "Register an authored material target after copying All Targets.")
	_move_region_gizmo(from, to)
	paste.pressed.emit()
	_check(_active_paint(36, 36) == 0.0, "All Targets can paste an intentionally copied zero weight.")
	_check(terrain.get_active_paint_target_image(&"added_after_copy").get_data()[36 * STRIDE + 36] == 200,
			"All Targets preserves a named destination target that is missing from its clipboard.")
	_check(history.undo() and terrain.get_heights() == initial, "Undo restores height after transferring the clipboard's registered layers.")

	var runtime_clip := terrain.copy_height_region(Rect2(8, 8, 8, 8))
	var heights: PackedFloat32Array = runtime_clip.get("heights", PackedFloat32Array())
	_check(heights.size() == 81 and heights[40] == 11.0, "The script Copy API still captures composed height.")
	terrain.begin_height_stroke()
	_check(terrain.paste_height_region(Vector3(36, 0, 36), runtime_clip) and _sample(36, 36) == 11.0,
			"The script Paste API still writes composed height.")
	var patch := terrain.finish_height_stroke()
	terrain.apply_height_patch(patch["before"])
	_check(terrain.get_heights() == initial, "Script Undo restores the original composed landscape.")
	for file in [path, path.get_basename() + ".json"]:
		if FileAccess.file_exists(file):
			DirAccess.remove_absolute(file)
	print("REGION ACTIVE LAYERS assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _active_paint(x: int, z: int) -> float:
	return terrain.get_active_paint_target_image(&"layer_1").get_pixel(x, z).r
