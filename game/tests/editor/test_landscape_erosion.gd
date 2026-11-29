extends SceneTree

# Run with --headless --editor --fixed-fps 60 --script on an isolated test project.
const WIDTH := 513
const DEPTH := 257
const PITCH := 125.0 / 256.0
const CENTER := Vector2(125.0, 62.5)
const CENTER_INDEX := 128 * WIDTH + 256
const HEIGHT_UNIT := 1.0 / 128.0
const PAINT_GAMMA := &"crimson/landscape/paint_strength_gamma"
const NOISE_ORACLE_SCALE := 23.375
const NOISE_ORACLE_OFFSETS: Array[Vector2i] = [Vector2i(3, -7), Vector2i(-8, 3), Vector2i(4, 7), Vector2i(1, 0)]

var failures := 0
var camera: Camera3D
var input_surface: Control
var terrain: CrimsonTerrain
var history: UndoRedo
var tabs: TabContainer
var flat: PackedFloat32Array
var root_control: Control
var tools: Node
var radius: SpinBox
var strength: SpinBox


func _initialize() -> void:
	run.call_deferred()


func expect(value: bool, message: String) -> bool:
	print("PASS " if value else "FAIL ", message)
	if not value:
		failures += 1
	return value


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func make_scene() -> String:
	var folder := "res://.godot/test-fixtures/terrain-erosion-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := Node3D.new()
	scene.name = "LandscapeErosionFixture"
	root.add_child(scene)
	var fixture := CrimsonTerrain.new()
	fixture.name = "Terrain"
	fixture.storage_path = folder.path_join("terrain")
	scene.add_child(fixture)
	fixture.owner = scene
	fixture.sculpt_resolution = 256
	fixture.water_enabled = false
	if not fixture.create_flat(Vector2i(2, 1), 125, 256) or fixture.save_terrain() != OK:
		scene.free()
		return ""
	var packed := PackedScene.new()
	var packed_ok := packed.pack(scene) == OK
	scene.free()
	var path := folder.path_join("scene.tscn")
	return path if packed_ok and ResourceSaver.save(packed, path) == OK else ""


func find_control(name: String) -> Node:
	return root_control.find_child(name, true, false)


func select_tool(name: String) -> bool:
	for candidate in tools.get_children():
		if candidate is Button and candidate.text == name:
			candidate.pressed.emit()
			return true
	return false


func select_option(option: OptionButton, index: int) -> void:
	option.select(index)
	option.item_selected.emit(index)


func set_brush_radius(metres: float) -> void:
	radius.value = metres if radius.suffix.contains("m") else metres * 100.0


func check_slider_range(field: SpinBox, slider_min: float, slider_max: float) -> void:
	var slider := find_control(String(field.name) + "Slider") as HSlider
	if not expect(slider != null, "%s has a slider alongside typed input" % field.name):
		return
	var original := field.value
	slider.value = 0.0
	var initial := field.value
	slider.value = 1.0
	expect(is_equal_approx(initial, slider_min) and is_equal_approx(field.value, slider_max),
			"%s slider uses Unreal's softer range of %s–%s" % [field.name, slider_min, slider_max])
	field.value = original


func tap(camera_height: float = 120.0, hit: Vector2 = CENTER, shift: bool = false, pen_pressure: float = -1.0) -> void:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 90.0
	camera.global_position = Vector3(hit.x, camera_height, hit.y)
	camera.look_at(Vector3(hit.x, 0.0, hit.y), Vector3(0.0, 0.0, -1.0))
	var position := camera.unproject_position(Vector3(hit.x, 0, hit.y))
	for down in [true, false]:
		var event := InputEventMouseButton.new()
		event.position = position
		event.global_position = input_surface.get_global_rect().position + position
		event.button_index = MOUSE_BUTTON_LEFT
		event.pressed = down
		event.shift_pressed = shift
		event.pen_pressure = pen_pressure
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
		input_surface.gui_input.emit(event)


func run() -> void:
	if not expect(Engine.is_editor_hint() and DisplayServer.get_name() == "headless", "run in the headless editor"):
		quit(1)
		return
	await frames(25)
	var fixture := make_scene()
	if not expect(not fixture.is_empty(), "create and save a two-tile terrain fixture"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(fixture)
	await frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not expect(terrain != null, "load the saved terrain in the native editor"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(30)
	root_control = EditorInterface.get_base_control()
	var edit := find_control("EditTerrain") as Button
	tabs = find_control("TerrainAuthoringTabs") as TabContainer
	radius = find_control("TerrainBrushRadius") as SpinBox
	strength = find_control("TerrainBrushStrength") as SpinBox
	tools = find_control("TerrainSculptTools")
	if not expect(edit != null and tabs != null and radius != null and strength != null and tools != null, "terrain authoring controls exist"):
		quit(1)
		return
	edit.button_pressed = true
	tabs.current_tab = 0
	await frames(8)
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	input_surface = container.get_parent().get_child(container.get_index() + 1) as Control
	var history_manager := EditorInterface.get_editor_undo_redo()
	history = history_manager.get_history_undo_redo(history_manager.get_object_history_id(terrain))
	flat = terrain.get_heights().duplicate()
	flat.fill(0.0)
	terrain.set_heights(flat)
	await frames(3)

	await test_noise()
	await test_thermal()
	await test_hydro()
	await test_hydro_alpha_rain()
	await test_asymmetric_erosion()
	await test_weight_noise()
	await test_active_layer_hardness()
	await test_hydro_edit_layers()
	print("LANDSCAPE_EROSION_CHECK failures=%d" % failures)
	quit(failures)


func test_noise() -> void:
	var mode := find_control("TerrainNoiseDirection") as OptionButton
	var scale := find_control("TerrainNoiseWavelength") as SpinBox
	if not expect(select_tool("Noise") and mode != null and scale != null, "Noise tool and settings exist"):
		return
	expect(scale.value == 128.0 and mode.get_selected_id() == 0, "Noise defaults to scale 128 and Both")
	check_slider_range(scale, 1.1, 256.0)
	set_brush_radius(20.0)
	strength.value = 0.3
	tap()
	var balanced := terrain.get_heights()
	expect(absf(balanced[CENTER_INDEX + 6 * WIDTH + 6] - 0.03125) < 0.00001 and absf(balanced[CENTER_INDEX + 5 * WIDTH + 11] + 0.0234375) < 0.00001,
			"Noise Both matches positive and negative four-octave Perlin samples from the Unreal source")
	history.undo()
	expect(terrain.get_heights() == flat, "Noise Both undo restores the full heightfield")
	await frames(3)
	select_option(mode, 1)
	tap()
	var raised := terrain.get_heights()
	expect(absf(raised[CENTER_INDEX] - 1.1953125) < 0.00001, "center with Perlin=0 follows Unreal's 153 sample-unit Noise raise (got %.8f m)" % raised[CENTER_INDEX])
	expect(raised[CENTER_INDEX + 50] == 0, "Noise remains within the brush footprint")
	history.undo()
	expect(terrain.get_heights() == flat, "Noise undo restores the full heightfield")
	await frames(3)
	select_option(mode, 2)
	tap()
	var lowered := terrain.get_heights()
	expect(absf(lowered[CENTER_INDEX] + 1.203125) < 0.00001, "lowering follows Unreal's unsigned-height truncation (got %.8f m)" % lowered[CENTER_INDEX])
	history.undo()
	expect(terrain.get_heights() == flat, "Lower Only undo restores the full heightfield")
	await frames(3)
	select_option(mode, 1)
	terrain.scale.y = 2.0
	tap()
	var scaled := terrain.get_heights()
	expect(scaled[CENTER_INDEX] == 76.0 * HEIGHT_UNIT, "Noise divides strength by the terrain vertical scale before quantizing the 76 packed units")
	history.undo()
	expect(terrain.get_heights() == flat, "scaled Noise preserves exact undo")
	terrain.scale.y = 1.0
	var fractional := flat.duplicate()
	fractional.fill(0.003)
	terrain.set_heights(fractional)
	await frames(3)
	tap()
	var raised_fractional := terrain.get_heights()
	expect(is_equal_approx(raised_fractional[CENTER_INDEX] - fractional[CENTER_INDEX], 153.0 * HEIGHT_UNIT), "Noise preserves existing sub-unit height precision while adding a packed delta")
	history.undo()
	expect(terrain.get_heights() == fractional, "Undo restores fractional terrain exactly")
	var ceiling := flat.duplicate()
	ceiling.fill(255.75)
	terrain.set_heights(ceiling)
	await frames(3)
	tap(320.0)
	var upper := terrain.get_heights()
	expect(upper[CENTER_INDEX] == 255.9921875, "raise noise saturates at packed height 65535")
	history.undo()
	expect(terrain.get_heights() == ceiling, "saturated Noise preserves Undo")
	select_option(mode, 2)
	var floor_samples := flat.duplicate()
	floor_samples.fill(-255.75)
	terrain.set_heights(floor_samples)
	await frames(3)
	tap(320.0)
	var lower := terrain.get_heights()
	expect(lower[CENTER_INDEX] == -256.0, "lower noise saturates at packed height zero")
	history.undo()
	expect(terrain.get_heights() == floor_samples, "lower saturation preserves Undo")
	terrain.set_heights(flat)
	var falloff := find_control("TerrainSculptFalloff") as SpinBox
	var old_falloff := falloff.value
	falloff.value = 0.0
	set_brush_radius(8.0)
	strength.value = 0.37
	scale.value = NOISE_ORACLE_SCALE
	# Fixed packed deltas from the installed Landscape source at these asymmetric lattice coordinates.
	var expected_by_mode := [
		PackedInt32Array([1, -5, 8, 7]), PackedInt32Array([31, 25, 39, 37]), PackedInt32Array([-30, -35, -22, -23])
	]
	for index in expected_by_mode.size():
		select_option(mode, index)
		tap(120.0, CENTER, index == 1)
		var data := terrain.get_heights()
		var actual := PackedInt32Array()
		for offset in NOISE_ORACLE_OFFSETS:
			actual.push_back(roundi(data[CENTER_INDEX + offset.y * WIDTH + offset.x] / HEIGHT_UNIT))
		expect(actual == expected_by_mode[index], "Height Noise mode %d matches all packed reference deltas at fractional wavelength%s (got %s)"
			% [index, " with Shift held" if index == 1 else "", actual])
		if index == 0:
			tap()
			var repeated := terrain.get_heights()
			var repeat_matches := true
			for offset in NOISE_ORACLE_OFFSETS:
				var at := CENTER_INDEX + offset.y * WIDTH + offset.x
				repeat_matches = repeat_matches and repeated[at] == 2.0 * data[at]
			expect(repeat_matches, "A second pass applies the same quantized noise pattern to the previous heights")
			history.undo()
		history.undo()
	falloff.value = old_falloff
	select_option(mode, 0)
	scale.value = 128.0
	await frames(3)


func test_thermal() -> void:
	var threshold := find_control("TerrainErosionThreshold") as SpinBox
	var thickness := find_control("TerrainErosionSurfaceThickness") as SpinBox
	var iterations := find_control("TerrainErosionIterations") as SpinBox
	var scale := find_control("TerrainErosionNoiseScale") as SpinBox
	var mode := find_control("TerrainErosionNoiseDirection") as OptionButton
	var hardness := find_control("TerrainErosionUseLayerHardness") as CheckBox
	if not expect(select_tool("Erosion") and threshold != null and thickness != null and iterations != null and scale != null and mode != null and hardness != null, "Thermal Erosion tool and settings exist"):
		return
	expect(threshold.value == 64.0 and iterations.value == 28.0 and scale.value == 60.0 and mode.get_selected_id() == 2,
			"Clean Landscape mode loads threshold 64, 28 iterations, scale 60 and Lower noise")
	expect(thickness.value == 256.0 and thickness.min_value == 128.0 and thickness.max_value == 1024.0,
			"Surface Thickness uses the source default and range")
	check_slider_range(thickness, 128.0, 512.0)
	check_slider_range(threshold, 0, 128)
	check_slider_range(iterations, 1, 150)
	check_slider_range(scale, 1.1, 256)
	scale.value = 17.0625
	expect(scale.value == 17.0625 and scale.min_value == 1.0 and scale.max_value == 512.0,
			"Thermal noise accepts precise typed scales from 1 to 512")
	expect(not hardness.button_pressed and terrain.get_paint_layer_hardness() == Vector4.ZERO,
			"Layer Hardness is opt-in and each layer starts at zero")
	set_brush_radius(4.0)
	strength.value = 0.3
	iterations.value = 1.0
	scale.value = 1.0
	select_option(mode, 0)
	var spire := flat.duplicate()
	spire[CENTER_INDEX] = 8.0
	terrain.set_heights(spire)
	await frames(3)
	tap()
	var result := terrain.get_heights()
	expect(absf(result[CENTER_INDEX] - 5.75) < 0.00001, "one thermal pass lowers the 8 m source to 5.75 m (got %.8f m)" % result[CENTER_INDEX])
	expect(absf(result[CENTER_INDEX - 1] - 0.5625) < 0.00001 and absf(result[CENTER_INDEX - WIDTH] - 0.5625) < 0.00001, "thermal pass deposits 72 units to the west and north")
	expect(absf(result[CENTER_INDEX + 1] - 0.546875) < 0.00001 and absf(result[CENTER_INDEX + WIDTH] - 0.546875) < 0.00001, "in-place traversal erodes the later-scanned neighbors by two additional units")
	expect(result[CENTER_INDEX - WIDTH - 1] == 0.0, "no diagonal transfer reaches the northwest neighbor")
	history.undo()
	expect(terrain.get_heights() == spire, "Thermal undo restores the source spike and neighbors")
	thickness.value = 1024
	tap()
	expect(terrain.get_heights() == result, "Surface Thickness leaves a height-only erosion pass unchanged")
	history.undo()
	terrain.scale.y = 2.0
	await frames(3)
	tap()
	expect(terrain.get_heights() == result, "Thermal threshold and transported amounts stay in local packed units under vertical scale")
	history.undo()
	expect(terrain.get_heights() == spire, "scaled Thermal preserves exact undo")
	terrain.scale.y = 1.0
	terrain.set_height_region_mask(Rect2(CENTER - Vector2.ONE * PITCH * 0.25, Vector2.ONE * PITCH * 0.5), false)
	terrain.set_height_region_mask_enabled(true)
	await frames(3)
	tap()
	var masked := terrain.get_heights()
	expect(masked[CENTER_INDEX] == 5.75 and masked[CENTER_INDEX - 1] == 0.5625 and masked[CENTER_INDEX + 1] == 0.5625,
			"A masked source can send material to unselected cardinal neighbors without eroding those neighbors again")
	history.undo()
	expect(terrain.get_heights() == spire, "Undo restores the unselected receivers too")
	set_brush_radius(20.0)
	select_option(mode, 2)
	tap(120.0, CENTER, false, 0.0)
	var zero_pressure := terrain.get_heights()
	expect(zero_pressure[CENTER_INDEX] == 8.0 - 4.0 * HEIGHT_UNIT and zero_pressure[CENTER_INDEX - 1] == 0.0,
			"Zero pen pressure suppresses Thermal transport but keeps the post-noise dose (got %.8f m)" % zero_pressure[CENTER_INDEX])
	if zero_pressure != spire:
		history.undo()
	expect(terrain.get_heights() == spire, "Zero-pressure Thermal post-noise is undoable")
	set_brush_radius(4.0)
	select_option(mode, 0)
	await test_layer_hardness(hardness, threshold, mode, spire)
	terrain.clear_height_region_mask()
	terrain.set_heights(flat)
	await frames(3)


func test_layer_hardness(enabled: CheckBox, threshold: SpinBox, noise_mode: OptionButton, spire: PackedFloat32Array) -> void:
	var material := LegacySpecularMaterial3D.new()
	terrain.set_paint_layer_material(1, material)
	tabs.current_tab = 1
	await frames(3)
	var layer := find_control("TerrainPaintPalette") as ItemList
	var field := find_control("TerrainPaintLayerHardness") as SpinBox
	if not expect(layer != null and field != null, "Paint exposes the selected target's hardness"):
		tabs.current_tab = 0
		return
	expect(pick_paint_target(layer, &"layer_1"), "Select Layer 1 in the target list")
	field.value = 1.0
	expect(terrain.get_paint_layer_hardness() == Vector4(0, 1, 0, 0), "The Paint control edits Layer 1 hardness only")
	history.undo()
	expect(terrain.get_paint_layer_hardness() == Vector4.ZERO and field.value == 0.0, "Undo refreshes the selected layer's visible value")
	history.redo()
	var packed := PackedScene.new()
	if expect(packed.pack(terrain) == OK, "Scene serialization accepts authored layer hardness"):
		var restored := packed.instantiate() as CrimsonTerrain
		expect(restored != null and restored.get_paint_layer_hardness() == Vector4(0, 1, 0, 0), "The hardness value persists through scene packaging")
		if restored != null:
			restored.free()
	tabs.current_tab = 0
	select_tool("Erosion")
	enabled.button_pressed = true
	strength.value = 0.5
	expect(set_weight_map(&"layer_1", 128), "Seed a half-covered hard layer on the authored grid")
	await frames(3)
	tap()
	var blend := terrain.get_heights()
	expect(blend[CENTER_INDEX] == 8.0 - 239.0 * HEIGHT_UNIT and blend[CENTER_INDEX + 1] == 59.0 * HEIGHT_UNIT,
			"A painted weight of 128/255 on a hard layer removes 239 packed height units with 59 deposited per outlet")
	history.undo()
	expect(terrain.get_heights() == spire, "Hardness-weighted transport supports exact undo")
	expect(set_weight_map(&"layer_1", 255), "Seed a fully covered hard layer")
	await frames(3)
	tap()
	expect(terrain.get_heights() == spire, "A fully hard covered source resists all thermal transport")
	select_option(noise_mode, 1)
	threshold.value = 64.0
	strength.value = 1.0
	tap()
	var after := terrain.get_heights()
	expect(after[CENTER_INDEX] == 8.0 + 2.0 * HEIGHT_UNIT and after[CENTER_INDEX + 1] == 0.0,
			"The post-erosion noise still applies on a fully hard painted source")
	expect(weight_at_center(&"layer_1") == 255, "Height-target erosion does not transfer paint weights")
	history.undo()

	tabs.current_tab = 1
	terrain.set_paint_target_material(&"bare_stone", LegacySpecularMaterial3D.new())
	await frames(3)
	var named := find_control("TerrainPaintPalette") as ItemList
	if expect(named != null and pick_paint_target(named, &"bare_stone"), "Paint exposes the named hard-rock target"):
		field.value = 1.0
		expect(terrain.get_paint_target_hardness(&"bare_stone") == 1.0, "The same control edits hardness on a named target")
		history.undo()
		expect(terrain.get_paint_target_hardness(&"bare_stone") == 0.0 and field.value == 0.0, "Undo resets only the selected named hardness")
		history.redo()
		var named_scene := PackedScene.new()
		if expect(named_scene.pack(terrain) == OK, "Scene serialization accepts a named hard target"):
			var restored := named_scene.instantiate() as CrimsonTerrain
			expect(restored != null and restored.get_paint_target_hardness(&"bare_stone") == 1.0, "The named hardness persists through scene packaging")
			if restored != null:
				restored.free()
		tabs.current_tab = 0
		select_tool("Erosion")
		select_option(noise_mode, 0)
		strength.value = 0.5
		set_weight_map(&"layer_1", 0)
		expect(set_weight_map(&"bare_stone", 128), "Seed the same half coverage on a named material")
		await frames(3)
		tap()
		expect(terrain.get_heights() == blend, "Named material weights resist thermal transport exactly like the built-in target")
		history.undo()
	enabled.button_pressed = false
	terrain.clear_height_region_mask()


func test_hydro() -> void:
	var rain := find_control("TerrainHydroRainfall") as SpinBox
	var capacity := find_control("TerrainHydroSedimentCapacity") as SpinBox
	var iterations := find_control("TerrainHydroIterations") as SpinBox
	var scale := find_control("TerrainHydroRainWavelength") as SpinBox
	var mode := find_control("TerrainHydroRainDirection") as OptionButton
	var smooth := find_control("TerrainHydroDetailSmoothing") as CheckBox
	var detail := find_control("TerrainHydroDetailScaleNormalized") as SpinBox
	var detail_slider := find_control("TerrainHydroDetailScaleNormalizedSlider") as HSlider
	if not expect((select_tool("Hydraulic Erosion") or select_tool("Hydro Erosion")) and rain != null and capacity != null and iterations != null
			and scale != null and mode != null and smooth != null and detail != null and detail_slider != null, "Hydraulic Erosion tool and settings exist"):
		return
	expect(rain.value == 128.0 and is_equal_approx(capacity.value, 0.3) and iterations.value == 75.0 and scale.value == 60.0 and mode.get_selected_id() == 0 and smooth.button_pressed, "Hydro defaults match source settings")
	expect(is_equal_approx(detail.value, 0.01) and detail.suffix.is_empty() and detail_slider.editable,
			"Hydro Detail Scale defaults to a normalized 0.01 with smoothing enabled")
	check_slider_range(iterations, 1.0, 150.0)
	check_slider_range(rain, 1.0, 256.0)
	check_slider_range(scale, 1.1, 256.0)
	check_slider_range(capacity, 0.1, 1.0)
	check_slider_range(detail, 0.0, 0.99)
	capacity.value = 0.3125
	scale.value = 63.8125
	expect(capacity.value == 0.3125 and scale.value == 63.8125, "Capacity and rainfall scale preserve precise authored values")
	capacity.value = 0.3
	set_brush_radius(0.3)
	strength.value = 0.3
	iterations.value = 1.0
	scale.value = 1.0
	select_option(mode, 1)
	smooth.button_pressed = false
	expect(detail.is_visible_in_tree() and not detail.editable and not detail_slider.editable,
			"Unchecking Hydro Detail Smooth leaves the value visible and disables both inputs")
	tap()
	var result := terrain.get_heights()
	expect(absf(result[CENTER_INDEX] + HEIGHT_UNIT) < 0.00001, "one rain pass dissolves two height units and redeposits one (got %.8f m)" % result[CENTER_INDEX])
	expect(result[CENTER_INDEX + 1] == 0 and result[CENTER_INDEX + WIDTH] == 0, "single-sample hydro applies no unmasked height edits outside its radius")
	history.undo()
	expect(terrain.get_heights() == flat, "Hydro undo restores the original water-cut sample")
	terrain.scale.y = 2.0
	await frames(3)
	tap()
	expect(terrain.get_heights() == result, "Hydro rainfall, sediment and height transfer retain local packed units under vertical scale")
	history.undo()
	expect(terrain.get_heights() == flat, "scaled Hydro preserves exact undo")
	terrain.scale.y = 1.0
	select_option(mode, 0)
	tap()
	expect(terrain.get_heights() == flat, "The signed rain distribution seeds no water at a zero Perlin sample")
	select_option(mode, 1)
	iterations.value = 4.0
	tap()
	expect(terrain.get_heights() == flat, "Four hydraulic passes evaporate the remaining water and redeposit its final sediment unit")
	iterations.value = 1.0
	strength.value = 1.0
	await frames(3)
	tap(120.0, Vector2(0.0, CENTER.y))
	var at_edge := terrain.get_heights()
	expect(at_edge[128 * WIDTH] == -HEIGHT_UNIT and at_edge[128 * WIDTH + 1] == 0.0,
			"At a world edge, the clamped halo gives eight runoff directions and one packed height unit removed")
	history.undo()
	expect(terrain.get_heights() == flat, "Undo restores the terrain edge")
	terrain.set_inactive_terrain_components([Vector2i(1, 0)])
	await frames(3)
	tap(120.0, Vector2(CENTER.x - 0.01, CENTER.y))
	var at_sparse_edge := terrain.get_heights()
	expect(at_sparse_edge[CENTER_INDEX] == at_edge[128 * WIDTH] and at_sparse_edge[CENTER_INDEX + 1] == 0.0,
			"Deleting an outer component gives the new edge the same runoff halo as a true outer border (got %.8f m)" % at_sparse_edge[CENTER_INDEX])
	if at_sparse_edge != flat:
		history.undo()
	expect(terrain.get_heights() == flat, "Sparse-edge Hydraulic Undo restores both active and hidden heights")
	terrain.set_inactive_terrain_components([])
	await frames(3)

	set_brush_radius(4.0)
	strength.value = 0.3
	select_option(mode, 0)
	smooth.button_pressed = true
	var spire := flat.duplicate()
	spire[CENTER_INDEX] = 8.0
	terrain.set_heights(spire)
	await frames(3)
	tap()
	result = terrain.get_heights()
	expect(result[CENTER_INDEX] < 8.0 and result[CENTER_INDEX + 1] > 0.0, "Hydro Detail Smoothing redistributes height even when patchy rain seeds zero water")
	var quantized := true
	for index in range(result.size()):
		var encoded := result[index] * 128.0
		if encoded != roundf(encoded):
			quantized = false
			break
	expect(quantized, "Hydro Detail Smoothing writes packed uint16 deltas rather than fractional simulated heights")
	history.undo()
	expect(terrain.get_heights() == spire, "Hydro smoothing Undo restores the whole source field")
	detail.value = 0.99
	tap()
	expect(terrain.get_heights()[CENTER_INDEX] < result[CENTER_INDEX],
			"A larger normalized detail scale removes more high-frequency height detail")
	history.undo()
	detail.value = 0.01
	strength.value = 0.0
	smooth.button_pressed = false
	tap()
	expect(terrain.get_heights() == spire, "Zero Hydraulic strength leaves height unchanged with Detail Smooth off")
	smooth.button_pressed = true
	tap()
	var smooth_only := terrain.get_heights()
	expect(smooth_only == result, "Zero Hydraulic strength still applies the full Detail Smooth pass")
	if smooth_only != spire:
		history.undo()
	strength.value = 0.3
	tap(120.0, CENTER, false, 0.0)
	var zero_pressure := terrain.get_heights()
	expect(zero_pressure == result, "Zero pen pressure still applies the full Hydraulic Detail Smooth pass")
	if zero_pressure != spire:
		history.undo()
	expect(terrain.get_heights() == spire, "Hydraulic Detail Smooth remains undoable at zero strength or pressure")


func test_hydro_alpha_rain() -> void:
	var shape := find_control("TerrainSculptBrushShape") as OptionButton
	var texture := find_control("TerrainSculptBrushTexture") as EditorResourcePicker
	var channel := find_control("TerrainSculptBrushTextureChannel") as OptionButton
	var auto_rotate := find_control("TerrainSculptBrushAutoRotate") as CheckBox
	if not expect(select_tool("Hydro Erosion") and shape and texture and channel and auto_rotate,
			"Hydraulic Erosion accepts an Alpha brush stamp"):
		return
	var old_shape := shape.get_selected_id()
	var old_texture := texture.edited_resource
	var old_channel := channel.get_selected_id()
	var old_rotation := auto_rotate.button_pressed
	select_option(shape, shape.get_item_index(CrimsonTerrain.SCULPT_BRUSH_ALPHA))
	select_option(channel, channel.get_item_index(0))
	auto_rotate.button_pressed = false
	(find_control("TerrainHydroRainfall") as SpinBox).value = 128
	(find_control("TerrainHydroSedimentCapacity") as SpinBox).value = 0.3
	(find_control("TerrainHydroIterations") as SpinBox).value = 1
	(find_control("TerrainHydroRainWavelength") as SpinBox).value = 1
	select_option(find_control("TerrainHydroRainDirection") as OptionButton, 1)
	(find_control("TerrainHydroDetailSmoothing") as CheckBox).button_pressed = false
	set_brush_radius(0.3)
	strength.value = 0.3
	terrain.set_heights(flat)
	await frames(3)

	var mask := Image.create_empty(8, 8, false, Image.FORMAT_RGB8)
	mask.fill(Color(0.5, 0.5, 0.5))
	texture.edited_resource = ImageTexture.create_from_image(mask)
	var version := history.get_version()
	tap()
	expect(terrain.get_heights() == flat and history.get_version() == version, "Partial Alpha coverage seeds no initial hydraulic rain")
	mask.fill(Color.WHITE)
	texture.edited_resource = ImageTexture.create_from_image(mask)
	tap()
	var full := terrain.get_heights()
	var expected := flat.duplicate()
	expected[CENTER_INDEX] = -HEIGHT_UNIT
	expect(full == expected, "Full Alpha coverage seeds the same one-unit hydraulic result as a fully covered Circle")
	if full != flat:
		history.undo()
	expect(terrain.get_heights() == flat, "The Alpha-based hydraulic result is undoable")
	texture.edited_resource = old_texture
	auto_rotate.button_pressed = old_rotation
	select_option(channel, channel.get_item_index(old_channel))
	select_option(shape, shape.get_item_index(old_shape))


func asymmetrical_heightfield(grid: Array) -> PackedFloat32Array:
	var data := flat.duplicate()
	for index in grid.size():
		var offset := Vector2i(index % 5 - 2, floori(index / 5.0) - 2)
		data[CENTER_INDEX + offset.y * WIDTH + offset.x] = grid[index] * HEIGHT_UNIT
	return data


func test_asymmetric_erosion() -> void:
	const BEFORE := [0, 120, 30, -53, 0, -26, 117, 249, -64, 101, 35, 0, 1024, 314, 72, 68, -18, 187, 43, -23, 30, -80, 44, 7, 95]
	const HYDRAULIC := [0, 120, 30, -53, 0, -26, 117, 220, -64, 101, 35, -20, 999, 286, 72, 68, -18, 159, 43, -23, 30, -80, 44, 7, 95]
	const THERMAL := [0, 120, 135, -53, 0, -26, 176, 194, 146, 101, 90, 155, 204, 192, 152, 68, 121, 144, 189, -23, 30, -80, 125, 7, 95]
	var steep := asymmetrical_heightfield(BEFORE)
	terrain.set_heights(steep)
	var falloff := find_control("TerrainSculptFalloff") as SpinBox
	var old_falloff := falloff.value
	falloff.value = 0.0
	set_brush_radius(0.51)
	strength.value = 0.8

	select_tool("Hydro Erosion")
	(find_control("TerrainHydroRainfall") as SpinBox).value = 512
	(find_control("TerrainHydroSedimentCapacity") as SpinBox).value = 0.9
	(find_control("TerrainHydroIterations") as SpinBox).value = 4
	(find_control("TerrainHydroRainWavelength") as SpinBox).value = 1
	select_option(find_control("TerrainHydroRainDirection") as OptionButton, 1)
	(find_control("TerrainHydroDetailSmoothing") as CheckBox).button_pressed = false
	await frames(3)
	tap()
	expect(terrain.get_heights() == asymmetrical_heightfield(HYDRAULIC),
			"Four hydraulic passes match the independent packed oracle at all 25 asymmetric source and neighbor samples")
	history.undo()
	expect(terrain.get_heights() == steep, "Hydraulic Undo restores the entire asymmetric heightfield")

	select_tool("Erosion")
	(find_control("TerrainErosionThreshold") as SpinBox).value = 64
	(find_control("TerrainErosionIterations") as SpinBox).value = 3
	(find_control("TerrainErosionNoiseScale") as SpinBox).value = 1
	select_option(find_control("TerrainErosionNoiseDirection") as OptionButton, 0)
	(find_control("TerrainErosionUseLayerHardness") as CheckBox).button_pressed = false
	tap()
	expect(terrain.get_heights() == asymmetrical_heightfield(THERMAL),
			"Three thermal passes match the independent packed oracle at all 25 asymmetric source and neighbor samples")
	history.undo()
	expect(terrain.get_heights() == steep, "Thermal Undo restores the entire asymmetric heightfield")
	falloff.value = old_falloff


func set_weight_map(layer: StringName, value: int) -> bool:
	var bytes := PackedByteArray()
	bytes.resize(WIDTH * DEPTH)
	bytes.fill(value)
	var map := Image.create_from_data(WIDTH, DEPTH, false, Image.FORMAT_L8, bytes)
	return terrain.set_paint_target_image(layer, map)


func weight_at_center(layer: StringName) -> int:
	var map := terrain.get_paint_target_image(layer)
	return map.get_data()[CENTER_INDEX] if map != null else -1


func test_weight_noise() -> void:
	terrain.set_heights(flat)
	tabs.current_tab = 1
	await frames(3)
	var tool := find_control("TerrainPaintTool") as OptionButton
	var layer := find_control("TerrainPaintPalette") as ItemList
	var mode := find_control("TerrainPaintNoiseDirection") as OptionButton
	var scale := find_control("TerrainPaintNoiseWavelength") as SpinBox
	var brush := find_control("TerrainPaintRadius") as SpinBox
	var paint_strength := find_control("TerrainPaintStrength") as SpinBox
	var target := find_control("TerrainPaintUseTargetValue") as CheckBox
	var opacity := find_control("TerrainPaintOpacity") as SpinBox
	var restriction := find_control("TerrainPaintRestriction") as OptionButton
	if not expect(tool != null and layer != null and mode != null and scale != null and brush != null and paint_strength != null and target != null and opacity != null and restriction != null,
			"Paint exposes its Noise tool and shared weight target controls"):
		return
	expect(pick_paint_target(layer, &"layer_1"), "Select Layer 1 in the target list")
	select_option(tool, tool.get_item_index(3))
	expect(mode.get_selected_id() == 0 and scale.value == 128.0, "Weight Noise defaults to Both and 128 samples")
	scale.value = 1.0
	brush.value = 0.30 if brush.suffix.contains("m") else 30.0
	paint_strength.value = 0.3
	expect(set_weight_map(&"layer_1", 64) and set_weight_map(&"layer_2", 32), "Seed independent authored paint target bytes")
	tap()
	expect(weight_at_center(&"layer_1") == 64, "Both gives zero noise at exact lattice coordinates with a scale of one")
	select_option(mode, 1)
	tap(120.0, CENTER, true)
	expect(weight_at_center(&"layer_1") == 82, "Add applies gamma-adjusted weight noise and keeps its mode with Shift held")
	expect(weight_at_center(&"layer_2") == 32 and terrain.get_heights() == flat, "Weight Noise changes only its selected paint target")
	history.undo()
	expect(weight_at_center(&"layer_1") == 64, "Undo restores the original independent target byte")
	history.redo()
	expect(weight_at_center(&"layer_1") == 82, "Redo restores the added weight noise")
	history.undo()
	select_option(mode, 2)
	tap()
	expect(weight_at_center(&"layer_1") == 45, "Subtract truncates the resulting positive byte after applying the negative noise")
	history.undo()
	target.button_pressed = true
	opacity.value = 80.0
	select_option(mode, 1)
	tap()
	expect(weight_at_center(&"layer_1") == 75, "Target Add uses unmodified strength and rounds the blend toward 102")
	history.undo()
	opacity.value = 200.0
	tap()
	expect(opacity.max_value == 1000.0 and weight_at_center(&"layer_1") == 121, "Typed target weights above 100% affect Noise before byte saturation")
	history.undo()
	opacity.value = 80.0
	select_option(mode, 2)
	tap()
	expect(weight_at_center(&"layer_1") == 64, "Target Subtract skips a value already below its noise threshold")
	expect(set_weight_map(&"layer_1", 224), "Seed a value above the target noise threshold")
	tap()
	expect(weight_at_center(&"layer_1") == 195, "Target Subtract adds the unused target fraction to its destination")
	history.undo()
	select_option(mode, 1)
	tap()
	expect(weight_at_center(&"layer_1") == 224, "Target Add skips a value already above its noise threshold")
	select_option(mode, 0)
	tap()
	expect(weight_at_center(&"layer_1") == 187, "Target Both may lower a value to approach the same noise destination")
	history.undo()
	target.button_pressed = false
	expect(set_weight_map(&"layer_1", 250), "Seed a weight just below the byte ceiling")
	select_option(mode, 1)
	tap()
	expect(weight_at_center(&"layer_1") == 255, "Additive weight Noise saturates at 255")
	history.undo()
	select_option(restriction, 3)
	tap()
	expect(weight_at_center(&"layer_1") == 250, "Component allow-list restrictions apply to Noise")
	terrain.set_paint_component_allowed(&"layer_1", Vector2i.ZERO, true)
	terrain.set_paint_component_allowed(&"layer_1", Vector2i(1, 0), true)
	tap()
	expect(weight_at_center(&"layer_1") == 255, "An allowed component can receive weight Noise")
	select_option(restriction, 0)
	var falloff := find_control("TerrainPaintFalloff") as SpinBox
	var old_falloff := falloff.value
	falloff.value = 0.0
	brush.value = 800.0
	paint_strength.value = 0.37
	scale.value = NOISE_ORACLE_SCALE
	var untargeted := [PackedByteArray([65, 59, 72, 71]), PackedByteArray([93, 88, 100, 99]), PackedByteArray([36, 31, 43, 42])]
	var targeted := [PackedByteArray([80, 72, 89, 88]), PackedByteArray([80, 72, 89, 88]), PackedByteArray([190, 183, 199, 198])]
	for target_mode: bool in [false, true]:
		target.button_pressed = target_mode
		for index in untargeted.size():
			var starting_weight := 224 if target_mode and index == 2 else 64
			if not expect(set_weight_map(&"layer_1", starting_weight), "Seed weight-noise reference data"):
				continue
			select_option(mode, index)
			tap()
			var raw := terrain.get_paint_target_image(&"layer_1").get_data()
			var actual := PackedByteArray()
			for offset in NOISE_ORACLE_OFFSETS:
				actual.push_back(raw[CENTER_INDEX + offset.y * WIDTH + offset.x])
			var expected: PackedByteArray = targeted[index] if target_mode else untargeted[index]
			expect(actual == expected, "Weight Noise mode %d matches every source byte at fractional wavelength (Use Target Weight = %s, got %s)"
				% [index, target_mode, actual])
	falloff.value = old_falloff
	brush.value = 30.0
	scale.value = 1.0
	paint_strength.value = 1.0
	opacity.value = 100.0
	select_option(mode, 0)
	expect(set_weight_map(&"layer_1", 64), "Seed a source byte for a half-integer target")
	tap()
	expect(weight_at_center(&"layer_1") == 128, "Targeted Weight Noise rounds an exact 127.5-byte result up to 128")
	paint_strength.value = 0.0
	select_option(mode, 1)
	expect(set_weight_map(&"layer_1", 64), "Seed a source byte for zero-gamma Noise")
	var saved_gamma: float = ProjectSettings.get_setting(PAINT_GAMMA, 2.2)
	ProjectSettings.set_setting(PAINT_GAMMA, 0.0)
	target.button_pressed = false
	tap()
	expect(weight_at_center(&"layer_1") == 255, "Untargeted Weight Noise applies the full exponent-zero dose at zero strength")
	if weight_at_center(&"layer_1") == 255:
		history.undo()
	target.button_pressed = true
	tap()
	expect(weight_at_center(&"layer_1") == 64, "Targeted Weight Noise continues to use raw strength and leaves zero-strength input unchanged")
	ProjectSettings.set_setting(PAINT_GAMMA, saved_gamma)
	target.button_pressed = false
	paint_strength.value = 0.3


func pick_paint_target(palette: ItemList, target: StringName) -> bool:
	for row in palette.item_count:
		if StringName(palette.get_item_metadata(row)) == target:
			palette.select(row)
			palette.item_selected.emit(row)
			return true
	return false


func test_active_layer_hardness() -> void:
	tabs.current_tab = 0
	await frames(3)
	var threshold := find_control("TerrainErosionThreshold") as SpinBox
	var erosion_iterations := find_control("TerrainErosionIterations") as SpinBox
	var scale := find_control("TerrainErosionNoiseScale") as SpinBox
	var noise_mode := find_control("TerrainErosionNoiseDirection") as OptionButton
	var hardness := find_control("TerrainErosionUseLayerHardness") as CheckBox
	if not expect(select_tool("Erosion") and threshold and erosion_iterations and scale and noise_mode and hardness, "Find native controls for edit-layer hardness"):
		return
	threshold.value = 64
	erosion_iterations.value = 1
	scale.value = 1
	strength.value = 0.5
	set_brush_radius(4.0)
	select_option(noise_mode, 0)
	hardness.button_pressed = true
	terrain.set_paint_target_hardness(&"layer_1", 1.0)
	terrain.set_paint_target_hardness(&"bare_stone", 0.0)
	var spike := flat.duplicate()
	spike[CENTER_INDEX] = 8.0
	terrain.set_heights(spike)
	expect(set_weight_map(&"layer_1", 255), "Seed a fully hard visible bottom layer")
	expect(terrain.enable_height_edit_layers(), "Enable stacked height and weight data")
	var lower := terrain.get_active_height_edit_layer()
	var upper := terrain.add_height_edit_layer("Erosion source")
	if not expect(upper > 0 and terrain.get_active_height_edit_layer() == upper, "Select an empty top edit layer"):
		return
	expect(weight_at_center(&"layer_1") == 255, "Confirm the visible composite still contains the hard paint")
	terrain.set_height_region_mask(Rect2(CENTER - Vector2.ONE * PITCH * 0.25, Vector2.ONE * PITCH * 0.5), false)
	terrain.set_height_region_mask_enabled(true)
	await frames(8)
	tap()
	var eroded := terrain.get_heights()
	expect(eroded[CENTER_INDEX] == 4.25 and eroded[CENTER_INDEX + 1] == 0.9375,
		"An empty active weight source erodes despite hard paint underneath (got %.8f m)" % eroded[CENTER_INDEX])
	if eroded != spike:
		history.undo()
	expect(terrain.get_heights() == spike, "Undo restores the combined source slope")

	expect(terrain.select_height_edit_layer(lower) and set_weight_map(&"layer_1", 0), "Clear the lower layer's hard paint")
	expect(terrain.select_height_edit_layer(upper), "Switch back to the selected upper source")
	expect(set_weight_map(&"layer_1", 255), "Paint hardness on the active edit layer")
	expect(terrain.set_paint_edit_layer_alpha(upper, 0.0), "Set the active layer's paint composite alpha to zero")
	expect(weight_at_center(&"layer_1") == 0, "Confirm no hard paint is present in the visible composite")
	await frames(4)
	tap()
	expect(terrain.get_heights() == spike, "The active raw hard paint protects height even when the paint composite alpha is zero")


func test_hydro_edit_layers() -> void:
	terrain.clear_height_region_mask()
	var combined := find_control("TerrainEditLayersCombined") as CheckBox
	if not expect(select_tool("Hydro Erosion") and combined, "Hydraulic Erosion exposes the Combined Layers setting"):
		return
	var edit_layer := terrain.get_active_height_edit_layer()
	var base := terrain.get_height_edit_layer_input(edit_layer)
	if not expect(base.size() == flat.size() and base[CENTER_INDEX] == 8.0 and terrain.set_height_edit_layer_alpha(edit_layer, 0.5),
			"Hydraulic edit layer sits above an eight-metre spike and has half opacity"):
		return
	var upper_layer := terrain.add_height_edit_layer("Visible upper surface", 1)
	var upper_surface := flat.duplicate()
	upper_surface.fill(18.0)
	if not expect(upper_layer > 0 and terrain.write_height_edit_layer_surface(upper_layer, upper_surface) == OK
			and terrain.select_height_edit_layer(edit_layer), "Keep a visible higher layer above the selected Hydraulic source"):
		return
	(find_control("TerrainHydroRainfall") as SpinBox).value = 512
	(find_control("TerrainHydroSedimentCapacity") as SpinBox).value = 0.9
	(find_control("TerrainHydroIterations") as SpinBox).value = 1
	(find_control("TerrainHydroRainWavelength") as SpinBox).value = 1
	select_option(find_control("TerrainHydroRainDirection") as OptionButton, 1)
	(find_control("TerrainHydroDetailSmoothing") as CheckBox).button_pressed = false
	set_brush_radius(0.3)
	strength.value = 0.8
	await frames(4)
	var initial_state := terrain.get_height_edit_layer_state()
	combined.button_pressed = true
	tap()
	var prefix := terrain.get_height_edit_layer_input(upper_layer)
	expect(prefix[CENTER_INDEX] == 8.0 - 28.0 * HEIGHT_UNIT and terrain.get_heights() == upper_surface,
			"Combined Hydraulic cuts 28 packed units from its visible prefix beneath the higher layer")
	expect(terrain.get_height_edit_layer_input(edit_layer) == base, "Combined Hydraulic preserves the lower source")
	if terrain.get_height_edit_layer_state() != initial_state:
		history.undo()
	expect(terrain.get_height_edit_layer_state() == initial_state, "Hydraulic Undo restores the exact layered state")

	combined.button_pressed = false
	tap()
	prefix = terrain.get_height_edit_layer_input(upper_layer)
	expect(prefix[CENTER_INDEX] == 8.0 - 13.0 * HEIGHT_UNIT and terrain.get_heights() == upper_surface,
			"Raw Hydraulic removes 26 units from its own flat layer, contributing 13 at half opacity")
	if terrain.get_height_edit_layer_state() != initial_state:
		history.undo()
	expect(terrain.get_height_edit_layer_state() == initial_state, "Raw Hydraulic Undo restores the exact layered state")
	combined.button_pressed = true
