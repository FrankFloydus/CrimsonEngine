@tool
extends EditorScenePostImport
## Preserves catalogue surfaces in the native Legacy material with a shared
## wind profile taken from the plant's authored glTF extras.

func _post_import(scene: Node) -> Object:
	# Older Crimson editors can still import the original appearance.
	if not ClassDB.class_has_method(&"LegacySpecularMaterial3D", &"set_wind_enabled"):
		return scene

	var profile := _find_wind_profile(scene)
	if profile.is_empty():
		return scene
	var category: String = profile.get("category", "")
	if category != "trees" and category != "plants":
		return scene
	var wind: Dictionary = profile.get("wind", {})
	var authored_strength := float(wind.get("windStrength", 0.0))
	if authored_strength <= 0.0:
		return scene

	# The source amplitude is an artist-authored scale. Keep its relative
	# stiffness, but tune it to a fraction of plant height at 10 m/s.
	var strength := authored_strength * (0.12 if category == "trees" else 0.2857142857)
	var height := maxf(float(profile.get("height", 1.0)), 0.01)
	var speed := float(wind.get("windSpeed", 1.0))
	_assign_materials(scene, height, strength, speed, {})
	return scene


func _find_wind_profile(node: Node) -> Dictionary:
	var profile: Dictionary = node.get_meta(&"extras", {})
	if profile.get("wind") is Dictionary:
		return profile
	for child in node.get_children():
		var child_profile := _find_wind_profile(child)
		if not child_profile.is_empty():
			return child_profile
	return {}


func _assign_materials(node: Node, height: float, strength: float, speed: float, converted: Dictionary) -> void:
	var instance := node as MeshInstance3D
	if instance != null and instance.mesh != null:
		var margin := instance.extra_cull_margin
		var override := instance.material_override
		if override != null:
			instance.material_override = _wind_material(override, height, strength, speed, converted)
			margin = maxf(margin, _wind_margin(instance.material_override))
		for surface in instance.mesh.get_surface_count():
			var surface_override := instance.get_surface_override_material(surface)
			if surface_override != null:
				var material := _wind_material(surface_override, height, strength, speed, converted)
				instance.set_surface_override_material(surface, material)
				margin = maxf(margin, _wind_margin(material))
			else:
				var material := _wind_material(instance.mesh.surface_get_material(surface), height, strength, speed, converted)
				if material != null:
					instance.mesh.surface_set_material(surface, material)
					margin = maxf(margin, _wind_margin(material))
		instance.extra_cull_margin = margin
	for child in node.get_children():
		_assign_materials(child, height, strength, speed, converted)


func _wind_material(source: Material, height: float, strength: float, speed: float, converted: Dictionary) -> Material:
	if source == null:
		return null
	if converted.has(source):
		return converted[source]
	var material: LegacySpecularMaterial3D
	if source is LegacySpecularMaterial3D:
		material = source.duplicate() as LegacySpecularMaterial3D
	elif source is BaseMaterial3D:
		var standard := source as BaseMaterial3D
		material = LegacySpecularMaterial3D.new()
		material.resource_name = standard.resource_name
		material.albedo_color = standard.albedo_color
		material.albedo_texture = standard.albedo_texture
		material.normal_enabled = standard.normal_enabled
		material.normal_texture = standard.normal_texture
		material.normal_scale = standard.normal_scale
		material.uv1_scale = standard.uv1_scale
		material.uv1_offset = standard.uv1_offset
		material.two_sided = standard.cull_mode == BaseMaterial3D.CULL_DISABLED
		material.alpha_scissor_enabled = standard.transparency == BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR
		material.alpha_scissor_threshold = standard.alpha_scissor_threshold
		material.specular_enabled = false
		material.emission_enabled = standard.emission_enabled
		material.emission_texture = standard.emission_texture
		material.emission_color = standard.emission
		material.emission_energy = standard.emission_energy_multiplier
		material.set(&"vertex_color_use_as_albedo", standard.vertex_color_use_as_albedo)
	else:
		return source

	material.set(&"wind_plant_height", height)
	material.set(&"wind_root_height", 0.0)
	material.set(&"wind_strength", strength)
	material.set(&"wind_speed", speed)
	material.set(&"wind_enabled", true)
	converted[source] = material
	return material


func _wind_margin(material: Material) -> float:
	if material != null and material.has_method(&"get_wind_cull_margin"):
		return float(material.call(&"get_wind_cull_margin"))
	return 0.0
