@tool
extends "res://world/environment/weather/cloud_dome_geometry.gd"
## The first three meshes are the primary streak, secondary streak, and swirl.
## The next three are the corresponding lower curtains for colored variants.

const RIBBON_COUNT := 3

## Original tiled intensity fields for the primary, secondary, and swirl ribbons.
@export var ribbon_artwork: Array[Image]:
	set(value):
		ribbon_artwork = value
		_artwork_texture = null
		emit_changed()

var _artwork_texture: Texture2DArray


func _projection_layer_count() -> int:
	return RIBBON_COUNT * 2


func artwork_texture() -> Texture2DArray:
	if _artwork_texture == null and ribbon_artwork.size() == RIBBON_COUNT:
		if ribbon_artwork.has(null):
			return null
		var texture := Texture2DArray.new()
		if texture.create_from_images(ribbon_artwork) == OK:
			_artwork_texture = texture
	return _artwork_texture
