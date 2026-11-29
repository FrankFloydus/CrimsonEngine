extends RefCounted


func run(tests) -> void:
	for pitch in [63, 64, 126, 128, 252, 256]:
		tests.run_case("Independent target bytes on a %d-quad component" % pitch, independent_targets.bind(tests, pitch))
	tests.run_case("A native target overrides legacy weights without modifying other targets", legacy_migration.bind(tests))
	tests.run_case("Arbitrary target keys and per-component rules survive native snapshots", editable_state.bind(tests))
	tests.run_case("Named Legacy materials extend the target list and survive scene packing", named_target_materials.bind(tests))
	tests.run_case("Legacy blend normalizes its final material coverage without changing raw weights", legacy_blend_projection.bind(tests))
	for pitch in [63, 64]:
		tests.run_case("Copy and paste retain independent bytes at %d quads per component" % pitch,
				independent_transfer.bind(tests, pitch))
		tests.run_case("Mirror retains independent bytes at %d quads per component" % pitch,
				independent_mirror.bind(tests, pitch))


func fixture(tests, pitch: int, tiles: Vector2i = Vector2i.ONE) -> CrimsonTerrain:
	var terrain := CrimsonTerrain.new()
	terrain.storage_path = "user://crimson-terrain-paint-fixture-%d-%d" % [Time.get_ticks_usec(), terrain.get_instance_id()]
	terrain.water_enabled = false
	tests.root.add_child(terrain)
	tests.check(terrain.create_flat(tiles, 125, pitch), "Create isolated components")
	return terrain


func image(pitch: int, tiles: Vector2i, value: int, salt: int = 0) -> Image:
	var size := tiles * pitch + Vector2i.ONE
	var pixels := PackedByteArray()
	pixels.resize(size.x * size.y)
	for y in size.y:
		for x in size.x:
			pixels[y * size.x + x] = (value + x * salt + y * salt * 31) % 256
	return Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, pixels)


func independent_targets(tests, pitch: int) -> void:
	var tiles := Vector2i(2, 1)
	var terrain := fixture(tests, pitch, tiles)
	if not terrain.has_terrain():
		terrain.free()
		return
	var heights := terrain.get_heights()
	var first := image(pitch, tiles, 185, 31)
	var second := image(pitch, tiles, 225)
	tests.check(terrain.set_paint_target_image(&"layer_1", first), "Write the first target")
	tests.check(terrain.set_paint_target_image(&"layer_2", second), "Write the second target")
	tests.check(terrain.get_paint_target_image(&"layer_1").get_data() == first.get_data(), "Independent target one survives overlapping strengths bit for bit")
	tests.check(terrain.get_paint_target_image(&"layer_2").get_data() == second.get_data(), "Independent target two retains its authored bytes")
	tests.check(terrain.get_paint_target_image(&"layer_3").get_data() == image(pitch, tiles, 0).get_data(), "An untouched target remains empty")
	tests.check(terrain.get_heights() == heights, "Writing weightmaps cannot change the heightfield")
	var painted := terrain.get_paint_weights()
	terrain.set_paint_weights({})
	tests.check(terrain.get_paint_target_image(&"layer_2").get_data() == image(pitch, tiles, 0).get_data(), "Undo can remove both independent targets")
	terrain.set_paint_weights(painted)
	tests.check(terrain.get_paint_target_image(&"layer_1").get_data() == first.get_data() and terrain.get_paint_weights() == painted,
			"Redo restores a byte-exact state on the full far edge and both components")
	terrain.free()


func legacy_migration(tests) -> void:
	var terrain := fixture(tests, 64)
	var pixels := PackedByteArray()
	pixels.resize(64 * 64 * 3)
	var off := (17 * 64 + 33) * 3
	pixels[off] = 130
	pixels[off + 1] = 40
	terrain.set_paint_weights({Vector2i.ZERO: pixels})
	var original := terrain.get_paint_weights()
	var layer_two := terrain.get_paint_target_image(&"layer_2").get_data()
	tests.check(terrain.get_paint_target_image(&"layer_1").get_data()[17 * 65 + 33] == 130, "A legacy 3-channel save reads through the independent target API")
	var replacement := image(64, Vector2i.ONE, 199)
	terrain.set_paint_target_image(&"layer_1", replacement)
	tests.check(terrain.get_paint_target_image(&"layer_1").get_data() == replacement.get_data(), "The new native target overrides its legacy channel")
	tests.check(terrain.get_paint_target_image(&"layer_2").get_data() == layer_two, "Another target still reads the original legacy source")
	terrain.set_paint_weights(original)
	tests.check(terrain.get_paint_weights() == original, "Restoring a pre-migration snapshot recovers its original shape")
	terrain.free()


func editable_state(tests) -> void:
	var terrain := fixture(tests, 64, Vector2i(2, 1))
	var source := image(64, Vector2i(2, 1), 211, 13)
	terrain.set_paint_target_image(&"moss_cover", source)
	terrain.set_paint_target_blend_group(&"moss_cover", &"Ground")
	terrain.set_paint_component_allowed(&"moss_cover", Vector2i(1, 0), true)
	var configured := terrain.get_paint_weights()
	tests.check(terrain.get_paint_target_keys().has("moss_cover"), "A custom target key is discoverable")
	tests.check(terrain.is_paint_component_allowed(&"moss_cover", Vector2i(1, 0)) and not terrain.is_paint_component_allowed(&"moss_cover", Vector2i.ZERO),
			"Allow List entries are keyed by component and target")
	terrain.set_paint_weights({})
	tests.check(not terrain.get_paint_target_keys().has("moss_cover"), "Undo removes a custom target and its options")
	terrain.set_paint_weights(configured)
	tests.check(terrain.get_paint_target_blend_group(&"moss_cover") == &"Ground" and terrain.is_paint_component_allowed(&"moss_cover", Vector2i(1, 0)),
			"Redo restores the custom target and its editing options")
	tests.check(terrain.get_paint_target_image(&"moss_cover").get_data() == source.get_data(), "A custom target has an independent byte-exact map")
	terrain.free()


func named_target_materials(tests) -> void:
	var terrain := fixture(tests, 64)
	var paint := LegacySpecularMaterial3D.new()
	paint.resource_name = "Moss"
	paint.albedo_color = Color(0.08, 0.3, 0.1)
	var stone := LegacySpecularMaterial3D.new()
	stone.resource_name = "Basalt"
	stone.specular_strength = 0.2
	terrain.set_paint_target_material(&"moss_cover", paint)
	terrain.set_paint_target_material(&"basalt", stone)
	tests.check(terrain.get_visible_paint_target_keys() == PackedStringArray(["base", "layer_1", "layer_2", "layer_3", "basalt", "moss_cover"]),
			"Custom materials extend the stable palette beyond four built-in slots")
	tests.check(terrain.get_paint_target_material(&"moss_cover") == paint and terrain.get_paint_target_material(&"basalt") == stone,
			"Each stable key identifies its own editable Legacy material")
	var scene := PackedScene.new()
	tests.check(scene.pack(terrain) == OK, "Pack the named material definitions in the terrain scene")
	var rebuilt := scene.instantiate() as CrimsonTerrain
	tests.check(rebuilt.get_visible_paint_target_keys() == terrain.get_visible_paint_target_keys()
			and rebuilt.get_paint_target_material(&"moss_cover") == paint, "The packed scene restores its named paint targets and resources")
	rebuilt.free()
	terrain.free()


func legacy_blend_projection(tests) -> void:
	var terrain := fixture(tests, 64)
	var grass := image(64, Vector2i.ONE, 64)
	var dirt := image(64, Vector2i.ONE, 96)
	terrain.set_paint_target_image(&"layer_1", grass)
	terrain.set_paint_target_image(&"layer_2", dirt)
	tests.check(terrain.get_paint_target_blend_mode(&"layer_1") == 0, "New targets default to No Weight Blending")
	terrain.set_paint_target_blend_mode(&"layer_1", 1)
	terrain.set_paint_target_blend_mode(&"layer_2", 1)
	var coarse: Dictionary = terrain.get_paint_weights().coarse
	var bytes: PackedByteArray = coarse.get(Vector2i.ZERO, PackedByteArray())
	tests.check(bytes.size() == 64 * 64 * 3 and bytes[0] == 102 and bytes[1] == 153,
			"The 64:96 authored ratio occupies the full final Legacy blend group")
	tests.check(terrain.get_paint_target_image(&"layer_1").get_data() == grass.get_data()
			and terrain.get_paint_target_image(&"layer_2").get_data() == dirt.get_data(), "Changing blend modes preserves both exact raw weightmaps")
	var packed := PackedScene.new()
	if packed.pack(terrain) == OK:
		var reopened := packed.instantiate() as CrimsonTerrain
		tests.check(reopened.get_paint_target_blend_mode(&"layer_1") == 1 and reopened.get_paint_target_blend_mode(&"layer_2") == 1,
				"The selected blend method survives terrain scene serialization")
		reopened.free()
	terrain.free()


func target_with_patch(pitch: int, tiles: Vector2i, patch: Rect2i, value: int) -> Image:
	var sample_size := tiles * pitch + Vector2i.ONE
	var data := PackedByteArray()
	data.resize(sample_size.x * sample_size.y)
	for z in range(patch.position.y, patch.end.y):
		for x in range(patch.position.x, patch.end.x):
			data[z * sample_size.x + x] = value
	return Image.create_from_data(sample_size.x, sample_size.y, false, Image.FORMAT_L8, data)


func read_sample(terrain: CrimsonTerrain, layer: StringName, sample: Vector2i) -> int:
	var weights := terrain.get_paint_target_image(layer)
	return weights.get_data()[sample.y * weights.get_width() + sample.x]


func independent_transfer(tests, pitch: int) -> void:
	var tiles := Vector2i(2, 1)
	var terrain := fixture(tests, pitch, tiles)
	if not terrain.has_terrain():
		terrain.free()
		return
	var step := 125.0 / pitch
	var patch := Rect2i(10, 10, 9, 9)
	var destination := Vector2i(pitch + 14, 14)
	terrain.set_paint_target_image(&"layer_1", target_with_patch(pitch, tiles, patch, 210))
	terrain.set_paint_target_image(&"layer_2", target_with_patch(pitch, tiles, patch, 223))
	var previous := terrain.get_heights()
	var clip := terrain.copy_height_region(Rect2(Vector2(patch.position) * step, Vector2(patch.size - Vector2i.ONE) * step), true)
	tests.check(not clip.is_empty(), "Capture a native clip while selecting paint targets")
	var point := Vector3(destination.x * step, 0, destination.y * step)
	tests.check(terrain.paste_height_region(point, clip, 1.0, 90.0, 0.0, 0, true), "Paste a rotated clip across a tile boundary")
	tests.check(read_sample(terrain, &"layer_1", destination) == 210 and read_sample(terrain, &"layer_2", destination) == 223,
			"The two pasted target channels can overlap without proportional redistribution")
	tests.check(terrain.get_heights() == previous, "Transferring paint on flat terrain leaves heights unchanged")
	terrain.free()


func independent_mirror(tests, pitch: int) -> void:
	var terrain := fixture(tests, pitch)
	if not terrain.has_terrain():
		terrain.free()
		return
	var step := 125.0 / pitch
	var patch := Rect2i(8, 10, 9, 9)
	terrain.set_paint_target_image(&"layer_1", target_with_patch(pitch, Vector2i.ONE, patch, 205))
	terrain.set_paint_target_image(&"layer_2", target_with_patch(pitch, Vector2i.ONE, patch, 229))
	var target := Vector2i(28, 14)
	tests.check(terrain.mirror_height_region(Rect2(0, 0, 40.0 * step, 40.0 * step), 0, 0, true), "Copy the left half's weights to the right half")
	tests.check(read_sample(terrain, &"layer_1", target) == 205 and read_sample(terrain, &"layer_2", target) == 229,
			"Mirrored overlaps retain both native paint weights")
	tests.check(read_sample(terrain, &"layer_1", Vector2i(11, 14)) == 205, "Mirroring leaves the source half unchanged")
	terrain.free()


