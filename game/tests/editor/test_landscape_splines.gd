extends SceneTree

const CELL := 64
const GRID := 3 * CELL + 1
const FIRST := Vector2(24, 48)
const LAST := Vector2(88, 48)
const MID := Vector2(56, 48)
const LAYER := &"layer_1"

var failures := 0
var terrain: CrimsonTerrain
var camera: Camera3D
var viewport_input: Control
var history: UndoRedo
var edit_button: Button
var apply_button: Button


func _initialize() -> void:
	_run.call_deferred()


func _check(passed: bool, label: String) -> bool:
	print("SPLINES ", "PASS " if passed else "FAIL ", label)
	if not passed:
		failures += 1
	return passed


func _frames(count: int) -> void:
	for frame in count:
		await process_frame


func _fixture() -> String:
	var folder := "res://.godot/test-fixtures/landscape-splines-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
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


func _tap(hit: Vector2, ctrl: bool = false, shift: bool = false) -> void:
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 80.0
	camera.look_at_from_position(Vector3(hit.x, 150.0, hit.y), Vector3(hit.x, 0, hit.y), Vector3.FORWARD)
	var pixel := camera.unproject_position(Vector3(hit.x, 0, hit.y))
	for down in [true, false]:
		_emit_mouse_button(pixel, down, ctrl, shift)


func _emit_mouse_button(pixel: Vector2, down: bool, ctrl: bool = false, shift: bool = false) -> void:
	var event := InputEventMouseButton.new()
	event.position = pixel
	event.global_position = viewport_input.get_global_rect().position + pixel
	event.button_index = MOUSE_BUTTON_LEFT
	event.pressed = down
	event.ctrl_pressed = ctrl
	event.shift_pressed = shift
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
	viewport_input.gui_input.emit(event)


func _shortcut(keycode: Key, ctrl: bool = false) -> void:
	var event := InputEventKey.new()
	event.keycode = keycode
	event.pressed = true
	event.ctrl_pressed = ctrl
	viewport_input.gui_input.emit(event)


func _drag_tangent(from: Vector3, target: Vector3) -> void:
	var start := camera.unproject_position(from)
	var end := camera.unproject_position(target)
	_emit_mouse_button(start, true)
	var motion := InputEventMouseMotion.new()
	motion.button_mask = MOUSE_BUTTON_MASK_LEFT
	motion.position = end
	motion.global_position = viewport_input.get_global_rect().position + end
	motion.relative = end - start
	viewport_input.gui_input.emit(motion)
	_emit_mouse_button(end, false)


func _profile(point: CrimsonLandscapeSplinePoint, height: float = 4.0) -> void:
	point.position.y = height
	point.half_width = 4.0
	point.side_falloff = 4.0
	point.end_falloff = 8.0
	point.layer_width_ratio = 0.5


func _sample(field: PackedFloat32Array, position: Vector2i) -> float:
	return field[position.y * GRID + position.x]


func _weight(field: PackedByteArray, position: Vector2i) -> int:
	return field[position.y * GRID + position.x]


func _check_footprint(flat: PackedFloat32Array, weights: PackedByteArray) -> void:
	var raised := terrain.get_heights()
	var painted := terrain.get_paint_target_image(LAYER).get_data()
	_check(_sample(raised, Vector2i(MID)) == 4.0, "The center follows the authored spline height")
	_check(_sample(raised, Vector2i(56, 54)) == 2.0, "The slope feather is cosine-interpolated")
	_check(_sample(raised, Vector2i(28, 48)) == 2.0, "The terminal end feather is cosine-interpolated")
	_check(_sample(raised, Vector2i(28, 54)) == 1.0, "Side and end coverage multiply instead of adding")
	_check(_sample(raised, Vector2i(56, 56)) == 0.0 and _sample(raised, Vector2i(23, 48)) == 0.0,
			"Samples outside the corridor remain unchanged")
	_check(_weight(painted, Vector2i(MID)) == 255, "The requested target paints at full opacity in the center")
	_check(absi(_weight(painted, Vector2i(56, 51)) - 127) <= 1, "Paint feather uses its independent narrower width")
	_check(_weight(painted, Vector2i(56, 54)) == 0, "Terrain height can extend beyond the material footprint")
	history.undo()
	_check(terrain.get_heights() == flat and terrain.get_paint_target_image(LAYER).get_data() == weights,
			"One undo restores both height and target map")
	history.redo()
	_check(terrain.get_heights() == raised and terrain.get_paint_target_image(LAYER).get_data() == painted,
			"One redo restores both height and target map")


func _run() -> void:
	if not _check(Engine.is_editor_hint() and DisplayServer.get_name() == "headless", "Run in a headless editor"):
		quit(1)
		return
	await _frames(25)
	var path := _fixture()
	if not _check(not path.is_empty(), "Create and save an isolated terrain"):
		quit(1)
		return
	EditorInterface.open_scene_from_path(path)
	await _frames(35)
	var scene := EditorInterface.get_edited_scene_root()
	terrain = scene.get_node_or_null("Terrain") as CrimsonTerrain if scene != null else null
	if not _check(terrain != null and terrain.get_heights().size() == GRID * GRID, "Load the terrain sample grid"):
		quit(1)
		return
	var selection := EditorInterface.get_selection()
	selection.clear()
	selection.add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(24)
	var gui := EditorInterface.get_base_control()
	edit_button = gui.find_child("TerrainSplineEdit", true, false) as Button
	apply_button = gui.find_child("TerrainSplineApply", true, false) as Button
	if not _check(edit_button != null and edit_button.is_visible_in_tree() and apply_button != null, "Find the native Landscape Splines controls"):
		quit(1)
		return
	var view := EditorInterface.get_editor_viewport_3d(0)
	camera = view.get_camera_3d()
	var container := view.get_parent()
	viewport_input = container.get_parent().get_child(container.get_index() + 1) as Control
	var manager := EditorInterface.get_editor_undo_redo()
	history = manager.get_history_undo_redo(manager.get_object_history_id(terrain))
	edit_button.button_pressed = true
	var terrain_edit := gui.find_child("EditTerrain", true, false) as Button
	if _check(terrain_edit != null, "Find the terrain brush mode toggle"):
		terrain_edit.button_pressed = true
		_check(not edit_button.button_pressed and terrain_edit.button_pressed, "Entering terrain editing leaves spline mode immediately")
		edit_button.button_pressed = true
		_check(not terrain_edit.button_pressed and edit_button.button_pressed, "Entering spline editing leaves terrain brush mode immediately")
	await _test_move_connections(scene)
	await _frames(2)
	_tap(FIRST, true)
	await _frames(2)
	var graph := terrain.get_node_or_null("LandscapeSpline") as CrimsonLandscapeSpline
	if not _check(graph != null and graph.get_control_points().size() == 1, "Ctrl-click creates the owned spline graph and marker"):
		quit(1)
		return
	var first := graph.get_control_points()[0]
	_check(first is Marker3D and selection.get_selected_nodes().has(first), "The point is selected as a standard 3D transform node")
	_check(first.half_width == 10.0 and first.side_falloff == 10.0 and first.end_falloff == 20.0 and is_equal_approx(graph.resolution, 5.12),
			"Unreal width, side and end falloffs, and spline spacing convert from centimetres")
	history.undo()
	await _frames(2)
	_check(graph.get_parent() == null and edit_button.button_pressed, "Undo removes the first graph without exiting spline mode")
	history.redo()
	_check(graph.get_parent() == terrain and graph.owner == scene and first.owner == scene,
			"Redo restores scene ownership on the graph and its first point")
	_tap(FIRST)
	await _frames(2)
	first.half_width = 4.0
	first.rotation.y = -PI * 0.5
	_tap(LAST, true)
	await _frames(2)
	var points := graph.get_control_points()
	var edges := graph.get_segments()
	if not _check(points.size() == 2 and edges.size() == 1, "A second Ctrl-click extends the selected point"):
		quit(1)
		return
	var last := points[1]
	var edge := edges[0]
	_check(last.half_width == first.half_width and selection.get_selected_nodes().has(last), "The new marker inherits width and receives selection")
	_check(edge.get_endpoint(0) == first and edge.get_endpoint(1) == last and edge.tangent_lengths.is_equal_approx(Vector2(64, -64)),
			"Segment tangents begin with the signed chord length")
	_check(edge.raise_terrain and edge.lower_terrain and edge.paint_layer.is_empty(), "The segment defaults to raising and lowering with no paint target")
	history.undo()
	_check(graph.get_segments().is_empty() and graph.get_control_points().size() == 1, "Undo removes the added point and connection together")
	history.redo()
	_check(graph.get_segments().size() == 1 and graph.get_control_points().size() == 2 and edge.get_endpoint(1) == last,
			"Redo reattaches the point and segment NodePath")
	_profile(first)
	_profile(last)
	edge.paint_layer = LAYER
	_tap(MID)
	await _frames(3)
	_check(selection.get_selected_nodes().has(edge), "Clicking the spline center selects the authored segment")
	_test_segment_flip(graph, first, last, edge)
	_test_tangent(edge)
	_test_align_spline(graph, first, last, edge)
	await _test_snap_spline(graph, first, last, edge)
	var flat := terrain.get_heights()
	var blank := terrain.get_paint_target_image(LAYER).get_data()
	apply_button.pressed.emit()
	_check_footprint(flat, blank)
	history.undo()
	edge.raise_terrain = false
	apply_button.pressed.emit()
	_check(terrain.get_heights() == flat and terrain.get_paint_target_image(LAYER).get_data() != blank,
			"Turning off Raise still permits an independent weight profile")
	history.undo()
	edge.lower_terrain = true
	_profile(first, -4.0)
	_profile(last, -4.0)
	apply_button.pressed.emit()
	_check(_sample(terrain.get_heights(), Vector2i(MID)) == -4.0, "The same profile lowers terrain when its target is below the surface")
	history.undo()
	_profile(first)
	_profile(last)
	edge.raise_terrain = true
	await _test_split_and_persistence(graph, first, last, edge, path)
	await _test_delete_splines(graph)
	print("LANDSCAPE_SPLINES failures=", failures)
	quit(1 if failures else 0)


func _drag_spline_point(start: Vector2, end: Vector2) -> void:
	_emit_mouse_button(start, true)
	var previous := start
	for fraction: float in [0.25, 0.5, 1.0]:
		var motion := InputEventMouseMotion.new()
		motion.button_mask = MOUSE_BUTTON_MASK_LEFT
		motion.position = start.lerp(end, fraction)
		motion.global_position = viewport_input.get_global_rect().position + motion.position
		motion.relative = motion.position - previous
		viewport_input.gui_input.emit(motion)
		previous = motion.position


func _test_move_connections(scene: Node) -> void:
	var graph := CrimsonLandscapeSpline.new()
	graph.name = "LandscapeSpline"
	terrain.add_child(graph)
	graph.owner = scene
	var point := graph.add_control_point(Vector3(30, 3, 30))
	var other := graph.add_control_point(Vector3(72, 4, 40))
	for control in [point, other]:
		control.rotation.y = -PI * 0.5
		control.mesh_static = BoxMesh.new()
	for entry: Array in [[point, &"East", -4.0], [point, &"West", 4.0], [other, &"FarAnchor", 14.0]]:
		var socket := CrimsonLandscapeSplineSocket.new()
		socket.name = entry[1]
		socket.position.z = entry[2]
		entry[0].add_child(socket)
		socket.owner = scene
	var segment := graph.connect_control_points(point, other)
	segment.start_socket = &"East"
	segment.end_socket = &"FarAnchor"
	segment.tangent_lengths = Vector2(-15, -21)
	var selection := EditorInterface.get_selection()
	selection.clear()
	selection.add_node(point)
	EditorInterface.edit_node(point)
	await _frames(3)
	var move_tool: Button
	var select_tool: Button
	for control in EditorInterface.get_base_control().find_children("*", "Button", true, false):
		if control.is_visible_in_tree() and control.accessibility_name == "Move Mode":
			move_tool = control
		if control.is_visible_in_tree() and control.accessibility_name == "Select Mode":
			select_tool = control
	if not _check(move_tool != null, "Find the ordinary Move gizmo for a spline point"):
		graph.free()
		return
	move_tool.pressed.emit()
	await _frames(3)
	var before := point.position
	var center := point.global_position
	camera.look_at_from_position(center + Vector3(0, 90, 90), center)
	await _frames(2)
	var start := camera.unproject_position(center)
	var end := start + Vector2.RIGHT * viewport_input.size.x * 0.175
	var previous_version := history.get_version()
	_drag_spline_point(start, end)
	var moved := point.position
	var did_move := _check(moved.x > 58.0 and moved.x < 72.0, "The viewport Move gizmo crosses the far socket without crossing its control point")
	_check(segment.start_socket == &"West" and segment.end_socket == &"FarAnchor" and segment.tangent_lengths == Vector2(15, -21)
			and history.get_version() == previous_version, "A live Move reselects the near socket and keeps the far socket and signed tangent")
	_emit_mouse_button(end, false)
	await _frames(3)
	if did_move:
		_check(history.undo() and point.position.is_equal_approx(before) and segment.start_socket == &"East"
				and segment.tangent_lengths == Vector2(-15, -21), "One Move Undo restores the point, socket, and tangent together")
		_check(history.redo() and point.position.is_equal_approx(moved) and segment.start_socket == &"West"
				and segment.tangent_lengths == Vector2(15, -21), "One Move Redo replays geometry and near connection")
		history.undo()

	point.get_node("East").free()
	point.get_node("West").free()
	segment.start_socket = &""
	segment.tangent_lengths = Vector2(15, -21)
	selection.clear()
	selection.add_node(point)
	EditorInterface.edit_node(point)
	await _frames(3)
	previous_version = history.get_version()
	_drag_spline_point(start, end)
	_check(point.position.x > 58.0 and segment.tangent_lengths == Vector2(-15, -21),
			"A socketless moved endpoint flips only its tangent sign when passing the far socket")
	viewport_input.grab_focus()
	var escape := InputEventKey.new()
	escape.keycode = KEY_ESCAPE
	escape.physical_keycode = KEY_ESCAPE
	escape.pressed = true
	root.push_input(escape)
	_emit_mouse_button(end, false)
	await _frames(3)
	_check(point.position.is_equal_approx(before) and segment.start_socket.is_empty()
			and segment.tangent_lengths == Vector2(15, -21) and edit_button.button_pressed
			and history.get_version() == previous_version, "Escape cancels the live transform and connection edits without leaving Splines or creating Undo")
	selection.clear()
	graph.free()
	selection.add_node(terrain)
	EditorInterface.edit_node(terrain)
	if select_tool:
		select_tool.pressed.emit()
	await _frames(3)
	edit_button.button_pressed = true


func _test_segment_flip(graph: CrimsonLandscapeSpline, first: CrimsonLandscapeSplinePoint, last: CrimsonLandscapeSplinePoint,
		edge: CrimsonLandscapeSplineSegment) -> void:
	edge.start_socket = &"start_socket"
	edge.end_socket = &"end_socket"
	edge.tangent_lengths = Vector2(44, -73)
	var points := graph.sample_segment(edge)
	_shortcut(KEY_F)
	if _check(edge.get_endpoint(0) == last and edge.get_endpoint(1) == first and edge.start_socket == &"end_socket"
			and edge.end_socket == &"start_socket" and edge.tangent_lengths == Vector2(-73, 44), "F reverses the complete selected endpoint records in one operation"):
		var reversed := graph.sample_segment(edge)
		var same_curve := points.size() == reversed.size()
		for i in range(mini(points.size(), reversed.size())):
			same_curve = same_curve and points[i].distance_to(reversed[reversed.size() - 1 - i]) < 0.0001
		_check(same_curve and edge.paint_layer == LAYER, "The reversed segment preserves its shape and paint profile")
		_check(history.undo() and edge.get_endpoint(0) == first and edge.tangent_lengths == Vector2(44, -73), "One Undo restores endpoint order and tangent data")
		_check(history.redo() and edge.get_endpoint(0) == last and edge.start_socket == &"end_socket", "Redo restores the direction and connected socket")
		history.undo()
	edge.start_socket = &""
	edge.end_socket = &""
	edge.tangent_lengths = Vector2(64, -64)


func _test_connected_selection(graph: CrimsonLandscapeSpline, first: CrimsonLandscapeSplinePoint, edge: CrimsonLandscapeSplineSegment) -> void:
	var isolated := graph.add_control_point(Vector3(120, 4, 120))
	var selection := EditorInterface.get_selection()
	for seed in [first, edge]:
		selection.clear()
		selection.add_node(seed)
		var expected: Array = graph.get_control_points() if seed == first else graph.get_segments()
		if seed == first:
			expected.erase(isolated)
		_shortcut(KEY_A, true)
		var selected := selection.get_selected_nodes()
		if _check(selected.size() == expected.size() and expected.all(func(node: Node): return node in selected),
				"Ctrl+A follows connected elements of the selected type and omits disconnected nodes"):
			_check(history.undo() and selection.get_selected_nodes() == [seed], "Undo removes only the added connected selection")
			_check(history.redo() and selection.get_selected_nodes().size() == expected.size(), "Redo restores the connected selection")
			history.undo()
	selection.clear()
	selection.add_node(first)
	isolated.free()


func _test_tangent(edge: CrimsonLandscapeSplineSegment) -> void:
	var scale_tool: Button
	for node in EditorInterface.get_base_control().find_children("*", "Button", true, false):
		var button := node as Button
		if button.is_visible_in_tree() and button.accessibility_name == "Scale Mode":
			scale_tool = button
			break
	if not _check(scale_tool != null, "Find the standard 3D Scale mode"):
		return
	scale_tool.pressed.emit()
	camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	camera.look_at_from_position(Vector3(56, 110, 48), Vector3(56, 0, 48), Vector3.FORWARD)
	edge.tangent_lengths = Vector2(44, -32)
	_drag_tangent(Vector3(46, 4, 48), Vector3(49, 4, 48))
	var lengthened := edge.tangent_lengths
	if not _check(lengthened.distance_to(Vector2(50, -32)) < 0.01, "Scale mode drags the chosen tangent along its axis with a two-to-one distance"):
		edge.tangent_lengths = Vector2(64, -64)
		return
	history.undo()
	_check(edge.tangent_lengths == Vector2(44, -32), "Undo restores the original tangent without moving either point")
	history.redo()
	_check(edge.tangent_lengths == lengthened, "Redo restores the modified tangent")
	history.undo()
	_drag_tangent(Vector3(46, 4, 48), Vector3(22, 4, 48))
	if _check(edge.tangent_lengths.x > 0.0 and edge.tangent_lengths.x < 0.001, "Dragging past an endpoint preserves the original tangent sign"):
		history.undo()
	edge.tangent_lengths = Vector2(64, -64)


func _test_align_spline(graph: CrimsonLandscapeSpline, first: CrimsonLandscapeSplinePoint,
		last: CrimsonLandscapeSplinePoint, edge: CrimsonLandscapeSplineSegment) -> void:
	var selection := EditorInterface.get_selection()
	var first_before := first.basis
	var last_before := last.basis
	first.rotation = Vector3(0.15, -1.2, 0.6)
	last.rotation = Vector3(-0.2, -1.8, -0.3)
	var skew_first := first.basis
	var skew_last := last.basis
	selection.clear()
	selection.add_node(edge)
	_shortcut(KEY_R)
	if _check((-first.basis.z).is_equal_approx(Vector3.RIGHT) and (-last.basis.z).is_equal_approx(Vector3.RIGHT)
			and first.basis.y.is_equal_approx(Vector3.UP) and last.basis.y.is_equal_approx(Vector3.UP),
			"R aligns and unrolls both endpoints of a selected segment using signed tangents"):
		_check(history.undo() and first.basis.is_equal_approx(skew_first) and last.basis.is_equal_approx(skew_last),
				"One Undo restores both authored rotations")
		_check(history.redo() and (-first.basis.z).is_equal_approx(Vector3.RIGHT) and (-last.basis.z).is_equal_approx(Vector3.RIGHT),
				"Redo restores the aligned endpoint rotations")
		history.undo()
	first.basis = first_before
	last.basis = last_before

	var socket := CrimsonLandscapeSplineSocket.new()
	socket.name = "JunctionSocket"
	socket.position = Vector3(1, 0.5, 2)
	socket.rotation = Vector3(0.25, -0.3, 0.4)
	first.add_child(socket)
	first.mesh_static = BoxMesh.new()
	edge.start_socket = socket.name
	selection.clear()
	selection.add_node(first)
	var direction := edge.get_connection_transform(1).origin - edge.get_connection_transform(0).origin
	var expected := Basis.looking_at(direction) * socket.basis.inverse()
	_shortcut(KEY_R)
	if _check(first.basis.is_equal_approx(expected) and last.basis.is_equal_approx(last_before),
			"R subtracts the socket's local rotation from the chord and leaves the unselected endpoint alone"):
		history.undo()
	first.basis = first_before
	edge.start_socket = &""
	first.mesh_static = null
	socket.free()
	selection.clear()
	selection.add_node(edge)

	var branch_point := graph.add_control_point(Vector3(FIRST.x, 4.0, FIRST.y + 36.0))
	branch_point.rotation.y = -PI
	var branch := graph.connect_control_points(first, branch_point)
	branch.start_socket = &"SocketBranch"
	first.rotation.y = -PI * 0.75
	edge.tangent_lengths = Vector2(-44, 32)
	branch.tangent_lengths = Vector2(-23, 18)
	_shortcut(KEY_T)
	if _check(edge.tangent_lengths == Vector2(44, -32) and branch.tangent_lengths == Vector2(-23, -18),
			"T fixes the signed tangents of incident segments from both ends and preserves socket tangents"):
		_check(history.undo() and edge.tangent_lengths == Vector2(-44, 32) and branch.tangent_lengths == Vector2(-23, 18),
				"One Undo restores all authored tangent signs")
		_check(history.redo() and edge.tangent_lengths == Vector2(44, -32) and branch.tangent_lengths == Vector2(-23, -18),
				"Redo restores the corrected tangent signs")
		history.undo()
	branch.free()
	branch_point.free()
	first.basis = first_before
	edge.tangent_lengths = Vector2(64, -64)


func _test_snap_spline(graph: CrimsonLandscapeSpline, first: CrimsonLandscapeSplinePoint,
		last: CrimsonLandscapeSplinePoint, edge: CrimsonLandscapeSplineSegment) -> void:
	var selection := EditorInterface.get_selection()
	var old_graph := graph.transform
	graph.position = Vector3(7, 0, 9)
	graph.rotation.y = 0.25
	var untouched := graph.add_control_point(Vector3(36, 5, 78))
	var untouched_position := untouched.position
	var before_first := first.position
	var before_last := last.position
	var rotated := first.basis
	var deck := StaticBody3D.new()
	var dynamic := CharacterBody3D.new()
	var shape := BoxShape3D.new()
	shape.size = Vector3(4, 1, 4)
	for body in [deck, dynamic]:
		var collider := CollisionShape3D.new()
		collider.shape = shape
		body.add_child(collider)
		terrain.get_parent().add_child(body)
	deck.global_position = Vector3(first.global_position.x, 1.0, first.global_position.z)
	dynamic.global_position = Vector3(first.global_position.x, 2.5, first.global_position.z)
	await _frames(3)
	await physics_frame
	selection.clear()
	selection.add_node(edge)
	_shortcut(KEY_END)
	var after_first := Vector3(before_first.x, 1.5, before_first.z)
	var after_last := Vector3(before_last.x, 0, before_last.z)
	if _check(first.position.is_equal_approx(after_first) and last.position.is_equal_approx(after_last)
			and first.basis == rotated and untouched.position == untouched_position,
			"End snaps both segment endpoints to the closest eligible static surface without changing their horizontal position or rotation"):
		_check(history.undo() and first.position == before_first and last.position == before_last,
				"One Undo restores both endpoint heights")
		_check(history.redo() and first.position.is_equal_approx(after_first) and last.position.is_equal_approx(after_last),
				"Redo restores both snapped endpoint heights")
		history.undo()

	first.position.y = -2.0
	last.position.y = -2.0
	var version := history.get_version()
	_shortcut(KEY_END)
	_check(first.position.y == -2.0 and last.position.y == -2.0 and history.get_version() == version,
			"End leaves points below the terrain unchanged and creates no empty Undo")
	first.position = before_first
	last.position = before_last
	deck.free()
	dynamic.free()
	untouched.free()
	graph.transform = old_graph


func _test_split_and_persistence(graph: CrimsonLandscapeSpline, first: CrimsonLandscapeSplinePoint, last: CrimsonLandscapeSplinePoint,
		edge: CrimsonLandscapeSplineSegment, path: String) -> void:
	first.rotation = Vector3(0, PI, 0)
	last.rotation = first.rotation
	_tap(MID, true)
	await _frames(3)
	var points := graph.get_control_points()
	var edges := graph.get_segments()
	if not _check(points.size() == 3 and edges.size() == 2, "Ctrl-clicking a segment splits its curve"):
		return
	var middle := points[2]
	var tail := edges[1]
	_check(middle.position.is_equal_approx(Vector3(56, 4, 48)) and middle.half_width == 4.0, "The new point is on the original curve and inherits its profile")
	_check(edge.get_endpoint(1) == middle and tail.get_endpoint(0) == middle and tail.get_endpoint(1) == last,
			"The resulting segments form a connected chain")
	var split_tangent := Vector2(96.0, -32.0).length() * 0.5
	_check(edge.tangent_lengths.is_equal_approx(Vector2(32, -split_tangent)) and tail.tangent_lengths.is_equal_approx(Vector2(split_tangent, -32)),
			"Each tangent scales with the original parameter range")
	var same_curve := true
	for half in 2:
		var samples := graph.sample_segment(edges[half])
		for i in samples.size():
			var t := (half + float(i) / (samples.size() - 1)) / 2.0
			var at := Vector3(24.0 + 64.0 * (3.0 * t * t - 2.0 * t * t * t), 4.0,
					48.0 + 64.0 * (t - 3.0 * t * t + 2.0 * t * t * t))
			same_curve = same_curve and samples[i].distance_to(at) < 0.0001
	_check(same_curve, "Splitting preserves the curved centerline on both sides of the inserted point")
	_check(tail.paint_layer == LAYER and tail.raise_terrain and tail.lower_terrain, "Each segment preserves its original deformation controls")
	history.undo()
	_check(graph.get_control_points().size() == 2 and graph.get_segments().size() == 1 and edge.get_endpoint(1) == last,
			"Undo returns the original unsplit graph")
	history.redo()
	_check(graph.get_control_points().size() == 3 and edge.get_endpoint(1) == middle, "Redo restores the inserted point's connections")
	_tap(FIRST)
	await _frames(2)
	_check(EditorInterface.get_selection().get_selected_nodes().has(first), "A point can be selected again through the viewport")
	_tap(LAST, true)
	await _frames(2)
	_check(graph.get_segments().size() == 3, "Ctrl-click on another existing point connects the selected point")
	_tap(FIRST)
	await _frames(2)
	_tap(LAST, true)
	_check(graph.get_segments().size() == 3, "Repeated joins do not create duplicate segments")
	_test_connected_selection(graph, first, edge)
	_check(EditorInterface.save_scene() == OK, "Save the authored markers, segments, and terrain")
	var packed := ResourceLoader.load(path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if not _check(packed != null, "Read the saved graph from disk"):
		return
	var restored := packed.instantiate()
	root.add_child(restored)
	var loaded := restored.get_node_or_null("Terrain/LandscapeSpline") as CrimsonLandscapeSpline
	_check(loaded != null and loaded.get_control_points().size() == 3 and loaded.get_segments().size() == 3,
			"All authored graph nodes persist in the scene")
	if loaded != null and not loaded.get_segments().is_empty():
		var restored_edge := loaded.get_segments()[0]
		_check(restored_edge.get_endpoint(0) != null and restored_edge.get_endpoint(1) != null and restored_edge.paint_layer == LAYER,
				"Relative endpoint paths and paint target remain valid after load")
	var other_terrain := restored.get_node_or_null("Terrain") as CrimsonTerrain
	await _test_transformed_graph(other_terrain)
	restored.free()


func _delete_through_viewport(nodes: Array[Node]) -> void:
	var selection := EditorInterface.get_selection()
	EditorInterface.edit_node(nodes[0])
	selection.clear()
	for node in nodes:
		selection.add_node(node)
	await _frames(2)
	viewport_input.grab_focus()
	var key := InputEventKey.new()
	key.keycode = KEY_DELETE
	key.physical_keycode = KEY_DELETE
	key.pressed = true
	root.push_input(key)
	await _frames(3)


func _test_delete_splines(graph: CrimsonLandscapeSpline) -> void:
	var a := graph.add_control_point(Vector3(112, 3, 37))
	var b := graph.add_control_point(Vector3(125, 3, 43))
	var c := graph.add_control_point(Vector3(135, 3, 53))
	var ab := graph.connect_control_points(a, b)
	var bc := graph.connect_control_points(b, c)
	var scene := EditorInterface.get_edited_scene_root()
	var socket := CrimsonLandscapeSplineSocket.new()
	a.add_child(socket)
	socket.owner = scene
	var original_order := graph.get_children()
	var selection := EditorInterface.get_selection()
	ab.paint_layer = LAYER
	ab.tangent_lengths = Vector2(13, -17)
	bc.end_socket = &"Far"
	bc.tangent_lengths = Vector2(22, -31)

	var original_position := a.position
	await _delete_through_viewport([a, ab])
	if not _check(a.get_parent() == null and ab.get_parent() == null and b.get_parent() == graph
			and bc.get_endpoint(0) == b and bc.get_endpoint(1) == c and graph.get_segments().has(bc)
			and selection.get_selected_nodes().is_empty() and edit_button.button_pressed,
			"Viewport Delete removes a leaf and its incident segment once while preserving neighboring topology"):
		return
	_check(history.undo() and graph.get_children() == original_order and ab.get_endpoint(0) == a and ab.get_endpoint(1) == b
			and a.owner == scene and ab.owner == scene and socket.owner == scene and socket.get_parent() == a
			and a.position.is_equal_approx(original_position)
			and selection.get_selected_nodes().has(a) and selection.get_selected_nodes().has(ab),
			"One Undo restores identity, authored socket ownership, scene order, transform, and mixed selection")
	_check(history.redo() and a.get_parent() == null and ab.get_parent() == null and bc.get_parent() == graph,
			"Redo replays the complete leaf deletion")
	history.undo()

	var old_end_path := ab.end_path
	var missing_end := NodePath("../MissingPoint")
	ab.end_path = missing_end
	await _delete_through_viewport([ab])
	_check(ab.get_parent() == null and a.get_parent() == graph and b.get_parent() == graph and c.get_parent() == graph,
			"Deleting a segment with a missing endpoint keeps every control point")
	_check(history.undo() and ab.get_parent() == graph and ab.end_path == missing_end and ab.get_endpoint(1) == null,
			"Undo preserves the authored missing endpoint path without repairing unrelated data")
	ab.end_path = old_end_path

	await _delete_through_viewport([b])
	var dialog := root.find_child("TerrainSplineDeleteJoin", true, false) as ConfirmationDialog
	if not _check(dialog != null and dialog.visible and graph.get_children() == original_order,
			"A degree-two point opens the join prompt before changing the graph"):
		return
	dialog.get_cancel_button().pressed.emit()
	await _frames(5)
	_check(graph.get_children() == original_order and ab.get_endpoint(1) == b and bc.get_endpoint(0) == b
			and selection.get_selected_nodes().is_empty(), "Cancel leaves the existing connections intact and ends the selection")
	_check(history.undo() and selection.get_selected_nodes().has(b), "Undo restores selection when Cancel changed only selection")

	await _delete_through_viewport([b])
	var delete_both := dialog.find_child("TerrainSplineDeleteWithoutJoin", true, false) as Button
	if not _check(dialog.visible and delete_both != null, "The join prompt exposes the separate deletion choice"):
		return
	delete_both.pressed.emit()
	await _frames(5)
	_check(b.get_parent() == null and ab.get_parent() == null and bc.get_parent() == null
			and a.get_parent() == graph and c.get_parent() == graph, "Delete Segments removes the point and both edges while preserving its neighbors")
	_check(history.undo() and graph.get_children() == original_order and ab.get_endpoint(1) == b and bc.get_endpoint(0) == b,
			"Undo brings back both deleted segments and the selected point in their original order")

	await _delete_through_viewport([b])
	dialog.get_ok_button().pressed.emit()
	await _frames(5)
	_check(b.get_parent() == null and bc.get_parent() == null and ab.get_parent() == graph
			and ab.get_endpoint(0) == a and ab.get_endpoint(1) == c and ab.paint_layer == LAYER
			and ab.end_socket == &"Far" and ab.tangent_lengths == Vector2(13, -31),
			"Join retains the first segment and its profile and copies the other segment's far socket and signed tangent")
	_check(history.undo() and graph.get_children() == original_order and ab.get_endpoint(1) == b and ab.end_socket == &""
			and ab.tangent_lengths == Vector2(13, -17) and bc.get_endpoint(0) == b and bc.get_endpoint(1) == c
			and selection.get_selected_nodes().has(b), "Undo of a join restores both original endpoint records and selects the returned point")
	_check(history.redo() and ab.get_endpoint(1) == c and bc.get_parent() == null and b.get_parent() == null,
			"Redo of a join keeps the original surviving segment instance")
	history.undo()


func _test_transformed_graph(other_terrain: CrimsonTerrain) -> void:
	var flat := other_terrain.get_heights()
	var graph := CrimsonLandscapeSpline.new()
	other_terrain.add_child(graph)
	graph.position = Vector3(40, 2, 40)
	graph.rotation.y = PI * 0.5
	var first := graph.add_control_point(Vector3(8, 4, 0))
	var last := graph.add_control_point(Vector3(24, 4, 0))
	for point in [first, last]:
		point.rotation.y = -PI * 0.5
		point.half_width = 2.0
		point.side_falloff = 2.0
		point.end_falloff = 0.0
	var edge := graph.connect_control_points(first, last)
	edge.paint_layer = &"layer_2"
	graph.apply_to_terrain()
	var field := other_terrain.get_heights()
	var weights := other_terrain.get_paint_target_image(&"layer_2").get_data()
	_check(_sample(field, Vector2i(40, 24)) == 6.0 and _sample(field, Vector2i(16, 24)) == 0.0,
			"Translated and rotated graph deformation uses terrain sample-space positions")
	_check(_sample(field, Vector2i(43, 24)) == 3.0 and _weight(weights, Vector2i(40, 24)) == 255,
			"The transformed profile preserves side feathering and updates its named paint layer")
	other_terrain.set_heights(flat)
	await _test_spline_meshes(graph, first, edge)
	await _test_live_reserved_layer(other_terrain, graph, edge)
	_test_tight_bend(other_terrain)
	_test_socket_junction(other_terrain)


func _test_spline_meshes(graph: CrimsonLandscapeSpline, point: CrimsonLandscapeSplinePoint, edge: CrimsonLandscapeSplineSegment) -> void:
	var section := BoxMesh.new()
	section.size = Vector3(4, 2, 2)
	var profile := CrimsonLandscapeSplineMesh.new()
	profile.mesh = section
	profile.scale_to_width = false
	var material := LegacySpecularMaterial3D.new()
	var overrides: Array[Material] = [material]
	profile.materials = overrides
	var entries: Array[CrimsonLandscapeSplineMesh] = [profile]
	edge.mesh_entries = entries
	edge.mesh_seed = 416
	point.mesh_static = section
	point.mesh_scale = Vector3(0.75, 1.0, 0.75)
	await _frames(5)
	var holder := graph.get_node_or_null("SplineMeshes/%s" % edge.name) as Node3D
	if not _check(holder != null and holder.get_child_count(true) == 4, "The 16 metre segment lays out four four-metre authored meshes"):
		return
	var point_mesh := point.get_node_or_null("SplineControlMesh") as MeshInstance3D
	_check(point_mesh != null and point_mesh.mesh == section and point_mesh.owner == null and point_mesh.scale == point.mesh_scale,
			"The control mesh attaches at the authored point with its own scale")
	var first := holder.get_child(0, true) as MeshInstance3D
	var last := holder.get_child(3, true) as MeshInstance3D
	if _check(first != null and last != null and first.mesh is ArrayMesh, "Segment meshes are deformed ArrayMesh instances"):
		var lower := first.position.x + first.mesh.get_aabb().position.x
		var upper := last.position.x + last.mesh.get_aabb().end.x
		_check(is_equal_approx(lower, 8.0) and is_equal_approx(upper, 24.0),
				"Generated runs exactly fill the spline between the authored markers")
		_check(first.mesh.surface_get_material(0) == material and first.owner == null,
				"The generated mesh uses the profile's authored material override")
		_check(first.get_child_count(true) == 1 and first.get_child(0, true) is StaticBody3D,
				"The deformed segment generates collision by default")
	profile.scale_to_width = true
	edge.mesh_collision = false
	await _frames(5)
	first = holder.get_child(0, true) as MeshInstance3D
	_check(holder.get_child_count(true) == 2 and first != null and is_equal_approx(first.mesh.get_aabb().size.z, 4.0),
			"Changing the shared resource reflows the repetition count and fits the authored width")
	_check(first != null and first.get_child_count(true) == 0, "Disabling collision removes the generated bodies")
	var other := edge.get_endpoint(1)
	var first_rotation := point.rotation
	var last_rotation := other.rotation
	point.rotation = Vector3(0, PI, 0)
	other.rotation = point.rotation
	section.size.x = 24.0
	section.subdivide_width = 3
	profile.scale_to_width = false
	await _frames(5)
	if _check(holder.get_child_count(true) == 1, "A long authored mesh stretches across the curved segment as one run"):
		var bent := holder.get_child(0, true) as MeshInstance3D
		var bounds := bent.mesh.get_aabb()
		_check(bounds.position.z < -1.7 and bounds.end.z > 1.7,
				"Intermediate vertices bend around the curve in both directions")
	point.rotation = first_rotation
	other.rotation = last_rotation
	profile.up_axis = profile.forward_axis
	await _frames(5)
	_check(holder.get_child_count(true) == 0, "Coincident forward and up axes reject a mesh profile without touching the graph")


func _test_live_reserved_layer(other_terrain: CrimsonTerrain, graph: CrimsonLandscapeSpline, edge: CrimsonLandscapeSplineSegment) -> void:
	var old := Vector2i(40, 24)
	var moved := Vector2i(52, 24)
	var layer := &"layer_2"
	var raw := Image.create_empty(GRID, GRID, false, Image.FORMAT_L8)
	raw.set_pixelv(old, Color(0.2, 0.2, 0.2))
	other_terrain.set_paint_target_image(layer, raw)
	if not _check(other_terrain.enable_height_edit_layers(), "Enable ordered edit layers on the independent terrain"):
		return
	var reserved := other_terrain.add_height_edit_layer("Splines", 2)
	if not _check(reserved != 0 and other_terrain.get_landscape_spline_height_layer() == reserved, "Reserve one procedural landscape spline layer"):
		return
	await _frames(8)
	_check(_sample(other_terrain.get_heights(), old) == 6.0 and _weight(other_terrain.get_paint_target_image(layer).get_data(), old) == 255,
			"Reserving the layer generates both height and paint directly from authored splines")
	var preserved := other_terrain.get_paint_edit_layer_input(reserved, layer)
	_check(_weight(preserved.get_data(), old) == 51, "Reserved layer preserves the paint authored underneath")
	graph.position.x += 12.0
	await _frames(8)
	var heights := other_terrain.get_heights()
	var weights := other_terrain.get_paint_target_image(layer).get_data()
	_check(_sample(heights, old) == 0.0 and _sample(heights, moved) == 6.0,
			"Moving the graph removes its old height and updates its new footprint")
	_check(_weight(weights, old) == 51 and _weight(weights, moved) == 255,
			"Moving the graph reveals old paint and reprojects the separate layer")
	other_terrain.set_height_edit_layer_visible(reserved, false)
	_check(_sample(other_terrain.get_heights(), moved) == 0.0 and _weight(other_terrain.get_paint_target_image(layer).get_data(), moved) == 0,
			"One layer toggle hides the spline's height and paint together")
	other_terrain.set_height_edit_layer_visible(reserved, true)
	edge.paint_layer = &""
	await _frames(8)
	_check(_sample(other_terrain.get_heights(), moved) == 6.0 and _weight(other_terrain.get_paint_target_image(layer).get_data(), moved) == 0,
			"Clearing an authored target removes its old procedural paint independently")
	other_terrain.remove_height_edit_layer(reserved)
	await _frames(6)
	_check(_sample(other_terrain.get_heights(), moved) == 0.0 and _weight(other_terrain.get_paint_target_image(layer).get_data(), old) == 51,
			"Removing the reserved layer leaves the base surface and painted target intact")


func _test_tight_bend(other_terrain: CrimsonTerrain) -> void:
	var graph := CrimsonLandscapeSpline.new()
	other_terrain.add_child(graph)
	var first := graph.add_control_point(Vector3(80, 4, 40))
	var last := graph.add_control_point(Vector3(80, 4, 72))
	for point in [first, last]:
		point.rotation.y = -PI * 0.5
		point.half_width = 10.0
		point.side_falloff = 6.0
		point.end_falloff = 0.0
	var edge := graph.connect_control_points(first, last)
	edge.tangent_lengths = Vector2(80, 80)
	graph.apply_to_terrain()
	var ground := other_terrain.get_heights()
	_check(absf(_sample(ground, Vector2i(83, 58)) - 343.0 / 128.0) < 0.02,
			"A locally backward outer edge collapses at the tight bend before corridor rasterization")
	graph.free()


func _test_socket_junction(other_terrain: CrimsonTerrain) -> void:
	var graph := CrimsonLandscapeSpline.new()
	other_terrain.add_child(graph)
	var first := graph.add_control_point(Vector3(18, 8, 120))
	var last := graph.add_control_point(Vector3(58, 8, 120))
	first.rotation.y = -PI * 0.5
	last.rotation = first.rotation
	first.mesh_static = BoxMesh.new()
	var outward := CrimsonLandscapeSplineSocket.new()
	outward.name = "Outward"
	outward.position.z = -8.0
	first.add_child(outward)
	var back := CrimsonLandscapeSplineSocket.new()
	back.name = "Back"
	back.position.z = 8.0
	first.add_child(back)
	var edge := graph.connect_control_points(first, last)
	var centers := graph.sample_segment(edge)
	_check(edge.start_socket == &"Outward" and centers[0].is_equal_approx(Vector3(26, 8, 120)),
			"Connection scoring chooses the facing named socket and offsets the curve start")
	first.mesh_scale.z = 1.5
	centers = graph.sample_segment(edge)
	_check(centers[0].is_equal_approx(Vector3(30, 8, 120)), "The socket inherits the control-point mesh scale")
	first.half_width = 3
	first.side_falloff = 2
	first.paint_layer = &"layer_3"
	edge.raise_terrain = false
	edge.lower_terrain = false
	graph.apply_to_terrain()
	var field := other_terrain.get_heights()
	var paint := other_terrain.get_paint_target_image(first.paint_layer).get_data()
	_check(_sample(field, Vector2i(23, 120)) == 8.0 and _weight(paint, Vector2i(23, 120)) == 255,
			"The point fan raises and paints the space behind the selected socket")
	_check(_sample(field, Vector2i(34, 120)) == 0.0 and _weight(paint, Vector2i(34, 120)) == 0,
			"Point deformation excludes the segment when its own height and paint are disabled")
	graph.free()
