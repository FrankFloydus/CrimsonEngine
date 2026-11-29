extends SceneTree

const PROJECT := "Crimson Landscape Editor Test"
const RAW_PATH := "res://relief-preview.r16"
const QUADS := 63

var assertions := 0
var failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(condition: bool, description: String) -> bool:
	assertions += 1
	print("PASS " if condition else "FAIL ", description)
	if not condition:
		failures += 1
	return condition


func _frames(count: int) -> void:
	for frame in count:
		await process_frame


func _height(x: int, z: int) -> float:
	return 48.0 + x + 0.5 * z


func _run() -> void:
	if not Engine.is_editor_hint() or ProjectSettings.get_setting("application/config/name") != PROJECT:
		quit(1)
		return
	await _frames(24)
	var source := FileAccess.open(RAW_PATH, FileAccess.WRITE)
	if not _check(source != null, "Write a 64 by 64 raw heightmap"):
		quit(1)
		return
	for z in QUADS + 1:
		for x in QUADS + 1:
			source.store_16(32768 + roundi(_height(x, z) * 128.0))
	source.close()
	await _test_import_preview(false)
	await _test_import_preview(true)
	print("LANDSCAPE_IMPORT_PREVIEW assertions=%d failures=%d" % [assertions, failures])
	quit(1 if failures else 0)


func _mouse(surface: Control, start: Vector2, end: Vector2) -> void:
	var down := InputEventMouseButton.new()
	down.position = start
	down.button_index = MOUSE_BUTTON_LEFT
	down.button_mask = MOUSE_BUTTON_MASK_LEFT
	down.pressed = true
	surface.gui_input.emit(down)
	var drag := InputEventMouseMotion.new()
	drag.position = end
	drag.relative = end - start
	drag.button_mask = MOUSE_BUTTON_MASK_LEFT
	surface.gui_input.emit(drag)
	var up := InputEventMouseButton.new()
	up.position = end
	up.button_index = MOUSE_BUTTON_LEFT
	up.pressed = false
	surface.gui_input.emit(up)


func _save_blank_scene(path: String, streaming: bool) -> bool:
	var scene: Node3D = StreamingWorld.new() if streaming else Node3D.new()
	scene.name = "ImportReliefTest"
	if streaming:
		var world := scene as StreamingWorld
		world.cell_size = QUADS
		world.world_size = Vector2i(4, 4) * QUADS
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.storage_path = "res://import-preview-assets"
	terrain.sculpt_resolution = QUADS
	if not streaming:
		terrain.position = Vector3(40, 12, 70)
	scene.add_child(terrain)
	terrain.owner = scene
	var packed := PackedScene.new()
	var saved := packed.pack(scene) == OK and ResourceSaver.save(packed, path) == OK
	scene.free()
	return saved


func _test_import_preview(streaming: bool) -> void:
	var context := "matched StreamingWorld" if streaming else "standalone"
	var path := "res://relief-preview-%s.tscn" % ("stream" if streaming else "standalone")
	if not _check(_save_blank_scene(path, streaming), "Save a blank %s scene" % context):
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(27)
	var scene := EditorInterface.get_edited_scene_root()
	var terrain := scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene else null
	if not _check(terrain != null, "Open the %s scene" % context):
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(18)
	var gui := EditorInterface.get_base_control()
	var dock := gui.find_child("TerrainAuthoringDock", true, false) as Control
	var dock_tabs := dock.get_parent() as TabContainer if dock else null
	if dock_tabs:
		dock_tabs.current_tab = dock_tabs.get_tab_idx_from_control(dock)
	var mode := gui.find_child("TerrainCreationSource", true, false) as OptionButton
	var browse := gui.find_child("TerrainNewChooseHeightmap", true, false) as Button
	var dialog := gui.find_child("TerrainNewHeightmapDialog", true, false) as Window
	var match_grid := gui.find_child("TerrainMatchStreamingGrid", true, false) as CheckBox
	var section := gui.find_child("TerrainSectionSize", true, false) as OptionButton
	var sections := gui.find_child("TerrainSectionsPerComponent", true, false) as OptionButton
	var count_x := gui.find_child("TerrainCellsX", true, false) as SpinBox
	var count_z := gui.find_child("TerrainCellsZ", true, false) as SpinBox
	var scale_x := gui.find_child("TerrainHorizontalScale", true, false) as SpinBox
	var scale_z := gui.find_child("TerrainHorizontalScaleZ", true, false) as SpinBox
	var link := gui.find_child("TerrainLinkHorizontalScale", true, false) as CheckBox
	var elevation := gui.find_child("TerrainElevationScale", true, false) as SpinBox
	var create := gui.find_child("CreateTerrain", true, false) as Button
	if not _check(mode and browse and dialog and match_grid and section and sections and count_x and count_z and scale_x and scale_z and link and elevation and create,
		"Find the native import and layout controls for %s" % context):
		return
	match_grid.button_pressed = streaming
	mode.select(mode.get_item_index(1))
	mode.item_selected.emit(mode.selected)
	browse.pressed.emit()
	dialog.emit_signal("file_selected", ProjectSettings.globalize_path(RAW_PATH))
	dialog.hide()
	await _frames(8)
	if not streaming:
		section.select(section.get_item_index(QUADS))
		section.item_selected.emit(section.selected)
		sections.select(sections.get_item_index(1))
		sections.item_selected.emit(sections.selected)
		link.button_pressed = false
		scale_x.value = 150
		scale_z.value = 75
	elevation.value = 200
	count_x.value = 2
	count_z.value = 1
	if not _check(not create.disabled, "Import is ready with a centered height source and enlarged %s layout" % context):
		return
	var viewport := EditorInterface.get_editor_viewport_3d(0)
	var camera := viewport.get_camera_3d()
	var viewport_parent := viewport.get_parent()
	var surface := viewport_parent.get_parent().get_child(viewport_parent.get_index() + 1) as Control
	var target := terrain.global_position + Vector3(40, 100, 50)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 800
	camera.global_position = target + Vector3(80, 500, 420)
	camera.look_at(target)
	var before := terrain.position
	var pitch_x := 63.0 if streaming else 94.5
	var edge_x := pitch_x * 2 if streaming else pitch_x
	var edge_z := 31.5 if streaming else 0.0
	var flat := terrain.to_global(Vector3(edge_x, 0, edge_z))
	var raised := flat + Vector3.UP * (2.0 * _height(QUADS, 0) + 0.5 * QUADS)
	var raised_pixel := camera.unproject_position(raised)
	var flat_pixel := camera.unproject_position(flat)
	if not _check(raised_pixel.distance_to(flat_pixel) > 20.0, "Raised %s handle has distinct screen coordinates" % context):
		return
	if DisplayServer.get_name().to_lower() != "headless" and OS.get_cmdline_user_args().has("--capture-relief"):
		surface.queue_redraw()
		await RenderingServer.frame_post_draw
		var screen := gui.get_viewport().get_texture().get_image()
		if screen and not screen.is_empty():
			screen.save_png("res://import-relief-%s.png" % ("stream" if streaming else "standalone"))
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		camera.size = 800
		camera.global_position = target + Vector3(80, 500, 420)
		camera.look_at(target)
	var delta := Vector3.RIGHT * pitch_x
	_mouse(surface, raised_pixel, camera.unproject_position(raised + delta))
	var expected_center := before if streaming else before + delta * 0.5
	_check(count_x.value == 3 and count_z.value == 1 and terrain.position.is_equal_approx(expected_center),
		"Dragging the elevated %s edge resizes the component grid" % context)
	create.pressed.emit()
	await _frames(10)
	var heights := terrain.get_heights()
	var samples := QUADS * 3 + 1
	if _check(heights.size() == samples * (QUADS + 1) and heights[samples - 1] == _height(QUADS, 0) and heights[0] == _height(0, 0),
		"The %s import uses the same centered edge-clamped samples as its preview" % context):
		var y0 := terrain.to_global(Vector3(QUADS * 3, heights[samples - 1], 0)).y
		var y1 := terrain.to_global(Vector3(QUADS * 3, heights[-1], QUADS)).y
		_check(is_equal_approx((y0 + y1) * 0.5, raised.y), "The %s relief preview height matches the created border" % context)
