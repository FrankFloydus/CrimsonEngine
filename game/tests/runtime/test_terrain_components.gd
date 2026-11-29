extends RefCounted

const CELLS := Vector2i(2, 2)
const SEGMENTS := 64


func run(tests) -> void:
	for mask: int in range(16):
		tests.run_case("component occupancy pattern %d" % mask, _test_occupancy.bind(tests, mask))
	tests.run_case("border samples stay editable next to a missing component", _test_brush_at_gap.bind(tests))
	tests.run_case("selection is unique and stays outside scene data", _test_selection.bind(tests))


func _make_terrain(tests) -> CrimsonTerrain:
	var terrain := CrimsonTerrain.new()
	terrain.water_enabled = false
	terrain.show_terrain_overview = false
	terrain.sculpt_resolution = SEGMENTS
	tests.check(terrain.create_flat(CELLS, SEGMENTS, SEGMENTS), "fixture allocates four components")
	tests.root.add_child(terrain)
	return terrain


func _test_occupancy(tests, mask: int) -> void:
	var terrain := _make_terrain(tests)
	var inactive: Array[Vector2i] = []
	for index: int in 4:
		var cell := Vector2i(index % 2, index >> 1)
		if mask & (1 << index):
			inactive.append(cell)
	terrain.set_inactive_terrain_components(inactive)
	for index: int in 4:
		var cell := Vector2i(index % 2, index >> 1)
		var removed: bool = inactive.has(cell)
		tests.check(terrain.has_terrain_component(cell) != removed, "occupancy matches the authored layout")
		tests.check(terrain.is_height_quad_hidden(cell * SEGMENTS + Vector2i(21, 27)) == removed, "removed component has no surface triangles")
		tests.check(terrain.is_height_quad_hidden(cell * SEGMENTS + Vector2i(63, 63)) == removed, "occupancy covers the last quad without affecting neighbors")
	var packed := PackedScene.new()
	tests.check(packed.pack(terrain) == OK, "native component occupancy can be packed")
	var restored := packed.instantiate() as CrimsonTerrain
	tests.check(restored != null, "terrain scene instantiates")
	if restored != null:
		tests.check(restored.get_inactive_terrain_components() == terrain.get_inactive_terrain_components(), "scene serialization preserves the occupancy map")
		restored.free()
	terrain.free()


func _test_brush_at_gap(tests) -> void:
	var terrain := _make_terrain(tests)
	terrain.set_inactive_terrain_components([Vector2i(1, 0)])
	var initial := terrain.get_heights()
	terrain.begin_height_stroke()
	terrain.apply_height_brush_with_falloff(Vector3(64.0, 0.0, 21.0), 4, 0.5, 0)
	var painted := terrain.get_heights()
	var stride := SEGMENTS * 2 + 1
	tests.check(painted[21 * stride + 64] > 0.0, "a sample shared with an occupied component can change")
	tests.check(painted[21 * stride + 65] == initial[21 * stride + 65], "a sample entirely inside the gap stays unchanged")
	var undo := terrain.finish_height_stroke()
	terrain.apply_height_patch(undo.before)
	tests.check(terrain.get_heights() == initial, "undo restores all shared and untouched samples")
	terrain.free()


func _test_selection(tests) -> void:
	var terrain := _make_terrain(tests)
	terrain.set_inactive_terrain_components([Vector2i(1, 0)])
	terrain.set_selected_terrain_components([Vector2i.ZERO, Vector2i.ZERO, Vector2i(1, 0), Vector2i(3, 0), Vector2i.ONE])
	tests.check(terrain.get_selected_terrain_components() == [Vector2i.ZERO, Vector2i.ONE], "duplicate, absent and out-of-range selections are discarded")
	var packed := PackedScene.new()
	tests.check(packed.pack(terrain) == OK, "selection fixture packs")
	var restored := packed.instantiate() as CrimsonTerrain
	tests.check(restored != null and restored.get_selected_terrain_components().is_empty(), "selection does not persist as authored scene data")
	if restored != null:
		restored.free()
	terrain.free()
