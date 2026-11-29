extends SceneTree

# Run with --headless --editor --path <isolated project> --script <absolute path to this file>.
var checks := 0
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, description: String) -> bool:
	checks += 1
	if not condition:
		failures += 1
		printerr("FAIL auto_material_editor / " + description)
	return condition


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func run() -> void:
	await frames(25)
	await test_layout()
	print("AUTO_MATERIAL_EDITOR checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func make_scene() -> String:
	var stem := "auto-material-fixture-%d" % Time.get_ticks_usec()
	var stage := Node3D.new()
	root.add_child(stage)
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.storage_path = "res://" + stem
	terrain.water_enabled = false
	stage.add_child(terrain)
	terrain.owner = stage
	if not terrain.create_flat(Vector2i.ONE, 64, 64) or terrain.save_terrain() != OK:
		stage.free()
		return ""
	var packed := PackedScene.new()
	var pack_error := packed.pack(stage)
	stage.free()
	var path := "res://" + stem + ".tscn"
	return path if pack_error == OK and ResourceSaver.save(packed, path) == OK else ""


func test_layout() -> void:
	var path := make_scene()
	if not check(not path.is_empty(), "Create and save an isolated native terrain"):
		return
	EditorInterface.open_scene_from_path(path)
	await frames(35)
	var stage := EditorInterface.get_edited_scene_root()
	var terrain := stage.get_node_or_null("Terrain") as CrimsonTerrain if stage else null
	if not check(terrain != null, "Open the terrain in the editor"):
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await frames(25)
	var gui := EditorInterface.get_base_control()
	var tabs := gui.find_child("TerrainAuthoringTabs", true, false) as TabContainer
	var section := gui.find_child("TerrainAutoMaterialSection", true, false) as VBoxContainer
	if not check(tabs != null and section != null, "Find the native Auto Terrain Material section"):
		return
	var paint := tabs.get_node_or_null("Surface") as ScrollContainer
	var manage := tabs.get_node_or_null("Settings") as ScrollContainer
	if not check(paint != null and manage != null, "Find Paint and Manage tabs"):
		return
	tabs.current_tab = tabs.get_tab_idx_from_control(paint)
	await frames(3)
	check(tabs.get_tab_title(tabs.current_tab) == "Paint" and paint.is_ancestor_of(section), "Auto Terrain Material is in the Paint tab")
	var paint_tool := paint.find_child("TerrainPaintTool", true, false) as Control
	var paint_targets := paint.find_child("TerrainPaintPalette", true, false) as Control
	var foldout := section.get_parent() as FoldableContainer
	check(paint_tool != null and paint_targets != null and foldout != null and foldout.folded
		and foldout.get_global_rect().position.y >= paint_targets.get_global_rect().end.y,
		"Advanced automatic placement rules start collapsed below the paint workflow")
	if foldout:
		foldout.folded = false
	await frames(3)
	check(manage.find_child("TerrainAutoTerrainMaterial", true, false) == null, "Manage has no duplicate material slot")
	var picker := section.find_child("TerrainAutoTerrainMaterial", true, false) as EditorResourcePicker
	var edit := section.find_child("EditAutoTerrainMaterial", true, false) as Button
	var status := section.find_child("TerrainAutoMaterialStatus", true, false) as Label
	var legacy := section.find_child("TerrainExistingAutoRules", true, false) as FoldableContainer
	if not check(picker != null and edit != null and status != null and legacy != null, "Find the picker, edit button, empty-state message, and older terrain rules"):
		return
	check(picker.base_type == "CrimsonTerrainAutoMaterial" and picker.editable, "The picker accepts the native terrain profile")
	check(terrain.auto_terrain_material == null and picker.edited_resource == null, "New terrain has an empty material slot")
	check(status.visible and not status.text.is_empty() and not edit.visible, "The empty slot explains setup and hides the edit action")
	check(not legacy.visible, "New terrain does not expose the old placement controls")

	var profile := CrimsonTerrainAutoMaterial.new()
	profile.resource_name = "Fixture Stone and Soil"
	picker.resource_changed.emit(profile)
	await frames(3)
	check(terrain.auto_terrain_material == profile and picker.edited_resource == profile, "Assigning in Paint updates the selected terrain")
	check(edit.visible and not status.visible and not legacy.visible, "An assigned profile has an edit action and hides the empty state")
	edit.pressed.emit()
	await frames(10)
	var inspector := EditorInterface.get_inspector()
	if not check(inspector.get_edited_object() == profile, "Edit opens the assigned profile in the real Inspector"):
		return
	await test_inspector(inspector, profile)

	picker.resource_changed.emit(null)
	await frames(3)
	check(terrain.auto_terrain_material == null and picker.edited_resource == null, "Clearing the picker unassigns the resource")
	check(status.visible and not edit.visible, "Clearing the picker restores the empty state")
	var undo_manager := EditorInterface.get_editor_undo_redo()
	var history := undo_manager.get_history_undo_redo(undo_manager.get_object_history_id(terrain))
	if check(history.undo(), "Unassigning a profile is undoable"):
		await frames(3)
		check(terrain.auto_terrain_material == profile and picker.edited_resource == profile and edit.visible, "Undo restores the resource and dock controls")
		check(history.redo(), "Unassigning a profile can be redone")
		await frames(3)
		check(terrain.auto_terrain_material == null and status.visible and not edit.visible, "Redo restores the unassigned dock state")

	terrain.set("unassigned_ground_grid", false)
	terrain.auto_material_enabled = true
	EditorInterface.get_selection().clear()
	await frames(2)
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	await frames(10)
	check(legacy.visible and legacy.folded and status.text.contains("existing terrain rules"), "Existing terrain rules are available in a collapsed section")


func test_inspector(inspector: EditorInspector, profile: CrimsonTerrainAutoMaterial) -> void:
	var rows := property_rows(inspector, profile)
	if not check(rows.has(&"base_material") and rows.has(&"far_blend"), "The real Inspector shows material and blending settings"):
		return
	check(rows[&"base_material"].get_label() == "Base Ground" and rows[&"far_blend"].get_label() == "Distance Fade", "The custom Inspector applies the readable material labels")
	var surface := enclosing_section(rows[&"base_material"])
	check(surface != null and surface == enclosing_section(rows[&"rock_material"]) and surface == enclosing_section(rows[&"mud_material"]) and surface == enclosing_section(rows[&"ground_cover_material"]), "All four materials share one group")
	check(surface != enclosing_section(rows[&"pattern_scale"]) and enclosing_section(rows[&"pattern_scale"]) != enclosing_section(rows[&"far_blend"]), "Blending has its own group and keeps advanced settings separate")
	check(not rows.has(&"slope_degrees") and not rows.has(&"shore_height") and not rows.has(&"ground_cover_amount"), "Placement controls are hidden until their corresponding materials are supplied")
	profile.rock_material = LegacySpecularMaterial3D.new()
	profile.mud_material = LegacySpecularMaterial3D.new()
	profile.ground_cover_material = LegacySpecularMaterial3D.new()
	await frames(10)
	rows = property_rows(inspector, profile)
	if not check(rows.has(&"slope_degrees") and rows.has(&"shore_height") and rows.has(&"ground_cover_amount"), "Adding materials reveals the relevant placement controls"):
		return
	check(not rows.has(&"rock_elevation"), "Rock height controls remain hidden when elevation placement is off")
	var slope: EditorProperty = rows[&"slope_degrees"]
	var captions := PackedStringArray()
	for control in slope.find_children("*", "EditorSpinSlider", true, false):
		captions.append(control.call("get_label"))
	check(captions == PackedStringArray(["Starts", "Full"]), "The slope range explains the start and full-coverage angles")
	profile.rock_elevation_enabled = true
	await frames(10)
	rows = property_rows(inspector, profile)
	check(rows.has(&"rock_elevation") and enclosing_section(rows[&"rock_elevation"]) == enclosing_section(rows[&"slope_degrees"]), "Enabling elevation reveals it alongside the other cliff rock rules")


func property_rows(inspector: EditorInspector, target: Object) -> Dictionary:
	var result := {}
	for child in inspector.find_children("*", "EditorProperty", true, false):
		var property := child as EditorProperty
		if property.get_edited_object() == target:
			result[property.get_edited_property()] = property
	return result


func enclosing_section(property: EditorProperty) -> Node:
	var ancestor := property.get_parent()
	while ancestor != null and not ancestor.is_class("EditorInspectorSection"):
		ancestor = ancestor.get_parent()
	return ancestor
