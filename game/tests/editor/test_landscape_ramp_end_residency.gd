extends "test_landscape_ramp_viewport.gd"

const QUADS := 63
const WORLD_GRID := Vector2i(4, 4)
const WIDTH := WORLD_GRID.x * QUADS + 1
const MIXED := Vector2(140.25, 150.75)
const MISSING := Vector2i(2, 2)
const NORTH_WEST := Vector2i(1, 1)
const NORTH_EAST := Vector2i(3, 1)
const SOUTH_WEST := Vector2i(1, 3)
const SOUTH_EAST := Vector2i(3, 3)


func _make_scene() -> String:
	var scene := Node3D.new()
	scene.name = "RampEndResidencyFixture"
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = "res://ramp-end-residency-data"
	ground.sculpt_resolution = QUADS
	ground.show_terrain_overview = true
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var created := ground.create_flat(WORLD_GRID, QUADS, QUADS) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := "res://ramp-end-residency.tscn"
	return path if created and ResourceSaver.save(packed, path) == OK else ""


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var palette := editor.find_child("TerrainSculptTools", true, false)
	var width := editor.find_child("TerrainRampWidth", true, false) as SpinBox
	var apply := editor.find_child("TerrainApplyRamp", true, false) as Button
	var ramp: Button
	if palette != null:
		for tool in palette.get_children():
			if tool is Button and tool.text == "Ramp":
				ramp = tool
				break
	if not _check(ramp != null and width != null and apply != null, "Find native Ramp controls."):
		quit(1)
		return

	var seed := terrain.get_heights()
	seed.fill(9.0)
	for encoded in [Vector3i(126, 126, 33331), Vector3i(189, 126, 36004), Vector3i(126, 189, 32000), Vector3i(189, 189, 34567)]:
		seed[encoded.y * WIDTH + encoded.x] = (float(encoded.z) - 32768.0) / 128.0
	terrain.set_heights(seed)
	ramp.pressed.emit()
	width.value = 1.0
	await _frames(8)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 420
	camera.global_position = Vector3(230, 220, 290)
	camera.look_at(Vector3(138, 0, 124))

	_probe("Loaded quad", MIXED, [], 9.0, 9.0)
	_probe("Unloaded quad with cardinal neighbors only", MIXED, [MISSING, NORTH_WEST, NORTH_EAST, SOUTH_WEST, SOUTH_EAST], 9.0, -256.0)
	_probe("Unloaded quad with only a north-west donor", MIXED, [MISSING, NORTH_EAST, SOUTH_WEST, SOUTH_EAST], 9.0, 4.3984375)
	_probe("Unloaded quad with all four distinct diagonal donors", MIXED, [MISSING], 9.0, 4.953125)
	_probe("Unloaded quad with north-west and south-east precedence", MIXED, [MISSING, NORTH_EAST, SOUTH_WEST], 9.0, 5.249511719)
	_probe("Unloaded quad with north-east and south-west precedence", MIXED, [MISSING, NORTH_WEST, SOUTH_EAST], 9.0, 15.769042969)
	_probe("Unloaded quad with north-west and north-east precedence", MIXED, [MISSING, SOUTH_WEST, SOUTH_EAST], 9.0, 9.12109375)
	_probe("Last interior quad", Vector2(251.75, 23.25), [], 9.0, 9.0)
	_probe("Just beyond the far edge with only a cardinal neighbor", Vector2(252.25, 23.25), [NORTH_EAST], 9.0, -256.0)
	_probe("Just beyond the far edge with a diagonal donor", Vector2(252.25, 23.25), [], 9.0, 9.0)
	_probe("Just beyond the near edge", Vector2(-0.25, 23.25), [], 9.0, 9.0)
	_probe("Well outside the terrain", Vector2(320.25, 320.75), [], 9.0, -256.0)
	_check(terrain.get_heights() == seed, "Ramp End does not change the authored terrain.")

	var layer := terrain.add_height_edit_layer("Ramp composed snap", 0)
	var state := terrain.get_height_edit_layer_state()
	var records: Array = state["layers"]
	var imported := PackedFloat32Array()
	imported.resize(seed.size())
	imported.fill(4.0)
	records.back()["imported"] = imported
	records.back()["alpha"] = 0.5
	if _check(layer > 0 and terrain.set_height_edit_layer_state(state), "Seed a half-alpha active layer over a distinct base."):
		_probe("Snap uses the composed surface outside a height editing scope", MIXED, [], 11.0, 11.0)
	print("RAMP END RESIDENCY assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _probe(label: String, target: Vector2, unavailable: Array[Vector2i], base: float, expected: float) -> void:
	for cell in unavailable:
		terrain.set_cell_preview_visible(cell, false)
	_key(KEY_ESCAPE)
	var start := Vector3(9, base, 30)
	var endpoint := Vector3(80, base, 50)
	_drag(camera.unproject_position(start), camera.unproject_position(endpoint))
	_translate(endpoint, Vector3.UP * 8.0, _gizmo_axis(endpoint, Vector3.UP) * 0.72)
	endpoint.y += 8.0
	var offset := Vector3(target.x - endpoint.x, 0.0, target.y - endpoint.z)
	var plane := (_gizmo_axis(endpoint, Vector3.RIGHT) + _gizmo_axis(endpoint, Vector3.BACK)) * 0.37
	_translate(endpoint, offset, plane)

	var preview := terrain.get_node_or_null("TerrainSculptPathPreview") as MeshInstance3D
	if _check(preview != null and preview.visible and preview.mesh.get_surface_count() == 1, "%s has an actual Ramp preview." % label):
		var bounds := preview.mesh.get_aabb()
		_check(absf(bounds.end.y - endpoint.y) < 0.01 and absf(bounds.end.x - maxf(start.x, target.x)) < 0.02
				and absf(bounds.end.z - maxf(start.z, target.y)) < 0.02,
				"%s translated the selected endpoint before snap. Preview bounds %s." % [label, bounds])
		var before_action := history.get_current_action()
		_key(KEY_END)
		bounds = preview.mesh.get_aabb()
		_check(absf(bounds.position.y - minf(base, expected)) < 0.012 and absf(bounds.end.y - maxf(base, expected)) < 0.012
				and history.get_current_action() == before_action, "%s snapped to %.6f without terrain Undo. Bounds y=(%.6f, %.6f)." % [label, expected, bounds.position.y, bounds.end.y])
	for cell in unavailable:
		terrain.set_cell_preview_visible(cell, true)
