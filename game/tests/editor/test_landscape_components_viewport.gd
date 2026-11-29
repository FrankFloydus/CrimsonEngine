extends "test_landscape_ramp_viewport.gd"


func _make_scene() -> String:
	var scene := Node3D.new()
	var ground := CrimsonTerrain.new()
	scene.name = "ComponentsViewportFixture"
	ground.name = "Terrain"
	ground.storage_path = "res://terrain-components"
	ground.sculpt_resolution = 63
	ground.show_terrain_overview = true
	ground.water_enabled = false
	scene.add_child(ground)
	ground.owner = scene
	var packed := PackedScene.new()
	var ok := ground.create_flat(Vector2i(2, 2), 64, ground.sculpt_resolution) and ground.save_terrain() == OK and packed.pack(scene) == OK
	scene.free()
	var path := "res://components-viewport.tscn"
	return path if ok and ResourceSaver.save(packed, path) == OK else ""


func _choose(option: OptionButton, index: int) -> void:
	option.select(index)
	option.item_selected.emit(index)


func _run() -> void:
	if not await _setup_fixture():
		quit(1)
		return
	var manage := editor.find_child("TerrainModeSettings", true, false) as Button
	var tool := editor.find_child("TerrainComponentTool", true, false) as OptionButton
	var size := editor.find_child("TerrainComponentBrushSize", true, false) as SpinBox
	if not _check(manage != null and tool != null and size != null, "Find the native Manage component tools"):
		quit(1)
		return
	manage.pressed.emit()
	await _frames(10)
	edit.button_pressed = true
	await _frames(10)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 160
	camera.global_position = Vector3(64, 160, 64)
	camera.look_at(Vector3(64, 0, 64), Vector3.FORWARD)
	var first := Vector3(32, 0, 32)
	var second := Vector3(96, 0, 32)
	var third := Vector3(32, 0, 96)
	_check(tool.selected == 0 and size.value == 1.0, "Select starts with a one-component footprint")
	_drag(camera.unproject_position(first), camera.unproject_position(second))
	_check(terrain.get_selected_terrain_components() == [Vector2i(0, 0), Vector2i(1, 0)], "A single drag selects two components")
	_click(first)
	_check(terrain.get_selected_terrain_components() == [Vector2i(1, 0)], "A stroke starting on selection removes components")
	_check(history.undo() and terrain.get_selected_terrain_components().size() == 2, "Selection changes are undoable")
	_choose(tool, 2)
	_click(third)
	_check(not terrain.has_terrain_component(Vector2i(0, 0)) and not terrain.has_terrain_component(Vector2i(1, 0)), "Delete prioritizes the selection over its current brush hit")
	_check(terrain.has_terrain_component(Vector2i(0, 1)) and terrain.has_terrain_component(Vector2i(1, 1)), "Delete leaves adjacent unselected components")
	_check(terrain.get("_landscape_heightmap_layout") == {}, "Delete preserves the existing bulk atlas for surviving components")
	_check(terrain.pick_surface(first + Vector3.UP * 4.0, Vector3.DOWN) == null, "The deleted cell is absent from viewport picking")
	_check(history.undo() and terrain.has_terrain_component(Vector2i(0, 0)) and terrain.get_selected_terrain_components().size() == 2, "Delete Undo restores components and selection")
	_check(history.redo(), "Delete Redo removes the selected components again")
	_check(terrain.save_terrain() == OK, "Save persists the sparse terrain")
	_check(not FileAccess.file_exists(terrain.get_cell_scene_path(Vector2i.ZERO)), "Save retires the removed collision and mesh cell")
	_check(FileAccess.file_exists(terrain.get_cell_scene_path(Vector2i(0, 1))), "Save keeps an untouched adjacent cell")
	_choose(tool, 1)
	_click(first)
	_check(terrain.has_terrain_component(Vector2i.ZERO) and not terrain.has_terrain_component(Vector2i(1, 0)), "Add in a gap fills the indicated component alone")
	var gap_layout: Dictionary = terrain.get("_landscape_heightmap_layout")
	_check(gap_layout.get("bulk_components") == Rect2i(0, 0, 2, 2) and
			gap_layout.get("independent_components") == [Vector2i.ZERO], "Re-adding a gap allocates a separate heightmap for just the new component")
	_check(terrain.pick_surface(first + Vector3.UP * 4.0, Vector3.DOWN) != null, "Added component can be picked again")
	_check(history.undo() and not terrain.has_terrain_component(Vector2i.ZERO), "Add Undo restores the gap")
	_check(terrain.get("_landscape_heightmap_layout") == {}, "Add Undo restores the original heightmap identities")
	_check(history.redo() and terrain.get("_landscape_heightmap_layout") == gap_layout, "Add Redo restores the independent page")
	history.undo()
	_check(history.undo() and terrain.has_terrain_component(Vector2i.ZERO), "Undo restores the original full set before expanding")
	var old_origin := terrain.position
	_click(Vector3(-32, 0, 32))
	_check(terrain.position == old_origin - Vector3(64, 0, 0), "Adding west expands the component grid and preserves the old world positions")
	_check(terrain.get_cell_count() == Vector2i(3, 2) and terrain.has_terrain_component(Vector2i.ZERO) and not terrain.has_terrain_component(Vector2i(0, 1)), "West expansion creates just the indicated component")
	var expanded_layout: Dictionary = terrain.get("_landscape_heightmap_layout")
	_check(expanded_layout.get("bulk_components") == Rect2i(1, 0, 2, 2) and
			expanded_layout.get("independent_components") == [], "West expansion shifts the bulk origin and gives new outside cells separate pages")
	_check(terrain.pick_surface(Vector3(96, 4, 32), Vector3.DOWN) == Vector3(96, 0, 32), "Original terrain can still be picked in the same world position")
	_check(history.undo() and terrain.position == old_origin and terrain.get_cell_count() == Vector2i(2, 2), "Expansion Undo restores the original grid and actor origin")
	_check(terrain.get("_landscape_heightmap_layout") == {}, "Expansion Undo restores the original atlas origin")
	await _test_loaded_component_tools(tool, size)
	await _test_deleted_region_mask(manage, tool)
	_test_elevated_add_ghost(tool)
	await _test_add_rebuilds_height_layers(tool)
	_test_component_held_drag(tool)
	await _test_deleted_component_foliage(tool, size)
	print("LANDSCAPE_COMPONENTS assertions=%d failures=%d" % [checks, failures])
	quit(1 if failures else 0)

func _test_loaded_component_tools(tool: OptionButton, size: SpinBox) -> void:
	var west := Vector2i.ZERO
	var east := Vector2i(1, 0)
	var south_west := Vector2i(0, 1)
	var south_east := Vector2i.ONE
	var point := Vector3(48, 0, 48)
	var east_point := Vector3(96, 0, 32)
	var south_point := Vector3(32, 0, 96)
	var east_only: Array[Vector2i] = [east]
	var mixed: Array[Vector2i] = [east, west]
	var empty: Array[Vector2i] = []
	_choose(tool, 0)
	terrain.set_selected_terrain_components(empty)
	_click(east_point)
	_check(terrain.get_selected_terrain_components() == [east], "Select a live component before unloading it")
	terrain.set_cell_preview_visible(east, false)
	await _frames(3)
	_check(terrain.get_selected_terrain_components().is_empty() and terrain.has_terrain_component(east),
			"Unloading clears component selection while preserving its authored slot")
	_check(terrain.pick_surface(east_point + Vector3.UP * 4.0, Vector3.DOWN) == null,
			"The explicitly unloaded cell is unavailable to viewport picking")

	size.value = 2
	_click(point)
	_check(terrain.get_selected_terrain_components() == [west, south_west, south_east],
			"A wide Select brush skips the unloaded cell in its footprint")
	if history.has_undo():
		history.undo()
		_check(terrain.get_selected_terrain_components().is_empty(), "Select Undo leaves the unloaded cell unselected")

	_choose(tool, 2)
	_click(point)
	_check(terrain.has_terrain_component(east) and not terrain.has_terrain_component(west)
			and not terrain.has_terrain_component(south_west) and not terrain.has_terrain_component(south_east),
			"A wide Delete footprint removes only the loaded components")
	if history.has_undo():
		history.undo()
		_check(terrain.has_terrain_component(west) and terrain.has_terrain_component(south_east),
				"Delete Undo restores the loaded components")

	size.value = 1
	_choose(tool, 1)
	var previous_action := history.get_current_action()
	_click(east_point)
	_check(terrain.has_terrain_component(east) and history.get_current_action() == previous_action
			and terrain.pick_surface(east_point + Vector3.UP * 4.0, Vector3.DOWN) == null,
			"Add leaves an unloaded authored slot alone")
	terrain.set_cell_preview_visible(east, true)
	await _frames(3)
	_choose(tool, 0)
	_click(east_point)
	_check(terrain.get_selected_terrain_components() == [east], "A reloaded component is selectable again")

	var level := Node3D.new()
	level.name = "ManageVisibilityLevel"
	var scene := EditorInterface.get_edited_scene_root()
	scene.add_child(level)
	terrain.set_landscape_component_levels({east: terrain.get_path_to(level)})
	terrain.set_selected_terrain_components(mixed)
	level.hide()
	_choose(tool, 2)
	_check(terrain.get_selected_terrain_components() == [west],
			"Switching to Delete drops any selected components whose level has become hidden")
	_click(south_point)
	_check(terrain.has_terrain_component(east) and not terrain.has_terrain_component(west)
			and terrain.has_terrain_component(south_west),
			"Delete keeps a live selection's priority over the brush while skipping hidden selected components")
	if history.has_undo():
		history.undo()
		_check(terrain.get_selected_terrain_components() == [west] and terrain.has_terrain_component(west),
				"Undo restores only the selected loaded component")

	level.show()
	terrain.set_selected_terrain_components(east_only)
	level.hide()
	_click(south_point)
	_check(terrain.has_terrain_component(east) and not terrain.has_terrain_component(south_west),
			"A selection that becomes hidden after choosing Delete falls back to the live brush")
	if history.has_undo():
		history.undo()
		_check(terrain.get_selected_terrain_components().is_empty() and terrain.has_terrain_component(south_west),
				"Undo of the fallback never resurrects an unloaded selection")
	terrain.set_landscape_component_levels({})
	level.free()


@warning_ignore("integer_division")
func _region_selection_vertex(state: Dictionary, vertex: Vector2i) -> float:
	var side: int = state.block_side
	var weights: PackedFloat32Array = state.selection.get(vertex / side, PackedFloat32Array())
	var at := vertex % side
	return 0.0 if weights.is_empty() else weights[at.y * side + at.x]


func _test_deleted_region_mask(manage: Button, tool: OptionButton) -> void:
	var sculpt := editor.find_child("TerrainModeSculpt", true, false) as Button
	var sculpt_tools := editor.find_child("TerrainSculptTools", true, false)
	var mask_button: Button
	for item in sculpt_tools.get_children():
		if item is Button and item.text == "Region Selection":
			mask_button = item
	if not _check(mask_button != null, "Find the native Sculpt Region Selection tool"):
		return
	sculpt.pressed.emit()
	mask_button.pressed.emit()
	(editor.find_child("TerrainSculptRegionRadius", true, false) as SpinBox).value = 800.0
	(editor.find_child("TerrainSculptRegionStrength", true, false) as SpinBox).value = 0.65
	await _frames(3)
	var inside := Vector2(60, 60)
	var right_border := Vector2i(63, 59)
	var bottom_border := Vector2i(59, 63)
	var neighbor := Vector2i(65, 65)
	var isolated := Vector2(17, 17)
	_click(Vector3(63, 0, 63))
	_click(Vector3(17, 0, 17))
	var original := terrain.get_height_region_mask_state()
	var border_weight := _region_selection_vertex(original, right_border)
	var bottom_weight := _region_selection_vertex(original, bottom_border)
	var neighbor_weight := _region_selection_vertex(original, neighbor)
	_check(terrain.sample_height_region_selection(inside) > 0.0 and border_weight > 0.0 and bottom_weight > 0.0
			and neighbor_weight > 0.0 and terrain.sample_height_region_selection(isolated) > 0.0,
			"Real brush strokes select the deleted component interior, both positive borders, and a neighbor")
	manage.pressed.emit()
	await _frames(3)
	edit.button_pressed = true
	await _frames(3)
	_choose(tool, 2)
	_click(Vector3(32, 0, 32))
	_check(not terrain.has_terrain_component(Vector2i.ZERO) and terrain.sample_height_region_selection(inside) == 0.0
			and terrain.sample_height_region_selection(isolated) == 0.0,
			"Delete removes painted region samples throughout the deleted component")
	var remaining := terrain.get_height_region_mask_state()
	_check(_region_selection_vertex(remaining, right_border) == border_weight
			and _region_selection_vertex(remaining, bottom_border) == bottom_weight
			and _region_selection_vertex(remaining, neighbor) == neighbor_weight,
			"Delete preserves both positive border vertices and neighboring region weights")
	_check(history.undo() and terrain.has_terrain_component(Vector2i.ZERO) and terrain.get_height_region_mask_state() == original,
			"One Delete Undo restores the complete painted mask and component")
	_check(history.redo() and not terrain.has_terrain_component(Vector2i.ZERO)
			and terrain.sample_height_region_selection(inside) == 0.0,
			"One Delete Redo removes the component region selection again")
	_choose(tool, 1)
	_click(Vector3(32, 0, 32))
	_check(terrain.has_terrain_component(Vector2i.ZERO) and terrain.sample_height_region_selection(inside) == 0.0,
			"Adding the same component cannot restore the deleted interior selection")


func _test_elevated_add_ghost(tool: OptionButton) -> void:
	var heights := terrain.get_heights()
	heights.fill(20.0)
	terrain.set_heights(heights)
	var original_transform := terrain.transform
	var original_count := terrain.get_cell_count()
	var original_gaps := terrain.get_inactive_terrain_components()
	_choose(tool, 1)
	camera.size = 140.0
	camera.global_position = Vector3(-140, 60, 26)
	var target := Vector3(-30, 20, 26)
	camera.look_at(target, Vector3.UP)
	_click(target)
	var expanded := terrain.get_cell_count() == Vector2i(3, 2) and terrain.position.x == original_transform.origin.x - 64.0
	if _check(expanded, "Oblique Add picks the elevated ghost quad adjoining the west rim"):
		_check(terrain.pick_surface(Vector3(-30, 40, 26), Vector3.DOWN) == target,
				"Added terrain inherits the height along the shared rim")
		_check(history.undo() and terrain.transform == original_transform and terrain.get_cell_count() == original_count
				and terrain.get_heights() == heights and terrain.get_inactive_terrain_components() == original_gaps,
				"One Add Undo restores the exact terrain layout, height samples, and origin")
		_check(history.redo() and terrain.pick_surface(Vector3(-30, 40, 26), Vector3.DOWN) == target,
				"One Add Redo restores the elevated tile without changing the sampled height")
		history.undo()

	var diagonal := Vector2i.ONE
	var sparse: Array[Vector2i] = [Vector2i(1, 0), Vector2i(0, 1), diagonal]
	terrain.set_inactive_terrain_components(sparse)
	camera.size = 300.0
	camera.global_position = Vector3(64, 160, 64)
	camera.look_at(Vector3(64, 0, 64), Vector3.FORWARD)
	var before_add := history.get_current_action()
	_click(Vector3(161, 20, 157))
	_check(terrain.get_cell_count() == original_count and history.get_current_action() == before_add,
			"Add has no ghost for an empty component beyond the live eight-neighbor frontier")
	var diagonal_point := Vector3(84, 20, 92)
	_click(diagonal_point)
	_check(terrain.has_terrain_component(diagonal) and not terrain.has_terrain_component(Vector2i(1, 0))
			and not terrain.has_terrain_component(Vector2i(0, 1)),
			"Add fills a ghost with only a diagonal neighbor and leaves the side gaps intact")


func _test_add_rebuilds_height_layers(tool: OptionButton) -> void:
	var empty: Array[Vector2i] = []
	terrain.set_inactive_terrain_components(empty)
	if not _check(terrain.enable_height_edit_layers(), "Enable independent height layers for component replacement"):
		return
	var detail_id := terrain.add_height_edit_layer("Detail")
	var hidden_id := terrain.add_height_edit_layer("Locked and hidden")
	var state := terrain.get_height_edit_layer_state()
	var stride: int = state.sample_size.x
	var base := PackedFloat32Array()
	base.resize(stride * state.sample_size.y)
	base.fill(10.0)
	var detail := base.duplicate()
	detail.fill(4.0)
	var hidden := base.duplicate()
	hidden.fill(6.0)
	for z in range(1, 63):
		for x in range(64, 126):
			var at := z * stride + x
			base[at] = 32.0
			detail[at] = 14.0
			hidden[at] = 18.0
	state.layers[0].imported = base
	state.layers[1].imported = detail
	state.layers[1].alpha = 0.5
	state.layers[2].imported = hidden
	state.layers[2].visible = false
	state.layers[2].locked = true
	state.selected = detail_id
	if not _check(terrain.set_height_edit_layer_state(state), "Seed independent raw heights with a hidden and locked layer"):
		return
	var vertex := 30 * stride + 94
	var target := Vector3(96, 0, 30)
	var cell := Vector2i(1, 0)
	_check(terrain.get_heights()[vertex] == 39.0, "The original component contains marked interior heights")
	_choose(tool, 2)
	_click(target)
	_check(not terrain.has_terrain_component(cell), "Delete targets the authored layered component")
	var deleted := terrain.get_height_edit_layer_state()
	_choose(tool, 1)
	_click(target)
	_check(terrain.has_terrain_component(cell) and terrain.get_heights()[vertex] == 12.0,
			"Add fills the visible height by extrapolating from the adjoining terrain")
	terrain.set_height_edit_layer_visible(detail_id, false)
	_check(terrain.get_heights()[vertex] == 10.0, "Hiding the detail layer reveals the new independent base height")
	terrain.set_height_edit_layer_visible(hidden_id, true)
	_check(terrain.get_heights()[vertex] == 16.0, "A hidden and locked manual layer inherits its own neighboring height data")
	terrain.set_height_edit_layer_visible(hidden_id, false)
	terrain.set_height_edit_layer_visible(detail_id, true)
	var added := terrain.get_height_edit_layer_state()
	_check(history.undo() and not terrain.has_terrain_component(cell) and terrain.get_height_edit_layer_state() == deleted,
			"One Add Undo restores the exact independent layers and the gap")
	_check(history.redo() and terrain.has_terrain_component(cell) and terrain.get_height_edit_layer_state() == added
			and terrain.get_height_edit_layer_input(detail_id)[vertex] == 10.0 and terrain.get_heights()[vertex] == 12.0,
			"One Add Redo restores independent base and detail heights as well as the tile")

	var exterior := Vector3(-30, 12, 26)
	_click(exterior)
	_check(terrain.get_cell_count() == Vector2i(3, 2) and terrain.pick_surface(exterior + Vector3.UP * 30.0, Vector3.DOWN) == exterior,
			"An exterior Add expands the layered grid and inherits the neighboring surface")
	terrain.set_height_edit_layer_visible(detail_id, false)
	var exterior_base := Vector3(-30, 10, 26)
	await _frames(4)
	_check(terrain.pick_surface(exterior_base + Vector3.UP * 30.0, Vector3.DOWN) == exterior_base,
			"Hiding detail after exterior Add preserves an independent base in the new tile")
	terrain.set_height_edit_layer_visible(detail_id, true)
	_check(history.undo() and terrain.get_cell_count() == Vector2i(2, 2) and terrain.get_height_edit_layer_state() == added
			and terrain.position == Vector3.ZERO,
			"Exterior Add Undo restores both the layer grid and terrain origin")


func _test_component_held_drag(tool: OptionButton) -> void:
	var north_west := Vector2i.ZERO
	var north_east := Vector2i(1, 0)
	var cells: Array[Vector2i] = [north_west, north_east]
	var empty: Array[Vector2i] = []
	terrain.set_selected_terrain_components(empty)
	terrain.set_inactive_terrain_components(empty)
	var state := terrain.get_height_edit_layer_state()
	var stride: int = state.sample_size.x
	var west_vertex := 25 * stride + 28
	var east_vertex := 25 * stride + 91
	var base: PackedFloat32Array = state.layers[0].imported.duplicate()
	base[west_vertex] = 31.0
	base[east_vertex] = 35.0
	state.layers[0].imported = base
	state.layers[0].blocks = {}
	terrain.set_height_edit_layer_state(state)
	var layers_before := terrain.get_height_edit_layer_state()
	var region := terrain.get_height_region_mask_state()
	var marked := PackedFloat32Array()
	marked.resize(32 * 32)
	marked.fill(0.75)
	region.selection = {Vector2i.ZERO: marked, Vector2i(2, 0): marked}
	region.step = 64.0 / 63.0
	terrain.set_height_region_mask_state(region)
	region = terrain.get_height_region_mask_state()
	var before_action := history.get_current_action()
	var from := camera.unproject_position(Vector3(31, 0, 27))
	var to := camera.unproject_position(Vector3(94, 0, 28))
	_choose(tool, 2)
	_move(from, from, false)
	_button(from, true)
	_check(not terrain.has_terrain_component(north_west), "Delete updates occupancy when a held viewport stroke starts")
	_move(from, to, true)
	_check(not terrain.has_terrain_component(north_east), "Delete updates the second footprint before mouse release")
	_button(to, false)
	_check(history.get_current_action() == before_action + 1 and terrain.get_height_region_mask_state().selection.is_empty(),
			"Delete records one held stroke and clears the region mask from both footprints")
	_check(history.undo() and terrain.has_terrain_component(north_west) and terrain.has_terrain_component(north_east)
			and terrain.get_height_region_mask_state() == region,
			"One Delete Undo restores both components and the exact painted region selection")
	_check(history.redo() and not terrain.has_terrain_component(north_west) and not terrain.has_terrain_component(north_east),
			"One Delete Redo removes both components")

	# Both gaps must be present so this gesture checks Add independently of Delete.
	terrain.set_inactive_terrain_components(cells)
	var detail_id: int = state.layers[1].id
	before_action = history.get_current_action()
	_choose(tool, 1)
	_move(from, from, false)
	_button(from, true)
	_check(terrain.has_terrain_component(north_west), "Add updates occupancy when a held viewport stroke starts")
	_move(from, to, true)
	_check(terrain.has_terrain_component(north_east), "Add updates the second footprint before mouse release")
	_button(to, false)
	var layers_after := terrain.get_height_edit_layer_state()
	var filled_base := terrain.get_height_edit_layer_input(detail_id)
	_check(history.get_current_action() == before_action + 1 and filled_base[west_vertex] == 10.0 and filled_base[east_vertex] == 10.0,
			"One held Add writes each new component's independent height layer")
	_check(history.undo() and not terrain.has_terrain_component(north_west) and not terrain.has_terrain_component(north_east)
			and terrain.get_height_edit_layer_state() == layers_before,
			"One Add Undo restores both gaps and pre-stroke layers")
	_check(history.redo() and terrain.has_terrain_component(north_west) and terrain.has_terrain_component(north_east)
			and terrain.get_height_edit_layer_state() == layers_after,
			"One Add Redo restores both components and their layer data")

	camera.size = 440.0
	camera.global_position = Vector3(-12, 160, 64)
	camera.look_at(Vector3(-12, 0, 64), Vector3.FORWARD)
	var first_west := Vector3(-28, 12, 26)
	var second_west := Vector3(-91, 12, 26)
	before_action = history.get_current_action()
	_drag(camera.unproject_position(first_west), camera.unproject_position(second_west))
	_check(terrain.position.x == -128.0 and terrain.get_cell_count() == Vector2i(4, 2)
			and history.get_current_action() == before_action + 1,
			"Add keeps following the held pointer after the first exterior stamp shifts the terrain origin")
	_check(history.undo() and terrain.position == Vector3.ZERO and terrain.get_cell_count() == Vector2i(2, 2)
			and terrain.get_height_edit_layer_state() == layers_after,
			"One Undo reverses both exterior expansions and restores the original origin and layers")
	_check(history.redo() and terrain.position.x == -128.0 and terrain.get_cell_count() == Vector2i(4, 2)
			and terrain.pick_surface(second_west + Vector3.UP * 20.0, Vector3.DOWN) == second_west,
			"One Redo replays both exterior expansions in order with a pickable surface")


func _foliage_placement(at: Vector3, seed: int) -> PackedVector3Array:
	return PackedVector3Array([at, Vector3.UP, Vector3(seed, 0, 0)])


func _test_deleted_component_foliage(tool: OptionButton, size: SpinBox) -> void:
	if not _check(history.undo() and terrain.get_cell_count() == Vector2i(2, 2), "Start foliage deletion in the original component grid"):
		return
	var visible_type := CrimsonFoliageType.new()
	visible_type.source = BoxMesh.new()
	var dormant_type := CrimsonFoliageType.new()
	terrain.foliage_types = [visible_type, dormant_type]
	var scene := EditorInterface.get_edited_scene_root()
	var receiver := MeshInstance3D.new()
	receiver.name = "IndependentFoliageReceiver"
	receiver.mesh = BoxMesh.new()
	receiver.position = Vector3(25, 12, 26)
	scene.add_child(receiver)
	receiver.owner = scene
	var receiver_transform := receiver.transform
	var receiver_path := terrain.get_path_to(receiver)
	var west := Vector2i(3, 3)
	var east := Vector2i(11, 3)
	var neighbor := Vector2i(3, 11)
	var unloaded := Vector2i(11, 11)
	var ground := {
		west: {0: _foliage_placement(Vector3(27, 12, 26), 1), 1: _foliage_placement(Vector3(29, 12, 26), 2)},
		east: {0: _foliage_placement(Vector3(91, 12, 26), 3)},
		neighbor: {0: _foliage_placement(Vector3(27, 12, 91), 4)},
		unloaded: {1: _foliage_placement(Vector3(91, 12, 91), 5)},
	}
	var mesh_placement := {Vector2i.ZERO: {0: _foliage_placement(Vector3(0, 0.5, 0), 6)}}
	terrain.apply_foliage_patch(ground)
	terrain.apply_foliage_patch({receiver_path: mesh_placement})
	var unloaded_cell := Vector2i.ONE
	terrain.set_cell_preview_visible(unloaded_cell, false)
	await _frames(4)
	var original := terrain.get_foliage_chunks()
	_check(original == ground and terrain.get_foliage_instance_count(0) == 4 and terrain.get_foliage_instance_count(1) == 2,
			"Fixture has rendered and dormant terrain records plus an independent mesh receiver")
	_choose(tool, 2)
	size.value = 1
	var from := camera.unproject_position(Vector3(27, 12, 26))
	var to := camera.unproject_position(Vector3(91, 12, 26))
	var before_action := history.get_current_action()
	_move(from, from, false)
	_button(from, true)
	_check(not terrain.get_foliage_chunks().has(west), "First Delete stamp removes both active and dormant foliage records on its tile")
	_move(from, to, true)
	_check(not terrain.get_foliage_chunks().has(east), "Second Delete stamp clears that tile's foliage during the same held gesture")
	_button(to, false)
	var remaining := {neighbor: ground[neighbor], unloaded: ground[unloaded]}
	_check(history.get_current_action() == before_action + 1 and terrain.get_foliage_chunks() == remaining,
			"One Delete history entry preserves neighboring and unloaded terrain foliage")
	_check(receiver.transform == receiver_transform and terrain.get_foliage_mesh_receivers() == {receiver_path: mesh_placement},
			"Delete leaves the independent mesh and its own foliage in place")
	_check(history.undo() and terrain.has_terrain_component(Vector2i.ZERO) and terrain.has_terrain_component(Vector2i(1, 0))
			and terrain.get_foliage_chunks() == original and terrain.get_foliage_instance_count(1) == 2,
			"Undo restores both tiles and every exact terrain foliage placement")
	_check(history.redo() and not terrain.has_terrain_component(Vector2i.ZERO)
			and terrain.get_foliage_chunks() == remaining and terrain.get_foliage_instance_count(1) == 1,
			"Redo removes the same terrain-bound records again")
	_check(terrain.save_foliage() == OK, "Save the edited foliage in the temporary fixture")
	var path := terrain.storage_path.path_join("foliage.res")
	var saved := ResourceLoader.load(path, "Resource", ResourceLoader.CACHE_MODE_IGNORE)
	_check(saved != null and saved.get_meta("foliage_chunks") == remaining
			and saved.get_meta("foliage_mesh_receivers") == {receiver_path: mesh_placement},
			"Saved foliage retains surviving terrain and mesh records without serializing deleted placements")
	_choose(tool, 1)
	_drag(from, to)
	_check(terrain.has_terrain_component(Vector2i.ZERO) and terrain.has_terrain_component(Vector2i(1, 0))
			and terrain.get_foliage_chunks() == remaining,
			"Re-adding the deleted tiles leaves them clear of old foliage")

	_choose(tool, 2)
	size.value = 2
	_click(Vector3(48, 12, 48))
	_check(terrain.has_terrain_component(unloaded_cell) and terrain.get_foliage_chunks() == {unloaded: ground[unloaded]},
			"A Delete footprint covering an explicitly unloaded component preserves that component's foliage")
	_check(history.undo() and terrain.get_foliage_chunks() == remaining,
			"Wide-footprint Undo restores only the removed live foliage")
