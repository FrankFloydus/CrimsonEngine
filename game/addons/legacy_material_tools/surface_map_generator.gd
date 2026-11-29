@tool
extends RefCounted

const MAX_EDGE := 4096

const DEFAULTS := {
	&"normal_strength": 1.0,
	&"feature_scale": 1.0,
	&"specular_level": 0.55,
	&"specular_detail": 0.24,
	&"shininess_level": 0.23,
	&"shininess_detail": 0.19,
	&"invert_relief": false,
	&"wrap": true,
}


## The worker owns its copy of source. The result contains linear map images.
static func generate(source: Image, limit: int, settings: Dictionary, mipmaps: bool) -> Dictionary:
	if source.is_empty():
		return {"error": "The diffuse texture has no readable image."}
	if source.is_compressed() and source.decompress() != OK:
		return {"error": "The diffuse texture could not be decompressed."}
	var size := source.get_size()
	var max_edge := maxi(size.x, size.y)
	var target_edge := mini(limit, MAX_EDGE) if limit > 0 else MAX_EDGE
	if max_edge > target_edge:
		var factor := float(target_edge) / max_edge
		size = Vector2i(maxi(1, roundi(size.x * factor)), maxi(1, roundi(size.y * factor)))
		source.resize(size.x, size.y, Image.INTERPOLATE_LANCZOS)
	source.clear_mipmaps()
	source.convert(Image.FORMAT_RGBA8)

	var count := size.x * size.y
	var rgba := source.get_data()
	var luminance := _linear_luminance(rgba, count)
	var wrap: bool = settings.get(&"wrap", DEFAULTS.wrap)
	var scale := clampf(float(settings.get(&"feature_scale", DEFAULTS.feature_scale)), 0.25, 3.0)
	var broad_radius := maxi(2, roundi(maxi(size.x, size.y) * 0.024 * scale))
	var fine := _box_filter(luminance, size, maxi(1, roundi(broad_radius * 0.16)), wrap)
	var broad := _box_filter(fine, size, broad_radius, wrap)
	var relief := PackedFloat32Array()
	relief.resize(count)
	for i in count:
		var value := _sample_luminance(luminance[i], 0.0)
		var fine_value := _sample_luminance(fine[i], value)
		var broad_value := _sample_luminance(broad[i], fine_value)
		relief[i] = (value - fine_value) * 0.56 + (fine_value - broad_value) * 0.87

	var normal := PackedByteArray()
	var specular := PackedByteArray()
	var shininess := PackedByteArray()
	normal.resize(count * 3)
	specular.resize(count)
	shininess.resize(count)
	var strength := clampf(float(settings.get(&"normal_strength", DEFAULTS.normal_strength)), 0.0, 5.0)
	# Central differences use a texel size in material space, independent of bake resolution.
	var normal_gain := strength * maxf(size.x, size.y) * 0.025
	if settings.get(&"invert_relief", DEFAULTS.invert_relief):
		normal_gain *= -1.0
	var specular_level := clampf(float(settings.get(&"specular_level", DEFAULTS.specular_level)), 0.0, 1.0)
	var specular_detail := clampf(float(settings.get(&"specular_detail", DEFAULTS.specular_detail)), -1.0, 1.0)
	var shininess_level := clampf(float(settings.get(&"shininess_level", DEFAULTS.shininess_level)), 0.0, 1.0)
	var shininess_detail := clampf(float(settings.get(&"shininess_detail", DEFAULTS.shininess_detail)), -1.0, 1.0)
	var left_indices := _address_table(size.x, -1, wrap)
	var right_indices := _address_table(size.x, 1, wrap)
	for y in size.y:
		var previous_row := _address(y - 1, size.y, wrap) * size.x
		var next_row := _address(y + 1, size.y, wrap) * size.x
		var row := y * size.x
		for x in size.x:
			var i := row + x
			var left := row + left_indices[x]
			var right := row + right_indices[x]
			var up := previous_row + x
			var down := next_row + x
			var surface := Vector3(0.0, 0.0, 1.0)
			var specular_value := specular_level
			var shininess_value := shininess_level
			if luminance[i].y > 0.0:
				var center := relief[i]
				var left_height := relief[left] if luminance[left].y > 0.0 else center
				var right_height := relief[right] if luminance[right].y > 0.0 else center
				var above_height := relief[up] if luminance[up].y > 0.0 else center
				var below_height := relief[down] if luminance[down].y > 0.0 else center
				var dx := right_height - left_height
				var dy := below_height - above_height
				# Image rows point down. OpenGL normals use the opposite tangent Y.
				if absf(dx) + absf(dy) > 0.000001:
					surface = Vector3(-normal_gain * dx, normal_gain * dy, 1.0).normalized()
				var value := _sample_luminance(luminance[i], 0.0)
				var fine_value := _sample_luminance(fine[i], value)
				var broad_value := _sample_luminance(broad[i], fine_value)
				var reflectance_hint := clampf((value - broad_value) * 5.0, -1.0, 1.0)
				var texture_variation := clampf(absf(value - fine_value) * 8.0 + absf(fine_value - broad_value) * 4.0, 0.0, 1.0)
				specular_value += reflectance_hint * specular_detail
				shininess_value -= texture_variation * shininess_detail
			normal[i * 3] = _to_byte(surface.x * 0.5 + 0.5)
			normal[i * 3 + 1] = _to_byte(surface.y * 0.5 + 0.5)
			normal[i * 3 + 2] = _to_byte(surface.z * 0.5 + 0.5)
			specular[i] = _to_byte(specular_value)
			shininess[i] = _to_byte(shininess_value)

	var images := {
		&"diffuse": source,
		&"normal": Image.create_from_data(size.x, size.y, false, Image.FORMAT_RGB8, normal),
		&"specular": Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, specular),
		&"shininess": Image.create_from_data(size.x, size.y, false, Image.FORMAT_L8, shininess),
	}
	if mipmaps:
		images.normal.generate_mipmaps(true)
		images.specular.generate_mipmaps()
		images.shininess.generate_mipmaps()
	return images


static func _linear_luminance(rgba: PackedByteArray, count: int) -> PackedVector2Array:
	var lookup := PackedFloat32Array()
	lookup.resize(256)
	for i in 256:
		var channel := i / 255.0
		lookup[i] = channel / 12.92 if channel <= 0.04045 else pow((channel + 0.055) / 1.055, 2.4)
	var result := PackedVector2Array()
	result.resize(count)
	for i in count:
		var offset := i * 4
		var alpha := rgba[offset + 3] / 255.0
		var luma := 0.2126 * lookup[rgba[offset]] + 0.7152 * lookup[rgba[offset + 1]] + 0.0722 * lookup[rgba[offset + 2]]
		result[i] = Vector2(luma * alpha, alpha)
	return result


static func _box_filter(source: PackedVector2Array, size: Vector2i, radius: int, wrap: bool) -> PackedVector2Array:
	var horizontal := PackedVector2Array()
	var output := PackedVector2Array()
	horizontal.resize(size.x * size.y)
	output.resize(horizontal.size())
	var divisor := 1.0 / (radius * 2 + 1)
	var horizontal_leaving := _address_table(size.x, -radius, wrap)
	var horizontal_entering := _address_table(size.x, radius + 1, wrap)
	var vertical_leaving := _address_table(size.y, -radius, wrap)
	var vertical_entering := _address_table(size.y, radius + 1, wrap)
	# Slide a separable box across each row and column. Transparent texels
	# contribute their visible alpha to the filter along with their luminance.
	for y in size.y:
		var row := y * size.x
		var total := Vector2.ZERO
		for sample in range(-radius, radius + 1):
			total += source[row + _address(sample, size.x, wrap)]
		for x in size.x:
			horizontal[row + x] = total * divisor
			total -= source[row + horizontal_leaving[x]]
			total += source[row + horizontal_entering[x]]
	for x in size.x:
		var total := Vector2.ZERO
		for sample in range(-radius, radius + 1):
			total += horizontal[_address(sample, size.y, wrap) * size.x + x]
		for y in size.y:
			output[y * size.x + x] = total * divisor
			total -= horizontal[vertical_leaving[y] * size.x + x]
			total += horizontal[vertical_entering[y] * size.x + x]
	return output


static func _address_table(length: int, offset: int, wrap: bool) -> PackedInt32Array:
	var indices := PackedInt32Array()
	indices.resize(length)
	for i in length:
		indices[i] = _address(i + offset, length, wrap)
	return indices


static func _address(index: int, length: int, wrap: bool) -> int:
	return posmod(index, length) if wrap else clampi(index, 0, length - 1)


static func _sample_luminance(value: Vector2, fallback: float) -> float:
	return value.x / value.y if value.y > 0.0001 else fallback


static func _to_byte(value: float) -> int:
	return roundi(clampf(value, 0.0, 1.0) * 255.0)
