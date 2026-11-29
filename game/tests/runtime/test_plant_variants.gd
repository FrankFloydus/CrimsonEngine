extends RefCounted

const PROTOTYPES := "res://world/foliage"
const VARIANT_GROUPS := [
	{ "names": ["broadleaf-oak-01", "broadleaf-oak-02"], "role": "tree" },
	{ "names": ["crimson-ridge-fir-01", "crimson-ridge-fir-02"], "role": "tree" },
	{ "names": ["snowy-alpine-pine-01", "snowy-alpine-pine-02"], "role": "tree" },
	{ "names": ["woodland-fir-01", "woodland-fir-02"], "role": "tree" },
	{ "names": ["fern-01", "fern-02"], "role": "plant" },
	{ "names": ["meadow-grass-01", "meadow-grass-02"], "role": "plant" },
	{ "names": ["wildflowers-01", "wildflowers-02"], "role": "plant" },
	{ "names": ["crimson-coastal-floor", "crimson-coastal-meadow", "crimson-coastal-seedheads"], "role": "groundcover" },
]


func run(tests) -> void:
	for group in VARIANT_GROUPS:
		for plant in group.names:
			tests.run_case("Authored plant %s has a valid placement source" % plant, check_placement_source.bind(tests, plant))
			tests.run_case("Authored plant %s retains mesh and wind materials" % plant, check_source_materials.bind(tests, plant, group.role))
		if group.names.size() == 2:
			tests.run_case("%s and %s contain distinct geometry" % [group.names[0], group.names[1]],
					check_variant_pair.bind(tests, group.names[0], group.names[1]))


func load_type(plant: String) -> CrimsonFoliageType:
	return ResourceLoader.load(PROTOTYPES.path_join(plant + ".tres"), "CrimsonFoliageType") as CrimsonFoliageType


func check_placement_source(tests, plant: String) -> void:
	var type := load_type(plant)
	tests.check(type != null, "The authored palette entry loads as a reusable native foliage resource")
	if type == null:
		return
	tests.check(not type.resource_name.is_empty() and type.density > 0.0 and type.min_spacing > 0.0,
			"The resource describes an authored palette item with a positive spacing and density")
	var source := type.source as PackedScene
	tests.check(source != null and source.can_instantiate(), "The entry points to an instantiable PackedScene")
	if source == null or not source.can_instantiate():
		return
	var bounds := type.get_bounds()
	var contact := type.get_contact_point()
	tests.check(bounds.has_volume() and bounds.position.is_finite() and bounds.end.is_finite(), "The authored plant provides finite render and placement bounds")
	tests.check(contact.is_finite() and absf(contact.y - bounds.position.y) < 0.001, "The foliage pivot contacts the mesh at its base")
	var shifted := Vector3(24, 2, 32)
	var placement := type.make_transform(shifted, Vector3.UP, 1723)
	var anchor := placement * contact
	var up := placement.basis.y.normalized()
	var anchor_offset := anchor - shifted
	var offset_along_up := anchor_offset.dot(up)
	tests.check(anchor_offset.distance_to(up * offset_along_up) < 0.001, "Rotation and scale keep the base anchored along the plant's local up axis")
	tests.check(offset_along_up >= minf(type.height_offset.x, type.height_offset.y) - 0.001
			and offset_along_up <= maxf(type.height_offset.x, type.height_offset.y) + 0.001,
			"The local anchor offset stays within the authored limits")
	var terrain := CrimsonTerrain.new()
	terrain.water_enabled = false
	terrain.storage_path = "user://plant-variant-suite-%d" % terrain.get_instance_id()
	terrain.foliage_types = [type]
	tests.root.add_child(terrain)
	tests.check(terrain.create_flat(Vector2i.ONE, 64), "Create an isolated placement surface")
	var added := terrain.apply_foliage_brush(Vector3(32, 0, 32), 1.0, 1.0, 0.5, 0, CrimsonTerrain.FOLIAGE_SINGLE, 19)
	tests.check(added == 1 and terrain.get_foliage_instance_count(0) == 1, "The palette entry can be placed through the terrain foliage brush")
	terrain.free()


func check_source_materials(tests, plant: String, role: String) -> void:
	var type := load_type(plant)
	var source := type.source as PackedScene if type != null else null
	tests.check(source != null and source.can_instantiate(), "The plant has an instantiable source")
	if source == null or not source.can_instantiate():
		return
	var scene := source.instantiate()
	var nodes: Array[Node] = [scene]
	var surface_count := 0
	var opaque_count := 0
	var cutout_count := 0
	var usable_geometry := true
	var usable_wind := true
	var cutout_texture := true
	while not nodes.is_empty():
		var node: Node = nodes.pop_back()
		nodes.append_array(node.get_children())
		var part := node as MeshInstance3D
		if part == null or part.mesh == null:
			continue
		for surface in part.mesh.get_surface_count():
			surface_count += 1
			var geometry := part.mesh.surface_get_arrays(surface)
			var positions: PackedVector3Array = geometry[Mesh.ARRAY_VERTEX]
			usable_geometry = usable_geometry and positions.size() >= 3 and positions[0].is_finite()
			var material := part.get_active_material(surface) as LegacySpecularMaterial3D
			if material != null:
				usable_wind = (usable_wind and material.wind_enabled and material.wind_strength > 0.0
						and part.extra_cull_margin + 0.001 >= material.get_wind_cull_margin())
				if material.alpha_scissor_enabled:
					cutout_count += 1
					cutout_texture = (cutout_texture and material.albedo_texture != null and material.two_sided
							and material.alpha_scissor_threshold > 0.0 and material.alpha_scissor_threshold < 1.0)
				else:
					opaque_count += 1
			elif role == "groundcover":
				var card := part.get_active_material(surface) as ShaderMaterial
				usable_wind = (usable_wind and card != null
						and card.get_shader_parameter("foliage_texture") is Texture2D
						and float(card.get_shader_parameter("wind_meters")) > 0.0)
			else:
				usable_wind = false
	tests.check(surface_count > 0 and usable_geometry, "The source has renderable plant geometry")
	tests.check(usable_wind, "Every surface retains its wind material and culling allowance")
	if role == "tree":
		tests.check(opaque_count > 0 and cutout_count > 0, "Bark remains opaque while the canopy retains alpha cutout")
		tests.check(cutout_texture, "Tree canopy clipping uses a texture, a valid threshold and both faces")
	scene.free()


func check_variant_pair(tests, first_plant: String, second_plant: String) -> void:
	var first := load_type(first_plant)
	var second := load_type(second_plant)
	tests.check(first != null and second != null, "Both variants load")
	if first == null or second == null:
		return
	tests.check(first.source != second.source and first.resource_name != second.resource_name, "Both variants reference separately authored resources")
	tests.check(not first.get_bounds().size.is_equal_approx(second.get_bounds().size), "Variant geometry changes the asset footprint or height")
