extends "test_landscape_region_viewport.gd"

const QUADS := 63
const GRID := Vector2i(6, 4)
const WIDTH := GRID.x * QUADS + 1
const DEPTH := GRID.y * QUADS + 1
const ANCHOR := Vector2i(0, 3)
const SOURCE := Vector2i(3, 3)
const DESTINATION := Vector2i(5, 0)
const OUTSIDE_DIAGONAL := Vector2i(1, 1)


func _make_scene() -> String:
	var scene := Node3D.new()
	scene.name = "SecondPassMirrorFixture"
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = "res://mirror-second-pass-data"
	ground.sculpt_resolution = QUADS
	ground.show_terrain_overview = true
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var prepared := ground.create_flat(GRID, QUADS, QUADS) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := "res://mirror-second-pass.tscn"
	return path if prepared and ResourceSaver.save(packed, path) == OK else ""


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var tools := editor.find_child("TerrainMoreSculptTools", true, false) as OptionButton
	var apply := editor.find_child("TerrainApplyRegion", true, false) as Button
	if not _check(tools != null and apply != null and _choose_item(tools, "Mirror"), "Find the native Mirror workspace"):
		quit(1)
		return

	var before := terrain.get_heights()
	var paint := Image.create_empty(WIDTH, DEPTH, false, Image.FORMAT_R8)
	for cell in [ANCHOR, SOURCE, DESTINATION]:
		for z in range(cell.y * QUADS, (cell.y + 1) * QUADS + 1):
			for x in range(cell.x * QUADS, (cell.x + 1) * QUADS + 1):
				before[z * WIDTH + x] = 7.0 if cell == SOURCE else (20.0 if cell == ANCHOR else 1.0)
				if cell == SOURCE:
					paint.set_pixel(x, z, Color(0.6, 0.0, 0.0))
	before[20 * WIDTH + 178] = 41.0
	paint.set_pixel(178, 20, Color.RED)
	terrain.set_heights(before)
	_check(terrain.set_paint_target_image(&"layer_1", paint), "Author distinct loaded anchors and an unavailable source sample")
	var paint_before := terrain.get_paint_weights()
	for z in GRID.y:
		for x in GRID.x:
			var cell := Vector2i(x, z)
			terrain.set_cell_preview_visible(cell, cell in [ANCHOR, SOURCE, DESTINATION])
	await _frames(4)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 380
	camera.global_position = Vector3(192, 410, 500)
	camera.look_at(Vector3(189, 0, 126), Vector3.FORWARD)

	# The off-center X plane leaves the west anchor outside the sampled range.
	# The destination at (362, 20) reflects into cell (2, 0). The real source
	# at (3, 3) seeds cell (3, 0), which the second pass can use to fill (2, 0).
	var pivot := Vector3(189, 10, 126)
	_translate(pivot, Vector3.RIGHT * 81.0, _gizmo_axis(pivot, Vector3.RIGHT) * 0.72)
	var action := history.get_current_action()
	apply.pressed.emit()
	var after := terrain.get_heights()
	_check(after[20 * WIDTH + 362] == 7.0 and after[22 * WIDTH + 365] == 7.0,
			"Mirror reaches across multiple missing rows through a synthesized second-pass source")
	_check(absf(terrain.get_paint_target_image(&"layer_1").get_pixel(362, 20).r - 0.6) < 1.0 / 255.0,
			"Mirror uses the same second-pass geometry for packed single-layer paint")
	_check(after[20 * WIDTH + 178] == 41.0 and after[20 * WIDTH + 310] == 0.0,
			"Second-pass propagation leaves every unavailable destination untouched")
	_check(history.get_current_action() == action + 1 and history.undo()
			and terrain.get_heights() == before and terrain.get_paint_weights() == paint_before,
			"One undo restores the sparse mirror height and paint")

	await _test_outside_diagonal(apply, before, paint)
	print("LANDSCAPE_REGION_SECOND_PASS assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)

func _test_outside_diagonal(apply: Button, original: PackedFloat32Array, paint: Image) -> void:
	var before := original.duplicate()
	# The mirror source request begins at x=162. This component ends at
	# x=126, but its upper-right corner is shared with the missing (2, 0).
	for z in range(QUADS, 2 * QUADS + 1):
		for x in range(QUADS, 2 * QUADS + 1):
			before[z * WIDTH + x] = 11.0
			paint.set_pixel(x, z, Color(0.25, 0.0, 0.0))
	terrain.set_heights(before)
	_check(terrain.set_paint_target_image(&"layer_1", paint), "Set the packed weight of the diagonal component outside the request")
	terrain.set_cell_preview_visible(OUTSIDE_DIAGONAL, true)
	await _frames(3)
	var paint_before := terrain.get_paint_weights()
	var action := history.get_current_action()
	apply.pressed.emit()
	var after := terrain.get_heights()
	_check(after[20 * WIDTH + 362] == 11.0 and after[22 * WIDTH + 365] == 11.0,
			"A registered corner outside the requested rectangle seeds the otherwise missing source")
	_check(absf(terrain.get_paint_target_image(&"layer_1").get_pixel(362, 20).r - 0.25) < 1.0 / 255.0,
			"Single-layer paint uses the same out-of-request diagonal corner")
	_check(after[20 * WIDTH + 178] == 41.0 and after[20 * WIDTH + 310] == 0.0 and after[63 * WIDTH + 126] == 11.0,
			"Reading the diagonal corner changes only loaded destinations")
	_check(history.get_current_action() == action + 1 and history.undo()
			and terrain.get_heights() == before and terrain.get_paint_weights() == paint_before,
			"Undo restores the mirror that used the out-of-request source")
