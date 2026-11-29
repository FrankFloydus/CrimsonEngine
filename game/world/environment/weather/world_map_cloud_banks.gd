@tool
extends Node3D
## Low, feathered cloud shelves for the detached world map camera.

const CLOUD_SHELVES := preload("res://world/environment/weather/world_map_cloud_shelves.tscn")
const DRIFT_PERIOD := 200.0

var _shelves: Array[MeshInstance3D] = []
var _shelf_transforms: Array[Transform3D] = []
var _shelf_fade_distances: Array[float] = []
var _visible_size := Vector2.ZERO
var _render_layers := 1
var _elapsed := 0.0


func configure(map_center: Vector3, visible_size: Vector2, render_layers: int = 1) -> void:
	position = map_center
	var valid_size := visible_size.abs().max(Vector2.ONE)
	if valid_size == _visible_size and render_layers == _render_layers:
		return
	if _shelves.is_empty():
		_add_shelves()
	_visible_size = valid_size
	_render_layers = render_layers
	var height_scale := minf(valid_size.x, valid_size.y)
	var map_scale := Transform3D(Basis.from_scale(Vector3(valid_size.x, height_scale, valid_size.y)), Vector3.ZERO)
	for index: int in _shelves.size():
		var shelf := _shelves[index]
		shelf.transform = map_scale * _shelf_transforms[index]
		shelf.layers = render_layers
		var material := shelf.material_override as ShaderMaterial
		material.set_shader_parameter(&"terrain_fade_distance", height_scale * _shelf_fade_distances[index])
	_update_motion()


func _process(delta: float) -> void:
	_elapsed = fposmod(_elapsed + delta, DRIFT_PERIOD)
	_update_motion()


func _mipmapped_cloud_art(texture: Texture2D) -> Texture2D:
	# Give the map its own mipmapped copy without changing the shared import.
	var image := texture.get_image()
	if image == null or image.is_empty():
		return texture
	if image.is_compressed() and image.decompress() != OK:
		return texture
	if not image.has_mipmaps():
		image.generate_mipmaps()
	return ImageTexture.create_from_image(image)


func _add_shelves() -> void:
	var authored := CLOUD_SHELVES.instantiate()
	var mipmapped_art: Dictionary[Texture2D, Texture2D] = {}
	for shelf: MeshInstance3D in authored.get_children():
		_shelf_transforms.append(shelf.transform)
		var material := shelf.material_override as ShaderMaterial
		_shelf_fade_distances.append(float(material.get_shader_parameter(&"terrain_fade_distance")))
		var texture := material.get_shader_parameter(&"bank_art") as Texture2D
		if texture != null:
			if not mipmapped_art.has(texture):
				mipmapped_art[texture] = _mipmapped_cloud_art(texture)
			material.set_shader_parameter(&"bank_art", mipmapped_art[texture])
		shelf.owner = null
		authored.remove_child(shelf)
		add_child(shelf)
		_shelves.append(shelf)
	authored.free()


func _update_motion() -> void:
	var cycle := _elapsed / DRIFT_PERIOD
	var facing_opacity := 0.95 + 0.05 * cos(TAU * 2.0 * cycle)
	for shelf: MeshInstance3D in _shelves:
		var material := shelf.material_override as ShaderMaterial
		material.set_shader_parameter(&"u_drift", cycle)
		material.set_shader_parameter(&"facing_opacity", facing_opacity)
