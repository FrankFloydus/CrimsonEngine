extends SceneTree

# Run in a temporary project named Crimson Landscape Editor Test.
const GRID_SIZE := 65
const REGION := Rect2(8, 8, 8, 8)

var checks := 0
var failures := 0


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	if ProjectSettings.get_setting("application/config/name") != "Crimson Landscape Editor Test":
		printerr("Run the terrain transfer fixture in a temporary Crimson Landscape Editor Test project.")
		quit(1)
		return
	var terrain := CrimsonTerrain.new()
	root.add_child(terrain)
	if not terrain.create_flat(Vector2i.ONE, 64, 64):
		printerr("Could not create the terrain transfer fixture.")
		quit(1)
		return
	terrain.set_sculpt_resolution(64)
	_test_copy_and_paste(terrain)
	_test_gizmo_feather(terrain)
	_test_mirror(terrain)
	_test_mirror_directions(terrain)
	_test_editor_ramp(terrain)
	_test_legacy_ramp(terrain)
	terrain.free()
	print("Terrain transfer assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)


func _expect(condition: bool, message: String) -> void:
	checks += 1
	if not condition:
		failures += 1
		printerr(message)


func _sample(terrain: CrimsonTerrain, x: int, z: int) -> float:
	return terrain.get_heights()[z * GRID_SIZE + x]


func _test_copy_and_paste(terrain: CrimsonTerrain) -> void:
	var original := terrain.get_heights()
	var seeded := original.duplicate()
	seeded.fill(2.005)
	terrain.set_heights(seeded)
	terrain.set_height_region_mask(Rect2(10, 10, 4, 4), true)
	terrain.set_height_region_mask_enabled(true)
	var clipboard := terrain.copy_height_region(REGION)
	var coverage: PackedFloat32Array = clipboard.get("coverage", PackedFloat32Array())
	_expect(coverage.size() == 81, "Copy must retain per-sample selection coverage.")
	if coverage.size() == 81:
		_expect(coverage[0] == 0.0, "Copy excludes source samples outside the rectangle regardless of Invert Mask.")
		_expect(coverage[4 * 9 + 4] == 1.0, "Copy retains source samples inside the rectangle regardless of Invert Mask.")

	terrain.set_heights(original)
	terrain.set_height_region_mask(Rect2(30, 30, 2, 4), false)
	terrain.begin_height_stroke(true)
	_expect(terrain.paste_height_region(Vector3(32, 0, 32), clipboard), "Gizmo paste should modify the selected overlap.")
	var patch := terrain.finish_height_stroke()
	_expect(_sample(terrain, 31, 32) == 2.0078125, "Editor paste must round its target to packed Landscape height samples.")
	_expect(_sample(terrain, 33, 32) == 0.0, "Gizmo paste must honor the destination mask.")
	_expect(_sample(terrain, 28, 28) == 0.0, "Unselected clipboard samples must leave terrain untouched.")

	terrain.apply_height_patch(patch["before"])
	_expect(terrain.get_heights() == original, "Gizmo paste undo must restore the original height field.")
	terrain.apply_height_patch(patch["after"])
	_expect(_sample(terrain, 31, 32) == 2.0078125, "Gizmo paste redo must restore the height patch.")
	terrain.apply_height_patch(patch["before"])

	terrain.clear_height_region_mask()
	terrain.begin_height_stroke(true)
	_expect(not terrain.paste_height_region(Vector3(32, 0, 32), clipboard, 1.0, 0.0, 0.0, 2), "Lower-only paste must skip source samples above the destination.")
	_expect(terrain.finish_height_stroke()["before"].is_empty(), "A rejected paste must produce no undo patch.")


func _fine_paint_at(terrain: CrimsonTerrain, x: int, z: int) -> int:
	# The test fixture has eight fine paint samples per meter and three overlay channels.
	const SAMPLES_PER_METRE := 8
	const BLOCK_SIDE := 64
	const CHANNELS := 3
	var sample := Vector2i(x, z) * SAMPLES_PER_METRE
	var blocks: Dictionary = terrain.get_paint_weights().get("fine", {})
	var block: PackedByteArray = blocks.get(sample / BLOCK_SIDE, PackedByteArray())
	var local := sample % BLOCK_SIDE
	var offset := (local.y * BLOCK_SIDE + local.x) * CHANNELS
	return block[offset] if offset < block.size() else 0


func _test_gizmo_feather(terrain: CrimsonTerrain) -> void:
	var blank := terrain.get_heights()
	var source := blank.duplicate()
	source.fill(8.0)
	terrain.set_heights(source)
	terrain.apply_paint_brush(Vector3(12, 8, 12), 9.0, 1.0, 0.0, 1.0, 1)
	_expect(_fine_paint_at(terrain, 15, 15) == 255, "The feather fixture must have full paint at the source corner.")
	var clip := terrain.copy_height_region(REGION, true)
	var rectangle := terrain.copy_height_region(Rect2(8, 10, 8, 4))
	terrain.set_heights(blank)
	terrain.set_paint_weights({})

	terrain.begin_height_stroke(true)
	_expect(terrain.paste_height_region(Vector3(32, 0, 32), clip, 1.0, 0.0, 2.0, 0, true), "Feathered Gizmo paste should place height and paint.")
	var patch := terrain.finish_height_stroke()
	_expect(_sample(terrain, 32, 32) == 8.0 and _sample(terrain, 35, 32) == 4.0, "Gizmo paste keeps full coverage at the center and half coverage through an axis edge.")
	_expect(_sample(terrain, 35, 35) == 0.0390625, "Gizmo paste combines both falloff axes before smoothing a corner.")
	_expect(_fine_paint_at(terrain, 35, 32) == 128 and _fine_paint_at(terrain, 35, 35) == 1, "Paint uses the same axis and corner taper as height.")
	terrain.apply_height_patch(patch["before"])
	terrain.set_paint_weights({})

	terrain.begin_height_stroke(true)
	terrain.paste_height_region(Vector3(32, 0, 32), rectangle, 1.0, 90.0, 2.0)
	patch = terrain.finish_height_stroke()
	_expect(_sample(terrain, 33, 32) == 8.0 and _sample(terrain, 32, 35) == 4.0, "Gizmo coverage follows the rotated, non-square footprint.")
	terrain.apply_height_patch(patch["before"])

	terrain.begin_height_stroke()
	terrain.paste_height_region(Vector3(32, 0, 32), clip, 1.0, 0.0, 2.0)
	patch = terrain.finish_height_stroke()
	_expect(_sample(terrain, 35, 35) == 4.0, "Programmatic paste retains its original nearest-edge feather.")
	terrain.apply_height_patch(patch["before"])


func _test_mirror(terrain: CrimsonTerrain) -> void:
	var heights := terrain.get_heights()
	heights[12 * GRID_SIZE + 10] = 2.005
	heights[12 * GRID_SIZE + 11] = 4.0
	terrain.set_heights(heights)
	terrain.apply_paint_brush(Vector3(10, 2.005, 12), 1.0, 1.0, 0.5, 1.0, 1)
	var paint_before := terrain.get_paint_weights()
	_expect(not paint_before.is_empty(), "Mirror paint fixture must contain authored weights.")
	terrain.set_height_region_mask(Rect2(1, 1, 2, 2), false)
	terrain.set_height_region_mask_enabled(true)
	terrain.begin_height_stroke(true)
	_expect(terrain.mirror_height_region(REGION, 0, 1, true), "Mirror must ignore the active selection mask.")
	var patch := terrain.finish_height_stroke()
	_expect(_sample(terrain, 14, 12) == 2.0078125, "Mirror must copy encoded source heights outside the blend seam.")
	_expect(_sample(terrain, 13, 12) == 3.4140625, "Mirror must use cosine weight and truncate the packed height at the seam.")
	_expect(_sample(terrain, 11, 12) == 3.4140625, "Mirror must blend both sides symmetrically.")
	_expect(terrain.get_paint_weights() != paint_before, "Mirror must copy paint across the selected axis beyond the active mask.")
	terrain.apply_height_patch(patch["before"])
	terrain.set_paint_weights(paint_before)
	_expect(terrain.get_heights() == heights, "Mirror undo must restore the existing height field.")
	terrain.clear_height_region_mask()


func _test_mirror_directions(terrain: CrimsonTerrain) -> void:
	for direction in range(8):
		var heights := terrain.get_heights()
		heights.fill(0.0)
		var source := Vector2i(10, 10)
		var destination := source
		var axis := 1 if (direction & 2) != 0 else 0
		var forward := (direction & 1) == 0
		source[axis] = 9 if forward else 15
		destination[axis] = 15 if forward else 9
		if direction >= 4:
			destination[1 - axis] = 14
		heights[source.y * GRID_SIZE + source.x] = 7.5
		terrain.set_heights(heights)
		terrain.begin_height_stroke(true)
		_expect(terrain.mirror_height_region(REGION, direction), "Mirror direction %d must change the destination." % direction)
		terrain.finish_height_stroke()
		_expect(_sample(terrain, destination.x, destination.y) == 7.5, "Mirror direction %d must reflect across the selected axis and rotate when requested." % direction)


func _test_editor_ramp(terrain: CrimsonTerrain) -> void:
	var heights := terrain.get_heights()
	heights.fill(0.0)
	terrain.set_heights(heights)
	terrain.set_height_region_mask(Rect2(1, 1, 2, 2), false)
	terrain.set_height_region_mask_enabled(true)
	terrain.begin_height_stroke(true)
	terrain.apply_height_ramp(Vector3(16, 2.005, 20), Vector3(32, 2.005, 20), 8.0, 0.5, 1.0)
	var patch := terrain.finish_height_stroke()
	_expect(_sample(terrain, 16, 20) == 2.0, "Editor Ramp must include the first edge and truncate the interpolated packed height.")
	_expect(_sample(terrain, 24, 17) == 1.0, "Editor Ramp shoulders must blend by cosine.")
	_expect(_sample(terrain, 24, 18) == 2.0, "Editor Ramp's inner band must apply the full height beyond the selection mask.")
	_expect(_sample(terrain, 15, 20) == 0.0, "Editor Ramp must leave terrain before its endpoints unchanged.")
	_expect(_sample(terrain, 32, 20) == 0.0, "Editor Ramp must leave its raster's last edge unchanged.")
	terrain.apply_height_patch(patch["before"])
	_expect(terrain.get_heights() == heights, "Editor Ramp undo must restore the original terrain.")
	terrain.apply_height_patch(patch["after"])
	_expect(_sample(terrain, 24, 17) == 1.0, "Editor Ramp redo must restore the blended shoulder.")


func _test_legacy_ramp(terrain: CrimsonTerrain) -> void:
	var heights := terrain.get_heights()
	heights.fill(0.0)
	terrain.set_heights(heights)
	terrain.set_height_region_mask(Rect2(20, 17, 10, 6), false)
	terrain.set_height_region_mask_enabled(true)
	terrain.begin_height_stroke()
	terrain.apply_height_ramp(Vector3(16, 2.005, 20), Vector3(32, 2.005, 20), 8.0, 0.4, 1.0)
	var patch := terrain.finish_height_stroke()
	_expect(is_equal_approx(_sample(terrain, 24, 20), 2.005), "The script ramp must keep its original float height precision.")
	_expect(_sample(terrain, 18, 20) == 0.0, "The script ramp must continue honoring its mask.")
	terrain.apply_height_patch(patch["before"])
	_expect(terrain.get_heights() == heights, "Ramp undo must restore the original height field.")
