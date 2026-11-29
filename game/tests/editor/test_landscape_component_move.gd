extends SceneTree

const PROJECT_NAME := "Crimson Landscape Editor Test"
const WORLD_PATH := "res://component-move-world.tscn"
const LEVEL_PATH := "res://component-move-level.tscn"
const RUNTIME_LOG := "res://component-move-runtime.log"
const MOVED_CELL := Vector2i(1, 0)
const LEVEL_RELATIVE_PATH := ^"../SideLevel"

var checks := 0
var failures := 0


func _initialize() -> void:
	if ProjectSettings.get_setting("application/config/name") != PROJECT_NAME:
		printerr("Run this terrain fixture in a temporary Crimson Landscape Editor Test project.")
		quit(1)
		return
	if Engine.is_editor_hint():
		run_editor.call_deferred()
	else:
		run_game.call_deferred()


func check(condition: bool, description: String) -> bool:
	checks += 1
	if not condition:
		failures += 1
		printerr("FAIL landscape_component_move / " + description)
	return condition


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func settle_physics() -> void:
	for frame in 3:
		await physics_frame


func prepare_fixture() -> bool:
	var level := Node3D.new()
	level.name = "SideLevel"
	var level_scene := PackedScene.new()
	var saved := level_scene.pack(level) == OK and ResourceSaver.save(level_scene, LEVEL_PATH) == OK
	level.free()
	if not check(saved, "Save an independent sublevel scene"):
		return false
	var stage := Node3D.new()
	stage.name = "LandscapeFixture"
	root.add_child(stage)
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = "res://component-move-data"
	ground.water_enabled = false
	ground.transform = Transform3D(Basis(Vector3.UP, 0.35).scaled(Vector3(1.0, 1.5, 1.0)), Vector3(-63, 10, 41))
	stage.add_child(ground)
	ground.owner = stage
	var created := ground.create_flat(Vector2i(2, 1), 63, 63)
	if created:
		var elevations := ground.get_heights()
		elevations.fill(2.0)
		ground.set_heights(elevations)
		created = ground.save_terrain() == OK
	level_scene = load(LEVEL_PATH) as PackedScene
	var level_instance := level_scene.instantiate() as Node3D
	level_instance.transform = Transform3D(Basis(Vector3.UP, -0.6).scaled(Vector3(1.3, 0.9, 1.6)), Vector3(49, 4, -23))
	stage.add_child(level_instance)
	level_instance.owner = stage
	var packed := PackedScene.new()
	saved = created and packed.pack(stage) == OK and ResourceSaver.save(packed, WORLD_PATH) == OK
	stage.free()
	return check(saved, "Save a transformed landscape and sublevel instance as neighboring nodes")


func run_editor() -> void:
	await frames(20)
	if prepare_fixture():
		await edit_fixture()
	print("LANDSCAPE_COMPONENT_MOVE checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func edit_fixture() -> void:
	var level_sha := FileAccess.get_sha256(LEVEL_PATH)
	EditorInterface.open_scene_from_path(WORLD_PATH)
	await frames(30)
	var stage := EditorInterface.get_edited_scene_root()
	var ground := stage.get_node_or_null(^"Terrain") as CrimsonTerrain if stage != null else null
	if not check(ground != null, "Open the landscape in the editor"):
		return
	var heights := ground.get_heights()
	var bulk_layout: Dictionary = ground.get("_landscape_heightmap_layout")
	check(bulk_layout.is_empty(), "A new standalone landscape infers the bulk atlas layout")
	var selected: Array[Vector2i] = [MOVED_CELL]
	ground.set_selected_terrain_components(selected)
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(ground)
	EditorInterface.edit_node(ground)
	EditorInterface.set_main_screen_editor("3D")
	await frames(20)
	var gui := EditorInterface.get_base_control()
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	var tool := gui.find_child("TerrainComponentTool", true, false) as OptionButton
	var destination := gui.find_child("TerrainComponentDestination", true, false) as OptionButton
	var button := gui.find_child("TerrainMoveSelectedComponents", true, false) as Button
	if not check(tabs != null and tool != null and destination != null and button != null, "Find the native Manage component tools"):
		return
	tabs.current_tab = tabs.get_tab_idx_from_control(tabs.get_node("Settings") as Control)
	if not check(tool.item_count >= 4 and not tool.is_item_disabled(3), "Move to Level is available on a standalone landscape"):
		return
	tool.select(3)
	tool.item_selected.emit(3)
	if not check(destination.item_count == 2 and destination.get_item_metadata(1) == LEVEL_RELATIVE_PATH, "Destination contains Main Scene and the independently authored sublevel instance"):
		return
	destination.select(1)
	check(not button.disabled, "A selection can be moved without a viewport click")
	button.pressed.emit()
	check(ground.get_landscape_component_levels() == {MOVED_CELL: LEVEL_RELATIVE_PATH}, "Move assigns exactly one component to its level")
	check(ground.get_selected_terrain_components().is_empty(), "Move clears the component selection")
	check(ground.get_heights() == heights and ground.has_terrain_component(MOVED_CELL), "Ownership leaves the shared height data and active component intact")
	var split_layout: Dictionary = ground.get("_landscape_heightmap_layout")
	check(split_layout.get("bulk_components") == Rect2i(0, 0, 2, 1) and
			split_layout.get("independent_components") == [Vector2i.ZERO, MOVED_CELL],
			"Move splits both the selected component and its unmoved atlas neighbor")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(ground))
	check(history != null and history.undo(), "Undo the move in the scene history")
	check(ground.get_landscape_component_levels().is_empty() and ground.get_selected_terrain_components() == selected, "Undo restores the original owner and selection")
	check(ground.get("_landscape_heightmap_layout") == bulk_layout, "Move Undo restores the original shared heightmap")
	check(history != null and history.redo(), "Redo the move in the scene history")
	check(ground.get_landscape_component_levels() == {MOVED_CELL: LEVEL_RELATIVE_PATH} and ground.get_selected_terrain_components().is_empty(), "Redo restores the moved owner and cleared selection")
	check(ground.get("_landscape_heightmap_layout") == split_layout, "Move Redo restores the component heightmaps")
	await check_move_level_rules(stage, ground, tool, destination, button, history)
	EditorInterface.save_scene_as(WORLD_PATH, false)
	var raw := ResourceLoader.load(WORLD_PATH, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	var reopened := raw.instantiate() if raw != null else null
	var reopened_ground := reopened.get_node_or_null(^"Terrain") as CrimsonTerrain if reopened != null else null
	check(reopened_ground != null and reopened_ground.get_landscape_component_levels() == {MOVED_CELL: LEVEL_RELATIVE_PATH}, "A cold PackedScene reopen reads the saved ownership")
	check(reopened_ground != null and reopened_ground.get("_landscape_heightmap_layout") == split_layout,
			"A cold reopen preserves the independent pages of both moved and unmoved components")
	if reopened != null:
		reopened.free()
	check(FileAccess.get_sha256(LEVEL_PATH) == level_sha, "Saving the landscape leaves the independent sublevel scene file untouched")
	var log_path := ProjectSettings.globalize_path(RUNTIME_LOG)
	var output: Array = []
	var arguments := ["--headless", "--fixed-fps", "60", "--quit-after", "180", "--path", ProjectSettings.globalize_path("res://"), "--script", get_script().resource_path, "--log-file", log_path]
	var exit_code := OS.execute(OS.get_executable_path(), arguments, output, true)
	var game_log := FileAccess.get_file_as_string(RUNTIME_LOG)
	var clean := exit_code == 0 and game_log.contains("LANDSCAPE_COMPONENT_MOVE_RUNTIME") and not game_log.contains("SCRIPT ERROR:") and not game_log.contains("ERROR:")
	if not check(clean, "Open the saved scene in game mode and verify collision, placement, and level load/unload"):
		printerr(game_log)
	else:
		for line in game_log.split("\n"):
			if line.begins_with("LANDSCAPE_COMPONENT_MOVE_RUNTIME"):
				print(line)
	var resize_mode := gui.find_child("TerrainResizeMode", true, false) as OptionButton
	var resize_resolution := gui.find_child("TerrainResizeResolution", true, false) as OptionButton
	var resize_apply := gui.find_child("TerrainResizeApply", true, false) as Button
	var resize_description := gui.find_child("TerrainResizeDescription", true, false) as Label
	if check(resize_mode != null and resize_resolution != null and resize_apply != null and resize_description != null, "Find the native component resize controls"):
		resize_mode.select(resize_mode.get_item_index(0))
		var merged := resize_resolution.get_item_index(126)
		resize_resolution.select(merged)
		resize_resolution.item_selected.emit(merged)
		resize_apply.pressed.emit()
		check(resize_description.text.contains("different levels") and ground.cell_count == Vector2i(2, 1), "Resize preserves both levels when a larger component would overlap them")
	ground.set_selected_terrain_components(selected)
	tool.item_selected.emit(3)
	destination.select(0)
	button.pressed.emit()
	check(ground.get_landscape_component_levels().is_empty(), "Move to Main Scene restores the base ownership")
	check(ground.get("_landscape_heightmap_layout") == split_layout,
			"Moving a component back keeps its independent heightmap")
	if resize_apply != null and resize_resolution != null:
		resize_apply.pressed.emit()
		check(ground.get_height_segments_per_cell() == 126 and ground.get("_landscape_heightmap_layout") == {},
				"Successful Resize imports a fresh heightmap layout")
		check(history.undo() and ground.get_height_segments_per_cell() == 63 and
				ground.get("_landscape_heightmap_layout") == split_layout,
				"Resize Undo restores the prior split heightmaps")
	var world := StreamingWorld.new()
	stage.add_child(world)
	ground.reparent(world)
	EditorInterface.get_selection().clear()
	await frames(3)
	EditorInterface.get_selection().add_node(ground)
	EditorInterface.edit_node(ground)
	await frames(10)
	check(tool.is_item_disabled(3), "Move to Level stays disabled inside StreamingWorld")
	ground.reparent(stage)
	world.free()


func press_move_brush(camera: Camera3D, surface: Control, position: Vector3) -> void:
	var pixel := camera.unproject_position(position)
	for pressed in [true, false]:
		component_brush_button(surface, pixel, pressed)


func component_brush_button(surface: Control, pixel: Vector2, pressed: bool) -> void:
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_LEFT
	event.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
	event.position = pixel
	event.global_position = surface.get_global_rect().position + pixel
	event.pressed = pressed
	surface.gui_input.emit(event)


func drag_component_brush(camera: Camera3D, surface: Control, from: Vector3, to: Vector3) -> void:
	var first := camera.unproject_position(from)
	var last := camera.unproject_position(to)
	component_brush_button(surface, first, true)
	var motion := InputEventMouseMotion.new()
	motion.button_mask = MOUSE_BUTTON_MASK_LEFT
	motion.position = last
	motion.global_position = surface.get_global_rect().position + last
	motion.relative = last - first
	surface.gui_input.emit(motion)
	component_brush_button(surface, last, false)


func check_move_level_rules(stage: Node, ground: CrimsonTerrain, tool: OptionButton,
		destination: OptionButton, button: Button, history: UndoRedo) -> void:
	var level := stage.get_node(^"SideLevel") as Node3D
	var owners := {MOVED_CELL: LEVEL_RELATIVE_PATH}
	var moved_selection: Array[Vector2i] = [MOVED_CELL]
	var base_selection: Array[Vector2i] = [Vector2i.ZERO]
	var empty_selection: Array[Vector2i] = []
	ground.set_selected_terrain_components(moved_selection)
	var before := history.get_current_action()
	button.pressed.emit()
	if check(ground.get_selected_terrain_components().is_empty() and ground.get_landscape_component_levels() == owners,
			"Moving components already in the active level only clears the selection"):
		check(history.get_current_action() == before + 1 and history.undo()
				and ground.get_selected_terrain_components() == moved_selection and not button.disabled,
				"Undo restores the selection and its action controls")
		check(history.redo() and ground.get_selected_terrain_components().is_empty() and button.disabled,
				"Redo clears the selection and disables the selection-only command")

	ground.set_selected_terrain_components(base_selection)
	level.hide()
	before = history.get_current_action()
	button.pressed.emit()
	check(ground.get_landscape_component_levels() == owners and ground.get_selected_terrain_components() == base_selection
			and history.get_current_action() == before, "A hidden active destination rejects the move without modifying selection")
	check(destination.selected == -1 and button.disabled, "A destination that becomes hidden requires a new active-level choice")
	button.pressed.emit()
	check(ground.get_landscape_component_levels() == owners and ground.get_selected_terrain_components() == base_selection,
			"An unavailable active destination never silently transfers components to Main Scene")
	level.show()
	tool.item_selected.emit(tool.selected)
	check(destination.item_count == 2 and destination.selected == -1, "Showing the level makes it available without selecting it implicitly")
	destination.select(1)
	destination.item_selected.emit(1)
	stage.remove_child(level)
	button.pressed.emit()
	check(ground.get_landscape_component_levels() == owners and ground.get_selected_terrain_components() == base_selection
			and destination.selected == -1, "Removing the active scene instance leaves ownership and selection intact")
	stage.add_child(level)
	level.owner = stage
	tool.item_selected.emit(tool.selected)

	var edit := EditorInterface.get_base_control().find_child("EditTerrain", true, false) as Button
	var view := EditorInterface.get_editor_viewport_3d(0)
	if not check(edit != null and view != null, "Locate the real component viewport input"):
		return
	edit.button_pressed = true
	await frames(3)
	var camera := view.get_camera_3d()
	var container := view.get_parent()
	var surface := container.get_parent().get_child(container.get_index() + 1) as Control
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 140
	var center := ground.to_global(Vector3(63.0, 2.0, 31.5))
	camera.global_position = center + Vector3.UP * 120.0
	camera.look_at(center, Vector3.FORWARD)
	destination.select(0)
	destination.item_selected.emit(0)
	ground.set_selected_terrain_components(empty_selection)
	var target := ground.to_global(Vector3(94.5, 2.0, 31.5))
	await check_editor_level_visibility(ground, level)
	level.hide()
	before = history.get_current_action()
	press_move_brush(camera, surface, target)
	check(ground.get_landscape_component_levels() == owners and history.get_current_action() == before,
			"The viewport brush skips a hidden source level")
	level.show()
	press_move_brush(camera, surface, target)
	if check(ground.get_landscape_component_levels().is_empty(), "The same viewport brush moves a now-visible source component"):
		check(history.undo() and ground.get_landscape_component_levels() == owners, "Undo restores the source level")
	var owned_target := ground.to_global(Vector3(31.5, 2.0, 31.5))
	before = history.get_current_action()
	press_move_brush(camera, surface, owned_target)
	check(ground.get_landscape_component_levels() == owners and history.get_current_action() == before,
			"The viewport brush ignores components already owned by its active level")
	await check_add_level_ownership(stage, ground, level, tool, destination, history, camera, surface)
	edit.button_pressed = false
	await check_editor_level_overview(stage, level)


func check_editor_level_visibility(ground: CrimsonTerrain, level: Node3D) -> void:
	ground.set_cell_preview_visible(Vector2i.ZERO, true)
	ground.set_cell_preview_visible(MOVED_CELL, true)
	var foliage := CrimsonFoliageType.new()
	foliage.source = BoxMesh.new()
	ground.foliage_types = [foliage]
	var plant := PackedVector3Array([Vector3(28, 2, 28), Vector3.UP, Vector3(1, 0, 0)])
	var moved_plant := PackedVector3Array([Vector3(91, 2, 28), Vector3.UP, Vector3(2, 0, 0)])
	ground.apply_foliage_patch({Vector2i(3, 3): {0: plant}, Vector2i(11, 3): {0: moved_plant}})
	await frames(4)
	var placements := ground.get_foliage_chunks()
	var selected: Array[Vector2i] = [MOVED_CELL]
	ground.set_selected_terrain_components(selected)
	check(ground.is_cell_preview_visible(Vector2i.ZERO) and ground.is_cell_preview_visible(MOVED_CELL)
			and ground.get_foliage_statistics().render_instances == 2, "Both detailed preview meshes and their terrain foliage are visible")
	level.hide()
	await frames(4)
	check(not ground.is_cell_preview_visible(MOVED_CELL) and ground.is_cell_preview_visible(Vector2i.ZERO),
			"Hiding the moved component's level hides its detailed preview mesh alone")
	var moved_top := ground.to_global(Vector3(94.5, 26.0, 31.5))
	var base_top := ground.to_global(Vector3(31.5, 26.0, 31.5))
	check(ground.pick_surface(moved_top, Vector3.DOWN) == null and ground.pick_surface(base_top, Vector3.DOWN) != null,
			"The hidden detailed component stops picking while the Main Scene tile remains pickable")
	check(ground.get_foliage_statistics().render_instances == 1 and ground.get_foliage_chunks() == placements
			and ground.get_selected_terrain_components() == selected,
			"Editor visibility hides the moved foliage batch while preserving placements and selection")
	level.show()
	await frames(4)
	check(ground.is_cell_preview_visible(MOVED_CELL) and ground.pick_surface(moved_top, Vector3.DOWN) != null
			and ground.get_foliage_statistics().render_instances == 2 and ground.get_landscape_component_levels() == {MOVED_CELL: LEVEL_RELATIVE_PATH},
			"Showing the level restores detailed geometry and foliage with the same authored ownership")
	ground.set_selected_terrain_components([])


func overview_covers(ground: CrimsonTerrain, world_point: Vector3) -> bool:
	var overview := ground.get_node_or_null(^"TerrainOverview")
	if overview == null:
		return false
	for child in overview.get_children(true):
		var patch := child as MeshInstance3D
		if patch == null or patch.mesh == null or not patch.is_visible_in_tree():
			continue
		var point := patch.to_local(world_point)
		var bounds := patch.mesh.get_aabb()
		if point.x > bounds.position.x and point.x < bounds.end.x and point.z > bounds.position.z and point.z < bounds.end.z:
			return true
	return false


func check_editor_level_overview(stage: Node, level: Node3D) -> void:
	var coarse := CrimsonTerrain.new()
	coarse.name = "CoarseLevelTerrain"
	coarse.water_enabled = false
	coarse.show_terrain_overview = true
	stage.add_child(coarse)
	if not check(coarse.create_flat(Vector2i(17, 16), 64, 7), "Create a separate in-memory landscape with distant coarse patches"):
		coarse.free()
		return
	var moved := Vector2i(16, 15)
	var owners := {moved: coarse.get_path_to(level)}
	coarse.set_landscape_component_levels(owners)
	var center := coarse.to_global(Vector3(1056, 0, 992))
	var origin := center + Vector3.UP * 12.0
	var neighbor := center - Vector3(0, 0, 64)
	await frames(8)
	check(not coarse.is_cell_preview_visible(moved) and overview_covers(coarse, center)
			and coarse.pick_surface(origin, Vector3.DOWN) != null,
			"The distant moved component renders and picks through the actual coarse overview")
	level.hide()
	await frames(6)
	check(not overview_covers(coarse, center) and overview_covers(coarse, neighbor)
			and coarse.pick_surface(origin, Vector3.DOWN) == null,
			"Hiding the level removes the moved coarse geometry and its picker without suppressing its neighbor")
	level.show()
	await frames(6)
	check(overview_covers(coarse, center) and coarse.pick_surface(origin, Vector3.DOWN) != null,
			"Showing the level restores the coarse mesh and picking")
	stage.remove_child(level)
	await frames(6)
	check(not overview_covers(coarse, center) and coarse.pick_surface(origin, Vector3.DOWN) == null
			and coarse.get_landscape_component_levels() == owners,
			"Unloading the owner scene hides the coarse component and retains the saved assignment")
	stage.add_child(level)
	level.owner = stage
	await frames(6)
	check(overview_covers(coarse, center) and coarse.pick_surface(origin, Vector3.DOWN) != null,
			"Reinstating the owner scene restores its coarse component")
	coarse.free()


func choose_component_tool(tool: OptionButton, index: int) -> void:
	tool.select(index)
	tool.item_selected.emit(index)


func choose_component_level(picker: OptionButton, path: NodePath) -> bool:
	for index in picker.item_count:
		if picker.get_item_metadata(index) == path:
			picker.select(index)
			picker.item_selected.emit(index)
			return true
	return false


func check_add_level_ownership(stage: Node, ground: CrimsonTerrain, level: Node3D, tool: OptionButton,
		picker: OptionButton, history: UndoRedo, camera: Camera3D, surface: Control) -> void:
	var other := (load(LEVEL_PATH) as PackedScene).instantiate() as Node3D
	other.name = "OtherLevel"
	stage.add_child(other)
	other.owner = stage
	var other_path := ground.get_path_to(other)
	var other_owner := {Vector2i.ZERO: other_path}
	var original := {Vector2i.ZERO: other_path, MOVED_CELL: LEVEL_RELATIVE_PATH}
	ground.set_landscape_component_levels(original)
	ground.enable_height_edit_layers()
	var raw_before := ground.get_height_edit_layer_state()
	var foliage_before := ground.get_foliage_chunks()
	var source := ground.to_global(Vector3(31.5, 2, 31.5))
	var target := ground.to_global(Vector3(94.5, 2, 31.5))

	choose_component_tool(tool, 2)
	var before := history.get_current_action()
	drag_component_brush(camera, surface, target, source)
	check(not ground.has_terrain_component(MOVED_CELL) and not ground.has_terrain_component(Vector2i.ZERO)
			and ground.get_landscape_component_levels().is_empty() and history.get_current_action() == before + 1,
			"One held Delete clears both level meanings and component slots")
	check(history.undo() and ground.get_landscape_component_levels() == original and ground.get_height_edit_layer_state() == raw_before
			and ground.get_foliage_chunks() == foliage_before, "One Delete Undo restores both owners, raw layers, and foliage")

	press_move_brush(camera, surface, target)
	check(not ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == other_owner,
			"Deleting a moved component removes only its previous assignment")
	choose_component_tool(tool, 1)
	check(picker.is_visible_in_tree() and choose_component_level(picker, NodePath()), "Add exposes the existing active-level picker")
	press_move_brush(camera, surface, target)
	check(ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == other_owner
			and not ground.get_foliage_chunks().has(Vector2i(11, 3)),
			"Re-adding on Main Scene avoids the deleted owner and old foliage")
	check(history.undo() and not ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == other_owner,
			"Undo of Main Scene Add restores the unowned gap")
	check(history.undo() and ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == original,
			"Undo of Delete restores the prior level owner independently of Add")
	check(history.redo() and not ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == other_owner,
			"Redo of Delete retires ownership again")

	choose_component_level(picker, LEVEL_RELATIVE_PATH)
	level.hide()
	await frames(4)
	before = history.get_current_action()
	press_move_brush(camera, surface, target)
	check(not ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == other_owner
			and history.get_current_action() == before, "A hidden active destination prevents Add without falling back to Main Scene")
	if ground.has_terrain_component(MOVED_CELL):
		history.undo()
	ground.set_landscape_component_levels(other_owner)
	level.show()
	await frames(4)
	choose_component_tool(tool, 1)
	choose_component_level(picker, LEVEL_RELATIVE_PATH)
	press_move_brush(camera, surface, target)
	check(ground.has_terrain_component(MOVED_CELL) and ground.get_landscape_component_levels() == original
			and ground.pick_surface(target + Vector3.UP * 12.0, Vector3.DOWN) != null,
			"Add assigns a gap to the selected transformed level with the same world-space surface")

	ground.set_landscape_component_levels(original)
	var transform_before := ground.transform
	var exterior := ground.to_global(Vector3(-27, 2, 29))
	camera.size = 260.0
	press_move_brush(camera, surface, exterior)
	var expanded := {Vector2i.ZERO: LEVEL_RELATIVE_PATH, Vector2i(1, 0): other_path, Vector2i(2, 0): LEVEL_RELATIVE_PATH}
	check(ground.get_cell_count() == Vector2i(3, 1) and ground.get_landscape_component_levels() == expanded
			and ground.position.is_equal_approx(transform_before * Vector3(-63, 0, 0)),
			"Exterior Add assigns its current level and reindexes the unrelated ownership with the rotated origin")
	check(history.undo() and ground.get_landscape_component_levels() == original and ground.transform == transform_before,
			"Exterior Undo restores exact owners and transform")
	check(history.redo() and ground.get_landscape_component_levels() == expanded
			and ground.pick_surface(exterior + Vector3.UP * 12.0, Vector3.DOWN) != null,
			"Exterior Redo restores the assigned level and its pickable terrain")
	history.undo()
	ground.set_landscape_component_levels({MOVED_CELL: LEVEL_RELATIVE_PATH})
	other.free()
	choose_component_tool(tool, 3)
	choose_component_level(picker, NodePath())


func contact(stage: Node3D, position: Vector3) -> Dictionary:
	var query := PhysicsRayQueryParameters3D.create(position + Vector3.UP * 7.0, position - Vector3.UP * 7.0)
	return stage.get_world_3d().direct_space_state.intersect_ray(query)


func check_loaded(stage: Node3D, ground: CrimsonTerrain, level: Node3D, title: String) -> void:
	var tile := level.get_node_or_null(^"Cell_1_0") as Node3D
	var moved_count := 0
	for child in level.get_children(true):
		if child.get_meta(&"landscape_component", Vector2i(-1, -1)) == MOVED_CELL:
			moved_count += 1
	check(tile != null and moved_count == 1, title + " mounts exactly one geometry instance")
	if tile != null:
		var expected := ground.global_transform * Transform3D(Basis.IDENTITY, Vector3(63.0, 0.0, 0.0))
		check(tile.global_transform.is_equal_approx(expected), title + " preserves the component world transform under the sublevel transform")
		var visual := tile.get_node_or_null(^"Terrain") as MeshInstance3D
		check(visual != null and visual.mesh != null and visual.get_surface_override_material(0) is ShaderMaterial, title + " uses the same native surface and material")
	var world_point := ground.to_global(Vector3(100.0, 2.0, 17.0))
	var hit := contact(stage, world_point)
	check(not hit.is_empty() and hit.position.is_equal_approx(world_point) and hit.collider.name == "TerrainBody", title + " mounts a collider at the saved height")


func run_game() -> void:
	var packed := load(WORLD_PATH) as PackedScene
	var stage := packed.instantiate() as Node3D
	root.add_child(stage)
	await settle_physics()
	var ground := stage.get_node(^"Terrain") as CrimsonTerrain
	var level := stage.get_node(^"SideLevel") as Node3D
	var base_cells := ground.get_node(^"StandaloneTerrainCells")
	check(base_cells.get_child_count() == 1 and base_cells.has_node(^"Cell_0_0"), "Main Scene retains only its original component")
	check_loaded(stage, ground, level, "Loading the saved level")
	var point := ground.to_global(Vector3(100.0, 2.0, 17.0))
	var alternate := ground.to_global(Vector3(12.0, 2.0, 17.0))
	level.hide()
	await settle_physics()
	check(not level.has_node(^"Cell_1_0") and contact(stage, point).is_empty(), "Disabling the sublevel unmounts visuals and collision")
	check(not contact(stage, alternate).is_empty(), "Main Scene collision is unchanged when the sublevel is disabled")
	level.show()
	await settle_physics()
	check_loaded(stage, ground, level, "Re-enabling the sublevel")
	var level_transform := level.transform
	stage.remove_child(level)
	await settle_physics()
	check(contact(stage, point).is_empty(), "Removing the sublevel unloads the moved collider")
	check(not level.has_node(^"Cell_1_0"), "The unloaded scene instance retains no live component")
	level.free()
	var level_scene := load(LEVEL_PATH) as PackedScene
	level = level_scene.instantiate() as Node3D
	level.transform = level_transform
	stage.add_child(level)
	await settle_physics()
	check_loaded(stage, ground, level, "Loading a fresh sublevel instance")
	stage.free()
	print("LANDSCAPE_COMPONENT_MOVE_RUNTIME checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)
