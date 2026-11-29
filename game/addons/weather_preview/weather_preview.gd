@tool
extends EditorPlugin

const Weather := preload("res://world/environment/weather/weather.gd")
const Variants := preload("res://world/environment/weather/regional_variants.gd")
const PreviewDock := preload("preview_panel.gd")
const WorldMapPreview := preload("world_map_preview.gd")

var _panel: PreviewDock
var _scene: Node
var _authored: Weather
var _source_world: WorldEnvironment
var _source_sun: DirectionalLight3D
var _streaming: StreamingWorld
var _terrain: CrimsonTerrain
var _host: Node3D
var _simulation: Weather
var _world: WorldEnvironment
var _map: WorldMapPreview
var _render_world: World3D
var _cameras: Array[Camera3D] = []
var _active_camera: Camera3D
var _resources: Array[Resource] = []
var _sky_shader: Shader
var _sky_inputs: Array[StringName] = []
var _last_input_values: Array = []
var _dependencies: Array[Node] = []
var _settings: Dictionary = {}
var _tuning: Array = []
var _hour_override := -1.0
var _refresh_requested := false
var _cooldown := 0.0
var _poll := 0.0

func _enter_tree() -> void:
	_panel = PreviewDock.new()
	_panel.setup([&"regional"] + Weather.PREVIEW, [&"automatic"] + Variants.region_keys(),
			Variants.weather_record_options(), EditorInterface.get_editor_scale())
	_panel.enabled_changed.connect(_preview_toggled)
	_panel.world_map_changed.connect(_world_map_toggled)
	_panel.climate_changed.connect(_dock_climate_changed)
	_panel.time_scrubbed.connect(_set_hour)
	_panel.transition_scrubbed.connect(_set_transition_progress)
	_panel.transition_resumed.connect(_resume_transition)
	_panel.layers_changed.connect(_set_cloud_layers)
	_panel.clock_changed.connect(_set_clock)
	_panel.sound_changed.connect(_set_sound)
	_panel.follow_scene.connect(_follow_scene)
	_panel.wind_setting_changed.connect(_set_wind_setting)
	add_dock(_panel)
	scene_changed.connect(_on_scene_changed)
	EditorInterface.get_inspector().property_edited.connect(_inspector_changed)
	var filesystem := EditorInterface.get_resource_filesystem()
	filesystem.resources_reimported.connect(_files_changed)
	filesystem.resources_reload.connect(_files_changed)
	set_input_event_forwarding_always_enabled()
	set_process(true)

func _exit_tree() -> void:
	set_process(false)
	_detach()
	remove_dock(_panel)
	_panel.queue_free()

func _process(delta: float) -> void:
	if _cooldown > 0.0:
		_cooldown -= delta
		return
	_poll -= delta
	if _poll > 0.0:
		return
	_poll = 0.14
	var edited := EditorInterface.get_edited_scene_root()
	_on_scene_changed(edited)
	if not is_instance_valid(_authored):
		return
	_panel.reflect_wind_settings(_authored.wind_override_enabled, _authored.wind_override_speed, _authored.wind_override_bearing)
	if not _panel.active.button_pressed or EditorInterface.is_playing_scene():
		_panel.reflect_wind(Vector2.ZERO, false)
		_detach()
		return
	var views: Array[Camera3D] = []
	for i in 4:
		var viewport := EditorInterface.get_editor_viewport_3d(i)
		if viewport:
			var camera := viewport.get_camera_3d()
			if camera and camera not in views:
				views.append(camera)
	if views.is_empty():
		_panel.reflect_wind(Vector2.ZERO, false)
		_detach()
		return
	if not is_instance_valid(_active_camera) or _active_camera not in views:
		_active_camera = views[0]
		if _simulation:
			_simulation.set_editor_preview_camera(_active_camera)
	if not _simulation:
		_attach()
	if _panel.world_map.button_pressed and not _map:
		_map = WorldMapPreview.new()
		if _map.open(_panel.map_view, _simulation, _source_world, _active_camera):
			_panel.set_world_map_active(true)
		else:
			_map = null
			_panel.world_map.set_pressed_no_signal(false)
	if _map:
		_map.refresh_streaming_overlays()
	else:
		_update_settings()
		var changed := _watch_resources()
		if changed or _refresh_requested:
			_refresh_requested = false
			_world.camera_attributes = _source_world.camera_attributes
			_world.compositor = _source_world.compositor
			_simulation.refresh_editor_environment(_source_world.environment)
			_simulation.set_exterior_climate(_authored.exterior_climate, _authored.region_areas)
	var displayed_world := _map.environment if _map else _world
	for camera in _cameras:
		if is_instance_valid(camera) and camera not in views:
			_restore_camera(camera)
	_cameras = views
	for camera in views:
		_present_camera(camera, displayed_world)
	var render_world := _active_camera.get_world_3d()
	if _render_world != render_world:
		_restore_render_environment()
		_render_world = render_world
	if _render_world:
		# Probe captures read the scenario environment instead of the camera override.
		RenderingServer.scenario_set_environment(_render_world.scenario, displayed_world.environment.get_rid())
	RenderingServer.instance_set_visible(_source_sun.get_instance(), false)
	var state := (_map.controller if _map else _simulation).get_weather_state()
	_panel.reflect_hour(state.hour)
	_panel.reflect_wind(_simulation.get_weather_state().wind if _map else state.wind, true)
	_panel.reflect_transition(state.transition, state.transition_duration > 0.0, state.transition_held)

func _find_authored_weather(edited: Node) -> Weather:
	if not is_instance_valid(edited):
		return null
	var authored: Weather
	for node in get_tree().get_nodes_in_group(&"crimson_authored_weather"):
		var candidate := node as Weather
		if not candidate or (candidate != edited and (candidate.owner != edited or not edited.is_ancestor_of(candidate))):
			continue
		if authored:
			return null
		authored = candidate
	return authored


func _on_scene_changed(edited: Node) -> void:
	var authored := _find_authored_weather(edited)
	var world: WorldEnvironment
	var sun: DirectionalLight3D
	var streaming: StreamingWorld
	var terrain: CrimsonTerrain
	if authored:
		world = authored.weather_environment
		sun = authored.weather_sun
		streaming = authored.weather_streaming_world
		terrain = authored.weather_terrain
		for dependency: Node in [world, sun, streaming, terrain]:
			if not is_instance_valid(dependency) or (dependency != edited and not edited.is_ancestor_of(dependency)):
				authored = null
				break
		if not is_instance_valid(world) or not world.environment:
			authored = null
	if _scene == edited and _authored == authored and _source_world == world and _source_sun == sun and _streaming == streaming and _terrain == terrain:
		return
	_detach()
	if _scene != edited:
		_panel.profile.select(0)
		_panel.region.select(0)
		_panel.playing.set_pressed_no_signal(false)
		_panel.cloud_slot.select(0)
		_panel.world_banks.set_pressed_no_signal(true)
		_panel.world_map.set_pressed_no_signal(false)
		_hour_override = -1.0
	_scene = edited
	_authored = authored
	_source_world = world
	_source_sun = sun
	_streaming = streaming
	_terrain = terrain
	_panel.set_scene_available(is_instance_valid(_authored))

func _attach() -> void:
	_host = Node3D.new()
	_host.name = "WeatherViewportPreview"
	# A sibling in the editor's scene viewport shares its World3D, outside the authored scene.
	_scene.get_parent().add_child(_host, false, Node.INTERNAL_MODE_BACK)
	_dependencies.assign([_authored, _source_world, _source_sun, _streaming, _terrain])
	for dependency in _dependencies:
		dependency.tree_exiting.connect(_dependency_exiting)
	var sun := DirectionalLight3D.new()
	for property in _source_sun.get_property_list():
		var key := String(property.name)
		if key.begins_with("light_") or key.begins_with("shadow_") or key.begins_with("directional_"):
			sun.set(key, _source_sun.get(key))
	_host.add_child(sun, false, Node.INTERNAL_MODE_BACK)
	_world = WorldEnvironment.new()
	_world.environment = _source_world.environment
	_world.camera_attributes = _source_world.camera_attributes
	_world.compositor = _source_world.compositor
	_simulation = Weather.new()
	_simulation.name = "PreviewClimate"
	_settings = _scene_settings()
	_simulation.starting_weather = _weather_choice()
	_simulation.climate_region = _region_choice()
	_simulation.starting_hour = _authored.starting_hour if _hour_override < 0.0 else _hour_override
	_simulation.starting_day = _authored.starting_day
	_simulation.exterior_climate = _authored.exterior_climate
	_simulation.region_areas = _authored.region_areas
	_simulation.forecast_seed = _authored.forecast_seed
	_simulation.automatic_weather = _authored.automatic_weather
	_simulation.preview_keys = false
	_set_clock()
	_simulation.configure_editor_preview(_world, sun, _streaming, _terrain, _active_camera, _panel.sound.button_pressed)
	_simulation.set_visual_tuning_from(_authored)
	_tuning = _scene_tuning()
	_host.add_child(_simulation, false, Node.INTERNAL_MODE_BACK)
	_set_cloud_layers()
	if _panel.selected_record() != 0:
		_choose_profile()
	elif _weather_choice() != "regional" and not _panel.selected_region().is_empty():
		_choose_profile()
	elif not _panel.follows_scene_weather() and _weather_choice() != "regional":
		_simulation.automatic_weather = false
	_watch_resources()
	_panel.reflect_scene(_authored.starting_weather, _authored.climate_region)

func _weather_choice() -> String:
	return _authored.starting_weather if _panel.selected_weather().is_empty() else _panel.selected_weather()

func _region_choice() -> String:
	return _authored.climate_region if _panel.selected_region().is_empty() else _panel.selected_region()

func _choose_profile(seconds: float = 0.0) -> void:
	var record := _panel.selected_record()
	if record != 0:
		_simulation.set_weather_record(record, seconds)
		return
	var weather := _weather_choice()
	if _panel.selected_region().is_empty():
		_simulation.set_weather(StringName(weather), seconds)
	else:
		_simulation.set_regional_weather(StringName(weather.trim_suffix("_aurora")), weather.ends_with("_aurora"), seconds)

func _dock_climate_changed() -> void:
	_change_climate(_panel.blend.value)

func _change_climate(seconds: float = 0.0) -> void:
	if not _simulation:
		return
	var record := _panel.selected_record()
	if record == 0 and _weather_choice() == "regional":
		_restart()
		return
	_simulation.climate_region = _region_choice()
	if record != 0 and not _simulation.automatic_weather and _simulation.get_weather_state().record_id == record:
		return
	_choose_profile(seconds)
	if _panel.follows_scene_weather() and _panel.selected_region().is_empty():
		_simulation.automatic_weather = _authored.automatic_weather

func _scene_settings() -> Dictionary:
	return {
		"weather": _authored.starting_weather, "hour": _authored.starting_hour, "region": _authored.climate_region,
		"automatic": _authored.automatic_weather, "seed": _authored.forecast_seed, "time_scale": _authored.time_scale,
		"day": _authored.starting_day,
		"climate": _authored.exterior_climate, "areas": _authored.region_areas.duplicate(),
	}

func _set_wind_setting(property: StringName, value: Variant) -> void:
	if not is_instance_valid(_authored) or _authored.get(property) == value:
		return
	var history := get_undo_redo()
	history.create_action("Change Wind " + String(property).trim_prefix("wind_override_").capitalize(),
			UndoRedo.MERGE_ENDS, _authored)
	history.add_do_property(_authored, property, value)
	history.add_undo_property(_authored, property, _authored.get(property))
	history.commit_action()
	if is_instance_valid(_simulation):
		_update_settings()


func _scene_tuning() -> Array:
	var values: Array = []
	for field in Weather.VISUAL_TUNING:
		values.append(_authored.get(field))
	return values

func _update_settings() -> void:
	var next := _scene_settings()
	var tuning := _scene_tuning()
	if tuning != _tuning:
		_tuning = tuning
		_simulation.set_visual_tuning_from(_authored)
	if next == _settings:
		return
	var prev := _settings
	_settings = next
	_panel.reflect_scene(_authored.starting_weather, _authored.climate_region)
	if prev.hour != next.hour:
		_set_hour(next.hour)
		_hour_override = -1.0
	if prev.day != next.day:
		_simulation.set_calendar_time(next.day, _simulation.get_weather_state().hour)
	if prev.climate != next.climate or prev.areas != next.areas:
		_simulation.set_exterior_climate(_authored.exterior_climate, _authored.region_areas)
	if prev.seed != next.seed:
		_restart()
		return
	var profile_changed: bool = prev.weather != next.weather and _panel.follows_scene_weather()
	var region_changed: bool = prev.region != next.region and _panel.selected_region().is_empty()
	if profile_changed or region_changed:
		_change_climate()
	if _panel.follows_scene_weather():
		_simulation.automatic_weather = _authored.automatic_weather
	_set_clock()

func _restart() -> void:
	var camera := _active_camera
	_detach()
	_active_camera = camera
	if is_instance_valid(camera):
		_attach()

func _set_hour(hour: float) -> void:
	_hour_override = hour
	if _simulation:
		_simulation.set_time_of_day(hour)

func _set_clock() -> void:
	if _simulation:
		_simulation.time_scale = _authored.time_scale if _panel.playing.button_pressed else 0.0

func _set_transition_progress(progress: float) -> void:
	if _simulation:
		_simulation.preview_weather_progress(progress)

func _resume_transition() -> void:
	if _simulation:
		_simulation.resume_preview_transition()

func _set_cloud_layers() -> void:
	if _simulation:
		_simulation.preview_cloud_layers(_panel.cloud_slot.selected - 1, _panel.world_banks.button_pressed)

func _set_sound() -> void:
	if _simulation:
		_simulation.set_editor_preview_audible(_panel.sound.button_pressed)

func _follow_scene() -> void:
	_hour_override = -1.0
	if _simulation:
		_restart()

func _preview_toggled() -> void:
	if not _panel.active.button_pressed:
		_detach()
	_poll = 0.0

func _world_map_toggled() -> void:
	if not _panel.world_map.button_pressed:
		_close_world_map()
	_poll = 0.0


func _close_world_map(deferred: bool = false) -> void:
	if _map:
		for camera in _cameras:
			if is_instance_valid(camera):
				_present_camera(camera, _world)
		if _render_world:
			RenderingServer.scenario_set_environment(_render_world.scenario, _world.environment.get_rid())
		_map.close(deferred)
		_map = null
		_panel.set_world_map_active(false)


func _forward_3d_gui_input(camera: Camera3D, event: InputEvent) -> int:
	if _simulation and camera != _active_camera and (event is InputEventMouseMotion or event is InputEventMouseButton or event is InputEventKey):
		_active_camera = camera
		_simulation.set_editor_preview_camera(camera)
	return EditorPlugin.AFTER_GUI_INPUT_PASS

func _watch_resources() -> bool:
	var watched: Array[Resource] = _authored.weather_resources()
	var env := _source_world.environment
	for resource in [env, _source_world.camera_attributes, _source_world.compositor]:
		if resource:
			watched.append(resource)
	var dome := env.sky if env else null
	if dome:
		watched.append(dome)
		if dome.sky_material:
			watched.append(dome.sky_material)
	var material := Weather.Atmosphere.sky_source(dome)
	if material not in watched:
		watched.append(material)
	var shader := material.shader
	if shader:
		watched.append(shader)
	if _sky_shader != shader or _refresh_requested:
		_sky_shader = shader
		_sky_inputs.clear()
		if shader:
			for field: Dictionary in shader.get_shader_uniform_list():
				_sky_inputs.append(field.name)
	# ShaderMaterial.set_shader_parameter() updates the renderer without emitting
	# Resource.changed. Poll the authored inputs, including textures edited inline.
	var values: Array = []
	for parameter in _sky_inputs:
		var value: Variant = material.get_shader_parameter(parameter)
		values.append(value)
		if value is Resource and value not in watched:
			watched.append(value)
	var inputs_changed := values != _last_input_values
	_last_input_values = values
	if watched == _resources:
		return inputs_changed
	_disconnect_resources()
	_resources = watched
	for resource in _resources:
		resource.changed.connect(_resource_changed.bind(resource))
	return true

func _files_changed(paths: PackedStringArray) -> void:
	for resource in _resources:
		if resource.resource_path in paths:
			_resource_changed(resource)
			return

func _disconnect_resources() -> void:
	for resource in _resources:
		var callback := _resource_changed.bind(resource)
		if resource.changed.is_connected(callback):
			resource.changed.disconnect(callback)
	_resources.clear()

func _mark_refresh() -> void:
	_refresh_requested = true

func _resource_changed(resource: Resource) -> void:
	if _simulation:
		_simulation.invalidate_cloud_art(resource)
	_mark_refresh()

func _inspector_changed(_property: StringName) -> void:
	var resource := EditorInterface.get_inspector().get_edited_object() as Resource
	if _simulation and resource in _resources:
		_resource_changed(resource)

func _rid(resource: Resource) -> RID:
	return resource.get_rid() if resource else RID()


func _present_camera(camera: Camera3D, displayed_world: WorldEnvironment) -> void:
	var camera_rid := camera.get_camera_rid()
	RenderingServer.camera_set_environment(camera_rid, displayed_world.environment.get_rid())
	RenderingServer.camera_set_camera_attributes(camera_rid, _rid(displayed_world.camera_attributes))
	RenderingServer.camera_set_compositor(camera_rid, _rid(displayed_world.compositor))


func _restore_camera(camera: Camera3D) -> void:
	RenderingServer.camera_set_environment(camera.get_camera_rid(), _rid(camera.environment))
	RenderingServer.camera_set_camera_attributes(camera.get_camera_rid(), _rid(camera.attributes))
	RenderingServer.camera_set_compositor(camera.get_camera_rid(), _rid(camera.compositor))

func _restore_render_environment() -> void:
	if _render_world:
		RenderingServer.scenario_set_environment(_render_world.scenario, _rid(_render_world.environment))
		_render_world = null

# The editor may be moving the active scene while its parent traverses the child list.
func _dependency_exiting() -> void:
	_detach(true)

func _detach(deferred: bool = false) -> void:
	_close_world_map(deferred)
	for dependency in _dependencies:
		if is_instance_valid(dependency) and dependency.tree_exiting.is_connected(_dependency_exiting):
			dependency.tree_exiting.disconnect(_dependency_exiting)
	_dependencies.clear()
	_sky_shader = null
	_sky_inputs.clear()
	_last_input_values.clear()
	_disconnect_resources()
	_refresh_requested = false
	for camera in _cameras:
		if is_instance_valid(camera):
			_restore_camera(camera)
	_cameras.clear()
	_restore_render_environment()
	if not is_instance_valid(_host) and not is_instance_valid(_world):
		_simulation = null
		_active_camera = null
		return
	if is_instance_valid(_source_sun):
		RenderingServer.instance_set_visible(_source_sun.get_instance(), _source_sun.is_visible_in_tree())
	if is_instance_valid(_host):
		if deferred:
			_host.process_mode = Node.PROCESS_MODE_DISABLED
			_host.hide()
			_host.queue_free()
		else:
			_host.free()
	if is_instance_valid(_world):
		if deferred:
			_world.queue_free()
		else:
			_world.free()
	if is_instance_valid(_terrain):
		_terrain.set_water_reflection_sky(Color.BLACK, Color.BLACK, Color.BLACK)
		_terrain.set_water_reflection_key(Vector3.ZERO, Color.BLACK)
		_terrain.set_water_solar_light(Vector3.ZERO, Color.BLACK)
		_terrain.set_water_weather_tint(Color.WHITE)
		_terrain.set_water_weather_rain(0.0)
	_host = null
	_world = null
	_simulation = null
	_active_camera = null

func _apply_changes() -> void:
	if _simulation:
		if _panel.playing.button_pressed:
			_hour_override = _simulation.get_weather_state().hour
		_detach()
		_cooldown = 0.25

func _build() -> bool:
	_apply_changes()
	_cooldown = 1.0
	return true
