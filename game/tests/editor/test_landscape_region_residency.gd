extends "test_landscape_region_viewport.gd"

const QUADS := 63
const SAMPLE_WIDTH := QUADS * 3 + 1
const WEST := Vector2i.ZERO
const GAP := Vector2i(1, 0)
const EAST := Vector2i(2, 0)


func _make_scene() -> String:
	var scene := Node3D.new()
	scene.name = "RegionResidencyFixture"
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = "res://region-residency-data"
	ground.sculpt_resolution = QUADS
	ground.show_terrain_overview = true
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var prepared := ground.create_flat(Vector2i(3, 1), QUADS, QUADS) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := "res://region-residency.tscn"
	return path if prepared and ResourceSaver.save(packed, path) == OK else ""


func _height_at(x: int, z: int) -> float:
	return terrain.get_heights()[z * SAMPLE_WIDTH + x]


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 180
	camera.global_position = Vector3(100, 170, 115)
	camera.look_at(Vector3(91, 0, 31), Vector3.FORWARD)
	await _test_ramp_over_gap()
	await _test_region_over_gap()
	await _test_copy_between_loaded_borders()
	await _test_mirror_over_gap()
	print("LANDSCAPE_REGION_RESIDENCY assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _test_ramp_over_gap() -> void:
	var palette := editor.find_child("TerrainSculptTools", true, false)
	var tool := _find_button(palette, "Ramp")
	var width := editor.find_child("TerrainRampWidth", true, false) as SpinBox
	var apply := editor.find_child("TerrainApplyRamp", true, false) as Button
	if not _check(tool != null and width != null and apply != null, "Find native Ramp controls"):
		return
	var before := terrain.get_heights()
	for z in QUADS + 1:
		for x in SAMPLE_WIDTH:
			before[z * SAMPLE_WIDTH + x] = 2.0 if x <= QUADS else (12.0 if x >= QUADS * 2 else 17.0)
	terrain.set_heights(before)
	terrain.set_cell_preview_visible(GAP, false)
	await _frames(3)
	tool.pressed.emit()
	width.value = 1200.0
	_click(Vector3(16, 2, 26))
	_click(Vector3(174, 12, 26))
	_check(not apply.disabled, "Ramp endpoints can be placed on opposite loaded components")
	apply.pressed.emit()
	_check(_height_at(45, 26) > 2.0 and _height_at(150, 26) < 12.0, "Ramp grades both loaded sides of an unloaded component")
	_check(_height_at(95, 26) == 17.0 and _height_at(QUADS, 26) > 2.0 and _height_at(QUADS * 2, 26) < 12.0,
			"Ramp preserves unloaded interiors and updates shared vertices along both loaded edges")
	_check(history.undo() and terrain.get_heights() == before, "Ramp Undo restores both sides without loading the gap")


func _test_region_over_gap() -> void:
	var tools := editor.find_child("TerrainMoreSculptTools", true, false) as OptionButton
	var draw := editor.find_child("TerrainRegionDrawBounds", true, false) as Button
	var copy := editor.find_child("TerrainCopyRegion", true, false) as Button
	var paste := editor.find_child("TerrainApplyRegion", true, false) as Button
	var clear := editor.find_child("TerrainRegionClearData", true, false) as Button
	var smooth := editor.find_child("TerrainRegionSmoothGizmo", true, false) as CheckBox
	if not _check(tools != null and draw != null and copy != null and paste != null and clear != null and smooth != null,
			"Find native gizmo and data controls"):
		return
	var before := terrain.get_heights()
	before.fill(0.0)
	var paint := Image.create_empty(SAMPLE_WIDTH, QUADS + 1, false, Image.FORMAT_R8)
	for z in range(24, 41):
		for x in range(8, 25):
			before[z * SAMPLE_WIDTH + x] = 8.0
			paint.set_pixel(x, z, Color.RED)
	terrain.set_heights(before)
	_check(terrain.set_paint_target_image(&"layer_1", paint), "Author a height and paint patch on the loaded west component")
	_choose_item(tools, "Copy / Paste")
	_draw_region_bounds(draw, Vector3(8, 8, 24), Vector3(24, 8, 40))
	copy.pressed.emit()
	_check(not paste.disabled, "Copy succeeds over the loaded patch")
	var weights := terrain.get_paint_weights()
	_move_region_gizmo(Vector3(16, 5, 32), Vector3(63, 5, 32))
	smooth.button_pressed = false
	var radius := editor.find_child("TerrainBrushRadius", true, false)
	radius.set("value", 700.0)
	var action := history.get_current_action()
	_drag_paste_brush(Vector3(44, 0, 52), Vector3(61, 0, 30), 0.8)
	_check(terrain.get_heights() == before and terrain.get_paint_weights() == weights and history.get_current_action() == action,
			"A normal Paste brush stroke that overlaps the unloaded interior is rejected")
	paste.pressed.emit()
	_check(_height_at(60, 32) == 8.0 and _height_at(63, 32) == 8.0 and _height_at(66, 32) == 0.0,
			"Explicit Gizmo Paste applies its loaded side and shared edge without touching the unloaded interior")
	var result := terrain.get_paint_target_image(&"layer_1")
	_check(result.get_pixel(60, 32).r > 0.9 and result.get_pixel(66, 32).r == 0.0,
			"All Targets uses the same loaded destination as height paste")
	_check(history.undo() and terrain.get_heights() == before and terrain.get_paint_weights() == weights,
			"Partial gizmo paste Undo restores height and paint together")

	terrain.set_cell_preview_visible(GAP, true)
	_draw_region_bounds(draw, Vector3(76, 0, 24), Vector3(92, 0, 40))
	terrain.set_cell_preview_visible(GAP, false)
	await _frames(3)
	clear.pressed.emit()
	copy.pressed.emit()
	_check(paste.disabled, "A gizmo fully inside an unloaded component cannot copy its authored data")

	terrain.set_cell_preview_visible(GAP, true)
	before[32 * SAMPLE_WIDTH + 60] = 7.0
	before[32 * SAMPLE_WIDTH + QUADS] = 4.0
	before[32 * SAMPLE_WIDTH + 68] = 13.0
	terrain.set_heights(before)
	await _frames(3)
	_draw_region_bounds(draw, Vector3(55, 0, 24), Vector3(71, 0, 40))
	terrain.set_cell_preview_visible(GAP, false)
	await _frames(3)
	copy.pressed.emit()
	_check(not paste.disabled, "A mixed source box can copy from its loaded footprint")
	_move_region_gizmo(Vector3(63, -3, 32), Vector3(35, -3, 32))
	paste.pressed.emit()
	var loaded_peak := _height_at(32, 32) + _height_at(33, 32)
	_check(absf(loaded_peak - 7.0) <= 1.0 / 128.0 and _height_at(40, 32) == 4.0 and _height_at(41, 32) == 4.0,
			"Copy preserves its loaded peak and extends the loaded border over the nonresident source")
	_check(history.undo() and terrain.get_heights() == before, "Undo restores a copied region with unloaded source samples")


func _test_copy_between_loaded_borders() -> void:
	var draw := editor.find_child("TerrainRegionDrawBounds", true, false) as Button
	var copy := editor.find_child("TerrainCopyRegion", true, false) as Button
	var paste := editor.find_child("TerrainApplyRegion", true, false) as Button
	var snap := editor.find_child("TerrainRegionGizmoSnap", true, false) as OptionButton
	var scale_x := editor.find_child("TerrainRegionScaleX", true, false) as SpinBox
	if not _check(draw != null and copy != null and paste != null and snap != null and scale_x != null, "Find the loaded-border transfer controls"):
		return
	var before := terrain.get_heights()
	var regional_weights := Image.create_empty(SAMPLE_WIDTH, QUADS + 1, false, Image.FORMAT_R8)
	for z in QUADS + 1:
		for x in SAMPLE_WIDTH:
			before[z * SAMPLE_WIDTH + x] = 2.0 if x <= QUADS else (10.0 if x >= 2 * QUADS else 99.0)
			regional_weights.set_pixel(x, z, Color(0.75 if x <= QUADS else (0.25 if x >= 2 * QUADS else 1.0), 0.0, 0.0))
	terrain.set_heights(before)
	_check(terrain.set_paint_target_image(&"layer_1", regional_weights), "Place known paint values on both borders and in the unavailable interior")
	var paint_before := terrain.get_paint_weights()
	await _frames(3)
	_draw_region_bounds(draw, Vector3(55, 2, 24), Vector3(135, 10, 40))
	copy.pressed.emit()
	_check(not paste.disabled, "A copy spanning two registered borders retains a valid height cache")
	_choose_item(snap, "Texel")
	_move_region_gizmo(Vector3(95, -1, 32), Vector3(35, -1, 32))
	scale_x.value = 0.5
	paste.pressed.emit()
	var first := _height_at(34, 32)
	var last := _height_at(40, 32)
	var expected_rise := 6.0 * 8.0 / (0.5 * QUADS)
	_check(first > 2.0 and first < 6.0 and last > 6.0 and last < 10.0
			and absf(last - first - expected_rise) <= 2.0 / 128.0,
			"Copy interpolates the packed height at the expected slope between opposite loaded borders")
	_check(terrain.get_paint_target_image(&"layer_1").get_pixel(37, 32).r == 0.0,
			"All Targets Copy supplies zero for unavailable weight samples")
	_check(history.undo() and terrain.get_heights() == before and terrain.get_paint_weights() == paint_before,
			"Undo restores the finite two-border height and weight transfer")
	_choose_item(snap, "None")


func _test_mirror_over_gap() -> void:
	var tools := editor.find_child("TerrainMoreSculptTools", true, false) as OptionButton
	var reset := editor.find_child("TerrainCancelRegion", true, false) as Button
	var apply := editor.find_child("TerrainApplyRegion", true, false) as Button
	if not _check(tools != null and reset != null and apply != null and _choose_item(tools, "Mirror"), "Find native Mirror controls"):
		return
	var before := terrain.get_heights()
	before.fill(0.0)
	before[26 * SAMPLE_WIDTH + 48] = 9.0
	before[26 * SAMPLE_WIDTH + 64] = 111.0
	before[26 * SAMPLE_WIDTH + 109] = 6.0
	var weight := Image.create_empty(SAMPLE_WIDTH, QUADS + 1, false, Image.FORMAT_R8)
	for z in QUADS + 1:
		before[z * SAMPLE_WIDTH + QUADS] = 5.0
		weight.set_pixel(QUADS, z, Color(0.6, 0.0, 0.0))
		weight.set_pixel(QUADS + 1, z, Color.RED)
	terrain.set_heights(before)
	_check(terrain.set_paint_target_image(&"layer_1", weight), "Set the finite Mirror border weight")
	var weight_before := terrain.get_paint_weights()
	reset.pressed.emit()
	apply.pressed.emit()
	_check(_height_at(142, 26) == 9.0 and _height_at(109, 26) == 6.0, "Mirror writes the loaded east destination and preserves the unloaded interior")
	_check(_height_at(126, 26) == 5.0 and absf(terrain.get_paint_target_image(&"layer_1").get_pixel(126, 26).r - 0.6) < 1.0 / 255.0,
			"Mirror extrapolates height and single-layer paint from the registered source border")
	_check(history.undo() and terrain.get_heights() == before and terrain.get_paint_weights() == weight_before,
			"Mirror Undo restores the loaded destination height and paint")

	terrain.set_cell_preview_visible(EAST, false)
	before[26 * SAMPLE_WIDTH + 12] = 4.0
	terrain.set_heights(before)
	await _frames(3)
	reset.pressed.emit()
	apply.pressed.emit()
	_check(_height_at(52, 26) == 4.0 and _height_at(142, 26) == 0.0,
			"Center Mirror uses only the actually loaded extent")
	_check(history.undo() and terrain.get_heights() == before, "Recentered Mirror Undo preserves hidden and loaded data")


func _find_button(parent: Node, title: String) -> Button:
	if parent != null:
		for child in parent.get_children():
			if child is Button and child.text == title:
				return child
	return null
