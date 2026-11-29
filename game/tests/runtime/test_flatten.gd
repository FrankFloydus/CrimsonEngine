extends RefCounted

const SIZE := 65
const CENTER := Vector3(32, 0, 32)
const RADIUS := 4.0


func run(tests) -> void:
	var terrain := CrimsonTerrain.new()
	terrain.water_enabled = false
	terrain.sculpt_resolution = 64
	tests.root.add_child(terrain)
	var created := terrain.create_flat(Vector2i.ONE, 64, 64)
	tests.run_case("Flatten runtime fixture", func():
		tests.check(created and terrain.get_heights().size() == SIZE * SIZE, "one-metre height samples")
	)
	if created:
		tests.run_case("Flatten script strength and world height", _test_world_target.bind(tests, terrain))
		tests.run_case("Flatten script directional filters", _test_directional.bind(tests, terrain))
		tests.run_case("Flatten script slope, mask and stroke patches", _test_slope_and_patch.bind(tests, terrain))
		tests.run_case("Flatten script terrace and interval modes", _test_steps.bind(tests, terrain))
	terrain.free()


func _fill(terrain: CrimsonTerrain, height: float) -> PackedFloat32Array:
	var data := terrain.get_heights()
	data.fill(height)
	terrain.set_heights(data)
	return data


func _height(terrain: CrimsonTerrain, x: int = 32, z: int = 32) -> float:
	return terrain.get_heights()[z * SIZE + x]


func _test_world_target(tests, terrain: CrimsonTerrain) -> void:
	_fill(terrain, 0.0)
	terrain.position.y = 18.0
	var hit := CENTER + terrain.position
	terrain.flatten_height_brush(hit, RADIUS, 2.125, 22.125)
	tests.check(_height(terrain) == 2.125, "basic script brush amount is measured in metres")
	tests.check(_height(terrain, 36) == 0.0, "linear falloff preserves the brush boundary")
	terrain.flatten_height_brush_with_falloff(hit, RADIUS, 10.0, 22.005, 0.0)
	tests.check(is_equal_approx(_height(terrain), 4.005), "target uses world Y and preserves fractional script height precision")
	tests.check(is_equal_approx(_height(terrain, 33), 4.005), "zero falloff applies full strength across the interior")
	terrain.position.y = 0.0


func _test_directional(tests, terrain: CrimsonTerrain) -> void:
	var flat := _fill(terrain, 6.0)
	terrain.begin_height_stroke()
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 1.25, 5.0, 0.5, 1, 1.0, 0.0)
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 1.25, 7.0, 0.5, 2, 1.0, 0.0)
	var patch := terrain.finish_height_stroke()
	tests.check(terrain.get_heights() == flat and patch["before"].is_empty(), "rejected Raise Only and Lower Only strokes create no patch")
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 1.25, 9.0, 0.5, 1, 1.0, 0.0)
	tests.check(_height(terrain) == 7.25, "Raise Only moves toward the higher target")
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 1.25, 2.0, 0.5, 2, 1.0, 0.0)
	tests.check(_height(terrain) == 6.0, "Lower Only moves toward the lower target")


func _test_slope_and_patch(tests, terrain: CrimsonTerrain) -> void:
	var original := _fill(terrain, 0.0)
	terrain.set_height_region_mask(Rect2(30, 30, 3, 4), false)
	terrain.set_height_region_mask_enabled(true)
	terrain.begin_height_stroke()
	var normal := Vector3(-0.5, 1.0, 0.0).normalized()
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 10.0, 2.0, 0.0, 0, 1.0, 0.0, normal, Vector2(30, 32))
	var patch := terrain.finish_height_stroke()
	tests.check(_height(terrain) == 3.0 and _height(terrain, 31) == 2.5, "sloped target uses the supplied world reference position")
	tests.check(_height(terrain, 34) == 0.0, "advanced brush preserves samples excluded by the edit mask")
	var result := terrain.get_heights()
	terrain.apply_height_patch(patch["before"])
	tests.check(terrain.get_heights() == original, "before patch restores all heights")
	terrain.apply_height_patch(patch["after"])
	tests.check(terrain.get_heights() == result, "after patch restores the edited heights")
	terrain.clear_height_region_mask()


func _test_steps(tests, terrain: CrimsonTerrain) -> void:
	_fill(terrain, -2.5)
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 10.0, 0.0, 0.0, 3, 4.0, 0.5)
	tests.check(_height(terrain) == -3.375, "negative height terraces preserve the legacy relative transition")
	_fill(terrain, 7.0)
	terrain.flatten_height_brush_advanced(CENTER, RADIUS, 10.0, 5.0, 0.0, 4, 4.0, 0.0)
	tests.check(_height(terrain) == 4.0, "interval mode rounds the target to the nearest world step")
