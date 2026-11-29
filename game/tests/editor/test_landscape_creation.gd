extends SceneTree

const PROJECT_NAME := "Crimson Landscape Editor Test"

var assertions := 0
var failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(condition: bool, description: String) -> void:
	assertions += 1
	print("PASS " if condition else "FAIL ", description)
	if not condition:
		failures += 1


func _frames(count: int) -> void:
	for frame: int in count:
		await process_frame


func _run() -> void:
	if not Engine.is_editor_hint() or ProjectSettings.get_setting("application/config/name") != PROJECT_NAME:
		quit(1)
		return
	await _frames(24)
	var path := "res://new-landscape.tscn"
	var parent := Node3D.new()
	parent.name = "NewLandscapeTest"
	var empty_terrain := CrimsonTerrain.new()
	empty_terrain.name = "Terrain"
	empty_terrain.storage_path = "res://new-landscape-terrain"
	empty_terrain.position = Vector3(100, 4, 300)
	_check(empty_terrain.get_sculpt_resolution() == 128, "The legacy scripted default remains available")
	empty_terrain.sculpt_resolution = 256
	parent.add_child(empty_terrain)
	empty_terrain.owner = parent
	var packed := PackedScene.new()
	var saved := packed.pack(parent) == OK and ResourceSaver.save(packed, path) == OK
	parent.free()
	_check(saved, "Blank scene is saved independently of terrain data")
	if not saved:
		quit(1)
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(32)
	var scene := EditorInterface.get_edited_scene_root()
	var terrain := scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene != null else null
	_check(terrain != null and not terrain.has_terrain(), "The editable scene defaults to a blank landscape")
	if terrain == null:
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(24)
	_check(EditorInterface.get_inspector().get_edited_object() == terrain and not _inspector_has_sculpt_resolution(terrain),
		"A blank standalone Inspector hides the resolution that does not define the New grid")
	_check(terrain.get_sculpt_resolution() == 256, "The hidden scripted resolution survives a saved scene reopen")
	var gui := EditorInterface.get_base_control()
	var section := gui.find_child("TerrainSectionSize", true, false) as OptionButton
	var sections := gui.find_child("TerrainSectionsPerComponent", true, false) as OptionButton
	var count_x := gui.find_child("TerrainCellsX", true, false) as SpinBox
	var count_z := gui.find_child("TerrainCellsZ", true, false) as SpinBox
	var horizontal := gui.find_child("TerrainHorizontalScale", true, false) as SpinBox
	var vertical := gui.find_child("TerrainElevationScale", true, false) as SpinBox
	var create := gui.find_child("CreateTerrain", true, false) as Button
	var has_controls := section != null and sections != null and count_x != null and count_z != null and horizontal != null and vertical != null and create != null
	_check(has_controls, "The native dock exposes the creation defaults")
	if not has_controls:
		quit(1)
		return
	_check(section.get_selected_id() == 63 and sections.get_selected_id() == 1, "One 63-quad section per component")
	_check(count_x.value == 8.0 and count_z.value == 8.0, "Eight components along each horizontal axis")
	_check(horizontal.value == 100.0 and vertical.value == 100.0, "Scale is 100 in all three Unreal axes")
	_check(create.is_visible_in_tree() and not create.disabled, "A standalone landscape can be created from the native dock")
	_test_preview_handles(terrain, count_x, count_z)
	create.pressed.emit()
	await _frames(40)
	_check(terrain.get_cell_count() == Vector2i(8, 8) and terrain.get_cell_size() == 63, "Created component count and physical extent match")
	_check(terrain.get_height_segments_per_cell() == 63 and terrain.get_heights().size() == 505 * 505, "Heightfield has 505 by 505 shared vertices")
	_check(terrain.get_sculpt_resolution() == 63, "A first stroke will use the created grid")
	_check(_inspector_has_sculpt_resolution(terrain), "The sculpt resolution appears once a landscape has an authored grid")
	_check(terrain.position == Vector3(-152, 4, 48), "Creation preserves an authored center with a 252-metre offset")
	_check(terrain.get_meta(&"landscape_quads_per_section") == 63 and terrain.get_meta(&"landscape_sections_per_component_axis") == 1, "Section topology is authored in the scene")
	_check(terrain.auto_terrain_material == null and not terrain.water_enabled, "The new landscape starts with an empty material slot")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	var edit := gui.find_child("EditTerrain", true, false) as Button
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	var layers := terrain.get_height_edit_layers()
	var selected_layer := terrain.get_active_height_edit_layer()
	_check(layers.size() == 1 and layers[0].name == "Layer" and layers[0].id == selected_layer and not layers[0].locked,
		"New Landscape creates and selects one editable Layer")
	_check(edit != null and edit.button_pressed and tabs != null and tabs.current_tab == 0,
		"Create activates Sculpt in the native viewport")
	if edit != null and edit.button_pressed:
		var view := EditorInterface.get_editor_viewport_3d(0)
		var camera := view.get_camera_3d()
		var at := terrain.to_global(Vector3(252, 0, 252))
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = 120.0
		camera.global_position = at + Vector3.UP * 500.0
		camera.look_at(at, Vector3.FORWARD)
		var before := terrain.get_heights()
		var pixel := camera.unproject_position(at)
		var surface := _editor_surface(view)
		_mouse_button(surface, pixel, true)
		_mouse_button(surface, pixel, false)
		_check(terrain.get_heights()[252 * 505 + 252] == 0.3046875 and terrain.get_active_height_edit_layer() == selected_layer,
			"The first viewport click sculpts the default dab on the selected layer")
		_check(history.undo() and terrain.get_heights() == before,
			"Undo restores the first sculpt stroke independently of creation")
	_check(history.has_undo() and history.undo(), "Create Landscape adds an undo action")
	_check(not terrain.has_terrain() and terrain.position == Vector3(100, 4, 300) and terrain.get_height_edit_layers().is_empty(),
		"Undo restores the original blank terrain and removes the created layer")
	await _frames(3)
	_check(not _inspector_has_sculpt_resolution(terrain) and terrain.get_sculpt_resolution() == 256,
		"Undo dynamically hides the blank standalone Inspector row while retaining its scripted value")
	_check(history.has_redo() and history.redo(), "Redo replays creation")
	_check(terrain.get_heights().size() == 505 * 505 and terrain.position == Vector3(-152, 4, 48), "Redo reconstructs the same samples and transform")
	_check(terrain.get_height_edit_layers() == layers and terrain.get_active_height_edit_layer() == selected_layer and edit.button_pressed,
		"Redo restores the same editable layer and activates Sculpt")
	await _test_independent_horizontal_scale(terrain, count_x, count_z, horizontal, create, history)
	await _test_fractional_retile()
	await _test_streaming_elevation()
	print("LANDSCAPE_CREATE assertions=%d failures=%d" % [assertions, failures])
	quit(1 if failures else 0)


func _inspector_has_sculpt_resolution(terrain: CrimsonTerrain) -> bool:
	for control in EditorInterface.get_inspector().find_children("*", "EditorProperty", true, false):
		var property := control as EditorProperty
		if property.get_edited_object() == terrain and property.get_edited_property() == &"sculpt_resolution":
			return true
	return false


func _mouse_button(surface: Control, pixel: Vector2, down: bool) -> void:
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.position = pixel
	event.pressed = down
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
	surface.gui_input.emit(event)


func _mouse_drag(surface: Control, pixel: Vector2, last: Vector2) -> void:
	var event := InputEventMouseMotion.new()
	event.position = pixel
	event.relative = pixel - last
	event.button_mask = MOUSE_BUTTON_MASK_LEFT
	surface.gui_input.emit(event)


func _editor_surface(viewport: SubViewport) -> Control:
	var parent := viewport.get_parent()
	return parent.get_parent().get_child(parent.get_index() + 1) as Control


func _test_preview_handles(terrain: CrimsonTerrain, count_x: SpinBox, count_z: SpinBox) -> void:
	var viewport := EditorInterface.get_editor_viewport_3d(0)
	var camera := viewport.get_camera_3d()
	var surface := _editor_surface(viewport)
	if camera == null or surface == null:
		_check(false, "Find the native editor viewport surface for New Landscape")
		return
	var initial := terrain.position
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 700.0
	camera.global_position = terrain.global_position + Vector3.UP * 1000.0
	camera.look_at(terrain.global_position, Vector3.FORWARD)
	var start := camera.unproject_position(terrain.to_global(Vector3(252, 0, 0)))
	var end := camera.unproject_position(terrain.to_global(Vector3(322, 0, 0)))
	_mouse_button(surface, start, true)
	_mouse_drag(surface, end, start)
	_mouse_button(surface, end, false)
	_check(count_x.value == 9 and count_z.value == 8 and terrain.position.is_equal_approx(initial + Vector3(31.5, 0, 0)),
		"Viewport edge drag snaps one whole component and preserves the opposite edge")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	var undone := history != null and history.has_undo() and history.undo()
	_check(undone and count_x.value == 8 and terrain.position.is_equal_approx(initial),
		"Undo restores both the component count and the authored center after a viewport drag")
	if not undone:
		terrain.position = initial
		count_x.value = 8
		count_z.value = 8
		return
	var corner := camera.unproject_position(terrain.to_global(Vector3(252, 0, 252)))
	var target := camera.unproject_position(terrain.to_global(Vector3(320, 0, 375)))
	_mouse_button(surface, corner, true)
	_mouse_drag(surface, target, corner)
	_check(count_x.value == 9 and count_z.value == 10 and terrain.position.is_equal_approx(initial + Vector3(31.5, 0, 63)),
		"Viewport corner drag adjusts both component axes and moves the authored center")
	var escape := InputEventKey.new()
	escape.keycode = KEY_ESCAPE
	escape.pressed = true
	surface.gui_input.emit(escape)
	_mouse_button(surface, target, false)
	_check(count_x.value == 8 and count_z.value == 8 and terrain.position.is_equal_approx(initial),
		"Escape cancels the corner drag and restores the placement before creation")
	var original_rotation := terrain.rotation
	terrain.rotation.y = PI / 2.0
	start = camera.unproject_position(terrain.to_global(Vector3(252, 0, 0)))
	end = camera.unproject_position(terrain.to_global(Vector3(320, 0, 0)))
	_mouse_button(surface, start, true)
	_mouse_drag(surface, end, start)
	_mouse_button(surface, end, false)
	_check(count_x.value == 9 and count_z.value == 8 and terrain.position.is_equal_approx(initial + Vector3(0, 0, -31.5)),
		"Resize stays in the authored transform when the placement is rotated")
	history.undo()
	terrain.rotation = original_rotation
	count_x.value = 8
	count_z.value = 8
	terrain.position = initial


func _test_independent_horizontal_scale(terrain: CrimsonTerrain, count_x: SpinBox, count_z: SpinBox,
	horizontal: SpinBox, create: Button, history: UndoRedo) -> void:
	if not history.undo() or terrain.has_terrain():
		_check(false, "Return to the blank standalone scene for independent X and Z scale")
		return
	await _frames(8)
	var gui := EditorInterface.get_base_control()
	var z_scale := gui.find_child("TerrainHorizontalScaleZ", true, false) as SpinBox
	var linked := gui.find_child("TerrainLinkHorizontalScale", true, false) as CheckBox
	var linked_default := linked != null and z_scale != null and linked.button_pressed and not z_scale.editable
	_check(linked_default, "New Landscape links horizontal scales by default")
	if not linked_default:
		return
	horizontal.value = 150
	_check(z_scale.value == 150, "Changing the linked X field also changes displayed Z spacing")
	linked.button_pressed = false
	z_scale.value = 75
	count_x.value = 2
	count_z.value = 1
	var viewport := EditorInterface.get_editor_viewport_3d(0)
	var camera := viewport.get_camera_3d()
	var surface := _editor_surface(viewport)
	var center := terrain.position
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 560
	camera.global_position = terrain.global_position + Vector3.UP * 1000
	camera.look_at(terrain.global_position, Vector3.FORWARD)
	var south := camera.unproject_position(terrain.to_global(Vector3(0, 0, 23.625)))
	var drag := camera.unproject_position(terrain.to_global(Vector3(0, 0, 72.0)))
	_mouse_button(surface, south, true)
	_mouse_drag(surface, drag, south)
	_mouse_button(surface, drag, false)
	_check(count_z.value == 2 and count_x.value == 2 and terrain.position.is_equal_approx(center + Vector3(0, 0, 23.625)),
		"The viewport edge follows separate Z component width when scales are unlinked")
	create.pressed.emit()
	await _frames(12)
	var expected_origin := center + Vector3(-94.5, 0, -23.625)
	_check(terrain.has_terrain() and terrain.scale.is_equal_approx(Vector3(1.5, 1.0, 0.75)) and
		terrain.position.is_equal_approx(expected_origin) and terrain.get_heights().size() == 127 * 127,
		"Create uses the independently scaled preview footprint with the same authored grid")
	var layer_state := terrain.get_height_edit_layer_state()
	var scene_path := terrain.get_parent().scene_file_path
	var saved_ok := terrain.save_terrain() == OK and EditorInterface.save_scene() == OK
	_check(saved_ok, "Save the new scaled landscape with its editable layer")
	if saved_ok:
		var packed := ResourceLoader.load(scene_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE_DEEP) as PackedScene
		_check(packed != null, "Read the saved scene from disk")
		if packed != null:
			var reopened := packed.instantiate()
			root.add_child(reopened)
			await _frames(3)
			var saved_terrain := reopened.get_node(^"Terrain") as CrimsonTerrain
			_check(saved_terrain.get_height_edit_layer_state() == layer_state and saved_terrain.get_active_height_edit_layer() > 0,
				"Reopening restores the default layer and selected identity")
			reopened.free()


func _test_fractional_retile() -> void:
	var path := "res://fractional-landscape-retile.tscn"
	var authoring_root := Node3D.new()
	authoring_root.name = "FractionalRetile"
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.storage_path = "res://fractional-landscape-grid"
	terrain.position = Vector3(24, -6, 10)
	terrain.rotation.y = 0.4
	terrain.scale = Vector3(1.25, 2.0, 0.75)
	authoring_root.add_child(terrain)
	terrain.owner = authoring_root
	var marker := Node3D.new()
	marker.name = "Marker"
	marker.position = Vector3(40, 3, 40)
	terrain.add_child(marker)
	marker.owner = authoring_root
	var source := PackedFloat32Array()
	source.resize(127 * 127)
	for z in 127:
		for x in 127:
			source[z * 127 + x] = float(x + 2 * z) / 128.0
	var created := terrain._create_landscape_from_data(Vector2i(2, 2), 40, 63, source, {}, true)
	var packed := PackedScene.new()
	var saved := created and terrain.save_terrain() == OK and packed.pack(authoring_root) == OK and ResourceSaver.save(packed, path) == OK
	authoring_root.free()
	_check(saved, "Save a fractional-width retile fixture with an independent edit layer")
	if not saved:
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(20)
	terrain = EditorInterface.get_edited_scene_root().get_node(^"Terrain") as CrimsonTerrain
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	await _frames(15)
	var gui := EditorInterface.get_base_control()
	var mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	var quads := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var controls_ready := mode != null and quads != null and apply != null
	_check(controls_ready, "Resize controls are available for the saved landscape")
	if not controls_ready:
		return
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	marker = terrain.get_node(^"Marker") as Node3D
	var marker_pose := marker.global_transform
	var original_transform := terrain.transform
	var selected_layer := terrain.get_active_height_edit_layer()
	var reference_height := source[63 * 127 + 63]
	var at := terrain.to_global(Vector3(40.0, reference_height, 40.0))
	var selection := quads.get_item_index(31)
	_check(selection >= 0, "Resize offers a 31-quad section")
	if selection < 0:
		return
	quads.select(selection)
	quads.item_selected.emit(selection)
	for resize_mode in [0, 1]:
		mode.select(mode.get_item_index(resize_mode))
		mode.item_selected.emit(mode.selected)
		_check(not apply.disabled, "A non-integer component width is valid in resize mode %d" % resize_mode)
		apply.pressed.emit()
		await _frames(6)
		var count := 5 if resize_mode == 0 else 4
		var index := 77 if resize_mode == 0 else 62
		var side := count * 31 + 1
		var correct_grid := terrain.get_cell_count() == Vector2i(count, count) and terrain.get_height_segments_per_cell() == 31
		_check(correct_grid, "Mode %d yields the expected 31-quad grid" % resize_mode)
		if not correct_grid:
			return
		var height := terrain.get_heights()[index * side + index]
		var step := float(terrain.get_cell_size()) / 31.0
		_check(height == reference_height and terrain.to_global(Vector3(index * step, height, index * step)).is_equal_approx(at),
			"Mode %d preserves source sample coordinates and packed height" % resize_mode)
		_check(marker.global_transform.is_equal_approx(marker_pose) and terrain.get_active_height_edit_layer() == selected_layer,
			"Mode %d keeps authored child placement and layer identity" % resize_mode)
		var resized := terrain.transform
		_check(history.undo() and terrain.transform == original_transform and terrain.get_heights() == source,
			"Mode %d Undo restores the exact original grid" % resize_mode)
		_check(history.redo() and terrain.transform.is_equal_approx(resized) and terrain.get_height_segments_per_cell() == 31,
			"Mode %d Redo restores the same fractional footprint" % resize_mode)
		if resize_mode == 0:
			_check(history.undo(), "Restore the source grid before Clip")
	if terrain.get_height_segments_per_cell() == 31:
		var resized := terrain.transform
		var persisted := terrain.save_terrain() == OK and EditorInterface.save_scene() == OK
		var reopened := ResourceLoader.load(path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE_DEEP) as PackedScene if persisted else null
		_check(reopened != null, "Save and read the resized landscape")
		if reopened != null:
			var scene := reopened.instantiate()
			root.add_child(scene)
			var restored := scene.get_node(^"Terrain") as CrimsonTerrain
			_check(restored.get_cell_count() == Vector2i(4, 4) and restored.transform.is_equal_approx(resized)
					and restored.get_height_segments_per_cell() == 31 and restored.get_active_height_edit_layer() == selected_layer,
				"Reopen preserves the exact fractional Clip grid and selected layer")
			scene.free()


func _test_streaming_elevation() -> void:
	var path := "res://new-streamed-landscape.tscn"
	var world := StreamingWorld.new()
	world.name = "StreamingWorldFixture"
	world.cell_size = 63
	world.world_size = Vector2i(126, 126)
	var blank := CrimsonTerrain.new()
	blank.name = "Terrain"
	blank.sculpt_resolution = 63
	blank.storage_path = "res://new-streamed-terrain"
	world.add_child(blank)
	blank.owner = world
	var packed := PackedScene.new()
	var saved := packed.pack(world) == OK and ResourceSaver.save(packed, path) == OK
	world.free()
	_check(saved, "Save an independent blank StreamingWorld scene")
	if not saved:
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(30)
	var scene := EditorInterface.get_edited_scene_root()
	var terrain := scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene else null
	if not terrain:
		_check(false, "Open the StreamingWorld and select its blank terrain")
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(20)
	_check(_inspector_has_sculpt_resolution(terrain) and terrain.get_sculpt_resolution() == 63,
		"The blank StreamingWorld Inspector retains the resolution that Match Streaming Grid uses")
	var gui := EditorInterface.get_base_control()
	var dock := gui.find_child("TerrainAuthoringDock", true, false) as Control
	var dock_tabs := dock.get_parent() as TabContainer if dock else null
	if dock_tabs:
		dock_tabs.current_tab = dock_tabs.get_tab_idx_from_control(dock)
	var match_grid := gui.find_child("TerrainMatchStreamingGrid", true, false) as CheckBox
	var vertical := gui.find_child("TerrainElevationScale", true, false) as SpinBox
	var water := gui.find_child("TerrainWaterLevel", true, false) as SpinBox
	var count_x := gui.find_child("TerrainCellsX", true, false) as SpinBox
	var count_z := gui.find_child("TerrainCellsZ", true, false) as SpinBox
	var source := gui.find_child("TerrainCreationSource", true, false) as OptionButton
	var browse := gui.find_child("TerrainNewChooseHeightmap", true, false) as Button
	var dialog := gui.find_child("TerrainNewHeightmapDialog", true, false) as Window
	var create := gui.find_child("CreateTerrain", true, false) as Button
	var controls := match_grid and vertical and water and count_x and count_z and source and browse and dialog and create
	_check(controls and vertical.is_visible_in_tree(), "Elevation Scale is visible for StreamingWorld creation")
	if not controls:
		return
	match_grid.button_pressed = true
	count_x.value = 1
	count_z.value = 1
	var view := EditorInterface.get_editor_viewport_3d(0)
	var stream_camera := view.get_camera_3d()
	var stream_surface := _editor_surface(view)
	stream_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	stream_camera.size = 180
	stream_camera.global_position = Vector3(63, 1000, 63)
	stream_camera.look_at(Vector3(63, 0, 63), Vector3.FORWARD)
	var old_edge := stream_camera.unproject_position(Vector3(63, 0, 31.5))
	var new_edge := stream_camera.unproject_position(Vector3(133, 0, 31.5))
	_mouse_button(stream_surface, old_edge, true)
	_mouse_drag(stream_surface, new_edge, old_edge)
	_mouse_button(stream_surface, new_edge, false)
	_check(count_x.value == 2 and count_z.value == 1 and terrain.position == Vector3.ZERO,
		"StreamingWorld resize grows from its fixed corner while accepting a square component")
	count_x.value = 1
	vertical.value = 200
	water.value = -6
	create.pressed.emit()
	await _frames(12)
	_check(terrain.scale == Vector3(1, 2, 1) and terrain.get_cell_size() == 63,
		"Create scales elevation while preserving the existing horizontal streaming grid")
	_check(terrain.water_enabled and is_equal_approx(terrain.to_global(Vector3(0, terrain.water_level, 0)).y, -6.0),
		"The matched streaming sea remains at the requested height")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	_check(history.undo() and not terrain.has_terrain() and terrain.scale == Vector3.ONE, "Undo restores the original elevation transform")
	if terrain.has_terrain():
		return
	await _frames(12)
	var raw := "res://elevation-import.r16"
	var file := FileAccess.open(raw, FileAccess.WRITE)
	if not file:
		_check(false, "Write the independent 16-bit import fixture")
		return
	for sample in 64 * 64:
		file.store_16(32896)
	file.close()
	source.select(1)
	source.item_selected.emit(1)
	browse.pressed.emit()
	dialog.emit_signal("file_selected", ProjectSettings.globalize_path(raw))
	dialog.hide()
	await _frames(8)
	var weight_raw := "res://elevation-import-shore.r8"
	var weight_file := FileAccess.open(weight_raw, FileAccess.WRITE)
	if weight_file == null:
		_check(false, "Write the aligned StreamingWorld weight fixture")
		return
	for sample in 64 * 64:
		weight_file.store_8(137)
	weight_file.close()
	var add_weight := gui.find_child("TerrainNewAddWeightMap", true, false) as Button
	if add_weight == null:
		_check(false, "Find weight import controls on the matched StreamingWorld")
		return
	add_weight.pressed.emit()
	var choose_weight := gui.find_child("TerrainNewChooseWeight1", true, false) as Button
	var weight_dialog := gui.find_child("TerrainNewWeightmapDialog", true, false) as Window
	if choose_weight == null or weight_dialog == null:
		_check(false, "Find the streamed weight map file picker")
		return
	choose_weight.pressed.emit()
	weight_dialog.emit_signal("file_selected", ProjectSettings.globalize_path(weight_raw))
	weight_dialog.hide()
	vertical.value = 50
	water.value = -6
	_check(not create.disabled and vertical.is_visible_in_tree(), "Heightmap import uses the same visible elevation control")
	create.pressed.emit()
	await _frames(12)
	var imported := terrain.get_heights()
	_check(imported.size() == 64 * 64 and imported[0] == 1.0 and imported[-1] == 1.0,
		"Imported packed sample 32896 stays at local height 1.0 across the heightfield")
	_check(terrain.scale == Vector3(1, 0.5, 1) and is_equal_approx(terrain.to_global(Vector3.UP).y, 0.5),
		"Elevation Scale 50 puts the imported sample at physical height 0.5 m")
	var imported_weight := terrain.get_paint_target_image(&"elevation_import_shore")
	_check(imported_weight != null and imported_weight.get_size() == Vector2i(64, 64) and imported_weight.get_data().count(137) == 64 * 64,
		"Matched StreamingWorld creation imports the weight map with the height source in one operation")
	_check(is_equal_approx(terrain.to_global(Vector3(0, terrain.water_level, 0)).y, -6.0), "Import preserves the requested sea height")
	_check(history.undo() and history.redo() and terrain.get_heights() == imported and terrain.scale == Vector3(1, 0.5, 1)
			and terrain.get_paint_target_image(&"elevation_import_shore").get_data() == imported_weight.get_data(),
		"Undo and redo restore both imported grids and their separate elevation scale")
