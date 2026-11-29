@tool
extends Resource
## Curved cloud patches mapped from the center of the sky. Texture UVs and
## vertex alpha travel with each mesh. Meshes are ordered by weather slot.

const SLOT_COUNT := 29
const MIN_ELEVATION := -0.18
const MAX_ELEVATION := PI * 0.5
const DEFAULT_MAP_SIZE := Vector2i(512, 192)

## The meshes are viewed from the local origin, with +Y up and -Z north.
## Each triangle surface needs UVs and a vertex color array for opacity.
## Empty slots are skipped. Duplicate this resource before editing a shared default.
@export var meshes: Array[Mesh]
## Editable source for the sky projection. Each MeshInstance3D has a weather_slot metadata
## value. Its mesh, transform, and visibility are used when the scene is saved.
@export var mesh_scene: PackedScene:
	set(value):
		if mesh_scene == value:
			return
		if mesh_scene != null and mesh_scene.changed.is_connected(invalidate_scene):
			mesh_scene.changed.disconnect(invalidate_scene)
		mesh_scene = value
		if mesh_scene != null:
			mesh_scene.changed.connect(invalidate_scene)
		invalidate_scene()
		emit_changed()
## Rebuilds the sky projection from the current source. Save the resource to retain the cache.
@export_tool_button("Rebuild Direction Map") var rebuild_map := rebuild_direction_map
@export_storage var baked_directions: Array[Image]
@export_storage var baked_scene_slots: PackedInt64Array

var _direction_map: Texture2DArray
var _scene_needs_update := true
var _scene_modified_time := 0


func _projection_layer_count() -> int:
	return SLOT_COUNT


func texture_array() -> Texture2DArray:
	if mesh_scene != null:
		_update_scene_projection()
	if _direction_map == null and baked_directions.size() == _projection_layer_count():
		var texture := Texture2DArray.new()
		if texture.create_from_images(baked_directions) == OK:
			_direction_map = texture
	return _direction_map


func rebuild_direction_map(size: Vector2i = DEFAULT_MAP_SIZE) -> void:
	if size.x < 2 or size.y < 2:
		return
	_bake_direction_map(size, _read_scene_slots())
	_scene_needs_update = false
	emit_changed()


func invalidate_scene() -> void:
	_scene_needs_update = true


func _update_scene_projection() -> void:
	if Engine.is_editor_hint() and FileAccess.file_exists(mesh_scene.resource_path):
		var modified_time := FileAccess.get_modified_time(mesh_scene.resource_path)
		if modified_time != _scene_modified_time:
			if _scene_modified_time != 0:
				ResourceLoader.load(mesh_scene.resource_path, "PackedScene", ResourceLoader.CACHE_MODE_REPLACE)
			_scene_modified_time = modified_time
			_scene_needs_update = true
	if not _scene_needs_update:
		return
	var slots := _read_scene_slots()
	if baked_directions.size() != _projection_layer_count() or _scene_fingerprints(slots) != baked_scene_slots:
		_bake_direction_map(DEFAULT_MAP_SIZE, slots, true)
	_scene_needs_update = false


func _read_scene_slots() -> Dictionary:
	var slots := {}
	if mesh_scene != null and mesh_scene.can_instantiate():
		var dome := mesh_scene.instantiate()
		_collect_scene_slots(dome, Transform3D.IDENTITY, true, slots)
		dome.free()
	return slots


func _collect_scene_slots(node: Node, parent_transform: Transform3D, parent_visible: bool, slots: Dictionary) -> void:
	var transform := parent_transform
	var visible := parent_visible
	if node is Node3D:
		transform = parent_transform * node.transform
		visible = parent_visible and node.visible
	if node is MeshInstance3D and node.has_meta(&"weather_slot"):
		var slot := int(node.get_meta(&"weather_slot"))
		if slot >= 0 and slot < _projection_layer_count():
			slots[slot] = [node.mesh if visible else null, transform]
	for child in node.get_children():
		_collect_scene_slots(child, transform, visible, slots)


func _scene_fingerprints(slots: Dictionary) -> PackedInt64Array:
	var fingerprints := PackedInt64Array()
	fingerprints.resize(_projection_layer_count())
	for slot in slots:
		var mesh: Mesh = slots[slot][0]
		if mesh == null:
			continue
		var inputs: Array = [slots[slot][1]]
		for surface in mesh.get_surface_count():
			var arrays := mesh.surface_get_arrays(surface)
			inputs.append([arrays[Mesh.ARRAY_VERTEX], arrays[Mesh.ARRAY_TEX_UV], arrays[Mesh.ARRAY_COLOR], arrays[Mesh.ARRAY_INDEX]])
		fingerprints[slot] = 1 + hash(inputs)
	return fingerprints


func _bake_direction_map(size: Vector2i, slots: Dictionary, reuse_baked_slots: bool = false) -> void:
	var count := _projection_layer_count()
	var fingerprints := _scene_fingerprints(slots) if mesh_scene != null else PackedInt64Array()
	var reuse := reuse_baked_slots and baked_directions.size() == count and baked_scene_slots.size() == count
	var images: Array[Image] = []
	var rays := PackedVector3Array()
	rays.resize(size.x * size.y)
	for y in size.y:
		var elevation := lerpf(MIN_ELEVATION, MAX_ELEVATION, (float(y) + 0.5) / size.y)
		var pitch := cos(elevation)
		for x in size.x:
			var longitude := TAU * (float(x) + 0.5) / size.x - PI
			rays[y * size.x + x] = Vector3(sin(longitude) * pitch, sin(elevation), -cos(longitude) * pitch)
	for slot in count:
		if reuse and fingerprints[slot] == baked_scene_slots[slot] and baked_directions[slot].get_size() == size:
			images.append(baked_directions[slot])
			continue
		var image := Image.create_empty(size.x, size.y, false, Image.FORMAT_RGBAH)
		if mesh_scene != null:
			if slots.has(slot) and slots[slot][0] != null:
				_bake_mesh(slots[slot][0], image, rays, slots[slot][1])
		elif slot < meshes.size() and meshes[slot] != null:
			_bake_mesh(meshes[slot], image, rays)
		images.append(image)
	baked_directions = images
	baked_scene_slots = fingerprints
	_direction_map = null


func _bake_mesh(mesh: Mesh, image: Image, rays: PackedVector3Array, transform: Transform3D = Transform3D.IDENTITY) -> void:
	var depth := PackedFloat32Array()
	depth.resize(rays.size())
	depth.fill(INF)
	for surface in mesh.get_surface_count():
		if mesh is ArrayMesh and mesh.surface_get_primitive_type(surface) != Mesh.PRIMITIVE_TRIANGLES:
			continue
		var arrays := mesh.surface_get_arrays(surface)
		if arrays.is_empty() or arrays[Mesh.ARRAY_VERTEX] == null or arrays[Mesh.ARRAY_TEX_UV] == null:
			continue
		var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		if transform != Transform3D.IDENTITY:
			vertices = transform * vertices
		var coordinates: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV]
		var colors: PackedColorArray = arrays[Mesh.ARRAY_COLOR] if arrays[Mesh.ARRAY_COLOR] != null else PackedColorArray()
		var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX] if arrays[Mesh.ARRAY_INDEX] != null else PackedInt32Array()
		var count := indices.size() if not indices.is_empty() else vertices.size()
		for first in range(0, count - 2, 3):
			var a := first if indices.is_empty() else indices[first]
			var b := first + 1 if indices.is_empty() else indices[first + 1]
			var c := first + 2 if indices.is_empty() else indices[first + 2]
			var opacity := Vector3.ONE if colors.is_empty() else Vector3(colors[a].a, colors[b].a, colors[c].a)
			_rasterize_triangle(image, rays, depth, vertices[a], vertices[b], vertices[c],
					coordinates[a], coordinates[b], coordinates[c], opacity)


func _rasterize_triangle(image: Image, rays: PackedVector3Array, depth: PackedFloat32Array,
		a: Vector3, b: Vector3, c: Vector3, uv_a: Vector2, uv_b: Vector2, uv_c: Vector2, opacity: Vector3) -> void:
	var ab := b - a
	var ac := c - a
	var normal := ab.cross(ac).normalized()
	var plane := normal.dot(a)
	if absf(plane) <= 0.000001:
		return
	var aa := ab.dot(ab)
	var cc := ac.dot(ac)
	var cross := ab.dot(ac)
	var area := aa * cc - cross * cross
	if area <= 0.0:
		return
	var width := image.get_width()
	var height := image.get_height()
	# A ray through the triangle has a bearing between its vertices unless
	# the triangle contains the polar axis. At the wrap, visit both sides.
	var direction_a := atan2(a.x, -a.z)
	var direction_b := direction_a + angle_difference(direction_a, atan2(b.x, -b.z))
	var direction_c := direction_a + angle_difference(direction_a, atan2(c.x, -c.z))
	var min_direction := minf(direction_a, minf(direction_b, direction_c))
	var max_direction := maxf(direction_a, maxf(direction_b, direction_c))
	var span := max_direction - min_direction
	var first_x := floori((min_direction / TAU + 0.5) * width)
	var last_x := ceili((max_direction / TAU + 0.5) * width)
	var elevation_a := a.angle_to(Vector3.DOWN) - PI * 0.5
	var elevation_b := b.angle_to(Vector3.DOWN) - PI * 0.5
	var elevation_c := c.angle_to(Vector3.DOWN) - PI * 0.5
	var low := minf(elevation_a, minf(elevation_b, elevation_c))
	var high := maxf(elevation_a, maxf(elevation_b, elevation_c))
	if span >= PI - 0.00001:
		first_x = 0
		last_x = width
		low = MIN_ELEVATION if low < 0.0 else low
		high = MAX_ELEVATION if high > 0.0 else high
	else:
		# Poleward edges of real 3D triangles can reach past their vertex elevations.
		var contraction := cos(span * 0.5)
		if low < 0.0:
			low = atan2(sin(low), cos(low) * contraction)
		if high > 0.0:
			high = atan2(sin(high), cos(high) * contraction)
	var first_y := clampi(floori(inverse_lerp(MIN_ELEVATION, MAX_ELEVATION, low) * height), 0, height)
	var last_y := clampi(ceili(inverse_lerp(MIN_ELEVATION, MAX_ELEVATION, high) * height), 0, height)
	var inverse_area := 1.0 / area
	for y in range(first_y, last_y):
		for column in range(first_x, last_x):
			var x := posmod(column, width)
			var index := y * width + x
			var ray := rays[index]
			var divisor := normal.dot(ray)
			if absf(divisor) <= 0.000001:
				continue
			var distance := plane / divisor
			if distance <= 0.0 or distance >= depth[index]:
				continue
			var relative := ray * distance - a
			var projection_ab := relative.dot(ab)
			var projection_ac := relative.dot(ac)
			var weight_b := (cc * projection_ab - cross * projection_ac) * inverse_area
			var weight_c := (aa * projection_ac - cross * projection_ab) * inverse_area
			var weight_a := 1.0 - weight_b - weight_c
			if minf(weight_a, minf(weight_b, weight_c)) < -0.00001:
				continue
			var uv := uv_a * weight_a + uv_b * weight_b + uv_c * weight_c
			var alpha := opacity.dot(Vector3(weight_a, weight_b, weight_c))
			image.set_pixel(x, y, Color(uv.x, uv.y, 1.0, clampf(alpha, 0.0, 1.0)))
			depth[index] = distance
