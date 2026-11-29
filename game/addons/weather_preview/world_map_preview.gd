@tool
extends RefCounted

const Weather := preload("res://world/environment/weather/weather.gd")
const MapCloudBanks := preload("res://world/environment/weather/world_map_cloud_banks.gd")
const WorldMapDepthBlur := preload("res://world/environment/weather/world_map_depth_blur.gd")
const WeatherDepthOfField := preload("res://world/environment/weather/weather_depth_of_field.gd")
const MAP_WEATHER := 0x000A6858
const WORLD_RENDER_LAYERS := (1 << 20) - 1
const CLOUD_RENDER_LAYER := 1 << 20
const EDITOR_TOOL_LAYER := 1 << 24
const ASPECT_RATIO := 16.0 / 9.0
const MAP_FOCUS_DISTANCE := 45000.0 / 70.0
const MAP_NEAR_CLIP := 128.0 / 70.0
const MAP_PITCH := deg_to_rad(60.0)

var camera: Camera3D
var controller: Weather
var environment: WorldEnvironment
var _viewport: SubViewport
var _normal: Weather
var _normal_host: Node3D
var _normal_process_mode: Node.ProcessMode
var _normal_visible: bool
var _normal_audible: bool
var _editor_overlays: Dictionary[VisualInstance3D, bool] = {}


func open(container: SubViewportContainer, normal: Weather, authored: WorldEnvironment, view: Camera3D) -> bool:
	_normal = normal
	_normal_host = normal.get_parent() as Node3D
	_normal_process_mode = _normal_host.process_mode
	_normal_visible = _normal_host.visible
	_normal_audible = normal._editor_audible
	normal.set_editor_preview_audible(false)
	_normal_host.process_mode = Node.PROCESS_MODE_DISABLED
	_normal_host.hide()

	_viewport = SubViewport.new()
	_viewport.name = "WorldMapViewport"
	_viewport.world_3d = view.get_world_3d()
	_viewport.render_target_update_mode = SubViewport.UPDATE_WHEN_VISIBLE
	container.add_child(_viewport)
	camera = Camera3D.new()
	camera.name = "WorldMapCamera"
	camera.fov = 55.0
	camera.near = MAP_NEAR_CLIP
	camera.far = maxf(12000.0, view.far)
	# The editor's grid, guides and handles occupy layers above the scene mask.
	camera.cull_mask = (view.cull_mask & WORLD_RENDER_LAYERS) | CLOUD_RENDER_LAYER
	_viewport.add_child(camera)
	var focus := _look_target(view, normal._streaming, normal._terrain)
	var offset := Vector3(0.0, sin(MAP_PITCH), cos(MAP_PITCH)) * MAP_FOCUS_DISTANCE
	camera.look_at_from_position(focus + offset, focus)
	camera.make_current()

	var map_light := normal._sunlight.duplicate() as DirectionalLight3D
	map_light.name = "WorldMapLight"
	_viewport.add_child(map_light)
	environment = WorldEnvironment.new()
	environment.environment = authored.environment
	environment.camera_attributes = authored.camera_attributes
	environment.compositor = authored.compositor
	controller = Weather.new()
	controller.name = "WorldMapClimate"
	controller.exterior_climate = normal._climate.duplicate()
	controller.exterior_climate.sun_disc_enabled = false
	controller.exterior_climate.sun_glare_enabled = false
	controller.exterior_climate.fog_near_distances = Vector2.ZERO
	var saved := normal.get_weather_state()
	controller.starting_weather = &"clear"
	controller.starting_day = saved.day
	controller.starting_hour = saved.hour
	controller.automatic_weather = false
	controller.time_scale = 0.0
	controller.preview_keys = false
	controller.set_visual_tuning_from(normal)
	controller.authored_color_strength = 1.0
	controller.daylight_grade_balance = 0.0
	controller.fog_distance_scale = 1.0
	controller.fog_opacity_scale = 1.0
	controller.foreground_clarity = 0.0
	controller.near_fog_filter = Color.WHITE
	controller.far_fog_filter = Color.WHITE
	# The map uses its own sky but shares the level's vegetation wind.
	controller.configure_editor_preview(environment, map_light, normal._streaming, normal._terrain, camera, false, false)
	_viewport.add_child(controller)
	if not controller.set_weather_record(MAP_WEATHER, 0.0):
		close()
		return false
	controller.preview_cloud_layers(-1, false)
	var banks := MapCloudBanks.new()
	banks.name = "WorldMapCloudBanks"
	_viewport.add_child(banks)
	var view_height := 2.0 * MAP_FOCUS_DISTANCE * tan(deg_to_rad(camera.fov) * 0.5)
	banks.configure(focus, Vector2(view_height * ASPECT_RATIO, view_height / sin(MAP_PITCH)), CLOUD_RENDER_LAYER)
	camera.environment = environment.environment
	camera.attributes = environment.camera_attributes
	camera.compositor = _map_compositor(environment.compositor)
	container.show()
	return true


static func _map_compositor(source: Compositor) -> Compositor:
	var blur := WorldMapDepthBlur.new()
	if not blur.enabled:
		return source
	var effects: Array[CompositorEffect] = []
	if source != null:
		effects.assign(source.compositor_effects)
	for index in effects.size():
		if effects[index] is WeatherDepthOfField:
			effects[index] = blur
			break
	if blur not in effects:
		effects.append(blur)
	var compositor := Compositor.new()
	compositor.compositor_effects = effects
	return compositor


func refresh_streaming_overlays() -> void:
	# The native cell guides are scene instances. Move their render RIDs only.
	var streaming := _normal._streaming
	_ensure_editor_layer(streaming.get_node_or_null("WorldCellGrid") as VisualInstance3D)
	var coordinates := streaming.get_node_or_null("WorldCellCoordinates")
	if coordinates:
		for label in coordinates.get_children():
			_ensure_editor_layer(label as VisualInstance3D)


func _ensure_editor_layer(overlay: VisualInstance3D) -> void:
	if overlay and not _editor_overlays.has(overlay):
		_editor_overlays[overlay] = true
		RenderingServer.instance_set_layer_mask(overlay.get_instance(), EDITOR_TOOL_LAYER)


func close(deferred: bool = false) -> void:
	for overlay in _editor_overlays:
		if is_instance_valid(overlay):
			RenderingServer.instance_set_layer_mask(overlay.get_instance(), overlay.layers)
	_editor_overlays.clear()
	if is_instance_valid(_viewport):
		var container := _viewport.get_parent() as SubViewportContainer
		if container:
			container.hide()
		if deferred:
			_viewport.process_mode = Node.PROCESS_MODE_DISABLED
			_viewport.render_target_update_mode = SubViewport.UPDATE_DISABLED
			_viewport.queue_free()
		else:
			_viewport.free()
	if is_instance_valid(environment):
		if deferred:
			environment.queue_free()
		else:
			environment.free()
	if is_instance_valid(_normal_host) and not deferred:
		_normal_host.process_mode = _normal_process_mode
		_normal_host.visible = _normal_visible
		_normal.set_editor_preview_audible(_normal_audible)
		_normal._sync_environment()


static func _look_target(view: Camera3D, streaming: StreamingWorld, terrain: CrimsonTerrain) -> Vector3:
	var sea_level := terrain.to_global(Vector3(0.0, terrain.water_level, 0.0)).y
	var target := view.global_position
	var direction := -view.global_basis.z
	if direction.y < -0.1:
		var distance := (sea_level - target.y) / direction.y
		target += direction * clampf(distance, 0.0, MAP_FOCUS_DISTANCE)
	var local := streaming.to_local(target)
	var world_size := streaming.get_world_size()
	var origin := streaming.get_origin_offset()
	local.x = clampf(local.x + origin.x, 0.0, world_size.x) - origin.x
	local.z = clampf(local.z + origin.z, 0.0, world_size.y) - origin.z
	target = streaming.to_global(local)
	target.y = sea_level
	return target
