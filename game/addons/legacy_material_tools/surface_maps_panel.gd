@tool
extends VBoxContainer

const Generator := preload("surface_map_generator.gd")
const SETTINGS_META := &"_surface_map_settings"
const MAP_SLOTS := {
	&"normal": &"normal_texture",
	&"specular": &"gloss_texture",
	&"shininess": &"shininess_texture",
}
const VIEWS := [&"diffuse", &"normal", &"specular", &"shininess"]
const TRACKED_PROPERTIES := [
	&"normal_texture", &"gloss_texture", &"shininess_texture",
	&"normal_enabled", &"gloss_from_normal_alpha",
]
const PREVIEW_EDGE := 256

var _material: Material
var _queue_job: Callable
var _queue_bake: Callable
var _settings := Generator.DEFAULTS.duplicate()
var _body: VBoxContainer
var _picker: EditorResourcePicker
var _preview_choice: OptionButton
var _preview: TextureRect
var _resolution: OptionButton
var _generate_all: Button
var _preview_status: Label
var _bake_status: Label
var _debounce: Timer
var _source: Texture2D
var _source_image: Image
var _preview_textures: Dictionary = {}
var _revision := 0
var _preview_running := false
var _bake_running := false


static func supports_material(material: Object) -> bool:
	var names := {}
	for property in material.get_property_list():
		names[property.name] = true
	if not names.has(&"albedo_texture"):
		return false
	for property in TRACKED_PROPERTIES:
		if not names.has(property):
			return false
	return true


func setup(material: Material, queue_job: Callable, queue_bake: Callable) -> void:
	_material = material
	_queue_job = queue_job
	_queue_bake = queue_bake
	var saved: Dictionary = _material.get_meta(SETTINGS_META, {})
	var saved_settings: Dictionary = saved.get("options", {})
	for key in _settings:
		if saved_settings.has(key):
			_settings[key] = saved_settings[key]

	var disclosure := Button.new()
	disclosure.text = "Generate Surface Maps"
	disclosure.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
	disclosure.toggle_mode = true
	disclosure.toggled.connect(_toggle_panel)
	add_child(disclosure)
	_body = VBoxContainer.new()
	_body.hide()
	add_child(_body)

	_body.add_child(_label("Diffuse source"))
	_picker = EditorResourcePicker.new()
	_picker.base_type = "Texture2D"
	_picker.tooltip_text = "Diffuse texture used to estimate the maps. Applying maps keeps the material's diffuse texture."
	_source = _material.get(&"albedo_texture") as Texture2D
	var override_path: String = saved.get("source_override", "")
	if not override_path.is_empty() and ResourceLoader.exists(override_path, "Texture2D"):
		_source = load(override_path) as Texture2D
	_picker.edited_resource = _source
	_picker.resource_changed.connect(_source_changed)
	_body.add_child(_picker)
	if _source:
		_source.changed.connect(_source_pixels_changed)

	var preview_row := HBoxContainer.new()
	_body.add_child(preview_row)
	var preview_label := Label.new()
	preview_label.text = "Preview map"
	preview_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	preview_row.add_child(preview_label)
	_preview_choice = OptionButton.new()
	_preview_choice.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	_preview_choice.tooltip_text = "Choose the map to display in the preview."
	for label in ["Diffuse", "Normal", "Specular", "Shininess"]:
		_preview_choice.add_item(label)
	_preview_choice.select(1)
	_preview_choice.item_selected.connect(func(_index: int): _refresh_preview())
	preview_row.add_child(_preview_choice)
	_preview = TextureRect.new()
	_preview.custom_minimum_size.y = 152.0 * EditorInterface.get_editor_scale()
	_preview.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_preview.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_body.add_child(_preview)
	_preview_status = _label("")
	_body.add_child(_preview_status)

	_add_slider(&"normal_strength", "Normal strength", 0.0, 5.0, "Controls the depth of the estimated relief.")
	_add_slider(&"feature_scale", "Detail scale", 0.25, 3.0, "Sets the size of the texture features used to estimate surface relief.")
	_add_slider(&"specular_level", "Specular level", 0.0, 1.0, "Sets the baseline linear specular intensity.")
	_add_slider(&"specular_detail", "Specular variation", -1.0, 1.0, "Positive values strengthen highlights on brighter local details. Negative values reverse the response.")
	_add_slider(&"shininess_level", "Shininess level", 0.0, 1.0, "Sets the baseline within the material's dry and wet shininess ranges. White gives the sharpest highlights.")
	_add_slider(&"shininess_detail", "Shininess variation", -1.0, 1.0, "Positive values soften highlights on detailed areas. Negative values sharpen them.")

	var switches := HFlowContainer.new()
	_body.add_child(switches)
	_add_toggle(switches, &"invert_relief", "Invert relief")
	_add_toggle(switches, &"wrap", "Tile edges")

	var output_row := HBoxContainer.new()
	_body.add_child(output_row)
	var output_label := Label.new()
	output_label.text = "Output size"
	output_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	output_row.add_child(output_label)
	_resolution = OptionButton.new()
	_resolution.add_item("512 px", 512)
	_resolution.add_item("1024 px", 1024)
	_resolution.add_item("2048 px", 2048)
	_resolution.add_item("Source size", 0)
	_resolution.tooltip_text = "Maximum bake edge. Source size supports up to 4096 px and preserves the original aspect ratio."
	var resolution_index := _resolution.get_item_index(int(saved.get("resolution", 1024)))
	_resolution.select(resolution_index if resolution_index >= 0 else 1)
	output_row.add_child(_resolution)
	_generate_all = Button.new()
	_generate_all.text = "Generate All Maps"
	_generate_all.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
	_generate_all.tooltip_text = "Generate and assign normal, specular, and shininess together. Undo restores the previous maps."
	_generate_all.pressed.connect(_generate_all_maps)
	_body.add_child(_generate_all)
	_bake_status = _label("")
	_body.add_child(_bake_status)

	_debounce = Timer.new()
	_debounce.one_shot = true
	_debounce.wait_time = 0.18
	_debounce.timeout.connect(_generate_preview)
	add_child(_debounce)
	_update_generate_button()


func _add_slider(key: StringName, caption: String, low: float, high: float, help: String) -> void:
	var row := HBoxContainer.new()
	row.tooltip_text = help
	_body.add_child(row)
	var title := Label.new()
	title.text = caption
	title.custom_minimum_size.x = 110.0 * EditorInterface.get_editor_scale()
	row.add_child(title)
	var slider := HSlider.new()
	slider.min_value = low
	slider.max_value = high
	slider.step = 0.01
	slider.value = float(_settings[key])
	slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	slider.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	slider.tooltip_text = help
	row.add_child(slider)
	var value := Label.new()
	value.text = "%.2f" % slider.value
	value.custom_minimum_size.x = 38.0 * EditorInterface.get_editor_scale()
	value.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	row.add_child(value)
	slider.value_changed.connect(func(updated: float):
		_settings[key] = updated
		value.text = "%.2f" % updated
		_request_preview())


func _add_toggle(row: Control, key: StringName, caption: String) -> void:
	var button := CheckBox.new()
	button.text = caption
	button.button_pressed = bool(_settings[key])
	button.toggled.connect(func(enabled: bool):
		_settings[key] = enabled
		_request_preview())
	row.add_child(button)


func _label(caption: String) -> Label:
	var label := Label.new()
	label.text = caption
	label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	return label


func _toggle_panel(open: bool) -> void:
	_body.visible = open
	if open:
		_request_preview()
	else:
		_debounce.stop()


func _source_changed(resource: Resource) -> void:
	if _source:
		_source.changed.disconnect(_source_pixels_changed)
	_source = resource as Texture2D
	if _source:
		_source.changed.connect(_source_pixels_changed)
	_update_generate_button()
	_source_pixels_changed()


func _source_pixels_changed() -> void:
	_source_image = null
	_preview_textures.clear()
	_refresh_preview()
	_request_preview()


func _request_preview() -> void:
	_revision += 1
	if _body.visible and not _preview_running:
		_debounce.start()


func _read_source() -> Image:
	if not _source:
		return null
	if not _source_image:
		_source_image = _source.get_image()
	if not _source_image or _source_image.is_empty():
		return null
	return _source_image.duplicate() as Image


func _generate_preview() -> void:
	var source_image := _read_source()
	if not source_image:
		_preview_status.text = "Choose a diffuse texture with readable image data."
		return
	var error: Error = _queue_job.call(source_image, PREVIEW_EDGE, _settings.duplicate(), false, _preview_finished.bind(_revision))
	if error == ERR_BUSY:
		_preview_status.text = "Preview is waiting for the active texture bake."
		_debounce.start(0.4)
		return
	if error != OK:
		_preview_status.text = "Could not start the texture preview."
		return
	_preview_running = true


func _preview_finished(maps: Dictionary, revision: int) -> void:
	_preview_running = false
	if not _body.visible:
		return
	if revision != _revision:
		_debounce.start(0.18)
		return
	if maps.has("error"):
		_preview_status.text = maps.error
		return
	for key in VIEWS:
		_preview_textures[key] = ImageTexture.create_from_image(maps[key])
	_refresh_preview()
	var size: Vector2i = maps.normal.get_size()
	_preview_status.text = "Preview %d × %d" % [size.x, size.y]


func _refresh_preview() -> void:
	var index := maxi(0, _preview_choice.selected)
	_preview.texture = _preview_textures.get(VIEWS[index]) as Texture2D


func _update_generate_button() -> void:
	_generate_all.disabled = not is_instance_valid(_source) or _bake_running


func _generate_all_maps() -> void:
	var source_image := _read_source()
	if not source_image:
		_bake_status.text = "Choose a diffuse texture with readable image data."
		return
	var limit := _resolution.get_selected_id()
	var source_override := ""
	if _source != _material.get(&"albedo_texture"):
		source_override = _source.resource_path
	var config := {"options": _settings.duplicate(), "resolution": limit, "source_override": source_override}
	var error: Error = _queue_bake.call(source_image, limit, config, _material, _bake_finished)
	if error == ERR_BUSY:
		_bake_status.text = "Another texture bake is active. Try again when it finishes."
		return
	if error != OK:
		_bake_status.text = "Could not start the texture bake."
		return
	_bake_running = true
	_update_generate_button()
	_bake_status.text = "Generating normal, specular, and shininess…"


func _bake_finished(message: String) -> void:
	_bake_running = false
	_update_generate_button()
	_bake_status.text = message
