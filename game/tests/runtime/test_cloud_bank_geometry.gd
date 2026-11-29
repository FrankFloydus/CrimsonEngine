extends RefCounted

const TerrainClouds := preload("res://world/environment/weather/terrain_clouds.gd")
const CloudBankAnchor := preload("res://world/environment/weather/cloud_banks/cloud_bank_anchor.gd")
const NorthernLayout := preload("res://world/environment/weather/cloud_banks/northern_world_cloud_layout.tscn")
const Weather := preload("res://world/environment/weather/weather.gd")
const ANCHORS := [Vector3(80, 190, -500), Vector3(240, 164, -560), Vector3(-60, 218, -640)]


func run(tests) -> void:
	for preset: PackedScene in TerrainClouds.BANK_MODELS:
		tests.run_case("bank prefab %s" % preset.resource_path.get_file(), _test_bank_prefab.bind(tests, preset))
	for rotated: bool in [false, true]:
		for origin: Vector3 in [Vector3.ZERO, Vector3(125, 0, 375), Vector3(-620, 15, 1000)]:
			tests.run_case("bank rebasing %s rotated %s" % [origin, rotated], _test_rebase.bind(tests, origin, rotated))
	tests.run_case("weather can replace a bank model without moving its anchor", _test_override.bind(tests))
	tests.run_case("weather density and wind drive the instanced bank material", _test_weather_inputs.bind(tests))
	tests.run_case("scene markers drive cloud pose and forecast blending", _test_scene_markers.bind(tests))
	tests.run_case("northern cloud layout uses all three bank scenes", _test_layout.bind(tests))
	tests.run_case("detached weather preview resolves markers relative to the edited scene", _test_detached_preview.bind(tests))


func _test_bank_prefab(tests, preset: PackedScene) -> void:
	var cloud := preset.instantiate() as Node3D
	tests.check(cloud != null, "cloud bank is a reusable 3D scene")
	if cloud == null:
		return
	var atlas_rows := {}
	var meshes := {}
	var sheet_depths := {}
	for sheet_name: StringName in [&"CloudBody", &"UpperWisps", &"LowerCloud", &"TrailingWisps"]:
		var sheet := cloud.get_node_or_null(NodePath(sheet_name)) as MeshInstance3D
		tests.check(sheet != null and sheet.owner == cloud, "%s is an owned, editable mesh node" % sheet_name)
		if sheet == null or sheet.mesh == null:
			continue
		var aabb := sheet.mesh.get_aabb()
		var arrays := sheet.mesh.surface_get_arrays(0)
		var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var coordinates: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV]
		var tint: PackedColorArray = arrays[Mesh.ARRAY_COLOR]
		var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
		tests.check(aabb.size.x > 110 and aabb.size.y > 20 and aabb.size.z > 7, "the layer curves in world space")
		tests.check(vertices.size() == coordinates.size() and vertices.size() == tint.size() and vertices.size() == normals.size(), "every vertex has UV, opacity and a normal")
		var strongest_alpha := 0.0
		var rim_alpha := 0.0
		for index in tint.size():
			var uv := coordinates[index]
			strongest_alpha = maxf(strongest_alpha, tint[index].a)
			if is_zero_approx(uv.x) or is_zero_approx(uv.y) or is_equal_approx(uv.x, 1.0) or is_equal_approx(uv.y, 1.0):
				rim_alpha = maxf(rim_alpha, tint[index].a)
		tests.check(rim_alpha == 0.0 and strongest_alpha > 0.95, "the whole sheet rim fades out continuously")
		tests.check(sheet.material_override is ShaderMaterial and sheet.cast_shadow == GeometryInstance3D.SHADOW_CASTING_SETTING_OFF, "banks use a weather material with cloud shadow casting disabled")
		atlas_rows[sheet.get_instance_shader_parameter(&"row_limits")] = true
		meshes[sheet.mesh] = true
		sheet_depths[sheet.position.z] = true
	tests.check(cloud.get_child_count() == 4 and meshes.size() == 4 and sheet_depths.size() == 4, "the four sheets use separate mesh resources and sit at different depths")
	tests.check(atlas_rows.size() == 4, "all four sheets sample independent atlas art")
	cloud.free()


func _test_rebase(tests, offset: Vector3, rotated: bool) -> void:
	var streaming := StreamingWorld.new()
	streaming.position = Vector3(230, 7, -120)
	if rotated:
		streaming.rotation.y = 0.52
	tests.root.add_child(streaming)
	var clouds := TerrainClouds.new(streaming)
	tests.root.add_child(clouds)
	clouds.configure(PackedVector3Array(ANCHORS), _atlas())
	streaming.origin_shifted.emit(offset)
	tests.check(clouds.get_child_count() == ANCHORS.size(), "one cloud scene per authored anchor")
	for index: int in ANCHORS.size():
		var bank := clouds.get_child(index) as Node3D
		var expected := streaming.to_global(ANCHORS[index] - offset)
		tests.check(bank.global_position.is_equal_approx(expected), "moving the origin preserves each bank's authored placement")
	clouds.free()
	streaming.free()


func _test_override(tests) -> void:
	var clouds := TerrainClouds.new(null)
	tests.root.add_child(clouds)
	var anchors := PackedVector3Array([ANCHORS[0]])
	var atlas := _atlas()
	clouds.configure(anchors, atlas)
	var starting := clouds.get_child(0).get_node("CloudBody") as MeshInstance3D
	var starting_mesh := starting.mesh
	var override_models: Array[PackedScene] = [TerrainClouds.BANK_MODELS[1]]
	clouds.configure(anchors, atlas, PackedInt32Array(), override_models)
	var bank := clouds.get_child(0) as Node3D
	var replacement := bank.get_node("CloudBody") as MeshInstance3D
	tests.check(bank.position == anchors[0] and replacement.mesh != starting_mesh, "a new profile swaps shape independently of placement")
	clouds.configure(anchors, atlas, PackedInt32Array(), override_models)
	tests.check(clouds.get_child(0) == bank, "the same configuration reuses the existing bank")
	clouds.free()


func _test_weather_inputs(tests) -> void:
	var clouds := TerrainClouds.new(null)
	tests.root.add_child(clouds)
	clouds.configure(PackedVector3Array([ANCHORS[0]]), _atlas())
	var surface := clouds.get_child(0).get_node("CloudBody") as MeshInstance3D
	var material := surface.material_override as ShaderMaterial
	clouds.sample(0.0, Color.WHITE, Color.GRAY)
	tests.check(not clouds.visible, "zero density conceals all bank geometry")
	clouds.sample(0.52, Color.WHITE, Color.GRAY)
	tests.check(clouds.visible and is_equal_approx(float(material.get_shader_parameter(&"density")), 0.52), "live opacity reaches the reusable material")
	clouds.advance(Vector2(10, 8), 1.0)
	tests.check(float(material.get_shader_parameter(&"drift")) > 0.0, "wind changes the projected art phase")
	clouds.set_lightning(0.41)
	tests.check(is_equal_approx(float(material.get_shader_parameter(&"flash")), 0.41), "weather lightning lights the bank")
	clouds.free()


func _atlas() -> Texture2D:
	var atlas := GradientTexture2D.new()
	atlas.gradient = Gradient.new()
	return atlas


func _test_scene_markers(tests) -> void:
	var streaming := StreamingWorld.new()
	streaming.position = Vector3(220, -8, -95)
	streaming.rotation.y = 0.43
	tests.root.add_child(streaming)
	var layout := Node3D.new()
	streaming.add_child(layout)
	var marker := CloudBankAnchor.new()
	marker.bank_model = TerrainClouds.BANK_MODELS[1]
	marker.position = ANCHORS[1]
	marker.rotation.y = -0.35
	marker.scale = Vector3(1.3, 1.6, 1.2)
	marker.weather_coverage = 1
	marker.opacity = 0.6
	layout.add_child(marker)
	var clouds := TerrainClouds.new(streaming)
	tests.root.add_child(clouds)
	clouds.configure_markers(layout, _atlas())
	var bank := clouds.get_child(0) as Node3D
	var surface := bank.get_node(^"CloudBody") as MeshInstance3D
	tests.check(bank.global_transform.is_equal_approx(marker.global_transform), "bank takes the edited move, rotation and scale")
	clouds.sample(1.0, Color.WHITE, Color.GRAY, {0x81A: 1.0})
	tests.check(not clouds.visible, "an overcast bank is absent in clear weather")
	clouds.sample(1.0, Color.WHITE, Color.GRAY, {0x81A: 0.75, 0x12F89: 0.25})
	tests.check(clouds.visible and is_equal_approx(float(surface.get_instance_shader_parameter(&"source_opacity")), 0.075),
		"bank opacity combines authored opacity and weighted weather membership")
	layout.position -= Vector3(120, 0, 395)
	streaming.origin_shifted.emit(Vector3(120, 0, 395))
	tests.check(bank.global_transform.is_equal_approx(marker.global_transform), "the streaming world moves the marker once")
	marker.position.z += 160.0
	clouds.advance(Vector2.ZERO, 0.0)
	tests.check(bank.global_transform.is_equal_approx(marker.global_transform), "moving a marker refreshes its existing render node")
	marker.hide()
	clouds.sample(1.0, Color.WHITE, Color.GRAY, {0x12F89: 1.0})
	tests.check(not clouds.visible, "the scene tree visibility toggle suppresses a bank")
	var atlas := _atlas()
	clouds.configure(PackedVector3Array([ANCHORS[0]]), atlas)
	tests.check(clouds.get_child_count() == 1 and (clouds.get_child(0) as Node3D).global_position.is_equal_approx(streaming.to_global(ANCHORS[0] - Vector3(120, 0, 395))),
		"legacy scene coordinates can be selected again")
	clouds.free()
	streaming.free()


func _test_layout(tests) -> void:
	var layout := NorthernLayout.instantiate() as Node3D
	var models: Dictionary = {}
	var placements: Dictionary = {}
	var coverages: Dictionary = {}
	for marker: CloudBankAnchor in layout.get_children():
		models[marker.bank_model] = true
		placements[marker.position] = true
		coverages[marker.weather_coverage] = true
	tests.check(placements.size() == layout.get_child_count(), "each marker has a distinct world position")
	tests.check(models.size() == TerrainClouds.BANK_MODELS.size() and coverages.size() == 3,
		"layout uses different models and weather coverages")
	layout.free()


func _test_detached_preview(tests) -> void:
	var scene := Node3D.new()
	scene.name = "AuthoredWorld"
	var layout := Node3D.new()
	layout.name = "CloudBankAnchors"
	scene.add_child(layout)
	var authored := Weather.new()
	authored.terrain_cloud_layout = layout
	scene.add_child(authored)
	var preview := Weather.new()
	preview.set_visual_tuning_from(authored)
	layout.name = "RenamedCloudBankLayout"
	tests.check(preview.terrain_cloud_layout == layout, "the detached preview keeps the explicit cloud layout reference after a rename")
	preview.free()
	scene.free()
