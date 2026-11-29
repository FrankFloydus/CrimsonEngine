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
	var shape := editor.find_child("TerrainSculptBrushShape", true, false) as OptionButton
	var radius := editor.find_child("TerrainBrushRadius", true, false) as SpinBox
	var strength := editor.find_child("TerrainBrushStrength", true, false) as SpinBox
	var held := editor.find_child("TerrainSculptApplyWithoutMoving", true, false) as CheckBox
	if not _check(tools != null and copy != null and paste != null and draw != null and all_targets != null and smooth != null
			and shape != null and radius != null and strength != null and held != null and history != null,
			"Find native Copy / Paste controls and scene history."):
		quit(1)
		return
	_check(_choose_item(tools, "Copy / Paste"), "Activate native Copy / Paste.")
	_draw_region_bounds(draw, Vector3(8, 0, 8), Vector3(16, 0, 16))
	smooth.button_pressed = false
	radius.value = 180.0
	strength.value = 1.0
	held.button_pressed = false

	var layer := terrain.add_height_edit_layer("Active visibility cuts", 0)
	var layer_state := terrain.get_height_edit_layer_state()
	var layers: Array = layer_state["layers"]
	var base_layer: int = layers[0]["id"]
	var active := PackedByteArray()
	active.resize(64 * 64)
	var lower := PackedByteArray()
	lower.resize(64 * 64)
	for z in range(10, 16):
		for x in range(9, 14):
			active[z * 64 + x] = 255
		for x in range(14, 17):
			lower[z * 64 + x] = 255
	terrain.set_visibility_edit_layer_state({
		"version": 1,
		"sample_size": Vector2i(STRIDE, STRIDE),
		"layers": {base_layer: {Vector2i.ZERO: lower}, layer: {Vector2i.ZERO: active}},
	})
	var initial := terrain.get_visibility_edit_layer_state()
	var before := terrain.get_heights()
	_check(terrain.is_height_quad_hidden(Vector2i(11, 12)) and terrain.is_height_quad_hidden(Vector2i(14, 12))
			and _raw_vertex(layer, 12, 12) == 255 and _raw_vertex(layer, 15, 12) == 0,
			"Seed separate active and lower-only raw holes that both cut the source.")
	var from := Vector3(12, -3, 12)
	var to := Vector3(36, -3, 36)
	for include in [false, true]:
		all_targets.button_pressed = include
		copy.pressed.emit()
		_move_region_gizmo(from, to)
		var undo_before := history.get_current_action()
		paste.pressed.emit()
		_check(_raw_vertex(layer, 36, 36) == (255 if include else 0) and terrain.get_heights() == before, "Gizmo transfers only the requested raw visibility channel.")
		_check(_raw_vertex(layer, 39, 36) == 0, "Lower-layer holes do not enter the active layer clipboard.")
		if include:
			_check(terrain.is_height_quad_hidden(Vector2i(35, 36)), "The copied cut hides a destination quad.")
			if _check(history.get_current_action() == undo_before + 1, "Visibility-only paste creates an Undo action."):
				_check(history.undo() and terrain.get_visibility_edit_layer_state() == initial, "Undo restores visibility.")
				_check(history.redo() and _raw_vertex(layer, 36, 36) == 255, "Redo restores the cut.")
				history.undo()
		else:
			_check(history.get_current_action() == undo_before, "Height-only paste has no visibility Undo action.")
			all_targets.button_pressed = true
			paste.pressed.emit()
			_check(_raw_vertex(layer, 36, 36) == 0 and history.get_current_action() == undo_before,
					"Enabling All Targets after a height-only Copy cannot paste visibility that was never copied.")
			all_targets.button_pressed = false
		_check(_choose_item(shape, "Circle"), "Switch to the viewport circle brush.")
		undo_before = history.get_current_action()
		_drag_paste_brush(Vector3(3, 0, 52), Vector3(34, 0, 38), 1.0)
		_check(_raw_vertex(layer, 34, 38) == (255 if include else 0) and _raw_vertex(layer, 36, 36) == 0, "The requested visibility stays inside the brush footprint.")
		if include and _check(history.get_current_action() == undo_before + 1, "Visibility-only brush creates an Undo action."):
			_check(history.undo() and terrain.get_visibility_edit_layer_state() == initial, "Brush Undo restores visibility.")
			_check(history.redo() and _raw_vertex(layer, 34, 38) == 255, "Brush Redo restores the cut.")
			history.undo()
		if include:
			undo_before = history.get_current_action()
			_drag_paste_brush(Vector3(3, 0, 52), Vector3(34, 0, 38), 0.5)
			_check(_raw_vertex(layer, 34, 38) == 127, "Half pen pressure blends the raw cut as an eight-bit weight.")
			if history.get_current_action() > undo_before:
				history.undo()
			_check(terrain.set_height_edit_layer_locked(layer, true), "Lock the active visibility layer.")
			paste.pressed.emit()
			_drag_paste_brush(Vector3(3, 0, 52), Vector3(34, 0, 38), 1.0)
			_check(terrain.get_visibility_edit_layer_state() == initial and history.get_current_action() == undo_before,
					"Locked visibility cannot be changed by either editor paste route.")
			terrain.set_height_edit_layer_locked(layer, false)
		_move_region_gizmo(to, from)

	# An all-zero clipboard channel can clear active data without erasing other edit layers.
	var clear_source := Vector3(24, -3, 24)
	_move_region_gizmo(from, clear_source)
	copy.pressed.emit()
	_move_region_gizmo(clear_source, to)
	for z in range(35, 39):
		for x in range(35, 39):
			active[z * 64 + x] = 255
	for z in range(36, 39):
		for x in range(37, 40):
			lower[z * 64 + x] = 255
	terrain.set_visibility_edit_layer_state({
		"version": 1,
		"sample_size": Vector2i(STRIDE, STRIDE),
		"layers": {base_layer: {Vector2i.ZERO: lower}, layer: {Vector2i.ZERO: active}},
	})
	var previous := terrain.get_visibility_edit_layer_state()
	var clear_action := history.get_current_action()
	paste.pressed.emit()
	_check(_raw_vertex(layer, 36, 36) == 0 and not terrain.is_height_quad_hidden(Vector2i(35, 35)),
			"All Targets pastes zero to restore terrain masked by the active layer.")
	_check(_raw_vertex(base_layer, 37, 36) == 255 and terrain.is_height_quad_hidden(Vector2i(37, 36)),
			"Clearing the active paste channel preserves an independently authored base cut.")
	if _check(history.get_current_action() == clear_action + 1, "Clearing visibility creates exactly one Undo action."):
		_check(history.undo() and terrain.get_visibility_edit_layer_state() == previous, "Undo restores the cleared visibility.")
		_check(history.redo() and _raw_vertex(layer, 36, 36) == 0, "Redo clears the active layer again.")
	print("REGION_VIS assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _raw_vertex(layer: int, x: int, z: int) -> int:
	var visibility := terrain.get_visibility_edit_layer_state()
	var layers: Dictionary = visibility.get("layers", {})
	var blocks: Dictionary = layers.get(layer, {})
	var block: PackedByteArray = blocks.get(Vector2i(x >> 6, z >> 6), PackedByteArray())
	return block[(z % 64) * 64 + (x % 64)] if not block.is_empty() else 0

