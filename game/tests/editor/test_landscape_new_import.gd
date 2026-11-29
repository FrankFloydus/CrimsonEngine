extends SceneTree

const SOURCE_SIDE := 8
const OUTPUT_SIZE := Vector2i(15, 8)

var checks := 0
var failures := 0
var editor_ui: Control
var test_path: String


func _initialize() -> void:
	run.call_deferred()


func check(value: bool, message: String) -> bool:
	checks += 1
	print("PASS " if value else "FAIL ", message)
	if not value:
		failures += 1
	return value


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func control(control_name: String) -> Node:
	return editor_ui.find_child(control_name, true, false)


func select_id(box: OptionButton, id: int) -> void:
	var index := box.get_item_index(id)
	box.select(index)
	box.item_selected.emit(index)


func choose_file(button_name: String, dialog_name: String, file: String) -> void:
	(control(button_name) as Button).pressed.emit()
	var dialog := control(dialog_name) as Window
	dialog.emit_signal("file_selected", ProjectSettings.globalize_path(test_path.path_join(file)))
	dialog.hide()


func write_source(name: String, constant_weight: int = -1) -> bool:
	var file := FileAccess.open(test_path.path_join(name), FileAccess.WRITE)
	if file == null:
		return false
	for z in SOURCE_SIDE:
		for x in SOURCE_SIDE:
			if constant_weight < 0:
				file.store_16(32768 + 128 * (x + z))
			else:
				file.store_8(constant_weight + x)
	file.close()
	return true


func run() -> void:
	if not Engine.is_editor_hint() or ProjectSettings.get_setting("application/config/name") != "Crimson Landscape Editor Test":
		quit(1)
		return
	await frames(24)
	test_path = "res://.godot/test-fixtures/new-landscape-import-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var directory_ok := DirAccess.make_dir_recursive_absolute(test_path) == OK
	if not check(directory_ok and write_source("elevation.r16") and write_source("meadow.r8", 200) and write_source("wet_bank.r8", 180), "Write independent height and two weight map sources"):
		quit(1)
		return
	var mismatch := Image.create_empty(4, 4, false, Image.FORMAT_L8)
	mismatch.fill(Color.WHITE)
	check(mismatch.save_png(test_path.path_join("misaligned.png")) == OK, "Write a mismatched weight map")
	var zero := Image.create_empty(SOURCE_SIDE, SOURCE_SIDE, false, Image.FORMAT_L8)
	check(zero.save_png(test_path.path_join("empty_target.png")) == OK, "Write an explicitly declared all-zero weight map")
	var scene := Node3D.new()
	scene.name = "CombinedLandscapeImport"
	var blank := CrimsonTerrain.new()
	blank.name = "Terrain"
	blank.storage_path = test_path.path_join("terrain")
	scene.add_child(blank)
	blank.owner = scene
	var scene_file := test_path.path_join("scene.tscn")
	var packed := PackedScene.new()
	var saved := packed.pack(scene) == OK and ResourceSaver.save(packed, scene_file) == OK
	scene.free()
	if not check(saved, "Save the isolated blank landscape scene"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(scene_file)
	await frames(32)
	var current := EditorInterface.get_edited_scene_root()
	var terrain := current.get_node_or_null(^"Terrain") as CrimsonTerrain if current else null
	if not check(terrain != null and not terrain.has_terrain(), "Open a fresh landscape creation target"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(12)
	editor_ui = EditorInterface.get_base_control()
	var source := control("TerrainCreationSource") as OptionButton
	var add := control("TerrainNewAddWeightMap") as Button
	var create := control("CreateTerrain") as Button
	var overlap := control("TerrainNewWeightImportMode") as OptionButton
	if not check(source != null and add != null and create != null and overlap != null, "Native New Landscape exposes combined import"):
		quit(1)
		return
	select_id(source, 1)
	choose_file("TerrainNewChooseHeightmap", "TerrainNewHeightmapDialog", "elevation.r16")
	check(not create.disabled and overlap.get_selected_id() == 0, "Heightmap-only import is available and the default weight mode is Additive")
	select_id(control("TerrainSectionSize") as OptionButton, 7)
	select_id(control("TerrainSectionsPerComponent") as OptionButton, 1)
	(control("TerrainCellsX") as SpinBox).value = 2
	(control("TerrainCellsZ") as SpinBox).value = 1
	for row in range(1, 4):
		add.pressed.emit()
	choose_file("TerrainNewChooseWeight1", "TerrainNewWeightmapDialog", "meadow.r8")
	choose_file("TerrainNewChooseWeight2", "TerrainNewWeightmapDialog", "wet_bank.r8")
	choose_file("TerrainNewChooseWeight3", "TerrainNewWeightmapDialog", "misaligned.png")
	check(create.disabled and not terrain.has_terrain(), "A mismatched source blocks creation without publishing the landscape")
	(control("TerrainNewRemoveWeight3") as Button).pressed.emit()
	add.pressed.emit()
	choose_file("TerrainNewChooseWeight4", "TerrainNewWeightmapDialog", "empty_target.png")
	var second_target := control("TerrainNewWeightTarget2") as LineEdit
	second_target.text = "meadow"
	second_target.text_changed.emit(second_target.text)
	check(create.disabled and not terrain.has_terrain(), "Duplicate target names are rejected before creation")
	second_target.text = "wet_bank"
	second_target.text_changed.emit(second_target.text)
	var material := LegacySpecularMaterial3D.new()
	material.resource_name = "Imported Bank Test"
	(control("TerrainNewWeightMaterial2") as EditorResourcePicker).edited_resource = material
	check(not create.disabled, "Two aligned maps now pass the creation validation")
	create.pressed.emit()
	await frames(12)
	if not check(terrain.has_terrain() and terrain.get_cell_count() == Vector2i(2, 1), "One native action creates the selected grid and both paint targets"):
		quit(1)
		return
	var heights := terrain.get_heights()
	var created_layers := terrain.get_height_edit_layers()
	var import_layer := terrain.get_active_height_edit_layer()
	check(created_layers.size() == 1 and created_layers[0].name == "Layer" and created_layers[0].id == import_layer,
			"Starting import creates and selects one authored edit layer")
	check(heights.size() == OUTPUT_SIZE.x * OUTPUT_SIZE.y and heights[0] == 0 and heights[4] == 1 and heights[14] == 7 and heights[-1] == 14,
			"Height samples use centered padding with preserved edge heights")
	var meadow := terrain.get_paint_target_image(&"meadow")
	var bank := terrain.get_paint_target_image(&"wet_bank")
	check(meadow.get_size() == OUTPUT_SIZE and bank.get_size() == OUTPUT_SIZE and meadow.get_data()[4] == 201 and bank.get_data()[4] == 181 and meadow.get_data()[-1] == 207,
			"Both 8-bit maps use the same padding and retain overlapping weights")
	check(terrain.get_paint_target_material(&"meadow") == null and terrain.get_paint_target_material(&"wet_bank") == material and terrain.auto_terrain_material == null,
			"Only the explicitly assigned Legacy surface is installed, and the base automatic slot stays empty")
	check(terrain.get_visible_paint_target_keys().has("meadow") and terrain.get_visible_paint_target_keys().has("empty_target")
			and terrain.get_paint_target_image(&"empty_target").get_data().count(0) == OUTPUT_SIZE.x * OUTPUT_SIZE.y,
			"Material-free and all-zero declared targets are both available in Paint")
	var additive_state := terrain.get_paint_weights()
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and not terrain.has_terrain() and terrain.get_height_edit_layers().is_empty() and not terrain.get_paint_target_keys().has("meadow") and terrain.get_paint_target_material(&"wet_bank") == null,
			"One Undo restores the blank landscape and removes imported weights and assigned surfaces")
	check(history.redo() and terrain.get_active_height_edit_layer() == import_layer and terrain.get_heights() == heights and terrain.get_paint_weights() == additive_state and terrain.get_paint_target_material(&"wet_bank") == material,
			"One Redo restores the complete combined import")
	history.undo()
	await frames(8)
	select_id(overlap, 1)
	select_id(control("TerrainNewWeightBlend1") as OptionButton, 1)
	create.pressed.emit()
	await frames(8)
	var layered := terrain.get_paint_target_image(&"meadow")
	check(layered.get_data()[4] == 58 and terrain.get_paint_target_image(&"wet_bank").get_data()[4] == 181,
			"Layered import attenuates only the lower blended source using the upper 8-bit value")
	check(terrain.get_heights() == heights and terrain.get_paint_target_blend_mode(&"meadow") == 1,
			"Layered import retains height samples and the target's selected blend method")
	if check(terrain.save_terrain() == OK and EditorInterface.save_scene() == OK, "Save the combined import through the regular terrain and scene save paths"):
		var reopened := ResourceLoader.load(scene_file, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE_DEEP) as PackedScene
		if check(reopened != null, "Load the saved scene from disk"):
			var instance := reopened.instantiate()
			root.add_child(instance)
			await frames(3)
			var restored := instance.get_node(^"Terrain") as CrimsonTerrain
			check(restored.get_heights() == heights and restored.get_paint_target_image(&"meadow").get_data()[4] == 58,
					"The saved terrain preserves both height samples and raw weights")
			check(restored.get_active_height_edit_layer() == import_layer and restored.get_height_edit_layers()[0].name == "Layer",
					"The saved imported landscape retains its selected edit layer")
			check(restored.get_visible_paint_target_keys().has("meadow") and restored.get_visible_paint_target_keys().has("empty_target")
					and restored.get_paint_target_image(&"empty_target").get_data().count(0) == OUTPUT_SIZE.x * OUTPUT_SIZE.y
					and restored.get_paint_target_material(&"wet_bank") is LegacySpecularMaterial3D
					and restored.get_paint_target_image(&"wet_bank").get_data()[4] == 181,
					"The unassigned imported target registry and assigned Legacy material reopen with the scene")
			instance.free()
			print("COMBINED_IMPORT_SAVED_PATH ", scene_file)
	print("LANDSCAPE_NEW_IMPORT checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)
