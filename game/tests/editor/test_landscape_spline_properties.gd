extends SceneTree

var checks := 0
var failures := 0
var viewport_input: Control


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	checks += 1
	print("SPLINE_PROPERTIES ", "PASS " if condition else "FAIL ", message)
	if not condition:
		failures += 1
	return condition


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func press_properties(ctrl: bool = false, shift: bool = false) -> void:
	var event := InputEventKey.new()
	event.keycode = KEY_F4
	event.physical_keycode = KEY_F4
	event.pressed = true
	event.ctrl_pressed = ctrl
	event.shift_pressed = shift
	viewport_input.gui_input.emit(event)


func select_nodes(nodes: Array[Node]) -> void:
	var selection := EditorInterface.get_selection()
	selection.clear()
	for node in nodes:
		selection.add_node(node)


func fixture() -> String:
	var folder := "res://.godot/test-fixtures/spline-properties-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	if DirAccess.make_dir_recursive_absolute(folder) != OK:
		return ""
	var scene := Node3D.new()
	root.add_child(scene)
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.storage_path = folder.path_join("terrain")
	terrain.water_enabled = false
	scene.add_child(terrain)
	terrain.owner = scene
	var graph := CrimsonLandscapeSpline.new()
	graph.name = "LandscapeSpline"
	terrain.add_child(graph)
	graph.owner = scene
	for index in 2:
		var point := CrimsonLandscapeSplinePoint.new()
		point.name = "Point%d" % index
		point.position = Vector3(16.0 + 32.0 * index, 0.0, 32.0)
		point.half_width = 4.0 + index
		graph.add_child(point)
		point.owner = scene
	var segment := CrimsonLandscapeSplineSegment.new()
	segment.name = "Segment"
	graph.add_child(segment)
	segment.owner = scene
	segment.start_path = ^"../Point0"
	segment.end_path = ^"../Point1"
	segment.tangent_lengths = Vector2(32.0, -32.0)
	var unrelated := Node3D.new()
	unrelated.name = "Unrelated"
	scene.add_child(unrelated)
	unrelated.owner = scene
	var packed := PackedScene.new()
	var path := folder.path_join("spline.tscn")
	var saved := terrain.create_flat(Vector2i.ONE, 64, 64) and terrain.save_terrain() == OK \
			and packed.pack(scene) == OK and ResourceSaver.save(packed, path) == OK
	scene.free()
	return path if saved else ""


func run() -> void:
	if not Engine.is_editor_hint() or ProjectSettings.get_setting("application/config/name") != "Crimson Landscape Editor Test":
		quit(1)
		return
	await frames(24)
	var path := fixture()
	if not check(not path.is_empty(), "Save an isolated terrain and authored spline"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(path)
	await frames(34)
	var scene := EditorInterface.get_edited_scene_root()
	if not check(scene != null and scene.scene_file_path == path, "Open the spline scene in the native editor"):
		quit(1)
		return
	var terrain := scene.get_node("Terrain") as CrimsonTerrain
	var graph := terrain.get_node("LandscapeSpline") as CrimsonLandscapeSpline
	var first := graph.get_node("Point0") as CrimsonLandscapeSplinePoint
	var second := graph.get_node("Point1") as CrimsonLandscapeSplinePoint
	var segment := graph.get_node("Segment") as CrimsonLandscapeSplineSegment
	var unrelated := scene.get_node("Unrelated")
	select_nodes([terrain])
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(24)
	var edit_button := EditorInterface.get_base_control().find_child("TerrainSplineEdit", true, false) as Button
	var view := EditorInterface.get_editor_viewport_3d(0)
	var container := view.get_parent()
	viewport_input = container.get_parent().get_child(container.get_index() + 1) as Control
	var inspector := EditorInterface.get_inspector()
	var dock_node := inspector.get_parent()
	while dock_node != null and not dock_node is EditorDock:
		dock_node = dock_node.get_parent()
	var inspector_dock := dock_node as EditorDock
	if not check(edit_button != null and viewport_input != null and inspector_dock != null, "Find the native spline tool, viewport, and Inspector"):
		quit(1)
		return
	edit_button.button_pressed = true
	var history_manager := EditorInterface.get_editor_undo_redo()
	var history := history_manager.get_history_undo_redo(history_manager.get_object_history_id(terrain))
	var selection := EditorInterface.get_selection()
	var placeholder := LegacySpecularMaterial3D.new()
	select_nodes([graph])
	await frames(3)
	inspector.edit(placeholder)
	press_properties()
	await frames(3)
	check(inspector.get_edited_object() == placeholder and edit_button.button_pressed,
			"F4 with no selected spline element leaves the Inspector and tool alone")

	select_nodes([first, unrelated])
	await frames(3)
	inspector.edit(placeholder)
	inspector_dock.close()
	await frames(3)
	check(not inspector_dock.is_visible_in_tree(), "Start with the Inspector dock closed")
	var undo_before := history.get_current_action()
	press_properties(true)
	await frames(3)
	check(inspector.get_edited_object() == placeholder and not inspector_dock.is_visible_in_tree(), "Ctrl+F4 is left to Godot")
	inspector.edit(placeholder)
	inspector_dock.close()
	await frames(3)
	press_properties(false, true)
	await frames(3)
	check(inspector.get_edited_object() == placeholder and not inspector_dock.is_visible_in_tree(), "Shift+F4 is left to Godot")
	press_properties()
	await frames(3)
	check(inspector.get_edited_object() == first and inspector_dock.is_visible_in_tree(), "F4 reopens the native Inspector for the selected point")
	check(selection.get_selected_nodes().size() == 2 and selection.get_selected_nodes().has(first) and selection.get_selected_nodes().has(unrelated),
			"Showing selected point properties preserves all viewport selection")

	select_nodes([segment])
	await frames(3)
	inspector.edit(placeholder)
	press_properties()
	await frames(3)
	check(inspector.get_edited_object() == segment and selection.get_selected_nodes() == [segment],
			"F4 shows the selected segment without selecting its endpoints")

	select_nodes([first, second])
	await frames(3)
	inspector.edit(placeholder)
	press_properties()
	await frames(3)
	var selected_points := inspector.get_edited_object()
	if check(selected_points != null and selected_points.is_class("MultiNodeEdit") and selected_points.get("half_width") != null,
			"F4 opens shared point profile properties for two selected points"):
		check(history.get_current_action() == undo_before, "Showing single or multiple spline objects creates no Undo action")
		selected_points.set("half_width", 9.0)
		check(first.half_width == 9.0 and second.half_width == 9.0, "A native Inspector edit applies to both selected points")
		check(history.undo() and first.half_width == 4.0 and second.half_width == 5.0, "One Undo restores both distinct point widths")

	select_nodes([first, segment, unrelated])
	await frames(3)
	inspector.edit(placeholder)
	press_properties()
	await frames(3)
	var mixed := inspector.get_edited_object()
	if check(mixed != null and mixed.is_class("MultiNodeEdit") and mixed.get("raise_terrain") == true,
			"F4 opens common terrain properties for a point and segment"):
		press_properties()
		await frames(3)
		check(inspector.get_edited_object() == mixed, "Repeating F4 reuses the same native Inspector selection")
		mixed.set("raise_terrain", false)
		check(not first.raise_terrain and not segment.raise_terrain and second.raise_terrain,
				"A mixed Inspector edit affects only the selected spline elements")
		check(history.undo() and first.raise_terrain and segment.raise_terrain, "Undo restores the mixed point and segment property")
	check(selection.get_selected_nodes().size() == 3 and selection.get_selected_nodes().has(first)
			and selection.get_selected_nodes().has(segment) and selection.get_selected_nodes().has(unrelated) and edit_button.button_pressed,
			"F4 keeps mixed selection and spline editing active")
	print("LANDSCAPE_SPLINE_PROPERTIES checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)
