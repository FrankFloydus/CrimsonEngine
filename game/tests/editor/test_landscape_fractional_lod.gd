extends SceneTree

const PROJECT := "Crimson Landscape Editor Test"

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
	if not _check(Engine.is_editor_hint() and ProjectSettings.get_setting("application/config/name") == PROJECT, "Run only in the disposable editor project"):
		quit(1)
		return
	for frame in 25:
		await process_frame
	for size: int in [63, 126]:
		await _test_heightmap(size)
	await _test_edit_boundaries()
	print("LANDSCAPE_FRACTIONAL_LOD assertions=%d failures=%d" % [assertions, failures])
	quit(1 if failures else 0)


func _read_pixel(image: Image, mip: int, x: int, z: int) -> PackedByteArray:
	var bytes := image.get_data()
	var width := image.get_width() >> mip
	var start := image.get_mipmap_offset(mip) + (z * width + x) * 4
	return bytes.slice(start, start + 4)


func _read_height(sample: PackedByteArray) -> int:
	return (sample[0] << 8) | sample[1]


func _test_heightmap(quads: int) -> void:
	var ground := CrimsonTerrain.new()
	ground.water_enabled = false
	ground.sculpt_resolution = quads
	ground.storage_path = "res://.godot/test-fixtures/fractional-lod-%d-%d" % [quads, Time.get_ticks_usec()]
	root.add_child(ground)
	if not _check(ground.create_flat(Vector2i.ONE, quads, quads), "Create %d-quad component" % quads):
		ground.free()
		return
	var data := ground.get_heights()
	for z in range(quads + 1):
		for x in range(quads + 1):
			data[z * (quads + 1) + x] = (x * 64 + z * 16 + (x * z) % 13) / 128.0
	ground.set_heights(data)
	await process_frame
	var preview := ground.get_node_or_null(^"PreviewCell_0_0") as MeshInstance3D
	var material := preview.material_override as ShaderMaterial if preview != null else null
	if _check(material != null, "The authored component renders through the native terrain viewport material"):
		var expected_sections := 2 if quads == 126 else 1
		var layout = material.get_shader_parameter(&"terrain_section_layout")
		var bound_texture := material.get_shader_parameter(&"terrain_lod_heightmap") as Texture2D
		_check(layout == Vector4(63, expected_sections, 5, quads) and bound_texture != null and bound_texture.get_width() == 64 * expected_sections,
			"The viewport material receives the exact section layout and LOD data")
		_check(material.shader.code.contains("effective_lod") and material.shader.code.contains("texelFetch(terrain_lod_heightmap") and
			material.shader.code.contains("MAIN_CAM_PROJECTION_MATRIX"),
			"The native fractional height and normal stage uses the main camera in every render pass")
	if not _check(ground.save_terrain() == OK, "Bake the component through the native geometry path"):
		ground.free()
		return
	var baked := ResourceLoader.load(ground.get_cell_scene_path(Vector2i.ZERO), "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	if not _check(baked != null, "The tile can be loaded from disk"):
		ground.free()
		return
	var tile := baked.instantiate()
	var mesh := (tile.get_node("Terrain") as MeshInstance3D).mesh
	var sections := 2 if quads == 126 else 1
	var heightmap := mesh.get_meta(&"terrain_visual_lod_heightmap", null) as Image if mesh.has_meta(&"terrain_visual_lod_heightmap") else null
	if _check(heightmap != null and mesh.get_meta(&"terrain_visual_lod_version", 0) == 1, "The versioned packed image survives a complete tile round-trip"):
		_check(heightmap.get_size() == Vector2i.ONE * 64 * sections and heightmap.get_format() == Image.FORMAT_RGBA8 and heightmap.has_mipmaps(), "The image preserves 64 base texels for each 63-quad section")
		_check(_read_height(_read_pixel(heightmap, 1, 13, 11)) == 34820, "The first fractional-grid mip rounds the irregular packed height to numeric golden 34820")
		_check(_read_height(_read_pixel(heightmap, 1, 13, 27)) == 35338 and _read_height(_read_pixel(heightmap, 2, 6, 13)) == 35260, "Both height channels needed for the fractional 1.25 golden are baked independently")
		var corner := _read_pixel(heightmap, 0, 0, 0)
		var same_corner := true
		for level in range(1, 6):
			same_corner = same_corner and _read_pixel(heightmap, level, 0, 0) == corner
		_check(same_corner, "Section corner heights and normals survive every geometric mip")
		if sections == 2:
			var edge_matches := true
			for level in range(6):
				var side := 64 >> level
				for offset in range(side * 2):
					edge_matches = edge_matches and _read_pixel(heightmap, level, side - 1, offset) == _read_pixel(heightmap, level, side, offset)
			_check(edge_matches, "Both sides of the internal section boundary have identical packed height and normal texels at every LOD")
	tile.free()
	ground.free()


func _test_edit_boundaries() -> void:
	var ground := CrimsonTerrain.new()
	ground.water_enabled = false
	root.add_child(ground)
	if not _check(ground.create_flat(Vector2i(3, 1), 63, 63), "Create three adjacent exact-production components"):
		ground.free()
		return
	var first := ground.get_node(^"PreviewCell_0_0") as MeshInstance3D
	var middle := ground.get_node(^"PreviewCell_1_0") as MeshInstance3D
	var last := ground.get_node(^"PreviewCell_2_0") as MeshInstance3D
	var middle_mesh := middle.mesh
	var middle_material := middle.material_override as ShaderMaterial
	var last_material := last.material_override as ShaderMaterial
	var data := ground.get_heights()
	data[30 * 190 + 31] = 42.0
	ground.set_heights(data)
	await process_frame
	_check(middle.mesh == middle_mesh, "Editing a component interior keeps the neighboring mesh intact")
	_check(middle_material.get_shader_parameter(&"terrain_lod_west") == Vector4(-63, 0, 0, 42),
		"The adjacent renderer still receives fresh bounds for seam-free morphing")
	ground.apply_height_visibility_brush(Vector3(20.5, 0, 20.5), 4.0, true)
	await process_frame
	var first_material := first.material_override as ShaderMaterial
	var cut_indices: PackedInt32Array = first.mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]
	_check(cut_indices.size() < 63 * 63 * 6, "Visibility changes the real authored topology")
	_check(first_material.get_shader_parameter(&"terrain_section_layout") == Vector4.ZERO and
		middle_material.get_shader_parameter(&"terrain_section_layout") == Vector4.ZERO and
		last_material.get_shader_parameter(&"terrain_section_layout") == Vector4.ZERO,
		"Topology holes keep the entire Landscape on the same exact uncollapsed grid")
	ground.set_height_visibility({})
	await process_frame
	_check(first_material.get_shader_parameter(&"terrain_section_layout") == Vector4(63, 1, 5, 63) and
		middle_material.get_shader_parameter(&"terrain_section_layout") == Vector4(63, 1, 5, 63) and
		last_material.get_shader_parameter(&"terrain_section_layout") == Vector4(63, 1, 5, 63),
		"Undoing the final hole restores fractional rendering everywhere without recreating components")
	ground.free()
