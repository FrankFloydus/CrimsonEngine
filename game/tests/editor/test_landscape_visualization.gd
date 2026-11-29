extends SceneTree

# Run in an isolated editor project. A graphics renderer also checks viewport pixels.

const COMPONENT_SIZE := 63
const RED_TARGET := &"visualization_red"
const GREEN_TARGET := &"visualization_green"

var failures := 0
var checks := 0
var capture: SubViewport
var capture_camera: Camera3D
var capture_tiles: Array[MeshInstance3D] = []


func _initialize() -> void:
	run.call_deferred()


func expect(condition: bool, label: String) -> bool:
	checks += 1
	print("PASS " if condition else "FAIL ", label)
	if not condition:
		failures += 1
	return condition


func frames(count: int) -> void:
	for index in count:
		await process_frame


func new_landscape(scene: Node3D, fixture_name: String, nonce: String) -> void:
	var terrain := CrimsonTerrain.new()
	terrain.name = fixture_name
	terrain.storage_path = "res://terrain-visualization-" + nonce + fixture_name
	terrain.water_enabled = false
	terrain.show_terrain_overview = fixture_name == "TerrainA"
	scene.add_child(terrain)
	terrain.owner = scene
	expect(terrain.create_flat(Vector2i(2, 1), COMPONENT_SIZE, COMPONENT_SIZE), "Create an isolated landscape")
	terrain.prepare_height_edit()
	expect(terrain.save_terrain() == OK, "Save the isolated heightmap")


func make_scene() -> String:
	var nonce := "%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()]
	var scene := Node3D.new()
	scene.name = "LandscapeVisualizationTest"
	root.add_child(scene)
	new_landscape(scene, "TerrainA", nonce)
	new_landscape(scene, "TerrainB", nonce)
	var packed := PackedScene.new()
	expect(packed.pack(scene) == OK, "Pack the isolated landscape scene")
	scene.free()
	var path := "res://visualization-" + nonce + ".tscn"
	expect(ResourceSaver.save(packed, path) == OK, "Save the isolated landscape scene")
	return path


func select_terrain(terrain: CrimsonTerrain) -> void:
	var selection := EditorInterface.get_selection()
	selection.clear()
	selection.add_node(terrain)
	EditorInterface.edit_node(terrain)
	EditorInterface.set_main_screen_editor("3D")
	terrain.prepare_height_edit()
	terrain.set_cell_preview_visible(Vector2i.ZERO, true)
	terrain.set_cell_preview_visible(Vector2i(1, 0), true)
	await frames(6)


func set_option(picker: OptionButton, index: int) -> void:
	picker.select(index)
	picker.item_selected.emit(index)


func target_index(picker: OptionButton, target: StringName) -> int:
	for index in picker.item_count:
		if picker.get_item_metadata(index) == target:
			return index
	return -1


func seed_target(terrain: CrimsonTerrain, key: StringName, area: Rect2i, weight: float) -> void:
	var material := LegacySpecularMaterial3D.new()
	material.resource_name = String(key).capitalize()
	terrain.set_paint_target_material(key, material)
	var image := Image.create_empty(COMPONENT_SIZE * 2 + 1, COMPONENT_SIZE + 1, false, Image.FORMAT_L8)
	image.fill_rect(area, Color(weight, weight, weight))
	expect(terrain.set_paint_target_image(key, image), "Store exact authored weights for " + String(key))


func setup_capture() -> void:
	capture = SubViewport.new()
	capture.own_world_3d = true
	capture.size = Vector2i(384, 192)
	capture.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(capture)
	capture_camera = Camera3D.new()
	capture_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	capture_camera.size = COMPONENT_SIZE
	capture_camera.position = Vector3(COMPONENT_SIZE, 30, COMPONENT_SIZE * 0.5)
	capture.add_child(capture_camera)
	capture_camera.look_at(Vector3(COMPONENT_SIZE, 0, COMPONENT_SIZE * 0.5), Vector3.FORWARD)
	capture_camera.current = true
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-68, 16, 0)
	capture.add_child(light)
	for index in 2:
		var mesh_instance := MeshInstance3D.new()
		capture.add_child(mesh_instance)
		capture_tiles.push_back(mesh_instance)


func render_surfaces(tiles: Array[MeshInstance3D]) -> Image:
	for index in tiles.size():
		var tile := tiles[index]
		var copy := capture_tiles[index]
		copy.global_transform = tile.global_transform
		copy.mesh = tile.mesh
		copy.material_override = tile.material_override
		copy.material_overlay = tile.material_overlay
	for frame in 3:
		await RenderingServer.frame_post_draw
	return capture.get_texture().get_image()


func close_color(a: Color, b: Color) -> bool:
	return absf(a.r - b.r) + absf(a.g - b.g) + absf(a.b - b.b) < 0.05


func inspect_wire_pixels(surface: Image, wireframe: Image) -> void:
	var blue_lines := 0
	var unchanged := 0
	# Skip patch edges so only the interior triangles contribute.
	for y in range(12, wireframe.get_height() - 12):
		for x in range(12, wireframe.get_width() - 12):
			var baseline := surface.get_pixel(x, y)
			var test := wireframe.get_pixel(x, y)
			if test.b > maxf(test.r, test.g) + 0.12 and test.b > baseline.b + 0.12:
				blue_lines += 1
			if close_color(baseline, test):
				unchanged += 1
	expect(blue_lines > 100 and unchanged > 100, "GPU shows blue triangle edges and the underlying shaded surface (%d edge, %d surface pixels)" % [blue_lines, unchanged])


func recorded_mask(tile: MeshInstance3D) -> Image:
	var overlay := tile.material_overlay as ShaderMaterial
	var texture := overlay.get_shader_parameter("landscape_diagnostic_map") as Texture2D
	return texture.get_image()


func check_layer_usage(mode: OptionButton, tiles: Array[MeshInstance3D], gpu: bool) -> void:
	set_option(mode, 4)
	var overlay := tiles[0].material_overlay as ShaderMaterial
	expect(overlay != null and overlay.get_shader_parameter("landscape_diagnostic_usage") == true, "Layer Usage enables the per-component allocation strips")
	if gpu:
		expect(roundi(recorded_mask(tiles[0]).get_pixel(0, 0).r * 255.0) == 2, "Layer Usage records the full allocation count including the old fine texel")
		var image := await render_surfaces(tiles)
		expect(not close_color(image.get_pixel(70, 51), image.get_pixel(70, 134))
			and close_color(image.get_pixel(70, 51), image.get_pixel(111, 51)), "GPU draws two allocation colors along the first component's across-flow axis")
		expect(not close_color(image.get_pixel(250, 51), image.get_pixel(305, 51))
			and close_color(image.get_pixel(250, 51), image.get_pixel(250, 136)), "GPU rotates the allocation stripes on the neighboring component")


func check_lod(mode: OptionButton, terrain: CrimsonTerrain, gpu: bool) -> void:
	set_option(mode, 5)
	var left := terrain.get_node_or_null(^"PreviewCell_0_0") as MeshInstance3D
	var right := terrain.get_node_or_null(^"PreviewCell_1_0") as MeshInstance3D
	if not expect(left != null and right != null, "Find both components for active LOD inspection"):
		return
	var overlay := left.material_overlay as ShaderMaterial
	if not expect(overlay != null and overlay.get_shader_parameter("landscape_diagnostic_lod") == true, "LOD mode selects the active geometry palette"):
		return
	var actual_layout: Vector4 = overlay.get_shader_parameter("terrain_section_layout")
	if not expect(actual_layout.x > 0.0, "The diagnostic shares the terrain's live fractional LOD geometry"):
		return
	if gpu:
		var tiles: Array[MeshInstance3D] = [left, right]
		var detail := await render_surfaces(tiles)
		var detailed_color := detail.get_pixel(96, 96)
		capture_camera.size = 160.0
		var distant := await render_surfaces(tiles)
		var distant_color := distant.get_pixel(154, 96)
		var white := detailed_color.r > 0.1 and absf(detailed_color.r - detailed_color.g) < 0.02 and absf(detailed_color.r - detailed_color.b) < 0.02
		var red := distant_color.r > 0.1 and distant_color.g < 0.03 and distant_color.b < 0.03
		expect(white and red, "GPU displays the detailed white and distant red geometry LODs (%s and %s)" % [detailed_color, distant_color])
		capture_camera.size = COMPONENT_SIZE


func check_contribution(mode: OptionButton, terrain: CrimsonTerrain, editor: Control, tiles: Array[MeshInstance3D], gpu: bool) -> void:
	var sculpt := editor.find_child("TerrainModeSculpt", true, false) as Button
	var paint := editor.find_child("TerrainModePaint", true, false) as Button
	var targets := editor.find_child("TerrainPaintPalette", true, false) as ItemList
	var paint_tool := editor.find_child("TerrainPaintTool", true, false) as OptionButton
	if not expect(sculpt != null and paint != null and targets != null and paint_tool != null, "Find the native controls that set the edit-layer contribution target"):
		return
	sculpt.pressed.emit()
	expect(terrain.enable_height_edit_layers(), "Enable the authored height and paint layer stack")
	var lower := terrain.get_active_height_edit_layer()
	var upper := terrain.add_height_edit_layer("Diagnostic Contribution", 1)
	if not expect(upper > lower and terrain.select_height_edit_layer(upper), "Select a new independently authored upper layer"):
		return
	set_option(mode, 6)
	var overlay := tiles[0].material_overlay as ShaderMaterial
	expect(overlay != null and overlay.get_shader_parameter("landscape_diagnostic_contribution") == true, "Layer Contribution enables the orange weight overlay")
	if gpu:
		expect(recorded_mask(tiles[0]).get_pixel(32, 32).r == 0.0, "An empty selected edit layer has zero contribution")

	var heights := terrain.get_heights()
	var stride := COMPONENT_SIZE * 2 + 1
	for z in range(24, 40):
		for x in range(24, 40):
			heights[z * stride + x] = 16.0
	expect(terrain.write_height_edit_layer_surface(upper, heights) == OK, "Author a 16 m height change on the selected layer")
	await frames(6)
	if gpu:
		var mask := recorded_mask(tiles[0])
		expect(absf(mask.get_pixel(32, 32).r - 0.5) < 0.009 and mask.get_pixel(8, 8).r == 0.0,
			"Selected height uses the stock fourth-root mask with neutral samples clear")
		set_option(mode, 0)
		var baseline := (await render_surfaces(tiles)).get_pixel(96, 96)
		set_option(mode, 6)
		var result := await render_surfaces(tiles)
		var highlighted := result.get_pixel(96, 96)
		expect(highlighted.r - highlighted.g > baseline.r - baseline.g + 0.08,
			"GPU blends the orange highlight where this edit layer contributed height (%s becomes %s)" % [baseline, highlighted])

	expect(terrain.set_height_edit_layer_alpha(upper, 0.0), "Mute the selected source height in the composite")
	await frames(4)
	var muted_source := heights.duplicate()
	for z in range(24, 40):
		for x in range(24, 40):
			muted_source[z * stride + x] = 81.0
	expect(terrain.write_height_edit_layer_surface(upper, muted_source) == OK, "Edit the selected raw source with composite height muted")
	await frames(6)
	if gpu:
		var muted_weight := recorded_mask(tiles[0]).get_pixel(32, 32).r
		expect(absf(muted_weight - 0.75) < 0.009, "Muted raw height updates the contribution mask even on unchanged geometry")
	expect(terrain.set_height_edit_layer_alpha(upper, 1.0), "Restore the selected source's composite height")

	var empty := terrain.add_height_edit_layer("Diagnostic Empty")
	expect(empty > upper and terrain.get_active_height_edit_layer() == empty, "Adding a new edit layer selects it")
	await frames(4)
	if gpu:
		expect(recorded_mask(tiles[0]).get_pixel(32, 32).r == 0.0, "A newly added layer clears the prior selected layer's contribution")
	expect(terrain.select_height_edit_layer(upper), "Restore the original source for Paint and Visibility inspection")

	paint.pressed.emit()
	var red_id := -1
	for row in targets.item_count:
		if StringName(targets.get_item_metadata(row)) == RED_TARGET:
			red_id = row
			break
	if not expect(red_id >= 0, "Paint mode exposes the contribution target material"):
		return
	set_option(paint_tool, 0)
	targets.select(red_id)
	targets.item_selected.emit(red_id)
	seed_target(terrain, RED_TARGET, Rect2i(24, 24, 16, 16), 0.25)
	expect(terrain.set_paint_edit_layer_alpha(upper, 0.0), "Mute the upper layer's paint in the normal composite")
	await frames(6)
	if gpu:
		expect(absf(recorded_mask(tiles[0]).get_pixel(32, 32).r - 0.25) < 0.01, "Selected Paint contribution reads raw upper-layer weight even with zero composite alpha")
	expect(terrain.select_height_edit_layer(lower), "Change the selected native edit layer without switching visualization mode")
	await frames(4)
	if gpu:
		expect(absf(recorded_mask(tiles[0]).get_pixel(32, 32).r - 0.65) < 0.01, "Layer Contribution immediately follows the new edit layer's independent paint weight")

	expect(terrain.select_height_edit_layer(upper), "Select the authored alpha layer for Visibility contribution")
	var visibility := Image.create_empty(stride, COMPONENT_SIZE + 1, false, Image.FORMAT_L8)
	visibility.fill_rect(Rect2i(24, 24, 16, 16), Color(0.5, 0.5, 0.5))
	expect(terrain.write_visibility_edit_layer_surface(upper, visibility) == OK, "Author a half-strength Visibility sample")
	set_option(paint_tool, 4)
	await frames(4)
	if gpu:
		expect(absf(recorded_mask(tiles[0]).get_pixel(32, 32).r - 0.5) < 0.01, "Visibility selects the active edit layer's mask contributions")


func run() -> void:
	if not Engine.is_editor_hint():
		quit(2)
		return
	await frames(10)
	EditorInterface.open_scene_from_path(make_scene())
	await frames(18)
	var scene := EditorInterface.get_edited_scene_root()
	if not expect(scene != null, "Open the isolated native editor scene"):
		quit(1)
		return
	var terrain := scene.get_node(^"TerrainA") as CrimsonTerrain
	var other := scene.get_node(^"TerrainB") as CrimsonTerrain
	await select_terrain(terrain)
	var editor := EditorInterface.get_base_control()
	var mode := editor.find_child("TerrainVisualizationMode", true, false) as OptionButton
	var red := editor.find_child("TerrainVisualizationChannel0", true, false) as OptionButton
	var green := editor.find_child("TerrainVisualizationChannel1", true, false) as OptionButton
	var blue := editor.find_child("TerrainVisualizationChannel2", true, false) as OptionButton
	var controls := editor.find_child("TerrainVisualizationChannels", true, false) as VBoxContainer
	var left := terrain.get_node_or_null(^"PreviewCell_0_0") as MeshInstance3D
	var right := terrain.get_node_or_null(^"PreviewCell_1_0") as MeshInstance3D
	if not expect(mode != null and red != null and green != null and blue != null and controls != null and left != null and right != null, "Expose all diagnostic controls and both editable terrain components"):
		quit(1)
		return

	expect(mode.item_count == 7 and mode.selected == 0 and not controls.visible, "The viewport exposes seven modes and starts in Surface with collapsed debug channels")
	seed_target(terrain, RED_TARGET, Rect2i(3, 3, 58, 57), 0.65)
	seed_target(terrain, GREEN_TARGET, Rect2i(66, 3, 58, 57), 0.45)
	await frames(8)
	var gpu := DisplayServer.get_name() != "headless"
	var tiles: Array[MeshInstance3D] = [left, right]
	var base_render: Image
	if gpu:
		setup_capture()
		base_render = await render_surfaces(tiles)

	var stock_material := left.get_active_material(0)
	var user_overlay := StandardMaterial3D.new()
	left.material_overlay = user_overlay
	set_option(mode, 1)
	expect(left.material_overlay is ShaderMaterial and right.material_overlay is ShaderMaterial, "Layer Density reaches both native component meshes")
	expect(left.get_active_material(0) == stock_material, "Layer Density leaves native shading assigned to the terrain surface")
	var density := left.material_overlay as ShaderMaterial
	if density != null:
		expect(density.get_shader_parameter("landscape_diagnostic_density") == true, "Layer Density uses the component sampling path")
	var density_render: Image
	if gpu:
		density_render = await render_surfaces(tiles)
		expect(close_color(density_render.get_pixel(75, 92), density_render.get_pixel(109, 132)), "GPU layer density is constant within a component")
		expect(close_color(density_render.get_pixel(96, 96), density_render.get_pixel(288, 96)), "GPU displays the same palette color for equal allocations")

	seed_target(terrain, &"third_coverage", Rect2i(67, 20, 18, 20), 0.3)
	await frames(6)
	if gpu:
		density_render = await render_surfaces(tiles)
		expect(not close_color(density_render.get_pixel(96, 96), density_render.get_pixel(288, 96)), "GPU marks the right component when a second target is authored")

	# On the old 512-sample paint lattice this texel falls between every 63-grid height vertex.
	var fine_block := PackedByteArray()
	fine_block.resize(64 * 64 * 3)
	fine_block[(18 * 64 + 18) * 3] = 255
	var state := terrain.get_paint_weights()
	state["fine"] = {Vector2i.ZERO: fine_block}
	terrain.set_paint_weights(state)
	expect(terrain.get_paint_weights()["fine"][Vector2i.ZERO] == fine_block, "Preserve a single legacy paint texel between height vertices")
	await frames(6)
	if gpu:
		density_render = await render_surfaces(tiles)
		expect(close_color(density_render.get_pixel(96, 96), density_render.get_pixel(288, 96)), "GPU density counts the sub-height-vertex paint allocation")

	set_option(mode, 2)
	expect(controls.visible and target_index(red, RED_TARGET) >= 0 and target_index(green, GREEN_TARGET) >= 0, "Layer Debug offers named paint targets independently in each channel")
	if target_index(red, RED_TARGET) >= 0 and target_index(green, GREEN_TARGET) >= 0:
		set_option(red, target_index(red, RED_TARGET))
		set_option(green, target_index(green, GREEN_TARGET))
		expect(blue.selected == 0, "Unused debug channels are clear")
		if gpu:
			var debug_render := await render_surfaces(tiles)
			var left_color := debug_render.get_pixel(96, 96)
			var right_color := debug_render.get_pixel(288, 96)
			expect(left_color.r > 0.1 and left_color.g < 0.02 and left_color.b < 0.02, "GPU reads left paint coverage only into red")
			expect(right_color.g > 0.1 and right_color.r < 0.02 and right_color.b < 0.02, "GPU reads right paint coverage only into green")
		set_option(blue, target_index(blue, RED_TARGET))
		expect(red.selected == 0 and blue.get_selected_metadata() == RED_TARGET, "Assigning a target to blue clears its prior red assignment")
		if gpu:
			var debug_render := await render_surfaces(tiles)
			var left_color := debug_render.get_pixel(96, 96)
			expect(left_color.b > 0.1 and left_color.r < 0.02 and left_color.g < 0.02, "GPU immediately moves the target weight to blue")
		set_option(red, target_index(red, &"base"))
		if gpu:
			var debug_render := await render_surfaces(tiles)
			expect(debug_render.get_pixel(96, 96).r < 0.02 and debug_render.get_pixel(288, 96).r < 0.02, "GPU draws no weight for unallocated Base fallback")

	set_option(mode, 3)
	var wire := left.material_overlay as ShaderMaterial
	expect(wire != null and wire.shader.code.contains("wireframe") and not controls.visible, "Wireframe on Top uses a separate native overlay shader")
	if gpu:
		inspect_wire_pixels(base_render, await render_surfaces(tiles))
	await select_terrain(other)
	expect(left.material_overlay == user_overlay and right.material_overlay == null, "Changing terrain restores each prior overlay exactly")
	var other_tile := other.get_node_or_null(^"PreviewCell_0_0") as MeshInstance3D
	expect(other_tile != null and other_tile.material_overlay is ShaderMaterial, "The selected terrain receives the active viewport diagnostic")
	await check_lod(mode, other, gpu)
	set_option(mode, 0)
	expect(other_tile != null and other_tile.material_overlay == null, "Surface mode removes the editor overlay")
	await select_terrain(terrain)
	expect(left.material_overlay == user_overlay and right.material_overlay == null, "Returning to the first terrain keeps its original overlays")
	left.material_overlay = null
	await check_layer_usage(mode, tiles, gpu)
	await check_contribution(mode, terrain, editor, tiles, gpu)
	set_option(mode, 0)
	if capture != null:
		capture.free()
	print("LANDSCAPE_VISUALIZATION checks=%d failures=%d" % [checks, failures])
	quit(1 if failures > 0 else 0)
