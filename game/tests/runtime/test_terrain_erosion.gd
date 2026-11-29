extends RefCounted

const GRID_WIDTH := 65
const ORIGIN := Vector3(32, 0, 32)
const CENTER := 32 * GRID_WIDTH + 32
const CARDINAL := [-GRID_WIDTH, -1, 1, GRID_WIDTH]
const NEIGHBORS := [-GRID_WIDTH - 1, -GRID_WIDTH, -GRID_WIDTH + 1, -1, 1, GRID_WIDTH - 1, GRID_WIDTH, GRID_WIDTH + 1]

var terrain: CrimsonTerrain
var flat: PackedFloat32Array


func run(tests) -> void:
	tests.run_case("Create erosion fixture", func() -> void:
		terrain = CrimsonTerrain.new()
		terrain.sculpt_resolution = 64
		terrain.water_enabled = false
		tests.root.add_child(terrain)
		tests.check(terrain.create_flat(Vector2i.ONE, 64, 64), "Create one tile with a 1 m sample pitch")
		flat = terrain.get_heights()
		tests.check(flat.size() == GRID_WIDTH * GRID_WIDTH, "Fixture contains all 65 × 65 height samples")
	)
	if flat.size() == GRID_WIDTH * GRID_WIDTH:
		tests.run_case("Noise is seeded and respects its direction and footprint", _noise.bind(tests))
		tests.run_case("Noise honors the selection and exposes an exact undo patch", _noise_undo.bind(tests))
		tests.run_case("Thermal erosion redistributes a peak symmetrically", _thermal.bind(tests))
		tests.run_case("Thermal slope threshold and excavation depth bound erosion", _thermal_limits.bind(tests))
		tests.run_case("Hydraulic runoff moves material downslope and conserves it", _hydraulic.bind(tests))
		tests.run_case("Hydraulic erosion leaves flat dry ground unchanged", _hydraulic_flat.bind(tests))
	terrain.free()


func _noise(tests) -> void:
	const radius := 4.2
	const amplitude := 1.2
	terrain.set_heights(flat)
	terrain.noise_height_brush(ORIGIN, radius, amplitude, 0.0, 7.0, 3, 987, 0)
	var balanced := terrain.get_heights()
	tests.check(balanced != flat and balanced[CENTER + 5] == 0.0, "Seeded noise changes samples inside the brush only")
	terrain.set_heights(flat)
	terrain.noise_height_brush(ORIGIN, radius, amplitude, 0.0, 7.0, 3, 987, 0)
	tests.check(terrain.get_heights() == balanced, "Repeating the same seed restores identical float samples")
	terrain.set_heights(flat)
	terrain.noise_height_brush(ORIGIN, radius, amplitude, 0.0, 7.0, 3, 988, 0)
	tests.check(terrain.get_heights() != balanced, "A different seed changes the pattern")
	terrain.set_heights(flat)
	terrain.noise_height_brush(ORIGIN, radius, amplitude, 0.0, 7.0, 3, 987, 1)
	var raised := terrain.get_heights()
	terrain.set_heights(flat)
	terrain.noise_height_brush(ORIGIN, radius, amplitude, 0.0, 7.0, 3, 987, 2)
	var lowered := terrain.get_heights()
	for offset in [-GRID_WIDTH, -1, 0, 1, GRID_WIDTH]:
		var sample := CENTER + int(offset)
		tests.check(raised[sample] >= 0.0 and lowered[sample] <= 0.0, "Raise and Lower constrain the sign at sample %d" % sample)
		tests.check(is_equal_approx(raised[sample] + lowered[sample], balanced[sample]), "Raise plus Lower reproduces signed noise at sample %d" % sample)
		tests.check(is_equal_approx(raised[sample] - lowered[sample], amplitude), "The direction remapping spans exactly one amplitude at sample %d" % sample)


func _noise_undo(tests) -> void:
	terrain.set_heights(flat)
	terrain.set_height_region_mask(Rect2(32, 32, 1, 1), false)
	terrain.set_height_region_mask_enabled(true)
	terrain.begin_height_stroke()
	terrain.noise_height_brush(ORIGIN, 4.2, 0.83, 0.0, 7.0, 3, 987, 1)
	var result := terrain.get_heights()
	var patch := terrain.finish_height_stroke()
	tests.check(result[CENTER] > 0.0, "The selected center is editable")
	tests.check(result[CENTER - 1] == 0.0 and result[CENTER - GRID_WIDTH] == 0.0, "Excluded samples inside the brush stay flat")
	terrain.apply_height_patch(patch["before"])
	tests.check(terrain.get_heights() == flat, "Undo restores every original sample")
	terrain.apply_height_patch(patch["after"])
	tests.check(terrain.get_heights() == result, "Redo restores every procedural sample")
	terrain.clear_height_region_mask()


func _thermal(tests) -> void:
	var peak := flat.duplicate()
	peak[CENTER] = 10.0
	terrain.set_heights(peak)
	terrain.erode_height_brush(ORIGIN, 1.5, 1.0, 0.0, 0.0, 1)
	var result := terrain.get_heights()
	tests.check(result[CENTER] == 5.5, "One pass transfers 45% of an isolated 10 m peak")
	var total := result[CENTER]
	for offset in NEIGHBORS:
		var sample := result[CENTER + int(offset)]
		tests.check(sample == 0.5625, "Each equal-height neighbor receives exactly one eighth of the displacement")
		total += sample
	tests.check(total == 10.0 and result[CENTER + 2] == 0.0, "The symmetric transfer conserves height and stays within adjacent samples")


func _thermal_limits(tests) -> void:
	var shallow := flat.duplicate()
	shallow[CENTER] = 0.5
	terrain.set_heights(shallow)
	terrain.erode_height_brush(ORIGIN, 1.5, 1.0, 0.0, 45.0, 8)
	tests.check(terrain.get_heights() == shallow, "A 0.5 m change per 1 m sample lies below a 45 degree talus threshold")
	var peak := flat.duplicate()
	peak[CENTER] = 10.0
	terrain.set_heights(peak)
	terrain.erode_height_brush(ORIGIN, 1.5, 1.0, 0.0, 0.0, 8, 0.25)
	tests.check(terrain.get_heights()[CENTER] == 9.75, "Multiple iterations respect the quarter-metre excavation limit")


func _hydraulic(tests) -> void:
	var peak := flat.duplicate()
	peak[CENTER] = 8.0
	terrain.set_heights(peak)
	terrain.hydro_erode_height_brush(ORIGIN, 1.01, 0.5, 0.0, 0.5, 0.3, 1)
	var result := terrain.get_heights()
	# 0.5 m of rain moves 70% of its water, carrying 0.3 × 0.35 × 4 of potential sediment.
	# Dissolution uses 0.5 strength and a 0.35 exchange rate, then four equal outlets share the runoff.
	tests.check(is_equal_approx(result[CENTER], 7.94855), "The center loses 0.05145 m of sediment to runoff")
	var total := result[CENTER]
	for offset in CARDINAL:
		var sample := result[CENTER + int(offset)]
		tests.check(is_equal_approx(sample, 0.0128625), "Each cardinal outlet receives one quarter of the moved sediment")
		total += sample
	tests.check(is_equal_approx(total, 8.0) and result[CENTER + GRID_WIDTH + 1] == 0.0, "Draining redeposits the suspended sediment without affecting the excluded diagonal")


func _hydraulic_flat(tests) -> void:
	terrain.set_heights(flat)
	terrain.hydro_erode_height_brush(ORIGIN, 3.1, 1.0, 0.0, 0.0, 0.3, 15)
	tests.check(terrain.get_heights() == flat, "Zero rainfall never creates a height change")
	terrain.hydro_erode_height_brush(ORIGIN, 3.1, 1.0, 0.0, 0.4, 0.3, 1)
	tests.check(terrain.get_heights() == flat, "One uniformly wet iteration has no sediment to remove from level ground")
