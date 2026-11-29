@tool
extends EditorPlugin

enum Mode { IDLE, WATERFALL, ROCK_CONTACT }

const WATERFALL_SCENE := "res://world/environment/water-fx/waterfall/waterfall-starter.tscn"
const ROCK_CONTACT_SCENE := "res://world/environment/water-fx/river/rock-contact.tscn"

const PLACEMENT_ACTIVE := &"standalone_water_placement"

var _river_panel: Control
var _effects: FoldableContainer
var _draw_river_button: Button
var _status: Label
var _finish_button: Button
var _snap_surface: CheckButton
var _plane_height: SpinBox
var _water_offset: SpinBox
var _mode := Mode.IDLE
var _start: Variant
var _placement_scene: Node
var _placement_parent: Node
var _river: Node3D
var _terrain: CrimsonTerrain


func _enter_tree() -> void:
	scene_changed.connect(_on_scene_changed)
	set_input_event_forwarding_always_enabled()
	_attach_to_rivers.call_deferred()


func _attach_to_rivers() -> void:
	if not is_inside_tree() or is_instance_valid(_effects):
		return
	var base := EditorInterface.get_base_control()
	var host := base.find_child("TerrainRiverPlacementTools", true, false) as VBoxContainer
	if host == null:
		return
	_river_panel = host.get_parent() as Control
	_draw_river_button = _river_panel.find_child("RiverDrawNew", true, false) as Button
	var extend_river_button := _river_panel.find_child("RiverExtend", true, false) as Button
	_draw_river_button.pressed.connect(_finish)
	extend_river_button.pressed.connect(_finish)

	_effects = FoldableContainer.new()
	_effects.name = "TerrainStandaloneWaterEffects"
	_effects.title = "Standalone Effects"
	_effects.folded = true
	host.add_child(_effects)

	var controls := VBoxContainer.new()
	_effects.add_child(controls)
	var waterfall_button := _add_button(controls, "Place Waterfall", _begin.bind(Mode.WATERFALL),
			"Click the crest, then the lower end.")
	waterfall_button.name = "TerrainPlaceWaterfall"
	var rock_button := _add_button(controls, "Place Rock Foam", _begin.bind(Mode.ROCK_CONTACT),
			"Choose a rock at the waterline. A selected river supplies its surface height and downstream direction.")
	rock_button.name = "TerrainPlaceRockFoam"

	_snap_surface = CheckButton.new()
	_snap_surface.text = "Snap to Surface"
	_snap_surface.button_pressed = true
	controls.add_child(_snap_surface)
	_plane_height = _add_height_control(controls, "Plane Y", 0.0)
	_plane_height.editable = false
	_snap_surface.toggled.connect(func(enabled: bool): _plane_height.editable = not enabled)
	_water_offset = _add_height_control(controls, "Surface Offset", 0.15)
	_water_offset.tooltip_text = "Height above the picked surface for the waterfall endpoints."
	_finish_button = _add_button(controls, "Cancel Placement", _finish, "Esc cancels placement too.")
	_finish_button.name = "TerrainCancelWaterPlacement"
	_status = Label.new()
	_status.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	controls.add_child(_status)
	controls.visibility_changed.connect(func():
		if not controls.is_visible_in_tree():
			_finish()
	)
	_finish()


func _exit_tree() -> void:
	scene_changed.disconnect(_on_scene_changed)
	_finish()
	if is_instance_valid(_effects):
		_effects.queue_free()


func _add_button(parent: VBoxContainer, label: String, action: Callable, tooltip: String) -> Button:
	var button := Button.new()
	button.text = label
	button.tooltip_text = tooltip
	button.pressed.connect(action)
	parent.add_child(button)
	return button


func _add_height_control(parent: VBoxContainer, label: String, initial_value: float) -> SpinBox:
	var row := HBoxContainer.new()
	parent.add_child(row)
	var title := Label.new()
	title.text = label
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	row.add_child(title)
	var height := SpinBox.new()
	height.min_value = -20000.0
	height.max_value = 20000.0
	height.step = 0.01
	height.suffix = "m"
	height.value = initial_value
	row.add_child(height)
	return height


func _scene_parent(scene: Node) -> Node:
	if scene is StreamingWorld:
		return scene
	for node in scene.find_children("*", "StreamingWorld", true, true):
		return node
	return scene


func _selected_river() -> Node3D:
	var selection := EditorInterface.get_selection().get_selected_nodes()
	if selection.size() != 1:
		return null
	var node: Node = selection[0]
	while is_instance_valid(node):
		if node is CrimsonRiver or (node is Path3D and node.has_method(&"get_river_surface")):
			return node
		node = node.get_parent()
	return null


func _begin(mode: Mode) -> void:
	_finish()
	_status.show()
	if _draw_river_button.disabled:
		_status.text = "Finish drawing the river before placing an effect."
		return
	_placement_scene = EditorInterface.get_edited_scene_root()
	if not _placement_scene is Node3D:
		_status.text = "Open a 3D scene to place water."
		return
	_placement_parent = _scene_parent(_placement_scene)
	_river = _selected_river()
	for node in _placement_parent.find_children("*", "CrimsonTerrain", true, true):
		_terrain = node
		break
	_mode = mode
	_river_panel.set_meta(PLACEMENT_ACTIVE, true)
	match mode:
		Mode.WATERFALL:
			_status.text = "Click the waterfall crest in the 3D view."
		Mode.ROCK_CONTACT:
			_status.text = "Click a rock at the waterline."
	_update_buttons()


func _finish() -> void:
	_mode = Mode.IDLE
	_start = null
	_river = null
	_terrain = null
	_placement_scene = null
	_placement_parent = null
	if is_instance_valid(_river_panel):
		_river_panel.remove_meta(PLACEMENT_ACTIVE)
	if is_instance_valid(_status):
		_status.hide()
		_update_buttons()


func _on_scene_changed(_root: Node) -> void:
	_finish()


func _update_buttons() -> void:
	_finish_button.disabled = _mode == Mode.IDLE


func _forward_3d_gui_input(camera: Camera3D, event: InputEvent) -> int:
	if _mode == Mode.IDLE:
		return AFTER_GUI_INPUT_PASS
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_ESCAPE:
		_finish()
		return AFTER_GUI_INPUT_STOP
	if not event is InputEventMouseButton or event.button_index != MOUSE_BUTTON_LEFT or not event.pressed:
		return AFTER_GUI_INPUT_PASS
	if event.alt_pressed:
		return AFTER_GUI_INPUT_PASS
	var point: Variant = _pick(camera, event.position)
	if point == null:
		_status.text = "No surface under the cursor. Use Plane Y for placement without a surface."
	else:
		_place(point)
	return AFTER_GUI_INPUT_STOP


func _pick(camera: Camera3D, cursor: Vector2) -> Variant:
	var origin := camera.project_ray_origin(cursor)
	var direction := camera.project_ray_normal(cursor)
	var position: Variant
	if _snap_surface.button_pressed:
		var query := PhysicsRayQueryParameters3D.create(origin, origin + direction * camera.far)
		var physics := camera.get_world_3d().direct_space_state
		if physics != null:
			var hit := physics.intersect_ray(query)
			position = hit.get("position")
		if is_instance_valid(_terrain) and _terrain.has_method(&"pick_surface"):
			var terrain_hit: Variant = _terrain.call(&"pick_surface", origin, direction)
			if terrain_hit is Vector3:
				var distance := origin.distance_squared_to(terrain_hit)
				if distance <= camera.far * camera.far and (position == null or distance < origin.distance_squared_to(position)):
					position = terrain_hit
	else:
		position = Plane(Vector3.UP, _plane_height.value).intersects_ray(origin, direction)
	if position is Vector3 and _mode != Mode.ROCK_CONTACT and _snap_surface.button_pressed:
		position.y += _water_offset.value
	return position


func _place(position: Vector3) -> void:
	if not is_instance_valid(_placement_scene) or not is_instance_valid(_placement_parent):
		_finish()
		return
	match _mode:
		Mode.WATERFALL:
			_draw_waterfall(position)
		Mode.ROCK_CONTACT:
			_place_rock_contact(position)


func _draw_waterfall(point: Vector3) -> void:
	if _start == null:
		_start = point
		_status.text = "Click the toe at the bottom of the fall."
		return
	var crest: Vector3 = _start
	if crest.y - point.y < 0.20:
		_status.text = "Place the toe at least 20 cm below the crest."
		return
	var waterfall := _instance(WATERFALL_SCENE)
	if waterfall == null:
		return
	waterfall.position = _local_point(_placement_parent, crest)
	if not waterfall.call(&"set_endpoints", Vector3.ZERO, _local_point(_placement_parent, point) - waterfall.position):
		waterfall.free()
		_status.text = "Could not place the waterfall. Choose a valid toe below the crest."
		return
	_add_to_scene(waterfall, _placement_parent, "Place Waterfall")
	_finish()
	_status.show()
	_status.text = "Waterfall placed. Move the Crest and Toe markers."


func _place_rock_contact(point: Vector3) -> void:
	var contact := _instance(ROCK_CONTACT_SCENE)
	if contact == null:
		return
	var parent := _placement_parent
	var upstream_to_downstream := Vector3.BACK
	if is_instance_valid(_river) and _river.is_inside_tree():
		var river_sample := _sample_river(point)
		if not river_sample.is_empty():
			var center: Vector3 = river_sample.position
			upstream_to_downstream = river_sample.direction
			point.y = center.y
			if _river == _placement_scene or _river.owner == _placement_scene:
				parent = _river
			contact.set(&"flow_speed", _river.get(&"flow_speed"))
	var pose := Transform3D.IDENTITY
	var flow := upstream_to_downstream.normalized()
	if not flow.is_zero_approx() and absf(flow.dot(Vector3.UP)) < 0.999:
		pose.basis = Basis.looking_at(flow, Vector3.UP, true)
	pose.origin = point
	contact.transform = (parent as Node3D).global_transform.affine_inverse() * pose if parent is Node3D else pose
	_add_to_scene(contact, parent, "Place Rock Foam")
	_finish()
	_status.show()
	_status.text = "Rock foam placed."


func _sample_river(point: Vector3) -> Dictionary:
	if _river is CrimsonRiver and _river.has_method(&"sample_course"):
		return _river.call(&"sample_course", point)
	var legacy := _river as Path3D
	if legacy == null or legacy.curve == null or legacy.curve.point_count < 2:
		return {}
	return {
		"position": legacy.to_global(legacy.curve.get_closest_point(legacy.to_local(point))),
		"direction": legacy.call(&"get_path_flow_direction", point),
	}


func _local_point(parent: Node, world_point: Vector3) -> Vector3:
	return (parent as Node3D).to_local(world_point) if parent is Node3D else world_point


func _instance(path: String) -> Node3D:
	var scene := load(path) as PackedScene
	if scene == null:
		_status.text = "This water component could not be loaded."
		return null
	return scene.instantiate() as Node3D


func _add_to_scene(node: Node3D, parent: Node, action: String) -> void:
	var history := get_undo_redo()
	history.create_action(action, UndoRedo.MERGE_DISABLE, _placement_scene)
	history.add_do_method(parent, &"add_child", node, true)
	history.add_do_property(node, &"owner", _placement_scene)
	history.add_do_reference(node)
	history.add_undo_method(parent, &"remove_child", node)
	history.commit_action()
	var selection := EditorInterface.get_selection()
	selection.clear()
	selection.add_node(node)
	EditorInterface.edit_node(node)
