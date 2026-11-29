extends SceneTree

# Exercise the first native scene save at the stock streaming-world size.
const PROJECT_NAME := "Crimson Landscape Editor Test"
const WORLD_SIZE := Vector2i(2000, 2000)
const CELL_SIZE := 125
const CELLS := Vector2i(16, 16)
const HEIGHT_SEGMENTS := 128
const TARGET := Vector3(31.25, 0, 31.25)
const PLAY_BUILD_COUNT := &"landscape_save_fixture_build_count"

var failures := 0
var assertions := 0
var terrain: CrimsonTerrain
var editor: Control
var folder := ""


func _initialize() -> void:
	_run.call_deferred()


func _check(value: bool, message: String) -> bool:
	assertions += 1
	print("PASS " if value else "FAIL ", message)
	if not value:
		failures += 1
	return value


func _frames(count: int) -> void:
	for frame in count:
		await process_frame


func _elapsed(label: String, started: int) -> void:
	print("TIMING %s ms=%d" % [label, Time.get_ticks_msec() - started])


func _fixture_world() -> StreamingWorld:
	return EditorInterface.get_edited_scene_root() as StreamingWorld


func _make_empty_scene(path: String, storage: String = "") -> bool:
	var world := StreamingWorld.new()
	world.name = "LandscapeSaveFixture"
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = folder.path_join("terrain") if storage.is_empty() else storage
	world.add_child(ground)
	ground.owner = world
	var packed := PackedScene.new()
	var saved := packed.pack(world) == OK and ResourceSaver.save(packed, path) == OK
	world.free()
	return saved


func _control(control_name: String) -> Node:
	return editor.find_child(control_name, true, false)


func _tile_count() -> int:
	var count := 0
	for file in DirAccess.get_files_at(terrain.storage_path):
		if file.begins_with("cell_") and file.ends_with(".scn"):
			count += 1
	return count


func _height_sample() -> float:
	var index := 32 * (CELLS.x * HEIGHT_SEGMENTS + 1) + 32
	return terrain.get_heights()[index]


func _stroke() -> bool:
	var view := EditorInterface.get_editor_viewport_3d(0)
	var camera := view.get_camera_3d()
	var container := view.get_parent()
	var input_surface := container.get_parent().get_child(container.get_index() + 1) as Control
	if input_surface == null:
		return false
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 75
	var target := terrain.to_global(TARGET)
	camera.global_position = target + Vector3.UP * 140
	camera.look_at(target, Vector3.FORWARD)
	var pixel := camera.unproject_position(target)
	if not Rect2(Vector2.ZERO, input_surface.size).has_point(pixel):
		return false
	for down: bool in [true, false]:
		var event := InputEventMouseButton.new()
		event.button_index = MOUSE_BUTTON_LEFT
		event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
		event.pressed = down
		event.position = pixel
		event.global_position = input_surface.get_global_rect().position + pixel
		input_surface.gui_input.emit(event)
	return true


func _inspect_tiles(near_path: String, far_path: String, ground_path: String) -> void:
	var ground := ResourceLoader.load(ground_path) as ShaderMaterial
	if not _check(ground != null, "Load the shared external ground material from disk"):
		return
	for path: String in [near_path, far_path]:
		var resource := ResourceLoader.load(path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
		if not _check(resource != null, "Load %s as a baked cell scene" % path.get_file()):
			continue
		var tile := resource.instantiate()
		var surface := tile.get_node_or_null(^"Terrain") as MeshInstance3D
		var collision := tile.get_node_or_null(^"TerrainBody/TerrainCollision") as CollisionShape3D
		if _check(surface != null and surface.mesh != null and surface.mesh.get_surface_count() == 1, "Baked cell has an intact render mesh"):
			_check(surface.mesh.surface_get_material(0) == ground, "Baked cell resolves the same external ground material instance")
			_check(surface.mesh.surface_get_array_len(0) == (HEIGHT_SEGMENTS + 1) ** 2, "Baked cell keeps the full authored vertex sampling")
		if _check(collision != null and collision.shape is ConcavePolygonShape3D, "Baked cell has its matching terrain collider") and surface != null and surface.mesh != null:
			var expected := surface.mesh.create_trimesh_shape()
			var actual := collision.shape as ConcavePolygonShape3D
			_check(expected != null and var_to_bytes(actual.get_faces()) == var_to_bytes(expected.get_faces()),
				"Baked cell keeps the exact snapped face coordinates and triangle order")
		tile.free()


func _test_independent_baked_colliders() -> void:
	var shapes: Array[ConcavePolygonShape3D] = []
	for cell in [CELLS - Vector2i.ONE, CELLS - Vector2i(2, 1)]:
		var path := terrain.get_cell_scene_path(cell)
		var resource := ResourceLoader.load(path, "PackedScene") as PackedScene
		if not _check(resource != null, "Load a flat tile using the ordinary resource cache"):
			return
		var tile := resource.instantiate()
		var collider := tile.get_node_or_null(^"TerrainBody/TerrainCollision") as CollisionShape3D
		var shape := collider.shape as ConcavePolygonShape3D if collider != null else null
		if _check(shape != null and shape.resource_path.begins_with(path + "::"), "Each flat tile owns its collider as a local subresource"):
			shapes.append(shape)
		tile.free()
	if shapes.size() == 2:
		_check(shapes[0] != shapes[1] and var_to_bytes(shapes[0].get_faces()) == var_to_bytes(shapes[1].get_faces()),
			"Identical baked tile geometry loads as two independent collider resources")


func _test_fractional_collision_with_hole() -> void:
	const QUADS := 63
	const STRIDE := QUADS + 1
	const HOLE := Vector2i(15, 21)
	var ground := CrimsonTerrain.new()
	ground.storage_path = folder.path_join("fractional-collision")
	ground.water_enabled = false
	root.add_child(ground)
	if not _check(ground.create_flat(Vector2i.ONE, 40, QUADS), "Create a tile with fractional sample spacing"):
		ground.free()
		return
	var heights := ground.get_heights()
	for z in STRIDE:
		for x in STRIDE:
			heights[z * STRIDE + x] = ((x * 13 + z * 7) % 17) * 0.020019 - 0.2
	ground.set_heights(heights)
	var visibility := PackedByteArray()
	visibility.resize(STRIDE * STRIDE)
	visibility[HOLE.y * STRIDE + HOLE.x] = 255
	ground.set_visibility_edit_layer_state({
		"version": 1, "sample_size": Vector2i(STRIDE, STRIDE), "base": {Vector2i.ZERO: visibility},
	})
	if not _check(ground.is_height_quad_hidden(HOLE) and ground.save_terrain() == OK, "Bake a rugged fractional tile with a native visibility cut"):
		ground.free()
		return
	var resource := ResourceLoader.load(ground.get_cell_scene_path(Vector2i.ZERO), "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if not _check(resource != null, "Load the fractional tile and its collision from disk"):
		ground.free()
		return
	var tile := resource.instantiate()
	var surface := tile.get_node_or_null(^"Terrain") as MeshInstance3D
	var collider := tile.get_node_or_null(^"TerrainBody/TerrainCollision") as CollisionShape3D
	if _check(surface != null and surface.mesh != null and collider != null and collider.shape is ConcavePolygonShape3D,
			"Preserve the terrain mesh and exact concave collision format"):
		var arrays := surface.mesh.surface_get_arrays(0)
		var render_indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
		var hole_offset := (HOLE.y * QUADS + HOLE.x) * 6
		var filtered_indices := render_indices.slice(0, hole_offset)
		filtered_indices.append_array(render_indices.slice(hole_offset + 6))
		arrays[Mesh.ARRAY_INDEX] = filtered_indices
		var reference := ArrayMesh.new()
		reference.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
		var expected := reference.create_trimesh_shape()
		var actual := collider.shape as ConcavePolygonShape3D
		_check(render_indices.size() == QUADS * QUADS * 6 and expected != null and
			var_to_bytes(actual.get_faces()) == var_to_bytes(expected.get_faces()),
			"Filtered collision exactly matches the old face expansion for fractional positions, rugged heights, and the missing quad")
	tile.free()
	ground.free()


func _install_play_build_probe() -> String:
	var directory := folder.path_join("play-build-probe")
	if DirAccess.make_dir_recursive_absolute(directory) != OK:
		return ""
	var script := FileAccess.open(directory.path_join("probe.gd"), FileAccess.WRITE)
	if script == null:
		return ""
	script.store_string("""@tool
extends EditorPlugin

func _build() -> bool:
	var key := &"landscape_save_fixture_build_count"
	Engine.set_meta(key, int(Engine.get_meta(key, 0)) + 1)
	return false
""")
	script.close()

	var config := ConfigFile.new()
	config.set_value("plugin", "name", "Landscape Save Fixture")
	config.set_value("plugin", "script", "probe.gd")
	var plugin := directory.path_join("plugin.cfg")
	if config.save(plugin) != OK:
		return ""
	EditorInterface.set_plugin_enabled(plugin, true)
	return plugin if EditorInterface.is_plugin_enabled(plugin) else ""


func _play_with_scene_autosave() -> void:
	var settings := EditorInterface.get_editor_settings()
	const setting := "run/auto_save/save_before_running"
	var previous_value: Variant = settings.get_setting(setting)
	settings.set_setting(setting, true)
	EditorInterface.play_current_scene()
	settings.set_setting(setting, previous_value)


func _dismiss_save_warning(message: String = "Could not save terrain") -> void:
	for item in EditorInterface.get_base_control().find_children("*", "AcceptDialog", true, false):
		var dialog := item as AcceptDialog
		if dialog.visible and dialog.dialog_text.contains(message):
			dialog.hide()


func _test_play_with_failed_background_save(path: String, original_hash: String, ground: CrimsonTerrain) -> void:
	var clean_path := folder.path_join("clean-play-target.tscn")
	var clean_scene := Node3D.new()
	var packed := PackedScene.new()
	var prepared := packed.pack(clean_scene) == OK and ResourceSaver.save(packed, clean_path) == OK
	clean_scene.free()
	if not _check(prepared, "Prepare a separate named scene for the Play test"):
		return
	EditorInterface.open_scene_from_path(clean_path)
	await _frames(20)
	var active_scene := EditorInterface.get_edited_scene_root()
	if _check(active_scene != null and active_scene.scene_file_path == clean_path, "Make the other scene the active Play target"):
		var builds := int(Engine.get_meta(PLAY_BUILD_COUNT, 0))
		_play_with_scene_autosave()
		_check(int(Engine.get_meta(PLAY_BUILD_COUNT, 0)) == builds and ground.has_unsaved_changes() and
			FileAccess.get_sha256(path) == original_hash,
			"Play waits when Save All fails in a different open terrain scene")
		_dismiss_save_warning()
	EditorInterface.open_scene_from_path(path)
	await _frames(20)


func _test_failed_scene_save() -> void:
	var path := folder.path_join("save-error.tscn")
	var blocked_storage := folder.path_join("blocked-storage")
	var fixture := Node3D.new()
	fixture.name = "BeforeFailedSave"
	var blank := CrimsonTerrain.new()
	blank.name = "Terrain"
	blank.storage_path = blocked_storage
	blank.water_enabled = false
	fixture.add_child(blank)
	blank.owner = fixture
	var packed := PackedScene.new()
	var prepared := packed.pack(fixture) == OK and ResourceSaver.save(packed, path) == OK
	fixture.free()
	if not _check(prepared, "Save the original scene before adding terrain changes"):
		return
	var blocker := FileAccess.open(blocked_storage, FileAccess.WRITE)
	if not _check(blocker != null, "Create an obstruction at the isolated terrain storage path"):
		return
	blocker.store_string("Blocked terrain storage")
	blocker.close()
	var original_hash := FileAccess.get_sha256(path)
	EditorInterface.open_scene_from_path(path)
	await _frames(20)
	var scene := EditorInterface.get_edited_scene_root()
	var ground := scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene != null else null
	if not _check(ground != null and ground.create_flat(Vector2i.ONE, 63, 63), "Create terrain in the scene with blocked storage"):
		return
	var before_heights := ground.get_heights()
	var changed_heights := before_heights.duplicate()
	changed_heights[31 * 64 + 31] = 3.125
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(ground))
	manager.create_action("Edit terrain before failed save", UndoRedo.MERGE_DISABLE, ground)
	manager.add_do_method(ground, &"set_heights", changed_heights)
	manager.add_undo_method(ground, &"set_heights", before_heights)
	manager.commit_action()
	var version := history.get_version()
	var save_error := EditorInterface.save_scene()
	_check(save_error != OK and FileAccess.get_sha256(path) == original_hash and ground.has_unsaved_changes(),
		"Failed terrain storage reports an error and leaves the scene file and pending changes intact")
	_check(FileAccess.get_file_as_string(blocked_storage) == "Blocked terrain storage" and
		not FileAccess.file_exists(blocked_storage.path_join("heightfield.res")),
		"Failed terrain save leaves the obstructing file and external data untouched")
	_check(EditorInterface.get_edited_scene_root() == scene and history.get_version() == version and
		history.undo() and ground.get_heights() == before_heights and history.redo() and ground.get_heights() == changed_heights,
		"Undo and Redo remain available for the terrain edit after the failed save")
	var plugin := _install_play_build_probe()
	if _check(not plugin.is_empty(), "Install an isolated build probe that prevents game subprocesses"):
		_dismiss_save_warning()
		_play_with_scene_autosave()
		_check(int(Engine.get_meta(PLAY_BUILD_COUNT, 0)) == 0 and not EditorInterface.is_playing_scene() and
			ground.has_unsaved_changes() and FileAccess.get_sha256(path) == original_hash,
			"Play stops before build when autosave cannot write the terrain")
		_dismiss_save_warning()
		await _test_play_with_failed_background_save(path, original_hash, ground)
	if _check(DirAccess.remove_absolute(ProjectSettings.globalize_path(blocked_storage)) == OK, "Remove the obstruction inside the test folder"):
		_check(EditorInterface.save_scene() == OK and not ground.has_unsaved_changes() and
			FileAccess.file_exists(blocked_storage.path_join("heightfield.res")) and FileAccess.get_sha256(path) != original_hash,
			"Retrying scene save persists the terrain and clears the pending changes")
		if not plugin.is_empty():
			var preceding_builds := int(Engine.get_meta(PLAY_BUILD_COUNT, 0))
			manager.create_action("Edit terrain before Play retry", UndoRedo.MERGE_DISABLE, ground)
			manager.add_do_method(ground, &"set_heights", before_heights)
			manager.add_undo_method(ground, &"set_heights", changed_heights)
			manager.commit_action()
			if _check(ground.has_unsaved_changes(), "Create a pending terrain change before the Play retry"):
				_play_with_scene_autosave()
				_check(int(Engine.get_meta(PLAY_BUILD_COUNT, 0)) == preceding_builds + 1 and
					not ground.has_unsaved_changes() and not EditorInterface.is_playing_scene(),
					"Play reaches build only after a successful terrain autosave")
	if not plugin.is_empty():
		EditorInterface.set_plugin_enabled(plugin, false)


func _test_primary_scene_write_rollback() -> void:
	var scene_path := folder.path_join("normal-save.tscn")
	var scene_backup := folder.path_join("normal-save-backup.tscn")
	var storage := folder.path_join("normal-save-data")
	if not _check(_make_empty_scene(scene_path, storage), "Prepare an isolated scene for a primary scene file write failure"):
		return
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(20)
	var world := _fixture_world()
	var ground := world.get_node_or_null(^"Terrain") as CrimsonTerrain if world != null else null
	if not _check(ground != null and ground.create_flat(Vector2i.ONE, CELL_SIZE, 63) and EditorInterface.save_scene() == OK,
			"Save a one-component terrain and its original bake"):
		return
	var heightfield_path := storage.path_join("heightfield.res")
	var first_tile := ground.get_cell_scene_path(Vector2i.ZERO)
	var original_scene := FileAccess.get_sha256(scene_path)
	var original_heights := FileAccess.get_sha256(heightfield_path)
	var original_tile := FileAccess.get_sha256(first_tile)
	if not _check(ground.extend_to_region(Rect2i(1, 0, 1, 1)) == OK and ground.get_cell_count() == Vector2i(2, 1),
			"Expand the authored component grid so the pending heightfield and saved scene layout differ"):
		return
	var added_tile := ground.get_cell_scene_path(Vector2i(1, 0))
	if not _check(DirAccess.rename_absolute(scene_path, scene_backup) == OK and DirAccess.make_dir_absolute(scene_path) == OK,
			"Obstruct the primary scene path while keeping its original file recoverable"):
		return
	var error := EditorInterface.save_scene()
	if not _check(DirAccess.remove_absolute(scene_path) == OK and DirAccess.rename_absolute(scene_backup, scene_path) == OK,
			"Put the original scene file back after testing the write failure"):
		return
	_check(error != OK and ground.has_unsaved_changes() and ground.get_cell_count() == Vector2i(2, 1) and \
		FileAccess.get_sha256(scene_path) == original_scene and FileAccess.get_sha256(heightfield_path) == original_heights and \
		FileAccess.get_sha256(first_tile) == original_tile and not FileAccess.file_exists(added_tile),
		"A primary scene write failure keeps the edit pending and restores the original heightfield and cells")
	_dismiss_save_warning("Error while saving")
	var saved := ResourceLoader.load(scene_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if _check(saved != null, "Reload the original scene file to check its terrain references"):
		var reopened := saved.instantiate()
		root.add_child(reopened)
		var original_terrain := reopened.get_node_or_null(^"Terrain") as CrimsonTerrain
		_check(original_terrain != null and original_terrain.get_cell_count() == Vector2i.ONE and original_terrain.get_heights().size() == 64 * 64,
			"The saved scene can still load its matching one-component heightfield")
		reopened.free()
	if OS.get_name() == "Windows":
		var read_lock := FileAccess.open(scene_path, FileAccess.READ)
		if _check(read_lock != null, "Hold a Windows read lock across the final safe-save replacement"):
			var locked_error := EditorInterface.save_scene()
			read_lock.close()
			_check(locked_error == ERR_FILE_CANT_WRITE and ground.has_unsaved_changes() and \
				FileAccess.get_sha256(scene_path) == original_scene and FileAccess.get_sha256(heightfield_path) == original_heights and \
				not FileAccess.file_exists(added_tile), "A failed Windows safe-save replacement reports the error and also restores the bake")
			_dismiss_save_warning("Can't open file for writing")
	_check(EditorInterface.save_scene() == OK and not ground.has_unsaved_changes() and FileAccess.file_exists(added_tile) and \
		FileAccess.get_sha256(scene_path) != original_scene and FileAccess.get_sha256(heightfield_path) != original_heights,
		"Retry normal Save commits the expanded scene and bake together")


func _test_scene_save_as_isolation() -> void:
	const SAMPLE := 18 * 127 + 23
	const FAR_CELL := Vector2i(1, 0)
	var source_path := folder.path_join("save-as-source.tscn")
	var source_storage := folder.path_join("save-as-source-data")
	var child_storage := folder.path_join("save-as-child-data")
	var prefab_path := folder.path_join("save-as-prefab.tscn")
	var prefab_storage := folder.path_join("save-as-prefab-data")
	var copy_path := folder.path_join("save-as-copy.tscn")
	var blocked_path := folder.path_join("save-as-blocked.tscn")
	var prefab_root := CrimsonTerrain.new()
	prefab_root.name = "TerrainPrefab"
	prefab_root.storage_path = prefab_storage
	prefab_root.water_enabled = false
	root.add_child(prefab_root)
	var prefab := PackedScene.new()
	var prefab_saved := prefab_root.create_flat(Vector2i.ONE, 63, 63) and prefab_root.save_terrain() == OK and \
		prefab.pack(prefab_root) == OK and ResourceSaver.save(prefab, prefab_path) == OK
	prefab_root.free()
	if not _check(prefab_saved, "Prepare a separate terrain prefab referenced by the source scene"):
		return
	prefab = ResourceLoader.load(prefab_path) as PackedScene
	if not _check(prefab != null, "Load the terrain prefab as an external scene reference"):
		return
	var fixture := CrimsonTerrain.new()
	fixture.name = "TerrainRoot"
	fixture.storage_path = source_storage
	fixture.water_enabled = false
	var child := CrimsonTerrain.new()
	child.name = "LocalTerrain"
	child.storage_path = child_storage
	child.water_enabled = false
	fixture.add_child(child)
	child.owner = fixture
	var instance := prefab.instantiate()
	fixture.add_child(instance)
	instance.owner = fixture
	var packed := PackedScene.new()
	var source_saved := packed.pack(fixture) == OK and ResourceSaver.save(packed, source_path) == OK
	fixture.free()
	if not _check(source_saved and DirAccess.make_dir_absolute(blocked_path) == OK, "Prepare the source scene and an obstructed Save As destination"):
		return
	EditorInterface.open_scene_from_path(source_path)
	await _frames(20)
	var ground := EditorInterface.get_edited_scene_root() as CrimsonTerrain
	var local_child := ground.get_node_or_null(^"LocalTerrain") as CrimsonTerrain if ground != null else null
	var nested := ground.get_node_or_null(^"TerrainPrefab") as CrimsonTerrain if ground != null else null
	if not _check(ground != null and local_child != null and nested != null and ground.create_flat(Vector2i(2, 1), 63, 63) and \
			local_child.create_flat(Vector2i.ONE, 63, 63), "Author the scene root and local child terrains alongside the prefab"):
		return
	var heights := ground.get_heights()
	heights[SAMPLE] = 1.25
	ground.set_heights(heights)
	if not _check(EditorInterface.save_scene() == OK, "Save the authored terrains at their configured original storage paths"):
		return
	var source_heightfield := source_storage.path_join("heightfield.res")
	var source_tile := ground.get_cell_scene_path(FAR_CELL)
	var source_hash := FileAccess.get_sha256(source_path)
	var height_hash := FileAccess.get_sha256(source_heightfield)
	var tile_hash := FileAccess.get_sha256(source_tile)
	var prefab_heightfield := prefab_storage.path_join("heightfield.res")
	var prefab_hash := FileAccess.get_sha256(prefab_heightfield)
	ground.set_cell_preview_visible(FAR_CELL, false)
	heights[SAMPLE] = 4.75
	ground.set_heights(heights)
	var preceding_directories := DirAccess.get_directories_at(folder)
	EditorInterface.save_scene_as(blocked_path, false)
	_check(ground.scene_file_path == source_path and ground.storage_path == source_storage and local_child.storage_path == child_storage and \
		ground.has_unsaved_changes() and ground.get_heights()[SAMPLE] == 4.75,
		"A failed Save As restores both authoring storage paths and keeps the pending stroke")
	_check(DirAccess.get_directories_at(folder) == preceding_directories and FileAccess.get_sha256(source_heightfield) == height_hash and \
		FileAccess.get_sha256(source_path) == source_hash, "Save As rollback removes only the staged copies and keeps the source files intact")
	_dismiss_save_warning("Error while saving")
	EditorInterface.save_scene_as(copy_path, false)
	if not _check(ground.scene_file_path == copy_path and ground.storage_path != source_storage and local_child.storage_path != child_storage and \
			ground.storage_path != local_child.storage_path and not ground.has_unsaved_changes(),
			"Retry Save As creates independent terrain stores for the scene root and local child"):
		return
	_check(nested.storage_path == prefab_storage and nested.scene_file_path == prefab_path and \
		FileAccess.get_sha256(prefab_heightfield) == prefab_hash, "Save As preserves the external terrain prefab and its source data")
	var copied_tile := ground.get_cell_scene_path(FAR_CELL)
	var copy_uid := ResourceLoader.get_resource_uid(copied_tile)
	_check(copy_uid > 0 and copy_uid != ResourceLoader.get_resource_uid(source_tile) and \
		FileAccess.file_exists(ground.get_distant_heightfield_path()) and FileAccess.file_exists(ground.storage_path.path_join("foliage.res")),
		"Save As bakes the unloaded authored cell with a fresh UID and writes the distant terrain and foliage sidecars")
	var cell := ResourceLoader.load(copied_tile, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if _check(cell != null, "Load the copied cell as an independent packed scene"):
		var baked := cell.instantiate()
		var surface := baked.get_node_or_null(^"Terrain") as MeshInstance3D
		var material := surface.mesh.surface_get_material(0) if surface != null and surface.mesh != null else null
		_check(material != null and material.resource_path == ground.storage_path.path_join("ground_material.res"),
			"The copied cell resolves the copy's ground material")
		baked.free()
	heights[SAMPLE] = 6.5
	ground.set_heights(heights)
	_check(EditorInterface.save_scene() == OK and FileAccess.get_sha256(source_path) == source_hash and \
		FileAccess.get_sha256(source_heightfield) == height_hash and FileAccess.get_sha256(source_tile) == tile_hash,
		"Editing and saving the copy leaves the original scene, heightfield, and baked cell bytes intact")
	EditorInterface.close_scene()
	await _frames(5)
	EditorInterface.open_scene_from_path(source_path)
	await _frames(20)
	var reopened := EditorInterface.get_edited_scene_root() as CrimsonTerrain
	_check(reopened != null and reopened.storage_path == source_storage and reopened.get_heights()[SAMPLE] == 1.25,
		"Reopening the original restores the original height instead of the copied edit")


func _test_first_save_default_storage() -> void:
	const LEGACY_STORE := "res://world/terrain"
	const LEGACY_FOLIAGE := LEGACY_STORE + "/foliage.res"
	var marker := Resource.new()
	marker.set_meta(&"foliage_version", 2)
	marker.set_meta(&"foliage_chunks", {Vector2i.ZERO: {0: PackedVector3Array([Vector3.ONE, Vector3.UP, Vector3.ZERO])}})
	if not _check(not FileAccess.file_exists(LEGACY_FOLIAGE) and DirAccess.make_dir_recursive_absolute(LEGACY_STORE) == OK and \
			ResourceSaver.save(marker, LEGACY_FOLIAGE) == OK, "Place an existing foliage sidecar at the unclaimed legacy default path"):
		return
	var legacy_hash := FileAccess.get_sha256(LEGACY_FOLIAGE)
	var scene_path := folder.path_join("fresh-terrains.tscn")
	var configured_store := folder.path_join("configured-terrain")
	var world := Node3D.new()
	world.name = "FreshTerrains"
	EditorInterface.add_root_node(world)
	if not _check(EditorInterface.get_edited_scene_root() == world, "Create a genuinely unnamed scene for new terrain stores"):
		world.free()
		return
	var authored: Array[CrimsonTerrain] = []
	for i in 4:
		var ground := CrimsonTerrain.new()
		ground.name = "Terrain%d" % i
		ground.water_enabled = false
		ground.position.x = i * 150.0
		if i == 2:
			ground.storage_path = configured_store
		world.add_child(ground)
		ground.owner = world
		var count := Vector2i(2, 1) if i == 1 else Vector2i.ONE
		if not _check(ground.create_flat(count, 63, 63), "Create terrain %d with its own authored grid" % i):
			return
		var heights := ground.get_heights()
		heights[23] = (i + 1) * 1.25
		ground.set_heights(heights)
		authored.append(ground)
	_check(authored[0].get_foliage_chunks().is_empty() and authored[1].get_foliage_chunks().is_empty(),
		"New default terrains do not load foliage from the unclaimed legacy store")
	var common_default := authored[0].storage_path
	if not _check(authored[1].storage_path == common_default and authored[3].save_terrain() == OK and authored[3].storage_path != common_default,
			"An explicit Terrain Save safely reserves storage before the scene has a filename"):
		return
	var standalone_store := authored[3].storage_path
	EditorInterface.save_scene_as(scene_path, false)
	if not _check(world.scene_file_path == scene_path and authored[0].storage_path != common_default and authored[1].storage_path != common_default and \
			authored[0].storage_path != authored[1].storage_path and authored[2].storage_path == configured_store and authored[3].storage_path == standalone_store,
			"First Scene Save separates two default terrains and keeps explicitly configured and already baked stores"):
		return
	var left_path := authored[0].storage_path
	var right_path := authored[1].storage_path
	_check(FileAccess.get_sha256(LEGACY_FOLIAGE) == legacy_hash, "The first save leaves the existing legacy foliage bytes intact")
	if not _check(EditorInterface.close_scene() == OK, "Close the newly authored scene after the first save"):
		return
	await _frames(5)
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(20)
	world = EditorInterface.get_edited_scene_root() as Node3D
	var left := world.get_node_or_null(^"Terrain0") as CrimsonTerrain if world != null else null
	var right := world.get_node_or_null(^"Terrain1") as CrimsonTerrain if world != null else null
	_check(left != null and right != null and left.storage_path == left_path and right.storage_path == right_path and \
		left.get_heights().size() == 64 * 64 and left.get_heights()[23] == 1.25 and \
		right.get_heights().size() == 127 * 64 and right.get_heights()[23] == 2.50,
		"Reopen both default terrains with their distinct grid dimensions and sampled heights")


func _terrain_branch_dialog() -> Node:
	for dialog in root.find_children("*", "EditorFileDialog", true, false):
		for connection in dialog.get_signal_connection_list(&"file_selected"):
			var callback: Callable = connection["callable"]
			if String(callback.get_method()).contains("_new_scene_from"):
				return dialog
	return null


func _test_scene_branch_uses_pending_terrain() -> void:
	const SAMPLE := 18 * 64 + 23
	var source_path := folder.path_join("branch-source.tscn")
	var source_store := folder.path_join("branch-source-terrain")
	var branch_path := folder.path_join("extracted-terrain.tscn")
	var blocked_path := folder.path_join("blocked-branch.tscn")
	if not _check(_make_empty_scene(source_path, source_store) and DirAccess.make_dir_absolute(blocked_path) == OK,
			"Prepare a saved source scene and an obstructed branch destination"):
		return
	EditorInterface.open_scene_from_path(source_path)
	await _frames(20)
	var world := _fixture_world()
	var ground := world.get_node_or_null(^"Terrain") as CrimsonTerrain if world != null else null
	if not _check(ground != null and ground.create_flat(Vector2i.ONE, CELL_SIZE, 63), "Author the original terrain branch"):
		return
	var heights := ground.get_heights()
	heights[SAMPLE] = 1.25
	ground.set_heights(heights)
	if not _check(EditorInterface.save_scene() == OK, "Save the earlier terrain stroke in the source scene"):
		return
	var source_heightfield := source_store.path_join("heightfield.res")
	var source_hash := FileAccess.get_sha256(source_heightfield)
	var source_scene_hash := FileAccess.get_sha256(source_path)
	heights[SAMPLE] = 7.75
	ground.set_heights(heights)
	var source_id := ground.get_instance_id()
	var dialog := _terrain_branch_dialog()
	if not _check(dialog != null, "Find the native Save Branch as Scene dialog callback"):
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(ground)
	dialog.emit_signal(&"file_selected", blocked_path)
	_check(world.get_node_or_null(^"Terrain") == ground and ground.has_unsaved_changes() and ground.storage_path == source_store and \
		ground.get_heights()[SAMPLE] == 7.75 and not DirAccess.dir_exists_absolute(blocked_path.get_basename() + "_terrain") and \
		FileAccess.get_sha256(source_heightfield) == source_hash, "A blocked branch save preserves the live stroke, source bake and tree and removes the stage")
	_dismiss_save_warning("Error while saving")
	dialog.emit_signal(&"file_selected", branch_path)
	await _frames(5)
	var extracted := world.get_node_or_null(^"Terrain") as CrimsonTerrain
	if not _check(extracted != null and extracted.get_instance_id() != source_id and extracted.scene_file_path == branch_path and \
			extracted.storage_path != source_store and extracted.get_heights().size() > SAMPLE and extracted.get_heights()[SAMPLE] == 7.75,
			"Save Branch inserts the new scene instance with the pending stroke and its own baked files"):
		return
	_check(FileAccess.get_sha256(source_path) == source_scene_hash and FileAccess.get_sha256(source_heightfield) == source_hash,
		"Branch extraction keeps the saved source scene and terrain bytes intact")
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(extracted))
	_check(history != null and history.undo() and world.get_node_or_null(^"Terrain") == ground and ground.storage_path == source_store and \
		ground.has_unsaved_changes() and ground.get_heights()[SAMPLE] == 7.75,
		"Undo restores the live source node with its pending terrain stroke")
	_check(history != null and history.redo() and world.get_node_or_null(^"Terrain") == extracted and extracted.get_heights()[SAMPLE] == 7.75,
		"Redo restores the independent saved branch with the same stroke")


func _filesystem_duplicate(source: String, destination: String) -> bool:
	EditorInterface.get_resource_filesystem().update_file(source)
	await _frames(24)
	var dock := EditorInterface.get_file_system_dock()
	dock.navigate_to_path(source)
	await _frames(8)
	var selection: Control
	for tree in dock.find_children("*", "Tree", true, false):
		var item: TreeItem = tree.get_selected()
		if item != null and item.get_metadata(0) == source:
			selection = tree
			break
	if selection == null:
		for list in dock.find_children("*", "ItemList", true, false):
			for index in list.get_selected_items():
				if list.get_item_metadata(index) == source:
					selection = list
					break
	if selection == null:
		return false
	var event := InputEventKey.new()
	event.keycode = KEY_D
	event.pressed = true
	event.ctrl_pressed = true
	selection.emit_signal(&"gui_input", event)
	await _frames(4)
	for item in dock.find_children("*", "ConfirmationDialog", true, false):
		var dialog := item as ConfirmationDialog
		if not dialog.visible:
			continue
		for child in dialog.find_children("*", "LineEdit", true, false):
			var path := child as LineEdit
			if path.text != source.get_file():
				continue
			path.text = destination.get_file()
			path.text_changed.emit(path.text)
			dialog.get_ok_button().pressed.emit()
			await _frames(8)
			return true
	return false


func _test_filesystem_terrain_duplicate() -> void:
	const SAMPLE := 18 * 127 + 23
	var visible_fixture := "res://native-duplicate-%d" % Time.get_ticks_usec()
	var source_path := visible_fixture.path_join("tracked-source.tscn")
	var untracked_path := visible_fixture.path_join("untracked-source.tscn")
	var target_path := visible_fixture.path_join("tracked-copy.tscn")
	var untracked_target := visible_fixture.path_join("untracked-copy.tscn")
	var blocked_target := visible_fixture.path_join("failed-copy.tscn")
	var base := ResourceLoader.load(folder.path_join("save-as-source.tscn"), "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if not _check(base != null and DirAccess.make_dir_recursive_absolute(visible_fixture) == OK and ResourceSaver.save(base, source_path) == OK,
			"Prepare a visible terrain scene in the native FileSystem Dock"):
		return
	EditorInterface.open_scene_from_path(source_path)
	await _frames(24)
	var source := EditorInterface.get_edited_scene_root() as CrimsonTerrain
	var source_child := source.get_node_or_null(^"LocalTerrain") as CrimsonTerrain if source != null else null
	var source_prefab := source.get_node_or_null(^"TerrainPrefab") as CrimsonTerrain if source != null else null
	if not _check(source != null and source_child != null and source_prefab != null and source.get_heights()[SAMPLE] == 1.25,
			"Open the tracked duplicate source with two local terrains and an external prefab"):
		return
	source._set_landscape_heightmap_layout({"bulk_components": Rect2i(0, 0, 2, 1), "independent_components": [Vector2i(1, 0)]})
	source.set_foliage_chunks({Vector2i.ZERO: {0: PackedVector3Array([Vector3.ONE, Vector3.UP, Vector3.ZERO])}})
	if not _check(EditorInterface.save_scene() == OK and ResourceLoader.get_resource_uid(source_path) > 0,
			"Save the tracked source layout, terrain samples and foliage"):
		return
	var uid_pattern := RegEx.create_from_string(' uid="uid://[^"]+"')
	var saved_text := FileAccess.get_file_as_string(source_path)
	var header := saved_text.get_slice("\n", 0)
	var untracked := FileAccess.open(untracked_path, FileAccess.WRITE)
	if not _check(untracked != null, "Prepare a saved source with no scene UID"):
		return
	untracked.store_string(uid_pattern.sub(header, "") + saved_text.substr(header.length()))
	untracked.close()
	if not _check(ResourceLoader.get_resource_uid(untracked_path) < 0, "The second source uses the untracked FileSystem copy path"):
		return
	var original_scene := FileAccess.get_sha256(source_path)
	var original_heightfield := source.storage_path.path_join("heightfield.res")
	var original_heights := FileAccess.get_sha256(original_heightfield)
	var foliage_file := ResourceLoader.load(source.storage_path.path_join("foliage.res"), "Resource", ResourceLoader.CACHE_MODE_IGNORE)
	if not _check(foliage_file != null, "Load the source's saved foliage snapshot"):
		return
	var saved_foliage: Dictionary = foliage_file.get_meta(&"foliage_chunks", {})
	var child_store := source_child.storage_path
	var child_heightfield := child_store.path_join("heightfield.res")
	var child_backup := child_store.path_join("heightfield.fixture-backup")
	var prefab_store := source_prefab.storage_path
	var prefab_scene := source_prefab.scene_file_path
	var prefab_hash := FileAccess.get_sha256(prefab_store.path_join("heightfield.res"))
	var pending := source.get_heights()
	pending[SAMPLE] = 7.75
	source.set_heights(pending)
	if not _check(DirAccess.rename_absolute(child_heightfield, child_backup) == OK, "Temporarily remove the second local terrain's saved heightfield"):
		return
	var requested := await _filesystem_duplicate(source_path, blocked_target)
	var restored := DirAccess.rename_absolute(child_backup, child_heightfield) == OK
	_check(requested and restored and not FileAccess.file_exists(blocked_target) and
		not DirAccess.dir_exists_absolute(blocked_target.get_basename() + "_terrain") and FileAccess.get_sha256(original_heightfield) == original_heights and
		source.has_unsaved_changes() and source.get_heights()[SAMPLE] == 7.75,
		"A failed detached duplicate leaves live edits and saved terrain untouched and rolls back the staged first terrain")
	if not _check(await _filesystem_duplicate(source_path, target_path) and FileAccess.file_exists(target_path) and
			await _filesystem_duplicate(untracked_path, untracked_target) and FileAccess.file_exists(untracked_target),
			"Duplicate both the tracked and untracked scene through the native FileSystem dialog"):
		return
	var copied_stores := PackedStringArray()
	for path in [target_path, untracked_target]:
		EditorInterface.open_scene_from_path(path)
		await _frames(22)
		var copied := EditorInterface.get_edited_scene_root() as CrimsonTerrain
		var copied_child := copied.get_node_or_null(^"LocalTerrain") as CrimsonTerrain if copied != null else null
		var copied_prefab := copied.get_node_or_null(^"TerrainPrefab") as CrimsonTerrain if copied != null else null
		if not _check(copied != null and copied_child != null and copied_prefab != null and copied.get_heights().size() > SAMPLE,
				"Reopen all the saved terrain nodes from %s" % path.get_file()):
			continue
		_check(copied.get_heights()[SAMPLE] == 1.25 and copied.storage_path != source.storage_path and
			copied_child.storage_path != child_store and copied._get_landscape_heightmap_layout() == source._get_landscape_heightmap_layout() and
			copied.get_foliage_chunks() == saved_foliage,
			"Copy the saved stroke, terrain page layout and foliage into independent local stores")
		copied_stores.append(copied.storage_path)
		_check(copied_prefab.storage_path == prefab_store and copied_prefab.scene_file_path == prefab_scene and
			FileAccess.get_sha256(prefab_store.path_join("heightfield.res")) == prefab_hash,
			"Keep the packed terrain prefab and its backing files shared")
		var changed := copied.get_heights()
		changed[SAMPLE] = 6.50
		copied.set_heights(changed)
		_check(EditorInterface.save_scene() == OK and FileAccess.get_sha256(source_path) == original_scene and
			FileAccess.get_sha256(original_heightfield) == original_heights and source.get_heights()[SAMPLE] == 7.75,
			"Saving an edited duplicate leaves the original saved files and pending stroke intact")
	_check(copied_stores.size() == 2 and copied_stores[0] != copied_stores[1],
		"The tracked and untracked duplicates also have independent data from each other")


func _request_scene_tree_duplicate(original: CrimsonTerrain) -> bool:
	var selection := EditorInterface.get_selection()
	selection.clear()
	selection.add_node(original)
	var docks := root.find_children("*", "SceneTreeDock", true, false)
	if docks.is_empty():
		return false
	var dock: Node = docks[0]
	var tree_editor: Node = dock.call(&"get_tree_editor")
	if tree_editor == null:
		return false
	tree_editor.emit_signal(&"rmb_pressed", Vector2(18, 18))
	var event := InputEventKey.new()
	event.keycode = KEY_D
	event.ctrl_pressed = true
	event.pressed = true
	for popup in dock.find_children("*", "PopupMenu", true, false):
		var menu := popup as PopupMenu
		for item in menu.get_item_count():
			var shortcut := menu.get_item_shortcut(item)
			if shortcut != null and shortcut.matches_event(event):
				menu.id_pressed.emit(menu.get_item_id(item))
				menu.hide()
				return true
	return false


func _find_duplicate_terrain(scene: Node, original: CrimsonTerrain) -> CrimsonTerrain:
	for child in scene.get_children():
		if child is CrimsonTerrain and child != original:
			return child as CrimsonTerrain
	return null


func _test_scene_tree_duplicate_terrain() -> void:
	const SAMPLE := 31 * 127 + 21
	var scene_path := folder.path_join("tree-duplicate.tscn")
	var source_store := folder.path_join("tree-duplicate-source")
	var prefab_path := folder.path_join("save-as-prefab.tscn")
	var prefab := ResourceLoader.load(prefab_path, "PackedScene") as PackedScene
	if not _check(prefab != null, "Load the external terrain prefab for Scene Tree Duplicate"):
		return
	var fixture := Node3D.new()
	fixture.name = "SceneTreeDuplicate"
	var ground := CrimsonTerrain.new()
	ground.name = "Terrain"
	ground.storage_path = source_store
	ground.water_enabled = false
	fixture.add_child(ground)
	ground.owner = fixture
	var marker := Node3D.new()
	marker.name = "OwnedMarker"
	ground.add_child(marker)
	marker.owner = fixture
	var external := prefab.instantiate()
	ground.add_child(external)
	external.owner = fixture
	var source_scene := PackedScene.new()
	var prepared := source_scene.pack(fixture) == OK and ResourceSaver.save(source_scene, scene_path) == OK
	fixture.free()
	if not _check(prepared, "Prepare the source node graph for native duplication"):
		return
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(20)
	var scene := EditorInterface.get_edited_scene_root()
	ground = scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene != null else null
	if not _check(ground != null and ground._create_landscape_from_data(Vector2i(2, 1), 63, 63, PackedFloat32Array(), {}, true),
			"Author a two-component landscape with height edit layers"):
		return
	var initial := ground.get_heights()
	initial[SAMPLE] = 1.25
	ground.set_heights(initial)
	if not _check(EditorInterface.save_scene() == OK, "Save the original terrain before the pending edits"):
		return
	var heightfile := source_store.path_join("heightfield.res")
	var original_hash := FileAccess.get_sha256(heightfile)
	var original_marker := ground.get_node(^"OwnedMarker")
	var original_prefab := ground.get_node(^"TerrainPrefab") as CrimsonTerrain
	var prefab_store := original_prefab.storage_path
	var live := initial.duplicate()
	live[SAMPLE] = 7.75
	ground.set_heights(live)
	var weights := Image.create_empty(127, 64, false, Image.FORMAT_R8)
	weights.set_pixel(21, 30, Color.RED)
	_check(ground.set_paint_target_image(&"layer_1", weights), "Add an unsaved independent paint target block")
	var visibility := PackedByteArray()
	visibility.resize(64 * 64)
	visibility[12 * 64 + 13] = 255
	ground.set_visibility_edit_layer_state({"version": 1, "sample_size": Vector2i(127, 64), "base": {Vector2i.ZERO: visibility}})
	var placements := {Vector2i.ZERO: {0: PackedVector3Array([Vector3.ONE, Vector3.UP, Vector3.ZERO])}}
	ground.apply_foliage_patch({Vector2i.ZERO: placements[Vector2i.ZERO], ^"OwnedMarker": placements})
	var inactive: Array[Vector2i] = [Vector2i(1, 0)]
	ground.set_inactive_terrain_components(inactive)
	ground.set_landscape_component_levels({Vector2i.ZERO: ^"OwnedMarker"})
	ground._set_landscape_heightmap_layout({"bulk_components": Rect2i(0, 0, 2, 1), "independent_components": [Vector2i.ZERO]})
	var layers_before := ground.get_height_edit_layer_state()
	var paint_before := ground.get_paint_weights()
	var visibility_before := ground.get_visibility_edit_layer_state()
	var foliage_before := ground.get_foliage_chunks()
	var mesh_foliage_before := ground.get_foliage_mesh_receivers()
	var directories_before := DirAccess.get_directories_at(folder)
	var manager := EditorInterface.get_editor_undo_redo()
	var history := manager.get_history_undo_redo(manager.get_object_history_id(ground))
	if not _check(_request_scene_tree_duplicate(ground), "Invoke native Scene Tree Duplicate from its menu"):
		return
	await _frames(5)
	var copied := _find_duplicate_terrain(scene, ground)
	if not _check(copied != null and copied.get_heights().size() > SAMPLE and copied.get_heights()[SAMPLE] == 7.75,
			"Scene Tree Duplicate captures the live pending sculpt"):
		return
	_check(copied.get_height_edit_layer_state() == layers_before and copied.get_paint_weights() == paint_before and
		copied.get_visibility_edit_layer_state() == visibility_before and copied.get_foliage_chunks() == foliage_before and
		copied.get_foliage_mesh_receivers() == mesh_foliage_before and copied.get_inactive_terrain_components() == inactive and
		copied.get_landscape_component_levels() == ground.get_landscape_component_levels() and
		copied._get_landscape_heightmap_layout() == ground._get_landscape_heightmap_layout(),
		"Duplicate preserves live layers, weights, visibility, both foliage receivers, topology and page layout")
	var copied_prefab := copied.get_node_or_null(^"TerrainPrefab") as CrimsonTerrain
	_check(copied_prefab != null and copied_prefab.scene_file_path == prefab_path and copied_prefab.storage_path == prefab_store and
		copied.get_node_or_null(^"OwnedMarker") != original_marker,
		"Duplicate copies local descendants and preserves the external packed terrain reference")
	_check(copied.storage_path.is_empty() and copied.has_unsaved_changes() and DirAccess.get_directories_at(folder) == directories_before and
		FileAccess.get_sha256(heightfile) == original_hash, "Duplicating leaves both terrains in memory and writes no backing files")
	_check(history != null and history.undo() and _find_duplicate_terrain(scene, ground) == null and
		scene.get_node(^"Terrain") == ground and ground.get_node(^"OwnedMarker") == original_marker and
		ground.get_node(^"TerrainPrefab") == original_prefab and ground.get_heights()[SAMPLE] == 7.75,
		"Undo removes only the copy and keeps the original node graph and pending stroke")
	_check(history != null and history.redo() and _find_duplicate_terrain(scene, ground) == copied and copied.get_heights()[SAMPLE] == 7.75,
		"Redo reinserts the same duplicate and its live terrain")
	var backup := folder.path_join("tree-duplicate-prior.tscn")
	if not _check(DirAccess.rename_absolute(scene_path, backup) == OK and DirAccess.make_dir_absolute(scene_path) == OK,
			"Prepare a write obstruction for the duplicate's first save"):
		return
	var first_save := EditorInterface.save_scene()
	var restored := DirAccess.remove_absolute(scene_path) == OK and DirAccess.rename_absolute(backup, scene_path) == OK
	_check(first_save != OK and restored and copied.storage_path.is_empty() and copied.has_unsaved_changes() and
		FileAccess.get_sha256(heightfile) == original_hash and not DirAccess.dir_exists_absolute(scene_path.get_basename() + "_terrain"),
		"A failed first save restores the source store and leaves the duplicated terrain pending")
	_dismiss_save_warning("Error while saving")
	if not _check(EditorInterface.save_scene() == OK and copied.storage_path != source_store and not copied.storage_path.is_empty(),
			"Retry first save publishes the duplicate into a distinct terrain store"):
		return
	var committed_source_hash := FileAccess.get_sha256(heightfile)
	var copied_name := copied.name
	var edited_copy := copied.get_heights()
	edited_copy[SAMPLE] = 6.50
	copied.set_heights(edited_copy)
	_check(ground.get_height_edit_layer_state() == layers_before and ground.get_heights()[SAMPLE] == 7.75 and
		EditorInterface.save_scene() == OK and FileAccess.get_sha256(heightfile) == committed_source_hash,
		"Editing and saving the duplicate preserves the original live layers and backed terrain bytes")
	if not _check(EditorInterface.close_scene() == OK, "Close both separate terrains after saving their edits"):
		return
	await _frames(5)
	EditorInterface.open_scene_from_path(scene_path)
	await _frames(20)
	scene = EditorInterface.get_edited_scene_root()
	ground = scene.get_node_or_null(^"Terrain") as CrimsonTerrain if scene != null else null
	copied = scene.get_node_or_null(NodePath(copied_name)) as CrimsonTerrain if scene != null else null
	_check(ground != null and copied != null and ground.get_heights()[SAMPLE] == 7.75 and copied.get_heights()[SAMPLE] == 6.50,
		"Reopen the original and duplicated terrain with their own sculpt states")


func _run() -> void:
	if not _check(Engine.is_editor_hint() and ProjectSettings.get_setting("application/config/name") == PROJECT_NAME, "Run the persistence fixture in its isolated editor project"):
		quit(1)
		return
	await _frames(25)
	folder = "res://.godot/test-fixtures/save-reopen-%d" % Time.get_ticks_usec()
	var path := folder.path_join("landscape.tscn")
	if not _check(DirAccess.make_dir_recursive_absolute(folder) == OK and _make_empty_scene(path), "Create a fresh native world scene without terrain data"):
		quit(1)
		return
	await _test_first_save_default_storage()
	EditorInterface.open_scene_from_path(path)
	await _frames(35)
	var world := _fixture_world()
	terrain = world.get_node_or_null(^"Terrain") as CrimsonTerrain if world != null else null
	if not _check(terrain != null and not terrain.has_terrain() and world.world_size == WORLD_SIZE and world.cell_size == CELL_SIZE, "The fixture starts blank at the stock 2000 m world and 125 m cell defaults"):
		quit(1)
		return
	EditorInterface.get_selection().clear()
	EditorInterface.get_selection().add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	await _frames(32)
	editor = EditorInterface.get_base_control()
	var world_size := _control("TerrainWorldSize") as Button
	var create := _control("CreateTerrain") as Button
	if not _check(world_size != null and create != null and not world_size.disabled, "Select the real terrain dock creation controls"):
		quit(1)
		return
	var started := Time.get_ticks_msec()
	world_size.pressed.emit()
	_check(not create.disabled, "Matching the authored streaming grid enables terrain creation")
	create.pressed.emit()
	_elapsed("create_default_landscape", started)
	if not _check(terrain.has_terrain() and terrain.get_cell_count() == CELLS and terrain.get_height_segments_per_cell() == HEIGHT_SEGMENTS, "Use World Size and Create generate 256 tiles at the stock density"):
		quit(1)
		return
	_check(terrain.get_heights().size() == (CELLS.x * HEIGHT_SEGMENTS + 1) ** 2 and _height_sample() == 0.0, "The newly generated grid is flat at the requested resolution")
	_check(terrain.auto_terrain_material == null and terrain.get_paint_layer_material(0) == null, "Creating the default terrain leaves slots empty for later material assignment")
	_check(terrain.has_unsaved_changes(), "Creating terrain leaves an explicit dirty state before the scene save")

	print("BEGIN first_editor_scene_save")
	started = Time.get_ticks_msec()
	var saved := EditorInterface.save_scene()
	_elapsed("first_editor_scene_save", started)
	if not _check(saved == OK and not terrain.has_unsaved_changes(), "The native editor scene save completes and clears the terrain's pending changes"):
		quit(1)
		return
	var near_path := terrain.get_cell_scene_path(Vector2i.ZERO)
	var far_path := terrain.get_cell_scene_path(CELLS - Vector2i.ONE)
	var height_path := terrain.storage_path.path_join("heightfield.res")
	var distant_path := terrain.get_distant_heightfield_path()
	var ground_path := terrain.storage_path.path_join("ground_material.res")
	var height_image := ResourceLoader.load(height_path, "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	var distant_image := ResourceLoader.load(distant_path, "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	_check(_tile_count() == CELLS.x * CELLS.y and FileAccess.file_exists(near_path) and FileAccess.file_exists(far_path), "Scene save bakes every expected tile including both corners")
	_check(height_image != null and height_image.get_size() == Vector2i(2049, 2049) and height_image.get_meta(&"terrain_height_segments_per_cell") == HEIGHT_SEGMENTS, "The persisted heightfield stores the full 2049 by 2049 sample grid")
	_check(distant_image != null and distant_image.get_size() == Vector2i(129, 129), "The distant heightfield covers the same footprint at its lower density")

	var old_near_hash := FileAccess.get_sha256(near_path)
	var old_far_hash := FileAccess.get_sha256(far_path)
	var near_uid := ResourceLoader.get_resource_uid(near_path)
	var height_uid := ResourceLoader.get_resource_uid(height_path)
	var ground_uid := ResourceLoader.get_resource_uid(ground_path)
	var material_path := folder.path_join("paint.tres")
	var paint := LegacySpecularMaterial3D.new()
	if not _check(ResourceSaver.save(paint, material_path) == OK, "Create a reusable external paint material"):
		quit(1)
		return
	terrain.set_paint_layer_material(1, ResourceLoader.load(material_path) as LegacySpecularMaterial3D)
	var edit := _control("EditTerrain") as Button
	var tabs := _control("TerrainAuthoringTabs") as TabContainer
	var sculpt_radius := _control("TerrainBrushRadius") as SpinBox
	var paint_radius := _control("TerrainPaintRadius") as SpinBox
	var paint_layer := _control("TerrainPaintPalette") as ItemList
	if not _check(edit != null and tabs != null and sculpt_radius != null and paint_radius != null and paint_layer != null, "Use the native Sculpt and Paint viewport controls after saving"):
		quit(1)
		return
	tabs.current_tab = 0
	edit.button_pressed = true
	sculpt_radius.value = 300
	await _frames(5)
	_check(_stroke(), "Send a sculpt click through the normal 3D viewport")
	var edited_height := _height_sample()
	_check(edited_height > 0.0, "The editor stroke changes the expected height sample")
	tabs.current_tab = 1
	edit.button_pressed = true
	_check(pick_paint_target(paint_layer, &"layer_1"), "Select Layer 1 in the target list")
	paint_radius.value = 300
	await _frames(5)
	_check(_stroke(), "Send a paint click through the same 3D viewport")
	var authored_weights := terrain.get_paint_weights()
	var target_state: Dictionary = authored_weights.get(&"target_state", {})
	var targets: Dictionary = target_state.get(&"maps", {})
	var authored_layer: Dictionary = targets.get(&"layer_1", {})
	_check(not authored_layer.is_empty() and terrain.has_unsaved_changes(), "The viewport stroke writes independent weight bytes and marks the edited tile dirty")
	var save_button := _control("SaveTerrain") as Button
	if not _check(save_button != null, "The terrain dock offers a second save path"):
		quit(1)
		return
	print("BEGIN terrain_dock_incremental_save")
	started = Time.get_ticks_msec()
	save_button.pressed.emit()
	_elapsed("terrain_dock_incremental_save", started)
	_check(not terrain.has_unsaved_changes(), "The terrain dock save completes and clears the dirty state")
	_check(not old_near_hash.is_empty() and old_near_hash != FileAccess.get_sha256(near_path), "Saving updates the edited tile's baked mesh")
	_check(not old_far_hash.is_empty() and old_far_hash == FileAccess.get_sha256(far_path), "Incremental save leaves the distant unedited tile byte-for-byte intact")
	_check(near_uid > 0 and height_uid > 0 and ground_uid > 0 and near_uid == ResourceLoader.get_resource_uid(near_path) and height_uid == ResourceLoader.get_resource_uid(height_path) and ground_uid == ResourceLoader.get_resource_uid(ground_path), "Replacing baked files preserves the cell, heightfield and shared material resource UIDs")

	await _frames(15)
	started = Time.get_ticks_msec()
	var saved_instance := terrain.get_instance_id()
	if not _check(EditorInterface.close_scene() == OK, "Close the saved scene through the editor"):
		quit(1)
		return
	await _frames(4)
	EditorInterface.open_scene_from_path(path)
	await _frames(32)
	_elapsed("reopen_saved_landscape", started)
	world = _fixture_world()
	terrain = world.get_node_or_null(^"Terrain") as CrimsonTerrain if world != null else null
	if _check(terrain != null and terrain.has_terrain() and terrain.get_instance_id() != saved_instance, "Reopen a fresh instance of the saved scene through the editor"):
		_check(world.world_size == WORLD_SIZE and terrain.get_cell_count() == CELLS and terrain.get_height_segments_per_cell() == HEIGHT_SEGMENTS, "Reopened terrain preserves its footprint and sample density")
		_check(edited_height > 0 and _height_sample() == edited_height, "The sculpted height round-trips through the scene and baked data")
		_check(not authored_layer.is_empty() and terrain.get_paint_weights() == authored_weights, "Independent paint target weights round-trip through the editor scene reload")
		var material := terrain.get_paint_layer_material(1)
		_check(material is LegacySpecularMaterial3D and material.resource_path == material_path, "The reopened painted layer resolves the original external native material")
		_check(not terrain.has_unsaved_changes() and _tile_count() == CELLS.x * CELLS.y, "Reload keeps a clean terrain with all baked cells")
		_inspect_tiles(near_path, far_path, ground_path)
		_test_independent_baked_colliders()
		_test_fractional_collision_with_hole()
		await _test_failed_scene_save()
		await _test_primary_scene_write_rollback()
		await _test_scene_save_as_isolation()
		await _test_filesystem_terrain_duplicate()
		await _test_scene_branch_uses_pending_terrain()
		await _test_scene_tree_duplicate_terrain()
	print("LANDSCAPE_SAVE_REOPEN assertions=%d failures=%d" % [assertions, failures])
	quit(1 if failures else 0)


func pick_paint_target(palette: ItemList, target: StringName) -> bool:
	for row in palette.item_count:
		if StringName(palette.get_item_metadata(row)) == target:
			palette.select(row)
			palette.item_selected.emit(row)
			return true
	return false
