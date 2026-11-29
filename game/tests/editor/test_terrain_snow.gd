extends SceneTree

const PITCH := 64
const CELLS := Vector2i(2, 1)
const MIXED := &"mixed_snow"
const POWDER := &"powder_snow"
const COVERAGE_POINT := Vector2(PITCH, 30)

var checks := 0
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, description: String) -> bool:
	checks += 1
	if not condition:
		failures += 1
		printerr("FAIL terrain_snow / " + description)
	return condition


func run() -> void:
	await process_frame
	var stage := Node3D.new()
	root.add_child(stage)
	await exercise_snow(stage)
	stage.free()
	print("TERRAIN_SNOW_EDITOR checks=%d failures=%d" % [checks, failures])
	quit(0 if failures == 0 else 1)


func exercise_snow(stage: Node3D) -> void:
	var terrain := CrimsonTerrain.new()
	terrain.name = "Terrain"
	terrain.storage_path = "res://snow-paint-%d" % Time.get_ticks_usec()
	terrain.water_enabled = false
	stage.add_child(terrain)
	terrain.owner = stage
	if not check(terrain.create_flat(CELLS, PITCH, PITCH), "Create adjacent terrain components"):
		return
	var stone := LegacySpecularMaterial3D.new()
	var powder := LegacySpecularMaterial3D.new()
	powder.snow_surface = true
	var mixed := LegacySpecularMaterial3D.new()
	mixed.snow_surface = true
	mixed.snow_mask_from_albedo_alpha = true
	var albedo := Image.create_empty(2, 1, false, Image.FORMAT_RGBA8)
	albedo.set_pixel(0, 0, Color(0.24, 0.2, 0.15, 0.0))
	albedo.set_pixel(1, 0, Color.WHITE)
	mixed.albedo_texture = ImageTexture.create_from_image(albedo)
	terrain.set_paint_target_material(&"base", stone)
	await process_frame
	var preview_left := terrain.get_node_or_null(^"PreviewCell_0_0") as MeshInstance3D
	var preview_right := terrain.get_node_or_null(^"PreviewCell_1_0") as MeshInstance3D
	if not check(preview_left != null and preview_right != null, "Find both actual editor preview meshes"):
		return
	var left := preview_left.material_override as ShaderMaterial
	var right := preview_right.material_override as ShaderMaterial
	if not check(left != null and right != null, "Find their terrain shaders"):
		return
	var dry_shader := left.shader
	var ground_rebinds := [0]
	terrain.ground_material_changed.connect(func() -> void: ground_rebinds[0] += 1)
	terrain.set_paint_target_material(MIXED, mixed)
	terrain.set_paint_target_material(POWDER, powder)
	check(ground_rebinds[0] == 0 and left.shader == dry_shader and right.shader == dry_shader and not dry_shader.code.contains("#define TERRAIN_SNOW"),
		"Adding unpainted named snow materials leaves all ground bindings and shaders untouched")
	terrain.set_paint_target_material(&"layer_1", powder)
	check(left != right and left.shader == right.shader and left.shader.code.contains("#define TERRAIN_SNOW"),
		"Fixed snow slots share one shader across distinct preview materials")
	terrain.set_paint_target_material(&"layer_1", null)
	check(left.shader == dry_shader and right.shader == dry_shader, "Removing fixed snow returns to the original shared ground shader")
	var before := terrain.get_paint_weights()
	check(terrain.set_paint_target_image(MIXED, seam_mask(96)), "Paint masked snow across both cells")
	check(terrain.set_paint_target_image(POWDER, seam_mask(128)), "Paint a second snow target over both cells")
	var painted := terrain.get_paint_weights()
	await process_frame
	await process_frame
	var targets := terrain.get_visible_paint_target_keys()
	var mixed_slot := targets.find(String(MIXED)) - 4
	var powder_slot := targets.find(String(POWDER)) - 4
	if not check(mixed_slot >= 0 and powder_slot >= 0, "Resolve the named paint slots"):
		return
	check(snow_mode(left, "paint_base") == 0.0, "A dry Legacy material stays outside the snow mask")
	check(snow_mode(left, "paint_named_%d" % mixed_slot) == 2.0 and
		snow_mode(right, "paint_named_%d" % powder_slot) == 1.0, "Mixed alpha and pure snow bind separate coverage modes")
	check(snow_atlas_point(left).is_equal_approx(Vector2(PITCH + 1.5, 31.5)) and
		snow_atlas_point(right).is_equal_approx(Vector2(1.5, 31.5)), "Both padded atlases address the shared paint vertex at its texel center")
	check(left.shader.code.contains("#define TERRAIN_SNOW") and right.shader.code.contains("#define TERRAIN_SNOW"),
		"Both painted cells publish snow lighting")
	check(left.shader == right.shader, "Equivalent named snow layers share one shader across cells")

	mixed.snow_surface = false
	powder.snow_surface = false
	await process_frame
	check(not left.shader.code.contains("#define TERRAIN_SNOW"), "Turning off both materials removes snow participation from the live preview")
	mixed.snow_surface = true
	powder.snow_surface = true
	terrain.set_paint_weights(before)
	await process_frame
	await process_frame
	check(not left.shader.code.contains("#define TERRAIN_SNOW"), "Restoring the empty paint snapshot removes the snow variant")
	terrain.set_paint_weights(painted)
	await process_frame
	await process_frame
	check(left.shader.code.contains("#define TERRAIN_SNOW") and right.shader.code.contains("#define TERRAIN_SNOW") and
		terrain.get_paint_target_image(MIXED).get_data() == seam_mask(96).get_data() and
		terrain.get_paint_target_image(POWDER).get_data() == seam_mask(128).get_data(),
		"Restoring the painted snapshot republishes both targets with their exact authored weights")

	if not check(terrain.save_terrain() == OK, "Bake the authored terrain with its painted snow"):
		return
	var distant := ResourceLoader.load(terrain.get_distant_heightfield_path(), "Image", ResourceLoader.CACHE_MODE_IGNORE) as Image
	var distant_state: Dictionary = distant.get_meta(&"terrain_paint_target_state", {}) if distant else {}
	check(distant_state.get("maps", {}).has(MIXED) and distant_state.get("maps", {}).has(POWDER),
		"The saved far terrain carries both native paint targets")
	var packed := PackedScene.new()
	var scene_path := terrain.storage_path.path_join("snow_test.tscn")
	if not check(packed.pack(stage) == OK and ResourceSaver.save(packed, scene_path) == OK, "Save the actual terrain scene"):
		return
	var saved := ResourceLoader.load(scene_path, "PackedScene", ResourceLoader.CACHE_MODE_IGNORE) as PackedScene
	var restored_stage := saved.instantiate() if saved else null
	if not check(restored_stage != null, "Reopen the saved terrain scene"):
		return
	root.add_child(restored_stage)
	var restored := restored_stage.get_node(^"Terrain") as CrimsonTerrain
	var restored_mixed := restored.get_paint_target_material(MIXED) as LegacySpecularMaterial3D
	var restored_powder := restored.get_paint_target_material(POWDER) as LegacySpecularMaterial3D
	check(restored_mixed != null and restored_mixed.snow_surface and restored_mixed.snow_mask_from_albedo_alpha and
		restored_powder != null and restored_powder.snow_surface and not restored_powder.snow_mask_from_albedo_alpha,
		"Named materials retain both snow coverage settings on disk")
	check(restored.get_paint_target_image(MIXED).get_data() == seam_mask(96).get_data() and
		restored.get_paint_target_image(POWDER).get_data() == seam_mask(128).get_data(),
		"Both cross-cell snow maps survive a save and reopen")
	restored_stage.free()


func seam_mask(weight: int) -> Image:
	var size := CELLS * PITCH + Vector2i.ONE
	var pixels := PackedByteArray()
	pixels.resize(size.x * size.y)
	for z in range(22, 39):
		for x in range(PITCH - 6, PITCH + 7):
			pixels[z * size.x + x] = weight
	return Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, pixels)


func snow_mode(surface: ShaderMaterial, prefix: String) -> float:
	var flags: Vector4 = surface.get_shader_parameter(prefix + "_flags")
	return flags.w


func snow_atlas_point(surface: ShaderMaterial) -> Vector2:
	var atlas := surface.get_shader_parameter(&"terrain_named_weights") as Texture2DArray
	if atlas == null:
		return Vector2(-1, -1)
	var transform: Vector4 = surface.get_shader_parameter(&"terrain_named_weight_uv")
	var uv := COVERAGE_POINT * Vector2(transform.x, transform.y) + Vector2(transform.z, transform.w)
	return uv * Vector2(atlas.get_width(), atlas.get_height())
