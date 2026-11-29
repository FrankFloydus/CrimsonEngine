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
	var smooth := editor.find_child("TerrainRegionSmoothGizmo", true, false) as CheckBox
	var shapes := editor.find_child("TerrainSculptBrushShape", true, false) as OptionButton
	var radius := editor.find_child("TerrainBrushRadius", true, false) as SpinBox
	var strength := editor.find_child("TerrainBrushStrength", true, false) as SpinBox
	var held := editor.find_child("TerrainSculptApplyWithoutMoving", true, false) as CheckBox
	var scale_x := editor.find_child("TerrainRegionScaleX", true, false) as SpinBox
	var scale_z := editor.find_child("TerrainRegionScaleZ", true, false) as SpinBox
	var rotation := editor.find_child("TerrainPasteRotation", true, false) as SpinBox
	if not _check(tools != null and copy != null and paste != null and draw != null and all_targets != null and smooth != null
			and shapes != null and radius != null and strength != null and held != null and scale_x != null and scale_z != null
			and rotation != null and history != null and _choose_item(tools, "Copy / Paste"), "Find native Region Copy / Paste settings."):
		quit(1)
		return
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	all_targets.button_pressed = true
	smooth.button_pressed = false
	radius.value = 180.0
	strength.value = 1.0
	held.button_pressed = false

	var source := terrain.get_heights()
	var paint := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	var visibility := PackedByteArray()
	visibility.resize(64 * 64)
	for z in range(8, 17):
		for x in range(8, 17):
			source[z * STRIDE + x] = 2.0
			paint.set_pixel(x, z, Color.RED)
			visibility[z * 64 + x] = 255
	terrain.set_heights(source)
	_check(terrain.set_paint_target_image(&"layer_1", paint), "Seed a material weight across the clipboard source.")
	terrain.set_visibility_edit_layer_state({
		"version": 1, "sample_size": Vector2i(STRIDE, STRIDE), "base": {Vector2i.ZERO: visibility},
	})
	var before_paint := terrain.get_paint_weights()
	var before_visibility := terrain.get_visibility_edit_layer_state()
	_check(_active_visibility(12, 12) == 255 and _sample(12, 12) == 2.0, "Seed the matching packed visibility and height source.")
	copy.pressed.emit()
	_move_region_gizmo(Vector3(12, -3, 12), Vector3(36, -3, 36))
	scale_x.value = 3.0
	scale_z.value = 1.5

	paste.pressed.emit()
	_check(_sample(30, 36) == 2.0 and _paint_at(30, 36) == 255 and _active_visibility(30, 36) == 255,
			"Explicit paste stamps all three channels inside the non-square gizmo.")
	_check(_sample(22, 36) == 0.0 and _paint_at(22, 36) == 0 and _active_visibility(22, 36) == 0,
			"The explicit Gizmo brush clips at its rectangle.")
	_check(history.undo() and terrain.get_heights() == source and terrain.get_paint_weights() == before_paint
			and terrain.get_visibility_edit_layer_state() == before_visibility, "Undo the explicit comparison stamp.")

	_check(_choose_item(shapes, "Circle"), "Use the Circle brush across the resampled clipboard edge.")
	var prior_action := history.get_current_action()
	_drag_paste_brush(Vector3(3, 0, 52), Vector3(22, 0, 36), 1.0)
	_check(absf(_sample(22, 36) - 1.3359375) < 0.001, "The Circle brush blends two-thirds clipboard height at the fractional edge.")
	_check(absi(_paint_at(22, 36) - 170) <= 1 and absi(_active_visibility(22, 36) - 170) <= 1,
			"The Circle brush blends material and visibility at that same fractional edge.")
	_check(_sample(20, 36) == 0.0 and _paint_at(20, 36) == 0 and _active_visibility(20, 36) == 0,
			"Circle paste leaves samples beyond the clipboard's interpolation support alone.")
	if _check(history.get_current_action() == prior_action + 1, "The fractional edge creates one Undo action."):
		_check(history.undo() and terrain.get_heights() == source and terrain.get_paint_weights() == before_paint
				and terrain.get_visibility_edit_layer_state() == before_visibility, "One Undo restores all changed channels across the edge.")

	rotation.value = 90.0
	prior_action = history.get_current_action()
	_drag_paste_brush(Vector3(56, 0, 6), Vector3(36, 0, 22), 1.0)
	_check(absf(_sample(36, 22) - 1.3359375) < 0.001, "Yaw rotates the non-square interpolation support with the gizmo.")
	_check(absi(_paint_at(36, 22) - 170) <= 1 and absi(_active_visibility(36, 22) - 170) <= 1,
			"The rotated edge blends named material and visibility on the same samples.")
	if history.get_current_action() == prior_action + 1:
		history.undo()

	rotation.value = 0.0
	scale_x.value = 1.0
	scale_z.value = 1.0
	_move_region_gizmo(Vector3(36, -3, 36), Vector3(12, -3, 12))
	var masked_paint := Image.create_empty(STRIDE, STRIDE, false, Image.FORMAT_R8)
	for z in range(8, 17):
		masked_paint.set_pixel(8, z, Color.RED)
	_check(terrain.set_paint_target_image(&"layer_1", masked_paint), "Place a paint stripe only on the unselected side of the source.")
	terrain.set_height_region_mask(Rect2(8.5, 7.5, 8, 9), false)
	terrain.set_height_region_mask_enabled(true)
	copy.pressed.emit()
	terrain.set_height_region_mask_enabled(false)
	_move_region_gizmo(Vector3(12, -3, 12), Vector3(36, -3, 36))
	scale_x.value = 3.0
	scale_z.value = 1.5
	_drag_paste_brush(Vector3(3, 0, 52), Vector3(24, 0, 36), 1.0)
	_check(absf(_sample(24, 36) - 0.6640625) < 0.001 and absi(_active_visibility(24, 36) - 85) <= 1,
			"Each clipboard corner contributes its own selection ratio.")
	_check(_paint_at(24, 36) == 0, "Brush paste does not pull paint from an unselected adjacent clipboard corner.")
	print("REGION EDGE assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _paint_at(x: int, z: int) -> int:
	return terrain.get_active_paint_target_image(&"layer_1").get_data()[z * STRIDE + x]


func _active_visibility(x: int, z: int) -> int:
	var state := terrain.get_visibility_edit_layer_state()
	var blocks: Dictionary = state.get("base", {})
	var values: PackedByteArray = blocks.get(Vector2i(x >> 6, z >> 6), PackedByteArray())
	return values[(z % 64) * 64 + x % 64] if not values.is_empty() else 0

