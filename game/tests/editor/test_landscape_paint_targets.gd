extends SceneTree

var failures := 0
var checks := 0
var editor_ui: Control
var terrain: CrimsonTerrain
var palette: ItemList


func _initialize() -> void:
	run.call_deferred()


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func expect(value: bool, message: String) -> bool:
	checks += 1
	print("PASS " if value else "FAIL ", message)
	if not value:
		failures += 1
	return value


func find(control_name: String) -> Node:
	return editor_ui.find_child(control_name, true, false)


func shown_targets() -> PackedStringArray:
	var keys := PackedStringArray()
	for row in palette.item_count:
		keys.append(String(palette.get_item_metadata(row)))
	return keys


func choose_target(key: StringName) -> bool:
	var row := shown_targets().find(String(key))
	if row < 0:
		return false
	palette.select(row)
	palette.item_selected.emit(row)
	return true


func select_id(box: OptionButton, id: int) -> void:
	var row := box.get_item_index(id)
	box.select(row)
	box.item_selected.emit(row)


func send_mouse_move(viewport: Viewport, at: Vector2, relative: Vector2, held: bool) -> void:
	var event := InputEventMouseMotion.new()
	event.position = at
	event.global_position = viewport.get_screen_transform() * at
	event.relative = relative
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if held else 0
	Input.parse_input_event(event)
	Input.flush_buffered_events()


func send_mouse_button(viewport: Viewport, at: Vector2, held: bool) -> void:
	var event := InputEventMouseButton.new()
	event.position = at
	event.global_position = viewport.get_screen_transform() * at
	event.button_index = MOUSE_BUTTON_LEFT
	event.pressed = held
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if held else 0
	Input.parse_input_event(event)
	Input.flush_buffered_events()


func drag_target_rows(source: int, destination: int) -> void:
	var scroll := Vector2(0, palette.get_v_scroll_bar().value)
	var transform := palette.get_global_transform_with_canvas()
	var from := transform * (palette.get_item_rect(source).get_center() - scroll)
	var to := transform * (palette.get_item_rect(destination).get_center() - scroll)
	var host := palette.get_viewport()
	send_mouse_move(host, from, Vector2.ZERO, false)
	send_mouse_button(host, from, true)
	send_mouse_move(host, to, to - from, true)
	send_mouse_move(host, to, Vector2.ZERO, true)
	send_mouse_button(host, to, false)


func material(named: String) -> LegacySpecularMaterial3D:
	var surface := LegacySpecularMaterial3D.new()
	surface.resource_name = named
	return surface


func weightmap(weight: int) -> Image:
	var data := PackedByteArray()
	data.resize(127 * 64)
	data.fill(weight)
	return Image.create_from_data(127, 64, false, Image.FORMAT_L8, data)


func check_legacy_target_usage() -> void:
	var legacy := CrimsonTerrain.new()
	root.add_child(legacy)
	if expect(legacy.create_flat(Vector2i.ONE, 64, 64), "Create terrain using the older fine paint grid"):
		legacy.set_paint_layer_material(1, material("Legacy Layer"))
		expect(not legacy.is_paint_target_used(&"layer_1"), "An unpainted legacy target is unused")
		legacy.apply_paint_brush(Vector3(8.375, 0.0, 8.375), 0.03, 1.0, 0.0, 1.0, 1)
		expect(not legacy.get_paint_weights().get("fine", {}).is_empty() and legacy.is_paint_target_used(&"layer_1"),
				"An older fine-grid sample between coarse vertices keeps its target visible")
		legacy.set_cell_preview_visible(Vector2i.ZERO, false)
		expect(not legacy.is_paint_target_used(&"layer_1"), "An unloaded older fine-grid sample does not count")
		legacy.set_cell_preview_visible(Vector2i.ZERO, true)
		expect(legacy.is_paint_target_used(&"layer_1"), "Loading older fine-grid paint restores its usage")
	legacy.free()


func fixture() -> String:
	var folder := "res://.godot/test-fixtures/target-layers-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := Node3D.new()
	scene.name = "PaintTargetFixture"
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = folder.path_join("terrain")
	scene.add_child(ground)
	ground.owner = scene
	if not ground.create_flat(Vector2i(2, 1), 63, 63):
		scene.free()
		return ""
	ground.set_paint_target_material(&"zebra", material("Zebra Rock"))
	ground.set_paint_target_material(&"stone_valley", material("Stone Valley"))
	ground.set_paint_target_material(&"ground_grass", material("Ground Grass"))
	ground.set_paint_target_material(&"creek_bank", material("Creek Bank"))
	ground.set_paint_target_blend_mode(&"zebra", 1)
	ground.set_paint_target_blend_mode(&"stone_valley", 2)
	ground.set_paint_target_blend_group(&"stone_valley", &"rock")
	ground.set_paint_target_blend_mode(&"ground_grass", 2)
	ground.set_paint_target_image(&"stone_valley", weightmap(90))
	ground.set_paint_target_image(&"ground_grass", weightmap(32))
	if ground.save_terrain() != OK:
		scene.free()
		return ""
	var packed := PackedScene.new()
	var path := folder.path_join("scene.tscn")
	var saved := packed.pack(scene) == OK and ResourceSaver.save(packed, path) == OK
	scene.free()
	return path if saved else ""


func run() -> void:
	if not Engine.is_editor_hint() or ProjectSettings.get_setting("application/config/name") != "Crimson Landscape Editor Test":
		quit(1)
		return
	var headless := DisplayServer.get_name() == "headless"
	if headless:
		root.size = Vector2i(1500, 1000)
	await frames(24)
	check_legacy_target_usage()
	var setup := fixture()
	if not expect(not setup.is_empty(), "Save an isolated terrain with raw weight targets"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(setup)
	await frames(30)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene else null
	if not expect(terrain != null and terrain.has_terrain(), "Open and load the independent paint target fixture"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(20)
	editor_ui = EditorInterface.get_base_control()
	var tabs := find("TerrainAuthoringTabs") as TabContainer
	palette = find("TerrainPaintPalette") as ItemList
	var sort := find("TerrainPaintTargetOrder") as OptionButton
	var descending := find("TerrainPaintTargetDescending") as CheckBox
	var show_unused := find("TerrainPaintShowUnusedTargets") as CheckBox
	var filter := find("TerrainPaintTargetFilter") as LineEdit
	var status := find("TerrainPaintTargetFilterStatus") as Label
	var actions := find("TerrainPaintTargetActions") as MenuButton
	if not expect(tabs != null and palette != null and sort != null and descending != null and show_unused != null and filter != null and status != null and actions != null,
			"Find the native target list and its controls"):
		quit(1)
		return
	tabs.current_tab = tabs.get_tab_idx_from_control(tabs.get_node("Surface"))
	await frames(4)
	var remove := find("RemoveTerrainMaterial") as Button
	expect(remove != null and remove.is_visible_in_tree(), "Remove Layer is visible in Paint without opening a menu")
	expect(sort.get_selected_id() == 0 and show_unused.button_pressed and not descending.button_pressed, "Material order, ascending and Show Unused are the initial settings")
	expect(shown_targets() == PackedStringArray(["base", "zebra", "stone_valley", "ground_grass", "creek_bank"]),
			"Fixed and named targets share one list in authoring order")
	select_id(sort, 1)
	expect(shown_targets() == PackedStringArray(["base", "creek_bank", "ground_grass", "stone_valley", "zebra"]), "Alphabetical order uses target keys")
	select_id(sort, 2)
	expect(shown_targets() == PackedStringArray(["ground_grass", "stone_valley", "zebra", "creek_bank", "base"]),
			"Blend sorting orders advanced groups, legacy, independent and incomplete targets")
	descending.button_pressed = true
	expect(shown_targets() == PackedStringArray(["base", "creek_bank", "zebra", "stone_valley", "ground_grass"]), "Descending reverses the unified display order")
	descending.button_pressed = false
	if headless:
		var scroll := palette.get_parent()
		while scroll and not scroll is ScrollContainer:
			scroll = scroll.get_parent()
		if scroll:
			(scroll as ScrollContainer).ensure_control_visible(palette)
		await frames(5)
		drag_target_rows(1, 3)
		expect(sort.get_selected_id() == 3 and shown_targets() == PackedStringArray(["ground_grass", "zebra", "creek_bank", "stone_valley", "base"]),
				"Dragging a row switches to custom ordering and moves the stable layer key")
	terrain.set_paint_target_display({"order": 3, "custom": PackedStringArray(["creek_bank", "base", "stone_valley"])})
	expect(shown_targets() == PackedStringArray(["creek_bank", "base", "stone_valley", "zebra", "ground_grass"]),
			"A custom order retains named positions and appends newly available targets")
	terrain.set_paint_target_material(&"silt", material("Silt"))
	expect(shown_targets() == PackedStringArray(["creek_bank", "base", "stone_valley", "zebra", "ground_grass", "silt"]),
			"Adding a target appends it after the stored custom rows")
	var packed := PackedScene.new()
	var order_path := setup.get_base_dir().path_join("custom_order.tscn")
	if expect(packed.pack(terrain) == OK and ResourceSaver.save(packed, order_path) == OK, "Save native target presentation preferences in the text scene"):
		var cold := ResourceLoader.load(order_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
		var restored := cold.instantiate() as CrimsonTerrain if cold else null
		expect(restored != null and restored.get_paint_target_display() == terrain.get_paint_target_display(), "Custom order survives an uncached text scene reload")
		if restored:
			restored.free()
	show_unused.button_pressed = false
	expect(shown_targets() == PackedStringArray(["stone_valley", "ground_grass"]), "Hide Unused retains only targets with active component weights")
	await check_usage_residency(scene)
	expect(choose_target(&"stone_valley"), "Choose an existing target before filtering it out")
	filter.text = "GRASS ground"
	filter.text_changed.emit(filter.text)
	expect(shown_targets() == PackedStringArray(["ground_grass"]) and palette.get_selected_items().is_empty() and status.is_visible_in_tree(),
			"All filter terms must match and the selected brush target remains identified when hidden")
	var base := terrain.get_active_height_edit_layer()
	if base == 0:
		expect(terrain.enable_height_edit_layers(), "Initialize ordered edit layers")
	var top := terrain.add_height_edit_layer("Surface Detail")
	var gaps: Array[Vector2i] = [Vector2i(1, 0)]
	terrain.set_inactive_terrain_components(gaps)
	terrain.set_paint_target_image(&"zebra", weightmap(51))
	await frames(3)
	var restrictions := find("TerrainPaintRestriction") as OptionButton
	if restrictions:
		select_id(restrictions, 2)
	terrain.set_height_region_mask(Rect2(2, 2, 3, 3))
	terrain.set_height_region_mask_enabled(true)
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	await check_map_transfer_shortcut(tabs, actions, history, false)
	var below := terrain.get_paint_edit_layer_input(top, &"stone_valley").get_data()
	var prior := terrain.get_paint_weights()
	actions.get_popup().id_pressed.emit(0)
	var filled := terrain.get_active_paint_target_image(&"stone_valley").get_data()
	var live := 20 * 127 + 16
	var edge := 20 * 127 + 63
	var inactive := 20 * 127 + 80
	expect(filled[live] == 255 and filled[edge] == 255 and filled[inactive] == 0,
			"Fill respects active components and shared borders independently of brush restrictions and Region Mask")
	expect(terrain.get_active_paint_target_image(&"zebra").get_data()[live] == 51 and terrain.get_paint_edit_layer_input(top, &"stone_valley").get_data() == below,
			"Filling the filtered-but-active target preserves peer raw bytes and lower edit layers")
	expect(history.undo() and terrain.get_paint_weights() == prior, "One Undo restores the full raw weight state")
	expect(history.redo() and terrain.get_active_paint_target_image(&"stone_valley").get_data() == filled, "Redo restores the exact filled coverage")
	actions.get_popup().id_pressed.emit(1)
	expect(terrain.get_active_paint_target_image(&"stone_valley").get_data()[live] == 0
			and terrain.get_paint_target_image(&"stone_valley").get_data()[live] == 90,
			"Clear removes only the active edit layer's target weight and applies outside the brush mask")
	expect(history.undo() and terrain.get_active_paint_target_image(&"stone_valley").get_data() == filled, "Undo restores the cleared target without altering other maps")
	terrain.set_height_edit_layer_locked(top, true)
	await frames(3)
	await check_map_transfer_shortcut(tabs, actions, history, true)
	actions.get_popup().id_pressed.emit(1)
	expect(terrain.get_active_paint_target_image(&"stone_valley").get_data() == filled, "Standalone input cannot clear the locked layer")
	terrain.set_height_edit_layer_locked(top, false)
	var present: Array[Vector2i] = []
	terrain.set_inactive_terrain_components(present)
	terrain.set_paint_target_image(&"stone_valley", weightmap(13))
	await check_standalone_action_residency(scene, actions, history, live, edge, inactive)
	var world := StreamingWorld.new()
	world.name = "StreamingWorld"
	world.cell_size = terrain.cell_size
	scene.add_child(world)
	terrain.reparent(world)
	EditorInterface.get_selection().clear()
	await frames(2)
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	await frames(3)
	terrain.set_cell_preview_visible(Vector2i(1, 0), false)
	terrain.set_cell_preview_visible(Vector2i(0, 0), true)
	filter.text = ""
	filter.text_changed.emit(filter.text)
	if expect(choose_target(&"stone_valley"), "Select the target on a streamed terrain with one preview loaded"):
		actions.get_popup().id_pressed.emit(0)
		var streamed := terrain.get_active_paint_target_image(&"stone_valley").get_data()
		expect(streamed[live] == 255 and streamed[edge] == 255 and streamed[inactive] == 13,
				"Streamed Fill preserves existing raw weight inside the unloaded component")
		actions.get_popup().id_pressed.emit(1)
		streamed = terrain.get_active_paint_target_image(&"stone_valley").get_data()
		expect(streamed[live] == 0 and streamed[edge] == 0 and streamed[inactive] == 13,
				"Streamed Clear changes only the loaded component and its shared edge")
	show_unused.button_pressed = true
	await check_delete_target(actions, history, top, setup.get_base_dir())
	print("LANDSCAPE_TARGETS checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func check_map_transfer_shortcut(tabs: TabContainer, actions: MenuButton, history: UndoRedo, locked: bool) -> void:
	var popup := actions.get_popup()
	var open_index := -1
	for row in popup.item_count:
		var label := popup.get_item_text(row)
		if "Import" in label and "Export" in label:
			open_index = row
			break
	if not expect(open_index >= 0 and not actions.disabled and not popup.is_item_disabled(open_index),
			"Paint Layer Actions offers Map Transfer on the %s layer" % ("locked" if locked else "editable")):
		return
	for action in [0, 1, 2]:
		expect(popup.is_item_disabled(popup.get_item_index(action)) == locked, "Mutating action %d follows the edit layer lock" % action)
	var map_target := find("TerrainMapTarget") as OptionButton
	var files := find("TerrainMapFiles") as OptionButton
	var manage_index := tabs.get_tab_idx_from_control(tabs.get_node("Settings"))
	var paint_index := tabs.current_tab
	if not expect(map_target != null and files != null and paint_index != manage_index and not map_target.is_visible_in_tree(),
			"Start in Paint with a separate native Manage transfer panel"):
		return
	var previous_map := map_target.selected
	var previous_files := files.get_selected_id()
	for row in map_target.item_count:
		if str(map_target.get_item_metadata(row)) == "ground_grass":
			map_target.select(row)
			map_target.item_selected.emit(row)
			break
	select_id(files, 1)
	var before := terrain.get_paint_weights()
	var prior_action := history.get_current_action()
	popup.id_pressed.emit(popup.get_item_id(open_index))
	await frames(4)
	expect(tabs.current_tab == manage_index and map_target.is_visible_in_tree(), "Layer Actions opens the existing Manage Map Transfer panel")
	expect(map_target.get_selected_metadata() == &"ground_grass" and files.get_selected_id() == 1,
			"Map navigation preserves the transfer's current target and file mode")
	expect(history.get_current_action() == prior_action and terrain.get_paint_weights() == before,
			"Map navigation leaves authored weights and Undo history unchanged")
	map_target.select(previous_map)
	map_target.item_selected.emit(previous_map)
	select_id(files, previous_files)
	tabs.current_tab = paint_index
	await frames(4)


func check_usage_residency(scene: Node) -> void:
	var east := Vector2i(1, 0)
	var key := &"creek_bank"
	var weight := weightmap(0)
	weight.set_pixel(80, 20, Color.WHITE)
	var snapshot := terrain.get_paint_weights()
	expect(terrain.set_paint_target_image(key, weight), "Author weights inside only the east component")
	await frames(4)
	expect(terrain.is_paint_target_used(key) and shown_targets().has(key), "The loaded component makes its target visible in the filtered list")
	terrain.set_cell_preview_visible(east, false)
	await frames(4)
	expect(not terrain.is_paint_target_used(key) and not shown_targets().has(key), "Unloading the component immediately hides its unused target")
	terrain.set_cell_preview_visible(east, true)
	await frames(4)
	expect(terrain.is_paint_target_used(key) and shown_targets().has(key), "Reloading the component restores its target without refreshing the filter")

	var owner := Node3D.new()
	owner.name = "PaintUsageLevel"
	scene.add_child(owner)
	terrain.set_landscape_component_levels({east: terrain.get_path_to(owner)})
	await frames(4)
	owner.hide()
	await frames(4)
	expect(not terrain.is_paint_target_used(key) and not shown_targets().has(key), "Hiding an already-assigned owner level removes its unused target")
	owner.show()
	await frames(4)
	expect(terrain.is_paint_target_used(key) and shown_targets().has(key), "Showing the owner level restores the target without refreshing the filter")
	expect(terrain.get_paint_target_image(key).get_data() == weight.get_data(), "Usage changes leave all authored weight bytes intact")
	terrain.set_landscape_component_levels({})
	owner.queue_free()
	terrain.set_paint_weights(snapshot)
	await frames(4)

	var world := StreamingWorld.new()
	world.cell_size = 63
	root.add_child(world)
	var ground := CrimsonTerrain.new()
	ground.show_terrain_overview = true
	ground.water_enabled = false
	expect(ground.create_flat(Vector2i(2, 1), 63, 63), "Create a streamed terrain with Overview rendering")
	world.add_child(ground)
	ground.set_paint_target_material(key, material("Overview Test Cover"))
	ground.set_paint_target_image(key, weight)
	await frames(4)
	expect(ground.has_terrain_component(east) and not ground.is_cell_preview_visible(east), "The registered component has no detail mesh")
	expect(ground.is_paint_target_used(key), "Paint on a registered Overview-only component counts as used")
	ground.set_cell_preview_visible(east, false)
	expect(not ground.is_paint_target_used(key), "An explicitly unloaded Overview-only component does not count as used")
	world.free()


func check_standalone_action_residency(scene: Node, actions: MenuButton, history: UndoRedo, live: int, edge: int, east_interior: int) -> void:
	var west := Vector2i.ZERO
	var east := Vector2i(1, 0)
	var key := &"stone_valley"
	var original := terrain.get_paint_weights()
	var popup := actions.get_popup()
	terrain.set_cell_preview_visible(east, false)
	terrain.set_cell_preview_visible(west, true)
	for action in [0, 1]:
		popup.id_pressed.emit(action)
		var expected := 255 if action == 0 else 0
		var bytes := terrain.get_active_paint_target_image(key).get_data()
		expect(bytes[live] == expected and bytes[edge] == expected and bytes[east_interior] == 13,
				"Standalone %s edits the loaded sample and shared edge while keeping the unloaded interior" % ("Fill" if action == 0 else "Clear"))
		expect(history.undo() and terrain.get_paint_weights() == original, "Undo restores exact authored weights across that shared edge")

	terrain.set_cell_preview_visible(west, false)
	var before_noop := history.get_current_action()
	popup.id_pressed.emit(0)
	popup.id_pressed.emit(1)
	expect(history.get_current_action() == before_noop and terrain.get_paint_weights() == original,
			"Fill and Clear create no Undo items with every component unloaded")
	terrain.set_cell_preview_visible(west, true)
	terrain.set_cell_preview_visible(east, true)

	var moved_level := Node3D.new()
	moved_level.name = "PaintFixtureLevel"
	scene.add_child(moved_level)
	terrain.set_landscape_component_levels({east: terrain.get_path_to(moved_level)})
	moved_level.hide()
	await frames(4)
	for action in [0, 1]:
		popup.id_pressed.emit(action)
		var expected := 255 if action == 0 else 0
		var bytes := terrain.get_active_paint_target_image(key).get_data()
		expect(bytes[live] == expected and bytes[edge] == expected and bytes[east_interior] == 13,
				"%s preserves the component interior when its owner level is hidden" % ("Fill" if action == 0 else "Clear"))
		expect(history.undo() and terrain.get_paint_weights() == original, "Undo fully restores the paint state when another level is hidden")
	moved_level.show()
	await frames(4)
	popup.id_pressed.emit(0)
	expect(terrain.get_active_paint_target_image(key).get_data()[east_interior] == 255,
			"Showing the owner level makes its component eligible for Fill again")
	expect(history.undo() and terrain.get_paint_weights() == original, "Undo restores the revealed component's original paint")
	terrain.set_landscape_component_levels({})
	moved_level.queue_free()


func check_delete_target(actions: MenuButton, history: UndoRedo, top: int, folder: String) -> void:
	var key := &"creek_bank"
	var peer := &"zebra"
	var west := Vector2i.ZERO
	var east := Vector2i(1, 0)
	var west_sample := 20 * 127 + 16
	var east_sample := 20 * 127 + 80
	var lower := int(terrain.get_height_edit_layers()[0].id)
	var popup := actions.get_popup()
	var delete_item := popup.get_item_index(2)
	var confirmation := find("TerrainPaintDeleteLayerConfirmation") as ConfirmationDialog
	var remove := find("RemoveTerrainMaterial") as Button
	if not expect(delete_item >= 0 and confirmation != null and remove != null,
			"Target Layers exposes a Remove Layer button and its confirmation"):
		return
	terrain.clear_height_region_mask()
	terrain.set_cell_preview_visible(east, true)
	terrain.select_height_edit_layer(lower)
	terrain.set_paint_target_image(key, weightmap(31))
	terrain.select_height_edit_layer(top)
	terrain.set_paint_target_image(key, weightmap(68))
	expect(terrain.write_paint_edit_layer_surface(top, key, weightmap(120)) == OK, "Seed a procedural override and lower raw source before deleting")
	terrain.set_cell_preview_visible(east, false)
	terrain.set_cell_preview_visible(west, true)
	var original := terrain.get_paint_weights()
	var source_data: Dictionary = original.target_state.edit_layers
	var bindings_before = terrain.get("named_paint_materials")
	var order_before = terrain.get("named_paint_material_order")
	var peer_before := terrain.get_active_paint_target_image(peer).get_data()
	expect(choose_target(&"base") and popup.is_item_disabled(delete_item) and remove.disabled, "The automatic base cannot be removed")
	expect(choose_target(key) and not popup.is_item_disabled(delete_item) and not remove.disabled, "The authored named target can be removed")
	remove.pressed.emit()
	expect(confirmation.visible and terrain.get_paint_weights() == original and shown_targets().has(String(key)), "Opening Delete confirmation leaves bytes and declaration intact")
	confirmation.get_cancel_button().pressed.emit()
	expect(terrain.get_paint_weights() == original and shown_targets().has(String(key)), "Cancel preserves the target")
	popup.id_pressed.emit(2)
	confirmation.confirmed.emit()
	confirmation.hide()
	await frames(2)
	var deleted := terrain.get_paint_weights()
	var kept: Dictionary = deleted.target_state.edit_layers
	var selected_bytes := terrain.get_active_paint_target_image(key).get_data()
	expect(not shown_targets().has(String(key)) and terrain.get_paint_target_material(key) == null, "Confirm removes the target declaration and material assignment")
	expect(selected_bytes[west_sample] == 0 and selected_bytes[east_sample] == 68, "Delete clears selected-layer coverage in loaded components and preserves the unloaded component")
	expect(kept.maps[lower] == source_data.maps[lower] and kept.absolute == source_data.absolute and terrain.get_active_paint_target_image(peer).get_data() == peer_before,
			"Delete preserves other authored layers, procedural data and peer targets")
	expect(history.undo() and terrain.get_paint_weights() == original and terrain.get("named_paint_materials") == bindings_before and terrain.get("named_paint_material_order") == order_before,
			"One Undo restores exact target bytes, bindings and stable material order")
	expect(history.redo() and terrain.get_paint_weights() == deleted and not shown_targets().has(String(key)), "Redo restores exact deletion state")

	var cold_path := folder.path_join("deleted_target.tscn")
	var saved := PackedScene.new()
	if expect(terrain.save_terrain() == OK and saved.pack(terrain) == OK and ResourceSaver.save(saved, cold_path) == OK, "Save the deleted target's declaration state"):
		var cold := ResourceLoader.load(cold_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
		var restored := cold.instantiate() as CrimsonTerrain if cold else null
		expect(restored != null and (restored.get("deleted_paint_target_keys") as PackedStringArray).has(String(key)), "An uncached scene preserves the deleted declaration")
		if restored:
			restored.free()

	var add := find("AddTerrainMaterial") as Button
	var chooser := find("TerrainMaterialFileDialog") as EditorFileDialog
	var material_path := folder.path_join("creek_bank.tres")
	if expect(add != null and chooser != null and ResourceSaver.save(material("Creek Bank Replacement"), material_path) == OK, "Prepare an editor reassignment of the deleted target"):
		add.pressed.emit()
		chooser.file_selected.emit(material_path)
		chooser.hide()
		await frames(2)
		selected_bytes = terrain.get_active_paint_target_image(key).get_data()
		expect(shown_targets().has(String(key)) and selected_bytes[west_sample] == 0 and selected_bytes[east_sample] == 68,
				"Reassigning the same named material keeps the clear and reveals preserved unloaded paint")
		expect(history.undo() and not shown_targets().has(String(key)), "Undo reassignment restores the deleted declaration")
		expect(history.redo() and shown_targets().has(String(key)), "Redo reassignment restores the matching declaration")

	var fixed := &"layer_1"
	terrain.set_cell_preview_visible(east, true)
	terrain.set_paint_target_material(fixed, material("Fixed Slot Fixture"))
	terrain.select_height_edit_layer(lower)
	terrain.set_paint_target_image(fixed, weightmap(29))
	terrain.select_height_edit_layer(top)
	terrain.set_paint_target_image(fixed, weightmap(75))
	if expect(choose_target(fixed), "Select a fixed compatibility slot with coverage on two edit layers"):
		popup.id_pressed.emit(2)
		confirmation.confirmed.emit()
		confirmation.hide()
		expect(not shown_targets().has(String(fixed)) and terrain.get_active_paint_target_image(fixed).get_data()[west_sample] == 0,
				"Deleting a fixed slot removes its row despite retained lower-layer data")
		history.undo()
		expect(shown_targets().has(String(fixed)) and terrain.get_active_paint_target_image(fixed).get_data()[west_sample] == 75,
				"Undo restores the fixed slot and its original raw coverage")
