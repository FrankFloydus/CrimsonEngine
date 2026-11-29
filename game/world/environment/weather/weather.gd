@tool
extends Node3D
## Exterior climate for the streaming world. Weather progression and the day clock use game hours.
const Climate := preload("res://world/environment/weather/northern_climate.gd")
const ExteriorClimate := preload("res://world/environment/weather/exterior_climate.gd")
const WeatherRegion := preload("res://world/environment/weather/weather_region.gd")
const CloudDeckState := preload("res://world/environment/weather/cloud_deck_state.gd")
const CloudArt := preload("res://world/environment/weather/cloud_art.gd")
const DefaultCloudArt := preload("res://world/environment/weather/layered_cloud_art.tres")
const CloudDomeGeometry := preload("res://world/environment/weather/cloud_dome_geometry.gd")
const DefaultCloudDomeGeometry := preload("res://world/environment/weather/clouds/cloud_dome_geometry.res")
const AuroraRibbonGeometry := preload("res://world/environment/weather/aurora_ribbon_geometry.gd")
const DefaultAuroraRibbonGeometry := preload("res://world/environment/weather/clouds/aurora_ribbon_geometry.res")
const TerrainClouds := preload("res://world/environment/weather/terrain_clouds.gd")
const SkyStaticRecords := preload("res://world/environment/weather/sky_static_records.gd")
const DefaultTerrainAtlas := preload("res://world/environment/weather/clouds/terrain_cloud_banks.png")
const Variants := preload("res://world/environment/weather/regional_variants.gd")
const OpticalRecords := preload("res://world/environment/weather/weather_optics_data.gd")
const Atmosphere := preload("res://world/environment/weather/atmosphere.gd")
const Precipitation := preload("res://world/environment/weather/precipitation.gd")
const WeatherFXRecords := preload("res://world/environment/weather/weather_fx_records.gd")
const WeatherAudio := preload("res://world/environment/weather/weather_audio.gd")
const CameraBlowingFog := preload("res://world/environment/weather/camera_blowing_fog.tscn")
const CameraEmbersSnow := preload("res://world/environment/weather/camera_embers_snow.tscn")
const EMBERS_SNOW_WEATHER := 0x0010199F
const PREVIEW := [&"clear", &"cloudy", &"fog", &"rain", &"thunderstorm", &"snow", &"blizzard", &"clear_aurora", &"cloudy_aurora"]
# Records using the same permanent MODL retain one contribution and one animation clock.
enum SkyModel { SOUL_CAIRN, SOVNGARDE, APOCRYPHA, ECLIPSE }
const GROTTO_BLOOD_MOON := 0x00105941
const SKY_MODEL_BY_WEATHER := {
	0x02001407: SkyModel.SOUL_CAIRN,
	0x02014551: SkyModel.SOUL_CAIRN,
	0x02018DBB: SkyModel.SOUL_CAIRN,
	0x02018DBC: SkyModel.SOUL_CAIRN,
	0x02018DBD: SkyModel.SOUL_CAIRN,
	0x0200959F: SkyModel.SOUL_CAIRN,
	0x000923FD: SkyModel.SOVNGARDE,
	0x0010D9EC: SkyModel.SOVNGARDE,
	0x0010FEF8: SkyModel.SOVNGARDE,
	0x04034CFB: SkyModel.APOCRYPHA,
	0x0401DFF5: SkyModel.APOCRYPHA,
	0x02006AEC: SkyModel.ECLIPSE,
}
const FLASH_DURATION := 0.25
# The installed fWeatherTransAccel adds 16 to the speed of a blend already in flight.
const WEATHER_OVERRIDE_SPEED := 17.0
const HOURS_PER_DAY := 24.0
const SUN_GLARE_MIN_SCALE := 0.25
const MIN_AUTOMATIC_WIND_SPEED := 1.5
const MAX_WIND_SPEED := 24.0
const WIND_INTERVAL_MIN := 8.0
const WIND_INTERVAL_MAX := 18.0
const WIND_HEADING_VARIATION := 55.0 * PI / 180.0
const WINDY_INTERVAL_CHANCE := 0.18
const SUN_GLARE_SCALE_RATE := 4.0
const CALENDAR_YEAR := 201
const CALENDAR_START_DAY := 228 # Zero-based day of year for the reference clock's August 17.
const MONTH_LENGTHS := [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
# Lower dome, upper cap, narrow horizon strips and broad horizon layers. Overcast
# velocities follow the active QNAM/RNAM slots. The UV/s scale fits this sky dome.
const DECK_DRIFT := [
	[Vector2.ZERO, Vector2(0.035272, -0.003577), Vector2(0.011811, 0.000000), Vector2.ZERO],
	[Vector2(0.030000, 0.010000), Vector2(0.015000, -0.010000), Vector2(0.025000, 0.000000), Vector2(0.029921, 0.010236)],
	[Vector2(-0.010236, -0.014961), Vector2(-0.035433, -0.010236), Vector2.ZERO, Vector2(0.034908, 0.010236)],
	[Vector2(-0.029921, 0.010236), Vector2(-0.025197, 0.010236), Vector2(0.025197, 0.000000), Vector2(0.029921, 0.010236)],
	[Vector2(-0.025197, 0.010236), Vector2(-0.034646, 0.010236), Vector2(0.025197, 0.000000), Vector2(0.040157, -0.010236)],
	[Vector2(0.029921, -0.010236), Vector2(-0.029921, 0.010236), Vector2(0.025197, 0.000000), Vector2(0.029921, -0.010236)],
	[Vector2(-0.032283, 0.014961), Vector2(-0.034646, 0.010236), Vector2(0.025197, 0.000000), Vector2(0.034646, -0.010236)],
]

@export_group("Scene Bindings")
## Level streaming used for weather regions and world-space effects.
@export var weather_streaming_world: StreamingWorld
## Terrain used to resolve elevation, water, and outdoor effects.
@export var weather_terrain: CrimsonTerrain
## Environment controlled by the weather system.
@export var weather_environment: WorldEnvironment
## Directional light controlled by the daylight and weather settings.
@export var weather_sun: DirectionalLight3D
## Player or camera whose world position selects local weather in game.
@export var weather_player: Node3D

@export_group("Climate")
## Forecast region for the entire scene. Automatic uses Region Areas first, then the Exterior Climate fallback rules.
@export var climate_region: String = "automatic"
## Shared daylight, sky, and fallback forecast settings for this scene.
@export var exterior_climate: ExteriorClimate
## Local forecast areas. The player or preview camera chooses an area by world X/Z and elevation when Climate Region is Automatic.
@export var region_areas: Array[WeatherRegion] = []
## Continue drawing new weather records from the active regional forecast as game time passes.
@export var automatic_weather := true
## Set to zero for a different forecast and wind pattern on each game start.
@export var forecast_seed: int = 0
## Initial weather at scene load. Regional draws the first weather from the active forecast.
@export_enum("regional", "clear", "cloudy", "fog", "rain", "thunderstorm", "snow", "blizzard", "clear_aurora", "cloudy_aurora") var starting_weather: String = "regional"
## Initial hour on a 24-hour game clock.
@export_range(0.0, 23.99, 0.01) var starting_hour := 8.0
## Number of days to advance from the start of the scene calendar.
@export var starting_day := 0
## Game seconds per real second. Set to zero to hold the clock for art direction.
@export_range(0.0, 3600.0, 1.0, "or_greater") var time_scale := 20.0
## Enable the runtime keyboard shortcuts that cycle weather presets for testing.
@export var preview_keys := true

# Save compatibility for scenes written when weather could apply snow overlays.
@export_storage var surface_snow_enabled := false

@export_group("Wind")
## Use the speed and bearing below for live vegetation and precipitation. When off, wind varies naturally around the selected weather record.
@export var wind_override_enabled := false
## Air speed in metres per second when Wind Override Enabled is on. Zero gives calm foliage.
@export_range(0.0, 24.0, 0.1, "suffix:m/s") var wind_override_speed := 6.0
## Direction the wind travels, clockwise from north. 0° moves toward world -Z and 90° toward +X.
@export_range(0.0, 359.9, 0.1, "degrees") var wind_override_bearing := 45.0

@export_subgroup("Automatic Speed Ranges")
## Clear and Clear Aurora wind in m/s. X is the minimum and Y is the maximum. Automatic wind has a 1.5 m/s floor.
@export var clear_wind_speed := Vector2(1.5, 12.0)
## Cloudy and Cloudy Aurora wind in m/s. X is the minimum and Y is the maximum.
@export var cloudy_wind_speed := Vector2(2.0, 13.0)
## Fog wind in m/s. X is the minimum and Y is the maximum.
@export var fog_wind_speed := Vector2(1.5, 5.5)
## Rain wind in m/s. X is the minimum and Y is the maximum.
@export var rain_wind_speed := Vector2(2.0, 12.0)
## Thunderstorm wind in m/s. X is the minimum and Y is the maximum.
@export var thunderstorm_wind_speed := Vector2(4.0, 17.5)
## Snow wind in m/s. X is the minimum and Y is the maximum.
@export var snow_wind_speed := Vector2(5.0, 16.0)
## Blizzard wind in m/s. X is the minimum and Y is the maximum.
@export var blizzard_wind_speed := Vector2(11.0, 24.0)

@export_group("Clouds")
## Multiplies the apparent size of cloud formations across all decks.
@export_range(0.35, 3.0, 0.01) var cloud_feature_size := 1.0
## Adds or removes cloud cover from the sampled weather.
@export_range(-1.0, 1.0, 0.01) var cloud_cover_bias := 0.0
## Scales the motion of all decks, preserving their independent bearings.
@export_range(0.0, 4.0, 0.01) var cloud_drift_speed := 1.0
## Shared painted textures used by the sky cloud layers.
@export var cloud_art: CloudArt = DefaultCloudArt
## The sky's editable cloud dome scene and the cached projection for its weather slots.
@export var cloud_dome_geometry: CloudDomeGeometry = DefaultCloudDomeGeometry
## Curved streak and swirl meshes used by the night aurora weather variants.
@export var aurora_ribbon_geometry: AuroraRibbonGeometry = DefaultAuroraRibbonGeometry
## Texture atlas used by cloud banks positioned in the landscape.
@export var terrain_cloud_atlas: Texture2D = DefaultTerrainAtlas
## Node containing editable cloud bank markers. Empty uses the coordinate array below.
@export var terrain_cloud_layout: Node3D
## Cloud bank centers in unre-based world XYZ metres.
@export var terrain_cloud_anchors := PackedVector3Array(TerrainClouds.DEFAULT_ANCHORS)
## Optional source STAT FormID for each bank. Unspecified anchors use the default bank roster.
@export var terrain_cloud_static_forms := PackedInt32Array()
## Optional reusable bank scenes for individual anchors, in the same order as the anchors.
@export var terrain_cloud_models: Array[PackedScene] = []
## Opacity multiplier for landscape cloud banks. Zero hides them.
@export_range(0.0, 2.0, 0.01) var terrain_cloud_strength := 1.0

@export_group("Fog")
## Multiplies the sampled distance at which outdoor fog reaches its opacity cap.
@export_range(0.1, 4.0, 0.01) var fog_distance_scale := 1.0
## Scales the density of outdoor distance fog.
@export_range(0.0, 2.0, 0.01) var fog_opacity_scale := 1.0
## Scales weather-driven volumetric fog and haze.
@export_range(0.0, 3.0, 0.01) var volumetric_weather_scale := 1.0
## Clear the closest ground in dry daylight while keeping the distant fog color and profile.
@export_range(0.0, 1.0, 0.01) var foreground_clarity := 0.0
## White preserves the weather and time-of-day color.
@export_color_no_alpha var near_fog_filter := Color.WHITE
## Multiplies the distant fog color. White preserves the sampled weather color.
@export_color_no_alpha var far_fog_filter := Color.WHITE

@export_group("Lighting")
## Blend four authored sky/weather color keys before display conversion. Zero uses the project grade.
@export_range(0.0, 1.0, 0.01) var authored_color_strength := 0.65
## Strength of mountain air, cloud relief, and distant precipitation shafts.
@export_range(0.0, 1.0, 0.01) var atmospheric_depth := 1.0
## Ease the weather's image-space contrast, saturation and tint in dry daylight.
@export_range(0.0, 1.0, 0.01) var daylight_grade_balance := 0.0
## Let terrain and other occluders dim sun glare when the sun is hidden.
@export var terrain_occludes_sun_glare := true
## Add visible lightning forks and travel time for thunder to the standard sky flashes.
@export var cinematic_lightning_strikes := false
## Optical blur for rain and snow. The default preserves terrain detail through weather fog.
@export_range(0.0, 1.0, 0.01) var wet_weather_depth_of_field := 0.0
## Lightens and desaturates opted-in rock during a blizzard. Zero disables the effect.
@export_range(0.0, 1.0, 0.01) var blizzard_rock_paleness := 0.22

@export_group("Precipitation")
## Fraction of the profile's visible raindrops. The underlying weather still drives wet surfaces and audio.
@export_range(0.0, 1.0, 0.01) var rain_particle_density := 1.0
## Fraction of the profile’s visible flakes, independent of accumulation rules.
@export_range(0.0, 1.0, 0.01) var snow_particle_density := 1.0

const VISUAL_TUNING := [
	&"wind_override_enabled", &"wind_override_speed", &"wind_override_bearing",
	&"clear_wind_speed", &"cloudy_wind_speed", &"fog_wind_speed", &"rain_wind_speed", &"thunderstorm_wind_speed",
	&"snow_wind_speed", &"blizzard_wind_speed",
	&"cloud_feature_size", &"cloud_cover_bias", &"cloud_drift_speed", &"cloud_art", &"cloud_dome_geometry", &"terrain_cloud_atlas", &"terrain_cloud_anchors",
	&"aurora_ribbon_geometry",
	&"terrain_cloud_layout", &"terrain_cloud_static_forms", &"terrain_cloud_models", &"terrain_cloud_strength",
	&"fog_distance_scale", &"fog_opacity_scale", &"volumetric_weather_scale", &"foreground_clarity", &"near_fog_filter", &"far_fog_filter",
	&"blizzard_rock_paleness",
	&"authored_color_strength", &"atmospheric_depth", &"daylight_grade_balance", &"terrain_occludes_sun_glare", &"cinematic_lightning_strikes", &"wet_weather_depth_of_field", &"rain_particle_density", &"snow_particle_density",
]

var _streaming: StreamingWorld
var _terrain: CrimsonTerrain
var _player: Node3D
var _world_environment: WorldEnvironment
var _sunlight: DirectionalLight3D
var _editor_preview := false
var _editor_audible := false
var _drives_world_material_weather := true
var _supports_rock_weather := false
static var _world_material_weather_owner: Node

var _atmosphere: Atmosphere
var _particles: Precipitation
var _camera_blowing_fog: Node3D
var _camera_embers_snow: Node3D
var _audio: WeatherAudio
var _climate: ExteriorClimate
var _cloud_decks := CloudDeckState.new()
var _terrain_clouds: TerrainClouds
var _layered_clouds_available := false
var _isolated_cloud_slot := -1
var _preview_world_banks := true
var _rng := RandomNumberGenerator.new()
var _lightning_rng := RandomNumberGenerator.new()
var _wind_rng := RandomNumberGenerator.new()
var _wind_variation_rng := RandomNumberGenerator.new()
var _hour := 0.0
var _day := 0
var _region: StringName
var _region_clock := 0.0
var _age_hours := 0.0
var _target: StringName
var _target_index := 0
var _record_id := 0
var _layer_keys: Array
var _start_layer_keys: Array
var _end_layer_keys: Array
var _values: Dictionary
var _start_values: Dictionary
var _end_values: Dictionary
var _transition := 1.0
var _transition_preview_held := false
var _duration := 0.0
var _use_game_clock := false
var _transition_speed := 1.0
var _runtime_override := false
var _pending_override: StringName
var _real_seconds := 0.0
var _palette_timer := 0.0
var _deck_offsets := PackedVector2Array([Vector2.ZERO, Vector2.ZERO, Vector2.ZERO, Vector2.ZERO])
var _deck_speeds := PackedVector2Array([Vector2.ZERO, Vector2.ZERO, Vector2.ZERO, Vector2.ZERO])
var _start_deck_speeds := PackedVector2Array()
var _end_deck_speeds := PackedVector2Array()
var _wind := Vector2.ZERO
# X samples the speed range from 0 to 1. Y is the angle adjustment in radians.
var _wind_variation_from := Vector2(0.25, 0.0)
var _wind_variation_to := Vector2(0.25, 0.0)
var _wind_variation_elapsed := 0.0
var _wind_variation_duration := WIND_INTERVAL_MIN
var _aurora_from := Vector4.ZERO
var _aurora_to := Vector4.ZERO
var _sky_model_weights := Vector4.ZERO
var _sky_model_seconds: Array[float] = [0.0, 0.0, 0.0, 0.0]
var _sun_probe_clock := 0.0
var _sun_visibility := 1.0
var _source_glare_scale := 1.0
var _sun_visibility_target := 1.0
var _reflection_timer := 0.0
var _reflected_cloud_offsets := PackedVector2Array()
var _reflected_weather := 0
# Keep each interrupted precipitation field and its own fade-out curve.
var _record_controls: Dictionary = {}
var _active_effects: Dictionary = {}
var _outgoing_effects: Dictionary = {}
var _active_ambient_fields: Dictionary = {}
var _outgoing_ambient_fields: Dictionary = {}
var _active_weather_mix: Dictionary = {}
var _outgoing_weather_mix: Dictionary = {}
var _outgoing_ripple := 0.0
var _outgoing_rain_record := 0
var _target_effects := Vector3.ZERO
var _thunder_denominator := 0.0
var _thunder_outgoing_record := 0
var _next_strike := -1.0
var _strike_strength := 0.0
var _strike_age := 10.0
var _strike_direction := Vector3.UP
var _strike_bolt := Vector3.ZERO
var _flash := 0.0
var _preview_index := 0
var _notice: Label
var _notice_left := 0.0


func _validate_property(property: Dictionary) -> void:
	if property.name == &"climate_region":
		property.hint = PROPERTY_HINT_ENUM
		property.hint_string = ",".join(PackedStringArray([&"automatic"] + Variants.region_keys()))


## The editor plugin supplies a detached environment and an unowned preview light.
## The authored controller stays idle while a scene is open in the editor.
func configure_editor_preview(world: WorldEnvironment, sunlight: DirectionalLight3D, streaming: StreamingWorld,
		terrain: CrimsonTerrain, camera: Camera3D, audible: bool, drives_world_material_weather: bool = true) -> void:
	_editor_preview = Engine.is_editor_hint()
	_drives_world_material_weather = drives_world_material_weather
	_world_environment = world
	_sunlight = sunlight
	_streaming = streaming
	_terrain = terrain
	_player = camera
	_editor_audible = audible


func set_editor_preview_camera(camera: Camera3D) -> void:
	if _editor_preview and is_instance_valid(camera):
		_player = camera
		_particles.set_editor_view(camera, _terrain, _atmosphere.environment)


func set_editor_preview_audible(enabled: bool) -> void:
	_editor_audible = enabled
	if _editor_preview and _audio:
		_audio.set_audible(enabled)


func set_visual_tuning_from(source: Node) -> void:
	for property: StringName in VISUAL_TUNING:
		set(property, source.get(property))
	if _atmosphere and not _values.is_empty():
		_configure_cloud_art()
		_sync_environment()


func preview_cloud_layers(isolated_slot: int, world_banks: bool) -> void:
	_isolated_cloud_slot = clampi(isolated_slot, -1, 28)
	_preview_world_banks = world_banks
	if _atmosphere and not _values.is_empty():
		_sync_environment()


func weather_resources() -> Array[Resource]:
	var assets: Array[Resource] = []
	var art := cloud_art if cloud_art != null else DefaultCloudArt as CloudArt
	var dome := cloud_dome_geometry if cloud_dome_geometry != null else DefaultCloudDomeGeometry as CloudDomeGeometry
	for source in art.sources():
		if source != null and source not in assets:
			assets.append(source)
	for resource in [art, dome, dome.mesh_scene, aurora_ribbon_geometry, terrain_cloud_atlas, exterior_climate]:
		if resource != null and resource not in assets:
			assets.append(resource)
	for area in region_areas:
		if area != null and area not in assets:
			assets.append(area)
	return assets


func invalidate_cloud_art(source: Resource = null) -> void:
	var art := cloud_art if cloud_art != null else DefaultCloudArt as CloudArt
	if source == null or source == art or (source is Texture2D and source in art.sources()):
		art.invalidate()
	var dome := cloud_dome_geometry if cloud_dome_geometry != null else DefaultCloudDomeGeometry as CloudDomeGeometry
	if source == null or source == dome or source == dome.mesh_scene:
		dome.invalidate_scene()


func _configure_cloud_art() -> void:
	if _atmosphere == null:
		return
	_layered_clouds_available = false
	var aurora_mesh_supported := false
	for uniform in _atmosphere.sky.shader.get_shader_uniform_list():
		if uniform.name == &"cloud_layer_art":
			_layered_clouds_available = true
		elif uniform.name == &"aurora_ribbon_directions":
			aurora_mesh_supported = true
	if _layered_clouds_available:
		var art := cloud_art if cloud_art != null else DefaultCloudArt as CloudArt
		var texture := art.texture_array()
		_layered_clouds_available = texture != null
		_atmosphere.sky.set_shader_parameter(&"cloud_layer_art", texture)
		_atmosphere.sky.set_shader_parameter(&"cloud_record_art", texture)
		var dome := cloud_dome_geometry if cloud_dome_geometry != null else DefaultCloudDomeGeometry as CloudDomeGeometry
		var mesh_map := dome.texture_array()
		_atmosphere.sky.set_shader_parameter(&"cloud_mesh_directions", mesh_map)
		_atmosphere.sky.set_shader_parameter(&"cloud_mesh_enabled", mesh_map != null)
		if not _layered_clouds_available:
			_atmosphere.sky.set_shader_parameter(&"cloud_active_slots", 0)
	if aurora_mesh_supported:
		var aurora := aurora_ribbon_geometry if aurora_ribbon_geometry != null else DefaultAuroraRibbonGeometry as AuroraRibbonGeometry
		var projections := aurora.texture_array()
		var artwork := aurora.artwork_texture()
		_atmosphere.sky.set_shader_parameter(&"aurora_ribbon_directions", projections)
		_atmosphere.sky.set_shader_parameter(&"aurora_ribbon_art", artwork)
		_atmosphere.sky.set_shader_parameter(&"aurora_mesh_enabled", projections != null and artwork != null)
	if _terrain_clouds:
		if is_instance_valid(terrain_cloud_layout):
			_terrain_clouds.configure_markers(terrain_cloud_layout, terrain_cloud_atlas)
		else:
			_terrain_clouds.configure(terrain_cloud_anchors, terrain_cloud_atlas, terrain_cloud_static_forms, terrain_cloud_models)


func set_exterior_climate(settings: ExteriorClimate, areas: Array[WeatherRegion]) -> void:
	exterior_climate = settings
	region_areas = areas
	_climate = exterior_climate if exterior_climate != null else ExteriorClimate.new()
	if _atmosphere != null:
		_atmosphere.configure_climate(_climate)
		var previous := _region
		if not _transition_preview_held:
			_region = _resolve_region()
		var previous_record := _record_id
		if automatic_weather and previous != _region:
			_draw_weather(false, true)
		if _record_id == previous_record:
			_sync_environment()


func refresh_editor_environment(authored_environment: Environment) -> void:
	if _editor_preview and _atmosphere and is_instance_valid(_player):
		_atmosphere.refresh_environment(_world_environment, authored_environment, _player.get_viewport(), self)
		set_editor_preview_camera(_player as Camera3D)
		_configure_cloud_art()
		_sync_environment()


func _enter_tree() -> void:
	if Engine.is_editor_hint() and not _editor_preview:
		add_to_group(&"crimson_authored_weather")


func _ready() -> void:
	if Engine.is_editor_hint():
		set_process_unhandled_key_input(false)
		set_physics_process(_editor_preview)
		if not _editor_preview:
			set_process(false)
			return
	else:
		_streaming = weather_streaming_world
		_terrain = weather_terrain
		_player = weather_player
		_world_environment = weather_environment
		_sunlight = weather_sun
		if not (_player and _world_environment and _sunlight):
			set_process(false)
			set_physics_process(false)
			set_process_unhandled_key_input(false)
			push_error("Weather requires a Player, Environment, and Sun in Scene Bindings.")
			return
	_supports_rock_weather = ProjectSettings.has_setting("shader_globals/crimson_blizzard_rock_paleness")
	if forecast_seed == 0:
		_rng.randomize()
		_lightning_rng.randomize()
		_wind_rng.randomize()
		_wind_variation_rng.randomize()
	else:
		_rng.seed = forecast_seed
		_lightning_rng.seed = forecast_seed ^ 0xF1A5
		_wind_rng.seed = forecast_seed ^ 0x2B64
		_wind_variation_rng.seed = forecast_seed ^ 0x7B24
	_choose_wind_variation()
	var moon := DirectionalLight3D.new()
	moon.name = "Moonlight"
	add_child(moon)
	_atmosphere = Atmosphere.new(_world_environment, _sunlight, moon, _terrain, _player.get_viewport(), self)
	_climate = exterior_climate if exterior_climate != null else ExteriorClimate.new()
	_atmosphere.configure_climate(_climate)
	_terrain_clouds = TerrainClouds.new(_streaming)
	_terrain_clouds.name = "TerrainClouds"
	add_child(_terrain_clouds)
	_configure_cloud_art()
	_particles = Precipitation.new()
	_particles.name = "Precipitation"
	add_child(_particles)
	_audio = WeatherAudio.new()
	_audio.name = "WeatherAudio"
	add_child(_audio)
	if _editor_preview:
		set_editor_preview_camera(_player as Camera3D)
		set_editor_preview_audible(_editor_audible)
	_set_clock(starting_day, starting_hour)
	_region = _resolve_region()
	_values = Climate.PROFILES[&"clear"].duplicate()
	_values.wet_weather = 0.0
	_values.rain_weather = 0.0
	_values.blizzard_rock_weight = 0.0
	_values.fog_near_day = 0.0
	_values.fog_near_night = 0.0
	_values.water_ripple = 0.0
	_layer_keys = Climate.LAYER_OPACITY[&"clear"].duplicate()
	if starting_weather == "regional":
		_draw_weather(true)
	else:
		var initial := StringName(starting_weather.trim_suffix("_aurora"))
		_begin(initial, starting_weather.ends_with("_aurora"), 0.0)


func _exit_tree() -> void:
	_release_world_material_weather()
	if _atmosphere != null:
		RenderingServer.global_shader_parameter_set(&"crimson_water_effect_light", Vector3.ONE)


## Weather overrides last until resume_climate() or F8. With a negative duration,
## the authored transition runs on the game clock. Explicit seconds use real time.
func set_weather(kind: StringName, transition_seconds: float = -1.0) -> void:
	var base := StringName(String(kind).trim_suffix("_aurora"))
	if not PREVIEW.has(kind):
		push_warning("Unknown weather '%s'. Expected one of %s." % [kind, PREVIEW])
		return
	automatic_weather = false
	_clear_runtime_override()
	_begin(base, String(kind).ends_with("_aurora"), transition_seconds)


## Select the installed weather profile directly, independent of the current region.
## Unknown records leave the active weather unchanged.
func set_weather_record(record_id: int, transition_seconds: float = -1.0) -> bool:
	if _atmosphere == null or not is_finite(transition_seconds):
		return false
	var type := Variants.weather_type(record_id)
	if type.is_empty():
		return false
	automatic_weather = false
	_clear_runtime_override()
	_begin(type[0], type[1], transition_seconds, record_id)
	return true


## A game-world weather request expires after one climate interval. Forcing it
## applies immediately. A gradual request accelerates any active game-clock
## blend, then starts its own authored transition when that blend finishes.
func request_weather(kind: StringName, immediate: bool = false) -> void:
	if not PREVIEW.has(kind):
		push_warning("Unknown weather '%s'. Expected one of %s." % [kind, PREVIEW])
		return
	_pending_override = kind
	if immediate or _transition >= 1.0:
		_apply_requested_weather(immediate)
	elif _use_game_clock:
		_transition_speed = WEATHER_OVERRIDE_SPEED


func _apply_requested_weather(immediate: bool) -> void:
	var kind := _pending_override
	_pending_override = &""
	_runtime_override = true
	var base := StringName(String(kind).trim_suffix("_aurora"))
	var aurora := String(kind).ends_with("_aurora")
	var record := _weather_record(&"", base, aurora)
	if not immediate and record == _record_id:
		return
	_age_hours = 0.0
	_begin(base, aurora, 0.0 if immediate else -1.0, record)


func _clear_runtime_override() -> void:
	_pending_override = &""
	_runtime_override = false
	_transition_speed = 1.0


## Seek the sky clock for editing or scripted lighting. Use advance_world_time()
## when a wait or travel should also advance the running weather.
func set_time_of_day(hour: float) -> void:
	if is_finite(hour):
		_set_clock(_day, fposmod(hour, HOURS_PER_DAY))
		_sync_environment()


func set_calendar_time(day: int, hour: float) -> void:
	if is_finite(hour):
		_set_clock(day, hour)
		_sync_environment()


func _set_clock(day: int, hour: float) -> void:
	_day = day + floori(hour / HOURS_PER_DAY)
	_hour = fposmod(hour, HOURS_PER_DAY)


func get_calendar_time() -> Dictionary:
	var ordinal := CALENDAR_START_DAY + _day
	var year := CALENDAR_YEAR + floori(float(ordinal) / 365.0)
	var day_in_year := posmod(ordinal, 365)
	var month := 0
	while day_in_year >= MONTH_LENGTHS[month]:
		day_in_year -= MONTH_LENGTHS[month]
		month += 1
	return {"year": year, "month": month + 1, "day_of_month": day_in_year + 1, "hour": _hour}


func advance_world_time(hours: float) -> void:
	if not is_finite(hours) or hours <= 0.0:
		return
	_set_clock(_day, _hour + hours)
	if not _transition_preview_held:
		if _use_game_clock:
			_advance_transition(hours * 3600.0 * _transition_speed)
		_advance_forecast(hours * 3600.0, 0.0)
	_sync_environment()


## Re-samples the same incoming and outgoing state without reselecting either weather.
func preview_weather_progress(progress: float) -> void:
	if not _editor_preview or _duration <= 0.0:
		return
	_transition_preview_held = true
	_transition = clampf(progress, 0.0, 1.0)
	_blend()
	_sync_environment()


func resume_preview_transition() -> void:
	_transition_preview_held = false


## Audition the chosen region's version even when its forecast would pick another condition.
func set_regional_weather(kind: StringName, aurora: bool = false, seconds: float = 0.0) -> void:
	if not Climate.KINDS.has(kind):
		return
	automatic_weather = false
	_clear_runtime_override()
	_region = _resolve_region()
	var profile_region := _region if _region != &"" else StringName(_climate.fallback_region)
	_begin(kind, aurora, seconds, Variants.record_for(profile_region, kind, aurora))


func resume_climate() -> void:
	_clear_runtime_override()
	automatic_weather = true
	_region = _resolve_region()
	_draw_weather()


func get_weather_state() -> Dictionary:
	return {"target": _target, "transition": _transition, "hour": _hour, "day": _day,
		"region": _region, "rain": _values.rain, "snow": _values.snow, "low_cover": _values.low_cover,
		"mist": _values.mist, "wind": _wind, "night": _atmosphere.night, "aurora": _values.aurora,
		"automatic": automatic_weather, "age_hours": _age_hours, "record_id": _record_id,
		"transition_duration": _duration, "transition_held": _transition_preview_held, "climate_volatility": _climate.volatility,
		"requested_override": _runtime_override, "pending_override": _pending_override, "water_ripple": _values.water_ripple}


func _authored_position(world_position: Vector3) -> Vector3:
	if not is_instance_valid(_streaming):
		return world_position
	return _streaming.to_local(world_position) + _streaming.get_origin_offset()


func _resolve_region() -> StringName:
	if climate_region != "automatic":
		return StringName(climate_region)
	# The project has an authored coast and two adjacent snow-covered ridge meshes.
	# Use unre-based coordinates so crossing a streaming-cell origin cannot change the climate.
	var pos := _authored_position(_player.global_position)
	var selected_area: WeatherRegion
	for area in region_areas:
		if area == null or not area.contains(pos):
			continue
		if selected_area == null or (area.override_weather and not selected_area.override_weather) \
				or (area.override_weather == selected_area.override_weather and area.priority > selected_area.priority):
			selected_area = area
	if selected_area != null:
		return StringName(selected_area.region)
	if not _climate.use_streaming_landmarks or not is_instance_valid(_streaming):
		return &""
	var ridge_distance := Vector2(pos.x, pos.z).distance_to(Vector2(5973, 4304))
	if pos.y > (26.0 if _region == &"mountains" else 30.0) or ridge_distance < 155.0:
		return &"mountains"
	if ridge_distance < 450.0 or pos.y > (15.0 if _region == &"snow_country" else 18.0):
		return &"snow_country"
	if is_instance_valid(_terrain) and pos.y < _terrain.water_level + (8.0 if _region == &"coast" else 6.0):
		return &"coast"
	return &"pine_forest"


func _eligible_in_region(forecast: Array) -> bool:
	for entry in forecast:
		if entry[0] == _record_id:
			return entry[1] > 0
	return false


func _draw_weather(instant: bool = false, crossed_region: bool = false) -> void:
	var forecast := Variants.forecast_for(_region)
	if forecast.is_empty():
		forecast = Variants.forecast_choices(_climate.fallback_record_choices)
	var kind: StringName
	var aurora := false
	var next_record := 0
	if forecast.is_empty():
		var weights := PackedFloat32Array()
		var total := 0.0
		for i in Climate.KINDS.size():
			var weight := maxf(_climate.fallback_weights[i], 0.0) if i < _climate.fallback_weights.size() else 0.0
			weights.append(weight)
			total += weight
		var index := _rng.rand_weighted(weights) if total > 0.0 else 1
		kind = Climate.KINDS[index]
		var fallback_region := StringName(_climate.fallback_region)
		next_record = _weather_record(fallback_region, kind, false)
		if crossed_region and next_record != _record_id and _target_index >= 0 and weights[_target_index] > 0.0 \
				and _weather_record(fallback_region, _target, false) == _record_id \
				and _rng.randf() > _age_hours / _climate.weather_interval():
			return
	else:
		var total := 0
		for entry in forecast:
			total += int(entry[1])
		if total <= 0:
			return
		var roll := int(_rng.randi() % total)
		for entry in forecast:
			if roll < entry[1]:
				next_record = entry[0]
				kind = entry[2]
				aurora = entry[3]
				break
			roll -= entry[1]
		if crossed_region and next_record != _record_id and _eligible_in_region(forecast) and _rng.randf() > _age_hours / _climate.weather_interval():
			return
	# The region changes immediately even if the current transition is still active.
	# Repeats and discarded draws preserve the clock of the last accepted change.
	if next_record == 0 or next_record == _record_id or (not instant and _transition < 1.0):
		return
	_age_hours = 0.0
	_begin(kind, aurora, 0.0 if instant else -1.0, next_record)


func _weather_record(region: StringName, kind: StringName, aurora: bool) -> int:
	var record := Variants.record_for(region, kind, aurora)
	if record != 0:
		return record
	var base_region := &"snow_country" if kind == &"snow" or kind == &"blizzard" else &"pine_forest"
	return Variants.record_for(base_region, kind, aurora)


func _aurora_weights(record: int, enabled: bool) -> Vector4:
	if not enabled:
		return Vector4.ZERO
	if record in [0x10E1E6, 0x10E1EA, 0x10E1EB]:
		return Vector4(0.0, 1.0, 0.0, 0.0)
	if record in [0x10E1E4, 0x10E1E5, 0x10E1E8, 0x10E1E9, 0x10E1EE, 0x10E1F0, 0x10E1F1, 0x02010E10, 0x02019599, 0x020195A0]:
		return Vector4(0.0, 0.0, 1.0, 0.0)
	if record in [0x10E1E3, 0x10E1E7, 0x10E1EC, 0x10E1ED, 0x10E1EF, 0x10E1F2, 0x02010E0B, 0x0200F89D, 0x040374B8, 0x040374B9, 0x040374BA]:
		return Vector4(0.0, 0.0, 0.0, 1.0)
	return Vector4(1.0, 0.0, 0.0, 0.0)


func _begin(kind: StringName, aurora: bool, duration: float, regional_record: int = 0) -> void:
	aurora = aurora and kind in [&"clear", &"cloudy"]
	_outgoing_rain_record = _record_id if WeatherFXRecords.has_rain_particles(_record_id) else 0
	_outgoing_ripple = _values.water_ripple
	_outgoing_weather_mix = _active_weather_mix.duplicate()
	_target = kind
	_target_index = Climate.KINDS.find(kind)
	_preview_index = PREVIEW.find(StringName(String(kind) + "_aurora")) if aurora else _target_index
	_start_deck_speeds = _deck_speeds.duplicate()
	_start_values = _values.duplicate()
	_outgoing_effects = _active_effects.duplicate()
	_outgoing_ambient_fields = _active_ambient_fields.duplicate()
	_start_layer_keys = _layer_keys.duplicate()
	_end_values = Climate.PROFILES[kind].duplicate()
	_end_values.wet_weather = 1.0 if kind in [&"rain", &"thunderstorm", &"snow", &"blizzard"] else 0.0
	_end_values.rain_weather = 1.0 if kind in [&"rain", &"thunderstorm"] else 0.0
	_end_values.blizzard_rock_weight = 1.0 if kind == &"blizzard" else 0.0
	# Explicit previews use the representative profiles for comparisons at any location.
	_thunder_outgoing_record = _record_id
	_record_id = regional_record if regional_record != 0 else _weather_record(&"", kind, aurora)
	_aurora_from = _aurora_from.lerp(_aurora_to, _transition)
	_aurora_to = _aurora_weights(_record_id, aurora)
	if _target_index >= 0:
		_end_deck_speeds = Variants.drift_for(_record_id, DECK_DRIFT[_target_index])
	else:
		_end_deck_speeds.resize(_deck_speeds.size())
		_end_deck_speeds.fill(Vector2.ZERO)
	for layer in _end_deck_speeds.size():
		_end_deck_speeds[layer] *= 0.060
	if not _record_controls.has(_record_id):
		_record_controls[_record_id] = OpticalRecords.weather_for(_record_id)
	var controls: Dictionary = _record_controls[_record_id]
	_end_values.transition_hours = controls.transition_hours
	# Convert the normalized wind to m/s on the scale of the game's terrain and emitters.
	_end_values.wind_speed = controls.wind_speed * MAX_WIND_SPEED
	_end_values.wind_bearing = _draw_wind_bearing(controls.wind_bearing, controls.wind_spread)
	# Ambient SPGD particles have an independent effect strength.
	if WeatherFXRecords.has_ambient_particles(_record_id):
		_end_values.rain = 0.0
		_end_values.snow = 0.0
		_end_values.rain_weather = 0.0
		_end_values.wet_weather = 0.0
	var can_strike := WeatherFXRecords.has_thunder(_record_id)
	_target_effects = Vector3(_end_values.rain, _end_values.snow, 1.0 if can_strike else 0.0)
	_atmosphere.optics.transition_to(_record_id, kind, _transition)
	_cloud_decks.transition_to(_record_id, kind, _transition)
	_end_values.fog_near_day = 0.0
	_end_values.fog_near_night = 0.0
	_end_values.merge(Variants.fog_for(_record_id), true)
	_end_layer_keys = Variants.opacity_for(_record_id, kind)
	_end_values.aurora = 1.0 if aurora else 0.0
	_use_game_clock = duration < 0.0
	_transition_speed = 1.0
	_duration = float(controls.transition_hours) * 3600.0 if _use_game_clock else duration
	_transition = 0.0 if _duration > 0.0 else 1.0
	_transition_preview_held = false
	_blend()
	if _transition >= 1.0:
		_thunder_outgoing_record = 0
	_audio.set_thunder_records(_record_id, _thunder_outgoing_record, _weather_rain_condition(),
			_transition >= 1.0)
	_sync_environment()


func _blend() -> void:
	for phase in _layer_keys.size():
		var start: Vector3 = _start_layer_keys[phase]
		_layer_keys[phase] = start.lerp(_end_layer_keys[phase], _transition)
	for field in _end_values:
		if field in [&"rain", &"snow", &"thunder"]:
			continue
		if field == &"wind_bearing":
			_values[field] = lerp_angle(_start_values.get(field, _end_values[field]), _end_values[field], _transition)
		else:
			_values[field] = lerpf(_start_values[field], _end_values[field], _transition)
	_blend_emissions()
	for layer in _deck_speeds.size():
		_deck_speeds[layer] = _start_deck_speeds[layer].lerp(_end_deck_speeds[layer], _transition)


# Incoming/outgoing WTHR thresholds leave a 0.001-wide ramp at their endpoints.
func _blend_emissions() -> void:
	_active_weather_mix.clear()
	for id in _outgoing_weather_mix:
		var outgoing_weight: float = _outgoing_weather_mix[id] * (1.0 - _transition)
		if outgoing_weight > 0.0:
			_active_weather_mix[id] = outgoing_weight
	if _transition > 0.0:
		_active_weather_mix[_record_id] = _active_weather_mix.get(_record_id, 0.0) + _transition
	_sky_model_weights = Vector4.ZERO
	for record: int in _active_weather_mix:
		var model: int = SKY_MODEL_BY_WEATHER.get(record, -1)
		if model >= 0:
			_sky_model_weights[model] += _active_weather_mix[record]
	for model in _sky_model_seconds.size():
		if _sky_model_weights[model] <= 0.0:
			_sky_model_seconds[model] = 0.0
	var sum := Vector3.ZERO
	var weighted_denominator := 0.0
	_active_effects.clear()
	for id in _outgoing_effects:
		if id == _record_id:
			continue
		var controls: Dictionary = _record_controls[id]
		var precip_end := 0.001 + 0.999 * float(controls.precip_out)
		var thunder_end := 0.001 + 0.999 * float(controls.thunder_out)
		var precip := maxf(0.0, 1.0 - _transition / precip_end)
		var thunder := maxf(0.0, 1.0 - _transition / thunder_end)
		var remaining: Vector3 = _outgoing_effects[id] * Vector3(precip, precip, thunder)
		if remaining != Vector3.ZERO:
			_active_effects[id] = remaining
			sum += remaining
			weighted_denominator += remaining.z * 255.0 * (1.0 - float(controls.thunder_frequency))
	var target: Dictionary = _record_controls[_record_id]
	var precip_start := 0.999 * float(target.precip_in)
	var thunder_start := 0.999 * float(target.thunder_in)
	var precip := maxf(0.0, (_transition - precip_start) / (1.0 - precip_start))
	var thunder := maxf(0.0, (_transition - thunder_start) / (1.0 - thunder_start))
	var retained: Vector3 = _outgoing_effects.get(_record_id, Vector3.ZERO)
	var incoming := retained + (_target_effects - retained) * Vector3(precip, precip, thunder)
	if incoming != Vector3.ZERO:
		_active_effects[_record_id] = incoming
		sum += incoming
		weighted_denominator += incoming.z * 255.0 * (1.0 - float(target.thunder_frequency))
	_active_ambient_fields.clear()
	for id: int in _outgoing_ambient_fields:
		if id == _record_id:
			continue
		var ambient_controls: Dictionary = _record_controls[id]
		var ambient_end := 0.001 + 0.999 * float(ambient_controls.precip_out)
		var remaining := float(_outgoing_ambient_fields[id]) * maxf(0.0, 1.0 - _transition / ambient_end)
		if remaining > 0.0:
			_active_ambient_fields[id] = remaining
	if WeatherFXRecords.has_ambient_particles(_record_id):
		var ambient_start: float = _outgoing_ambient_fields.get(_record_id, 0.0)
		var ambient_strength := lerpf(ambient_start, 1.0, precip)
		if ambient_strength > 0.0:
			_active_ambient_fields[_record_id] = ambient_strength
	_values.rain = clampf(sum.x, 0.0, 1.0)
	_values.snow = clampf(sum.y, 0.0, 1.0)
	_values.thunder = clampf(sum.z, 0.0, 1.0)
	# Native water checks the SPGD rain type before applying its own transition gate.
	if WeatherFXRecords.has_rain_particles(_record_id):
		var onset := minf(precip_start + 0.2, 0.9999)
		_values.water_ripple = lerpf(_outgoing_ripple, 1.0, _ripple_gate(_transition, onset, 1.0))
	elif _outgoing_rain_record != 0:
		var outgoing: Dictionary = _record_controls[_outgoing_rain_record]
		var cutoff := maxf(0.001 + 0.999 * float(outgoing.precip_out) - 0.2, 0.0001)
		_values.water_ripple = _outgoing_ripple * (1.0 - _ripple_gate(_transition, 0.0, cutoff))
	else:
		_values.water_ripple = _outgoing_ripple * (1.0 - _transition)
	_thunder_denominator = weighted_denominator / sum.z if sum.z > 0.0 else 0.0


func _ripple_gate(progress: float, onset: float, end: float) -> float:
	return clampf(inverse_lerp(onset, end, progress), 0.0, 1.0)


func _advance_transition(clock_step: float) -> float:
	if _transition >= 1.0 or clock_step <= 0.0 or _transition_preview_held:
		return 0.0
	var blend_fraction := minf(1.0, (1.0 - _transition) * _duration / clock_step)
	_transition = minf(1.0, _transition + clock_step / _duration)
	_blend()
	return blend_fraction


func _process(delta: float) -> void:
	var game_seconds := delta * maxf(time_scale, 0.0)
	_real_seconds += delta
	_advance_wind_variation(delta)
	_set_clock(_day, _hour + game_seconds / 3600.0)
	var models_were_visible := _sky_model_weights != Vector4.ZERO or _active_weather_mix.has(GROTTO_BLOOD_MOON)
	var old_fraction := _transition
	var clock_step := game_seconds * _transition_speed if _use_game_clock else delta
	var blending_seconds := delta * _advance_transition(clock_step)
	var layer_moved := _cloud_decks.advance(delta, old_fraction, _transition, blending_seconds, cloud_drift_speed)
	for layer in _deck_offsets.size():
		# Integrate the linear ramp and any settled part of the frame separately.
		var travel := _deck_speeds[layer] * delta
		if blending_seconds > 0.0:
			var before := _start_deck_speeds[layer].lerp(_end_deck_speeds[layer], old_fraction)
			travel += (before - _deck_speeds[layer]) * (0.5 * blending_seconds)
		_deck_offsets[layer] += travel * cloud_drift_speed

	if not _transition_preview_held:
		_advance_forecast(game_seconds, delta)

	if _sky_model_weights != Vector4.ZERO:
		for model in _sky_model_seconds.size():
			if _sky_model_weights[model] > 0.0:
				_sky_model_seconds[model] += delta
	_palette_timer -= delta
	if _palette_timer <= 0.0:
		_sync_environment()
	else:
		_sync_wind()
		if layer_moved and _layered_clouds_available:
			_cloud_decks.sync_offsets(_atmosphere.sky)
		if models_were_visible or _sky_model_weights != Vector4.ZERO or _active_weather_mix.has(GROTTO_BLOOD_MOON):
			_sync_sky_models()
	_update_lightning(delta)
	_terrain_clouds.advance(_wind, delta)
	_update_reflected_clouds(delta)
	if _notice_left > 0.0:
		_notice_left -= delta
		_notice.modulate.a = clampf(_notice_left * 2.5, 0.0, 1.0)


func _advance_forecast(game_seconds: float, delta: float) -> void:
	_age_hours = fposmod(_age_hours + game_seconds / 3600.0, HOURS_PER_DAY)
	if _pending_override != &"" and _transition >= 1.0:
		_apply_requested_weather(false)
		return
	var interval := _climate.weather_interval()
	if _runtime_override:
		if _age_hours <= interval:
			return
		_runtime_override = false
		_region = _resolve_region()
		if automatic_weather:
			_draw_weather(false, true)
		return
	_region_clock += delta
	if _region_clock >= 1.0:
		_region_clock = fposmod(_region_clock, 1.0)
		var previous := _region
		_region = _resolve_region()
		if automatic_weather and _region != previous:
			_draw_weather(false, true)
			return
	if automatic_weather and _transition >= 1.0 and _age_hours > interval:
		_draw_weather()


func _update_reflected_clouds(delta: float) -> void:
	if not _layered_clouds_available or not is_instance_valid(_terrain):
		return
	_reflection_timer -= delta
	if _reflection_timer > 0.0:
		return
	_reflection_timer = 2.5
	# The terrain manages probe visibility, movement, and lighting invalidation.
	# Requeue the visible cached probe when cloud motion alone changes the sky.
	var probe := _terrain.get_node_or_null("TerrainWaterReflection") as ReflectionProbe
	if probe == null or not probe.is_visible_in_tree():
		_reflected_cloud_offsets.clear()
		return
	var offsets := _cloud_decks.offsets
	var changed := _reflected_weather != _record_id or _reflected_cloud_offsets.size() != offsets.size()
	if not changed:
		for layer in offsets.size():
			if offsets[layer].distance_squared_to(_reflected_cloud_offsets[layer]) > 0.00014:
				changed = true
				break
	if changed:
		probe.update_mode = ReflectionProbe.UPDATE_ONCE
		_reflected_cloud_offsets = offsets.duplicate()
		_reflected_weather = _record_id


static func _advance_sun_glare_scale(scale: float, clear_coverage: float, delta: float) -> float:
	# Source Sun::Update animates billboard scale after squaring clear coverage.
	var target := clear_coverage * clear_coverage
	var step := delta * SUN_GLARE_SCALE_RATE
	if target >= SUN_GLARE_MIN_SCALE:
		return minf(scale + step, target)
	var smaller := scale - step
	return smaller if smaller >= SUN_GLARE_MIN_SCALE else 0.0


func _physics_process(delta: float) -> void:
	if _atmosphere.postprocess.uses_source_pipeline():
		_source_glare_scale = _advance_sun_glare_scale(_source_glare_scale, _sun_visibility_target, delta)
	else:
		_sun_visibility = lerpf(_sun_visibility, _sun_visibility_target, 1.0 - exp(-delta * 16.0))
	_sun_probe_clock -= delta
	if _sun_probe_clock > 0.0:
		return
	_sun_probe_clock = 0.10
	var camera := _player as Camera3D if _editor_preview else get_viewport().get_camera_3d()
	_sun_visibility_target = 1.0
	if not terrain_occludes_sun_glare or camera == null or _atmosphere.get_solar_visibility(_hour) <= 0.0:
		return
	var solar := _atmosphere.get_solar_direction(_hour)
	if -camera.global_transform.basis.z.dot(solar) < 0.15:
		return
	var horizontal := solar.cross(Vector3.UP).normalized() * 0.0064
	var vertical := horizontal.cross(solar)
	var eye := camera.global_position
	var query := PhysicsRayQueryParameters3D.create(eye, eye + solar * 2400.0)
	if _player is CollisionObject3D:
		query.exclude = [(_player as CollisionObject3D).get_rid()]
	var space := camera.get_world_3d().direct_space_state
	var clear_samples := 0
	for offset: Vector3 in [Vector3.ZERO, horizontal, -horizontal, vertical, -vertical]:
		query.to = eye + (solar + offset).normalized() * 2400.0
		if space.intersect_ray(query).is_empty():
			clear_samples += 1
	_sun_visibility_target = float(clear_samples) / 5.0


# Pick the closest of four samples in the authored half-range when weather changes.
# Cloud layers retain their separate record-defined drift directions.
func _draw_wind_bearing(heading: float, half_range: float) -> float:
	var offset := half_range
	for draw in 4:
		var candidate := _wind_rng.randf_range(-half_range, half_range)
		if absf(candidate) < absf(offset):
			offset = candidate
	return fposmod(heading + offset, TAU)


# These intervals use real seconds so wind still varies in a paused time-of-day preview.
func _choose_wind_variation() -> void:
	_wind_variation_from = _wind_variation_to
	_wind_variation_duration = _wind_variation_rng.randf_range(WIND_INTERVAL_MIN, WIND_INTERVAL_MAX)
	var speed_weight := _wind_variation_rng.randf_range(0.0, 0.60)
	if _wind_variation_rng.randf() < WINDY_INTERVAL_CHANCE:
		# A windy spell does not change cloud cover or precipitation.
		speed_weight = _wind_variation_rng.randf_range(0.84, 1.0)
	var heading_change := _wind_variation_rng.randf_range(-WIND_HEADING_VARIATION, WIND_HEADING_VARIATION)
	_wind_variation_to = Vector2(speed_weight, heading_change)


func _advance_wind_variation(delta: float) -> void:
	_wind_variation_elapsed += delta
	while _wind_variation_elapsed >= _wind_variation_duration:
		_wind_variation_elapsed -= _wind_variation_duration
		_choose_wind_variation()


func _sync_sky_models() -> void:
	_atmosphere.set_soul_cairn_sky(_sky_model_weights.x, _sky_model_seconds[SkyModel.SOUL_CAIRN])
	_atmosphere.set_sovngarde_sky(_sky_model_weights.y, _sky_model_seconds[SkyModel.SOVNGARDE])
	_atmosphere.set_apocrypha_sky(_sky_model_weights.z, _sky_model_seconds[SkyModel.APOCRYPHA])
	_atmosphere.set_eclipse_sky(_sky_model_weights.w, _sky_model_seconds[SkyModel.ECLIPSE])
	_atmosphere.set_grotto_blood_moon(float(_active_weather_mix.get(GROTTO_BLOOD_MOON, 0.0)))


func _publish_world_material_weather() -> void:
	if not _drives_world_material_weather or not can_process():
		return
	if not _editor_preview:
		var active_scene := get_tree().current_scene
		if active_scene and not active_scene.is_ancestor_of(self):
			_release_world_material_weather()
			return
	_world_material_weather_owner = self
	RenderingServer.global_shader_parameter_set(&"crimson_vegetation_wind", _wind)
	if _supports_rock_weather:
		var strength := clampf(blizzard_rock_paleness, 0.0, 1.0) * float(_values.blizzard_rock_weight)
		RenderingServer.global_shader_parameter_set(&"crimson_blizzard_rock_paleness", strength)


func _release_world_material_weather() -> void:
	if _world_material_weather_owner != self:
		return
	_world_material_weather_owner = null
	var fallback := Vector2.ZERO
	if _editor_preview:
		var configured: Dictionary = ProjectSettings.get_setting("shader_globals/crimson_vegetation_wind", {})
		fallback = configured.get("value", Vector2.ZERO)
	RenderingServer.global_shader_parameter_set(&"crimson_vegetation_wind", fallback)
	if _supports_rock_weather:
		RenderingServer.global_shader_parameter_set(&"crimson_blizzard_rock_paleness", 0.0)


func _automatic_wind_range(kind: StringName) -> Vector2:
	var bounds := Vector2(MIN_AUTOMATIC_WIND_SPEED, MAX_WIND_SPEED)
	match kind:
		&"clear":
			bounds = clear_wind_speed
		&"cloudy":
			bounds = cloudy_wind_speed
		&"fog":
			bounds = fog_wind_speed
		&"rain":
			bounds = rain_wind_speed
		&"thunderstorm":
			bounds = thunderstorm_wind_speed
		&"snow":
			bounds = snow_wind_speed
		&"blizzard":
			bounds = blizzard_wind_speed
	var lower := clampf(bounds.x, MIN_AUTOMATIC_WIND_SPEED, MAX_WIND_SPEED) if is_finite(bounds.x) else MIN_AUTOMATIC_WIND_SPEED
	var upper := clampf(bounds.y, MIN_AUTOMATIC_WIND_SPEED, MAX_WIND_SPEED) if is_finite(bounds.y) else MAX_WIND_SPEED
	return Vector2(minf(lower, upper), maxf(lower, upper))


func _blended_wind_range() -> Vector2:
	if _transition >= 1.0 or _outgoing_weather_mix.is_empty():
		return _automatic_wind_range(_target)
	var bounds := Vector2.ZERO
	for id: int in _active_weather_mix:
		var record_type := Variants.weather_type(id)
		var kind: StringName = _target if id == _record_id or record_type.is_empty() else record_type[0]
		bounds += _automatic_wind_range(kind) * float(_active_weather_mix[id])
	return bounds


func _sync_wind() -> void:
	var bearing: float = _values.wind_bearing
	var speed: float = _values.wind_speed
	if wind_override_enabled:
		bearing = deg_to_rad(wind_override_bearing)
		speed = wind_override_speed
	else:
		var progress := smoothstep(0.0, _wind_variation_duration, _wind_variation_elapsed)
		var variation := _wind_variation_from.lerp(_wind_variation_to, progress)
		var bounds := _blended_wind_range()
		var tendency := clampf(inverse_lerp(bounds.x, bounds.y, speed), 0.0, 1.0) if bounds.y > bounds.x else 0.5
		# A weather record biases the draw while each type retains its authored bounds.
		speed = lerpf(bounds.x, bounds.y, pow(variation.x, lerpf(1.65, 0.7, tendency)))
		bearing += variation.y
	# Bearing is the travel direction, clockwise from world north (-Z).
	_wind = Vector2(sin(bearing), -cos(bearing)) * speed
	_publish_world_material_weather()


func _sync_environment() -> void:
	_palette_timer = 0.10
	_sync_wind()
	var camera := _player as Camera3D if _editor_preview else get_viewport().get_camera_3d()
	var eye_position := camera.global_position if camera != null else _player.global_position
	var water_level := float(_terrain.water_level) if is_instance_valid(_terrain) else 0.0
	_atmosphere.set_celestial_state({
		"eye_height": _authored_position(eye_position).y - water_level,
		"animation_seconds": _real_seconds,
		# The sky shader squares visibility when converting it to a billboard extent.
		"sun_occlusion_visibility": sqrt(_source_glare_scale) if _atmosphere.postprocess.uses_source_pipeline() else _sun_visibility,
		"aurora_weights": _aurora_from.lerp(_aurora_to, _transition),
		"sky_style_from": _climate.sky_style,
		"sky_style_to": _climate.sky_style,
		"sky_style_blend": 1.0,
	})
	_sync_sky_models()
	_atmosphere.postprocess.weather_volume_scale = volumetric_weather_scale
	_atmosphere.postprocess.weather_depth_blur_scale = lerpf(1.0, wet_weather_depth_of_field, _values.wet_weather)
	_atmosphere.optics.authored_color_strength = authored_color_strength
	_atmosphere.atmospheric_depth = atmospheric_depth
	_atmosphere.daylight_grade_balance = daylight_grade_balance
	_atmosphere.cloud_cover_bias = cloud_cover_bias
	_atmosphere.sample(_hour, _day, _transition, _layer_keys, _values, _wind, far_fog_filter)
	var water_light: Color = _atmosphere.optical_state.authored_effect_lighting
	if RenderingServer.get_current_rendering_method() != &"gl_compatibility":
		water_light = water_light.srgb_to_linear()
	RenderingServer.global_shader_parameter_set(&"crimson_water_effect_light", Vector3(water_light.r, water_light.g, water_light.b))
	var env := _atmosphere.environment
	var near_day := float(_values.fog_near_day) + _climate.fog_near_distances.x
	var near_night := float(_values.fog_near_night) + _climate.fog_near_distances.y
	var near_distance := lerpf(near_night, near_day, _climate.fog_daylight(_hour))
	# Native fog is enabled only when the interpolated far distance exceeds the near distance.
	env.fog_enabled = env.fog_depth_end > near_distance
	env.fog_depth_end *= fog_distance_scale
	var clear_foreground := 14.0 * foreground_clarity * _atmosphere.dry_daylight
	env.fog_depth_begin = clampf(near_distance * fog_distance_scale + clear_foreground, 0.0, maxf(env.fog_depth_end - 0.01, 0.0))
	env.fog_density = clampf(env.fog_density * fog_opacity_scale, 0.0, 1.0)
	env.fog_light_color *= near_fog_filter
	env.fog_far_color *= far_fog_filter
	if not _atmosphere.postprocess.uses_source_pipeline():
		env.fog_aerial_perspective = smoothstep(0.26, 0.64, _values.mist) * atmospheric_depth * clampf(fog_opacity_scale, 0.0, 1.0)
	_atmosphere.sync_sky_fog()
	var far_fog := env.fog_far_color.srgb_to_linear()
	var rain_air := (_atmosphere.rain_sky_light.linear_to_srgb() * far_fog_filter).srgb_to_linear()
	_atmosphere.sky.set_shader_parameter(&"rain_airlight", Vector3(rain_air.r, rain_air.g, rain_air.b))
	_atmosphere.sky.set_shader_parameter(&"cloud_feature_size", cloud_feature_size)
	_atmosphere.sky.set_shader_parameter(&"wind_offset", _deck_offsets[0])
	_atmosphere.sky.set_shader_parameter(&"high_wind_offset", _deck_offsets[1])
	_atmosphere.sky.set_shader_parameter(&"scud_wind_offset", _deck_offsets[2])
	_atmosphere.sky.set_shader_parameter(&"broad_wind_offset", _deck_offsets[3])
	if _layered_clouds_available:
		_atmosphere.sky.set_shader_parameter(&"cloud_cover_bias", cloud_cover_bias)
		_atmosphere.sky.set_shader_parameter(&"cloud_layer_isolate", _isolated_cloud_slot)
		_cloud_decks.sample(_atmosphere.sky, _atmosphere.phase_sample, _transition, _atmosphere.postprocess.uses_source_pipeline())
	_sync_terrain_clouds(far_fog)
	_particles.set_weather_fields(_active_effects, rain_particle_density, snow_particle_density,
			_wind, _atmosphere.daylight, _atmosphere.effect_tint, _atmosphere.night_skylight,
			1.0 if _record_id == WeatherFXRecords.CAMERA_SNOW else 0.0, _active_ambient_fields)
	# This NNAM attachment's independent start and end threshold bytes are zero.
	var blowing_fog_active := _record_id == WeatherFXRecords.SOLSTHEIM_ASH_WEATHER
	if blowing_fog_active and _camera_blowing_fog == null:
		_camera_blowing_fog = CameraBlowingFog.instantiate()
		add_child(_camera_blowing_fog)
	if _camera_blowing_fog != null:
		_camera_blowing_fog.set_weather_active(blowing_fog_active, camera)
	# The incoming and outgoing NNAM thresholds are both zero for this camera effect.
	var embers_snow_active := _record_id == EMBERS_SNOW_WEATHER
	if embers_snow_active and _camera_embers_snow == null:
		_camera_embers_snow = CameraEmbersSnow.instantiate()
		add_child(_camera_embers_snow)
	if _camera_embers_snow != null:
		_camera_embers_snow.set_weather_active(embers_snow_active, camera)
	_audio.set_weather_fields(_active_effects, _wind.length(), _particles.get_exposure(), _active_weather_mix, _hour)
	if _flash > 0.0:
		_atmosphere.set_lightning(_flash, _strike_direction, _strike_bolt)


func _sync_terrain_clouds(far_fog: Color) -> void:
	if not _preview_world_banks or _isolated_cloud_slot >= 0:
		_terrain_clouds.hide()
		return
	var optics := _atmosphere.optical_state
	var density := clampf((_values.mist * 0.73 + _values.storminess * 0.32) * terrain_cloud_strength, 0.0, 1.0)
	var bank_color: Color = far_fog.lerp(optics.sky_statics, 0.22)
	var lod_color: Color = optics.cloud_lod_diffuse
	if SkyStaticRecords.is_known_weather(_record_id):
		if _atmosphere.postprocess.uses_source_pipeline():
			bank_color = _atmosphere._source_color(optics.sky_statics, optics.authored_sky_statics)
			lod_color = bank_color
		_terrain_clouds.sample(terrain_cloud_strength, bank_color,
				lod_color if lod_color.get_luminance() > 0.0 else bank_color, _active_weather_mix)
	else:
		_terrain_clouds.sample(density if _climate.sky_style == 0 else 0.0, bank_color,
				lod_color if lod_color.get_luminance() > 0.0 else bank_color)


func _weather_rain_condition() -> bool:
	if WeatherFXRecords.RAIN_FLAG_RECORDS.has(_record_id):
		if _transition > 0.999 * float(_record_controls[_record_id].precip_in):
			return true
	if WeatherFXRecords.RAIN_FLAG_RECORDS.has(_thunder_outgoing_record):
		return _transition < 0.001 + 0.999 * float(_record_controls[_thunder_outgoing_record].precip_out)
	return false


func _update_lightning(delta: float) -> void:
	_strike_age += delta
	if _transition >= 1.0 and _thunder_outgoing_record != 0:
		_thunder_outgoing_record = 0
		_audio.set_thunder_records(_record_id, 0, _weather_rain_condition())
	if not cinematic_lightning_strikes:
		var strength := _audio.advance_weather_thunder(delta, _active_effects, _record_controls, _lightning_rng)
		if strength > 0.0:
			_start_weather_flash(strength, _lightning_rng.randf_range(0.0, TAU))
			_strike_bolt = Vector3.ZERO
		_next_strike = -1.0
	elif _values.thunder > 0.0001:
		if _next_strike < 0.0:
			_next_strike = _draw_lightning_interval()
		_next_strike -= delta
		if _next_strike <= 0.0:
			var bearing := _lightning_rng.randf_range(0.0, TAU)
			_start_weather_flash(_values.thunder, bearing)
			_next_strike = _play_weather_strike(bearing) + _draw_lightning_interval()
	else:
		_next_strike = -1.0
	var level := _strike_strength * maxf(0.0, 1.0 - _strike_age / FLASH_DURATION)
	if level != _flash:
		_flash = level
		_atmosphere.set_lightning(_flash, _strike_direction, _strike_bolt)
		_particles.set_lightning(_flash, _strike_direction)
		_terrain_clouds.set_lightning(_flash)


func _start_weather_flash(strength: float, bearing: float) -> void:
	_strike_age = 0.0
	_strike_strength = strength
	_strike_direction = Vector3(cos(bearing), _lightning_rng.randf_range(0.18, 0.58), sin(bearing)).normalized()


# Cinematic cooldown includes the travel time and the duration of the thunder cue.
func _play_weather_strike(bearing: float) -> float:
	_strike_bolt = Vector3.ZERO
	if not cinematic_lightning_strikes:
		return _audio.weather_thunder()

	var distance := _lightning_rng.randf_range(480.0, 2900.0)
	var flash_shape := fposmod(sin(bearing * 139.73 + distance * 0.013) * 43758.54, 1.0)
	var exposed_bolt := smoothstep(0.39, 0.83, flash_shape) * (1.0 - smoothstep(1450.0, 2950.0, distance))
	_strike_bolt = Vector3(flash_shape * 64.0, exposed_bolt, clampf(640.0 / distance, 0.18, 1.0))
	_audio.thunder(distance, _strike_direction)
	var sound_duration := lerpf(WeatherAudio.NEAR_THUNDER.get_length(), WeatherAudio.FAR_THUNDER.get_length(),
			smoothstep(400.0, 1500.0, distance))
	return distance / WeatherAudio.SOUND_SPEED_MPS + sound_duration


# Sample the wait for the first successful 30 ms trial, independent of the frame rate.
func _draw_lightning_interval() -> float:
	if _thunder_denominator <= 1.0:
		return 0.03
	var probability := 1.0 / _thunder_denominator
	var sample := maxf(0.000001, 1.0 - _lightning_rng.randf())
	return 0.03 * maxf(1.0, ceilf(log(sample) / log(1.0 - probability)))


func _unhandled_key_input(event: InputEvent) -> void:
	if not preview_keys or not event is InputEventKey or not event.pressed or event.echo:
		return
	match event.keycode:
		KEY_F6:
			_preview_index = (_preview_index + 1) % PREVIEW.size()
			set_weather(PREVIEW[_preview_index], 4.0)
		KEY_F7:
			advance_world_time(3.0)
		KEY_F8:
			resume_climate()
		_:
			return
	_show_preview_status()
	get_viewport().set_input_as_handled()


func _show_preview_status() -> void:
	if not _notice:
		var overlay := CanvasLayer.new()
		overlay.layer = 6
		add_child(overlay)
		_notice = Label.new()
		_notice.mouse_filter = Control.MOUSE_FILTER_IGNORE
		overlay.add_child(_notice)
		_notice.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_LEFT)
		_notice.offset_left = 24
		_notice.offset_top = -56
		_notice.add_theme_constant_override("outline_size", 5)
		_notice.add_theme_color_override("font_outline_color", Color(0.035, 0.05, 0.07, 0.86))
	var title := String(_target).capitalize()
	if _end_values.aurora > 0.5:
		title += " · Aurora"
	var mode := String(_region).capitalize() if automatic_weather else "Preview"
	_notice.text = "%s   %02d:%02d   ·   %s" % [title, int(_hour), int(fmod(_hour, 1.0) * 60.0), mode]
	_notice.modulate.a = 1.0
	_notice_left = 3.0
