extends RefCounted

# A finite maximum denotes a capped property. Infinity denotes a minimum-only property.
const RANGE_CASES := {
	&"albedo_desaturation": Vector3(0, 1, 1),
	&"alpha_scissor_threshold": Vector3(0, 1, 1),
	&"normal_scale": Vector3(0, INF, 2),
	&"uv1_triplanar_sharpness": Vector3(0, 20, 20),
	&"specular_strength": Vector3(0, INF, 4),
	&"specular_exponent": Vector3(1, INF, 256),
	&"shininess_texture_min": Vector3(1, INF, 256),
	&"shininess_texture_max": Vector3(1, INF, 256),
	&"mountain_snow_amount": Vector3(0, 1, 1),
	&"mountain_rock_roughness": Vector3(0, 1, 1),
	&"mountain_snow_repeat_metres": Vector3(0.1, INF, 500),
	&"mountain_snow_normal_scale": Vector3(0, 4, 4),
	&"mountain_snow_roughness": Vector3(0, 1, 1),
	&"emission_energy": Vector3(0, INF, 16),
	&"foliage_soft_lighting_rolloff": Vector3(0, 10, 10),
	&"wind_strength": Vector3(0, 0.25, 0.25),
	&"wind_plant_height": Vector3(0.01, INF, 50),
	&"wind_speed": Vector3(0, 4, 4),
	&"wet_reach": Vector3(0.0201, INF, 2),
	&"wet_darkening": Vector3(0, 1, 1),
	&"wet_specular_strength": Vector3(0, INF, 4),
	&"wet_specular_exponent": Vector3(1, INF, 256),
	&"wet_shininess_texture_min": Vector3(1, INF, 256),
	&"wet_shininess_texture_max": Vector3(1, INF, 256),
}
const FLAGS := [
	&"alpha_scissor_enabled", &"two_sided", &"vertex_color_use_as_albedo", &"normal_enabled",
	&"uv1_triplanar", &"specular_enabled", &"gloss_from_normal_alpha", &"mountain_enabled",
	&"mountain_snow_overlay_enabled", &"emission_enabled", &"foliage_soft_lighting_enabled",
	&"wind_enabled", &"wet_waterline_enabled", &"wet_use_mineral_mask", &"moss_enabled",
]
const VARIANTS := [&"alpha_scissor_enabled", &"two_sided", &"mountain_snow_overlay_enabled", &"wind_enabled"]
const COLORS := [&"albedo_color", &"specular_color", &"mountain_snow_albedo_color", &"emission_color", &"wet_specular_color"]
const TEXTURES := [
	&"albedo_texture", &"normal_texture", &"gloss_texture", &"shininess_texture",
	&"mountain_rock_roughness_texture", &"mountain_snow_albedo_texture", &"mountain_snow_normal_texture",
	&"mountain_snow_roughness_texture", &"emission_texture", &"foliage_soft_lighting_mask",
]


func run(tests) -> void:
	for key: StringName in RANGE_CASES:
		var range_spec: Vector3 = RANGE_CASES[key]
		for position: float in [-0.2, 0.0, 0.001, 0.25, 0.7, 0.999, 1.0, 1.8]:
			var input := lerpf(range_spec.x, range_spec.z, position)
			tests.run_case("%s input %s" % [key, input], func():
				var expected := clampf(input, range_spec.x, range_spec.y)
				_test_value(tests, key, input, expected)
			)
	for key: StringName in FLAGS:
		for enabled: bool in [false, true]:
			tests.run_case("%s ends %s" % [key, enabled], func():
				var material := LegacySpecularMaterial3D.new()
				material.set(key, not enabled)
				material.set(key, enabled)
				tests.check(material.get(key) == enabled, "native toggle responds in both directions")
				_check_duplicate(tests, material, key, enabled)
			)
	for key: StringName in COLORS:
		for color: Color in [Color.BLACK, Color(0.25, 0.72, 0.12), Color.WHITE, Color(1.4, 0.7, 2.1)]:
			tests.run_case("%s color %s" % [key, color], func():
				_test_value(tests, key, color, color)
			)
	for key: StringName in [&"uv1_scale", &"uv1_offset"]:
		for vector: Vector3 in [Vector3.ZERO, Vector3.ONE, Vector3(-2, 0.25, 8), Vector3(11, -1.2, 0)]:
			tests.run_case("%s vector %s" % [key, vector], func():
				_test_value(tests, key, vector, vector)
			)
	for height: float in [-12.0, -1.0, 0.0, 1.0, 12.0]:
		tests.run_case("wind root at %s metres" % height, func():
			_test_value(tests, &"wind_root_height", height, height)
		)
	for key: StringName in TEXTURES:
		tests.run_case("%s save, replace, clear" % key, func(): _test_texture_slot(tests, key))
	tests.run_case("native Snow Projection material and profile round trip", _test_snow_projection.bind(tests))
	tests.run_case("hidden vertex-snow compatibility fields", _test_hidden_vertex_snow.bind(tests))
	tests.run_case("optional material controls follow their active settings", _test_inspector_visibility.bind(tests))
	for mask: int in range(1 << VARIANTS.size()):
		tests.run_case("variant combination %d" % mask, func():
			var material := LegacySpecularMaterial3D.new()
			for index: int in VARIANTS.size():
				material.set(VARIANTS[index], bool(mask & (1 << index)))
			var reloaded := _reload(tests, material)
			if reloaded != null:
				for index: int in VARIANTS.size():
					tests.check(reloaded.get(VARIANTS[index]) == bool(mask & (1 << index)), "shader variant flag round trips")
		)


func _test_value(tests, key: StringName, input: Variant, expected: Variant) -> void:
	var material := LegacySpecularMaterial3D.new()
	material.set(key, input)
	tests.check(_matches(material.get(key), expected), "material stores the value with its native bounds")
	_check_duplicate(tests, material, key, expected)


func _check_duplicate(tests, material: LegacySpecularMaterial3D, key: StringName, expected: Variant) -> void:
	var copied := material.duplicate() as LegacySpecularMaterial3D
	tests.check(copied != null and copied != material, "duplicate is an independent native material")
	tests.check(copied != null and _matches(copied.get(key), expected), "duplicate retains this material setting")


func _matches(actual: Variant, expected: Variant) -> bool:
	if expected is float:
		return is_equal_approx(actual, expected)
	if expected is Color or expected is Vector3:
		return actual.is_equal_approx(expected)
	return actual == expected


func _test_texture_slot(tests, key: StringName) -> void:
	var original := GradientTexture2D.new()
	original.width = 13
	original.height = 5
	var replacement := GradientTexture2D.new()
	replacement.width = 7
	var material := LegacySpecularMaterial3D.new()
	material.set(key, original)
	tests.check(material.get(key) == original, "new texture binds to the correct slot")
	var reloaded := _reload(tests, material)
	if reloaded != null:
		var restored := reloaded.get(key) as GradientTexture2D
		tests.check(restored != null and restored.width == 13 and restored.height == 5, "texture resource and dimensions load from disk")
	material.set(key, replacement)
	tests.check(material.get(key) == replacement, "replacing a texture updates the slot")
	material.set(key, null)
	tests.check(material.get(key) == null, "clearing texture detaches the old reference")


func _reload(tests, material: LegacySpecularMaterial3D) -> LegacySpecularMaterial3D:
	var path := "user://crimson_test_legacy_material_%d.tres" % OS.get_process_id()
	tests.check(ResourceSaver.save(material, path) == OK, "legacy material serializes to disk")
	var reloaded := ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_IGNORE) as LegacySpecularMaterial3D
	DirAccess.remove_absolute(path)
	tests.check(reloaded != null and reloaded != material, "legacy material reloads as a fresh resource")
	return reloaded

func _test_snow_projection(tests) -> void:
	var material := LegacySpecularMaterial3D.new()
	tests.check(material.snow_projection == null and not material.snow_surface,
			"Ordinary Legacy materials start with neither snow mode enabled.")
	var profile := SnowProjection.new()
	profile.direction = Vector3.ZERO
	tests.check(profile.direction == Vector3.UP, "A zero projection direction resolves to up.")
	profile.coverage = 2.0
	tests.check(profile.coverage == 1.0, "Snow coverage is bounded.")
	profile.coverage = 0.38
	profile.direction = Vector3(1.0, 3.0, -1.0)
	profile.texture_repeat_metres = 11.5
	tests.check(profile.base_fade_metres == 0.0, "Projection starts without a base fade.")
	profile.base_fade_metres = -2.0
	tests.check(profile.base_fade_metres == 0.0, "A negative base fade is clamped.")
	profile.base_fade_metres = 8.5
	profile.detail_normal_texture = GradientTexture2D.new()
	material.snow_projection = profile
	material.snow_surface = true
	material.snow_mask_from_albedo_alpha = true

	var changes := [0]
	material.changed.connect(func(): changes[0] += 1)
	profile.coverage = 0.42
	tests.check(changes[0] == 1, "An inline projection edit updates the material.")
	var restored := _reload(tests, material)
	if restored != null:
		tests.check(restored.snow_surface and restored.snow_mask_from_albedo_alpha,
				"The painted-surface classification and mask mode round trip.")
		var restored_profile := restored.snow_projection
		tests.check(restored_profile != null and restored_profile != profile,
				"The native profile round trips as a material subresource.")
		if restored_profile != null:
			tests.check(is_equal_approx(restored_profile.coverage, 0.42)
					and restored_profile.direction == profile.direction
					and is_equal_approx(restored_profile.texture_repeat_metres, 11.5)
					and is_equal_approx(restored_profile.base_fade_metres, 8.5)
					and restored_profile.detail_normal_texture != null,
					"Projection direction, coverage, scale, and texture survive reload.")
	material.snow_projection = null
	var changes_after_clear: int = changes[0]
	profile.coverage = 0.8
	tests.check(changes[0] == changes_after_clear, "Clearing the slot detaches its previous profile.")


func _test_hidden_vertex_snow(tests) -> void:
	var material := LegacySpecularMaterial3D.new()
	for property: Dictionary in material.get_property_list():
		if String(property.name).begins_with("mountain_snow_"):
			var usage: int = property.usage
			tests.check((usage & PROPERTY_USAGE_STORAGE) != 0 and (usage & PROPERTY_USAGE_EDITOR) == 0,
					"Older mountain snow fields remain serialized and stay out of the Inspector.")


func _test_inspector_visibility(tests) -> void:
	var material := LegacySpecularMaterial3D.new()
	var visibility_updates := [0]
	material.property_list_changed.connect(func(): visibility_updates[0] += 1)
	var dependent_controls := {
		&"alpha_scissor_enabled": &"alpha_scissor_threshold",
		&"normal_enabled": &"normal_texture",
		&"uv1_triplanar": &"uv1_triplanar_sharpness",
		&"mountain_enabled": &"mountain_rock_roughness",
		&"snow_surface": &"snow_mask_from_albedo_alpha",
		&"emission_enabled": &"emission_texture",
		&"foliage_soft_lighting_enabled": &"foliage_soft_lighting_rolloff",
		&"wind_enabled": &"wind_strength",
		&"wet_waterline_enabled": &"wet_reach",
	}
	for setting: StringName in dependent_controls:
		var property: StringName = dependent_controls[setting]
		var usage := _property_usage(material, property)
		tests.check((usage & PROPERTY_USAGE_EDITOR) == 0 and (usage & PROPERTY_USAGE_STORAGE) != 0,
				"%s is saved while hidden" % property)
		tests.check((_property_usage(material, setting) & PROPERTY_USAGE_EDITOR) != 0,
				"%s can be enabled from the Inspector" % setting)
		var previous_updates: int = visibility_updates[0]
		material.set(setting, true)
		tests.check((_property_usage(material, property) & PROPERTY_USAGE_EDITOR) != 0,
				"%s becomes editable after enabling its option" % property)
		tests.check(visibility_updates[0] > previous_updates, "The Inspector refreshes when its controls change")
		material.set(setting, false)

	tests.check((_property_usage(material, &"snow_projection") & PROPERTY_USAGE_EDITOR) != 0,
			"Mesh snow projection stays available independently of the painted snow surface switch")
	material.specular_enabled = false
	material.wet_waterline_enabled = true
	material.gloss_from_normal_alpha = true
	material.shininess_texture = GradientTexture2D.new()
	tests.check((_property_usage(material, &"normal_texture") & PROPERTY_USAGE_EDITOR) != 0
			and (_property_usage(material, &"shininess_texture") & PROPERTY_USAGE_EDITOR) != 0
			and (_property_usage(material, &"wet_shininess_texture_min") & PROPERTY_USAGE_EDITOR) != 0,
			"Wet highlights can still edit their shared texture inputs while dry highlights are off")

	material.wet_reach = 0.62
	material.wet_waterline_enabled = false
	var restored := _reload(tests, material)
	if restored != null:
		tests.check(not restored.wet_waterline_enabled and is_equal_approx(restored.wet_reach, 0.62),
				"Disabling an effect preserves the saved value of its hidden settings")


func _property_usage(material: LegacySpecularMaterial3D, name: StringName) -> int:
	for property: Dictionary in material.get_property_list():
		if property.name == name:
			return property.usage
	return 0
