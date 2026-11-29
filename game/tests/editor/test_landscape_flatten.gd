extends SceneTree

# Run with the Crimson editor in a fresh test project. The fixture creates its
# own scene and height data so the project's assets cannot affect the results.
const WIDTH := 129
const DEPTH := 65
const START := Vector2(18, 32)
const DEST := Vector2(34, 32)
const TICK := 1.0 / 128.0

var failed := 0
var terrain: CrimsonTerrain
var camera: Camera3D
var viewport_input: Control
var mode: OptionButton
var reference: Control
var fixed_height: SpinBox
var slope: CheckBox
var pick_each: CheckBox
var strength: SpinBox
var interval: SpinBox
var terrace_smoothness: SpinBox

func _initialize() -> void:
	run.call_deferred()

func check(condition: bool, label: String) -> bool:
	print("FLATTEN ", "PASS " if condition else "FAIL ", label)
	if not condition:
		failed += 1
	return condition

func frames(count: int) -> void:
	for i in count:
		await process_frame

func make_scene() -> String:
	var name := str(Time.get_ticks_usec())
	var scene := Node3D.new()
	root.add_child(scene)
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = "res://flatten-packed-" + name
	ground.sculpt_resolution = 64
	ground.show_terrain_overview = true
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	if not ground.create_flat(Vector2i(2, 1), 64, 64) or ground.save_terrain() != OK:
		scene.free()
		return ""
	var packed := PackedScene.new()
	if packed.pack(scene) != OK:
		scene.free()
		return ""
	scene.free()
	var path := "res://flatten-packed-" + name + ".tscn"
	if ResourceSaver.save(packed, path) != OK:
		return ""
	return path

func pixel(point: Vector2) -> Vector2:
	return camera.unproject_position(terrain.to_global(Vector3(point.x, 0, point.y)))

func button(point: Vector2, pressed: bool, pen_pressure := -1.0, modifiers := false) -> void:
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
	event.pressed = pressed
	event.position = pixel(point)
	event.global_position = viewport_input.get_global_rect().position + event.position
	event.pen_pressure = pen_pressure
	event.shift_pressed = modifiers
	event.ctrl_pressed = modifiers
	viewport_input.gui_input.emit(event)

func move(from: Vector2, to: Vector2, pen_pressure := -1.0, modifiers := false) -> void:
	var event := InputEventMouseMotion.new()
	event.button_mask = MOUSE_BUTTON_MASK_LEFT
	event.position = pixel(to)
	event.global_position = viewport_input.get_global_rect().position + event.position
	event.relative = event.position - pixel(from)
	event.pressure = pen_pressure if pen_pressure >= 0.0 else 1.0
	event.pen_pressure = pen_pressure
	event.shift_pressed = modifiers
	event.ctrl_pressed = modifiers
	viewport_input.gui_input.emit(event)

func hover(point: Vector2) -> void:
	var event := InputEventMouseMotion.new()
	event.position = pixel(point)
	event.global_position = viewport_input.get_global_rect().position + event.position
	viewport_input.gui_input.emit(event)

func drag(start: Vector2, finish: Vector2) -> void:
	button(start, true)
	move(start, finish)
	button(finish, false)

func stamp(at: Vector2) -> void:
	button(at, true)
	button(at, false)

func sample(x: int, z: int) -> float:
	return terrain.get_heights()[z * WIDTH + x]

func toggle(control: BaseButton, value: bool) -> void:
	control.button_pressed = value

func choose(control: OptionButton, id: int) -> void:
	var index := control.get_item_index(id)
	control.select(index)
	control.item_selected.emit(index)

func set_fixed(enabled: bool) -> void:
	if reference is OptionButton:
		choose(reference, 1 if enabled else 0)
	else:
		toggle(reference as BaseButton, enabled)

func is_fixed() -> bool:
	if reference is OptionButton:
		return (reference as OptionButton).get_selected_id() == 1
	return (reference as BaseButton).button_pressed

func fill(value: float) -> PackedFloat32Array:
	var data := terrain.get_heights()
	data.fill(value)
	return data

func stepped() -> PackedFloat32Array:
	var data := fill(12)
	for z in DEPTH:
		for x in 25:
			data[z * WIDTH + x] = 2.0
	return data

func native_radius(field: SpinBox, metres: float) -> float:
	return metres if field.suffix.contains("m") else metres * 100.0

func run() -> void:
	await frames(25)
	var scene := make_scene()
	if not check(not scene.is_empty(), "create and save isolated 1 m terrain"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(scene)
	await frames(35)
	var scene_root := EditorInterface.get_edited_scene_root()
	terrain = scene_root.get_node_or_null("Terrain") as CrimsonTerrain if scene_root != null else null
	if not check(terrain != null, "load the isolated terrain into the editor"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(35)
	var gui := EditorInterface.get_base_control()
	var edit := gui.find_child("EditTerrain", true, false) as Button
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	var radius := gui.find_child("TerrainBrushRadius", true, false) as SpinBox
	strength = gui.find_child("TerrainBrushStrength", true, false) as SpinBox
	var falloff := gui.find_child("TerrainSculptFalloff", true, false) as SpinBox
	var palette := gui.find_child("TerrainSculptTools", true, false)
	mode = gui.find_child("TerrainFlattenMode", true, false) as OptionButton
	reference = gui.find_child("TerrainFlattenReference", true, false) as Control
	fixed_height = gui.find_child("TerrainFlattenTarget", true, false) as SpinBox
	slope = gui.find_child("TerrainFlattenMatchSlope", true, false) as CheckBox
	pick_each = gui.find_child("TerrainFlattenPickEachApply", true, false) as CheckBox
	interval = gui.find_child("TerrainTerraceInterval", true, false) as SpinBox
	terrace_smoothness = gui.find_child("TerrainTerraceSmoothness", true, false) as SpinBox
	var brush_controls_found := edit != null and tabs != null and radius != null and strength != null and falloff != null and palette != null
	var target_controls_found := mode != null and reference != null and fixed_height != null and slope != null and pick_each != null
	if not check(brush_controls_found and target_controls_found and interval != null and terrace_smoothness != null, "native editor controls found"):
		quit(1)
		return
	edit.button_pressed = true
	tabs.current_tab = 0
	var flatten_button: Button
	for item in palette.get_children():
		if item is Button and item.text == "Flatten":
			flatten_button = item
			break
	if not check(flatten_button != null, "Flatten is available in the native Sculpt palette"):
		quit(1)
		return
	flatten_button.pressed.emit()
	check(mode.get_selected_id() == 0 and not is_fixed() and not slope.button_pressed and not pick_each.button_pressed, "default mode samples the first click and supports both directions")
	check(fixed_height.suffix.is_empty() and interval.suffix.is_empty() and terrace_smoothness.suffix.is_empty()
		and fixed_height.value == 0.0 and interval.value == 1.0 and is_equal_approx(terrace_smoothness.value, 0.0001),
		"default Flatten fields use unitless centimeter distances and normalized Terrace smoothing")
	check(interval.is_visible_in_tree() and terrace_smoothness.is_visible_in_tree(),
		"Both mode keeps the Terrace fields available before switching modes")
	await _test_flatten_numeric_sliders(gui)
	radius.value = native_radius(radius, 4)
	strength.value = 0.3
	falloff.value = 0.5 if falloff.max_value <= 1.0 else 50.0
	await frames(10)
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	viewport_input = container.get_parent().get_child(container.get_index() + 1) as Control
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 72
	camera.global_position = Vector3(28, 160, 32)
	camera.look_at(Vector3(28, 0, 32), Vector3(0, 0, -1))
	if not check(viewport_input != null and Rect2(Vector2.ZERO, viewport_input.size).has_point(pixel(START)) and Rect2(Vector2.ZERO, viewport_input.size).has_point(pixel(DEST)), "stroke inputs fit in the real 3D viewport"):
		quit(1)
		return
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))

	var flat := fill(6.25)
	terrain.set_heights(flat)
	check(terrain.save_terrain() == OK, "save flat baseline")
	set_fixed(false)
	choose(mode, 0)
	toggle(slope, false)
	toggle(pick_each, false)
	drag(START, DEST)
	check(terrain.get_heights() == flat and not terrain.has_unsaved_changes(), "uniform auto-target stroke leaves samples and terrain dirty flag unchanged")
	check(history != null and not history.has_undo(), "no-op Flatten creates no Undo entry")

	var micro := fill(6.25)
	micro[int(DEST.x) + WIDTH * int(DEST.y)] += 0.001
	micro[int(DEST.x) + 1 + WIDTH * int(DEST.y)] -= 0.001
	terrain.set_heights(micro)
	drag(START, DEST)
	check(terrain.get_heights() == micro, "sub-tick near-flat samples do not move when their packed height equals the click target")

	var step := stepped()
	terrain.set_heights(step)
	drag(START, DEST)
	check(sample(34, 32) == 9.0 and sample(18, 32) == 2.0, "one drag crosses a 2 m to 12 m step and lowers destination toward the original click")
	check(sample(39, 32) == 12.0, "outside the destination footprint stays unchanged")
	if check(history != null and history.has_undo(), "real drag has a native Undo entry"):
		history.undo()
		check(terrain.get_heights() == step, "Undo restores the full source heightfield")
		history.redo()
		check(sample(34, 32) == 9.0, "Redo restores the packed-height result")

	terrain.set_heights(step)
	strength.value = 1.0
	var version := history.get_version()
	button(START, true, 0.0)
	button(START, false, 0.0)
	check(terrain.get_heights() == step and history.get_version() == version, "a zero-pressure-only Flatten stroke creates no edit or Undo entry")
	button(START, true, 0.0, true)
	check(terrain.get_heights() == step, "a zero-pressure Flatten contact leaves the heightfield untouched")
	move(START, DEST, 1.0, true)
	button(DEST, false, 0.0, true)
	check(sample(34, 32) == 2.0, "Shift and Ctrl preserve the first zero-pressure sample for a later pressured dab")

	terrain.set_heights(step)
	strength.value = 0.0
	button(START, true)
	check(terrain.get_heights() == step, "zero tool strength still permits sampling without editing the terrain")
	strength.value = 1.0
	move(START, DEST)
	button(DEST, false)
	check(sample(34, 32) == 2.0, "a stroke starting at zero tool strength preserves its reference when strength increases")
	strength.value = 0.3

	terrain.set_heights(step)
	toggle(pick_each, true)
	button(START, true)
	move(START, DEST)
	await frames(1)
	button(DEST, false)
	check(terrain.get_heights() == step, "Pick Each Apply samples each disjoint dab instead of carrying the first click")
	toggle(pick_each, false)

	var interpolated := stepped()
	var start := Vector2(18.25, 32.5)
	interpolated[18 + WIDTH * 32] = 2
	interpolated[19 + WIDTH * 32] = 2 + TICK
	interpolated[18 + WIDTH * 33] = 2 + TICK
	interpolated[19 + WIDTH * 33] = 2 + 2 * TICK
	terrain.set_heights(interpolated)
	strength.value = 1.0
	drag(start, DEST)
	check(sample(34, 32) == 2.0, "fractional bilinear click target truncates to its lower packed height")

	terrain.set_heights(fill(12))
	set_fixed(true)
	check(slope.is_visible_in_tree(), "Fixed Elevation keeps Match Slope available for the next sampled stroke")
	toggle(slope, true)
	fixed_height.value = 0
	strength.value = 0.3
	stamp(DEST)
	check(sample(34, 32) == 8.3984375, "A fixed Both target lowers 12 m toward zero even while Match Slope is selected")
	toggle(slope, false)
	terrain.set_heights(fill(12))
	choose(mode, 1)
	stamp(DEST)
	check(sample(34, 32) == 12.0, "Raise Only does not lower a higher sample")
	fixed_height.value = native_radius(fixed_height, 13)
	stamp(DEST)
	check(sample(34, 32) == 12.3046875, "Raise Only uses Unreal ceil at 39 rising height units")
	terrain.set_heights(fill(12))
	choose(mode, 2)
	stamp(DEST)
	check(sample(34, 32) == 12.0, "Lower Only does not raise a lower sample")
	fixed_height.value = native_radius(fixed_height, 11)
	stamp(DEST)
	check(sample(34, 32) == 11.6953125, "Lower Only uses Unreal floor at 39 falling height units")

	terrain.set_heights(step)
	choose(mode, 0)
	fixed_height.value = native_radius(fixed_height, 8)
	check(pick_each.is_visible_in_tree(), "Pick Each Apply remains available with a fixed reference")
	toggle(pick_each, true)
	button(START, true)
	move(START, DEST)
	await frames(1)
	button(DEST, false)
	check(terrain.get_heights() == step, "Pick Each Apply overrides the fixed reference with the current dab")
	toggle(pick_each, false)

	var eyedropper := gui.find_child("TerrainFlattenPickTarget", true, false) as Button
	var show_grid := gui.find_child("TerrainFlattenTargetPreview", true, false) as CheckBox
	if check(eyedropper != null and show_grid != null and show_grid.button_pressed, "fixed reference shows the target preview by default"):
		var grid := terrain.get_node_or_null("TerrainFlattenTargetPlane") as MeshInstance3D
		if check(grid != null and grid.visible, "fixed reference displays a mesh grid in the real 3D viewport"):
			check(is_equal_approx(grid.global_position.y, 8.0), "preview grid sits at the fixed elevation")
			fixed_height.value = native_radius(fixed_height, 8.0 + TICK)
			check(is_equal_approx(grid.position.y, 8.0 + TICK), "a typed packed-height target moves the preview without a mouse event")
			hover(START + Vector2(0.25, 0.75))
			check(Vector2(grid.position.x, grid.position.z) == Vector2(18, 33), "target grid snaps the cursor to its terrain sample")
			hover(Vector2(18, -1))
			check(grid.visible and is_equal_approx(grid.position.y, 8.0 + TICK), "missing the terrain preserves the fixed target plane")
		toggle(eyedropper, true)
		hover(START)
		stamp(START)
		check(not eyedropper.button_pressed and is_equal_approx(fixed_height.value, native_radius(fixed_height, 2.0)), "eyedropper samples the native viewport hit and ends picking")
		check(terrain.get_heights() == step, "eyedropper leaves the terrain untouched")
		toggle(eyedropper, true)
		hover(START)
		terrain.position.y += 2.0
		stamp(START)
		check(not eyedropper.button_pressed and fixed_height.value == 200.0,
			"Confirmation keeps the last world-space hover elevation when the terrain moves under the pointer")
		terrain.position.y -= 2.0
		fixed_height.value = 200.0
		toggle(eyedropper, true)
		hover(DEST)
		check(is_equal_approx(fixed_height.get_line_edit().text.to_float(), native_radius(fixed_height, 12.0)) and
			is_equal_approx(fixed_height.value, native_radius(fixed_height, 2.0)), "hover displays the picked elevation without changing the saved target")
		var escape := InputEventKey.new()
		escape.keycode = KEY_ESCAPE
		escape.pressed = true
		viewport_input.gui_input.emit(escape)
		check(not eyedropper.button_pressed and is_equal_approx(fixed_height.value, native_radius(fixed_height, 2.0)) and
			is_equal_approx(fixed_height.get_line_edit().text.to_float(), native_radius(fixed_height, 2.0)), "Escape cancels picking and restores the displayed fixed elevation")
		toggle(eyedropper, true)
		hover(DEST)
		var miss := Vector2(18, -1)
		hover(miss)
		check(is_equal_approx(fixed_height.get_line_edit().text.to_float(), native_radius(fixed_height, 12.0)), "a viewport ray miss retains the last picked hover value")
		stamp(miss)
		check(not eyedropper.button_pressed and is_equal_approx(fixed_height.value, native_radius(fixed_height, 12.0)),
			"a viewport miss click confirms the last hover value and ends picking")
		toggle(eyedropper, true)
		hover(START)
		var outside := InputEventMouseButton.new()
		outside.button_index = MOUSE_BUTTON_LEFT
		outside.pressed = true
		outside.position = Vector2(2, 2)
		outside.global_position = outside.position
		gui.get_viewport().push_input(outside, true)
		outside.pressed = false
		gui.get_viewport().push_input(outside, true)
		check(not eyedropper.button_pressed and is_equal_approx(fixed_height.value, native_radius(fixed_height, 12.0)),
			"an editor click outside the viewport cancels the candidate elevation")
		toggle(show_grid, false)
		if grid != null:
			check(not grid.visible, "disabling the target preview hides the grid")

	set_fixed(false)
	choose(mode, 0)
	toggle(slope, true)
	var incline := fill(0)
	for z in DEPTH:
		for x in WIDTH:
			incline[z * WIDTH + x] = 0.5 * x - 0.25 * z
	terrain.set_heights(incline)
	drag(START, DEST)
	check(terrain.get_heights() == incline, "Slope Flatten on an already matched inclined plane is a full no-op")
	incline[34 + WIDTH * 32] += 8
	terrain.set_heights(incline)
	drag(START, DEST)
	check(sample(34, 32) == 16.2734375, "Slope Flatten follows its sampled tilted plane using both packed strength applications")

	toggle(slope, false)
	choose(mode, 4)
	interval.value = native_radius(interval, 4)
	terrain.set_heights(step)
	drag(START, DEST)
	check(sample(34, 32) == 4, "Interval rounds the sampled 2 m target to 4 m and blends with the brush alone")
	set_fixed(true)
	fixed_height.value = native_radius(fixed_height, 7)
	strength.value = 0.0
	terrain.set_heights(step)
	stamp(DEST)
	check(sample(34, 32) == 8, "Interval uses the rounded fixed target even with a tool strength of zero")
	set_fixed(false)
	choose(mode, 3)
	interval.value = native_radius(interval, 4)
	terrace_smoothness.value = 0.25
	terrain.set_heights(fill(-3.0))
	strength.value = 1
	stamp(DEST)
	check(sample(34, 32) == -3.875, "Terrace shapes the negative-height phase and rounds its packed target")
	_test_tilted_terrain(eyedropper, show_grid)
	await _test_layer_reference_and_interval(gui, history)
	_test_world_height_rounding()
	print("FLATTEN SUMMARY failed=", failed)
	quit(1 if failed else 0)


func _test_tilted_terrain(eyedropper: Button, show_grid: CheckBox) -> void:
	var basis := Basis(Vector3.RIGHT, 0.25) * Basis.from_scale(Vector3(1.0, 2.0, 1.0))
	terrain.transform = Transform3D(basis, Vector3(0.0, 5.0, 0.0))
	var focus := terrain.to_global(Vector3(28.0, 0.0, 32.0))
	camera.global_position = focus + basis.y.normalized() * 160.0
	camera.look_at(focus, -basis.z.normalized())
	var tilted_dest := Vector2(34, 36)
	choose(mode, 0)
	strength.value = 1.0
	terrain.set_heights(stepped())
	drag(START, tilted_dest)
	check(sample(34, 36) == 2.0 and sample(34, 37) == 2.0,
		"sampled Flatten writes one local height across a tilted terrain")

	set_fixed(true)
	toggle(show_grid, true)
	fixed_height.value = native_radius(fixed_height, 5.0 + 2.0 * (3.0 + TICK))
	terrain.set_heights(fill(12.0))
	var pointer := pixel(tilted_dest)
	var hit: Variant = terrain.pick_surface(camera.project_ray_origin(pointer), camera.project_ray_normal(pointer))
	var local_hit := terrain.to_local(hit) if hit is Vector3 else Vector3.INF
	stamp(tilted_dest)
	check(sample(34, 36) == 3.0 + TICK and sample(34, 37) == 3.0 + TICK,
		"fixed elevation uses actor translation and vertical scale for every sample")
	var grid := terrain.get_node_or_null("TerrainFlattenTargetPlane") as MeshInstance3D
	var snapped := Vector3(roundf(local_hit.x), 3.0 + TICK, roundf(local_hit.z))
	check(grid != null and hit is Vector3 and grid.position.is_equal_approx(snapped),
		"the tilted preview uses the same snapped position and packed local target as the brush")

	terrain.set_heights(fill(2.0 + TICK))
	toggle(eyedropper, true)
	hover(tilted_dest)
	stamp(tilted_dest)
	check(is_equal_approx(fixed_height.value, native_radius(fixed_height, 5.0 + 2.0 * (2.0 + TICK))),
		"eyedropper preserves one packed-height tick through the tilted scaled transform")
	check(sample(34, 36) == 2.0 + TICK, "picking the transformed elevation writes no terrain samples")

	choose(mode, 4)
	interval.value = native_radius(interval, 4.0)
	fixed_height.value = native_radius(fixed_height, 7.0)
	terrain.set_heights(fill(12.0))
	stamp(tilted_dest)
	check(sample(34, 36) == 1.5 and sample(34, 37) == 1.5,
		"Interval applies the world height step using translation and vertical scale")


func _test_layer_reference_and_interval(gui: Control, history: UndoRedo) -> void:
	var combined := gui.find_child("TerrainEditLayersCombined", true, false) as CheckBox
	if not check(combined != null, "find Combined Layers Operation in the Flatten controls"):
		return

	terrain.transform = Transform3D.IDENTITY
	var center := Vector3(128, 0, 32)
	camera.global_position = center + Vector3.UP * 600
	camera.look_at(center, Vector3.FORWARD)
	set_fixed(false)
	choose(mode, 0)
	toggle(slope, true)
	toggle(pick_each, false)
	strength.value = 1.0
	var edge := fill(12.0)
	for z in DEPTH:
		edge[z * WIDTH + 127] = 7.0
		edge[z * WIDTH + 128] = 8.0
	terrain.set_heights(edge)
	terrain.enable_height_edit_layers()
	toggle(combined, false)
	var border := Vector2(128, 32)
	var interior := Vector2(120, 32)
	var ray: Variant = terrain.pick_surface(camera.project_ray_origin(pixel(border)), camera.project_ray_normal(pixel(border)))
	check(ray is Vector3 and ray.x == border.x and is_equal_approx(ray.z, border.y),
		"outer-edge reference aligns with the outermost authored sample column")
	drag(border, interior)
	check(terrain.get_heights() == edge,
		"raw Slope Flatten skips an outer reference with no source quad and samples the next eligible dab")

	center.x = 0.0
	camera.global_position = center + Vector3.UP * 600
	camera.look_at(center, Vector3.FORWARD)
	var negative_edge := fill(12.0)
	for z in DEPTH:
		negative_edge[z * WIDTH] = 8.0
		negative_edge[z * WIDTH + 1] = 7.0
	terrain.set_height_edit_layer_state({})
	terrain.set_heights(negative_edge)
	terrain.enable_height_edit_layers()
	drag(Vector2(-1, 32), Vector2(8, 32))
	check(terrain.get_heights() == negative_edge,
		"raw Slope Flatten does not clamp an extrapolated negative cursor to the first height column")
	center.x = 128
	camera.global_position = center + Vector3.UP * 600
	camera.look_at(center, Vector3.FORWARD)

	terrain.set_height_edit_layer_state({})
	terrain.set_heights(fill(12.0))
	toggle(slope, false)
	set_fixed(true)
	choose(mode, 4)
	fixed_height.value = native_radius(fixed_height, 7.0)
	interval.value = native_radius(interval, 4.0)
	hover(interior)
	button(interior, true, 0.0)
	button(interior, false, 0.0)
	check(sample(120, 32) == 8.0, "Interval uses brush weight even when tablet pressure is zero")

	terrain.set_heights(fill(12.0))
	fixed_height.value = native_radius(fixed_height, 190.0)
	interval.value = native_radius(interval, 300.0)
	stamp(interior)
	check(sample(120, 32) == 255.9921875, "Interval saturates a packed source at its maximum representable height")
	terrain.set_heights(fill(12.0))
	fixed_height.value = native_radius(fixed_height, -190.0)
	stamp(interior)
	check(sample(120, 32) == -256.0, "Interval saturates a packed source at its minimum representable height")
	var legacy := fill(12.0)
	legacy[32 * WIDTH + 121] = 320.0
	terrain.set_heights(legacy)
	fixed_height.value = native_radius(fixed_height, 190.0)
	stamp(interior)
	check(sample(121, 32) == 300.0, "Interval preserves the extended height range for legacy float-authored terrain")

	interval.get_line_edit().text_submitted.emit(str(native_radius(interval, 400.0)))
	await frames(2)
	check(interval.value == native_radius(interval, 400.0), "typing an Interval step can exceed the Terrace algorithm's maximum")

	terrain.set_heights(fill(2.0))
	terrain.enable_height_edit_layers()
	var base := terrain.get_active_height_edit_layer()
	var upper := terrain.add_height_edit_layer("Upper Bump")
	var anchor := Vector2(108, 32)
	terrain.begin_height_stroke()
	terrain.apply_height_brush_with_falloff(Vector3(anchor.x, 0, anchor.y), 5.0, 6.0, 0.0)
	terrain.apply_height_brush_with_falloff(Vector3(interior.x, 0, interior.y), 5.0, 20.0, 0.0)
	terrain.finish_height_stroke()
	terrain.select_height_edit_layer(base)
	var baseline := terrain.get_heights()
	check(upper > base and sample(108, 32) == 8.0 and sample(120, 32) == 22.0,
		"create a visible upper-layer contribution above the lower editable layer")

	set_fixed(false)
	choose(mode, 0)
	toggle(combined, true)
	center = Vector3(108, 0, 32)
	camera.global_position = center + Vector3.UP * 160
	camera.look_at(center, Vector3.FORWARD)
	drag(anchor, interior)
	check(sample(120, 32) == 28.0,
		"Combined Flatten takes its reference from the visible stack and only writes to the active layer")
	check(history.undo() and terrain.get_heights() == baseline,
		"Undo removes the combined operation while preserving the authored upper layer")
	toggle(combined, false)
	drag(anchor, interior)
	check(terrain.get_heights() == baseline, "raw Flatten uses the selected flat layer for both reading and writing")
	button(anchor, true, 0.0)
	move(anchor, interior, 1.0)
	button(interior, false, 0.0)
	check(terrain.get_heights() == baseline, "zero-pressure sampling uses the selected raw layer before opening the write stroke")
	toggle(combined, true)
	button(anchor, true, 0.0)
	move(anchor, interior, 1.0)
	button(interior, false, 0.0)
	check(sample(120, 32) == 28.0, "zero-pressure combined sampling sees the merged top layer before opening the write stroke")


func _test_flatten_numeric_sliders(gui: Control) -> void:
	var target_slider := gui.find_child("TerrainFlattenTargetSlider", true, false) as HSlider
	var interval_slider := gui.find_child("TerrainTerraceIntervalSlider", true, false) as HSlider
	var smoothing_slider := gui.find_child("TerrainTerraceSmoothnessSlider", true, false) as HSlider
	if not check(target_slider != null and interval_slider != null and smoothing_slider != null,
		"find the independent drag range for each Flatten number"):
		return
	var original_transform := terrain.transform
	var world := Transform3D(Basis(Vector3.RIGHT, 0.25) * Basis.from_scale(Vector3(1.0, 2.0, 1.0)), Vector3(0.0, 18.25, 0.0))
	terrain.transform = world
	set_fixed(true)
	choose(mode, 3)

	var minimum := (world * Vector3(0.0, -256.0, 0.0)).y * 100.0
	var maximum := (world * Vector3(0.0, 255.9921875, 0.0)).y * 100.0
	var neutral := world.origin.y * 100.0
	var pivot := inverse_lerp(minimum, maximum, neutral)
	target_slider.value = 0.0
	check(is_equal_approx(fixed_height.value, minimum), "target slider minimum uses transformed packed zero")
	target_slider.value = 1.0
	check(is_equal_approx(fixed_height.value, maximum), "target slider maximum uses transformed packed height 65535")
	target_slider.value = 0.25
	var below_zero := lerpf(minimum, neutral, pow(0.25 / pivot, 0.2))
	check(is_equal_approx(fixed_height.value, below_zero), "target uses exponent five on the low side of transformed height zero")
	target_slider.value = 0.75
	var above_zero := lerpf(neutral, maximum, 1.0 - pow((1.0 - 0.75) / (1.0 - pivot), 0.2))
	check(is_equal_approx(fixed_height.value, above_zero), "target uses exponent five on the high side of transformed height zero")

	interval_slider.value = 1.0
	check(is_equal_approx(interval.value, maximum - minimum), "Interval drag maximum equals the transformed height span")
	interval_slider.value = 0.5
	check(is_equal_approx(interval.value, lerpf(1.0, maximum - minimum, 1.0 - pow(0.5, 0.2))),
		"Interval drag uses the one-sided exponent five curve")
	interval.get_line_edit().text_submitted.emit("0.4")
	fixed_height.get_line_edit().text_submitted.emit("-500000.78125")
	await frames(2)
	check(interval.value == 1.0, "typing an Interval below one is clamped to one landscape unit")
	check(is_equal_approx(fixed_height.value, -500000.78125) and target_slider.value == 0.0,
		"typing a signed target outside the drag range preserves the value and pins the slider")

	smoothing_slider.value = 1.0
	check(terrace_smoothness.value == 1.0, "Terrace Smoothing drag stops at one")
	terrace_smoothness.get_line_edit().text_submitted.emit("1.125")
	await frames(2)
	check(is_equal_approx(terrace_smoothness.value, 1.125), "typed Terrace Smoothing remains independent of its slider limits")
	terrain.transform = original_transform
	set_fixed(false)
	choose(mode, 0)
	fixed_height.value = 0.0
	interval.value = 1.0
	terrace_smoothness.value = 0.0001


func _test_world_height_rounding() -> void:
	terrain.set_height_edit_layer_state({})
	terrain.transform = Transform3D.IDENTITY
	var center := Vector3(DEST.x, 0, DEST.y)
	camera.global_position = center + Vector3.UP * 160
	camera.look_at(center, Vector3.FORWARD)
	set_fixed(false)
	choose(mode, 3)
	toggle(slope, false)
	strength.value = 1.0
	interval.value = 10.0
	terrace_smoothness.value = 0.7
	terrain.set_heights(fill(14.5390625))
	stamp(DEST)
	check(sample(34, 32) == 14.53125, "Terrace rounds its world-coordinate S-curve to packed sample 34628")

	terrain.position = Vector3(0.0, 0.1, 0.0)
	center.y = 0.1
	camera.global_position = center + Vector3.UP * 160
	camera.look_at(center, Vector3.FORWARD)
	terrain.set_heights(fill(-2.625))
	choose(mode, 4)
	interval.value = 1.0
	stamp(DEST)
	check(sample(34, 32) == -2.6171875, "Interval resolves a translated negative half-step in world centimeters to packed sample 32433")

