extends SceneTree

# Launch with the Crimson editor in a disposable project, through tests/run.ps1.
var checks := 0
var failures := 0
var terrain: CrimsonTerrain
var target: OptionButton
var files: OptionButton
var fit: OptionButton
var offset_x: SpinBox
var offset_z: SpinBox
var scale_z: SpinBox
var flip: CheckBox
var map_status: Label
var import_button: Button
var export_button: Button
var import_dialog: FileDialog
var export_dialog: FileDialog


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, description: String) -> bool:
	checks += 1
	if not condition:
		failures += 1
		printerr("FAIL landscape_map_io / " + description)
	return condition


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func run() -> void:
	await frames(20)
	if await load_fixture():
		test_heightmaps()
		test_tiled_maps()
		test_layer_weights()
		test_resize()
		test_retile()
		await test_streaming_resize_restriction()
		test_edit_layer_height_import()
		test_named_weightmap_io()
		test_visibility_map_io()
		test_batch_map_io()
		await test_new_landscape_import()
		if await load_fixture(63):
			test_sparse_resize()
		if await load_fixture(63):
			test_resize_packed_weights()
		if await load_fixture(63, Vector2i(4, 4)):
			test_resize_sparsely_merged_components()
		if await load_fixture():
			test_packed_map_import()
		if await load_fixture(63, Vector2i.ONE):
			test_equal_extent_expand()
		if await load_fixture(63, Vector2i(1, 2)):
			test_export_flip_y()
			test_import_flip_y()
	print("LANDSCAPE_MAP_IO checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func test_packed_map_import() -> void:
	select(files, 0)
	select(fit, 2)
	flip.button_pressed = false
	scale_z.value = 100.0
	var size := grid_size()
	var mid := size / 2
	var index := mid.y * size.x + mid.x
	var corner := size.x * size.y - 1
	var raw_height := "res://packed-import-height.r16"
	write_raw(raw_height, Vector2i(2, 2), 16, [32768, 32769, 32768, 32770])
	send_file(raw_height, true)
	check(map_status.text.begins_with("Imported") and height(mid.x, mid.y) == 0.0 and terrain.get_heights()[corner] == 2.0 / 128.0,
		"R16 Resample truncates both unsigned interpolation steps while preserving the source corner")

	var scaled_height := "res://packed-import-scaled.r16"
	scale_z.value = 175.25
	write_raw(scaled_height, Vector2i(2, 2), 16, [56535, 56536, 56535, 56537])
	send_file(scaled_height, true)
	var units_per_metre := 128.0 * 100.0 / scale_z.value
	var center_sample := height(mid.x, mid.y) * units_per_metre + 32768.0
	var corner_sample := terrain.get_heights()[corner] * units_per_metre + 32768.0
	check(map_status.text.begins_with("Imported") and absf(center_sample - 56535.0) < 0.005 and absf(corner_sample - 56537.0) < 0.005,
		"R16 Resample uses the chosen Z Scale above the stock encoded height range")

	var raw_weight := "res://packed-import-weight.r8"
	write_raw(raw_weight, Vector2i(2, 2), 8, [8, 9, 8, 10])
	select(target, 2)
	send_file(raw_weight, true)
	var weights := terrain.get_paint_target_image(&"layer_1").get_data()
	check(map_status.text.begins_with("Imported") and weights[index] == 8 and weights[corner] == 10,
		"R8 Resample truncates both unsigned interpolation steps while preserving the source corner")

	var height_png := "res://packed-import-height.png"
	# 2 x 2 grayscale16 PNG, with packed rows [32768, 32769] and [32768, 32770].
	var encoded_png := "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACEAAAAAAHTY67AAAAEElEQVR4nGNoYGhgZAASTAALEgIEKha9PAAAAABJRU5ErkJggg=="
	var png_file := FileAccess.open(height_png, FileAccess.WRITE)
	png_file.store_buffer(Marshalls.base64_to_raw(encoded_png))
	png_file.close()
	var weight_png := "res://packed-import-weight.png"
	var png_pixels := Image.create_from_data(2, 2, false, Image.FORMAT_L8, PackedByteArray([18, 19, 18, 20]))
	check(png_pixels.save_png(weight_png) == OK, "Write the independent grayscale8 map source")
	var controls := EditorInterface.get_base_control()
	var open := controls.find_child("TerrainMapBatchOpen", true, false) as Button
	var dialog := controls.find_child("TerrainMapBatchDialog", true, false) as AcceptDialog
	var mode := controls.find_child("TerrainMapBatchMode", true, false) as OptionButton
	var rows := controls.find_child("TerrainMapBatchRows", true, false) as VBoxContainer
	var status := controls.find_child("TerrainMapBatchStatus", true, false) as Label
	var baseline := terrain.get_heights()
	var layer := terrain.add_height_edit_layer("Resampled PNG Maps")
	if not check(layer > 0 and open != null and dialog != null and mode != null and rows != null and status != null,
			"Open native batch import on a fresh edit layer"):
		return
	open.pressed.emit()
	select(mode, 0)
	set_batch_map_file(batch_map_row(rows, &""), height_png)
	set_batch_map_file(batch_map_row(rows, &"layer_1"), weight_png)
	dialog.confirmed.emit()
	dialog.hide()
	var result := terrain.get_heights()
	var batch_weights := terrain.get_active_paint_target_image(&"layer_1").get_data()
	check(status.text == "Imported 2 maps." and result[index] == baseline[index]
			and absf((result[corner] - baseline[corner]) * units_per_metre - 2.0) < 0.005,
		"Batch grayscale16 PNG Resample uses the same unsigned height interpolation")
	check(batch_weights[index] == 18 and batch_weights[corner] == 20,
		"Batch grayscale8 PNG Resample uses the same unsigned weight interpolation")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and terrain.get_active_paint_target_image(&"layer_1").get_data()[corner] == 0
			and history.undo() and terrain.get_heights() == baseline,
		"Undo restores the raw edit-layer paint and elevation after a resampled batch import")


func test_equal_extent_expand() -> void:
	select(fit, 1)
	select(files, 0)
	scale_z.value = 100.0
	flip.button_pressed = false
	offset_x.value = 3
	offset_z.value = 2
	var size := grid_size()
	var center := Vector2i(12, 9)
	var index := center.y * size.x + center.x
	var heights: Array[int] = []
	var weights: Array[int] = []
	for z in size.y:
		for x in size.x:
			heights.push_back(32768 + x + 4 * z)
			weights.push_back(16 + x + 2 * z)
	var height_path := "res://expand-equal-height.r16"
	var weight_path := "res://expand-equal-weight.r8"
	write_raw(height_path, size, 16, heights)
	write_raw(weight_path, size, 8, weights)
	select(target, 0)
	send_file(height_path, true)
	check(map_status.text.begins_with("Imported") and height(center.x, center.y) * 128.0 == heights[index] - 32768,
		"Manage Expand places the matching height raster at Landscape origin")
	select(target, 2)
	send_file(weight_path, true)
	var weight := terrain.get_paint_target_image(&"layer_1").get_data()[index]
	check(map_status.text.begins_with("Imported") and weight == weights[index], "Manage Expand places the matching weight raster at Landscape origin")

	var controls := EditorInterface.get_base_control()
	var open := controls.find_child("TerrainMapBatchOpen", true, false) as Button
	var dialog := controls.find_child("TerrainMapBatchDialog", true, false) as AcceptDialog
	var rows := controls.find_child("TerrainMapBatchRows", true, false) as VBoxContainer
	var mode := controls.find_child("TerrainMapBatchMode", true, false) as OptionButton
	var status := controls.find_child("TerrainMapBatchStatus", true, false) as Label
	var original := terrain.get_heights()
	var layer := terrain.add_height_edit_layer("Matching Expand")
	if not check(layer > 0 and open != null and dialog != null and rows != null and mode != null and status != null,
			"Open the native batch controls for exact-size Expand"):
		return
	open.pressed.emit()
	select(mode, 0)
	set_batch_map_file(batch_map_row(rows, &""), height_path)
	set_batch_map_file(batch_map_row(rows, &"layer_1"), weight_path)
	dialog.confirmed.emit()
	dialog.hide()
	var delta := (terrain.get_heights()[index] - original[index]) * 128.0
	var batch_weight := terrain.get_active_paint_target_image(&"layer_1").get_data()[index]
	check(status.text == "Imported 2 maps." and delta == heights[index] - 32768 and batch_weight == weights[index],
		"Manage batch Expand aligns matching height and weights to the Landscape origin")

	select(fit, 0)
	select(target, 0)
	var translated := heights[index - (2 * size.x + 3)] - 32768
	var before := terrain.get_heights()
	send_file(height_path, true)
	check((terrain.get_heights()[index] - original[index]) * 128.0 == translated
			and terrain.get_heights()[0] == before[0], "Original applies the import offset and preserves the exterior")
	select(fit, 3)
	send_file(height_path, true)
	check((terrain.get_heights()[index] - original[index]) * 128.0 == translated
			and terrain.get_heights()[0] == original[0] - 256.0, "Subregion applies the import offset and clears the exterior")


func read_export_height_sample(path: String, index: int) -> int:
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return -1
	file.seek(index * 2)
	return file.get_16() - 32768


func read_export_weight_sample(path: String, index: int) -> int:
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return -1
	file.seek(index)
	return file.get_8()


func test_export_flip_y() -> void:
	var size := grid_size()
	var sample_count := size.x * size.y
	var values := terrain.get_heights()
	var weights := PackedByteArray()
	weights.resize(sample_count)
	for z in size.y:
		for x in size.x:
			var index := z * size.x + x
			values[index] = float(z) / 128.0
			weights[index] = 10 + z
	terrain.set_heights(values)
	check(terrain.set_paint_target_image(&"layer_1", Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, weights)), "Set asymmetric weight raster")

	scale_z.value = 100
	flip.button_pressed = true
	select(files, 0)
	select(target, 0)
	var height_single := "res://flip-single-height.r16"
	send_file(height_single, false)
	var height_rows := Vector2i(read_export_height_sample(height_single, 0), read_export_height_sample(height_single, sample_count - size.x))
	check(height_rows == Vector2i(0, 126), "Single height export preserves pixel orientation with Flip Y enabled")
	select(target, 2)
	var weight_single := "res://flip-single-weight.r8"
	send_file(weight_single, false)
	var weight_rows := Vector2i(read_export_weight_sample(weight_single, 0), read_export_weight_sample(weight_single, sample_count - size.x))
	check(weight_rows == Vector2i(10, 136), "Single weight export preserves pixel orientation with Flip Y enabled")

	select(files, 1)
	select(target, 0)
	send_file("res://flip-tile-height.r16", false)
	var q := terrain.get_height_segments_per_cell()
	var last_row := q * (q - 1)
	var low_path := "res://flip-tile-height_x0_y0.r16"
	var high_path := "res://flip-tile-height_x0_y1.r16"
	var tiled_height := Vector4i(read_export_height_sample(low_path, 0), read_export_height_sample(low_path, last_row),
		read_export_height_sample(high_path, 0), read_export_height_sample(high_path, last_row))
	check(tiled_height == Vector4i(63, 125, 0, 62), "Tiled height export reverses filename Y while preserving each image's rows")

	var gui := EditorInterface.get_base_control()
	var open := gui.find_child("TerrainMapBatchOpen", true, false) as Button
	var dialog := gui.find_child("TerrainMapBatchDialog", true, false) as AcceptDialog
	var rows := gui.find_child("TerrainMapBatchRows", true, false) as VBoxContainer
	var mode := gui.find_child("TerrainMapBatchMode", true, false) as OptionButton
	var status := gui.find_child("TerrainMapBatchStatus", true, false) as Label
	if not check(open != null and dialog != null and rows != null and mode != null and status != null, "Find the native batch export controls"):
		return
	open.pressed.emit()
	select(mode, 1)
	select(files, 0)
	var batch_single_height := "res://flip-batch-single-height.r16"
	var batch_single_weight := "res://flip-batch-single-weight.r8"
	set_batch_map_file(batch_map_row(rows, &""), batch_single_height)
	set_batch_map_file(batch_map_row(rows, &"layer_1"), batch_single_weight)
	dialog.confirmed.emit()
	check(status.text == "Exported 2 maps." and read_export_height_sample(batch_single_height, 0) == 0
			and read_export_height_sample(batch_single_height, sample_count - size.x) == 126
			and read_export_weight_sample(batch_single_weight, 0) == 10
			and read_export_weight_sample(batch_single_weight, sample_count - size.x) == 136,
		"Batch single-file export preserves height and weight orientation with Flip Y enabled")
	select(files, 1)
	set_batch_map_file(batch_map_row(rows, &""), "res://flip-batch-height.r16")
	set_batch_map_file(batch_map_row(rows, &"layer_1"), "res://flip-batch-weight.r8")
	dialog.confirmed.emit()
	var batch_height_path := "res://flip-batch-height_x0_y0.r16"
	var batch_weight_path := "res://flip-batch-weight_x0_y0.r8"
	var batch := Vector4i(read_export_height_sample(batch_height_path, 0), read_export_height_sample(batch_height_path, last_row),
		read_export_weight_sample(batch_weight_path, 0), read_export_weight_sample(batch_weight_path, last_row))
	check(status.text == "Exported 2 maps." and batch == Vector4i(63, 125, 73, 135),
		"Batch tiled export reverses filenames independently of height and weight rows")
	dialog.hide()
	flip.button_pressed = false


func test_import_flip_y() -> void:
	select(files, 1)
	select(fit, 0)
	offset_x.value = 0
	offset_z.value = 0
	scale_z.value = 100.0
	flip.button_pressed = true
	var height_path := "res://flip-import-height_x0_y0.r16"
	var weight_path := "res://flip-import-weight_x0_y0.r8"
	write_raw(height_path, Vector2i(2, 2), 16, [32769, 32770, 32771, 32772])
	write_raw("res://flip-import-height_x0_y1.r16", Vector2i(2, 2), 16, [32779, 32780, 32781, 32782])
	write_raw(weight_path, Vector2i(2, 2), 8, [31, 32, 33, 34])
	write_raw("res://flip-import-weight_x0_y1.r8", Vector2i(2, 2), 8, [41, 42, 43, 44])
	var second_tile := grid_size().x * 2
	select(target, 0)
	send_file(height_path, true)
	var height_rows := Vector2i(roundi(height(0, 0) * 128.0), roundi(height(0, 2) * 128.0))
	check(height_rows == Vector2i(3, 13), "Tiled height import reverses image rows and preserves tile placement")
	select(target, 2)
	send_file(weight_path, true)
	var weights := terrain.get_paint_target_image(&"layer_1").get_data()
	var weight_rows := Vector2i(weights[0], weights[second_tile])
	check(weight_rows == Vector2i(33, 43), "Tiled weight import reverses image rows and preserves tile placement")

	var gui := EditorInterface.get_base_control()
	var open := gui.find_child("TerrainMapBatchOpen", true, false) as Button
	var dialog := gui.find_child("TerrainMapBatchDialog", true, false) as AcceptDialog
	var rows := gui.find_child("TerrainMapBatchRows", true, false) as VBoxContainer
	var mode := gui.find_child("TerrainMapBatchMode", true, false) as OptionButton
	var status := gui.find_child("TerrainMapBatchStatus", true, false) as Label
	var baseline := terrain.get_heights()
	var layer := terrain.add_height_edit_layer("Tiled Flip Import")
	if not check(layer > 0 and open != null and dialog != null and rows != null and mode != null and status != null,
			"Find the native batch import controls"):
		return
	open.pressed.emit()
	select(mode, 0)
	set_batch_map_file(batch_map_row(rows, &""), height_path)
	set_batch_map_file(batch_map_row(rows, &"layer_1"), weight_path)
	dialog.confirmed.emit()
	var result := terrain.get_heights()
	var batch_weights := terrain.get_active_paint_target_image(&"layer_1").get_data()
	var batch := Vector4i(roundi((result[0] - baseline[0]) * 128.0), roundi((result[second_tile] - baseline[second_tile]) * 128.0),
		batch_weights[0], batch_weights[second_tile])
	check(status.text == "Imported 2 maps." and batch == Vector4i(3, 13, 33, 43),
		"Batch tiled import applies the same per-image row flip for heights and weights")
	dialog.hide()
	flip.button_pressed = false


func load_fixture(segments: int = 64, cells: Vector2i = Vector2i(3, 2)) -> bool:
	var name := "landscape-map-%d" % Time.get_ticks_usec()
	var stage := Node3D.new()
	root.add_child(stage)
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = "res://" + name
	ground.water_enabled = false
	stage.add_child(ground)
	ground.owner = stage
	var created := ground.create_flat(cells, segments, segments) and ground.save_terrain() == OK
	var packed := PackedScene.new()
	var packed_ok := created and packed.pack(stage) == OK
	stage.free()
	var path := "res://" + name + ".tscn"
	if not check(packed_ok and ResourceSaver.save(packed, path) == OK, "Save a rectangular heightfield fixture"):
		return false
	EditorInterface.open_scene_from_path(path)
	await frames(30)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not check(terrain != null, "Open the terrain fixture"):
		return false
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(20)
	var gui := EditorInterface.get_base_control()
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	if not check(tabs != null, "Find the native Landscape dock"):
		return false
	tabs.current_tab = tabs.get_tab_idx_from_control(tabs.get_node("Settings") as Control)
	target = gui.find_child("TerrainMapTarget", true, false) as OptionButton
	files = gui.find_child("TerrainMapFiles", true, false) as OptionButton
	fit = gui.find_child("TerrainMapTransform", true, false) as OptionButton
	offset_x = gui.find_child("TerrainMapOffsetX", true, false) as SpinBox
	offset_z = gui.find_child("TerrainMapOffsetZ", true, false) as SpinBox
	scale_z = gui.find_child("TerrainMapZScale", true, false) as SpinBox
	flip = gui.find_child("TerrainMapFlipRows", true, false) as CheckBox
	map_status = gui.find_child("TerrainMapStatus", true, false) as Label
	import_button = gui.find_child("TerrainMapImport", true, false) as Button
	export_button = gui.find_child("TerrainMapExport", true, false) as Button
	import_dialog = gui.find_child("TerrainMapImportDialog", true, false) as FileDialog
	export_dialog = gui.find_child("TerrainMapExportDialog", true, false) as FileDialog
	return check(target != null and files != null and fit != null and offset_x != null and offset_z != null and scale_z != null
		and flip != null and map_status != null and import_button != null and export_button != null
		and import_dialog != null and export_dialog != null, "Find the native Manage map transfer controls")


func select(button: OptionButton, id: int) -> void:
	var index := button.get_item_index(id)
	button.select(index)
	button.item_selected.emit(index)


func send_file(path: String, importing: bool) -> void:
	var action := import_button if importing else export_button
	var dialog := import_dialog if importing else export_dialog
	action.pressed.emit()
	dialog.hide()
	dialog.file_selected.emit(ProjectSettings.globalize_path(path))


func grid_size() -> Vector2i:
	return terrain.cell_count * terrain.get_height_segments_per_cell() + Vector2i.ONE


func height(x: int, z: int) -> float:
	return terrain.get_heights()[z * grid_size().x + x]


func write_raw(path: String, size: Vector2i, bits: int, values: Array[int]) -> void:
	var binary := FileAccess.open(path, FileAccess.WRITE)
	for value in values:
		if bits == 16:
			binary.store_16(value)
		else:
			binary.store_8(value)
	binary.close()
	var metadata := FileAccess.open(path.get_basename() + ".json", FileAccess.WRITE)
	metadata.store_string(JSON.stringify({"width": size.x, "height": size.y, "bpp": bits}))


func test_heightmaps() -> void:
	var initial := terrain.get_heights()
	initial.fill(7.0)
	terrain.set_heights(initial)
	var raw_path := "res://samples.raw"
	write_raw(raw_path, Vector2i(3, 2), 16, [32768, 32769, 34048, 32640, 32767, 49152])
	check(is_equal_approx(scale_z.value, 100.0), "Default height Z Scale is the Unreal default")
	offset_x.value = 2
	offset_z.value = 3
	send_file(raw_path, true)
	check(map_status.text.begins_with("Imported") and is_equal_approx(height(2, 3), 0.0), "RAW midpoint maps to local height zero")
	check(is_equal_approx(height(3, 3), 1.0 / 128.0) and is_equal_approx(height(3, 4), -1.0 / 128.0), "RAW preserves the low bit on either side of zero")
	check(is_equal_approx(height(4, 3), 10.0) and is_equal_approx(height(4, 4), 128.0), "Original preserves metres and native sample spacing")
	check(is_equal_approx(height(0, 0), 7.0) and is_equal_approx(height(5, 4), 7.0), "Original import leaves samples outside its rectangle untouched")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and terrain.get_heights() == initial, "Undo restores the entire previous heightfield")
	check(history.redo() and is_equal_approx(height(3, 3), 1.0 / 128.0), "Redo reapplies the imported precision")
	var after_original := terrain.get_heights()
	var png_path := "res://heightmap.png"
	send_file(png_path, false)
	var png := FileAccess.open(png_path, FileAccess.READ)
	if check(png != null and map_status.text.begins_with("Exported"), "Write the 16-bit grayscale PNG"):
		png.seek(24)
		check(png.get_8() == 16 and png.get_8() == 0, "PNG IHDR is 16-bit grayscale")
		png.close()
		terrain.set_heights(initial)
		offset_x.value = 0
		offset_z.value = 0
		send_file(png_path, true)
		check(terrain.get_heights() == after_original, "PNG round trip preserves every height and both axes")
		var truncated := FileAccess.get_file_as_bytes(png_path)
		truncated.resize(32)
		var invalid_png := FileAccess.open("res://truncated.png", FileAccess.WRITE)
		invalid_png.store_buffer(truncated)
		invalid_png.close()
		send_file("res://truncated.png", true)
		check(terrain.get_heights() == after_original and map_status.text.contains("decoded"), "Invalid PNG data leaves the heightfield intact")
	var r16_path := "res://heightmap.r16"
	send_file(r16_path, false)
	var metadata: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://heightmap.json"))
	check(metadata.get("width") == grid_size().x and metadata.get("height") == grid_size().y and metadata.get("bpp") == 16, "Rectangular R16 export writes Unreal-compatible metadata")
	var r16 := FileAccess.open(r16_path, FileAccess.READ)
	if check(r16 != null, "Open exported R16"):
		r16.seek((3 * grid_size().x + 3) * 2)
		check(r16.get_16() == 32769, "Export encodes R16 in little-endian order")
		r16.close()
	select(fit, 1)
	flip.button_pressed = true
	scale_z.value = 200.0
	offset_x.value = 1
	offset_z.value = 1
	send_file(raw_path, true)
	var last := grid_size() - Vector2i.ONE
	check(is_equal_approx(height(0, 0), -2.0) and is_equal_approx(height(3, 0), 256.0), "Expand repeats the nearest edge and honors the row flip and Z Scale")
	check(is_equal_approx(height(last.x, last.y), 20.0), "Expand pads the far corner with the corresponding source pixel")
	select(fit, 2)
	flip.button_pressed = false
	scale_z.value = 100.0
	send_file(raw_path, true)
	check(is_equal_approx(height(0, 0), 0.0) and is_equal_approx(height(last.x, last.y), 128.0), "Resample aligns both endpoints of both axes")
	check(absf(height(last.x / 2, last.y / 2)) <= 0.00001, "Resample interpolates adjacent source rows at the target midpoint")
	select(fit, 3)
	offset_x.value = 2
	offset_z.value = 3
	send_file(raw_path, true)
	check(is_equal_approx(height(2, 3), 0.0) and is_equal_approx(height(last.x, last.y), -256.0), "Subregion copies its input and clears the exterior to the encoded minimum")
	var before_broken := terrain.get_heights()
	write_raw("res://bad.raw", Vector2i(10, 2), 16, [32768])
	send_file("res://bad.raw", true)
	check(terrain.get_heights() == before_broken and map_status.text.contains("length"), "Invalid RAW dimensions leave the landscape untouched")


func test_tiled_maps() -> void:
	select(files, 1)
	select(fit, 0)
	offset_x.value = 0
	offset_z.value = 0
	var tile := "res://hills_x-5_y3.r16"
	write_raw(tile, Vector2i(2, 2), 16, [32769, 32770, 32771, 32772])
	write_raw("res://hills_x-4_y3.r16", Vector2i(2, 2), 16, [32773, 32774, 32775, 32776])
	write_raw("res://hills_x-5_y4.r16", Vector2i(2, 2), 16, [32777, 32778, 32779, 32780])
	send_file(tile, true)
	check(map_status.text.begins_with("Imported") and is_equal_approx(height(0, 0), 1.0 / 128.0), "Tiled import rebases signed tile coordinates and reads low bits")
	check(is_equal_approx(height(2, 0), 5.0 / 128.0), "Adjacent files share a continuous sample axis")
	check(is_zero_approx(height(2, 2)), "Missing height tiles use the neutral elevation")
	flip.button_pressed = true
	send_file(tile, true)
	check(is_equal_approx(height(0, 0), 3.0 / 128.0) and is_equal_approx(height(0, 2), 11.0 / 128.0),
		"Tiled row flip reverses the samples inside each tile and preserves tile order")
	flip.button_pressed = false
	var before := terrain.get_heights()
	write_raw("res://hills_x-4_y4.r16", Vector2i(2, 3), 16, [1, 2, 3, 4, 5, 6])
	send_file(tile, true)
	check(map_status.text.contains("dimensions") and terrain.get_heights() == before, "A mismatched tile aborts before modifying the terrain")

	send_file("res://tiled-export.r16", false)
	var first_path := "res://tiled-export_x0_y0.r16"
	var second_path := "res://tiled-export_x1_y0.r16"
	var last_path := "res://tiled-export_x2_y1.r16"
	if check(FileAccess.file_exists(first_path) and FileAccess.file_exists(second_path) and FileAccess.file_exists(last_path), "Tiled export writes component coordinates in the filenames"):
		var second := FileAccess.open(second_path, FileAccess.READ)
		var quads := terrain.get_height_segments_per_cell()
		check(second.get_length() == quads * quads * 2 and second.get_16() == roundi(height(quads, 0) * 128.0) + 32768, "Tiles omit the shared final row and column and preserve the next component's leading sample")
		second.close()
		var previous_contents := FileAccess.get_file_as_bytes(first_path)
		var updates := terrain.get_heights()
		updates[0] = 7.0
		terrain.set_heights(updates)
		send_file("res://tiled-export.r16", false)
		var overwrite := EditorInterface.get_base_control().find_child("TerrainMapOverwriteTiles", true, false) as ConfirmationDialog
		if check(overwrite != null and overwrite.visible and FileAccess.get_file_as_bytes(first_path) == previous_contents, "Existing tile files are left intact until overwrite is confirmed"):
			overwrite.confirmed.emit()
			overwrite.hide()
			var replaced := FileAccess.open(first_path, FileAccess.READ)
			check(replaced != null and replaced.get_16() == 32768 + 7 * 128, "Confirmed overwrite updates the existing tile set")
	select(files, 0)


func test_layer_weights() -> void:
	select(target, 2)
	select(fit, 2)
	var layer_path := "res://layer.r8"
	write_raw(layer_path, Vector2i(3, 2), 8, [0, 16, 255, 12, 32, 48])
	send_file(layer_path, true)
	var size := grid_size()
	var layer: Image = terrain.get_paint_target_image(&"layer_1")
	if not check(layer != null and layer.get_size() == size and map_status.text.begins_with("Imported"), "Import an independent R8 paint layer to the authored heightfield grid"):
		return
	var data := layer.get_data()
	check(data[0] == 0 and data[size.x - 1] == 255 and data[data.size() - 1] == 48, "Imported layer preserves corner weights")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and terrain.get_paint_target_image(&"layer_1").get_data() != data, "Undo restores the previous paint weights")
	check(history.redo() and terrain.get_paint_target_image(&"layer_1").get_data() == data, "Redo restores all imported paint weights")
	var path := "res://layer-weight.png"
	send_file(path, false)
	var image := Image.load_from_file(path)
	check(image != null and image.get_format() == Image.FORMAT_L8 and image.get_data() == data, "Exported grayscale PNG retains every 8-bit weight")


func test_resize() -> void:
	var gui := EditorInterface.get_base_control()
	var quads := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	if not check(quads != null and apply != null and mode != null, "Find the standalone Resize Landscape controls"):
		return
	var previous_size := grid_size()
	var previous_heights := terrain.get_heights()
	var previous_weights: PackedByteArray = terrain.get_paint_target_image(&"layer_1").get_data()
	var previous_cells := terrain.cell_count
	var previous_meters := terrain.cell_size
	select(mode, 2)
	select(quads, 128)
	check(not apply.disabled, "A different resolution enables resizing on a standalone landscape")
	apply.pressed.emit()
	check(terrain.get_height_segments_per_cell() == 128 and terrain.cell_count == previous_cells and terrain.cell_size == previous_meters, "Resample changes the height grid without changing the terrain footprint")
	var size := grid_size()
	check(size == (previous_size - Vector2i.ONE) * 2 + Vector2i.ONE, "Resample preserves the shared outer sample")
	check(is_equal_approx(height(4, 6), previous_heights[3 * previous_size.x + 2]) and is_equal_approx(height(size.x - 1, size.y - 1), previous_heights[previous_heights.size() - 1]), "Matching world positions retain exact heights on an integer subdivision")
	check(terrain.get_paint_target_image(&"layer_1").get_data()[size.x - 1] == previous_weights[previous_size.x - 1], "Resampling retains paint at the same world coordinates")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and grid_size() == previous_size and terrain.get_heights() == previous_heights, "Undo restores the original sampling and every original height")
	check(terrain.get_paint_target_image(&"layer_1").get_data() == previous_weights, "Undo restores the original paint sampling")
	check(history.redo() and terrain.get_height_segments_per_cell() == 128, "Redo restores resized sampling")


func test_retile() -> void:
	var gui := EditorInterface.get_base_control()
	var quads := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	if mode == null or quads == null or apply == null:
		return
	var old_size := grid_size()
	var old_heights := terrain.get_heights()
	for z in old_size.y:
		for x in old_size.x:
			old_heights[z * old_size.x + x] = x * 0.03125 + z * 0.0625
	terrain.set_heights(old_heights)
	var old_position := terrain.position
	var old_weights: PackedByteArray = terrain.get_paint_target_image(&"layer_1").get_data()
	terrain.apply_height_visibility_brush(terrain.to_global(Vector3(81.0, 0.0, 20.0)), 3.0, true)
	check(terrain.is_height_quad_hidden(Vector2i(162, 40)), "The source landscape has a visibility cutout inside the retained area")
	var marker := Marker3D.new()
	marker.position = Vector3(120.0, 4.0, 36.0)
	terrain.add_child(marker)
	var marker_world := marker.global_position

	select(quads, 256)
	select(mode, 1)
	check(not apply.disabled, "Clip can retile at the original half-metre sample spacing")
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i.ONE and terrain.cell_size == 128 and terrain.get_height_segments_per_cell() == 256, "Clip rounds down to whole components")
	check(terrain.position.is_equal_approx(old_position + Vector3(32.0, 0.0, 0.0)), "Clip places the retained area at its original world coordinates")
	check(is_equal_approx(height(0, 0), old_heights[64]) and is_equal_approx(height(256, 256), old_heights[256 * old_size.x + 320]), "Clip keeps the exact old samples at retained edges")
	check(marker.global_position.is_equal_approx(marker_world), "Clipping leaves authored children in place")
	check(terrain.is_height_quad_hidden(Vector2i(98, 40)), "Clipping preserves cutouts in the retained area")
	if terrain.cell_count == Vector2i.ONE:
		var clipped_weights: PackedByteArray = terrain.get_paint_target_image(&"layer_1").get_data()
		check(abs(int(clipped_weights[0]) - int(old_weights[64])) <= 1, "Clip keeps the layer at the same world positions")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and grid_size() == old_size and terrain.get_heights() == old_heights, "Undo restores the clipped-off height samples")
	check(terrain.get_paint_target_image(&"layer_1").get_data() == old_weights, "Undo restores every clipped-off paint sample")
	check(terrain.is_height_quad_hidden(Vector2i(162, 40)), "Undo restores the original visibility grid")
	select(mode, 0)
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i(2, 1) and terrain.cell_size == 128, "Expand rounds up to whole components")
	check(terrain.position.is_equal_approx(old_position - Vector3(32.0, 0.0, 0.0)), "Expand centers the added sample area")
	check(is_equal_approx(height(0, 0), old_heights[0]) and is_equal_approx(height(grid_size().x - 1, 0), old_heights[old_size.x - 1]), "Expand fills both sides with the edge heights")
	check(marker.global_position.is_equal_approx(marker_world), "Expansion leaves authored children in place")
	check(terrain.is_height_quad_hidden(Vector2i(226, 40)), "Expansion preserves the original world positions of cutouts")
	check(history.undo() and grid_size() == old_size and is_equal_approx(terrain.position.x, old_position.x), "Undo restores the original layout and origin")
	check(history.redo() and terrain.cell_count == Vector2i(2, 1), "Redo restores the expanded layout")


func test_sparse_resize() -> void:
	var gui := EditorInterface.get_base_control()
	var quads := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	var description := gui.find_child("TerrainResizeDescription", true, false) as Label
	if not check(quads != null and apply != null and mode != null and description != null, "Find the sparse landscape Resize controls"):
		return
	var erased: Array[Vector2i] = [Vector2i.ZERO, Vector2i(0, 1)]
	terrain.set_inactive_terrain_components(erased)
	var samples := grid_size()
	var original := terrain.transform
	var surface := terrain.get_heights()
	var paint := PackedByteArray()
	paint.resize(surface.size())
	for z in samples.y:
		for x in samples.x:
			var index := z * samples.x + x
			surface[index] = x * 0.25 + z * 0.125
			paint[index] = 12 if x < 63 else 200
	terrain.set_heights(surface)
	check(terrain.enable_height_edit_layers(), "Turn on layered height data for sparse resizing")
	check(terrain.set_paint_target_image(&"layer_1", Image.create_from_data(samples.x, samples.y, false, Image.FORMAT_L8, paint)),
			"Author distinct layer weights on each side of the deleted margin")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))

	select(quads, 126)
	select(mode, 0)
	check(not apply.disabled and description.text.contains("Current: 127 x 127") and description.text.contains("in 1 x 1 components"),
			"Expand preview uses the occupied extent after deleting the first component column")
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i.ONE and terrain.get_height_segments_per_cell() == 126 and terrain.has_terrain_component(Vector2i.ZERO),
			"Exact-fit Expand converts the surviving two-by-two extent into one active component")
	check(terrain.position == original.origin + Vector3(63, 0, 0) and is_equal_approx(height(0, 0), 15.75),
			"Exact-fit Expand keeps the surviving physical west edge and height")
	if not check(history.undo() and terrain.transform == original and terrain.get_inactive_terrain_components().size() == 2 and terrain.get_heights() == surface,
			"Undo restores the stored grid, its deleted column, original transform and layered height samples"):
		return

	select(quads, 255)
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i.ONE and terrain.position == original.origin + Vector3(-1, 0, -64),
			"Expand centers excess width around the live extent")
	check(is_equal_approx(height(0, 0), 15.75) and terrain.get_paint_target_image(&"layer_1").get_data()[0] == 200,
			"Expand pads the occupied height and paint border instead of reading old data in the deleted column")
	check(history.undo(), "Undo padded sparse expansion")

	select(quads, 31)
	select(mode, 1)
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i(4, 4) and terrain.position == original.origin + Vector3(64, 0, 1) and
			is_equal_approx(height(0, 0), 16.125), "Clip crops and recenters from the existing component bounds")
	check(history.undo(), "Undo sparse clipping")

	erased.append(Vector2i(2, 0))
	terrain.set_inactive_terrain_components(erased)
	select(quads, 126)
	select(mode, 2)
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i(2, 2) and terrain.cell_size == 63 and terrain.get_height_segments_per_cell() == 126 and
			terrain.position == original.origin + Vector3(63, 0, 0), "Resample changes density while preserving the occupied physical footprints")
	check(terrain.has_terrain_component(Vector2i.ZERO) and not terrain.has_terrain_component(Vector2i(1, 0)) and terrain.has_terrain_component(Vector2i.ONE),
			"Resample preserves the deleted component in the occupied grid")
	check(is_equal_approx(height(0, 0), 15.75) and is_equal_approx(height(2, 2), 16.125),
			"Sparse Resample reads aligned samples from the original surviving coordinates")
	check(history.undo() and terrain.cell_count == Vector2i(3, 2) and not terrain.has_terrain_component(Vector2i(2, 0)), "Undo restores sparse Resample state")
	check(history.redo() and terrain.cell_count == Vector2i(2, 2) and not terrain.has_terrain_component(Vector2i(1, 0)), "Redo restores sparse Resample state")

	var all_components: Array[Vector2i] = [Vector2i.ZERO, Vector2i(1, 0), Vector2i(0, 1), Vector2i.ONE]
	terrain.set_inactive_terrain_components(all_components)
	select(quads, 63)
	check(apply.disabled and description.text.contains("no landscape components"), "Resize is disabled with no surviving components")


func test_resize_packed_weights() -> void:
	var gui := EditorInterface.get_base_control()
	var quads := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	if not check(quads != null and apply != null and mode != null, "Find Manage Resize controls for packed weights"):
		return
	var size := grid_size()
	var key := &"layer_1"
	var lower := PackedByteArray()
	lower.resize(size.x * size.y)
	lower[1] = 3
	lower[size.x] = 1
	var lower_image := Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, lower)
	check(terrain.set_paint_target_image(key, lower_image), "Author byte-valued paint without edit layers")

	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	select(quads, 126)
	select(mode, 2)
	apply.pressed.emit()
	var resized := terrain.get_paint_target_image(key)
	check(resized.get_width() == 2 * (size.x - 1) + 1, "Resample doubles the packed paint sampling along each component")
	check_packed_resize_samples(resized, [1, 0, 0, 3], "Standalone paint")
	if not check(history.undo() and terrain.get_paint_target_image(key).get_data() == lower, "Undo restores exact source paint bytes"):
		return

	if not check(terrain.enable_height_edit_layers(), "Enable ordered paint data before resizing"):
		return
	var base := terrain.get_active_height_edit_layer()
	var upper := terrain.add_height_edit_layer("Upper Paint")
	var raised := PackedByteArray()
	raised.resize(size.x * size.y)
	raised[0] = 5
	raised[1] = 2
	raised[size.x] = 4
	check(upper > base and terrain.set_paint_edit_layer_alpha(upper, 0.5), "Set the upper paint contribution to one half")
	terrain.select_height_edit_layer(upper)
	check(terrain.set_paint_target_image(key, Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, raised)), "Author descending byte edges on the upper paint layer")
	apply.pressed.emit()
	check_packed_resize_samples(terrain.get_active_paint_target_image(key), [3, 2, 4, 2], "Upper authored layer")
	check(is_equal_approx(terrain.get_paint_edit_layer_alpha(upper), 0.5), "Resample preserves the ordered layer's paint alpha")
	terrain.select_height_edit_layer(base)
	check_packed_resize_samples(terrain.get_active_paint_target_image(key), [1, 0, 0, 3], "Lower authored layer")


func check_packed_resize_samples(image: Image, expected: Array[int], label: String) -> void:
	var width := image.get_width()
	var data := image.get_data()
	var readback: Array[int] = [data[1], data[width + 1], data[width], data[2]]
	check(readback == expected, "%s truncates each interpolation in byte space, expected %s, got %s" % [label, expected, readback])


func test_resize_sparsely_merged_components() -> void:
	var gui := EditorInterface.get_base_control()
	var quads := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	if not check(quads != null and apply != null and mode != null, "Find Resize controls for a sparse component merge"):
		return
	var size := grid_size()
	var stale := Vector2i(147, 21)
	var real_cut := Vector2i(91, 170)
	var old_heights := terrain.get_heights()
	old_heights.fill(4.0)
	var old_weights := PackedByteArray()
	old_weights.resize(old_heights.size())
	for z in range(1, 63):
		for x in range(127, 189):
			var at := z * size.x + x
			old_heights[at] = 100.0
			old_weights[at] = 200
	terrain.set_heights(old_heights)
	check(terrain.enable_height_edit_layers(), "Keep base height and weight authoring in the ordered stack")
	var map := Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, old_weights)
	check(terrain.set_paint_target_image(&"layer_1", map), "Store a different byte value in the component that will be deleted")
	terrain.apply_height_visibility_brush(terrain.to_global(Vector3(real_cut.x, 4, real_cut.y)), 3.0, true)
	check(terrain.is_height_quad_hidden(real_cut), "The live source contains a genuine painted Visibility cut")
	var removed: Array[Vector2i] = [Vector2i.ZERO, Vector2i(1, 0), Vector2i(0, 1), Vector2i.ONE, Vector2i(2, 0)]
	terrain.set_inactive_terrain_components(removed)
	check(not terrain.has_terrain_component(Vector2i(2, 0)) and not terrain.get_height_visibility().has(Vector2i(2, 0)),
			"The deleted source data is separate from painted Visibility")

	select(quads, 126)
	select(mode, 0)
	apply.pressed.emit()
	check(terrain.cell_count == Vector2i(2, 2) and not terrain.has_terrain_component(Vector2i.ZERO),
			"An output component with no live overlap remains deleted")
	check(terrain.has_terrain_component(Vector2i(1, 0)) and not terrain.is_height_quad_hidden(stale),
			"A partially covered output component fills the missing area without a synthetic cut")
	check(is_equal_approx(height(stale.x, stale.y), 4.0), "The merged height reads the constant live border instead of the deleted height")
	var resized_paint := terrain.get_paint_target_image(&"layer_1").get_data()
	check(resized_paint[stale.y * grid_size().x + stale.x] == 0, "The merged weight reads the live border instead of the deleted weight")
	check(terrain.is_height_quad_hidden(real_cut), "The existing painted cut persists after the merge")

	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and terrain.cell_count == Vector2i(4, 4) and terrain.get_inactive_terrain_components().size() == removed.size(),
			"Undo restores the original component topology")
	check(terrain.get_heights() == old_heights and terrain.get_paint_target_image(&"layer_1").get_data() == old_weights,
			"Undo restores the original height and paint data exactly")
	check(history.redo() and not terrain.has_terrain_component(Vector2i.ZERO) and not terrain.is_height_quad_hidden(stale) and terrain.is_height_quad_hidden(real_cut),
			"Redo restores the filled partial overlap, the wholly absent component and the live painted cut")


func test_streaming_resize_restriction() -> void:
	var world := StreamingWorld.new()
	world.name = "StreamingWorld"
	world.cell_size = terrain.cell_size
	EditorInterface.get_edited_scene_root().add_child(world)
	terrain.reparent(world)
	EditorInterface.get_selection().clear()
	await frames(2)
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	await frames(3)
	var gui := EditorInterface.get_base_control()
	var resize := gui.find_child("TerrainResizeApply", true, false) as Button
	var desc := gui.find_child("TerrainResizeDescription", true, false) as Label
	check(resize != null and resize.disabled and desc != null and desc.text.contains("standalone"), "Streaming landscape conversion is disabled while map transfer remains available")
	var loaded := gui.find_child("TerrainMapLoadedOnly", true, false) as CheckBox
	if not check(loaded != null and loaded.visible, "Streamed terrain exposes the loaded-components transfer scope"):
		return
	terrain.set_cell_preview_visible(Vector2i(1, 0), false)
	terrain.set_cell_preview_visible(Vector2i(0, 0), true)
	select(target, 0)
	select(fit, 2)
	loaded.button_pressed = true
	var outside_x := terrain.get_height_segments_per_cell() + 10
	var outside_height := height(outside_x, 10)
	write_raw("res://loaded-height.raw", Vector2i(2, 2), 16, [34048, 34048, 34048, 34048])
	send_file("res://loaded-height.raw", true)
	check(is_equal_approx(height(10, 10), 10.0) and is_equal_approx(height(outside_x, 10), outside_height), "Loaded-only import modifies the loaded component and keeps the unloaded interior")
	select(files, 1)
	send_file("res://loaded-export.r16", false)
	check(FileAccess.file_exists("res://loaded-export_x0_y0.r16") and not FileAccess.file_exists("res://loaded-export_x1_y0.r16"), "Loaded-only export writes only loaded components")
	select(files, 0)
	loaded.button_pressed = false


func test_edit_layer_height_import() -> void:
	if not check(terrain.enable_height_edit_layers(), "Enable the raw height edit layer stack for Manage import"):
		return
	var base := terrain.get_active_height_edit_layer()
	var upper := terrain.add_height_edit_layer("Imported Elevation")
	if not check(upper > base and terrain.set_height_edit_layer_alpha(upper, 0.5), "Select a half-alpha additive height layer"):
		return
	var initial := terrain.get_heights()
	var initial_height := height(10, 10)
	var segments := terrain.get_height_segments_per_cell()
	var unloaded_x := segments + 10
	var unloaded_height := height(unloaded_x, 10)
	var loaded := EditorInterface.get_base_control().find_child("TerrainMapLoadedOnly", true, false) as CheckBox
	if not check(loaded != null and loaded.visible, "The edit-layer import uses the existing loaded-component scope"):
		return
	loaded.button_pressed = true
	select(target, 0)
	select(fit, 2)
	write_raw("res://raw-edit-layer.r16", Vector2i(2, 2), 16, [33280, 33280, 33280, 33280])
	send_file("res://raw-edit-layer.r16", true)
	check(is_equal_approx(height(10, 10), initial_height + 2.0), "Import writes raw +4 m to the selected layer before its half alpha is applied")
	check(is_equal_approx(height(unloaded_x, 10), unloaded_height), "Raw height import preserves the unloaded component interior")
	check(terrain.get_height_edit_layer_input(upper) == initial and terrain.get_height_segments_per_cell() == segments,
			"Import leaves lower height data and the authored sample lattice intact")
	var result := terrain.get_heights()
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	terrain.select_height_edit_layer(base)
	check(history.undo() and terrain.get_heights() == initial and terrain.get_active_height_edit_layer() == base
			and terrain.get_height_edit_layer_input(upper) == initial,
			"Undo targets the imported layer even after another edit layer is selected")
	check(history.redo() and terrain.get_heights() == result and terrain.get_active_height_edit_layer() == base
			and terrain.get_height_edit_layer_input(upper) == initial,
			"Redo restores the exact imported raw patch without changing the current layer")
	terrain.set_height_edit_layer_alpha(upper, 0.0)
	check(terrain.get_heights() == initial, "Muting the imported layer restores the full original surface")
	terrain.set_height_edit_layer_alpha(upper, 1.0)
	check(is_equal_approx(height(10, 10), initial_height + 4.0), "Recomposition retains the full four-metre raw import")
	terrain.select_height_edit_layer(upper)
	terrain.set_height_edit_layer_locked(upper, true)
	write_raw("res://locked-edit-layer.r16", Vector2i(2, 2), 16, [33536, 33536, 33536, 33536])
	send_file("res://locked-edit-layer.r16", true)
	check(is_equal_approx(height(10, 10), initial_height + 4.0) and map_status.text.contains("editable height layer"),
			"A locked height edit layer blocks the import without changing existing samples")
	loaded.button_pressed = false
	var raw_export := EditorInterface.get_base_control().find_child("TerrainMapExportEditLayer", true, false) as CheckBox
	if not check(raw_export != null and raw_export.visible, "Height export uses the shared edit-layer scope control"):
		return
	var source_sample := (grid_size().x * 10 + 10) * 2
	for raw in [true, false]:
		raw_export.button_pressed = raw
		var path := "res://edit-height-raw.r16" if raw else "res://edit-height-composite.r16"
		send_file(path, false)
		var map := FileAccess.open(path, FileAccess.READ)
		if map:
			map.seek(source_sample)
		var expected := 32768 + roundi((4.0 if raw else initial_height + 4.0) * 128.0)
		check(map != null and map.get_16() == expected, "Height export writes a raw edit-layer sample" if raw else "Height export writes the composed sample")
	raw_export.button_pressed = true


func choose_map_key(key: StringName) -> bool:
	for row in target.item_count:
		var metadata: Variant = target.get_item_metadata(row)
		if metadata is StringName and metadata == key:
			target.select(row)
			target.item_selected.emit(row)
			return true
	return false


func test_named_weightmap_io() -> void:
	var key := &"river_silt"
	var peer := &"river_stone"
	terrain.set_paint_target_material(key, LegacySpecularMaterial3D.new())
	terrain.set_paint_target_material(peer, LegacySpecularMaterial3D.new())
	if not check(choose_map_key(key), "The Manage map picker lists an authored named paint target by its key"):
		return
	terrain.set_paint_target_material(&"prairie_clay", LegacySpecularMaterial3D.new())
	check(StringName(target.get_selected_metadata()) == key, "Changing the target list preserves the selected stable key")
	var base := int(terrain.get_height_edit_layers()[0]["id"])
	terrain.select_height_edit_layer(base)
	var extent := grid_size()
	var bytes := PackedByteArray()
	bytes.resize(extent.x * extent.y)
	bytes.fill(41)
	check(terrain.set_paint_target_image(key, Image.create_from_data(extent.x, extent.y, false, Image.FORMAT_L8, bytes)),
			"Seed a different source weight on the lower edit layer")
	var upper := terrain.add_height_edit_layer("Imported Silt")
	if not check(upper > base and terrain.set_paint_edit_layer_alpha(upper, 0.5), "Select a named-paint edit layer with half opacity"):
		return
	bytes.fill(73)
	check(terrain.set_paint_target_image(peer, Image.create_from_data(extent.x, extent.y, false, Image.FORMAT_L8, bytes)),
			"Seed a second target in the same raw edit layer")
	var controls := EditorInterface.get_base_control()
	var loaded := controls.find_child("TerrainMapLoadedOnly", true, false) as CheckBox
	var raw_export := controls.find_child("TerrainMapExportEditLayer", true, false) as CheckBox
	if not check(loaded != null and raw_export != null and raw_export.visible and raw_export.button_pressed,
			"Manage defaults to exporting the selected edit layer"):
		return
	loaded.button_pressed = true
	select(fit, 2)
	write_raw("res://river-silt-input.r8", Vector2i(2, 2), 8, [191, 191, 191, 191])
	send_file("res://river-silt-input.r8", true)
	var written := terrain.get_active_paint_target_image(key).get_data()
	var lower := terrain.get_paint_edit_layer_input(upper, key).get_data()
	var reference := terrain.get_active_paint_target_image(peer).get_data()
	var sample := extent.x * 10 + 10
	var border := extent.x * 10 + terrain.get_height_segments_per_cell()
	var unloaded := border + 10
	check(map_status.text.begins_with("Imported") and written[sample] == 191 and written[border] == 191 and written[unloaded] == 0,
			"Named R8 import writes loaded raw coverage and preserves the unloaded component")
	check(lower[sample] == 41 and reference[sample] == 73, "Named import preserves the lower layer and peer paint target")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	terrain.select_height_edit_layer(base)
	check(history.undo() and terrain.get_active_height_edit_layer() == base and terrain.get_active_paint_target_image(key).get_data()[sample] == 41,
			"Undo preserves the newly selected lower layer")
	terrain.select_height_edit_layer(upper)
	check(terrain.get_active_paint_target_image(key).get_data()[sample] == 0, "Undo removes the imported bytes from their original raw layer")
	terrain.select_height_edit_layer(base)
	check(history.redo() and terrain.get_active_height_edit_layer() == base, "Redo keeps the active selection stable")
	terrain.select_height_edit_layer(upper)
	check(terrain.get_active_paint_target_image(key).get_data() == written and terrain.get_active_paint_target_image(peer).get_data() == reference,
			"Redo restores the exact imported map without changing peer weights")
	loaded.button_pressed = false
	send_file("res://river-silt-raw.r8", false)
	check(FileAccess.get_file_as_bytes("res://river-silt-raw.r8") == written, "Raw R8 export reproduces every selected edit-layer byte")
	var blended := terrain.get_paint_target_image(key).get_data()
	raw_export.button_pressed = false
	send_file("res://river-silt-blended.r8", false)
	check(written != blended and FileAccess.get_file_as_bytes("res://river-silt-blended.r8") == blended,
			"Disabling selected-layer export writes the blended named target")
	terrain.set_paint_target_blend_mode(key, 1)
	terrain.set_paint_target_blend_mode(peer, 1)
	var peer_blended := terrain.get_paint_target_image(peer).get_data()
	var legacy_expected := roundi(255.0 * blended[sample] / (blended[sample] + peer_blended[sample]))
	send_file("res://river-silt-normalized.r8", false)
	var normalized := FileAccess.get_file_as_bytes("res://river-silt-normalized.r8")
	check(normalized.size() == written.size() and normalized[sample] == legacy_expected,
			"Blended R8 export includes final legacy target normalization")
	raw_export.button_pressed = true
	import_button.pressed.emit()
	import_dialog.hide()
	terrain.select_height_edit_layer(base)
	import_dialog.file_selected.emit(ProjectSettings.globalize_path("res://river-silt-input.r8"))
	check(map_status.text.contains("edit layer changed") and terrain.get_active_paint_target_image(key).get_data()[sample] == 41,
			"A file dialog opened for one layer cannot write to another after selection changes")
	terrain.select_height_edit_layer(upper)
	terrain.set_height_edit_layer_locked(upper, true)
	send_file("res://river-silt-input.r8", true)
	check(map_status.text.contains("editable paint layer") and terrain.get_active_paint_target_image(key).get_data() == written,
			"A locked named paint edit layer rejects import")


func test_visibility_map_io() -> void:
	terrain.set_paint_target_material(&"visibility", LegacySpecularMaterial3D.new())
	check(choose_map_key(&"visibility") and target.text == "Visibility Weight", "The named paint target remains separate from the actual Visibility mask")
	var visibility_row := -1
	for row in target.item_count:
		if target.get_item_metadata(row) is int and target.get_item_text(row) == "Visibility":
			visibility_row = row
			break
	if not check(visibility_row >= 0, "Manage lists the stock Visibility target beside the other map types"):
		return
	target.select(visibility_row)
	target.item_selected.emit(visibility_row)
	check(not scale_z.visible, "Visibility maps use the 8-bit path with no height scaling")
	var controls := EditorInterface.get_base_control()
	var loaded := controls.find_child("TerrainMapLoadedOnly", true, false) as CheckBox
	var raw_export := controls.find_child("TerrainMapExportEditLayer", true, false) as CheckBox
	if not check(loaded != null and raw_export != null, "Find the existing component and layer scopes for Visibility transfer"):
		return
	var base := int(terrain.get_height_edit_layers()[0]["id"])
	terrain.select_height_edit_layer(base)
	var extent := grid_size()
	var pitch := terrain.get_height_segments_per_cell()
	var edited := Vector2i(10, 10)
	var retained := Vector2i(24, 24)
	var heights := terrain.get_heights()
	var legacy := terrain.get_height_visibility()
	var bits: PackedByteArray = legacy.get(Vector2i.ZERO, PackedByteArray())
	bits.resize(512)
	for point in [edited, retained]:
		var old := Vector2i(Vector2(point) * 64.0 / pitch)
		var index := old.y * 64 + old.x
		bits[index >> 3] |= 1 << (index & 7)
	legacy[Vector2i.ZERO] = bits
	terrain.set_height_visibility(legacy)
	loaded.button_pressed = false
	raw_export.button_pressed = true
	send_file("res://visibility-legacy.r8", false)
	var legacy_export := FileAccess.get_file_as_bytes("res://visibility-legacy.r8")
	var sample := edited.y * extent.x + edited.x
	var other := retained.y * extent.x + retained.x
	check(legacy_export.size() == extent.x * extent.y and legacy_export[sample] == 255 and legacy_export[other] == 255,
			"Visibility export includes older quad masks on the base layer")
	select(fit, 0)
	offset_x.value = edited.x
	offset_z.value = edited.y
	write_raw("res://visibility-clear.r8", Vector2i(1, 1), 8, [0])
	send_file("res://visibility-clear.r8", true)
	check(not terrain.is_height_quad_hidden(edited) and terrain.is_height_quad_hidden(retained), "A zero sample clears the old hole and keeps other legacy bits")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	check(history.undo() and terrain.get_height_visibility() == legacy and terrain.is_height_quad_hidden(edited),
			"Undo restores the exact original legacy mask")
	check(history.redo() and not terrain.is_height_quad_hidden(edited) and terrain.is_height_quad_hidden(retained),
			"Redo keeps the unrelated older holes")
	write_raw("res://visibility-lower.r8", Vector2i(1, 1), 8, [84])
	send_file("res://visibility-lower.r8", true)
	check(not terrain.is_height_quad_hidden(edited), "A low imported Visibility value preserves the solid surface")
	var upper := terrain.add_height_edit_layer("Imported Visibility")
	if not check(upper > base, "Select a separate raw Visibility edit layer"):
		return
	var before := terrain.get_visibility_edit_layer_state()
	loaded.button_pressed = true
	select(fit, 2)
	write_raw("res://visibility-upper.r8", Vector2i(2, 2), 8, [191, 191, 191, 191])
	send_file("res://visibility-upper.r8", true)
	var after := terrain.get_visibility_edit_layer_state()
	check(after != before and terrain.is_height_quad_hidden(edited) and terrain.get_heights() == heights,
			"Visibility import edits geometry masking without altering height samples")
	check(after.get("layers", {}).get(base) == before.get("layers", {}).get(base), "The upper Visibility import preserves lower authored bytes")
	terrain.select_height_edit_layer(base)
	check(history.undo() and terrain.get_visibility_edit_layer_state() == before and terrain.get_active_height_edit_layer() == base,
			"Undo restores the original mask state without changing the current edit layer")
	check(history.redo() and terrain.get_visibility_edit_layer_state() == after and terrain.get_active_height_edit_layer() == base,
			"Redo restores the original imported layer after switching selection")
	terrain.select_height_edit_layer(upper)
	loaded.button_pressed = false
	send_file("res://visibility-raw.r8", false)
	var raw := FileAccess.get_file_as_bytes("res://visibility-raw.r8")
	var edge := edited.y * extent.x + pitch
	check(raw.size() == extent.x * extent.y and raw[sample] == 191 and raw[edge] == 191 and raw[edge + 10] == 0,
			"Raw export preserves imported byte values and the loaded-only boundary")
	raw_export.button_pressed = false
	send_file("res://visibility-composite.png", false)
	var composite := Image.load_from_file("res://visibility-composite.png")
	check(composite != null and composite.get_format() == Image.FORMAT_L8 and composite.get_data()[sample] == 255,
			"Composite Visibility PNG includes lower authored mask coverage")
	raw_export.button_pressed = true
	terrain.set_height_edit_layer_locked(upper, true)
	send_file("res://visibility-clear.r8", true)
	check(map_status.text.contains("editable Visibility layer") and terrain.get_visibility_edit_layer_state() == after,
			"A locked Visibility layer blocks map import")


func batch_map_row(rows: VBoxContainer, key: Variant) -> HBoxContainer:
	for row in rows.get_children():
		var metadata: Variant = row.get_meta("map_target", null)
		if typeof(metadata) == typeof(key) and metadata == key:
			return row as HBoxContainer
	return null


func set_batch_map_file(row: HBoxContainer, file: String, enabled: bool = true) -> void:
	var field := row.get_node("Path") as LineEdit
	field.text = file
	field.text_changed.emit(file)
	(row.get_node("Enabled") as CheckBox).button_pressed = enabled


func test_batch_map_io() -> void:
	var silt := &"batch_silt"
	var gravel := &"batch_gravel"
	terrain.set_paint_target_material(silt, LegacySpecularMaterial3D.new())
	terrain.set_paint_target_material(gravel, LegacySpecularMaterial3D.new())
	var layer := terrain.add_height_edit_layer("Batch Maps")
	var base := int(terrain.get_height_edit_layers()[0]["id"])
	var controls := EditorInterface.get_base_control()
	var open := controls.find_child("TerrainMapBatchOpen", true, false) as Button
	var dialog := controls.find_child("TerrainMapBatchDialog", true, false) as AcceptDialog
	var files_box := controls.find_child("TerrainMapBatchRows", true, false) as VBoxContainer
	var mode := controls.find_child("TerrainMapBatchMode", true, false) as OptionButton
	var apply := controls.find_child("TerrainMapBatchApply", true, false) as Button
	var status := controls.find_child("TerrainMapBatchStatus", true, false) as Label
	var overwrite := controls.find_child("TerrainMapBatchOverwrite", true, false) as ConfirmationDialog
	var loaded := controls.find_child("TerrainMapLoadedOnly", true, false) as CheckBox
	if not check(layer > base and open != null and dialog != null and files_box != null and mode != null and apply != null and status != null and overwrite != null and loaded != null,
			"Find the native batch transfer controls with a new raw edit layer selected"):
		return
	loaded.button_pressed = true
	select(files, 0)
	select(fit, 2)
	open.pressed.emit()
	var visibility_key: Variant = null
	for row in target.item_count:
		var key: Variant = target.get_item_metadata(row)
		if key is int:
			visibility_key = key
	var height_row := batch_map_row(files_box, &"")
	var visibility_row := batch_map_row(files_box, visibility_key)
	var silt_row := batch_map_row(files_box, silt)
	var gravel_row := batch_map_row(files_box, gravel)
	if not check(height_row != null and visibility_row != null and silt_row != null and gravel_row != null and apply.disabled,
			"The batch lists independent Heightmap, Visibility and named weight rows"):
		return
	set_batch_map_file(height_row, "")
	check(apply.disabled, "A checked row requires a path before transfer can run")
	write_raw("res://batch-height-source.r16", Vector2i(2, 2), 16, [33408, 33408, 33408, 33408])
	write_raw("res://batch-visibility-source.r8", Vector2i(2, 2), 8, [210, 210, 210, 210])
	write_raw("res://batch-silt-source.r8", Vector2i(2, 2), 8, [61, 61, 61, 61])
	write_raw("res://batch-wrong-size.r8", Vector2i(3, 2), 8, [172, 172, 172, 172, 172, 172])
	set_batch_map_file(height_row, "res://batch-height-source.r16")
	set_batch_map_file(visibility_row, "res://batch-visibility-source.r8")
	set_batch_map_file(silt_row, "res://batch-silt-source.r8")
	set_batch_map_file(gravel_row, "res://batch-wrong-size.r8")
	var baseline := terrain.get_heights()
	var old_visibility := terrain.get_visibility_edit_layer_state()
	var old_paint := terrain.get_paint_weights()
	dialog.confirmed.emit()
	check(status.text.contains("same source dimensions") and terrain.get_heights() == baseline and terrain.get_paint_weights() == old_paint
			and terrain.get_visibility_edit_layer_state() == old_visibility, "A mismatched final row leaves every map unchanged")
	set_batch_map_file(gravel_row, "res://deliberately-missing-map.r8")
	dialog.confirmed.emit()
	check(status.text.contains("Batch Gravel Weight") and terrain.get_heights() == baseline and terrain.get_paint_weights() == old_paint
			and terrain.get_visibility_edit_layer_state() == old_visibility, "A missing file is diagnosed before any input is committed")
	write_raw("res://batch-gravel-source.r8", Vector2i(2, 2), 8, [172, 172, 172, 172])
	set_batch_map_file(gravel_row, "res://batch-gravel-source.r8")
	var extent := grid_size()
	var pitch := terrain.get_height_segments_per_cell()
	var sample := 10 * extent.x + 10
	var outside := 10 * extent.x + pitch + 10
	dialog.confirmed.emit()
	var final_heights := terrain.get_heights()
	var final_visibility := terrain.get_visibility_edit_layer_state()
	var final_paint := terrain.get_paint_weights()
	var silt_pixels := terrain.get_active_paint_target_image(silt).get_data()
	var gravel_pixels := terrain.get_active_paint_target_image(gravel).get_data()
	check(status.text == "Imported 4 maps." and is_equal_approx(final_heights[sample], baseline[sample] + 5.0)
			and final_heights[outside] == baseline[outside] and final_visibility != old_visibility
			and silt_pixels[sample] == 61 and gravel_pixels[sample] == 172 and silt_pixels[outside] == 0,
			"A single import applies all four targets to the loaded portion of the selected raw layer")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	terrain.select_height_edit_layer(base)
	check(history.undo() and terrain.get_heights() == final_heights and terrain.get_visibility_edit_layer_state() == final_visibility
			and terrain.get_active_height_edit_layer() == base, "Undo first affects the final weight row and keeps the current layer")
	terrain.select_height_edit_layer(layer)
	check(terrain.get_active_paint_target_image(gravel).get_data()[sample] == 0 and terrain.get_active_paint_target_image(silt).get_data()[sample] == 61,
			"Undo history is separated by target as in Unreal")
	check(history.undo() and terrain.get_paint_weights() == old_paint, "A second undo restores the preceding paint row")
	check(history.undo() and terrain.get_visibility_edit_layer_state() == old_visibility, "A third undo restores Visibility")
	check(history.undo() and terrain.get_heights() == baseline, "The final undo restores Heightmap last")
	for _row in 4:
		history.redo()
	check(terrain.get_heights() == final_heights and terrain.get_visibility_edit_layer_state() == final_visibility and terrain.get_paint_weights() == final_paint,
			"Redo restores every imported target exactly")
	loaded.button_pressed = false
	select(mode, 1)
	check((height_row.get_node("Path") as LineEdit).text.is_empty() and (height_row.get_node("Enabled") as CheckBox).button_pressed,
			"The export mode keeps checked targets and maintains separate file paths")
	set_batch_map_file(height_row, "res://batch-collision.r16")
	set_batch_map_file(silt_row, "res://batch-collision.r8")
	set_batch_map_file(visibility_row, "res://batch-visibility-export.r8")
	set_batch_map_file(gravel_row, "res://batch-gravel-export.r8")
	dialog.confirmed.emit()
	check(status.text.contains("conflicts") and not FileAccess.file_exists("res://batch-collision.r16")
			and not FileAccess.file_exists("res://batch-visibility-export.r8"), "A RAW metadata collision leaves the entire export untouched")
	set_batch_map_file(height_row, "res://batch-height-export.r16")
	set_batch_map_file(silt_row, "res://batch-silt-export.r8")
	write_raw("res://batch-height-export.r16", Vector2i(1, 1), 16, [32768])
	var old_file := FileAccess.get_file_as_bytes("res://batch-height-export.r16")
	dialog.confirmed.emit()
	check(overwrite.visible and FileAccess.get_file_as_bytes("res://batch-height-export.r16") == old_file
			and not FileAccess.file_exists("res://batch-silt-export.r8"), "Existing batch files require confirmation before any destination changes")
	overwrite.confirmed.emit()
	overwrite.hide()
	var raw_height := FileAccess.open("res://batch-height-export.r16", FileAccess.READ)
	var raw_visibility := FileAccess.get_file_as_bytes("res://batch-visibility-export.r8")
	check(status.text == "Exported 4 maps." and raw_height != null and raw_height.get_16() == 33408
			and raw_visibility.size() == extent.x * extent.y and raw_visibility[sample] == 210,
			"Confirmed export transfers raw Heightmap and Visibility")
	check(FileAccess.get_file_as_bytes("res://batch-silt-export.r8") == silt_pixels
			and FileAccess.get_file_as_bytes("res://batch-gravel-export.r8") == gravel_pixels,
			"Batch export writes byte-exact named weight maps")
	check(Array(DirAccess.get_directories_at("res://")).all(func(path: String) -> bool: return not path.begins_with(".crimson-map-batch-")),
			"Successful and rejected exports clean up their staging directories")
	select(mode, 0)
	check((gravel_row.get_node("Path") as LineEdit).text == "res://batch-gravel-source.r8", "Changing direction restores the independent import file paths")
	select(files, 1)
	loaded.button_pressed = true
	set_batch_map_file(height_row, "res://batch-height-source.r16", false)
	set_batch_map_file(visibility_row, "res://batch-visibility-source.r8", false)
	write_raw("res://batch-silt-tile_x0_y0.r8", Vector2i(2, 2), 8, [113, 113, 113, 113])
	write_raw("res://batch-gravel-tile_x0_y0.r8", Vector2i(3, 2), 8, [199, 199, 199, 199, 199, 199])
	set_batch_map_file(silt_row, "res://batch-silt-tile_x0_y0.r8")
	set_batch_map_file(gravel_row, "res://batch-gravel-tile_x0_y0.r8")
	dialog.confirmed.emit()
	check(status.text == "Imported 2 maps." and terrain.get_active_paint_target_image(silt).get_data()[sample] == 113
			and terrain.get_active_paint_target_image(gravel).get_data()[sample] == 199,
			"Tiled batch sources can differ in dimensions when no heightmap is selected")
	select(mode, 1)
	set_batch_map_file(silt_row, "res://batch-tiled-silt-export.r8")
	set_batch_map_file(gravel_row, "res://batch-tiled-gravel-export.r8")
	dialog.confirmed.emit()
	var tile := FileAccess.get_file_as_bytes("res://batch-tiled-silt-export_x0_y0.r8")
	check(status.text == "Exported 2 maps." and tile.size() == pitch * pitch and tile[10 * pitch + 10] == 113
			and FileAccess.file_exists("res://batch-tiled-gravel-export_x0_y0.r8")
			and not FileAccess.file_exists("res://batch-tiled-gravel-export_x1_y0.r8"),
			"Tiled batch export writes both map files only for the loaded component")
	select(files, 0)
	loaded.button_pressed = false
	dialog.hide()


func test_new_landscape_import() -> void:
	var stage := EditorInterface.get_edited_scene_root()
	var imported := CrimsonTerrain.new()
	imported.name = "ImportedTerrain"
	imported.storage_path = "res://creation-import"
	stage.add_child(imported)
	imported.owner = stage
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(imported)
	EditorInterface.edit_node(imported)
	await frames(5)
	var gui := EditorInterface.get_base_control()
	var source := gui.find_child("TerrainCreationSource", true, false) as OptionButton
	var browse := gui.find_child("TerrainNewChooseHeightmap", true, false) as Button
	var dialog := gui.find_child("TerrainNewHeightmapDialog", true, false) as FileDialog
	var create := gui.find_child("CreateTerrain", true, false) as Button
	var section := gui.find_child("TerrainSectionSize", true, false) as OptionButton
	var components_x := gui.find_child("TerrainCellsX", true, false) as SpinBox
	var components_z := gui.find_child("TerrainCellsZ", true, false) as SpinBox
	var new_flip := gui.find_child("TerrainNewFlipRows", true, false) as CheckBox
	if not check(source != null and browse != null and dialog != null and create != null and section != null and components_x != null and components_z != null, "Find the New Landscape import tools"):
		return
	select(source, 1)
	check(new_flip != null and not new_flip.is_visible_in_tree(), "New Landscape hides the tile row flip for single files")
	flip.button_pressed = true
	check(create.disabled, "New Landscape import requires a valid file")
	var height_samples: Array[int] = []
	height_samples.resize(64 * 64)
	height_samples.fill(34304)
	height_samples[height_samples.size() - 1] = 32769
	write_raw("res://new-landscape.r16", Vector2i(64, 64), 16, height_samples)
	browse.pressed.emit()
	dialog.file_selected.emit(ProjectSettings.globalize_path("res://new-landscape.r16"))
	dialog.hide()
	check(not create.disabled and section.get_selected_id() == 63 and components_x.value == 1 and components_z.value == 1, "Fit To Data chooses the exact 63-quad landscape component")
	create.pressed.emit()
	if not check(imported.has_terrain(), "Create imports the file directly into a new standalone Landscape"):
		return
	var samples := imported.get_heights()
	check(samples.size() == 64 * 64 and is_equal_approx(samples[0], 12.0) and is_equal_approx(samples[samples.size() - 1], 1.0 / 128.0), "Single-file New Landscape preserves the original orientation and low-bit detail")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(imported))
	check(history.undo() and not imported.has_terrain(), "Undo removes the imported heightfield")
	check(history.redo() and imported.has_terrain() and imported.get_heights() == samples, "Redo recreates the same imported samples")
	if not history.undo():
		return
	await frames(3)
	var tiled := gui.find_child("TerrainNewTiledHeightmap", true, false) as CheckBox
	if not check(tiled != null, "New Landscape can assemble a tiled source before fitting"):
		return
	tiled.button_pressed = true
	check(new_flip != null and new_flip.is_visible_in_tree() and new_flip.button_pressed, "Tiled New Landscape shows the shared Manage orientation setting")
	var tile_samples: Array[int] = []
	tile_samples.resize(32 * 64)
	tile_samples.fill(33024)
	write_raw("res://new-grid_x0_y0.r16", Vector2i(32, 64), 16, tile_samples)
	tile_samples.fill(33536)
	write_raw("res://new-grid_x1_y0.r16", Vector2i(32, 64), 16, tile_samples)
	browse.pressed.emit()
	dialog.hide()
	dialog.file_selected.emit(ProjectSettings.globalize_path("res://new-grid_x0_y0.r16"))
	check(not create.disabled and section.get_selected_id() == 63, "Fit To Data uses the complete stitched source extent")
	create.pressed.emit()
	var stitched := imported.get_heights()
	check(stitched.size() == 64 * 64 and is_equal_approx(stitched[31], 2.0) and is_equal_approx(stitched[32], 6.0), "Tiled New Landscape preserves samples across its file boundary")
	if new_flip == null or not check(history.undo(), "Undo restores New Landscape source editing after tiled import"):
		return
	await frames(3)
	new_flip.button_pressed = false
	tile_samples.fill(33024)
	for x in 64:
		tile_samples[31 * 64 + x] = 33152
	write_raw("res://new-vertical_x0_y0.r16", Vector2i(64, 32), 16, tile_samples)
	tile_samples.fill(33408)
	for x in 64:
		tile_samples[31 * 64 + x] = 33920
	write_raw("res://new-vertical_x0_y1.r16", Vector2i(64, 32), 16, tile_samples)
	browse.pressed.emit()
	dialog.hide()
	dialog.file_selected.emit(ProjectSettings.globalize_path("res://new-vertical_x0_y1.r16"))
	new_flip.button_pressed = true
	check(flip.button_pressed and not create.disabled, "Changing New Landscape's orientation updates Manage and reloads the selected source")
	create.pressed.emit()
	var flipped := imported.get_heights()
	check(flipped.size() == 64 * 64 and [flipped[0], flipped[31 * 64], flipped[32 * 64], flipped[63 * 64]] == [3.0, 2.0, 9.0, 5.0],
			"New Landscape reverses the rows inside each file and keeps the original tile positions")
	if not check(history.undo(), "Undo returns to the flipped source selection without a file dialog"):
		return
	await frames(3)
	flip.button_pressed = false
	check(not new_flip.button_pressed and not create.disabled, "Changing the shared orientation back reloads the original tile rows")
	create.pressed.emit()
	var original := imported.get_heights()
	check(original.size() == 64 * 64 and [original[0], original[31 * 64], original[32 * 64], original[63 * 64]] == [2.0, 3.0, 5.0, 9.0],
			"Reimporting the selected source after Undo restores the unflipped samples")
