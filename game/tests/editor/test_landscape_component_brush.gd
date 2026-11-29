extends SceneTree

const CELL := 64
const GRID := 3 * CELL + 1
const COMPONENT := 3
const FIRST_CENTER := Vector2(CELL * 0.5, CELL * 0.5)
const INCLUSIVE_FIRST := Rect2i(0, 0, CELL + 1, CELL + 1)
const EXCLUSIVE_FIRST := Rect2i(1, 1, CELL - 1, CELL - 1)

var failures := 0
var gui: Control
var viewport_input: Control
var terrain: CrimsonTerrain
var camera: Camera3D
var history: UndoRedo
var tabs: TabContainer
var flat: PackedFloat32Array


func _initialize() -> void:
	_run.call_deferred()


func _check(condition: bool, description: String) -> bool:
	print("COMPONENT ", "PASS " if condition else "FAIL ", description)
	if not condition:
		failures += 1
	return condition


func _frames(count: int) -> void:
	for frame in count:
		await process_frame


func _fixture() -> String:
	var folder := "res://.godot/test-fixtures/component-brush-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := Node3D.new()
	root.add_child(scene)
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = folder.path_join("terrain")
	ground.sculpt_resolution = CELL
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var created := ground.create_flat(Vector2i(3, 3), CELL, CELL) and ground.save_terrain() == OK
	var packed := PackedScene.new()
	var path := folder.path_join("scene.tscn")
	var saved := created and packed.pack(scene) == OK and ResourceSaver.save(packed, path) == OK
	scene.free()
	return path if saved else ""


func _find(control_name: String) -> Node:
	return gui.find_child(control_name, true, false)


func _choose(field: OptionButton, id: int) -> void:
	var index := field.get_item_index(id)
	field.select(index)
	field.item_selected.emit(index)


func _sculpt_tool(tool_name: String) -> bool:
	var palette := _find("TerrainSculptTools")
	for item in palette.get_children():
		if item is Button and item.text == tool_name:
			item.pressed.emit()
			return true
	return false


func _point(hit: Vector2) -> Vector2:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 80.0
	camera.look_at_from_position(Vector3(hit.x, 150.0, hit.y), Vector3(hit.x, 0, hit.y), Vector3.FORWARD)
	return camera.unproject_position(Vector3(hit.x, 0, hit.y))


func _hover(hit: Vector2) -> void:
	var position := _point(hit)
	var event := InputEventMouseMotion.new()
	event.position = position
	event.global_position = viewport_input.get_global_rect().position + position
	viewport_input.gui_input.emit(event)


func _tap(hit: Vector2, shift: bool = false) -> void:
	var position := _point(hit)
	for down in [true, false]:
		var event := InputEventMouseButton.new()
		event.position = position
		event.global_position = viewport_input.get_global_rect().position + position
		event.button_index = MOUSE_BUTTON_LEFT
		event.pressed = down
		event.shift_pressed = shift
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
		viewport_input.gui_input.emit(event)


func _press_key(code: Key, pressed: bool = true) -> void:
	var event := InputEventKey.new()
	event.keycode = code
	event.pressed = pressed
	viewport_input.gui_input.emit(event)


func _height(x: int, z: int) -> float:
	return terrain.get_heights()[z * GRID + x]


func _check_footprint(field: PackedFloat32Array, area: Rect2i, amount: float, label: String) -> void:
	_check(amount != 0.0 and field.size() == GRID * GRID, label + " has nonzero full-strength coverage")
	if field.size() != GRID * GRID:
		return
	for z in GRID:
		for x in GRID:
			var expected := amount if area.has_point(Vector2i(x, z)) else 0.0
			if field[z * GRID + x] != expected:
				_check(false, "%s at (%d, %d) expected %s got %s" % [label, x, z, expected, field[z * GRID + x]])
				return
	_check(true, label + " changes exactly the requested vertex rectangle")


func _run() -> void:
	if not _check(Engine.is_editor_hint() and DisplayServer.get_name() == "headless", "Run in a headless editor"):
		quit(1)
		return
	await _frames(25)
	var path := _fixture()
	if not _check(not path.is_empty(), "Save an isolated 3 × 3 component landscape"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not _check(terrain != null and terrain.get_heights().size() == GRID * GRID, "Load the authored component/sample grid"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(30)
	gui = EditorInterface.get_base_control()
	tabs = _find("TerrainAuthoringTabs") as TabContainer
	var edit := _find("EditTerrain") as Button
	if not _check(tabs != null and edit != null and _find("TerrainSculptTools") != null, "Find the native landscape dock"):
		quit(1)
		return
	edit.button_pressed = true
	tabs.current_tab = 0
	await _frames(8)
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	viewport_input = container.get_parent().get_child(container.get_index() + 1) as Control
	var manager := EditorInterface.get_editor_undo_redo()
	history = manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	flat = terrain.get_heights()
	flat.fill(0.0)
	terrain.set_heights(flat)
	await _test_tool_brush_families()
	await _test_circle_falloff_variant()
	await _test_region_selection_profile()
	await _test_sculpt()
	await _test_paint()
	print("LANDSCAPE_COMPONENT_BRUSH failures=", failures)
	quit(1 if failures else 0)


func _test_tool_brush_families() -> void:
	const CIRCLE := CrimsonTerrain.SCULPT_BRUSH_CIRCLE
	const ALPHA := CrimsonTerrain.SCULPT_BRUSH_ALPHA
	const PATTERN := CrimsonTerrain.SCULPT_BRUSH_PATTERN
	var sculpt_shape := _find("TerrainSculptBrushShape") as OptionButton
	var paint_shape := _find("TerrainPaintBrushShape") as OptionButton
	var paint_tool := _find("TerrainPaintTool") as OptionButton
	var texture := _find("TerrainSculptBrushTexture") as EditorResourcePicker
	var rotation := _find("TerrainSculptBrushAutoRotate") as CheckBox
	var world_pattern := _find("TerrainSculptBrushUseWorldSpace") as CheckBox
	var repeat_size := _find("TerrainSculptBrushPatternSize") as SpinBox
	var radius := _find("TerrainBrushRadius") as SpinBox
	var falloff := _find("TerrainSculptFalloff") as SpinBox
	if not _check(sculpt_shape and paint_shape and paint_tool and texture and rotation and world_pattern and repeat_size and radius and falloff,
			"Find both brush-family pickers and the Sculpt stamp controls"):
		return
	var sculpt_title := "Sculpt" if _sculpt_tool("Sculpt") else "Raise"
	_sculpt_tool(sculpt_title)
	_choose(sculpt_shape, ALPHA)
	_sculpt_tool("Smooth")
	_check(sculpt_shape.get_selected_id() == CIRCLE, "First Sculpt Smooth uses its own stock Circle family")
	_choose(sculpt_shape, PATTERN)
	_sculpt_tool(sculpt_title)
	_check(sculpt_shape.get_selected_id() == ALPHA, "Returning to Sculpt restores its own Alpha family")
	var original_texture := texture.edited_resource
	var original_rotation := rotation.button_pressed
	var original_world_pattern := world_pattern.button_pressed
	var original_repeat := repeat_size.value
	var original_radius := radius.value
	var original_falloff := falloff.value
	var stamp := Image.create_empty(64, 64, false, Image.FORMAT_RGB8)
	stamp.fill_rect(Rect2i(0, 0, 32, 64), Color.WHITE)
	texture.edited_resource = ImageTexture.create_from_image(stamp)
	rotation.button_pressed = false
	# A stale two-metre Pattern samples the same texel three metres on either side.
	world_pattern.button_pressed = true
	repeat_size.value = 2.0
	radius.value = 800.0
	falloff.value = 0.0
	await _frames(3)
	var version := history.get_version()
	_tap(FIRST_CENTER)
	_check(_height(29, 32) > 0.0 and _height(35, 32) == 0.0,
			"The restored Sculpt family drives the correct one-sided Alpha mask in the viewport")
	if history.get_version() != version:
		history.undo()
	texture.edited_resource = original_texture
	rotation.button_pressed = original_rotation
	world_pattern.button_pressed = original_world_pattern
	repeat_size.value = original_repeat
	radius.value = original_radius
	falloff.value = original_falloff
	_sculpt_tool("Smooth")
	_check(sculpt_shape.get_selected_id() == PATTERN, "Returning to Sculpt Smooth restores its own Pattern family")
	_choose(sculpt_shape, CIRCLE)
	_sculpt_tool(sculpt_title)
	_choose(sculpt_shape, CIRCLE)

	tabs.current_tab = 1
	_choose(paint_tool, 0)
	_choose(paint_shape, ALPHA)
	_choose(paint_tool, 1)
	_check(paint_shape.get_selected_id() == CIRCLE, "First Paint Smooth starts with Circle independently of both Sculpt Smooth and Paint")
	_choose(paint_shape, PATTERN)
	_choose(paint_tool, 0)
	_check(paint_shape.get_selected_id() == ALPHA, "Returning to Paint restores its own Alpha family")
	_choose(paint_tool, 1)
	_check(paint_shape.get_selected_id() == PATTERN, "Returning to Paint Smooth restores its own Pattern family")
	_choose(paint_shape, CIRCLE)
	_choose(paint_tool, 0)
	_choose(paint_shape, CIRCLE)

	tabs.current_tab = 0
	_sculpt_tool("Visibility")
	_choose(sculpt_shape, ALPHA)
	tabs.current_tab = 1
	_choose(paint_tool, 4)
	_check(paint_shape.get_selected_id() == ALPHA, "Visibility restores the same remembered brush in Paint and Sculpt")
	_choose(paint_shape, PATTERN)
	tabs.current_tab = 0
	_check(sculpt_shape.get_selected_id() == PATTERN, "A shared Visibility brush choice updates the other panel")
	_choose(sculpt_shape, CIRCLE)
	_sculpt_tool(sculpt_title)


func _test_circle_falloff_variant() -> void:
	const LINEAR := CrimsonTerrain.SCULPT_FALLOFF_LINEAR
	const SPHERICAL := CrimsonTerrain.SCULPT_FALLOFF_SPHERICAL
	const CIRCLE := CrimsonTerrain.SCULPT_BRUSH_CIRCLE
	var sculpt_curve := _find("TerrainSculptFalloffCurve") as OptionButton
	var paint_curve := _find("TerrainPaintFalloffCurve") as OptionButton
	var paint_shape := _find("TerrainPaintBrushShape") as OptionButton
	var paint_tool := _find("TerrainPaintTool") as OptionButton
	var sculpt_radius := _find("TerrainBrushRadius") as SpinBox
	var sculpt_falloff := _find("TerrainSculptFalloff") as SpinBox
	var paint_radius := _find("TerrainPaintRadius") as SpinBox
	var paint_falloff := _find("TerrainPaintFalloff") as SpinBox
	var paint_strength := _find("TerrainPaintStrength") as SpinBox
	var paint_target := _find("TerrainPaintUseTargetValue") as CheckBox
	var palette := _find("TerrainPaintPalette") as ItemList
	if not _check(sculpt_curve and paint_curve and paint_shape and paint_tool and sculpt_radius and sculpt_falloff and
			paint_radius and paint_falloff and paint_strength and paint_target and palette, "Find the two Circle falloff profiles"):
		return

	var old_sculpt_radius := sculpt_radius.value
	var old_sculpt_falloff := sculpt_falloff.value
	var old_paint_radius := paint_radius.value
	var old_paint_falloff := paint_falloff.value
	var old_paint_strength := paint_strength.value
	var old_paint_target := paint_target.button_pressed
	var old_curve := sculpt_curve.get_selected_id()
	sculpt_radius.value = 1200.0
	sculpt_falloff.value = 0.25
	_choose(sculpt_curve, LINEAR)
	terrain.set_paint_layer_material(1, LegacySpecularMaterial3D.new())
	tabs.current_tab = 1
	_choose(paint_tool, 0)
	_choose(paint_shape, CIRCLE)
	paint_strength.value = 1.0
	paint_radius.value = 800.0
	paint_falloff.value = 0.5
	paint_target.button_pressed = false
	_check(paint_curve.get_selected_id() == LINEAR, "Switching to Paint keeps the Circle brush's Linear variant")
	_check(sculpt_radius.value == 1200.0 and sculpt_falloff.value == 0.25,
			"Changing Paint's numeric radius and falloff keeps Sculpt's own values")
	_check(pick_paint_target(palette, &"layer_1"), "Select the Circle stroke target")
	await _frames(4)
	_hover(FIRST_CENTER)
	await _frames(3)
	var version := history.get_version()
	_tap(FIRST_CENTER)
	var weights := terrain.get_paint_target_image(&"layer_1").get_data()
	# At distance five, a radius-eight Circle with a radius-four core covers 75 percent using Linear falloff.
	_check(weights[32 * GRID + 37] == 191, "Paint writes the 75 percent Linear rim chosen in Sculpt")
	if history.get_version() != version:
		history.undo()
	_choose(paint_curve, SPHERICAL)
	tabs.current_tab = 0
	_check(sculpt_curve.get_selected_id() == SPHERICAL, "A Circle variant chosen in Paint also applies in Sculpt")
	_choose(sculpt_curve, old_curve)
	sculpt_radius.value = old_sculpt_radius
	sculpt_falloff.value = old_sculpt_falloff
	paint_radius.value = old_paint_radius
	paint_falloff.value = old_paint_falloff
	paint_strength.value = old_paint_strength
	paint_target.button_pressed = old_paint_target


func _test_region_selection_profile() -> void:
	var sculpt_radius := _find("TerrainBrushRadius") as SpinBox
	var sculpt_strength := _find("TerrainBrushStrength") as SpinBox
	var sculpt_falloff := _find("TerrainSculptFalloff") as SpinBox
	var mask_radius := _find("TerrainSculptRegionRadius") as SpinBox
	var mask_strength := _find("TerrainSculptRegionStrength") as SpinBox
	var mask_falloff := _find("TerrainSculptRegionFalloff") as SpinBox
	var paint_radius := _find("TerrainPaintRadius") as SpinBox
	var paint_strength := _find("TerrainPaintStrength") as SpinBox
	var paint_falloff := _find("TerrainPaintFalloff") as SpinBox
	if not _check(mask_radius and mask_strength and mask_falloff and _sculpt_tool("Region Selection"),
			"Find the Sculpt Region Selection controls"):
		return
	var old_sculpt_strength := sculpt_strength.value
	var old_paint := Vector3(paint_radius.value, paint_strength.value, paint_falloff.value)
	var curve := _find("TerrainSculptFalloffCurve") as OptionButton
	var old_curve := curve.get_selected_id()
	_choose(curve, CrimsonTerrain.SCULPT_FALLOFF_LINEAR)
	_check(mask_radius.is_visible_in_tree() and mask_strength.is_visible_in_tree() and mask_falloff.is_visible_in_tree() and
			not sculpt_radius.is_visible_in_tree() and not sculpt_strength.is_visible_in_tree() and not sculpt_falloff.is_visible_in_tree(),
			"Sculpt Region Selection exposes its Paint profile controls")
	sculpt_strength.value = 0.0
	paint_radius.value = 800.0
	mask_strength.value = 0.8
	mask_falloff.value = 0.5
	_check(mask_radius.value == 800.0 and is_equal_approx(paint_strength.value, 0.8) and paint_falloff.value == 0.5,
			"Region Selection mirrors calibration values with the Paint profile")
	_press_key(KEY_BRACKETRIGHT)
	_check(mask_radius.value == 840.0 and paint_radius.value == 840.0 and sculpt_radius.value != 840.0,
			"Region Selection's size shortcut adjusts the shared radius")
	mask_radius.value = 800.0
	var rim := FIRST_CENTER + Vector2(5.0, 0.0)
	await _frames(3)
	var version := history.get_version()
	_tap(FIRST_CENTER)
	_check(is_equal_approx(terrain.sample_height_region_selection(FIRST_CENTER), 0.8) and
			is_equal_approx(terrain.sample_height_region_selection(rim), 0.6),
			"Sculpt Region Selection applies the shared Paint strength and rim with zero height strength")
	if history.get_version() != version:
		history.undo()
	tabs.current_tab = 1
	var paint_tool := _find("TerrainPaintTool") as OptionButton
	_choose(paint_tool, 5)
	await _frames(3)
	version = history.get_version()
	_tap(FIRST_CENTER)
	_check(is_equal_approx(terrain.sample_height_region_selection(FIRST_CENTER), 0.8) and
			is_equal_approx(terrain.sample_height_region_selection(rim), 0.6),
			"Paint Region Selection matches the Sculpt Region Selection footprint")
	if history.get_version() != version:
		history.undo()
	_choose(paint_tool, 0)
	tabs.current_tab = 0
	mask_strength.value = 0.0
	sculpt_strength.value = 0.9
	_tap(FIRST_CENTER)
	_check(terrain.sample_height_region_selection(FIRST_CENTER) == 0.0, "Zero Region Selection strength suppresses the stroke")
	_choose(curve, old_curve)
	sculpt_strength.value = old_sculpt_strength
	paint_radius.value = old_paint.x
	paint_strength.value = old_paint.y
	paint_falloff.value = old_paint.z


func _test_sculpt() -> void:
	var shape := _find("TerrainSculptBrushShape") as OptionButton
	var size := _find("TerrainSculptComponentBrushSize") as SpinBox
	var slider := _find("TerrainSculptComponentBrushSizeSlider") as HSlider
	var include := _find("TerrainSculptComponentIncludeBorder") as CheckBox
	var radius := _find("TerrainBrushRadius") as SpinBox
	var falloff := _find("TerrainSculptFalloff") as SpinBox
	var manage_size := _find("TerrainComponentBrushSize") as SpinBox
	if not _check(shape != null and size != null and slider != null and include != null and radius != null and falloff != null and manage_size != null,
			"Find the component brush settings"):
		return
	_check(_sculpt_tool("Sculpt") or _sculpt_tool("Raise"), "Select the height sculpt tool")
	_choose(shape, COMPONENT)
	_check(shape.get_selected_id() == COMPONENT and size.value == 1 and size.max_value == 128 and include.button_pressed,
			"Component Brush defaults to one cell with its border included")
	_check(size.is_visible_in_tree() and include.is_visible_in_tree() and not radius.is_visible_in_tree() and not falloff.is_visible_in_tree(),
			"The component controls replace radius and falloff")
	slider.value = 1.0
	_check(size.value == 64 and manage_size.value == 64, "The slider stops at 64 and shares the Manage brush count")
	manage_size.value = 128
	_check(size.value == 128, "Typing 128 is supported and shared across modes")
	size.value = 1.0
	_press_key(KEY_BRACKETRIGHT)
	_check(size.value == 2, "The size key increments the component count by one")
	_press_key(KEY_BRACKETLEFT)
	_check(size.value == 1, "The opposite size key decrements the component count")
	_hover(FIRST_CENTER)
	var preview := terrain.get_node_or_null("TerrainBrushPreview") as MeshInstance3D
	_check(preview != null and preview.visible and preview.mesh.get_aabb().size.x == CELL and preview.mesh.get_aabb().size.z == CELL,
			"The viewport preview outlines the complete hovered component")
	_tap(FIRST_CENTER)
	var raised := terrain.get_heights()
	var amount := _height(16, 16)
	_check_footprint(raised, INCLUSIVE_FIRST, amount, "Sculpt including the outside shared row")
	history.undo()
	_check(terrain.get_heights() == flat, "Undo restores all sculpted and shared samples")
	history.redo()
	_check(terrain.get_heights() == raised, "Redo restores the component footprint")
	history.undo()
	include.button_pressed = false
	_tap(FIRST_CENTER, true)
	_check_footprint(terrain.get_heights(), EXCLUSIVE_FIRST, -amount, "Shift lowers only the component interior")
	history.undo()
	size.value = 2.0
	_tap(Vector2.ONE * CELL * 0.75)
	_check_footprint(terrain.get_heights(), Rect2i(1, 1, 2 * CELL - 1, 2 * CELL - 1), amount, "Even-size brush retains both internal shared seams")
	history.undo()
	_tap(Vector2.ONE * CELL * 0.25)
	_check_footprint(terrain.get_heights(), Rect2i(0, 0, CELL, CELL), amount, "World-edge clipping keeps the original square's outer border rule")
	history.undo()
	include.button_pressed = true
	size.value = 1.0
	terrain.set_height_region_mask(Rect2(10, 11, 5, 6), false)
	terrain.set_height_region_mask_enabled(true)
	_tap(FIRST_CENTER)
	_check(_height(12, 13) == amount and _height(8, 8) == 0.0 and _height(CELL, 16) == 0.0, "Sculpt component coverage still multiplies the region selection")
	history.undo()
	terrain.clear_height_region_mask()
	var missing: Array[Vector2i] = [Vector2i(1, 0)]
	terrain.set_inactive_terrain_components(missing)
	size.value = 3.0
	await _frames(4)
	_tap(Vector2.ONE * CELL * 1.5)
	var middle := int(CELL * 1.5)
	_check(_height(middle, 16) == 0.0 and _height(middle, 0) == 0.0 and _height(middle, CELL) == amount and _height(middle, middle) == amount,
			"Missing components are skipped while existing shared vertices remain editable")
	history.undo()
	var no_missing: Array[Vector2i] = []
	terrain.set_inactive_terrain_components(no_missing)
	_check(_sculpt_tool("Smooth") and shape.is_item_disabled(COMPONENT) and shape.get_selected_id() == 0,
			"Smooth uses a compatible brush")
	_check((_sculpt_tool("Sculpt") or _sculpt_tool("Raise")) and shape.get_selected_id() == COMPONENT,
			"Returning to Sculpt restores its Component Brush")
	size.value = 1.0
	include.button_pressed = false


func _test_paint() -> void:
	terrain.set_heights(flat)
	terrain.set_paint_layer_material(1, LegacySpecularMaterial3D.new())
	tabs.current_tab = 1
	await _frames(4)
	var shape := _find("TerrainPaintBrushShape") as OptionButton
	var size := _find("TerrainPaintComponentBrushSize") as SpinBox
	var include := _find("TerrainPaintComponentIncludeBorder") as CheckBox
	var tool := _find("TerrainPaintTool") as OptionButton
	var layer := _find("TerrainPaintPalette") as ItemList
	var strength := _find("TerrainPaintStrength") as SpinBox
	var restriction := _find("TerrainPaintRestriction") as OptionButton
	if not _check(shape != null and size != null and include != null and tool != null and layer != null and strength != null and restriction != null,
			"Find native Paint's component brush settings"):
		return
	_choose(tool, 0)
	_choose(shape, COMPONENT)
	_check(size.value == 1 and not include.button_pressed, "Paint shares the component count and Include Border setting")
	_check(size.is_visible_in_tree() and include.is_visible_in_tree() and not _find("TerrainPaintRadius").is_visible_in_tree(),
			"Paint replaces ordinary radius with component count")
	_check(pick_paint_target(layer, &"layer_1"), "Select Layer 1 in the target list")
	strength.value = 1.0
	_tap(FIRST_CENTER)
	var weights := terrain.get_paint_target_image(&"layer_1").get_data()
	_check(weights[16 * GRID + 16] == 255 and weights[16 * GRID + CELL] == 0 and weights[16 * GRID] == 0 and weights[CELL * GRID + 16] == 0,
			"Paint edits selected interiors and leaves outside seams clear")
	history.undo()
	include.button_pressed = true
	_tap(FIRST_CENTER)
	weights = terrain.get_paint_target_image(&"layer_1").get_data()
	_check(weights[16 * GRID + CELL] == 255 and weights[CELL * GRID + 16] == 255 and weights[16 * GRID + CELL + 1] == 0,
			"Paint includes both shared seams and stops at the component boundary")
	history.undo()
	_check(terrain.get_paint_target_image(&"layer_1").get_data()[16 * GRID + 16] == 0, "Paint undo clears interior and border changes")
	_choose(tool, 3)
	_check(shape.is_item_disabled(COMPONENT) and shape.get_selected_id() == 0, "Noise uses a compatible brush")
	_choose(tool, 0)
	_check(shape.get_selected_id() == COMPONENT, "Returning to Paint restores its Component Brush")
	_choose(restriction, 3)
	_press_key(KEY_EQUAL)
	_tap(FIRST_CENTER)
	_press_key(KEY_EQUAL, false)
	_check(not terrain.is_paint_component_allowed(&"layer_1", Vector2i.ZERO), "The Component Brush overlap path cannot add allow-list entries")
	terrain.set_paint_component_allowed(&"layer_1", Vector2i.ZERO, true)
	_press_key(KEY_MINUS)
	_tap(FIRST_CENTER)
	_press_key(KEY_MINUS, false)
	_check(terrain.is_paint_component_allowed(&"layer_1", Vector2i.ZERO), "The Component Brush overlap path cannot remove allow-list entries")
	_tap(FIRST_CENTER)
	var restricted := terrain.get_paint_target_image(&"layer_1").get_data()
	_check(restricted[16 * GRID + 16] == 255, "Normal Component painting respects an existing allow-list entry")
	_check(restricted[16 * GRID + CELL] == 0 and restricted[CELL * GRID + 16] == 0 and restricted[CELL * GRID + CELL] == 0,
			"Component Paint leaves shared edges and corners clear beside forbidden components")
	_check(restricted[16 * GRID] == 255 and restricted[16 * GRID + CELL + 1] == 0,
			"Component Paint reaches the outer terrain edge and preserves the forbidden interior")
	history.undo()

	terrain.set_paint_component_allowed(&"layer_1", Vector2i(1, 0), true)
	terrain.set_paint_component_allowed(&"layer_1", Vector2i(0, 1), true)
	_tap(FIRST_CENTER)
	var corner := CELL * GRID + CELL
	restricted = terrain.get_paint_target_image(&"layer_1").get_data()
	_check(restricted[16 * GRID + CELL] == 255 and restricted[CELL * GRID + 16] == 255 and restricted[corner] == 0,
			"Cardinally allowed seams are painted while the forbidden diagonal blocks the corner")

	var seeded := Image.create_empty(GRID, GRID, false, Image.FORMAT_L8)
	seeded.set_pixel(CELL, CELL, Color.WHITE * (100.0 / 255.0))
	terrain.set_paint_target_image(&"layer_1", seeded)
	var use_target := _find("TerrainPaintUseTargetValue") as CheckBox
	var target := _find("TerrainPaintOpacity") as SpinBox
	use_target.button_pressed = true
	target.value = 39.22
	_tap(FIRST_CENTER)
	_check(terrain.get_paint_target_image(&"layer_1").get_data()[corner] == 100,
			"A brush operation with an unchanged boundary byte preserves the imported weight")
	use_target.button_pressed = false
	_tap(FIRST_CENTER)
	_check(terrain.get_paint_target_image(&"layer_1").get_data()[corner] == 0,
			"A changed positive proposal clears the previously imported weight at a forbidden corner")
	history.undo()
	_check(terrain.get_paint_target_image(&"layer_1").get_data()[corner] == 100,
			"Undo restores the exact weight that existed on the corner")
	terrain.set_paint_component_allowed(&"layer_1", Vector2i(1, 1), true)
	_tap(FIRST_CENTER)
	_check(terrain.get_paint_target_image(&"layer_1").get_data()[corner] == 255,
			"Component Paint reaches the shared corner when all loaded owners allow the layer")


func pick_paint_target(palette: ItemList, target: StringName) -> bool:
	for row in palette.item_count:
		if StringName(palette.get_item_metadata(row)) == target:
			palette.select(row)
			palette.item_selected.emit(row)
			return true
	return false
