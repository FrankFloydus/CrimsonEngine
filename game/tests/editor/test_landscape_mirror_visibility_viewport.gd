extends "test_landscape_region_visibility_viewport.gd"


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var tools := editor.find_child("TerrainMoreSculptTools", true, false) as OptionButton
	var direction := editor.find_child("TerrainMirrorDirection", true, false) as OptionButton
	var width := editor.find_child("TerrainMirrorSeamWidth", true, false) as SpinBox
	var apply := editor.find_child("TerrainApplyRegion", true, false) as Button
	var center := editor.find_child("TerrainCancelRegion", true, false) as Button
	if not _check(tools != null and direction != null and width != null and apply != null and center != null and history != null,
			"Find native Mirror controls and scene history."):
		quit(1)
		return
	_check(_choose_item(tools, "Mirror") and _choose_item(direction, "Negative X to Positive X"), "Activate stock-direction Mirror.")
	center.pressed.emit()

	var layer := terrain.add_height_edit_layer("Active mirror cuts", 0)
	var records: Array = terrain.get_height_edit_layer_state()["layers"]
	var base: int = records[0]["id"]
	var active := PackedByteArray()
	active.resize(64 * 64)
	var lower := PackedByteArray()
	lower.resize(64 * 64)
	for z in range(20, 24):
		for x in range(5, 9):
			active[z * 64 + x] = 255
		for x in range(10, 13):
			lower[z * 64 + x] = 255
		for x in range(46, 49):
			active[z * 64 + x] = 255
	active[22 * 64 + 30] = 255
	terrain.set_visibility_edit_layer_state({
		"version": 1,
		"sample_size": Vector2i(STRIDE, STRIDE),
		"layers": {base: {Vector2i.ZERO: lower}, layer: {Vector2i.ZERO: active}},
	})
	var initial := terrain.get_visibility_edit_layer_state()
	var heights := terrain.get_heights()
	_check(terrain.is_height_quad_hidden(Vector2i(6, 22)) and terrain.is_height_quad_hidden(Vector2i(11, 22))
			and terrain.is_height_quad_hidden(Vector2i(47, 22)), "Seed active cuts on each side and a separate lower-layer cut.")
	width.value = 2.0
	var history_before := history.get_current_action()
	apply.pressed.emit()
	_check(_raw_vertex(layer, 58, 22) == 255 and terrain.is_height_quad_hidden(Vector2i(58, 22)), "Mirror copies the active cut and hides its destination surface.")
	_check(_raw_vertex(layer, 53, 22) == 0 and _raw_vertex(base, 11, 22) == 255, "Mirror retains the lower edit layer's independent cut.")
	_check(_raw_vertex(layer, 47, 22) == 0 and not terrain.is_height_quad_hidden(Vector2i(47, 22)), "A clear source restores a cut on the reflected side.")
	_check(_raw_vertex(layer, 34, 22) == 237, "The cosine seam packs the mirrored cut as a fractional visibility weight.")
	_check(terrain.get_heights() == heights, "Visibility-only Mirror preserves the heightfield.")
	if _check(history.get_current_action() == history_before + 1, "Visibility-only Mirror produces one Undo action."):
		_check(history.undo() and terrain.get_visibility_edit_layer_state() == initial, "Undo restores the original terrain cuts.")
		_check(history.redo() and _raw_vertex(layer, 58, 22) == 255 and _raw_vertex(layer, 47, 22) == 0, "Redo restores the mirrored visibility.")
		history.undo()
	_check(terrain.set_height_edit_layer_locked(layer, true), "Lock the active edit layer.")
	apply.pressed.emit()
	_check(terrain.get_visibility_edit_layer_state() == initial and history.get_current_action() == history_before, "The layer lock protects the cuts and history.")
	terrain.set_height_edit_layer_locked(layer, false)
	_check(_choose_item(direction, "Negative X to Positive X (Rotate)"), "Select the rotated Mirror direction.")
	width.value = 0.0
	apply.pressed.emit()
	_check(_raw_vertex(layer, 58, 42) == 255 and _raw_vertex(layer, 58, 22) == 0, "Rotated Mirror reflects the cuts along both axes.")
	print("MIRROR VISIBILITY assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)
