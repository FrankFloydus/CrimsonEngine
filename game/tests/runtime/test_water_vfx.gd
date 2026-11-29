extends RefCounted

const TOP_Z := 0.0
const TOE_Z := 3.0
const FALL := ^"GeneratedWater/Waterfall"


func run(tests) -> void:
	await _test_fall_height_and_outlet(tests)
	await _test_authored_effects(tests)
	await _test_rock_contacts(tests)


func _fall_river(drop: float, has_outlet: bool = true) -> CrimsonRiver:
	var river := CrimsonRiver.new()
	var course := PackedVector3Array([Vector3(0, drop, -10), Vector3(0, drop, TOP_Z), Vector3(0, 0, TOE_Z)])
	if has_outlet:
		course.append(Vector3(0, 0, 18))
	river.points = course
	river.widths = PackedFloat32Array([6.0, 6.0, 10.0, 10.0])
	river.waterfall_segments = PackedInt32Array([1])
	river.flow_speed = 3.6
	river.transform = Transform3D(Basis(Vector3.UP, 0.68), Vector3(48, 12, -35))
	return river


func _foam_texture() -> Texture2D:
	var image := Image.create_empty(8, 8, false, Image.FORMAT_RGBA8)
	image.fill(Color(0.6, 0.6, 0.6, 1.0))
	return ImageTexture.create_from_image(image)


func _mesh(tests, parent: Node, path: NodePath) -> MeshInstance3D:
	var visual := parent.get_node_or_null(path) as MeshInstance3D
	if not (visual and visual.mesh and visual.mesh.get_surface_count() > 0 and visual.material_override is ShaderMaterial):
		tests.check(false, "%s generates a mesh and a shader material" % path)
		return null
	var arrays := visual.mesh.surface_get_arrays(0)
	var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var indices = arrays[Mesh.ARRAY_INDEX]
	tests.check(vertices.size() >= 3 and (indices == null or (indices.size() >= 3 and indices.size() % 3 == 0)), "%s produces triangle geometry" % path)
	return visual


func _parameter(visual: MeshInstance3D, name: StringName):
	return (visual.material_override as ShaderMaterial).get_shader_parameter(name)


func _check_particles(tests, parent: Node, path: NodePath) -> GPUParticles3D:
	var spray := parent.get_node_or_null(path) as GPUParticles3D
	tests.check(spray != null, "%s creates a GPU particle emitter" % path)
	if spray == null:
		return null
	tests.check(spray.emitting and spray.amount > 1 and spray.lifetime > 0, "%s starts a continuous spray" % path)
	tests.check(spray.draw_pass_1 != null and spray.process_material != null, "%s has particle motion and a drawable pass" % path)
	tests.check(spray.visibility_aabb.has_volume(), "%s has nonempty culling bounds" % path)
	return spray


func _test_fall_height_and_outlet(tests) -> void:
	var shallow := _fall_river(2.0)
	tests.root.add_child(shallow)
	await tests.process_frame
	tests.run_case("cascade / shallow fall uses local mist and waterline foam", func() -> void:
		var fall := shallow.get_node_or_null(FALL) as Node3D
		tests.check(fall != null, "Explicit drop builds a cascade")
		if fall == null:
			return
		var sheet := _mesh(tests, fall, ^"WaterSheet")
		var foam := _mesh(tests, fall, ^"WhitewaterFoam")
		if sheet and foam:
			var bounds := sheet.mesh.get_aabb()
			tests.check(bounds.position.y <= -1.99 and bounds.size.x >= 9.99, "The sheet reaches the two-metre toe and uses the ten-metre receiving width")
			tests.check(foam.mesh == sheet.mesh, "Surface foam and the shallow sheet share the exact profile")
		_mesh(tests, fall, ^"RiverTransition")
		_mesh(tests, fall, ^"ImpactFoam")
		_mesh(tests, fall, ^"MistPlumeToe")
		_mesh(tests, fall, ^"MistPlumeLift")
		_check_particles(tests, fall, ^"ImpactSpray")
		tests.check(not fall.has_node(^"ImpactSprayCurtain") and not fall.has_node(^"SideStreams"), "The shallow drop omits freefall and tall-plunge effects")
	)
	shallow.free()

	var tall := _fall_river(9.0, false)
	tall.cascade_foam_texture = _foam_texture()
	tests.root.add_child(tall)
	await tests.process_frame
	tests.run_case("cascade / tall fall without a receiving reach", func() -> void:
		var fall := tall.get_node_or_null(FALL) as Node3D
		tests.check(fall != null, "Tall fall builds with an inlet only")
		if fall == null:
			return
		_mesh(tests, fall, ^"SideStreams")
		_mesh(tests, fall, ^"ImpactFoam")
		tests.check(not fall.has_node(^"ImpactSprayCurtain") and not fall.has_node(^"ImpactCrossflow") and not fall.has_node(^"ImpactReboundDroplets"), "Receiver-specific FX require downstream water")
	)

	var course := tall.points
	course.append(Vector3(0, 0, 18))
	tall.points = course
	await tests.process_frame
	tests.run_case("cascade / receiving reach activates strike, crossflow and rebound", func() -> void:
		var fall := tall.get_node_or_null(FALL) as Node3D
		tests.check(fall != null, "Adding the receiving reach rebuilds the waterfall")
		if fall == null:
			return
		var landing := tall.to_global(Vector3(0, 0, TOE_Z))
		tests.check(fall.global_position.is_equal_approx(tall.to_global(Vector3(0, 9, TOP_Z))), "The translated and rotated river places the crest in world space")
		var strike := _mesh(tests, fall, ^"ImpactSprayCurtain")
		if strike:
			var center: Vector3 = _parameter(strike, &"box_center")
			var size: Vector3 = _parameter(strike, &"strike_size")
			tests.check((strike.global_position - strike.global_basis * center).is_equal_approx(landing), "The spray proxy is centered relative to the transformed toe")
			tests.check(size.x > 2 and size.y > 2 and size.z > 2 and _parameter(strike, &"turbulence") is Texture3D, "The strike uses a positive three-dimensional extent and turbulence volume")
		var flow := _mesh(tests, fall, ^"ImpactCrossflow")
		if flow:
			tests.check(flow.global_position.is_equal_approx(landing) and flow.global_basis.z.is_equal_approx(tall.global_basis.z), "Outgoing water starts at the toe and points downstream in world space")
			tests.check(_parameter(flow, &"wet_width") > 5 and _parameter(flow, &"wet_run") > 4 and flow.custom_aabb.size.z > 4, "Outgoing flow spans the impact instead of clipping at the source ribbon")
			tests.check(_parameter(flow, &"foam_texture") == tall.cascade_foam_texture and not _parameter(flow, &"split_around_rock"), "Toe crossflow uses the supplied foam and the unobstructed mode")
		var rebound := _check_particles(tests, fall, ^"ImpactReboundDroplets")
		if rebound:
			tests.check(rebound.global_position.is_equal_approx(landing) and rebound.local_coords, "Droplets simulate relative to the transformed landing")
			tests.check(rebound.use_fixed_seed and rebound.preprocess >= rebound.lifetime, "Droplets use a repeatable seed and warm-start their lifetime")
		tests.check(not fall.has_node(^"MistPlumeToe") and not fall.has_node(^"ImpactFoam"), "The tall receiving reach replaces the fallback impact effects")
	)
	tall.waterfall_segments = PackedInt32Array()
	await tests.process_frame
	tests.run_case("cascade / removing the explicit drop removes generated effects", func() -> void:
		tests.check(not tall.has_node(FALL), "Rebuild removes the retired cascade subtree")
		tests.check(tall.has_node(^"GeneratedWater/RiverSurface"), "The remaining reach still renders as water")
	)
	tall.free()


func _marker(layout: Node3D, name: String, role: StringName, where: Vector3, size: Vector2 = Vector2.ZERO) -> Marker3D:
	var marker := Marker3D.new()
	marker.name = name
	marker.position = layout.transform.affine_inverse() * where
	marker.set_meta(&"source_form_id", "fixture-" + name)
	marker.set_meta(&"role", role)
	marker.set_meta(&"size_m", size)
	layout.add_child(marker)
	return marker


func _test_authored_effects(tests) -> void:
	var river := _fall_river(10.65)
	river.cascade_foam_texture = _foam_texture()
	var layout := Node3D.new()
	layout.name = "EffectLayout"
	layout.transform = Transform3D(Basis(Vector3.UP, 0.42), Vector3(1, 2, -4))
	layout.set_meta(&"waterfall_segment", 1)
	river.add_child(layout)
	river.waterfall_effect_layout = ^"EffectLayout"
	_marker(layout, "LeftBody", &"face_lobe", Vector3(-1.5, 10.65, 0))
	_marker(layout, "RightBody", &"face_lobe", Vector3(1.5, 10.65, 0))
	var churn_marker := _marker(layout, "Churn", &"toe_churn", Vector3(-0.35, 0, 3.2))
	var skirt_marker := _marker(layout, "Skirt", &"toe_skirt", Vector3(1.25, 0, 3.6), Vector2(3.0, 4.0))
	var short_marker := _marker(layout, "Short", &"crest_small_spray", Vector3(-1.0, 10.65, -0.5))
	short_marker.scale = Vector3.ONE * 1.5
	_marker(layout, "Long", &"face_long_spray", Vector3(1.0, 5.65, 1.3))
	_marker(layout, "Strip", &"crest_strip", Vector3(1, 10.65, -0.2), Vector2(3.3, 2.0))
	_marker(layout, "Approach", &"approach_rapids", Vector3(-1, 10.65, -4), Vector2(5.5, 6.5))
	_marker(layout, "Pool", &"pool_rapids", Vector3(0, 0, 7), Vector2(8.5, 6.0))
	_marker(layout, "Undersized", &"pool_rapids", Vector3(0, 0, 8), Vector2(0.1, 0.1))
	_marker(layout, "Unknown", &"unrelated", Vector3.ZERO)
	_marker(layout, "MissingId", &"pool_rapids", Vector3.ZERO).remove_meta(&"source_form_id")
	tests.root.add_child(river)
	await tests.process_frame
	var effects := river.get_node_or_null(^"GeneratedWater/Waterfall/MixwaterEffects") as Node3D
	tests.run_case("cascade layout / recognizes valid roles and ignores metadata errors", func() -> void:
		tests.check(effects != null, "The matching waterfall segment consumes the authored layout")
		if effects:
			tests.check(not effects.has_node(^"Unknown") and not effects.has_node(^"MissingId"), "Unknown roles and markers missing their identity are ignored")
			tests.check(not effects.has_node(^"Undersized/PoolRapids"), "An undersized footprint does not allocate a foam mesh")
	)
	if effects == null:
		river.free()
		return

	tests.run_case("cascade layout / split body shares a continuous seam and opaque core", func() -> void:
		var left := _mesh(tests, effects, ^"LeftBody/WaterSheet")
		var right := _mesh(tests, effects, ^"RightBody/WaterSheet")
		_mesh(tests, effects, ^"LeftBody/OpaqueBody")
		_mesh(tests, effects, ^"RightBody/OpaqueBody")
		if left and right:
			var l_arrays := left.mesh.surface_get_arrays(0)
			var r_arrays := right.mesh.surface_get_arrays(0)
			var l_uv: PackedVector2Array = l_arrays[Mesh.ARRAY_TEX_UV]
			var r_uv: PackedVector2Array = r_arrays[Mesh.ARRAY_TEX_UV]
			var match_count := 0
			var continuous := true
			for i in l_uv.size():
				var j := r_uv.find(l_uv[i])
				if j >= 0:
					match_count += 1
					var p: Vector3 = l_arrays[Mesh.ARRAY_VERTEX][i]
					var q: Vector3 = r_arrays[Mesh.ARRAY_VERTEX][j]
					continuous = continuous and left.to_global(p).distance_to(right.to_global(q)) < 0.001
			tests.check(match_count > 16 and continuous, "Both lobes reuse the same crest-to-toe seam coordinates and continuous flow UVs")
	)

	tests.run_case("cascade layout / impact film and vapor follow the authored impact markers", func() -> void:
		var film := _mesh(tests, effects, ^"Churn/ImpactFilmBursts")
		var churn := _mesh(tests, effects, ^"Churn/ChurnVapor")
		var skirt := _mesh(tests, effects, ^"Skirt/SkirtVapor")
		var rebound := _check_particles(tests, effects, ^"Churn/ImpactReboundDroplets")
		if film and churn and skirt:
			tests.check(film.global_position.is_equal_approx(churn_marker.global_position) and churn.global_position.is_equal_approx(churn_marker.global_position), "Film and churn vapor share the transformed marker origin")
			tests.check(is_equal_approx(_parameter(film, &"size_scale"), 1.0) and film.custom_aabb.has_volume(), "Film scale and culling bounds follow the height of the authored fall")
			tests.check(not _parameter(churn, &"skirt") and _parameter(skirt, &"skirt"), "The two mist variants retain their distinct plume profiles")
			tests.check(skirt.global_position.is_equal_approx(skirt_marker.global_position) and _parameter(skirt, &"area").is_equal_approx(Vector2(2.73, 4.92)), "Skirt vapor honors the marker transform and size")
		if rebound:
			tests.check(rebound.global_position.is_equal_approx(churn_marker.global_position) and rebound.process_material.get_shader_parameter(&"authored"), "The authored rebound emitter shares the churn origin and profile")
		tests.check(not effects.get_parent().has_node(^"ImpactSprayCurtain"), "Authored churn replaces the default strike curtain")
	)

	tests.run_case("cascade layout / short and long splashes retain distinct scale and coverage", func() -> void:
		var short_splash := _mesh(tests, effects, ^"Short/LocalSplashShort")
		var long_splash := _mesh(tests, effects, ^"Long/LocalSplashLong")
		if short_splash and long_splash:
			tests.check(short_splash.global_position.is_equal_approx(short_marker.global_position) and is_equal_approx(short_splash.scale.x, 1.5), "A crest splash follows the placement and authored scale above the lip")
			tests.check(long_splash.mesh.surface_get_array_len(0) > short_splash.mesh.surface_get_array_len(0), "Long splash geometry has a larger set of contact films and launches")
			tests.check(not _parameter(short_splash, &"long_emitter") and _parameter(long_splash, &"long_emitter"), "Each splash uses its own flight and contact profile")
			tests.check(long_splash.global_position.y < river.to_global(Vector3(0, 10.65, 0)).y and long_splash.global_position.y > churn_marker.global_position.y, "Long splash snaps to the falling face between lip and toe")
	)

	var placements := {
		^"Skirt/SkirtJets": [0, Vector2(3.0, 4.0)],
		^"Strip/CrestFoamStrip": [1, Vector2(3.3, 2.0)],
		^"Approach/UpstreamFoamPatch": [2, Vector2(5.5, 6.5)],
		^"Pool/PoolRapids": [3, Vector2(8.5, 6.0)],
	}
	for path: NodePath in placements:
		tests.run_case("cascade layout / placed foam %s" % path, func() -> void:
			var placed := _mesh(tests, effects, path)
			if placed:
				var kind: int = placements[path][0]
				var size: Vector2 = placements[path][1]
				var bounds := placed.mesh.get_aabb()
				tests.check(_parameter(placed, &"effect_kind") == kind and _parameter(placed, &"extent_meters").is_equal_approx(size), "The placement retains its foam type and dimensions")
				tests.check(_parameter(placed, &"foam_texture") == river.cascade_foam_texture, "The placement receives the river foam texture")
				if kind == 0:
					tests.check(bounds.position.z >= -0.01 and bounds.size.y > 0.1, "Skirt jets rise from the origin and extend downstream")
				else:
					tests.check(is_equal_approx(bounds.size.z, size.y) and is_equal_approx(bounds.get_center().z, 0.0), "Surface foam is centered on the marker and spans its specified length")
		)
	river.free()


func _test_rock_contacts(tests) -> void:
	var river := CrimsonRiver.new()
	river.points = PackedVector3Array([Vector3.ZERO, Vector3(0, 0, 20)])
	river.default_width = 7
	river.flow_speed = 0.05
	river.cascade_foam_texture = _foam_texture()
	river.transform = Transform3D(Basis(Vector3.UP, -0.91), Vector3(38, -3, 120))
	var rock := MeshInstance3D.new()
	rock.name = "Rock"
	var rock_mesh := BoxMesh.new()
	rock_mesh.size = Vector3(1.8, 2.0, 1.4)
	rock.mesh = rock_mesh
	rock.position = Vector3(0.4, 0.3, 9.0)
	river.add_child(rock)
	var contacts: Array[NodePath] = [^"Rock"]
	river.rock_contacts = contacts
	tests.root.add_child(river)
	await tests.process_frame
	tests.run_case("rock contact / near-still water skips collision foam", func() -> void:
		tests.check(not river.has_node(^"GeneratedWater/RockContactFX") and not river.has_node(^"GeneratedWater/ImpactCrossflow"), "A visible rock at the waterline stays quiet at negligible current")
	)
	river.flow_speed = 1.0
	await tests.process_frame
	tests.run_case("rock contact / moderate flow creates foam without a second wake", func() -> void:
		var foam := _mesh(tests, river, ^"GeneratedWater/RockContactFX")
		if foam:
			var bounds := foam.mesh.get_aabb()
			tests.check(foam.global_position.is_equal_approx(river.to_global(Vector3(0.4, 0, 9))), "The effect uses the intersected waterline and ignores the rock's elevated pivot")
			tests.check(_parameter(foam, &"rock_radii").is_equal_approx(Vector2(0.9, 0.7)), "Footprint dimensions are calculated from actual intersected triangles")
			tests.check(bounds.position.z < 0 and bounds.end.z > 1 and bounds.size.x < river.default_width, "The patch surrounds the contact and occupies the available water")
		tests.check(not river.has_node(^"GeneratedWater/ImpactCrossflow"), "The stronger split wake is reserved for fast flow")
	)
	river.flow_speed = 3.3
	await tests.process_frame
	tests.run_case("rock contact / fast flow produces a split wake around the boulder", func() -> void:
		var wake := _mesh(tests, river, ^"GeneratedWater/ImpactCrossflow")
		if wake:
			tests.check(_parameter(wake, &"split_around_rock"), "The generated crossflow diverts around the rock")
			tests.check(wake.global_basis.z.is_equal_approx(river.global_basis.z) and wake.global_position.is_equal_approx(river.to_global(Vector3(0.4, 0, 9))), "The wake starts at the contact and follows transformed downstream flow")
	)
	for placement: Vector3 in [Vector3(0.4, 2, 9), Vector3(0.4, -2, 9), Vector3(5, 0.3, 9)]:
		rock.position = placement
		river.rock_contacts = contacts
		await tests.process_frame
		tests.run_case("rock contact / off-water placement %s" % placement, func() -> void:
			tests.check(not river.has_node(^"GeneratedWater/RockContactFX") and not river.has_node(^"GeneratedWater/ImpactCrossflow"), "Moving clear of the water removes the prior collision FX on rebuild")
		)
	rock.position = Vector3(0.4, 0.3, 9)
	rock.hide()
	river.rock_contacts = contacts
	await tests.process_frame
	tests.run_case("rock contact / hidden mesh skips surface interaction", func() -> void:
		tests.check(not river.has_node(^"GeneratedWater/RockContactFX") and not river.has_node(^"GeneratedWater/ImpactCrossflow"), "A hidden rock produces neither the patch nor the split wake")
	)
	river.free()
