@tool
extends EditorDock

signal enabled_changed
signal climate_changed
signal time_scrubbed(hour: float)
signal transition_scrubbed(weight: float)
signal transition_resumed
signal layers_changed
signal clock_changed
signal sound_changed
signal follow_scene
signal world_map_changed
signal wind_setting_changed(property: StringName, value: Variant)

var active := CheckButton.new()
var profile := OptionButton.new()
var region := OptionButton.new()
var time := HSlider.new()
var blend := SpinBox.new()
var transition := HSlider.new()
var resume_blend := Button.new()
var cloud_slot := OptionButton.new()
var world_banks := CheckButton.new()
var playing := CheckButton.new()
var sound := CheckButton.new()
var world_map := CheckButton.new()
var map_view := SubViewportContainer.new()
var _map_frame := AspectRatioContainer.new()
var _hour_label := Label.new()
var _settings := VBoxContainer.new()
var _empty := Label.new()
var _override_wind := CheckButton.new()
var _wind_speed := SpinBox.new()
var _wind_bearing := SpinBox.new()
var _wind_fields := HFlowContainer.new()
var _wind_readout := Label.new()
var _previewing_map := false


func setup(kinds: Array, regions: Array, records: Dictionary[int, StringName], ui_scale: float) -> void:
	name = "WeatherPreview"
	title = "Weather"
	layout_key = "NorthernWeatherPreview"
	icon_name = &"WorldEnvironment"
	default_slot = EditorDock.DOCK_SLOT_BOTTOM
	available_layouts = EditorDock.DOCK_LAYOUT_HORIZONTAL | EditorDock.DOCK_LAYOUT_FLOATING
	var margins := MarginContainer.new()
	for side in ["left", "right", "top", "bottom"]:
		margins.add_theme_constant_override("margin_" + side, roundi(8.0 * ui_scale))
	add_child(margins)
	var body := VBoxContainer.new()
	margins.add_child(body)
	body.add_child(_empty)
	_empty.text = "Weather preview requires one Weather node with its Scene Bindings assigned."
	body.add_child(_settings)
	var types := HFlowContainer.new()
	_settings.add_child(types)
	active.text = "Live preview"
	active.button_pressed = true
	active.toggled.connect(func(_value: bool): enabled_changed.emit())
	types.add_child(active)
	world_map.name = "WorldMapPreview"
	world_map.text = "World map view"
	world_map.toggled.connect(func(_value: bool): world_map_changed.emit())
	types.add_child(world_map)
	profile.name = "WeatherProfile"
	_add_selector(types, "Weather", profile, "Scene weather", kinds)
	if not records.is_empty():
		profile.add_separator("Exact weather records")
		var record_ids := records.keys()
		record_ids.sort()
		for form_id: int in record_ids:
			profile.add_item("%s · %08X" % [String(records[form_id]).capitalize(), form_id])
			profile.set_item_metadata(profile.item_count - 1, form_id)
	region.name = "WeatherRegion"
	_add_selector(types, "Region", region, "Scene region", regions)
	profile.tooltip_text = "Choose which weather record to preview. This does not change the scene's forecast."
	region.tooltip_text = "Choose which region to preview. Scene Region uses the Weather node's Climate Region and Region Areas."
	var blend_caption := Label.new()
	blend_caption.text = "Blend (s)"
	types.add_child(blend_caption)
	blend.min_value = 0.0
	blend.max_value = 60.0
	blend.step = 0.5
	blend.tooltip_text = "Weather change duration in real seconds. Zero switches weather immediately."
	types.add_child(blend)
	_add_wind_controls()
	var transition_row := HFlowContainer.new()
	_settings.add_child(transition_row)
	var transition_label := Label.new()
	transition_label.text = "Transition"
	transition_row.add_child(transition_label)
	transition.min_value = 0.0
	transition.max_value = 1.0
	transition.step = 0.01
	transition.value = 1.0
	transition.editable = false
	transition.custom_minimum_size.x = 142.0 * ui_scale
	transition.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	transition.tooltip_text = "Start a timed blend, then move this slider to hold it at a specific point."
	transition.value_changed.connect(func(value: float):
		resume_blend.disabled = false
		transition_scrubbed.emit(value))
	transition_row.add_child(transition)
	resume_blend.text = "Resume blend"
	resume_blend.disabled = true
	resume_blend.pressed.connect(func():
		resume_blend.disabled = true
		transition_resumed.emit())
	transition_row.add_child(resume_blend)
	cloud_slot.add_item("All cloud layers", 0)
	for slot in 29:
		cloud_slot.add_item("Cloud layer %d" % (slot + 1), slot + 1)
	cloud_slot.item_selected.connect(func(_index: int): layers_changed.emit())
	transition_row.add_child(cloud_slot)
	world_banks.text = "Terrain cloud banks"
	world_banks.button_pressed = true
	world_banks.toggled.connect(func(_value: bool): layers_changed.emit())
	transition_row.add_child(world_banks)
	var clock := HFlowContainer.new()
	_settings.add_child(clock)
	var clock_label := Label.new()
	clock_label.text = "Time"
	clock.add_child(clock_label)
	time.name = "GameHour"
	time.min_value = 0.0
	time.max_value = 23.0 + 59.0 / 60.0
	time.step = 1.0 / 60.0
	time.custom_minimum_size.x = 205.0 * ui_scale
	time.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	clock.add_child(time)
	_hour_label.custom_minimum_size.x = 52.0 * ui_scale
	clock.add_child(_hour_label)
	time.value_changed.connect(func(hour: float):
		_read_clock(hour)
		time_scrubbed.emit(hour))
	playing.text = "Advance clock"
	playing.toggled.connect(func(_value: bool): clock_changed.emit())
	clock.add_child(playing)
	sound.text = "Audition sound"
	sound.toggled.connect(func(_value: bool): sound_changed.emit())
	clock.add_child(sound)
	var reset := Button.new()
	reset.text = "Use scene settings"
	reset.pressed.connect(func():
		profile.select(0)
		region.select(0)
		playing.set_pressed_no_signal(false)
		blend.set_value_no_signal(0.0)
		cloud_slot.select(0)
		world_banks.set_pressed_no_signal(true)
		world_map.set_pressed_no_signal(false)
		follow_scene.emit())
	clock.add_child(reset)
	map_view.name = "WorldMapView"
	map_view.stretch = true
	map_view.mouse_filter = Control.MOUSE_FILTER_IGNORE
	map_view.hide()
	_map_frame.ratio = 16.0 / 9.0
	_map_frame.custom_minimum_size.y = 256.0 * ui_scale
	_map_frame.hide()
	_map_frame.add_child(map_view)
	_settings.add_child(_map_frame)
	set_scene_available(false)


func _add_wind_controls() -> void:
	var wind_row := HFlowContainer.new()
	_settings.add_child(wind_row)
	var heading := Label.new()
	heading.text = "Wind"
	wind_row.add_child(heading)
	_wind_readout.name = "WeatherWindReadout"
	_wind_readout.text = "Preview off"
	_wind_readout.tooltip_text = "Actual wind from the preview. Direction is where the air travels, clockwise from world north (-Z). Set the per-weather speed ranges on the Weather node."
	wind_row.add_child(_wind_readout)
	_override_wind.name = "WeatherWindOverride"
	_override_wind.text = "Override"
	_override_wind.tooltip_text = "Save an authored speed and bearing on the scene's Weather node. Switch off for automatic wind that varies within the selected weather."
	_override_wind.toggled.connect(func(enabled: bool):
		_update_wind_controls()
		wind_setting_changed.emit(&"wind_override_enabled", enabled))
	wind_row.add_child(_override_wind)
	_settings.add_child(_wind_fields)
	_add_wind_value(_wind_speed, "WeatherWindSpeed", "Speed", "m/s", 24.0, &"wind_override_speed",
			"Air speed in metres per second. Zero stops foliage sway.")
	_add_wind_value(_wind_bearing, "WeatherWindBearing", "Bearing", "°", 359.9, &"wind_override_bearing",
			"Travel direction in degrees. 0° moves toward world -Z and 90° toward +X.")
	_update_wind_controls()


func _add_wind_value(field: SpinBox, control_name: String, caption: String, unit: String, maximum: float,
		property: StringName, tooltip: String) -> void:
	var group := HBoxContainer.new()
	_wind_fields.add_child(group)
	var title := Label.new()
	title.text = caption
	group.add_child(title)
	field.name = control_name
	field.min_value = 0.0
	field.max_value = maximum
	field.step = 0.1
	field.suffix = unit
	field.tooltip_text = tooltip
	field.value_changed.connect(func(value: float): wind_setting_changed.emit(property, value))
	group.add_child(field)


func reflect_wind_settings(enabled: bool, speed: float, bearing: float) -> void:
	_override_wind.set_pressed_no_signal(enabled)
	_wind_speed.set_value_no_signal(speed)
	_wind_bearing.set_value_no_signal(bearing)
	_update_wind_controls()


func reflect_wind(wind: Vector2, previewing: bool) -> void:
	if not previewing:
		_wind_readout.text = "Preview off"
	elif wind.is_zero_approx():
		_wind_readout.text = "Calm"
	else:
		var bearing := fposmod(rad_to_deg(atan2(wind.x, -wind.y)), 360.0)
		_wind_readout.text = "%.1f m/s · %03d°" % [wind.length(), roundi(bearing) % 360]


func _update_wind_controls() -> void:
	_override_wind.disabled = _previewing_map
	_wind_fields.visible = _override_wind.button_pressed
	_wind_speed.editable = not _previewing_map
	_wind_bearing.editable = not _previewing_map


func _add_selector(parent: Container, caption: String, menu: OptionButton, inherit_label: String, choices: Array) -> void:
	var group := HBoxContainer.new()
	parent.add_child(group)
	var label := Label.new()
	label.text = caption
	group.add_child(label)
	group.add_child(menu)
	menu.add_item(inherit_label)
	menu.set_item_metadata(0, "")
	for choice in choices:
		menu.add_item(String(choice).capitalize())
		menu.set_item_metadata(menu.item_count - 1, String(choice))
	menu.item_selected.connect(func(_id: int): climate_changed.emit())


func selected_weather() -> String:
	var choice: Variant = profile.get_selected_metadata()
	return choice if choice is String else ""


func selected_record() -> int:
	var choice: Variant = profile.get_selected_metadata()
	return choice if choice is int else 0


func follows_scene_weather() -> bool:
	return profile.selected == 0


func selected_region() -> String:
	return region.get_selected_metadata()


func set_scene_available(available: bool) -> void:
	_settings.visible = available
	_empty.visible = not available


func set_world_map_active(enabled: bool) -> void:
	_previewing_map = enabled
	_update_wind_controls()
	_map_frame.visible = enabled
	for control: BaseButton in [profile, region, resume_blend, cloud_slot, world_banks, playing, sound]:
		control.disabled = enabled
	blend.editable = not enabled
	time.editable = not enabled
	if enabled:
		transition.editable = false


func reflect_scene(weather: String, climate: String) -> void:
	profile.set_item_text(0, "Scene · " + weather.capitalize())
	region.set_item_text(0, "Scene · " + climate.capitalize())


func reflect_hour(hour: float) -> void:
	time.set_value_no_signal(hour)
	_read_clock(hour)


func reflect_transition(progress: float, active_transition: bool, held: bool) -> void:
	transition.editable = active_transition
	transition.set_value_no_signal(progress)
	resume_blend.disabled = not held


func _read_clock(hour: float) -> void:
	var minute := floori(fposmod(hour * 60.0, 1440.0) + 0.0001)
	_hour_label.text = "%02d:%02d" % [floori(minute / 60.0), minute % 60]
