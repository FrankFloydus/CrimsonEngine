extends RefCounted

const CloudGeometry := preload("res://world/environment/weather/cloud_dome_geometry.gd")
const DefaultDome := preload("res://world/environment/weather/clouds/cloud_dome_geometry.res")
const DefaultAurora := preload("res://world/environment/weather/clouds/aurora_ribbon_geometry.res")
const SkyShader := preload("res://world/environment/weather/northern_sky.gdshader")


func run(tests) -> void:
	tests.run_case("cloud dome / editable slot geometry and baked directions", func() -> void:
		var source := DefaultDome.mesh_scene.instantiate()
		tests.check(source.get_child_count() == CloudGeometry.SLOT_COUNT, "The packed dome scene has an editable mesh node for each of its 29 cloud slots")
		tests.check(DefaultDome.baked_directions.size() == CloudGeometry.SLOT_COUNT, "Every slot has its own persisted directional map")
		for slot in CloudGeometry.SLOT_COUNT:
			var sheet := source.get_child(slot) as MeshInstance3D
			tests.check(sheet.owner == source and sheet.get_meta(&"weather_slot") == slot and sheet.material_override is ShaderMaterial,
					"Slot %d has a named, scene-owned sheet with a cloud preview material" % slot)
			var mesh := sheet.mesh
			var image: Image = DefaultDome.baked_directions[slot]
			var arrays := mesh.surface_get_arrays(0)
			tests.check(mesh.get_surface_count() == 1 and not mesh.resource_name.is_empty(), "Slot %d has named editable geometry" % slot)
			tests.check(not arrays[Mesh.ARRAY_INDEX].is_empty() and arrays[Mesh.ARRAY_VERTEX].size() == arrays[Mesh.ARRAY_COLOR].size()
					and arrays[Mesh.ARRAY_VERTEX].size() == arrays[Mesh.ARRAY_TEX_UV].size()
					and arrays[Mesh.ARRAY_VERTEX].size() == arrays[Mesh.ARRAY_NORMAL].size(),
					"Slot %d stores indexed positions, normals, UVs, and opacity" % slot)
			tests.check(image.get_size() == CloudGeometry.DEFAULT_MAP_SIZE and image.get_format() == Image.FORMAT_RGBAH,
					"Slot %d persists matching direction map dimensions and floating-point projections" % slot)
			var max_alpha := 0.0
			var empty_cells := 0
			for y in range(0, image.get_height(), 4):
				for x in range(0, image.get_width(), 4):
					var sample := image.get_pixel(x, y)
					max_alpha = maxf(sample.a, max_alpha)
					if sample.b < 0.001:
						empty_cells += 1
			tests.check(max_alpha > 0.05 and empty_cells > 0, "Slot %d is a visibly masked patch over part of the sky" % slot)
		var map := DefaultDome.texture_array() as Texture2DArray
		tests.check(map != null and map.get_layers() == CloudGeometry.SLOT_COUNT and map.get_width() == CloudGeometry.DEFAULT_MAP_SIZE.x,
				"The persisted map uploads as a shader-ready texture array")
		source.free()
	)
	tests.run_case("cloud dome / authored scene transforms and visibility update the projection", func() -> void:
		var geometry := DefaultDome.duplicate() as CloudGeometry
		var original_map := geometry.texture_array()
		var original_images := geometry.baked_directions.duplicate()
		var source := geometry.mesh_scene.instantiate()
		(source.get_child(4) as MeshInstance3D).rotate_y(PI / 4.0)
		(source.get_child(11) as MeshInstance3D).hide()
		var edited := PackedScene.new()
		tests.check(edited.pack(source) == OK, "Save independent layer edits to a scene")
		source.free()
		geometry.mesh_scene = edited
		var edited_projection := geometry.texture_array()
		var hidden: Image = geometry.baked_directions[11]
		var transparent := Image.create_empty(hidden.get_width(), hidden.get_height(), false, Image.FORMAT_RGBAH)
		tests.check(edited_projection != original_map and hidden.get_data() == transparent.get_data(),
				"A hidden layer has no rendered projection")
		tests.check(geometry.baked_directions[4].get_data() != original_images[4].get_data(),
				"Rotating a sheet updates its directional footprint")
		tests.check(geometry.baked_directions[8] == original_images[8] and geometry.texture_array() == edited_projection,
				"Unedited layers and the final array reuse their cache")
	)
	tests.run_case("cloud dome / belt wraps and fog stays below the cap", func() -> void:
		for slot in [8, 12, 15, 16, 17, 18]:
			var image: Image = DefaultDome.baked_directions[slot]
			var western := image.get_pixel(0, 33)
			var eastern := image.get_pixel(image.get_width() - 1, 33)
			tests.check(minf(western.a, eastern.a) > 0.1 and absf(western.a - eastern.a) < 0.05,
					"Belt %d crosses the back meridian with continuous opacity" % slot)
			tests.check(absf(western.r - eastern.r) > 1.9 and absf(angle_difference(western.r * TAU, eastern.r * TAU)) < 0.1,
					"Belt %d repeats whole artwork tiles through the seam" % slot)
		var fog: Image = DefaultDome.baked_directions[28]
		var cap: Image = DefaultDome.baked_directions[27]
		var meridian := fog.get_width() / 2
		tests.check(fog.get_pixel(meridian, 5).a > 0.99 and fog.get_pixel(meridian, 50).a == 0.0,
				"The fill geometry is opaque under the rim and clears above it")
		tests.check(cap.get_pixel(meridian, 5).a == 0.0 and cap.get_pixel(meridian, 150).a > 0.99,
				"The cap geometry covers the upper sky and clears below the rim")
	)
	tests.run_case("cloud dome / rebuild interpolates UV and alpha from nearest triangle", func() -> void:
		var geometry := CloudGeometry.new()
		var mesh := ArrayMesh.new()
		var coordinates := PackedVector2Array([Vector2.ZERO, Vector2.RIGHT, Vector2(0.5, 1.0)])
		_add_triangle(mesh, 2.0, coordinates, Vector3.ONE)
		_add_triangle(mesh, 1.0, coordinates, Vector3(0.18, 0.64, 0.92))
		geometry.meshes.append(mesh)
		geometry.rebuild_direction_map(Vector2i(80, 48))
		var map: Image = geometry.baked_directions[0]
		var x := 41
		var y := 11
		var bearing := TAU * (float(x) + 0.5) / map.get_width() - PI
		var elevation := lerpf(CloudGeometry.MIN_ELEVATION, CloudGeometry.MAX_ELEVATION, (float(y) + 0.5) / map.get_height())
		var direction := Vector3(sin(bearing) * cos(elevation), sin(elevation), -cos(bearing) * cos(elevation))
		var intersection := direction * (-4.0 / direction.z)
		var expected_uv := (Vector2(intersection.x, intersection.y) + Vector2(2.0, 1.0)) * 0.25
		var weight_c := expected_uv.y
		var weight_b := expected_uv.x - 0.5 * weight_c
		var expected_alpha := (1.0 - weight_b - weight_c) * 0.18 + weight_b * 0.64 + weight_c * 0.92
		var projected := map.get_pixel(x, y)
		tests.check(Vector2(projected.r, projected.g).distance_to(expected_uv) < 0.002, "Projected UV is perspective-correct across the actual triangle")
		tests.check(is_equal_approx(projected.b, 1.0) and absf(projected.a - expected_alpha) < 0.005,
				"The nearest triangle supplies interpolated vertex opacity, with independent occupancy")
		tests.check(map.get_pixel(2, y).b == 0.0 and geometry.baked_directions[1].get_pixel(x, y).b == 0.0,
				"Outside the triangle and in an empty slot the mesh contributes nothing")
	)
	tests.run_case("aurora / two heights and independent ribbon artwork", func() -> void:
		var geometry := DefaultAurora.texture_array() as Texture2DArray
		var art := DefaultAurora.artwork_texture() as Texture2DArray
		tests.check(geometry != null and geometry.get_layers() == 6 and DefaultAurora.meshes.size() == 6,
				"The regular and colored auroras each supply three real ribbon meshes")
		tests.check(art != null and art.get_layers() == 3 and art.has_mipmaps(), "Two streak patterns and the swirl retain separate filtered artwork")
		for layer in 3:
			var high: Image = DefaultAurora.baked_directions[layer]
			var low: Image = DefaultAurora.baked_directions[layer + 3]
			tests.check(_coverage_height(high) > _coverage_height(low) + 4.0, "Variant ribbon %d projects lower in the sky" % layer)
	)
	if RenderingServer.get_rendering_device() != null:
		await _render_atmosphere_and_aurora(tests)


func _coverage_height(image: Image) -> float:
	var coverage := 0.0
	var elevation := 0.0
	for y in range(0, image.get_height(), 3):
		for x in range(0, image.get_width(), 5):
			var alpha := image.get_pixel(x, y).a
			coverage += alpha
			elevation += alpha * y
	return elevation / maxf(coverage, 0.0001)


func _render_atmosphere_and_aurora(tests) -> void:
	tests.begin_case("sky render / Fog Far behind measured dome rim and additive aurora")
	var view := SubViewport.new()
	view.size = Vector2i(320, 240)
	view.own_world_3d = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	var camera := Camera3D.new()
	camera.fov = 34.0
	view.add_child(camera)
	var environment := WorldEnvironment.new()
	var material := ShaderMaterial.new()
	material.shader = SkyShader
	var sky := Sky.new()
	sky.sky_material = material
	sky.radiance_size = Sky.RADIANCE_SIZE_32
	environment.environment = Environment.new()
	environment.environment.background_mode = Environment.BG_SKY
	environment.environment.sky = sky
	view.add_child(environment)
	material.set_shader_parameter(&"source_weather_grade", true)
	material.set_shader_parameter(&"source_sky_fog_far", Vector3(0.40, 0.03, 0.02))
	material.set_shader_parameter(&"horizon_color", Vector3(0.02, 0.03, 0.42))
	material.set_shader_parameter(&"sky_lower_color", Vector3(0.02, 0.03, 0.42))
	material.set_shader_parameter(&"zenith_color", Vector3(0.02, 0.03, 0.42))
	material.set_shader_parameter(&"sun_disc_visibility", 0.0)
	material.set_shader_parameter(&"sun_glare_visibility", 0.0)
	material.set_shader_parameter(&"moon_visibility", Vector2.ZERO)
	material.set_shader_parameter(&"sky_eye_height", 8000.0)
	tests.root.add_child(view)
	camera.make_current()
	var rim := await _render_image(view)
	var below := rim.get_pixel(160, 155)
	var lower_rim := rim.get_pixel(160, 116)
	var upper_rim := rim.get_pixel(160, 110)
	var above := rim.get_pixel(160, 75)
	tests.check(below.r > below.b * 2.0 and above.b > above.r * 2.0, "Fog Far fills below the dome while weather blue fills above it")
	tests.check(lower_rim.r > upper_rim.r and upper_rim.b > lower_rim.b, "The first two degrees retain the authored red-to-blue opacity ramp")
	material.set_shader_parameter(&"aurora_mesh_enabled", true)
	material.set_shader_parameter(&"aurora_ribbon_directions", DefaultAurora.texture_array())
	material.set_shader_parameter(&"aurora_ribbon_art", DefaultAurora.artwork_texture())
	camera.rotation_degrees.x = 33.0
	camera.fov = 65.0
	var sky_without_aurora := await _render_image(view)
	material.set_shader_parameter(&"aurora_weights", Vector4(0.0, 0.0, 1.0, 0.0))
	var sky_with_aurora := await _render_image(view)
	material.set_shader_parameter(&"aurora_ribbon_phase", 0.28)
	var animated_aurora := await _render_image(view)
	tests.check(float(sky_without_aurora.compute_image_metrics(sky_with_aurora, false).mean) > 1.0, "The active aurora writes visible color over the background")
	tests.check(float(sky_with_aurora.compute_image_metrics(animated_aurora, false).mean) > 0.10, "The authored ribbon material drifts when the controller phase advances")
	view.free()
	tests.end_case()


func _render_image(view: SubViewport) -> Image:
	for frame in 4:
		await RenderingServer.frame_post_draw
	var result := view.get_texture().get_image()
	result.convert(Image.FORMAT_RGBA8)
	return result


func _add_triangle(mesh: ArrayMesh, scale_value: float, uv: PackedVector2Array, alpha: Vector3) -> void:
	var buffers := []
	buffers.resize(Mesh.ARRAY_MAX)
	buffers[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(-2.0, -1.0, -4.0) * scale_value,
			Vector3(2.0, -1.0, -4.0) * scale_value, Vector3(0.0, 3.0, -4.0) * scale_value])
	buffers[Mesh.ARRAY_TEX_UV] = uv
	buffers[Mesh.ARRAY_COLOR] = PackedColorArray([Color(1.0, 1.0, 1.0, alpha.x), Color(1.0, 1.0, 1.0, alpha.y), Color(1.0, 1.0, 1.0, alpha.z)])
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, buffers)
