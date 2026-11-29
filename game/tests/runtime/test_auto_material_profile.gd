extends RefCounted

const SCALAR_RANGES := {
	&"ground_cover_amount": Vector2(0, 1),
	&"transition_breakup": Vector2(0, 1),
	&"macro_variation": Vector2(0, 1),
	&"height_blend": Vector2(0, 1),
	&"pattern_scale": Vector2(1, 10000),
}
const VECTOR_VALUES := {
	&"slope_degrees": [-10.0, 0.0, 12.5, 30.0, 45.0, 67.5, 90.0, 102.0],
	&"rock_elevation": [-12000.0, -25.0, -0.5, 0.0, 14.0, 18.0, 50.0, 15000.0],
	&"far_blend": [-80.0, -0.5, 0.0, 0.5, 42.0, 120.0, 180.0, 1600.0],
}
const SLOTS := [&"base_material", &"rock_material", &"mud_material", &"ground_cover_material"]


func run(tests) -> void:
	for key: StringName in SCALAR_RANGES:
		var bounds: Vector2 = SCALAR_RANGES[key]
		for weight: float in [-0.25, 0.0, 0.0125, 0.3, 0.75, 1.0, 1.25]:
			tests.run_case("%s normalized input %s" % [key, weight], func():
				var profile := CrimsonTerrainAutoMaterial.new()
				var expected := lerpf(bounds.x, bounds.y, clampf(weight, 0, 1))
				_set_rule(tests, profile, key, lerpf(bounds.x, bounds.y, weight), expected)
			)
	for key: StringName in VECTOR_VALUES:
		var domain: Array = VECTOR_VALUES[key]
		for first: float in domain:
			for second: float in domain:
				tests.run_case("%s first %s second %s" % [key, first, second], func():
					var profile := CrimsonTerrainAutoMaterial.new()
					var expected := Vector2(minf(first, second), maxf(first, second))
					match key:
						&"slope_degrees": expected = expected.clamp(Vector2.ZERO, Vector2(90, 90))
						&"far_blend": expected = expected.max(Vector2.ZERO)
					_set_rule(tests, profile, key, Vector2(first, second), expected)
				)
	for shore: float in [0.0, 0.01, 0.5, 1.5, 7.0, 10.0, 35.0]:
		tests.run_case("shore height at %s metres" % shore, func():
			_set_rule(tests, CrimsonTerrainAutoMaterial.new(), &"shore_height", shore, shore)
		)
	for mask: int in range(1 << SLOTS.size()):
		for elevation_enabled: bool in [false, true]:
			tests.run_case("surface mask %d elevation %s" % [mask, elevation_enabled], func():
				_test_profile_configuration(tests, mask, elevation_enabled)
			)
	for slot: StringName in SLOTS:
		tests.run_case("replace and clear %s" % slot, func():
			var profile := CrimsonTerrainAutoMaterial.new()
			var original := LegacySpecularMaterial3D.new()
			var replacement := LegacySpecularMaterial3D.new()
			var changes := [0]
			profile.changed.connect(func(): changes[0] += 1)
			profile.set(slot, original)
			profile.set(slot, original)
			tests.check(changes[0] == 1, "unchanged slot emits no new material change")
			profile.set(slot, replacement)
			original.albedo_color = Color.RED
			tests.check(changes[0] == 2, "detached material no longer invalidates profile")
			replacement.albedo_color = Color.GREEN
			tests.check(changes[0] == 3, "active nested material invalidates profile")
			profile.set(slot, null)
			replacement.albedo_color = Color.BLUE
			tests.check(profile.get(slot) == null and changes[0] == 4, "clearing disconnects nested material")
		)
	tests.run_case("shared material stays connected until final slot clears", func():
		var profile := CrimsonTerrainAutoMaterial.new()
		var shared := LegacySpecularMaterial3D.new()
		profile.base_material = shared
		profile.rock_material = shared
		var changes := [0]
		profile.changed.connect(func(): changes[0] += 1)
		shared.normal_scale = 1.5
		tests.check(changes[0] == 1, "shared material invalidates profile once")
		profile.base_material = null
		shared.normal_scale = 2
		tests.check(changes[0] == 3, "remaining reference still invalidates profile")
		profile.rock_material = null
		shared.normal_scale = 3
		tests.check(changes[0] == 4, "clearing both removes the shared connection")
	)


func _set_rule(tests, profile: CrimsonTerrainAutoMaterial, key: StringName, input: Variant, expected: Variant) -> void:
	var previous: Variant = profile.get(key)
	var changes := [0]
	profile.changed.connect(func(): changes[0] += 1)
	profile.set(key, input)
	profile.set(key, input)
	var actual: Variant = profile.get(key)
	if expected is float:
		tests.check(is_equal_approx(actual, expected), "scalar is constrained to the authored range")
	else:
		tests.check(actual.is_equal_approx(expected), "pair is ordered and constrained by its domain")
	tests.check(changes[0] == (0 if previous == actual else 1), "only a real rule change invalidates the profile")


func _test_profile_configuration(tests, mask: int, elevation_enabled: bool) -> void:
	var profile := CrimsonTerrainAutoMaterial.new()
	profile.rock_elevation_enabled = elevation_enabled
	profile.rock_elevation = Vector2(-12, 18)
	profile.shore_height = 4.5
	profile.ground_cover_amount = 0.75
	for index: int in SLOTS.size():
		if mask & (1 << index):
			var material := LegacySpecularMaterial3D.new()
			material.specular_exponent = 24 + index
			profile.set(SLOTS[index], material)
	var placement_visibility := {
		&"slope_degrees": bool(mask & 2),
		&"rock_elevation_enabled": bool(mask & 2),
		&"rock_elevation": bool(mask & 2) and elevation_enabled,
		&"shore_height": bool(mask & 4),
		&"ground_cover_amount": bool(mask & 8),
	}
	var usage := {}
	for property: Dictionary in profile.get_property_list():
		usage[StringName(property.name)] = property.usage
	for key: StringName in placement_visibility:
		var flags: int = usage.get(key, 0)
		tests.check(bool(flags & PROPERTY_USAGE_EDITOR) == placement_visibility[key], "%s visibility follows active surfaces" % key)
		tests.check(bool(flags & PROPERTY_USAGE_STORAGE), "%s retains persistence when hidden" % key)
	var path := "user://crimson_test_auto_material_%d.tres" % OS.get_process_id()
	tests.check(ResourceSaver.save(profile, path) == OK, "profile serializes to disk")
	var reloaded := ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE) as CrimsonTerrainAutoMaterial
	DirAccess.remove_absolute(path)
	tests.check(reloaded != null and reloaded != profile, "profile reloads as a fresh resource")
	if reloaded == null:
		return
	tests.check(reloaded.rock_elevation == Vector2(-12, 18), "preserve authored rock elevation")
	tests.check(reloaded.rock_elevation_enabled == elevation_enabled, "preserve elevation toggle")
	tests.check(is_equal_approx(reloaded.shore_height, 4.5), "preserve authored shore height")
	tests.check(is_equal_approx(reloaded.ground_cover_amount, 0.75), "preserve authored ground cover amount")
	for index: int in SLOTS.size():
		var material := reloaded.get(SLOTS[index]) as LegacySpecularMaterial3D
		if mask & (1 << index):
			tests.check(material != null and is_equal_approx(material.specular_exponent, 24 + index), "restore the correct nested surface")
		else:
			tests.check(material == null, "keep empty slots empty on reload")
