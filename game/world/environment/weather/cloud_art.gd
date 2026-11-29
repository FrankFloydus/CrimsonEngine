@tool
extends Resource
## Original cloud artwork for the sky compositor. RGB holds baked light and alpha holds coverage.

const IMAGE_SIZE := 1024
const HORIZON_ROWS := 4

@export var cirrocumulus: Texture2D:
	set(value):
		cirrocumulus = value
		_source_edited()
@export var high_veil: Texture2D:
	set(value):
		high_veil = value
		_source_edited()
@export var upper_mixed: Texture2D:
	set(value):
		upper_mixed = value
		_source_edited()
@export var fair: Texture2D:
	set(value):
		fair = value
		_source_edited()
@export var broken_dense: Texture2D:
	set(value):
		broken_dense = value
		_source_edited()
@export var overcast: Texture2D:
	set(value):
		overcast = value
		_source_edited()
@export var scud: Texture2D:
	set(value):
		scud = value
		_source_edited()
@export var lower_bank_strip: Texture2D:
	set(value):
		lower_bank_strip = value
		_source_edited()
## Four horizontal banks, stacked from top to bottom. Each keeps its own mipmaps.
@export var horizon: Texture2D:
	set(value):
		horizon = value
		_source_edited()
@export var snow: Texture2D:
	set(value):
		snow = value
		_source_edited()

## Separate optical media for wet weather. Existing resources can reuse the
## corresponding regular artwork when these optional maps are unset.
@export var wet_overcast: Texture2D:
	set(value):
		wet_overcast = value
		_source_edited()
@export var wet_scud: Texture2D:
	set(value):
		wet_scud = value
		_source_edited()
@export var wet_snow: Texture2D:
	set(value):
		wet_snow = value
		_source_edited()
@export var wet_thunder: Texture2D:
	set(value):
		wet_thunder = value
		_source_edited()

var _cached_art: Texture2DArray


## Returns the authored sources in slice order, with the horizon atlas counted once.
func sources() -> Array[Texture2D]:
	return [cirrocumulus, high_veil, upper_mixed, fair, broken_dense, overcast, scud, lower_bank_strip,
			horizon, snow, wet_overcast, wet_scud, wet_snow, wet_thunder]


## Discard the packed art after an editor reimport or a source resource update.
func invalidate() -> void:
	_cached_art = null


func texture_array() -> Texture2DArray:
	if _cached_art != null:
		return _cached_art

	# Keep the array layout stable even when an authored source is absent.
	var transparent := Image.create_empty(IMAGE_SIZE, IMAGE_SIZE, true, Image.FORMAT_RGBA8)
	var images: Array[Image] = []
	var sources_in_order := sources()
	for index in 8:
		images.append(_prepare_slice(_read_image(sources_in_order[index]), transparent))

	# Slice before making mipmaps so a horizon band never samples the next band.
	var atlas := _read_image(horizon)
	if atlas != null and atlas.get_height() >= HORIZON_ROWS:
		var atlas_height := atlas.get_height()
		for row in HORIZON_ROWS:
			var first := floori(float(atlas_height * row) / HORIZON_ROWS)
			var end := floori(float(atlas_height * (row + 1)) / HORIZON_ROWS)
			var region := Rect2i(0, first, atlas.get_width(), end - first)
			images.append(_prepare_slice(atlas.get_region(region), transparent))
	else:
		for row in HORIZON_ROWS:
			images.append(transparent)
	images.append(_prepare_slice(_read_image(snow), transparent))
	var rain_art := wet_overcast if wet_overcast != null else overcast
	for wet_source in [rain_art, wet_scud if wet_scud != null else scud,
			wet_snow if wet_snow != null else snow, wet_thunder if wet_thunder != null else rain_art]:
		images.append(_prepare_slice(_read_image(wet_source), transparent))

	var bank := Texture2DArray.new()
	bank.resource_name = "Layered cloud artwork"
	if bank.create_from_images(images) != OK:
		push_warning("Could not build the layered cloud artwork.")
		return null
	_cached_art = bank
	return _cached_art


func _source_edited() -> void:
	invalidate()
	emit_changed()


static func _read_image(source: Texture2D) -> Image:
	if source == null:
		return null
	var image := source.get_image()
	if image == null or image.is_empty():
		return null
	if image.is_compressed() and image.decompress() != OK:
		return null
	return image


static func _prepare_slice(image: Image, transparent: Image) -> Image:
	if image == null:
		return transparent
	image.convert(Image.FORMAT_RGBA8)
	if image.get_size() != Vector2i(IMAGE_SIZE, IMAGE_SIZE):
		image.clear_mipmaps()
		# The shader projects panoramic slices onto angular strips.
		image.resize(IMAGE_SIZE, IMAGE_SIZE, Image.INTERPOLATE_LANCZOS)
	if not image.has_mipmaps():
		image.generate_mipmaps()
	return image
