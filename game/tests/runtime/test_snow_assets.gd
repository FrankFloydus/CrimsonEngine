extends RefCounted

const CATALOGUE := "res://world/materials/landscape/snow-and-frozen-marsh"
const PURE_MATERIALS := ["powder-snow", "wind-packed-snow", "frost-on-stone"]
const MIXED_MATERIALS := ["patchy-snow-over-grass", "snow-covered-scree", "thawed-snow-path", "marsh-surface-ice"]
const DRIFTS := {
	"snow-patch": Vector2(0.10, 0.25),
	"snow-bank": Vector2(0.40, 0.90),
	"deep-snow-drift": Vector2(1.05, 1.70),
}


func run(tests) -> void:
	tests.run_case("ground snow palette coverage", _test_ground_palette.bind(tests))
	for scene_name: String in DRIFTS:
		tests.run_case(scene_name + " places a tapered snow mesh", _test_drift_shape.bind(tests, scene_name))
	tests.begin_case("deep snow drift has static collision after placement")
	await _test_deep_collision(tests)
	tests.end_case()


func _test_ground_palette(tests) -> void:
	for material_name: String in PURE_MATERIALS + MIXED_MATERIALS:
		var asset_path := CATALOGUE.path_join(material_name).path_join(material_name + ".tres")
		var material := load(asset_path) as LegacySpecularMaterial3D
		tests.check(material != null, material_name + " loads as Legacy Material.")
		if material == null:
			continue
		var mixed: bool = MIXED_MATERIALS.has(material_name)
		tests.check(material.get(&"snow_surface") == true, material_name + " participates in snow lighting.")
		tests.check(material.get(&"snow_mask_from_albedo_alpha") == mixed, material_name + " uses the expected coverage source.")
		if not mixed:
			continue
		var image := material.albedo_texture.get_image()
		tests.check(image != null and not image.is_empty(), material_name + " includes readable snow coverage data.")
		if image != null and not image.is_empty():
			tests.check(image.detect_alpha() == Image.ALPHA_BLEND, material_name + " has feathered mask edges.")


func _make_drift(scene_name: String) -> Node3D:
	var scene := load(CATALOGUE.path_join("drifts").path_join(scene_name + ".tscn")) as PackedScene
	return scene.instantiate() as Node3D if scene != null else null


func _test_drift_shape(tests, scene_name: String) -> void:
	var drift := _make_drift(scene_name)
	tests.check(drift != null, "The drift scene instantiates normally.")
	if drift == null:
		return
	var surface := drift.get_node_or_null("SnowSurface") as MeshInstance3D
	tests.check(surface != null and surface.mesh != null, "The drift ships with an authored mesh.")
	if surface == null or surface.mesh == null:
		drift.free()
		return
	var material := surface.material_override as LegacySpecularMaterial3D
	tests.check(material != null and material.next_pass == null and material.get(&"snow_surface") == true,
			"The drift uses the shared opaque Legacy snow material.")
	var size_range: Vector2 = DRIFTS[scene_name]
	var bounds := surface.mesh.get_aabb()
	tests.check(bounds.position.y < 0.0 and bounds.end.y >= size_range.x and bounds.end.y <= size_range.y,
			"The snow crown rises above its origin and the tapered edge sits below ground level.")
	tests.check(bounds.size.x > bounds.size.y * 2.0 and bounds.size.z > bounds.size.y * 2.0,
			"The drift spreads horizontally along the ground.")
	tests.check(drift.has_node("SnowCollision") == (scene_name == "deep-snow-drift"),
			"Only the deep drift is a physical obstacle.")
	drift.free()


func _test_deep_collision(tests) -> void:
	var drift := _make_drift("deep-snow-drift")
	tests.check(drift != null, "The collision scene instantiates.")
	if drift == null:
		return
	drift.position = Vector3(12.0, 2.0, -7.0)
	drift.rotation.y = 0.78
	drift.scale = Vector3.ONE * 1.4
	tests.root.add_child(drift)
	await tests.physics_frame
	await tests.physics_frame
	var snow_body := drift.get_node_or_null("SnowCollision") as StaticBody3D
	var probe := PhysicsRayQueryParameters3D.create(drift.position + Vector3.UP * 4.0, drift.position - Vector3.UP)
	var hit := drift.get_world_3d().direct_space_state.intersect_ray(probe)
	tests.check(not hit.is_empty() and hit.get("collider") == snow_body, "A ray hits the rotated and scaled snow surface.")
	var position: Vector3 = hit.get("position", drift.position)
	tests.check(position.y > drift.position.y + 0.9, "Collision follows the top of the deep drift.")
	drift.free()
