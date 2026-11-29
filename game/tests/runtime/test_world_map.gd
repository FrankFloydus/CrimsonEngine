extends RefCounted

const MapPreview := preload("res://addons/weather_preview/world_map_preview.gd")
const CloudBanks := preload("res://world/environment/weather/world_map_cloud_banks.gd")
const CloudShelves := preload("res://world/environment/weather/world_map_cloud_shelves.tscn")

const RADIAL_SLICES := 14
const AZIMUTH_SLICES := 72

const WORLD_SIZE := Vector2i(1201, 847)
const FOCUS_LIMIT_HORIZONTAL := 45000.0 / (70.0 * sqrt(2.0))
const TARGETS := [
	["vertical view", Vector2(140, 230), 100.0, Vector3.DOWN, Vector2(140, 230)],
	["descending east", Vector2(140, 230), 30.0, Vector3(1, -1, 0), Vector2(170, 230)],
	["descending west", Vector2(140, 230), 30.0, Vector3(-1, -1, 0), Vector2(110, 230)],
	["descending south", Vector2(140, 230), 30.0, Vector3(0, -1, 1), Vector2(140, 260)],
	["shallow angle", Vector2(140, 230), 30.0, Vector3(1, -0.05, 0), Vector2(140, 230)],
	["upward view", Vector2(140, 230), 30.0, Vector3(1, 1, 0), Vector2(140, 230)],
	["camera below water", Vector2(140, 230), -30.0, Vector3(1, -1, 0), Vector2(140, 230)],
	["projection distance cap", Vector2(140, 230), 800.0, Vector3(1, -1, 0), Vector2(140 + FOCUS_LIMIT_HORIZONTAL, 230)],
	["project to eastern edge", Vector2(1190, 300), 30.0, Vector3(1, -1, 0), Vector2(WORLD_SIZE.x, 300)],
	["clamp northwest corner", Vector2(-29, -61), 20.0, Vector3.DOWN, Vector2.ZERO],
	["clamp southeast corner", Vector2(1239, 980), 20.0, Vector3.DOWN, Vector2(WORLD_SIZE)],
]


func run(tests) -> void:
	_test_focus(tests)
	_test_cloud_banks(tests)
	_test_compositor_fallback(tests)
	await _test_rebased_focus(tests)


func _test_focus(tests) -> void:
	var fixture := Node3D.new()
	var streaming := StreamingWorld.new()
	streaming.world_size = WORLD_SIZE
	streaming.cell_size = 64
	streaming.process_mode = Node.PROCESS_MODE_DISABLED
	fixture.add_child(streaming)
	var terrain := CrimsonTerrain.new()
	terrain.position = Vector3(-17, 9, 34)
	terrain.scale.y = 2.0
	terrain.water_enabled = false
	fixture.add_child(terrain)
	var view := Camera3D.new()
	fixture.add_child(view)
	tests.root.add_child(fixture)
	var layouts := [
		["untransformed world", Transform3D.IDENTITY, -3.0],
		["translated world", Transform3D(Basis.IDENTITY, Vector3(-218, 64, 268)), 4.0],
		["rotated world", Transform3D(Basis(Vector3.UP, PI / 3.0), Vector3.ZERO), 123.0],
		["translated and rotated world", Transform3D(Basis(Vector3.UP, -PI / 5.0), Vector3(740, -40, -25)), 0.0],
	]
	for layout: Array in layouts:
		streaming.transform = layout[1]
		terrain.water_level = layout[2]
		var sea_level := 9.0 + 2.0 * terrain.water_level
		for sample: Array in TARGETS:
			tests.run_case("focus / %s / %s" % [layout[0], sample[0]], func() -> void:
				var start: Vector2 = sample[1]
				var expected: Vector2 = sample[4]
				_aim_camera(view, streaming, start, sea_level + float(sample[2]), sample[3])
				_check_focus(tests, view, streaming, terrain, expected, sea_level)
			)
	fixture.free()


func _test_rebased_focus(tests) -> void:
	var fixture := Node3D.new()
	var probe := Node3D.new()
	probe.name = "Probe"
	probe.position = Vector3(701, 20, 420)
	fixture.add_child(probe)
	var streaming := StreamingWorld.new()
	streaming.world_size = WORLD_SIZE
	streaming.cell_size = 32
	streaming.streaming_source = ^"../Probe"
	fixture.add_child(streaming)
	var terrain := CrimsonTerrain.new()
	terrain.water_level = 10.0
	terrain.water_enabled = false
	fixture.add_child(terrain)
	var view := Camera3D.new()
	fixture.add_child(view)
	tests.root.add_child(fixture)
	await tests.physics_frame
	tests.run_case("focus / streaming fixture has a deliberate floating origin", func() -> void:
		tests.check(streaming.get_origin_offset() == Vector3(672, 0, 416), "Origin uses the actual loaded cell coordinates")
	)
	for sample: Array in TARGETS:
		tests.run_case("focus / floating origin / %s" % sample[0], func() -> void:
			_aim_camera(view, streaming, sample[1], 10.0 + float(sample[2]), sample[3])
			_check_focus(tests, view, streaming, terrain, sample[4], 10.0)
		)
	fixture.free()


func _aim_camera(view: Camera3D, streaming: StreamingWorld, authored: Vector2, height: float, heading: Vector3) -> void:
	var authored_position := Vector3(authored.x, 0, authored.y) - streaming.get_origin_offset()
	var origin := streaming.to_global(authored_position)
	origin.y = height
	var direction := (streaming.global_basis * heading).normalized()
	var up := Vector3.FORWARD if heading == Vector3.DOWN else Vector3.UP
	view.look_at_from_position(origin, origin + direction * 256.0, up)


func _check_focus(tests, view: Camera3D, streaming: StreamingWorld, terrain: CrimsonTerrain, expected: Vector2, sea_level: float) -> void:
	var focus := MapPreview._look_target(view, streaming, terrain)
	var local := streaming.to_local(focus) + streaming.get_origin_offset()
	tests.check(absf(local.x - expected.x) < 0.01 and absf(local.z - expected.y) < 0.01,
			"Expected authored focus %s, got %s" % [expected, Vector2(local.x, local.z)])
	tests.check(is_equal_approx(focus.y, sea_level), "The focus always settles on the terrain's transformed water plane")


func _test_cloud_banks(tests) -> void:
	var requested_sizes := [Vector2(900, 580), Vector2(580, 920), Vector2(640, 640), Vector2(640, 100), Vector2(-640, -320), Vector2.ZERO]
	var banks := CloudBanks.new()
	tests.root.add_child(banks)
	banks.set_process(false)
	var authored := CloudShelves.instantiate()
	for index in requested_sizes.size():
		var requested: Vector2 = requested_sizes[index]
		var extent := requested.abs().max(Vector2.ONE)
		var layer_mask := 1 << (index + 4)
		var focus := Vector3(100 + index, 11.0, -40)
		banks.configure(focus, requested, layer_mask)
		tests.run_case("cloud banks / %s configuration" % requested, func() -> void:
			tests.check(banks.position == focus and banks.get_child_count() == 4, "The map positions four shelves around the requested focus")
			var children := banks.get_children()
			banks.configure(focus + Vector3(3, 7, -4), requested, layer_mask)
			tests.check(banks.get_children() == children, "Recenter without reallocating meshes or materials")
			tests.check(banks.position == focus + Vector3(3, 7, -4), "The existing shelf set follows a new focus point")
		)
		for layer in banks.get_child_count():
			var shelf := banks.get_child(layer) as MeshInstance3D
			tests.run_case("cloud banks / %s / shelf %d topology and fade" % [requested, layer], func() -> void:
				_test_shelf(tests, shelf, authored.get_child(layer), extent, layer_mask)
			)
		tests.run_case("cloud banks / %s / phase advances and wraps" % requested, func() -> void:
			banks._elapsed = 0.0
			banks._process(CloudBanks.DRIFT_PERIOD * 0.25)
			var quarter_cycle := _read_bank_drift(banks)
			tests.check(quarter_cycle.size() == 4 and quarter_cycle.count(0.25) == 4, "Each shelf receives one synchronized quarter cycle")
			banks._process(CloudBanks.DRIFT_PERIOD)
			tests.check(_read_bank_drift(banks) == quarter_cycle, "A full loop wraps to the same shader phase")
		)
	authored.free()
	banks.free()


func _test_shelf(tests, shelf: MeshInstance3D, authored: MeshInstance3D, extent: Vector2, layer_mask: int) -> void:
	tests.check(shelf != null and shelf.mesh is ArrayMesh, "The shelf has an authored mesh")
	if shelf == null or not shelf.mesh is ArrayMesh:
		return
	tests.check(authored.mesh == shelf.mesh and authored.name == shelf.name, "The preview uses the authored mesh from the standalone scene")
	var material := shelf.material_override as ShaderMaterial
	var authored_material := authored.material_override as ShaderMaterial
	tests.check(authored_material != material, "The preview updates a local material copy")
	var authored_fade: float = authored_material.get_shader_parameter(&"terrain_fade_distance")
	var actual_fade: float = material.get_shader_parameter(&"terrain_fade_distance")
	tests.check(is_equal_approx(actual_fade, authored_fade * minf(extent.x, extent.y)), "The authored shelf soft intersection follows the map height scale")
	tests.check(shelf.layers == layer_mask and shelf.cast_shadow == GeometryInstance3D.SHADOW_CASTING_SETTING_OFF and shelf.gi_mode == GeometryInstance3D.GI_MODE_DISABLED,
			"Cloud shelves stay on the detached map mask and leave world lighting intact")
	tests.check(shelf.position.y > 0.0 and shelf.position.y < minf(extent.x, extent.y) * 0.1, "The shelf sits low above the focus plane")
	var has_surface := shelf.mesh.get_surface_count() == 1
	tests.check(has_surface, "A shelf contains one drawable surface")
	if not has_surface:
		return
	var arrays := shelf.mesh.surface_get_arrays(0)
	var has_channels := (
		arrays.size() == Mesh.ARRAY_MAX and arrays[Mesh.ARRAY_VERTEX] is PackedVector3Array
		and arrays[Mesh.ARRAY_TEX_UV] is PackedVector2Array and arrays[Mesh.ARRAY_COLOR] is PackedColorArray
		and arrays[Mesh.ARRAY_INDEX] is PackedInt32Array
	)
	tests.check(has_channels, "The mesh has vertices, UVs, opacity, and indices")
	if not has_channels:
		return
	var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var uv: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV]
	var colors: PackedColorArray = arrays[Mesh.ARRAY_COLOR]
	var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	var ring_width := AZIMUTH_SLICES + 1
	var sample_count := (RADIAL_SLICES + 1) * ring_width
	var valid_channels := vertices.size() == sample_count and colors.size() == sample_count and uv.size() == sample_count
	tests.check(valid_channels and indices.size() == RADIAL_SLICES * AZIMUTH_SLICES * 6, "Every shelf ring carries position, UV, alpha, and two triangles per segment")
	if not valid_channels:
		return
	var continuous := true
	for ring in RADIAL_SLICES + 1:
		var start := ring * ring_width
		var end := start + ring_width - 1
		continuous = continuous and vertices[start].is_equal_approx(vertices[end]) and uv[start].is_equal_approx(uv[end]) and colors[start] == colors[end]
	tests.check(continuous, "The angular seam closes across position, texture, and opacity")
	var invisible_edges := true
	for spoke in ring_width:
		invisible_edges = invisible_edges and colors[spoke].a <= 1.0 / 255.0 and colors[sample_count - ring_width + spoke].a <= 1.0 / 255.0
	var visible_band := false
	for color in colors:
		visible_band = visible_band or color.a > 0.5
	tests.check(invisible_edges and visible_band, "The hole and outer rim feather away while the shelf interior carries opacity")
	var bounds := (shelf.transform * shelf.mesh.get_aabb()).size
	tests.check(bounds.x > extent.x and bounds.z > extent.y, "The shelf geometry covers the map footprint on both axes")


func _read_bank_drift(banks: Node3D) -> Array[float]:
	var values: Array[float] = []
	for child in banks.get_children():
		var shelf := child as MeshInstance3D
		if shelf == null:
			continue
		var material := shelf.material_override as ShaderMaterial
		if material != null:
			var drift: Variant = material.get_shader_parameter(&"u_drift")
			if drift is float:
				values.append(drift)
	return values


func _test_compositor_fallback(tests) -> void:
	if RenderingServer.get_rendering_device() == null:
		tests.run_case("map lens / no rendering device keeps source compositor", func() -> void:
			var base := Compositor.new()
			var effects: Array[CompositorEffect] = [CompositorEffect.new()]
			base.compositor_effects = effects
			tests.check(MapPreview._map_compositor(base) == base, "The map preserves existing effects without a compute-capable backend")
			tests.check(base.compositor_effects == effects, "Fallback leaves source effect order unchanged")
			tests.check(MapPreview._map_compositor(null) == null, "Fallback can leave a scene's absent compositor absent")
		)
