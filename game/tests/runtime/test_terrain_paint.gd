extends RefCounted

const TILE_SIZE := 125
const PAINT_INTERVALS := 512
const BLOCK_SIDE := 64
const PAINT_CHANNELS := 3


func run(tests) -> void:
	for resolution in [64, 128, 256]:
		for radius in [0.05, 0.6, 3.0]:
			tests.run_case("Paint coverage and height independence at %d samples, %s m radius" % [resolution, radius],
					paint_coverage.bind(tests, resolution, radius))
		tests.run_case("Visibility cut and restore across tile boundaries at %d samples" % resolution,
				visibility_cut_restore.bind(tests, resolution))
		tests.run_case("Visibility mask compatibility on a transformed terrain at %d samples" % resolution,
				visibility_region_mask.bind(tests, resolution))
	tests.run_case("Hard Paint retains full weight to the brush edge", paint_edge_response.bind(tests, 0.0, [77, 77, 77, 77, 0]))
	tests.run_case("A 25% Paint falloff feathers only the outer quarter", paint_edge_response.bind(tests, 0.25, [77, 77, 38, 0, 0]))
	tests.run_case("A 50% Paint falloff preserves its distinct core and skirt", paint_edge_response.bind(tests, 0.5, [77, 38, 12, 0, 0]))
	tests.run_case("A 100% Paint falloff feathers from the center", paint_edge_response.bind(tests, 1.0, [38, 12, 3, 0, 0]))
	tests.run_case("Paint targets obey their byte range and preserve nonnegative base coverage", layer_weight_ceiling.bind(tests))
	tests.run_case("New fine Paint retains existing coarse data and restores exact snapshots", legacy_paint.bind(tests))
	tests.run_case("Terrain-dependent paint rules use height, slope and opacity", region_paint_rules.bind(tests))
	tests.run_case("Weighted Region Selection interpolates and restores its complete state", region_selection_state.bind(tests))
	tests.run_case("Region Selection confines, inverts, and bypasses sculpt edits", region_selection_sculpt.bind(tests))


func new_terrain(tests, resolution: int, cells: Vector2i = Vector2i.ONE) -> CrimsonTerrain:
	var terrain := CrimsonTerrain.new()
	terrain.water_enabled = false
	tests.root.add_child(terrain)
	tests.check(terrain.create_flat(cells, TILE_SIZE, resolution), "Create a fresh flat terrain")
	return terrain


func point_from_sample(sample: Vector2i) -> Vector3:
	var position := Vector2(sample) * (float(TILE_SIZE) / PAINT_INTERVALS)
	return Vector3(position.x, 0, position.y)


func block_channels(blocks: Dictionary, sample: Vector2i) -> Vector3i:
	var block: PackedByteArray = blocks.get(sample / BLOCK_SIDE, PackedByteArray())
	if block.is_empty():
		return Vector3i.ZERO
	var local := sample % BLOCK_SIDE
	var offset := (local.y * BLOCK_SIDE + local.x) * PAINT_CHANNELS
	return Vector3i(block[offset], block[offset + 1], block[offset + 2])


func paint_channels(terrain: CrimsonTerrain, sample: Vector2i) -> Vector3i:
	return block_channels(terrain.get_paint_weights().get(&"fine", {}), sample)


func paint_coverage(tests, resolution: int, radius: float) -> void:
	var terrain := new_terrain(tests, resolution, Vector2i(2, 1))
	var heights := terrain.get_heights()
	var sample := Vector2i(PAINT_INTERVALS, PAINT_INTERVALS >> 1)
	var point := point_from_sample(sample)
	terrain.apply_paint_brush(point, radius, 0.3, 0.5, 1.0, 1)
	tests.check(paint_channels(terrain, sample) == Vector3i(77, 0, 0), "The center receives the exact runtime Paint dose")
	var left := paint_channels(terrain, sample - Vector2i(1, 0)).x
	var right := paint_channels(terrain, sample + Vector2i(1, 0)).x
	tests.check(left == right and (left > 0) == (radius >= 0.6), "Coverage is symmetric across the shared tile edge")
	tests.check(paint_channels(terrain, sample + Vector2i(20, 0)) == Vector3i.ZERO, "Samples outside the brush radius remain unpainted")
	tests.check(terrain.get_heights() == heights, "Texture Paint leaves every height sample bit-for-bit unchanged")
	terrain.free()


func layer_weight_ceiling(tests) -> void:
	var terrain := new_terrain(tests, 64)
	var sample := Vector2i(32, 32)
	var point := point_from_sample(sample)
	terrain.apply_paint_brush(point, 0.35, 1.0, 0.0, 0.4, 1)
	tests.check(paint_channels(terrain, sample) == Vector3i(102, 0, 0), "Runtime Paint stops at the authored opacity")
	terrain.apply_paint_brush(point, 0.35, 1.0, 0.0, 0.5, 2)
	tests.check(paint_channels(terrain, sample) == Vector3i(51, 128, 0), "Competing target preserves the current normalized material contract")
	terrain.apply_paint_brush(point, 0.35, 3.0, 0.0, 1.0, 3)
	tests.check(paint_channels(terrain, sample) == Vector3i(0, 0, 255), "Strong paint saturates one channel and clears competing weights")
	terrain.apply_paint_brush(point, 0.35, 1.0, 0.0, 1.0, 3)
	tests.check(paint_channels(terrain, sample) == Vector3i(0, 0, 255), "A saturated sample is stable on repeat")
	terrain.free()


func paint_edge_response(tests, falloff: float, expected: Array) -> void:
	var terrain := new_terrain(tests, 128)
	var center := Vector2i(128, 128)
	var radius := 8.0 * TILE_SIZE / PAINT_INTERVALS
	terrain.apply_paint_brush(point_from_sample(center), radius, 0.3, falloff, 1.0, 1)
	var results := []
	for offset in [4, 6, 7, 8, 9]:
		var from_right := paint_channels(terrain, center + Vector2i(offset, 0)).x
		var from_top := paint_channels(terrain, center - Vector2i(0, offset)).x
		tests.check(from_right == from_top, "The brush has equal falloff along both terrain axes")
		results.append(from_right)
	tests.check(results == expected, "Exact edge profile expected %s, got %s" % [expected, results])
	terrain.free()


func legacy_paint(tests) -> void:
	var terrain := new_terrain(tests, 64)
	var stored := PackedByteArray()
	stored.resize(BLOCK_SIDE * BLOCK_SIDE * PAINT_CHANNELS)
	var coarse_sample := Vector2i(32, 32)
	var offset := (coarse_sample.y * BLOCK_SIDE + coarse_sample.x) * PAINT_CHANNELS
	stored[offset] = 128
	terrain.set_paint_weights({Vector2i.ZERO: stored})
	var old := terrain.get_paint_weights()
	var far_sample := Vector2i(32, 32)
	terrain.apply_paint_brush(point_from_sample(far_sample), 0.35, 0.3, 0.0, 1.0, 2)
	var edited := terrain.get_paint_weights()
	tests.check(edited.get(&"legacy", {}) == old, "Migrating a fine Paint block preserves the original coarse data")
	tests.check(paint_channels(terrain, far_sample) == Vector3i(0, 77, 0), "A new fine sample remains independently writable")
	terrain.set_paint_weights(old)
	tests.check(terrain.get_paint_weights() == old, "The legacy snapshot restores the exact serialized data")
	terrain.set_paint_weights(edited)
	tests.check(terrain.get_paint_weights() == edited, "A mixed-resolution Paint snapshot round-trips without change")
	terrain.free()


func region_paint_rules(tests) -> void:
	var terrain := new_terrain(tests, 64)
	var initial := terrain.get_heights()
	var rules: Array[Dictionary] = [
		{ "height": Vector2(10, 40), "slope": Vector2(0, 90), "opacity": 1.0 },
		{ "height": Vector2(-1, 1), "slope": Vector2(25, 90), "opacity": 1.0 },
		{ "height": Vector2(-1, 1), "slope": Vector2(0, 5), "opacity": 0.5 },
	]
	var generated := terrain.build_region_paint(1, rules)
	tests.check(block_channels(generated, Vector2i(32, 32)) == Vector3i(128, 0, 0), "Only the flat, zero-height rule matches")
	tests.check(terrain.get_paint_weights().is_empty(), "Generating coverage creates a candidate without changing the terrain")
	terrain.set_paint_weights(generated)
	tests.check(terrain.get_paint_weights() == generated and terrain.get_heights() == initial, "Applying generated Paint changes only the weights")
	terrain.free()


func visibility_cut_restore(tests, resolution: int) -> void:
	var terrain := new_terrain(tests, resolution, Vector2i(2, 1))
	var heights := terrain.get_heights()
	var hit := Vector3(TILE_SIZE, 0, TILE_SIZE * 0.5)
	var left := Vector2i(resolution - 1, resolution >> 1)
	var right := Vector2i(resolution, resolution >> 1)
	terrain.apply_height_visibility_brush(hit, 4.0, true)
	var cut := terrain.get_height_visibility()
	tests.check(terrain.is_height_quad_hidden(left) and terrain.is_height_quad_hidden(right), "A single cut crosses both terrain tiles")
	tests.check(cut.size() == 2 and not terrain.is_height_quad_hidden(Vector2i.ZERO), "Cut storage is sparse and localized")
	terrain.apply_height_visibility_brush(hit, 4.0, false)
	tests.check(terrain.get_height_visibility().is_empty(), "Restoring the area removes its packed hole bits")
	terrain.set_height_visibility(cut)
	tests.check(terrain.get_height_visibility() == cut, "A saved visibility snapshot restores exactly")
	tests.check(terrain.get_heights() == heights, "Visibility never alters the heightfield")
	terrain.free()


func visibility_region_mask(tests, resolution: int) -> void:
	var terrain := new_terrain(tests, resolution)
	terrain.position = Vector3(37, 11, -82)
	terrain.rotation.y = 0.4
	var pitch := float(TILE_SIZE) / BLOCK_SIDE
	var center := Vector2(12.5, 14.5) * pitch
	var point := terrain.to_global(Vector3(center.x, 0, center.y))
	var area := Rect2(center - Vector2.ONE * 0.2, Vector2.ONE * 0.4)
	terrain.set_height_region_mask(area, true)
	terrain.apply_height_visibility_brush(point, 0.05, true)
	tests.check(terrain.get_height_visibility().is_empty(), "Runtime Visibility retains the protected Region Selection API")
	terrain.set_height_region_mask_inverted(false)
	terrain.apply_height_visibility_brush(point, 0.05, true)
	@warning_ignore("integer_division")
	var sample := Vector2i(12, 14) * (resolution / BLOCK_SIDE)
	tests.check(terrain.is_height_quad_hidden(sample), "A local region clips the world-space cut to the intended quad")
	terrain.apply_height_visibility_brush(point, 0.05, false)
	tests.check(terrain.get_height_visibility().is_empty(), "The same local region allows restoring that quad")
	terrain.free()


func region_selection_state(tests) -> void:
	var terrain := new_terrain(tests, 64)
	var state := terrain.get_height_region_mask_state()
	var side: int = state[&"block_side"]
	var samples := PackedFloat32Array()
	samples.resize(side * side)
	samples[8 * side + 8] = 0.25
	samples[8 * side + 9] = 0.75
	state[&"selection"] = {Vector2i.ZERO: samples}
	var pitch := float(TILE_SIZE) / BLOCK_SIDE
	state[&"step"] = pitch
	state[&"inverted"] = false
	terrain.set_height_region_mask_state(state)
	tests.check(is_equal_approx(terrain.sample_height_region_selection(Vector2(8.5, 8.0) * pitch), 0.5),
			"Weighted selection interpolates between stored samples")
	var snapshot := terrain.get_height_region_mask_state()
	terrain.clear_height_region_mask()
	tests.check(not terrain.has_height_region_mask(), "Clearing removes all selected samples")
	terrain.set_height_region_mask_state(snapshot)
	tests.check(terrain.has_height_region_mask() and terrain.get_height_region_mask_state() == snapshot,
			"Restoring a snapshot recovers selection weights, spacing and inversion")
	tests.check(is_equal_approx(terrain.sample_height_region_selection(Vector2(8, 8) * pitch), 0.25),
			"The restored sample retains its full float precision")
	terrain.free()


func region_selection_sculpt(tests) -> void:
	var terrain := new_terrain(tests, 64)
	var initial := terrain.get_heights()
	var pitch := float(TILE_SIZE) / BLOCK_SIDE
	var center := 16 * pitch
	var hit := Vector3(center, 0, center)
	var inside := 16 * (BLOCK_SIDE + 1) + 16
	var outside := inside + 1
	terrain.set_height_region_mask(Rect2(Vector2(center, center) - Vector2.ONE * 0.2, Vector2.ONE * 0.4), false)
	terrain.apply_height_brush_with_falloff(hit, 2.0 * pitch, 2.0, 0.0)
	var confined := terrain.get_heights()
	tests.check(confined[inside] > 0.0 and confined[outside] == 0.0, "Confine touches only the selected sample")
	terrain.set_heights(initial)
	terrain.set_height_region_mask_inverted(true)
	terrain.apply_height_brush_with_falloff(hit, 2.0 * pitch, 2.0, 0.0)
	var protected := terrain.get_heights()
	tests.check(protected[inside] == 0.0 and protected[outside] > 0.0, "Inverting protects the original selected sample")
	terrain.set_heights(initial)
	terrain.set_height_region_mask_enabled(false)
	terrain.apply_height_brush_with_falloff(hit, 2.0 * pitch, 2.0, 0.0)
	var bypassed := terrain.get_heights()
	tests.check(bypassed[inside] > 0.0 and bypassed[outside] > 0.0, "Disabling the mask restores the full brush")
	tests.check(terrain.has_height_region_mask(), "Disabling the mask preserves the authored selection")
	terrain.free()
