extends SceneTree

const PROJECT := "Crimson Landscape Editor Test"
const STORAGE := "res://.godot/test-fixtures/fractional-streaming"
const SCENE := STORAGE + "/world.tscn"
const QUADS := 63
const CELLS := Vector2i(3, 2)
const HOLE := Vector2i(92, 28)

var assertions := 0
var failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(value: bool, description: String) -> bool:
	assertions += 1
	print("PASS " if value else "FAIL ", description)
	if not value:
		failures += 1
	return value


func _run() -> void:
	if not _check(ProjectSettings.get_setting("application/config/name") == PROJECT, "Run only in the disposable Landscape project"):
		quit(1)
		return
	if Engine.is_editor_hint():
		await _save_streamed_landscape()
	else:
		await _test_runtime_handoff()
	print("LANDSCAPE_FRACTIONAL_STREAMING editor=%s assertions=%d failures=%d" % [Engine.is_editor_hint(), assertions, failures])
	quit(1 if failures else 0)


func _frames(count: int) -> void:
	for frame in count:
		await process_frame


func _source_height(x: int, z: int) -> float:
	return roundf((3.5 * sin(x * 0.092) * cos(z * 0.084) + 0.015 * x) * 128.0) / 128.0


func _save_streamed_landscape() -> void:
	await _frames(25)
	var stage := Node3D.new()
	var world := StreamingWorld.new()
	world.name = "World"
	world.world_size = CELLS * QUADS
	world.cell_size = QUADS
	world.load_distance = 0
	world.streaming_source = ^"../Source"
	stage.add_child(world)
	world.owner = stage
	var source := Node3D.new()
	source.name = "Source"
	source.position = Vector3(25, 5, 20)
	stage.add_child(source)
	source.owner = stage
	var terrain := CrimsonTerrain.new()
	terrain.name = "Landscape"
	terrain.water_enabled = false
	terrain.storage_path = STORAGE
	world.add_child(terrain)
	terrain.owner = stage
	root.add_child(stage)
	if not _check(terrain.create_flat(CELLS, QUADS, QUADS), "Create canonical streamed Landscape through its native authoring API"):
		stage.free()
		return
	if OS.get_cmdline_user_args().has("--textured-ground"):
		terrain.unassigned_ground_grid = false
	if OS.get_cmdline_user_args().has("--scaled-elevation"):
		terrain.scale.y = 2.0
	var data := terrain.get_heights()
	var size := CELLS * QUADS + Vector2i.ONE
	for z in size.y:
		for x in size.x:
			data[z * size.x + x] = _source_height(x, z)
	terrain.set_heights(data)
	var inactive: Array[Vector2i] = [Vector2i(2, 1)]
	terrain.set_inactive_terrain_components(inactive)
	var mask := PackedByteArray()
	mask.resize(4096)
	for z in range(HOLE.y - 4, HOLE.y + 5):
		for x in range(HOLE.x - 4, HOLE.x + 5):
			mask[z * 64 + x - 64] = 255
	terrain.set_visibility_edit_layer_state({"version": 1, "sample_size": size, "base": {Vector2i(1, 0): mask}})
	_check(terrain.is_height_quad_hidden(HOLE), "The source terrain contains a native per-vertex opening")
	if not _check(terrain.save_terrain() == OK, "Bake actual streamed terrain files and its packed mip collection"):
		stage.free()
		return
	var distant := ResourceLoader.load(terrain.get_distant_heightfield_path(), "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	_check(distant != null and distant.get_meta(&"terrain_fractional_stream_version", 0) == 1, "Distant heightfield carries a versioned fractional rendering payload")
	if distant and distant.has_meta(&"terrain_fractional_stream_mips"):
		var mips: Array = distant.get_meta(&"terrain_fractional_stream_mips")
		var bounds: PackedVector2Array = distant.get_meta(&"terrain_fractional_stream_bounds")
		if _check(mips.size() == 6 and bounds.size() == 6 and mips[5] == null and bounds[1].y > bounds[1].x,
			"Artifact stores exact active component data and omits a removed component"):
			var packed := ResourceLoader.load(terrain.get_cell_scene_path(Vector2i(1, 0)), "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
			if _check(packed != null, "The detailed component opens from the same bake"):
				var tile := packed.instantiate()
				var surface := tile.get_node_or_null(^"Terrain") as MeshInstance3D
				var baked_mips := surface.mesh.get_meta(&"terrain_visual_lod_heightmap", null) as Image if surface and surface.mesh else null
				_check(baked_mips != null and mips[1] is Image and mips[1].get_data() == baked_mips.get_data(), "All near and far mip heights and normal samples are byte-identical")
				tile.free()
	var packed_world := PackedScene.new()
	_check(packed_world.pack(stage) == OK and ResourceSaver.save(packed_world, SCENE) == OK,
		"Write an independent scene that opens through the runtime StreamingWorld path")
	stage.free()


func _ray_hits_terrain(world: StreamingWorld, point: Vector2) -> bool:
	var query := PhysicsRayQueryParameters3D.create(Vector3(point.x, 25, point.y), Vector3(point.x, -25, point.y))
	var hit := world.get_world_3d().direct_space_state.intersect_ray(query)
	return not hit.is_empty() and hit.collider.name == "TerrainBody"


func _ray_matches_elevation(world: StreamingWorld, point: Vector2i, scale: float) -> bool:
	var xz := Vector2(point) + Vector2(0.25, 0.25)
	var query := PhysicsRayQueryParameters3D.create(Vector3(xz.x, 25, xz.y), Vector3(xz.x, -25, xz.y))
	var hit := world.get_world_3d().direct_space_state.intersect_ray(query)
	var height := lerpf(_source_height(point.x, point.y), _source_height(point.x + 1, point.y + 1), 0.25)
	return not hit.is_empty() and absf(hit.position.y - height * scale) < 0.001


func _render_view() -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(224, 160)
	viewport.own_world_3d = true
	viewport.transparent_bg = true
	viewport.canvas_cull_mask = 0
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.position = Vector3(72, 67, 146)
	camera.look_at(Vector3(91, 0, 32))
	camera.current = true
	var light := DirectionalLight3D.new()
	viewport.add_child(light)
	light.rotation_degrees = Vector3(-53, -26, 0)
	light.shadow_enabled = true
	return viewport


func _readback(viewport: SubViewport) -> Image:
	for frame in 6:
		await RenderingServer.frame_post_draw
	return viewport.get_texture().get_image()


func _unchanged_surface(before: Image, after: Image) -> bool:
	if before == null or after == null or before.is_empty() or after.is_empty():
		return false
	var visible_pixels := 0
	var changed_pixels := 0
	for y in before.get_height():
		for x in before.get_width():
			var a := before.get_pixel(x, y)
			var b := after.get_pixel(x, y)
			if a.a + b.a > 0.5:
				visible_pixels += 1
				if absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b) + absf(a.a - b.a) > 0.05:
					changed_pixels += 1
	print("LANDSCAPE_HANDOFF_GPU visible=%d changed=%d" % [visible_pixels, changed_pixels])
	return visible_pixels > 500 and changed_pixels <= visible_pixels * 0.01


func _test_runtime_handoff() -> void:
	var saved := load(SCENE) as PackedScene
	if not _check(saved != null, "Open the scene baked by the editor phase"):
		return
	var stage := saved.instantiate()
	var viewport: SubViewport
	if DisplayServer.get_name().to_lower() == "headless":
		root.add_child(stage)
	else:
		viewport = _render_view()
		viewport.add_child(stage)
	var world := stage.get_node(^"World") as StreamingWorld
	var source := stage.get_node(^"Source") as Node3D
	var terrain := world.get_node(^"Landscape") as CrimsonTerrain
	var elevation := terrain.scale.y
	for frame in 5:
		await physics_frame
	await process_frame
	var diagnostics := world.get_diagnostics()
	_check(diagnostics.get("terrain_lod_fractional", false) and diagnostics.active_cells == 1 and diagnostics.terrain_lod_cell_count == 4,
		"One live component and four unloaded components share the fractional streaming path")
	var far := world.get_node_or_null(^"DistantTerrain/LandscapeLOD_1_0") as MeshInstance3D
	var sibling := world.get_node_or_null(^"DistantTerrain/LandscapeLOD_2_0") as MeshInstance3D
	if not _check(far != null and sibling != null and far.mesh == sibling.mesh and world.get_node_or_null(^"DistantTerrain/LandscapeLOD_2_1") == null,
		"Unloaded terrain instances share geometry, and an inactive component produces no proxy"):
		stage.free()
		if viewport:
			viewport.free()
		return
	var proxy_material := far.get_surface_override_material(0) as ShaderMaterial
	var texture := proxy_material.get_shader_parameter(&"terrain_lod_heightmap") as Texture2D
	var bounds: Vector2 = proxy_material.get_shader_parameter(&"terrain_lod_center")
	_check(texture != null and texture.get_width() == 64 and bounds.y > bounds.x and proxy_material.get_shader_parameter(&"terrain_visibility_enabled"),
		"The rendered proxy has its packed mip, independent true bounds and native visibility mask")
	_check(_ray_hits_terrain(world, Vector2(22.5, 20.5)) and not _ray_hits_terrain(world, Vector2(80.5, 20.5)),
		"Only the live cell has a real terrain collider")
	_check(is_equal_approx(far.global_basis.y.length(), elevation) and _ray_matches_elevation(world, Vector2i(22, 20), elevation),
		"Scaled far geometry and the live collider use the same saved terrain-local elevation transform")
	var before: Image
	if viewport:
		before = await _readback(viewport)
	source.position.x = 95.0
	for frame in 5:
		await physics_frame
	await process_frame
	var detail := world.get_node_or_null(^"LiveCells/Cell_1_0/Terrain") as MeshInstance3D
	if _check(detail != null and not far.visible, "Streaming in the component reveals one detail surface and retires its visual proxy"):
		var material := detail.get_surface_override_material(0) as ShaderMaterial
		_check(material.get_shader_parameter(&"terrain_lod_heightmap") == texture and
			material.get_shader_parameter(&"terrain_lod_center") == bounds and
			material.get_shader_parameter(&"terrain_lod_west") == proxy_material.get_shader_parameter(&"terrain_lod_west") and
			material.get_shader_parameter(&"terrain_visibility_enabled"),
			"The near surface uses the same runtime texture, neighbor bounds and hole as the retired proxy")
		_check(is_equal_approx(detail.global_basis.y.length(), elevation) and _ray_matches_elevation(world, Vector2i(80, 20), elevation),
			"The newly attached detailed collider raycast agrees with the scaled authored elevation")
	_check(_ray_hits_terrain(world, Vector2(80.5, 20.5)) and not _ray_hits_terrain(world, Vector2(HOLE) + Vector2(0.5, 0.5)),
		"Real collision streams in with the original terrain opening")
	var replacement := world.get_node_or_null(^"DistantTerrain/LandscapeLOD_0_0") as MeshInstance3D
	_check(not _ray_hits_terrain(world, Vector2(22.5, 20.5)) and replacement != null and replacement.visible,
		"Unloading the previous collider restores its identical visual component")
	if viewport:
		var after := await _readback(viewport)
		_check(_unchanged_surface(before, after), "The rendered terrain and its shadow remain continuous at a fixed camera during handoff")
	stage.free()
	if viewport:
		viewport.free()
