extends SceneTree

# Run with --headless --editor in a temporary project named Crimson Landscape Editor Test.
# This script writes a new terrain and scene to that temporary project's res:// directory.

const PITCH := 125.0 / 256
const RADIUS := 4.0
const STRENGTH := 0.3
const CENTER := Vector2(125.0, 62.5)

var failures := 0
var camera: Camera3D
var surface: Control
var terrain: CrimsonTerrain
var history: UndoRedo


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
	var nonce := "%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var scene := Node3D.new()
	scene.name = "LandscapeParityFixture"
	root.add_child(scene)
	var fixture := CrimsonTerrain.new()
	fixture.name = "Terrain"
	fixture.storage_path = "res://terrain-" + nonce
	scene.add_child(fixture)
	fixture.owner = scene
	fixture.sculpt_resolution = 256
	fixture.show_terrain_overview = true
	fixture.water_enabled = false
	fixture.set_paint_layer_material(1, LegacySpecularMaterial3D.new())
	expect(fixture.create_flat(Vector2i(2, 1), 125, 256), "create isolated 125 m terrain tiles")
	fixture.prepare_height_edit()
	expect(fixture.save_terrain() == OK, "write isolated heightfield only")
	var packed := PackedScene.new()
	expect(packed.pack(scene) == OK, "pack isolated terrain scene")
	scene.free()
	var path := "res://parity-" + nonce + ".tscn"
	expect(ResourceSaver.save(packed, path) == OK, "save isolated terrain scene")
	return path


func pose() -> void:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 90
	camera.global_position = Vector3(125, 120, 62.5)
	camera.look_at(Vector3(125, 0, 62.5), Vector3(0, 0, -1))


func pixel_for(world: Vector2) -> Vector2:
	return camera.unproject_position(Vector3(world.x, 0.0, world.y))


func button_at(world: Vector2, pressed: bool, shift: bool = false, control: bool = false, pen_pressure: float = -1.0) -> void:
	pose()
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.pressed = pressed
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
	event.position = pixel_for(world)
	event.global_position = surface.get_global_rect().position + event.position
	event.shift_pressed = shift
	event.ctrl_pressed = control
	event.pen_pressure = pen_pressure
	surface.gui_input.emit(event)


func move_paint_pointer(world: Vector2, pressed: bool = false, shift: bool = false) -> void:
	pose()
	var event := InputEventMouseMotion.new()
	event.relative = Vector2(1.0, 0.0)
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
	event.position = pixel_for(world)
	event.global_position = surface.get_global_rect().position + event.position
	event.shift_pressed = shift
	surface.gui_input.emit(event)


func find_control(editor: Control, control_name: String) -> Node:
	return editor.find_child(control_name, true, false)


func current_weight(offset: Vector2i = Vector2i.ZERO) -> int:
	return paint_byte(&"layer_1", Vector2i(256, 128) + offset)


func paint_byte(target: StringName, sample: Vector2i) -> int:
	var image := terrain.get_paint_target_image(target)
	return image.get_data()[sample.y * image.get_width() + sample.x]


func expect_weight(want: int, message: String) -> void:
	var weight := current_weight()
	expect(weight == want, "%s | expected weight %d, got %d" % [message, want, weight])


func check_packed_weight_ceiling() -> void:
	var fine: Dictionary = terrain.get_paint_weights().get(&"fine", {})
	for block: PackedByteArray in fine.values():
		for index in range(0, block.size(), 3):
			if block[index] + block[index + 1] + block[index + 2] > 255:
				expect(false, "Paint channels stay within the saved 8-bit weight range")
				return
	expect(true, "Paint channels stay within the saved 8-bit weight range")


func click(shift: bool = false, control: bool = false) -> void:
	button_at(CENTER, true, shift, control)
	button_at(CENTER, false, shift, control)


func paint_modifier(key: Key, pressed: bool) -> void:
	var event := InputEventKey.new()
	event.keycode = key
	event.pressed = pressed
	surface.gui_input.emit(event)


func selection_preview_visible() -> bool:
	for child in terrain.get_children(true):
		if child is MeshInstance3D and child.name == "TerrainRegionSelectionPreview":
			return child.visible and child.mesh.get_surface_count() > 0
	return false


func select_asymmetric_alpha(editor: Control, prefix: String) -> bool:
	var brush := find_control(editor, prefix + "BrushShape") as OptionButton
	var texture := find_control(editor, prefix + "BrushTexture") as EditorResourcePicker
	var auto_rotate := find_control(editor, prefix + "BrushAutoRotate") as CheckBox
	if not expect(brush != null and texture != null and auto_rotate != null and brush.is_visible_in_tree(),
			prefix + " exposes its brush profile"):
		return false
	var mask := Image.create_empty(16, 16, false, Image.FORMAT_RGBA8)
	mask.fill(Color.BLACK)
	mask.fill_rect(Rect2i(8, 0, 8, 16), Color.WHITE)
	brush.selected = 1
	brush.item_selected.emit(1)
	texture.edited_resource = ImageTexture.create_from_image(mask)
	auto_rotate.button_pressed = false
	return true


func run() -> void:
	if ProjectSettings.get_setting("application/config/name") != "Crimson Landscape Editor Test":
		push_error("Run the editor fixture in its temporary test project.")
		quit(1)
		return
	await frames(25)
	var scene_path := make_scene()
	EditorInterface.open_scene_from_path(scene_path)
	await frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	if not expect(scene != null and scene.scene_file_path == scene_path, "The editor opens the newly created fixture scene"):
		quit(1)
		return
	terrain = scene.get_node("Terrain") as CrimsonTerrain
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(30)
	var editor := EditorInterface.get_base_control()
	var edit := find_control(editor, "EditTerrain") as Button
	var tabs := find_control(editor, "TerrainAuthoringTabs") as TabContainer
	var radius := find_control(editor, "TerrainPaintRadius") as SpinBox
	var paint_strength := find_control(editor, "TerrainPaintStrength") as SpinBox
	var layer := find_control(editor, "TerrainPaintPalette") as ItemList
	var target_on := find_control(editor, "TerrainPaintUseTargetValue") as CheckBox
	var target := find_control(editor, "TerrainPaintOpacity") as SpinBox
	if not expect(edit != null and tabs != null and layer != null and radius != null and paint_strength != null and target_on != null and target != null,
			"native Paint controls available"):
		quit(1)
		return
	edit.button_pressed = true
	tabs.current_tab = 1
	await frames(10)
	expect(pick_paint_target(layer, &"layer_1"), "Select Layer 1 in the target list")
	radius.value = RADIUS * 100.0
	await frames(10)
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	surface = container.get_parent().get_child(container.get_index() + 1) as Control
	pose()
	if not expect(surface != null and Rect2(Vector2.ZERO, surface.size).has_point(pixel_for(CENTER)), "native 3D viewport input is available"):
		quit(1)
		return
	var starting := terrain.get_paint_weights()
	var starting_heights := terrain.get_heights()
	var expected_dose := roundi(pow(0.3, 2.2) * 255.0)
	var manager := EditorInterface.get_editor_undo_redo()
	history = manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	button_at(CENTER, true)
	expect_weight(expected_dose, "Paint applies gamma-adjusted weight on pointer down")
	await frames(25)
	expect_weight(expected_dose, "Stationary Paint is disabled by default")
	button_at(CENTER, false)
	click()
	expect_weight(2 * expected_dose, "Repeated ordinary strokes add constant paint weight")
	click(true)
	expect_weight(expected_dose, "Shift subtracts the ordinary dose")
	history.undo()
	expect_weight(2 * expected_dose, "Undo restores the complete painted stroke")
	history.redo()
	expect_weight(expected_dose, "Redo restores the same erased weight")

	terrain.set_height_region_mask(Rect2(Vector2(1,1), Vector2(5,5)), false)
	click()
	expect_weight(expected_dose, "Paint is clipped to the selected region")
	terrain.set_height_region_mask(Rect2(Vector2(1,1), Vector2(5,5)), true)
	click()
	expect_weight(2 * expected_dose, "Negative mask protects the selected region")
	terrain.clear_height_region_mask()

	target_on.button_pressed = true
	target.value = 100.0
	click()
	var target_step := int(lerpf(2.0 * expected_dose, 255.0, pow(0.3, 2.2)))
	expect_weight(target_step, "Target Weight interpolates toward the desired weight")
	target.value = 0.0
	click()
	target_step = int(lerpf(target_step, 0.0, pow(0.3, 2.2)))
	expect_weight(target_step, "Zero Target Weight is a valid paint operation")
	click(true)
	expect_weight(target_step - expected_dose, "Shift ignores target mode and subtracts ordinary paint")
	paint_strength.get_line_edit().text_submitted.emit("10")
	await frames(2)
	expect(is_equal_approx(paint_strength.value, 10.0), "Typed Paint strength accepts 10")
	target.value = 100.0
	click()
	expect_weight(255, "High-strength target interpolation saturates at the byte ceiling")
	target.value = 0.0
	click()
	expect_weight(0, "High-strength target interpolation saturates at the byte floor")
	paint_strength.value = 1.0
	target.value = 0.50
	click()
	expect_weight(1, "A half-percent target truncates to the first nonzero weight byte")
	target.value = 0.30
	click()
	expect_weight(0, "A sub-byte target truncates to zero")
	check_packed_weight_ceiling()
	paint_strength.value = STRENGTH

	var gamma_key := "crimson/landscape/paint_strength_gamma"
	var saved_gamma: float = ProjectSettings.get_setting(gamma_key, 2.2)
	target_on.button_pressed = false
	paint_strength.value = 0.0
	ProjectSettings.set_setting(gamma_key, 2.2)
	click()
	expect_weight(0, "Typed zero with positive Paint Strength Gamma leaves the target unchanged")
	ProjectSettings.set_setting(gamma_key, 0.0)
	click()
	expect_weight(255, "Typed zero with zero Paint Strength Gamma applies one full ordinary dose")
	history.undo()
	expect_weight(0, "Undo restores the exact byte after a zero-gamma Paint stroke")
	ProjectSettings.set_setting(gamma_key, saved_gamma)
	paint_strength.value = STRENGTH
	await check_paint_startup_slowdown(editor)

	terrain.set_paint_weights(starting)
	expect(terrain.get_paint_weights() == starting, "Reset restores exact serialized weights")
	expect(terrain.get_heights() == starting_heights, "Painting and masking leave height samples unchanged")
	var sculpt_tools := find_control(editor, "TerrainSculptTools")
	var mask_button: Button
	var visibility_button: Button
	for control in sculpt_tools.get_children():
		if control is Button and control.text == "Region Selection":
			mask_button = control
		if control is Button and control.text == "Visibility":
			visibility_button = control
	if not expect(mask_button != null, "Region Selection is visible as a brush tool"):
		quit(1)
		return
	tabs.current_tab = 0
	mask_button.pressed.emit()
	(find_control(editor, "TerrainSculptRegionRadius") as SpinBox).value = RADIUS * 100.0
	(find_control(editor, "TerrainSculptRegionStrength") as SpinBox).value = STRENGTH
	await frames(4)
	click()
	await frames(2)
	var use_selection := find_control(editor, "TerrainUseRegionSelection") as CheckBox
	var invert_selection := find_control(editor, "TerrainInvertRegionSelection") as CheckBox
	if not expect(use_selection != null and invert_selection != null, "Sculpt and Paint share selection controls"):
		quit(1)
		return
	expect(use_selection.visible and use_selection.button_pressed and invert_selection.button_pressed, "Use Selection and Invert default on")
	expect(selection_preview_visible(), "A weighted 3D selection mesh appears after painting")
	invert_selection.button_pressed = false
	var selected := terrain.sample_height_region_selection(CENTER)
	expect(is_equal_approx(selected, 0.3), "Region Selection accumulates strength, got %.5f" % selected)
	click()
	var added := minf(1.0, roundf(selected * 255.0) / 255.0 + STRENGTH)
	expect(is_equal_approx(terrain.sample_height_region_selection(CENTER), added), "Region Selection reads the last stroke's quantized value")
	history.undo()
	click(true)
	var subtracted := maxf(0.0, roundf(selected * 255.0) / 255.0 - STRENGTH)
	expect(is_equal_approx(terrain.sample_height_region_selection(CENTER), subtracted), "Shift subtracts from the quantized mask cache")
	click(true)
	expect(terrain.sample_height_region_selection(CENTER) == 0, "Shift subtracts region weight until it reaches zero")
	history.undo()
	history.undo()
	expect(is_equal_approx(terrain.sample_height_region_selection(CENTER), 0.3), "Undo restores weighted selection")
	tabs.current_tab = 1
	target_on.button_pressed = false
	expect(pick_paint_target(layer, &"layer_1"), "Select Layer 1 in the target list")
	await frames(4)
	click()
	expect_weight(roundi(pow(0.3, 2.2) * 255.0 * selected), "Partial region mask multiplies Paint rather than clipping by a boolean")
	invert_selection.button_pressed = true
	click()
	expect_weight(expected_dose, "Inverted weighted mask applies the complementary strength")
	expect(use_selection.visible and invert_selection.visible, "Mask controls remain available in Paint")
	use_selection.button_pressed = false
	await frames(2)
	expect(not selection_preview_visible(), "Turning Use Selection off hides the overlay in Paint")
	click()
	expect_weight(expected_dose * 2, "Turning Use Selection off bypasses the mask without clearing it")
	use_selection.button_pressed = true
	terrain.clear_height_region_mask()
	terrain.set_paint_weights(starting)
	var hold := find_control(editor, "TerrainPaintApplyWithoutMoving") as CheckBox
	hold.button_pressed = true
	button_at(CENTER, true)
	await frames(12)
	expect_weight(expected_dose, "Held Paint has the same delay before stationary repeat")
	await frames(18)
	expect(current_weight() > expected_dose, "Apply While Held repeats Paint without mouse events")
	button_at(CENTER, false)
	history.undo()
	expect(terrain.get_paint_weights() == starting, "One Undo restores an entire continuous Paint stroke")
	if select_asymmetric_alpha(editor, "TerrainPaint"):
		radius.value = 800.0
		await frames(2)
		click()
		expect(current_weight(Vector2i(4, 0)) > 0 and current_weight(Vector2i(-4, 0)) == 0, "Alpha Paint affects only the opaque side of its texture")
		history.undo()
		expect(terrain.get_paint_weights() == starting, "Undo restores the terrain after Alpha Paint")
	await check_independent_paint_tools(editor, starting_heights)
	await check_named_paint_target(editor)
	if expect(visibility_button != null, "Visibility is visible as a brush tool"):
		tabs.current_tab = 0
		visibility_button.pressed.emit()
		(find_control(editor, "TerrainBrushRadius") as SpinBox).value = RADIUS * 100.0
		terrain.set_height_region_mask(Rect2(Vector2(1, 1), Vector2(5, 5)), false)
		var quad := Vector2i(roundi(CENTER.x / PITCH), roundi(CENTER.y / PITCH))
		await frames(4)
		click()
		expect(not terrain.is_height_quad_hidden(quad), "Visibility respects the stored positive Region Selection outside its mask")
		terrain.set_height_region_mask(Rect2(Vector2(1, 1), Vector2(5, 5)), true)
		click()
		expect(terrain.is_height_quad_hidden(quad), "Inverting the stored Region Selection allows the same Visibility stroke")
		var cut := terrain.get_visibility_edit_layer_state()
		var binary := not cut.is_empty()
		for block: PackedByteArray in cut.get("base", {}).values():
			binary = binary and block.count(0) + block.count(255) == block.size()
		expect(binary, "Visibility writes only binary bytes even at brush falloff edges")
		history.undo()
		expect(not terrain.is_height_quad_hidden(quad), "Undo restores cut terrain visibility")
		history.redo()
		expect(terrain.get_visibility_edit_layer_state() == cut and not cut.is_empty(), "Redo restores the original native cut mask")
		click(true)
		expect(not terrain.is_height_quad_hidden(quad) and terrain.get_visibility_edit_layer_state().is_empty(), "Shift restores terrain through the cut surface")
		expect(terrain.get_heights() == starting_heights, "Visibility leaves the authored height samples unchanged")
		terrain.clear_height_region_mask()
		if select_asymmetric_alpha(editor, "TerrainSculpt"):
			(find_control(editor, "TerrainBrushRadius") as SpinBox).value = 800.0
			await frames(2)
			click()
			expect(terrain.is_height_quad_hidden(quad + Vector2i(4, 0)) and not terrain.is_height_quad_hidden(quad - Vector2i(4, 0)),
					"Alpha Visibility cuts only the opaque side of its texture")
	await check_paint_visibility_and_selection(editor, tabs)
	await check_ordered_weights(editor, tabs)
	await check_clear_visibility_layer(editor, tabs, visibility_button)
	await check_reserved_spline_target(editor, tabs)
	check_advanced_subtractive_peer_blending()
	print("LANDSCAPE_PAINT_CHECK failures=", failures)
	quit(failures)


func flat_target(weight: int = 0) -> Image:
	var image := Image.create_empty(513, 257, false, Image.FORMAT_L8)
	image.fill(Color.WHITE * (float(weight) / 255.0))
	return image


func select_option(option: OptionButton, index: int) -> void:
	option.selected = index
	option.item_selected.emit(index)


func check_paint_visibility_and_selection(editor: Control, tabs: TabContainer) -> void:
	var operation := find_control(editor, "TerrainPaintTool") as OptionButton
	var brush_shape := find_control(editor, "TerrainPaintBrushShape") as OptionButton
	var sculpt_radius := find_control(editor, "TerrainBrushRadius") as SpinBox
	var visibility_radius := find_control(editor, "TerrainPaintVisibilityRadius") as SpinBox
	var paint_radius := find_control(editor, "TerrainPaintRadius") as SpinBox
	var paint_strength := find_control(editor, "TerrainPaintStrength") as SpinBox
	var sculpt_repeat := find_control(editor, "TerrainSculptApplyWithoutMoving") as CheckBox
	var mask_repeat := find_control(editor, "TerrainPaintMaskApplyWithoutMoving") as CheckBox
	var target := find_control(editor, "TerrainPaintPalette") as ItemList
	var restriction := find_control(editor, "TerrainPaintRestriction") as OptionButton
	var max_layers := find_control(editor, "TerrainPaintMaxLayers") as SpinBox
	var sculpt_restriction := find_control(editor, "TerrainSculptVisibilityRestriction") as OptionButton
	var sculpt_max_layers := find_control(editor, "TerrainSculptVisibilityMaxLayers") as SpinBox
	if not expect(operation != null and operation.item_count == 6 and operation.get_item_text(4) == "Visibility" and operation.get_item_text(5) == "Region Selection",
			"Paint offers Visibility and Region Selection alongside its weightmap tools"):
		return
	if not expect(visibility_radius != null and sculpt_repeat != null and mask_repeat != null, "Paint exposes the shared brush controls for the two tools"):
		return

	terrain.set_height_visibility({})
	terrain.set_visibility_edit_layer_state({})
	terrain.clear_height_region_mask()
	var paint_before := terrain.get_paint_weights()
	var height_before := terrain.get_heights()
	var anchor := Vector2i(roundi(CENTER.x / PITCH), roundi(CENTER.y / PITCH))
	tabs.current_tab = 1
	select_option(operation, 4)
	select_option(brush_shape, 0)
	sculpt_radius.value = 150.0
	paint_radius.value = 800.0
	var original_strength := paint_strength.value
	paint_strength.value = 0.0
	await frames(4)
	expect(visibility_radius.is_visible_in_tree() and visibility_radius.value == sculpt_radius.value and not paint_radius.is_visible_in_tree(),
			"Paint Visibility exposes the same height brush radius as Sculpt Visibility")
	expect(not target.is_visible_in_tree() and not paint_strength.is_visible_in_tree(), "Visibility hides ordinary weight controls and strength")
	click()
	expect(terrain.is_height_quad_hidden(anchor) and not terrain.is_height_quad_hidden(anchor + Vector2i(7, 0)),
			"Paint Visibility cuts only its own footprint, even when ordinary Paint strength is zero")
	var cut := terrain.get_visibility_edit_layer_state()
	history.undo()
	expect(not terrain.is_height_quad_hidden(anchor), "Undo restores visibility from a Paint-mode cut")
	history.redo()
	expect(terrain.get_visibility_edit_layer_state() == cut, "Redo restores the Paint-mode cut")
	click(true)
	expect(not terrain.is_height_quad_hidden(anchor), "Shift restores terrain directly through a Paint-mode visibility hole")
	expect(terrain.get_paint_weights() == paint_before and terrain.get_heights() == height_before,
			"Paint Visibility preserves authored weights and height")
	if expect(restriction != null and restriction.is_visible_in_tree() and max_layers != null and sculpt_restriction != null and sculpt_max_layers != null,
			"Visibility shows the shared Painting Restriction in Paint and Sculpt"):
		select_option(restriction, 1)
		max_layers.value = 1
		expect(max_layers.is_visible_in_tree() and sculpt_restriction.selected == 1 and sculpt_max_layers.value == 1,
				"Visibility shares the selected restriction and component cap across tabs")
		var offsets := Vector2i(40, 0)
		var left := CENTER - Vector2(offsets) * PITCH
		var right := CENTER + Vector2(offsets) * PITCH
		for key: String in terrain.get_paint_target_keys():
			terrain.set_paint_target_image(StringName(key), flat_target())
		var left_weights := flat_target()
		left_weights.fill_rect(Rect2i(0, 0, 240, left_weights.get_height()), Color.WHITE)
		terrain.set_paint_target_image(&"layer_1", left_weights)
		move_paint_pointer(left)
		await frames(2)
		button_at(right, true)
		button_at(right, false)
		expect(not terrain.is_height_quad_hidden(anchor + offsets), "Visibility's previous capped hover blocks a direct stamp on an empty component")
		await frames(2)
		button_at(right, true)
		button_at(right, false)
		expect(terrain.is_height_quad_hidden(anchor + offsets), "Visibility creates the first allocation after the eligible hover tick")
		await frames(2)
		button_at(right, true, true)
		button_at(right, false, true)
		expect(not terrain.is_height_quad_hidden(anchor + offsets), "The existing Visibility allocation can be edited at the component cap")
		select_option(restriction, 0)
		max_layers.value = 0
		terrain.set_paint_weights(paint_before)

	select_option(operation, 5)
	select_option(brush_shape, 0)
	paint_radius.value = RADIUS * 100.0
	paint_strength.value = 0.4
	var repeated := sculpt_repeat.button_pressed
	mask_repeat.button_pressed = false
	await frames(4)
	expect(mask_repeat.is_visible_in_tree() and not sculpt_repeat.button_pressed and paint_strength.is_visible_in_tree(),
			"Paint Region Selection exposes the shared repeat toggle and the Paint strength")
	click()
	await frames(3)
	var selected := terrain.sample_height_region_selection(CENTER)
	expect(is_equal_approx(selected, 0.4) and selection_preview_visible(), "Paint Region Selection writes and previews a weighted mask")
	history.undo()
	expect(terrain.sample_height_region_selection(CENTER) == 0.0, "Undo removes the selection drawn from Paint mode")
	history.redo()
	expect(is_equal_approx(terrain.sample_height_region_selection(CENTER), selected), "Redo restores the Paint-mode mask")
	click(true)
	expect(terrain.sample_height_region_selection(CENTER) == 0.0, "Shift subtracts the Paint-mode selection")
	expect(terrain.get_paint_weights() == paint_before and terrain.get_heights() == height_before, "Paint Region Selection preserves weights and height")
	sculpt_repeat.button_pressed = repeated
	paint_strength.value = original_strength
	terrain.clear_height_region_mask()
	select_option(operation, 0)
	await frames(2)


func check_ordered_weights(editor: Control, tabs: TabContainer) -> void:
	var center := Vector2i(256, 128)
	var lower := &"layer_test_grass"
	var upper := &"layer_test_stone"
	var recess := &"layer_test_recess"
	terrain.set_paint_target_blend_mode(lower, 2)
	terrain.set_paint_target_blend_mode(upper, 2)
	terrain.set_paint_target_blend_group(lower, &"stone_test")
	terrain.set_paint_target_blend_group(upper, &"stone_test")
	if not expect(terrain.enable_height_edit_layers(), "Enable weight sources with the shared stable edit layer IDs"):
		return
	var base := terrain.get_active_height_edit_layer()
	var original_heights := terrain.get_heights()
	expect(terrain.set_paint_target_image(lower, flat_target(100)), "Seed a 100-byte source on the lower edit layer")
	terrain.set_paint_target_image(recess, flat_target(120))
	var top := terrain.add_height_edit_layer("Waterline")
	if not expect(top > 0 and top != base, "Add a separate weight authoring layer above the base"):
		return
	var lower_input := terrain.get_paint_edit_layer_input(top, lower)
	expect(lower_input != null and lower_input.get_data()[center.y * 513 + center.x] == 100, "Script Brush input contains the composite strictly below the layer")
	expect(terrain.set_paint_target_image(upper, flat_target(128)), "Paint a 128-byte layer above the lower target")
	expect(paint_byte(lower, center) == 50 and paint_byte(upper, center) == 128, "Advanced blending reserves the lower target's uncovered remainder")
	expect(terrain.get_active_paint_target_image(lower).get_data()[center.y * 513 + center.x] == 0,
			"Weightmap import/export reads the selected raw source, even when the same target exists below")
	terrain.set_paint_target_image(recess, flat_target(50))
	expect(paint_byte(recess, center) == 170, "The default edit layer operation adds independent target weight")
	expect(terrain.set_paint_edit_layer_subtractive(top, recess, true) and paint_byte(recess, center) == 70,
			"Subtractive Blend removes only the current layer’s authored target weight")
	var authored := terrain.get_paint_weights()
	expect(terrain.set_paint_edit_layer_alpha(top, 0.5), "Edit the independent Weight Alpha")
	expect(paint_byte(lower, center) == 75 and paint_byte(upper, center) == 64, "Weight Alpha changes both authored coverage and the weighted lower remainder")
	expect(paint_byte(recess, center) == 95, "Subtractive Blend uses the current layer’s Weight Alpha")
	expect(terrain.get_heights() == original_heights, "Weight Alpha and authoring leave the heightfield intact")
	terrain.set_paint_weights(authored)
	expect(paint_byte(lower, center) == 50 and terrain.get_paint_edit_layer_alpha(top) == 1.0, "Paint snapshots restore both authored maps and Weight Alpha")
	expect(terrain.set_height_edit_layer_visible(top, false), "Hide the shared edit layer")
	expect(paint_byte(lower, center) == 100 and paint_byte(upper, center) == 0, "Hiding the top layer exposes the unchanged lower raw weight")
	terrain.set_height_edit_layer_visible(top, true)
	expect(terrain.move_height_edit_layer(top, 0), "Reorder the shared edit layer IDs")
	expect(paint_byte(lower, center) == 100 and paint_byte(upper, center) == 78, "Advanced group composition follows the ordered sources")
	terrain.move_height_edit_layer(top, 1)
	expect(terrain.write_paint_edit_layer_surface(top, lower, flat_target(40)) == OK and paint_byte(lower, center) == 40,
			"A full-alpha Script Brush result replaces the shared named target at its edit layer")
	var with_surface := terrain.get_height_edit_layer_state()
	expect(terrain.remove_height_edit_layer(top), "Remove a shared layer and its authored weight sources")
	expect(paint_byte(lower, center) == 100 and paint_byte(upper, center) == 0, "Removing a layer restores the lower material weights")
	expect(terrain.set_height_edit_layer_state(with_surface) and paint_byte(lower, center) == 40,
			"A shared edit-layer snapshot restores a procedural weight source and its placement")
	terrain.clear_height_region_mask()
	terrain.set_height_visibility({})
	tabs.current_tab = 1
	var picker := find_control(editor, "TerrainPaintPalette") as ItemList
	if expect(picker != null and pick_paint_target(picker, &"moss_cover"), "Find the named material target in the native Paint palette"):
		await frames(4)
		var previous := paint_byte(&"moss_cover", center)
		var before := terrain.get_paint_weights()
		var below := terrain.get_paint_edit_layer_input(top, &"moss_cover").get_data()
		click()
		expect(paint_byte(&"moss_cover", center) == previous + 18, "Native Paint applies its normal dose to the selected upper source")
		expect(terrain.get_paint_edit_layer_input(top, &"moss_cover").get_data() == below, "A stroke never modifies sources below the active edit layer")
		history.undo()
		expect(terrain.get_paint_weights() == before, "The native viewport Undo restores the entire ordered weight state")
	expect(terrain.save_terrain() == OK, "Save the composed/open weight layers")
	var stored := ResourceLoader.load(terrain.storage_path.path_join("heightfield.res"), "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	if expect(stored != null, "Read a saved layered landscape"):
		var saved_state: Dictionary = stored.get_meta("terrain_height_edit_layers", {})
		expect(saved_state.get("paint_edit_layers", {}) == with_surface.paint_edit_layers, "Baked authoring data retains source and procedural layer bytes")
	var mode := find_control(editor, "TerrainResizeMode") as OptionButton
	var quads := find_control(editor, "TerrainResizeResolution") as OptionButton
	var apply := find_control(editor, "TerrainResizeApply") as Button
	if expect(mode != null and quads != null and apply != null and quads.get_item_index(128) >= 0, "Find native landscape Resample controls for authored paint sources"):
		var before_resize := terrain.get_paint_weights()
		select_option(mode, mode.get_item_index(2))
		select_option(quads, quads.get_item_index(128))
		apply.pressed.emit()
		expect(terrain.get_height_segments_per_cell() == 128 and paint_byte(lower, center / 2) == 40,
				"Resample keeps the procedural output at the same world coordinates")
		var resized_source := terrain.get_active_paint_target_image(upper)
		expect(resized_source.get_size() == Vector2i(257, 129) and resized_source.get_data()[64 * 257 + 128] == 128,
				"Resample keeps an independent source byte on the new exact grid")
		history.undo()
		expect(terrain.get_height_segments_per_cell() == 256 and terrain.get_paint_weights() == before_resize,
				"Resample Undo restores every authored and procedural source byte")


func check_clear_visibility_layer(editor: Control, tabs: TabContainer, visibility_button: Button) -> void:
	var paint_clear := find_control(editor, "TerrainPaintClearVisibilityLayer") as Button
	var sculpt_clear := find_control(editor, "TerrainSculptClearVisibilityLayer") as Button
	var operation := find_control(editor, "TerrainPaintTool") as OptionButton
	var shape := find_control(editor, "TerrainPaintBrushShape") as OptionButton
	if not expect(paint_clear != null and sculpt_clear != null and visibility_button != null, "Both Visibility tools expose Clear Visibility Layer"):
		return
	terrain.clear_height_region_mask()
	terrain.set_visibility_edit_layer_state({})
	var original := int(terrain.get_height_edit_layers()[0].id)
	var upper := terrain.add_height_edit_layer("Visibility Clear Fixture")
	var anchor := Vector2i(256, 128)
	var lower_hole := anchor + Vector2i(-38, -22)
	var legacy_hole := anchor + Vector2i(-38, -53)
	var west_hole := anchor + Vector2i(-36, 19)
	var east_hole := anchor + Vector2i(36, 19)
	var scripted_hole := anchor + Vector2i(36, -30)
	tabs.current_tab = 1
	select_option(operation, 4)
	select_option(shape, 0)
	(find_control(editor, "TerrainPaintVisibilityRadius") as SpinBox).value = 300.0
	terrain.select_height_edit_layer(original)
	await frames(2)
	var legacy_world := Vector2(legacy_hole) * PITCH
	terrain.apply_height_visibility_brush(Vector3(legacy_world.x, 0.0, legacy_world.y), 3.0, true)
	button_at(Vector2(lower_hole) * PITCH, true)
	button_at(Vector2(lower_hole) * PITCH, false)
	terrain.select_height_edit_layer(upper)
	await frames(2)
	for quad: Vector2i in [west_hole, east_hole]:
		button_at(Vector2(quad) * PITCH, true)
		button_at(Vector2(quad) * PITCH, false)
	var from_script := terrain.get_visibility_edit_layer_input(upper)
	from_script.fill_rect(Rect2i(scripted_hole - Vector2i.ONE, Vector2i(4, 4)), Color.WHITE)
	expect(terrain.write_visibility_edit_layer_surface(upper, from_script) == OK and terrain.is_height_quad_hidden(scripted_hole), "Seed a procedural result beside the authored Visibility cuts")
	var saved_vertices := terrain.get_visibility_edit_layer_state()
	var saved_legacy := terrain.get_height_visibility()
	var saved_heights := terrain.get_heights()
	var saved_weights := terrain.get_paint_weights()
	expect(terrain.is_height_quad_hidden(lower_hole) and terrain.is_height_quad_hidden(legacy_hole) and terrain.is_height_quad_hidden(west_hole) and terrain.is_height_quad_hidden(east_hole),
			"Seed authored modern and legacy visibility on both edit layers")
	tabs.current_tab = 0
	visibility_button.pressed.emit()
	await frames(2)
	expect(sculpt_clear.is_visible_in_tree() and not sculpt_clear.disabled, "Sculpt Visibility offers the selected-layer clear action")
	sculpt_clear.pressed.emit()
	expect(not terrain.is_height_quad_hidden(west_hole) and not terrain.is_height_quad_hidden(east_hole), "Clear removes authored holes on the selected upper edit layer")
	expect(terrain.is_height_quad_hidden(lower_hole) and terrain.is_height_quad_hidden(legacy_hole) and terrain.is_height_quad_hidden(scripted_hole),
			"Clear preserves lower and legacy holes and the procedural result")
	expect(terrain.get_heights() == saved_heights and terrain.get_paint_weights() == saved_weights, "Clear Visibility does not change authored heights or material weights")
	history.undo()
	expect(terrain.get_visibility_edit_layer_state() == saved_vertices and terrain.get_height_visibility() == saved_legacy, "One Undo restores exact Visibility sources")
	history.redo()
	expect(not terrain.is_height_quad_hidden(west_hole) and terrain.is_height_quad_hidden(lower_hole), "Redo clears only the original selected Visibility source")
	history.undo()
	tabs.current_tab = 1
	select_option(operation, 4)
	terrain.set_cell_preview_visible(Vector2i(1, 0), false)
	await frames(2)
	expect(paint_clear.is_visible_in_tree() and not paint_clear.disabled, "Paint Visibility exposes the same action")
	paint_clear.pressed.emit()
	terrain.set_cell_preview_visible(Vector2i(1, 0), true)
	expect(not terrain.is_height_quad_hidden(west_hole) and terrain.is_height_quad_hidden(east_hole), "Clear covers loaded components and preserves a manually unloaded component")
	history.undo()
	terrain.set_height_edit_layer_locked(upper, true)
	await frames(2)
	paint_clear.pressed.emit()
	expect(paint_clear.disabled and terrain.get_visibility_edit_layer_state() == saved_vertices, "Clear is disabled for a locked edit layer and leaves its authored data intact")
	terrain.set_height_edit_layer_locked(upper, false)
	terrain.select_height_edit_layer(original)
	await frames(2)
	paint_clear.pressed.emit()
	expect(not terrain.is_height_quad_hidden(lower_hole) and not terrain.is_height_quad_hidden(legacy_hole) and terrain.is_height_quad_hidden(west_hole),
			"Clearing the original edit layer includes legacy quad masks and preserves upper-layer holes")
	history.undo()
	expect(terrain.get_visibility_edit_layer_state() == saved_vertices and terrain.get_height_visibility() == saved_legacy, "Undo restores both modern and legacy holes after clearing the original layer")


func check_reserved_spline_target(editor: Control, tabs: TabContainer) -> void:
	var operation := find_control(editor, "TerrainPaintTool") as OptionButton
	var palette := find_control(editor, "TerrainPaintPalette") as ItemList
	var strength := find_control(editor, "TerrainPaintStrength") as SpinBox
	var actions := find_control(editor, "TerrainPaintTargetActions") as MenuButton
	var shape := find_control(editor, "TerrainPaintBrushShape") as OptionButton
	var reserved := terrain.add_height_edit_layer("Reserved Spline Fixture", 2)
	if not expect(reserved > 0 and terrain.get_landscape_spline_height_layer() == reserved, "Create and select the reserved Landscape Spline edit layer"):
		return
	tabs.current_tab = 1
	select_option(operation, 0)
	select_option(shape, 0)
	strength.value = STRENGTH
	expect(pick_paint_target(palette, &"layer_1"), "Select an assigned Paint material while the spline layer is current")
	await frames(4)
	var before := terrain.get_paint_weights()
	click(false, true)
	expect(before == terrain.get_paint_weights(), "The reserved spline layer rejects ordinary viewport Paint")
	var popup := actions.get_popup()
	expect(not actions.disabled and popup.is_item_disabled(popup.get_item_index(0)) and popup.is_item_disabled(popup.get_item_index(1)) and
			popup.is_item_disabled(popup.get_item_index(2)) and actions.tooltip_text.contains("Landscape Splines"),
			"Paint mutators are disabled with an explanation on the reserved spline layer")
	actions.get_popup().id_pressed.emit(0)
	expect(before == terrain.get_paint_weights(), "Fill Layer does not change the reserved spline source")
	select_option(operation, 4)
	await frames(2)
	var old_visibility := terrain.get_visibility_edit_layer_state()
	click()
	expect(old_visibility == terrain.get_visibility_edit_layer_state(), "The reserved spline layer rejects ordinary viewport Visibility")
	var scripted := terrain.add_height_edit_layer("Procedural Paint Fixture", 1)
	expect(terrain.write_paint_edit_layer_surface(scripted, &"layer_1", flat_target(96)) == OK and terrain.get_landscape_spline_height_layer() == reserved,
			"Ordinary procedural edit layers retain their paint publishing path")


func check_advanced_subtractive_peer_blending() -> void:
	var center := Vector2i(256, 128)
	var additive := &"additive_group_fixture"
	var subtractive := &"subtractive_group_fixture"
	for key: StringName in [additive, subtractive]:
		terrain.set_paint_target_blend_mode(key, 2)
		terrain.set_paint_target_blend_group(key, &"subtractive_peer_fixture")
	var lower := terrain.add_height_edit_layer("Subtractive Group Base")
	if not expect(lower > 0 and terrain.set_paint_target_image(additive, flat_target(100)) and terrain.set_paint_target_image(subtractive, flat_target(80)),
			"Seed two advanced targets in the lower edit layer"):
		return
	var upper := terrain.add_height_edit_layer("Subtractive Group Overlay")
	if not expect(upper > 0 and terrain.set_paint_target_image(additive, flat_target(20)) and terrain.set_paint_target_image(subtractive, flat_target(60)),
			"Seed the advanced targets' raw upper-layer weights"):
		return
	expect(paint_byte(additive, center) == 89, "Two additive peers share the same authored coverage denominator")
	terrain.set_paint_edit_layer_subtractive(upper, subtractive, true)
	expect(paint_byte(additive, center) == 89 and paint_byte(subtractive, center) == 20,
			"The subtractive peer contributes to the additive output's group and subtracts 60 from its own 80")
	terrain.set_paint_edit_layer_alpha(upper, 0.5)
	expect(paint_byte(additive, center) == 94 and paint_byte(subtractive, center) == 50,
			"Half opacity scales both advanced group coverage and the peer's own subtraction")
	var raw_index := center.y * 513 + center.x
	expect(terrain.get_active_paint_target_image(additive).get_data()[raw_index] == 20 and terrain.get_active_paint_target_image(subtractive).get_data()[raw_index] == 60,
			"Group composition preserves the selected layer's authored bytes")
	terrain.set_paint_target_blend_group(subtractive, &"separate_peer_fixture")
	expect(paint_byte(additive, center) == 106 and paint_byte(subtractive, center) == 50,
			"A subtractive target in a separate group leaves the additive coverage denominator alone")


func check_independent_paint_tools(editor: Control, unchanged_heights: PackedFloat32Array) -> void:
	var menu := find_control(editor, "TerrainPaintTool") as OptionButton
	var restriction := find_control(editor, "TerrainPaintRestriction") as OptionButton
	var shape := find_control(editor, "TerrainPaintBrushShape") as OptionButton
	var filter := find_control(editor, "TerrainPaintFilterKernel") as SpinBox
	var direction := find_control(editor, "TerrainPaintFlattenMode") as OptionButton
	var max_layers := find_control(editor, "TerrainPaintMaxLayers") as SpinBox
	var strength := find_control(editor, "TerrainPaintStrength") as SpinBox
	if not expect(menu != null and restriction != null and shape != null and filter != null and direction != null and max_layers != null and strength != null,
			"Paint exposes the native weightmap tools and restrictions"):
		return
	select_option(shape, 0)
	(find_control(editor, "TerrainPaintRadius") as SpinBox).value = 400
	(find_control(editor, "TerrainPaintFalloff") as SpinBox).value = 0
	(find_control(editor, "TerrainPaintApplyWithoutMoving") as CheckBox).button_pressed = false
	terrain.clear_height_region_mask()
	terrain.set_paint_target_image(&"layer_1", flat_target(180))
	terrain.set_paint_target_image(&"layer_2", flat_target(210))
	terrain.set_paint_target_blend_group(&"layer_1", &"Ground")
	terrain.set_paint_target_blend_group(&"layer_2", &"Ground")
	var center := Vector2i(256, 128)
	await frames(2)
	click(false, true)
	var starting_primary := current_weight()
	var starting_peer := paint_byte(&"layer_2", center)
	expect(starting_primary == 198 and starting_peer == 210, "Ctrl paints one target without reducing another target in its group (got %d/%d)" % [starting_primary, starting_peer])
	click()
	expect(current_weight() == starting_primary + 18 and paint_byte(&"layer_2", center) == starting_peer - 18, "Default exclusive painting subtracts the dose from other group members")
	click(true)
	expect(current_weight() == starting_primary and paint_byte(&"layer_2", center) == starting_peer - 18, "Shift erases just the selected target")
	history.undo()
	expect(current_weight() == starting_primary + 18 and paint_byte(&"layer_2", center) == starting_peer - 18, "Undo restores independent, potentially overlapping byte weights")
	select_option(restriction, 3)
	await frames(2)
	click()
	expect(current_weight() == starting_primary + 18, "Component Allow List rejects painting on a component without permission")
	terrain.set_paint_component_allowed(&"layer_1", Vector2i(1, 0), true)
	await frames(2)
	click()
	expect(current_weight() == starting_primary + 18, "Circle Paint rejects the whole footprint when one owner is disallowed")
	terrain.set_height_region_mask(Rect2(Vector2(1, 1), Vector2(5, 5)), false)
	strength.value = 0.0
	paint_modifier(KEY_EQUAL, true)
	click()
	paint_modifier(KEY_EQUAL, false)
	expect(terrain.is_paint_component_allowed(&"layer_1", Vector2i.ZERO) and terrain.is_paint_component_allowed(&"layer_1", Vector2i(1, 0)),
			"Allow-list add uses overlapped components with zero strength and a fully excluding region mask")
	expect(current_weight() == starting_primary + 18, "Allow-list add leaves existing target weights unchanged")
	history.undo()
	expect(not terrain.is_paint_component_allowed(&"layer_1", Vector2i.ZERO) and terrain.is_paint_component_allowed(&"layer_1", Vector2i(1, 0)),
			"Undo restores per-component allow-list membership")
	history.redo()
	terrain.clear_height_region_mask()
	strength.value = STRENGTH
	await frames(2)
	click()
	expect(current_weight() == starting_primary + 36, "Circle Paint crosses the shared edge when both components allow the target")
	strength.value = 0.0
	paint_modifier(KEY_MINUS, true)
	button_at(CENTER, true, false, false, 0.0)
	button_at(CENTER, false, false, false, 0.0)
	paint_modifier(KEY_MINUS, false)
	expect(not terrain.is_paint_component_allowed(&"layer_1", Vector2i.ZERO) and not terrain.is_paint_component_allowed(&"layer_1", Vector2i(1, 0)) and current_weight() == 0,
			"Allow-list remove deletes the selected layer weights from overlapped components at zero strength and pen pressure")
	history.undo()
	expect(current_weight() == starting_primary + 36, "Undo restores weights deleted by allow-list remove")
	strength.value = STRENGTH
	var automatic := find_control(editor, "RestoreAutoTerrainMaterial") as Button
	var original_automatic := terrain.auto_terrain_material
	terrain.auto_terrain_material = CrimsonTerrainAutoMaterial.new()
	await frames(2)
	if expect(automatic != null and automatic.is_visible_in_tree(), "An automatic material exposes the coverage restoration brush"):
		var protected_peer := paint_byte(&"layer_2", center)
		automatic.pressed.emit()
		click()
		expect(current_weight() == starting_primary + 18 and paint_byte(&"layer_2", center) == protected_peer,
				"Restore Automatic Coverage erases allowed paint and preserves disallowed targets")
		pick_paint_target(find_control(editor, "TerrainPaintPalette") as ItemList, &"layer_1")
	terrain.auto_terrain_material = original_automatic
	select_option(restriction, 1)
	terrain.set_paint_target_image(&"layer_1", flat_target())
	terrain.set_paint_target_image(&"layer_2", flat_target())
	var existing_visibility := terrain.get_height_visibility()
	var offset := Vector2i(-32, 0)
	var point := CENTER + Vector2(offset) * PITCH
	terrain.apply_height_visibility_brush(Vector3(point.x - 4.0, 0.0, point.y), 2.0, true)
	expect(terrain.get_height_visibility() != existing_visibility, "Seed a visibility allocation in the capped component")
	max_layers.value = 1
	move_paint_pointer(point)
	await frames(2)
	button_at(point, true)
	button_at(point, false)
	expect(current_weight(offset) == 0, "A component visibility allocation fills the one-layer Paint cap")
	max_layers.value = 2
	await frames(2)
	button_at(point, true)
	button_at(point, false)
	expect(current_weight(offset) == 18, "A two-layer Paint cap leaves capacity beside a visibility allocation")
	terrain.set_height_visibility(existing_visibility)
	max_layers.value = 0
	await check_paint_hover_timing(restriction)
	select_option(restriction, 0)

	var spike := flat_target()
	spike.set_pixelv(center, Color.WHITE * (225.0 / 255.0))
	terrain.set_paint_target_image(&"layer_1", spike)
	(find_control(editor, "TerrainPaintStrength") as SpinBox).value = 1.0
	filter.value = 1
	select_option(menu, 1)
	click()
	expect_weight(25, "Weightmap Smooth averages the 3×3 kernel on the authored grid")

	var anchor := flat_target()
	anchor.fill_rect(Rect2i(center - Vector2i.ONE, Vector2i(3, 3)), Color.WHITE * (200.0 / 255.0))
	terrain.set_paint_target_image(&"layer_1", anchor)
	select_option(menu, 2)
	var before_height_only_modes := terrain.get_paint_target_image(&"layer_1").get_data()
	for mode in [3, 4]:
		var index := direction.get_item_index(mode)
		if not expect(index >= 0, "Weightmap Flatten includes height-only mode %d" % mode):
			continue
		select_option(direction, index)
		click()
		expect(terrain.get_paint_target_image(&"layer_1").get_data() == before_height_only_modes,
				"Weightmap Flatten mode %d leaves every authored weight byte unchanged" % mode)
	select_option(direction, 1)
	click()
	expect(current_weight(Vector2i(4, 0)) == 200, "Weightmap Flatten raises the selected layer toward the sampled stroke anchor")
	expect(terrain.get_heights() == unchanged_heights, "Native weightmap tools leave terrain height bit-for-bit unchanged")
	var snapshot := terrain.get_paint_weights()
	expect(terrain.save_terrain() == OK, "Save the isolated terrain with independent targets")
	var path: String = terrain.storage_path.path_join("heightfield.res")
	var stored := ResourceLoader.load(path, "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	if expect(stored != null, "Reload the saved heightfield"):
		expect(stored.get_meta("terrain_paint_target_state", {}) == snapshot.target_state,
				"The heightfield preserves independent weightbytes and editing rules")
		expect(stored.get_meta("terrain_paint_weights", {}) == snapshot.coarse,
				"The independent target maps retain a compatible projection for older terrain LOD readers")


func check_paint_startup_slowdown(editor: Control) -> void:
	var disable_key := "crimson/landscape/disable_paint_startup_slowdown"
	var gamma_key := "crimson/landscape/paint_strength_gamma"
	var saved_disable: bool = ProjectSettings.get_setting(disable_key, true)
	var saved_gamma: float = ProjectSettings.get_setting(gamma_key, 2.2)
	var target_on := find_control(editor, "TerrainPaintUseTargetValue") as CheckBox
	var target := find_control(editor, "TerrainPaintOpacity") as SpinBox
	var weights := terrain.get_paint_weights()
	expect(saved_disable, "Startup slowdown is disabled by default in project settings")
	ProjectSettings.set_setting(disable_key, false)
	button_at(CENTER, true)
	expect_weight(18, "Optional startup slowdown starts with the default single dose")
	ProjectSettings.set_setting(disable_key, true)
	ProjectSettings.set_setting(gamma_key, 0.0)
	for next_weight: int in [18, 19, 20]:
		move_paint_pointer(CENTER, true)
		await frames(2)
		expect_weight(next_weight, "Held stroke uses accumulated brush coverage and the settings captured on press")
	button_at(CENTER, false)
	history.undo()
	expect(terrain.get_paint_weights() == weights, "Undo restores all authored bytes after a slowed stroke")
	history.redo()
	expect_weight(20, "Redo restores the slowed stroke's final byte")
	ProjectSettings.set_setting(gamma_key, saved_gamma)
	ProjectSettings.set_setting(disable_key, false)
	click()
	expect_weight(38, "A fresh stroke resets the retained original and coverage")
	button_at(CENTER, true, true)
	expect_weight(20, "Shift erasing begins with the ordinary dose")
	move_paint_pointer(CENTER, true, true)
	await frames(2)
	expect_weight(19, "Optional slowdown also attenuates a continuous erase stroke")
	button_at(CENTER, false, true)
	target_on.button_pressed = true
	target.value = 100
	button_at(CENTER, true)
	var byte := int(lerpf(19.0, 255.0, pow(STRENGTH, saved_gamma)))
	expect_weight(byte, "Target Weight reads the current byte while slowdown is enabled")
	move_paint_pointer(CENTER, true)
	await frames(2)
	byte = int(lerpf(float(byte), 255.0, pow(STRENGTH, saved_gamma)))
	expect_weight(byte, "Target Weight continues without the startup accumulator")
	button_at(CENTER, false)
	target_on.button_pressed = false
	ProjectSettings.set_setting(disable_key, saved_disable)
	terrain.set_paint_weights(weights)


func check_paint_hover_timing(restriction: OptionButton) -> void:
	var before := terrain.get_paint_weights()
	var offset := Vector2i(40, 0)
	var left := CENTER - Vector2(offset) * PITCH
	var right := CENTER + Vector2(offset) * PITCH
	terrain.set_paint_target_image(&"layer_1", flat_target())
	terrain.set_paint_component_allowed(&"layer_1", Vector2i.ZERO, true)
	terrain.set_paint_component_allowed(&"layer_1", Vector2i(1, 0), false)
	select_option(restriction, 3)
	move_paint_pointer(right)
	await frames(2)
	button_at(left, true)
	button_at(left, false)
	expect(current_weight(-offset) == 0, "The last disallowed hover blocks a stamp before the next brush tick")
	await frames(2)
	button_at(left, true)
	button_at(left, false)
	expect(current_weight(-offset) == 18, "A brush tick at the allowed position enables the next stamp")
	click()
	var allowed_edge_interior := Vector2i(-2, 0)
	expect(current_weight(allowed_edge_interior) == 18 and current_weight() == 0 and current_weight(Vector2i(2, 0)) == 0,
			"A cached allowed hover paints only the allowed side of an immediate stamp, leaving the shared edge and forbidden side clear")
	await frames(2)
	click()
	expect(current_weight(allowed_edge_interior) == 18 and current_weight() == 0,
			"Once the hover reaches the forbidden side of the boundary, further stamps leave both samples unchanged")
	terrain.set_paint_weights(before)


func check_named_paint_target(editor: Control) -> void:
	var picker := find_control(editor, "TerrainPaintPalette") as ItemList
	var menu := find_control(editor, "TerrainPaintTool") as OptionButton
	if not expect(picker != null and menu != null, "The viewport palette exposes named material targets"):
		return
	var moss := LegacySpecularMaterial3D.new()
	moss.resource_name = "Moss Test Material"
	moss.albedo_color = Color(0.1, 0.72, 0.13)
	terrain.set_paint_target_material(&"moss_cover", moss)
	var center := Vector2i(256, 128)
	var map := flat_target()
	map.fill_rect(Rect2i(center - Vector2i(8, 8), Vector2i(17, 17)), Color.WHITE * (192.0 / 255.0))
	terrain.set_paint_target_image(&"moss_cover", map)
	await frames(6)
	if not expect(picker.is_visible_in_tree() and pick_paint_target(picker, &"moss_cover"), "A fifth material becomes an editable palette target"):
		return
	select_option(menu, 0)
	(find_control(editor, "TerrainPaintStrength") as SpinBox).value = STRENGTH
	click()
	expect(paint_byte(&"moss_cover", center) == 210, "A named target receives the normal Paint dose through the native viewport")
	await frames(4)

	var pending: Array[Node] = [terrain]
	var named_shader := false
	var named_atlas := false
	var shader_source := ""
	while not pending.is_empty():
		var node: Node = pending.pop_back()
		pending.append_array(node.get_children(true))
		var mesh := node as MeshInstance3D
		if mesh == null or mesh.mesh == null or mesh.mesh.get_surface_count() == 0:
			continue
		var material := mesh.get_active_material(0) as ShaderMaterial
		if material == null or material.shader == null:
			continue
		var code := material.shader.code
		if code.contains("paint_named_0_highlight") or code.contains("paint_named_0_specular"):
			named_shader = code.contains("add_surface(result, projection, geometry_normal, paint_named_0_weight")
			var atlas := material.get_shader_parameter("terrain_named_weights") as Texture2DArray
			named_atlas = atlas != null and atlas.get_layers() == 2
			if named_shader and named_atlas:
				shader_source = code
				break
	expect(named_shader, "The preview shader composes the named Legacy material through the existing terrain lighting")
	expect(named_atlas, "The preview material receives a packed atlas including the named target and four reserved channels")
	if not shader_source.is_empty():
		await validate_named_shader(editor, shader_source)
	var restore := find_control(editor, "RestoreAutoTerrainMaterial") as Button
	terrain.auto_terrain_material = CrimsonTerrainAutoMaterial.new()
	await frames(4)
	if expect(restore != null and restore.is_visible_in_tree(), "An assigned automatic material exposes the Restore Automatic Coverage brush"):
		var old_builtin := paint_byte(&"layer_1", center)
		restore.pressed.emit()
		click()
		expect(paint_byte(&"moss_cover", center) == 192, "Restoring automatic coverage removes only the native Paint dose from a named layer")
		expect(paint_byte(&"layer_1", center) == maxi(0, old_builtin - 18), "Restoring automatic coverage also removes built-in manual coverage")


func validate_named_shader(editor: Control, code: String) -> void:
	# The editor's native shader parser runs without a graphics context.
	var shader := Shader.new()
	shader.code = code.replace("#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS", "#if 1")
	shader.take_over_path("res://terrain-named-paint-compiler-probe.gdshader")
	EditorInterface.edit_resource(shader)
	await frames(12)
	var edit: CodeEdit
	for control in editor.find_children("*", "CodeEdit", true, false):
		if control.text == shader.code:
			edit = control
			break
	if not expect(edit != null, "The native editor opens the generated Forward+ shader for validation"):
		return
	var editor_panel: Node = edit
	while editor_panel != null and editor_panel.get_class() != "CodeTextEditor":
		editor_panel = editor_panel.get_parent()
	if not expect(editor_panel != null, "The shader compiler result is available in its code panel"):
		return
	var errors := PackedStringArray()
	for label in editor_panel.find_children("*", "RichTextLabel", true, false):
		var parsed: String = label.get_parsed_text()
		if parsed.begins_with("Error"):
			errors.push_back(parsed)
	expect(errors.is_empty(), "The native shader parser accepts the generated Forward+ material. %s" % " ".join(errors))
	EditorInterface.set_main_screen_editor("3D")


func pick_paint_target(palette: ItemList, target: StringName) -> bool:
	for row in palette.item_count:
		if StringName(palette.get_item_metadata(row)) == target:
			palette.select(row)
			palette.item_selected.emit(row)
			return true
	return false
