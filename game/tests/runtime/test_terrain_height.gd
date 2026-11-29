extends RefCounted

const EPSILON := 0.00002
const CELL_SIZE := 64
const CURVES := {
	CrimsonTerrain.SCULPT_FALLOFF_SMOOTH: "Smooth",
	CrimsonTerrain.SCULPT_FALLOFF_LINEAR: "Linear",
	CrimsonTerrain.SCULPT_FALLOFF_SPHERICAL: "Spherical",
	CrimsonTerrain.SCULPT_FALLOFF_TIP: "Tip",
}


func run(tests) -> void:
	for segments: int in [64, 128, 256]:
		tests.run_case("Flat heightfield allocates a shared grid at %d intervals per cell" % segments, _check_flat.bind(tests, segments))
		for curve: int in CURVES:
			tests.run_case("%s brush at %.2f m sample spacing" % [CURVES[curve], float(CELL_SIZE) / segments], _check_sculpt_profile.bind(tests, segments, curve))
		for invert: bool in [false, true]:
			tests.run_case("Selection restricts a seam stroke at %d intervals, inverted=%s" % [segments, invert], _check_selection.bind(tests, segments, invert))
		for strength: float in [0.3, 1.0]:
			tests.run_case("Smooth matches the reference neighborhood at %d intervals and strength %.1f" % [segments, strength], _check_smooth_profile.bind(tests, segments, strength))
		tests.run_case("Detail protection retains an isolated feature at %d intervals" % segments, _check_smooth_detail.bind(tests, segments))
		tests.run_case("Subsample runtime stroke touches one vertex at %d intervals" % segments, _check_subsample.bind(tests, segments))
		for amount: float in [-2.0, 2.0]:
			tests.run_case("Clay offsets a sloped world plane by %+.0f m at %d intervals" % [amount, segments], _check_clay_plane.bind(tests, segments, amount))

	for resolutions: Vector2i in [Vector2i(64, 128), Vector2i(64, 256), Vector2i(128, 256)]:
		tests.run_case("Refinement from %d to %d preserves the terrain plane and cell seams" % [resolutions.x, resolutions.y], _check_refinement.bind(tests, resolutions))

	tests.run_case("Terrain's floating-point heightfield format round-trips through disk", _check_height_round_trip.bind(tests))
	tests.run_case("Rejected non-finite brush inputs leave the heightfield and undo patch unchanged", _check_non_finite_inputs.bind(tests))


func _fixture(tests, segments: int, cells := Vector2i(2, 1)) -> CrimsonTerrain:
	var terrain := CrimsonTerrain.new()
	terrain.sculpt_resolution = segments
	terrain.show_terrain_overview = false
	terrain.water_enabled = false
	var created := terrain.create_flat(cells, CELL_SIZE, segments)
	tests.check(created, "Fresh terrain accepts the requested dimensions and resolution")
	if not created:
		terrain.free()
		return null
	tests.root.add_child(terrain)
	return terrain


func _dimensions(terrain: CrimsonTerrain) -> Vector2i:
	return terrain.cell_count * terrain.get_height_segments_per_cell() + Vector2i.ONE


func _index(sample: Vector2i, dimensions: Vector2i) -> int:
	return sample.y * dimensions.x + sample.x


func _world(terrain: CrimsonTerrain, meters: Vector2, height := 0.0) -> Vector3:
	return terrain.to_global(Vector3(meters.x, height, meters.y))


func _check_heights(tests, actual: PackedFloat32Array, expected: PackedFloat32Array, dimensions: Vector2i, message: String, tolerance := EPSILON) -> void:
	if actual.size() != expected.size():
		tests.check(false, "%s. Expected %d samples, found %d" % [message, expected.size(), actual.size()])
		return
	for i in actual.size():
		if not is_finite(actual[i]) or absf(actual[i] - expected[i]) > tolerance:
			var sample := Vector2i(i % dimensions.x, floori(float(i) / dimensions.x))
			tests.check(false, "%s. At %s, expected %.8f, found %.8f" % [message, sample, expected[i], actual[i]])
			return
	tests.check(true, message)


func _plane(dimensions: Vector2i, step: float) -> PackedFloat32Array:
	var data := PackedFloat32Array()
	data.resize(dimensions.x * dimensions.y)
	for z in dimensions.y:
		for x in dimensions.x:
			data[z * dimensions.x + x] = 3.0 + x * step * 0.125 - z * step * 0.25
	return data


func _check_flat(tests, segments: int) -> void:
	var cells := Vector2i(2, 3)
	var terrain := _fixture(tests, segments, cells)
	if terrain == null:
		return
	var dimensions := Vector2i(2 * segments + 1, 3 * segments + 1)
	var expected := PackedFloat32Array()
	expected.resize(dimensions.x * dimensions.y)
	tests.check(terrain.get_height_segments_per_cell() == segments, "Creation keeps the specified sculpt resolution")
	tests.check(terrain.get_heights() == expected, "Every sample is zero and adjacent tiles share one vertex row")
	terrain.free()


func _profile(t: float, curve: int) -> float:
	match curve:
		CrimsonTerrain.SCULPT_FALLOFF_LINEAR:
			return t
		CrimsonTerrain.SCULPT_FALLOFF_SPHERICAL:
			return sqrt(2.0 * t - t * t)
		CrimsonTerrain.SCULPT_FALLOFF_TIP:
			return 1.0 - sqrt(1.0 - t * t)
		_:
			return t * t * (3.0 - 2.0 * t)


func _check_sculpt_profile(tests, segments: int, curve: int) -> void:
	var terrain := _fixture(tests, segments)
	if terrain == null:
		return
	terrain.position = Vector3(-23.0, 6.0, 12.0)
	terrain.rotation.y = PI / 3.0
	var dimensions := _dimensions(terrain)
	var step := float(CELL_SIZE) / segments
	var baseline := _plane(dimensions, step)
	terrain.set_heights(baseline)
	terrain.set_sculpt_falloff_curve(curve)

	# The first dab crosses a cell seam. The second clips against the outer edge.
	var dabs: Array[Vector4] = [Vector4(64.0, 24.0, 4.25, 1.25), Vector4(2.0, 22.5, 5.5, -0.625)]
	var expected := baseline.duplicate()
	terrain.begin_height_stroke()
	for dab: Vector4 in dabs:
		var center := Vector2(dab.x, dab.y)
		terrain.apply_height_brush_with_falloff(_world(terrain, center, 5.0), dab.z, dab.w, 0.5)
		for z in dimensions.y:
			for x in dimensions.x:
				var distance := (Vector2(x, z) * step).distance_to(center)
				var feather_t := clampf(2.0 * (1.0 - distance / dab.z), 0.0, 1.0)
				expected[z * dimensions.x + x] += dab.w * _profile(feather_t, curve)
	var edited := terrain.get_heights()
	_check_heights(tests, edited, expected, dimensions, "Both signed dabs match the complete predicted footprint")
	var patch := terrain.finish_height_stroke()
	var has_patch: bool = not patch["before"].is_empty() and not patch["after"].is_empty()
	tests.check(has_patch, "Both signed dabs are recorded in one undo operation")
	if has_patch:
		terrain.apply_height_patch(patch["before"])
		tests.check(terrain.get_heights() == baseline, "Undo restores the original floats exactly")
		terrain.apply_height_patch(patch["after"])
		tests.check(terrain.get_heights() == edited, "Redo restores the exact edited floats")
	terrain.free()


func _check_selection(tests, segments: int, inverted: bool) -> void:
	var terrain := _fixture(tests, segments)
	if terrain == null:
		return
	var dimensions := _dimensions(terrain)
	var step := float(CELL_SIZE) / segments
	terrain.set_height_region_mask(Rect2(61.0, 10.0, 6.0, 6.0), inverted)
	terrain.apply_height_brush_with_falloff(_world(terrain, Vector2(64.0, 13.0)), 8.0, 2.0, 0.0)
	var heights := terrain.get_heights()
	var left := Vector2i(roundi(62.0 / step), roundi(13.0 / step))
	var right := Vector2i(roundi(66.0 / step), left.y)
	var outside := Vector2i(roundi(69.0 / step), left.y)
	tests.check(heights[_index(left, dimensions)] == (0.0 if inverted else 2.0), "Selection affects the inside sample left of the seam")
	tests.check(heights[_index(right, dimensions)] == (0.0 if inverted else 2.0), "Selection affects the inside sample right of the seam")
	tests.check(heights[_index(outside, dimensions)] == (2.0 if inverted else 0.0), "Selection treats an outside sample oppositely to inside samples")
	terrain.free()


func _check_smooth_profile(tests, segments: int, strength: float) -> void:
	var terrain := _fixture(tests, segments)
	if terrain == null:
		return
	var dimensions := _dimensions(terrain)
	var step := float(CELL_SIZE) / segments
	var summit := Vector2i(segments, floori(segments * 0.5)) if strength < 1.0 else Vector2i(0, 0)
	var peak := 9.0 if strength < 1.0 else -9.0
	var original := terrain.get_heights()
	original[_index(summit, dimensions)] = peak
	terrain.set_heights(original)
	terrain.begin_height_stroke()
	terrain.smooth_height_brush_advanced(_world(terrain, Vector2(summit) * step), step * 4.5, strength, 0.0, step * 2.0, 0.0)
	var expected := original.duplicate()
	for z in dimensions.y:
		for x in dimensions.x:
			var sample := Vector2i(x, z)
			if Vector2(sample - summit).length_squared() > 20.25:
				continue
			var neighborhood := Rect2i(sample - Vector2i(2, 2), Vector2i(5, 5)).intersection(Rect2i(Vector2i.ZERO, dimensions))
			var average := peak / neighborhood.get_area() if neighborhood.has_point(summit) else 0.0
			var i := _index(sample, dimensions)
			expected[i] = lerpf(original[i], average, strength)
	var result := terrain.get_heights()
	_check_heights(tests, result, expected, dimensions, "Smooth clips and averages the neighborhood correctly at the seam or exterior corner")
	var patch := terrain.finish_height_stroke()
	var has_patch: bool = not patch["before"].is_empty() and not patch["after"].is_empty()
	tests.check(has_patch, "Smooth captures its edited neighborhood for undo")
	if has_patch:
		terrain.apply_height_patch(patch["before"])
		tests.check(terrain.get_heights() == original, "Undo restores the original isolated feature")
		terrain.apply_height_patch(patch["after"])
		tests.check(terrain.get_heights() == result, "Redo restores the exact filtered heightfield")
	terrain.free()


func _check_smooth_detail(tests, segments: int) -> void:
	var terrain := _fixture(tests, segments, Vector2i.ONE)
	if terrain == null:
		return
	var dimensions := _dimensions(terrain)
	var sample := Vector2i(segments, segments) / 2
	var i := _index(sample, dimensions)
	var baseline := terrain.get_heights()
	baseline.fill(1.375)
	var center := _world(terrain, Vector2(32.0, 32.0))
	terrain.set_heights(baseline)
	terrain.smooth_height_brush_advanced(center, 4.0, 1.0, 0.5, 3.0, 1.0)
	tests.check(terrain.get_heights() == baseline, "Detail protection leaves every sample on a flat offset plane unchanged")
	baseline[i] += 12.0
	terrain.set_heights(baseline)
	terrain.smooth_height_brush_advanced(center, 4.0, 1.0, 0.5, 3.0, 0.0)
	var regular := terrain.get_heights()[i]
	terrain.set_heights(baseline)
	terrain.smooth_height_brush_advanced(center, 4.0, 1.0, 0.5, 3.0, 1.0)
	var protected_height := terrain.get_heights()[i]
	tests.check(regular < protected_height and protected_height < baseline[i], "Detail protection reduces the smoothing of a sharp feature while keeping the effect active")
	terrain.free()


func _check_subsample(tests, segments: int) -> void:
	var terrain := _fixture(tests, segments, Vector2i.ONE)
	if terrain == null:
		return
	var dimensions := _dimensions(terrain)
	var step := float(CELL_SIZE) / segments
	var sample := Vector2i(11, 15)
	var point := Vector2(sample) + Vector2(0.35, 0.2)
	var expected := terrain.get_heights()
	expected[_index(sample, dimensions)] = 0.875
	terrain.apply_height_brush(_world(terrain, point * step), step * 0.125, 0.875)
	tests.check(terrain.get_heights() == expected, "The public runtime stroke falls back to the nearest sample for a positive sub-grid radius")
	terrain.free()


func _check_clay_plane(tests, segments: int, amount: float) -> void:
	var terrain := _fixture(tests, segments, Vector2i.ONE)
	if terrain == null:
		return
	terrain.scale = Vector3(1.25, 2.0, 0.75)
	var dimensions := _dimensions(terrain)
	var step := float(CELL_SIZE) / segments
	var baseline := _plane(dimensions, step)
	terrain.set_heights(baseline)
	var brush_center := Vector2(32.0, 32.0)
	var radius := 4.375
	terrain.clay_height_brush(_world(terrain, brush_center), radius, amount, 0.0)
	# Normal to the same plane after applying the terrain scale.
	var world_normal := Vector3(-0.125 * 2.0 / 1.25, 1.0, 0.25 * 2.0 / 0.75).normalized()
	var local_height_delta := amount / (terrain.scale.y * world_normal.y)
	var expected := baseline.duplicate()
	for z in dimensions.y:
		for x in dimensions.x:
			if (Vector2(x, z) * step).distance_squared_to(brush_center) < radius * radius:
				expected[z * dimensions.x + x] += local_height_delta
	_check_heights(tests, terrain.get_heights(), expected, dimensions, "The sloped brush preserves slope and moves it the signed distance along its world normal")
	terrain.free()


func _check_refinement(tests, resolutions: Vector2i) -> void:
	var terrain := _fixture(tests, resolutions.x, Vector2i(2, 2))
	if terrain == null:
		return
	var original_dimensions := _dimensions(terrain)
	var original := _plane(original_dimensions, float(CELL_SIZE) / resolutions.x)
	terrain.set_heights(original)
	terrain.sculpt_resolution = resolutions.y
	terrain.prepare_height_edit()
	var dimensions := _dimensions(terrain)
	var expected := _plane(dimensions, float(CELL_SIZE) / resolutions.y)
	var refined := terrain.get_heights()
	var ratio := floori(float(resolutions.y) / resolutions.x)
	var grid_matches := dimensions == Vector2i.ONE * (resolutions.y * 2 + 1) and refined.size() == expected.size()
	tests.check(grid_matches, "Refinement adds samples without adding duplicate seam vertices")
	if grid_matches:
		var changed_original := 0
		var changed_interior := 0
		var edge_overshoot := 0
		var interior := Rect2i(Vector2i.ONE * ratio, dimensions - Vector2i.ONE * (2 * ratio))
		for z in dimensions.y:
			for x in dimensions.x:
				var sample := Vector2i(x, z)
				var i := _index(sample, dimensions)
				if x % ratio == 0 and z % ratio == 0:
					var coarse := Vector2i(floori(float(x) / ratio), floori(float(z) / ratio))
					changed_original += int(refined[i] != original[_index(coarse, original_dimensions)])
				if interior.has_point(sample):
					changed_interior += int(absf(refined[i] - expected[i]) > EPSILON)
				else:
					var start := Vector2i(floori(float(x) / ratio), floori(float(z) / ratio))
					var finish := Vector2i(ceili(float(x) / ratio), ceili(float(z) / ratio))
					var low := original[_index(Vector2i(start.x, finish.y), original_dimensions)]
					var high := original[_index(Vector2i(finish.x, start.y), original_dimensions)]
					edge_overshoot += int(refined[i] < low or refined[i] > high)
		tests.check(changed_original == 0, "Every old sample remains exact after refinement")
		tests.check(changed_interior == 0, "Interpolation reproduces the analytic plane through both shared seam axes")
		tests.check(edge_overshoot == 0, "Exterior samples stay within the adjacent coarse sample range")
	terrain.free()


func _check_height_round_trip(tests) -> void:
	var terrain := _fixture(tests, 128)
	if terrain == null:
		return
	var dimensions := _dimensions(terrain)
	var original := _plane(dimensions, 0.5)
	original[0] = -42.12345
	original[original.size() - 1] = 512.54321
	terrain.set_heights(original)
	var values := terrain.get_heights()
	values[0] = 0.0
	tests.check(terrain.get_heights() == original, "Returned arrays are snapshots and their mutation does not edit the source terrain")
	var image := Image.create_from_data(dimensions.x, dimensions.y, false, Image.FORMAT_RF, original.to_byte_array())
	image.set_meta("terrain_height_segments_per_cell", 128)
	var directory := "user://terrain-height-samples-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var created := DirAccess.make_dir_absolute(directory)
	tests.check(created == OK, "Temporary directory is available for a native heightfield resource")
	if created != OK:
		terrain.free()
		return
	var path := directory.path_join("heightfield.res")
	var saved := ResourceSaver.save(image, path)
	tests.check(saved == OK, "A binary resource can store the terrain's floating-point format")
	if saved == OK:
		var loaded := ResourceLoader.load(path, "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
		tests.check(loaded != null, "The serialized heightfield image reloads from disk")
		if loaded != null:
			tests.check(loaded.get_size() == dimensions and loaded.get_format() == Image.FORMAT_RF, "Reload preserves dimensions and the native floating-point format")
			tests.check(loaded.get_meta("terrain_height_segments_per_cell") == 128, "Reload preserves the sample spacing in resource metadata")
			tests.check(loaded.get_data().to_float32_array() == original, "Reload preserves authored floats including offsets and heights beyond an Unreal 16-bit heightmap")
		DirAccess.remove_absolute(path)
	DirAccess.remove_absolute(directory)
	terrain.free()


func _check_non_finite_inputs(tests) -> void:
	var terrain := _fixture(tests, 64, Vector2i.ONE)
	if terrain == null:
		return
	var original := _plane(_dimensions(terrain), 1.0)
	terrain.set_heights(original)
	terrain.begin_height_stroke()
	var center := _world(terrain, Vector2(32.0, 32.0))
	terrain.apply_height_brush_with_falloff(center, INF, 1.0, 0.5)
	terrain.apply_height_brush_with_falloff(center, 4.0, NAN, 0.5)
	terrain.apply_height_brush_with_falloff(center, 4.0, 1.0, INF)
	terrain.smooth_height_brush_advanced(center, 4.0, 1.0, 0.5, NAN, 0.0)
	tests.check(terrain.get_heights() == original, "Non-finite inputs do not introduce invalid samples or alter authored heights")
	var patch := terrain.finish_height_stroke()
	tests.check(patch["before"].is_empty() and patch["after"].is_empty(), "Rejected inputs do not create a spurious undo operation")
	terrain.free()
