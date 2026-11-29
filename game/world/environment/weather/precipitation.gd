@tool
extends Node3D
## Local outdoor precipitation. Wind is expressed in world X/Z metres per second.

const BLACKREACH_MOTE_SURFACE := preload("res://world/environment/weather/blackreach_mote_surface.gdshader")
const BLOWING_GRASS_SURFACE := preload("res://world/environment/weather/blowing_grass_surface.gdshader")
const BLUE_PALACE_DUST_SURFACE := preload("res://world/environment/weather/blue_palace_dust_surface.gdshader")
const SOVNGARDE_STARDUST_SURFACE := preload("res://world/environment/weather/sovngarde_stardust_surface.gdshader")
const SOLSTHEIM_ASH_SURFACE := preload("res://world/environment/weather/solstheim_ash_surface.gdshader")
const SNOW_MOTION := preload("res://world/environment/weather/precipitation_motion.gdshader")
const SNOW_SURFACE := preload("res://world/environment/weather/precipitation_surface.gdshader")
const LOFTED_SNOW_SURFACE := preload("res://world/environment/weather/lofted_snow_surface.gdshader")
const SPGD_MOTION := preload("res://world/environment/weather/spgd_motion.gdshader")
const RAIN_MOTION := preload("res://world/environment/weather/rain_motion.gdshader")
const RAIN_SURFACE := preload("res://world/environment/weather/rain_surface.gdshader")
const RECORDS := preload("res://world/environment/weather/weather_fx_records.gd")
const PARTICLE_LAYER := 1 << 18
const DRY := 0.001
const NO_WATER := -1000000.0
const REFERENCE_UNITS_PER_METRE := 70.0
# Weather supplies world wind in the project's 0 to 24 m/s range.
const SPGD_WIND_SCALE := 500.0 / (24.0 * REFERENCE_UNITS_PER_METRE)
const SPGD_CARDS_PER_LAYER := 1000
const BLACKREACH_MOTE_FIELD := 4
const LIGHT_SNOW_SOURCE_FIELD := 5
const SOLSTHEIM_ASH_FIELD := 6
const SOVNGARDE_STARDUST_FIELD := 7
const BLUE_PALACE_DUST_FIELD := 8
const MAGIC_STORM_RAIN_FIELD := 9
const BLOWING_GRASS_FIELD := 10
const EAVE_SAMPLES := [Vector3(0.65, 0.0, 0.0), Vector3(-0.65, 0.0, 0.0), Vector3(0.0, 0.0, 0.65), Vector3(0.0, 0.0, -0.65)]
const OCCLUSION_CELL := Vector3(6.0, 8.0, 6.0)

enum Field { RAIN, STORM_RAIN, SNOW, STORM_SNOW, LOFTED_SNOW, CLOSE_SOFT_SNOW }

# Motion uses minimum and maximum fall speed in m/s, wind response, and
# turbulence. The camera-attached emitters define their own launch motions.
# Appearance scales the diameter and either rain exposure or crystal spin.
# Each SPGD density unit activates one particle layer within the rendering budget.
const PROFILES := [
	{ "name": "SlantingRain", "layers": 1, "budget": 5000, "lifetime": 1.70,
		"motion": Vector4(8.05, 11.80, 0.46, 0.72), "appearance": Vector2(1.00, 0.95) },
	{ "name": "StormRain", "layers": 2, "budget": 10000, "lifetime": 1.70,
		"motion": Vector4(8.05, 11.80, 0.46, 0.72), "appearance": Vector2(1.00, 0.95) },
	{ "name": "WindblownSnow", "layers": 3, "budget": 9250, "lifetime": 5.6,
		"motion": Vector4(0.73, 2.13, 0.85, 0.68), "appearance": Vector2(1.00, 0.86) },
	{ "name": "StormSnow", "layers": 6, "budget": 18500, "lifetime": 5.6,
		"motion": Vector4(0.73, 2.13, 0.85, 0.68), "appearance": Vector2(1.15, 0.86) },
	# FXCameraAttachUpSnow loops at 7.5 and 4.5 particles/s with a 52-slot cap.
	{ "name": "LoftedSnow", "budget": 50, "lifetime": 6.6667,
		"motion": Vector4(-0.24, -0.96, 0.62, 0.95), "appearance": Vector2(0.74, 1.22) },
	{ "name": "SoftNearSnow", "budget": 5, "lifetime": 1.0,
		"motion": Vector4(0.36, 0.94, 0.28, 0.42), "appearance": Vector2(1.0, 0.55) },
]

# SPGD.DATA for authored exterior weather particle fields.
const SPGD_PROFILES := [
	{"seed": RECORDS.RAIN, "box": 1300.0, "gravity": 675.0, "rotation": 0.0, "half_size": Vector2(0.35, 2.0)},
	{"seed": RECORDS.STORM_RAIN, "box": 1400.0, "gravity": 675.0, "rotation": 0.0, "half_size": Vector2(0.35, 2.0)},
	{"seed": RECORDS.SNOW, "box": 740.0, "gravity": 100.0, "rotation": 100.0, "half_size": Vector2(1.0, 1.0), "snow_flutter": 0.19},
	{"seed": RECORDS.STORM_SNOW, "box": 740.0, "gravity": 100.0, "rotation": 100.0, "half_size": Vector2(1.15, 1.15), "snow_flutter": 0.32},
	{"seed": RECORDS.BLACKREACH_MOTES, "box": 740.0, "gravity": 0.1, "rotation": 5.0, "half_size": Vector2(0.4, 0.4), "layers": 14, "name": "SPGDBlackreachMotes"},
	{"seed": RECORDS.LIGHT_SNOW, "box": 740.0, "gravity": 90.0, "rotation": 100.0, "half_size": Vector2(1.5, 1.5), "snow_flutter": 0.17, "layers": 1, "name": "SPGDSnowParticlesLite"},
	{"seed": RECORDS.SOLSTHEIM_ASH, "box": 400.0, "gravity": 50.0, "rotation": 50.0, "half_size": Vector2.ONE,
		"center_offset": Vector2(50.0, 195.0), "layers": 1, "name": "SPGDSolstheimAsh"},
	{"seed": RECORDS.SOVNGARDE_STARDUST, "box": 700.0, "gravity": 11.0, "rotation": 400.0, "half_size": Vector2(0.32, 0.32),
		"center_offset": Vector2(0.0, 0.2), "layers": 90, "name": "SPGDSovngardeStardust"},
	{"seed": RECORDS.BLUE_PALACE_DUST, "box": 4096.0, "gravity": 3.0, "rotation": 6.0, "half_size": Vector2.ONE,
		"center_offset": Vector2(100.0, 200.0), "layers": 1, "name": "SPGDBluePalaceDust"},
	{"seed": RECORDS.MAGIC_STORM_RAIN, "box": 768.0, "gravity": 1000.0, "rotation": 0.0,
		"half_size": Vector2(1.0, 1.5), "layers": 3, "name": "SPGDMagicStormRain"},
	{"seed": RECORDS.BLOWING_GRASS, "box": 728.0, "gravity": -70.0, "rotation": 45.0, "half_size": Vector2.ONE,
		"center_offset": Vector2(20.0, 250.0), "layers": 1, "name": "SPGDHeavyBlowingGrass"},
]

var _native_fields := false
var _source_emitters: Array[GPUParticles3D] = []
var _source_phases := PackedVector3Array()
var _source_angles := PackedFloat32Array()
var _mote_weight := 0.0
var _ash_weight := 0.0
var _stardust_weight := 0.0
var _room_dust_weight := 0.0
var _magic_storm_rain_weight := 0.0
var _blowing_grass_weight := 0.0
var _light_snow_weight := 0.0
var _rain: GPUParticles3D
var _snow: GPUParticles3D
var _emitters: Array[GPUParticles3D] = []
var _weights := PackedFloat32Array([0.0, 0.0, 0.0, 0.0, 0.0, 0.0])
var _height_field: GPUParticlesCollisionHeightField3D
var _wind := Vector2.ZERO
var _daylight := 1.0
var _effect_tint := Color.WHITE
var _night_irradiance := Vector3.ZERO
var _flash := 0.0
var _flash_direction := Vector3.UP
var _last_eye := Vector3.INF
var _field_shift := Vector3.ZERO
var _capture_time := 0.0
var _uniform_time := 0.0
var _ray_time := 0.0
var _exposure := 1.0
var _exposure_target := 1.0
var _editor_camera: Camera3D
var _editor_environment: Environment
var _terrain: Node3D
var _found_scene := false
var _water_y := NO_WATER


func _ready() -> void:
	if DisplayServer.get_name() == "headless":
		set_process(false)
		set_physics_process(false)
		return
	top_level = true
	global_transform = Transform3D.IDENTITY
	physics_interpolation_mode = Node.PHYSICS_INTERPOLATION_MODE_OFF
	_rain = _make_emitter(Field.RAIN)
	_snow = _make_emitter(Field.SNOW)
	_emitters = [_rain, _make_emitter(Field.STORM_RAIN), _snow, _make_emitter(Field.STORM_SNOW),
			_make_emitter(Field.LOFTED_SNOW), _make_emitter(Field.CLOSE_SOFT_SNOW)]
	_source_phases.resize(SPGD_PROFILES.size())
	_source_angles.resize(SPGD_PROFILES.size())
	for field in SPGD_PROFILES.size():
		_source_emitters.append(_make_source_emitter(field))
	_height_field = GPUParticlesCollisionHeightField3D.new()
	_height_field.name = "PrecipitationOccluders"
	_height_field.resolution = GPUParticlesCollisionHeightField3D.RESOLUTION_256
	_height_field.size = Vector3(68.0, 144.0, 68.0)
	_height_field.cull_mask = PARTICLE_LAYER
	_height_field.heightfield_mask = 0xFFFFF & ~PARTICLE_LAYER
	_height_field.visible = false
	add_child(_height_field)


## Editor viewports use their own camera and can render a preview Environment.
func set_editor_view(camera: Camera3D, ground: CrimsonTerrain, view_environment: Environment) -> void:
	if not Engine.is_editor_hint():
		return
	if _editor_camera == camera and _terrain == ground and _editor_environment == view_environment:
		return
	if not is_instance_valid(camera):
		_stop_emission()
	_editor_camera = camera
	_editor_environment = view_environment
	_terrain = ground
	_ray_time = 0.0
	_uniform_time = 0.0


func _camera() -> Camera3D:
	if Engine.is_editor_hint():
		return _editor_camera if is_instance_valid(_editor_camera) and _editor_camera.is_inside_tree() else null
	return get_viewport().get_camera_3d()


func _make_emitter(field: int) -> GPUParticles3D:
	var profile: Dictionary = PROFILES[field]
	var is_snow := field >= Field.SNOW
	var motion := ShaderMaterial.new()
	motion.shader = SNOW_MOTION if is_snow else RAIN_MOTION
	motion.set_shader_parameter(&"motion_profile", profile.motion)
	if field < Field.LOFTED_SNOW:
		motion.set_shader_parameter(&"field_layers", profile.layers)
	if is_snow:
		motion.set_shader_parameter(&"lofted", field == Field.LOFTED_SNOW)
		motion.set_shader_parameter(&"close_soft", field == Field.CLOSE_SOFT_SNOW)
	elif field == Field.RAIN:
		motion.set_shader_parameter(&"field_scale", 1300.0 / 1400.0)
	var surface := ShaderMaterial.new()
	surface.shader = SNOW_SURFACE if is_snow else RAIN_SURFACE
	if field == Field.LOFTED_SNOW:
		# The camera NIF uses source alpha over for up-snow, and additive for defocused flakes.
		surface.shader = LOFTED_SNOW_SURFACE
	surface.set_shader_parameter(&"appearance_profile", profile.appearance)
	if is_snow:
		surface.set_shader_parameter(&"lofted", field == Field.LOFTED_SNOW)
		surface.set_shader_parameter(&"close_soft", field == Field.CLOSE_SOFT_SNOW)
		surface.set_shader_parameter(&"storm_flakes", field == Field.STORM_SNOW)
	elif field == Field.STORM_RAIN:
		surface.set_shader_parameter(&"faint_streak_fraction", 0.40)
	var quad := QuadMesh.new()
	quad.size = Vector2.ONE
	quad.material = surface
	var emitter := GPUParticles3D.new()
	emitter.name = profile.name
	emitter.emitting = false
	emitter.visible = false
	emitter.amount = profile.budget
	emitter.lifetime = profile.lifetime
	# Fill the first foreground band while the weather fades in. Without a short
	# warm-up, newly emitted rain spends its first frames above the viewport.
	emitter.preprocess = 0.0 if is_snow else 0.48
	emitter.fixed_fps = 0
	emitter.local_coords = false
	emitter.layers = PARTICLE_LAYER
	emitter.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	emitter.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	emitter.visibility_aabb = AABB(Vector3(-42, -26, -42), Vector3(84, 52, 84))
	emitter.process_material = motion
	emitter.draw_pass_1 = quad
	add_child(emitter)
	return emitter


func _make_source_emitter(field: int) -> GPUParticles3D:
	var profile: Dictionary = SPGD_PROFILES[field]
	var box := float(profile.box) / REFERENCE_UNITS_PER_METRE
	var motion := ShaderMaterial.new()
	motion.shader = SPGD_MOTION
	motion.set_shader_parameter(&"box_size", box)
	motion.set_shader_parameter(&"field_seed", profile.seed)
	var rain_field := field < Field.SNOW or field == MAGIC_STORM_RAIN_FIELD
	motion.set_shader_parameter(&"rain_field", rain_field)
	if profile.has("snow_flutter"):
		motion.set_shader_parameter(&"snow_flutter", profile.snow_flutter)
	var layers: int = profile.layers if profile.has("layers") else PROFILES[field].layers
	motion.set_shader_parameter(&"field_layers", layers)
	var surface := ShaderMaterial.new()
	surface.shader = RAIN_SURFACE if rain_field else SNOW_SURFACE
	if field == BLACKREACH_MOTE_FIELD:
		surface.shader = BLACKREACH_MOTE_SURFACE
	elif field == SOLSTHEIM_ASH_FIELD:
		surface.shader = SOLSTHEIM_ASH_SURFACE
	elif field == SOVNGARDE_STARDUST_FIELD:
		surface.shader = SOVNGARDE_STARDUST_SURFACE
	elif field == BLUE_PALACE_DUST_FIELD:
		surface.shader = BLUE_PALACE_DUST_SURFACE
	elif field == BLOWING_GRASS_FIELD:
		surface.shader = BLOWING_GRASS_SURFACE
	if profile.has("center_offset"):
		surface.set_shader_parameter(&"center_offset", profile.center_offset)
	surface.set_shader_parameter(&"spgd_half_size", profile.half_size)
	var quad := QuadMesh.new()
	quad.size = Vector2.ONE
	quad.material = surface
	var emitter := GPUParticles3D.new()
	emitter.name = profile.name if profile.has("name") else "SPGD" + PROFILES[field].name
	emitter.emitting = false
	emitter.hide()
	emitter.amount = SPGD_CARDS_PER_LAYER * layers
	# Start all cards together. Particle restarts reconstruct the same lattice.
	emitter.explosiveness = 1.0
	emitter.lifetime = 60.0
	emitter.fixed_fps = 0
	emitter.local_coords = false
	emitter.layers = PARTICLE_LAYER
	emitter.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	emitter.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	var margin := Vector3.ONE * (box * 0.5 + 3.0)
	emitter.visibility_aabb = AABB(-margin, margin * 2.0)
	emitter.process_material = motion
	emitter.draw_pass_1 = quad
	add_child(emitter)
	return emitter


## effect_tint is the relative linear-light color sampled for the current weather and hour.
func set_weather(rain: float, snow: float, wind: Vector2, daylight: float, effect_tint: Color = Color.WHITE, night_skylight: Color = Color.BLACK) -> void:
	if _native_fields:
		_native_fields = false
		_uniform_time = 0.0
	_mote_weight = 0.0
	_ash_weight = 0.0
	_stardust_weight = 0.0
	_room_dust_weight = 0.0
	_magic_storm_rain_weight = 0.0
	_blowing_grass_weight = 0.0
	_light_snow_weight = 0.0
	_weights[Field.RAIN] = clampf(rain, 0.0, 1.0)
	_weights[Field.STORM_RAIN] = 0.0
	_weights[Field.SNOW] = clampf(snow, 0.0, 1.0)
	_weights[Field.STORM_SNOW] = 0.0
	_weights[Field.LOFTED_SNOW] = _weights[Field.SNOW] * 0.66
	_weights[Field.CLOSE_SOFT_SNOW] = _weights[Field.SNOW] * 0.58
	_set_environment(wind, daylight, effect_tint, night_skylight)


## Per-record contributions have already passed the incoming and outgoing
## WTHR thresholds. Retain separate rain and snow styles through interruptions.
## Ambient WTHRs have their own gated weights and do not drive wetness or snowfall.
func set_weather_fields(fields: Dictionary, rain_density: float, snow_density: float, wind: Vector2,
		daylight: float, effect_tint: Color = Color.WHITE, night_skylight: Color = Color.BLACK,
		camera_snow_envelope: float = -1.0, ambient_fields: Dictionary = {}) -> void:
	if not _native_fields:
		_native_fields = true
		_uniform_time = 0.0
	_weights.fill(0.0)
	_light_snow_weight = 0.0
	_magic_storm_rain_weight = 0.0
	_mote_weight = clampf(ambient_fields.get(RECORDS.BLACKREACH_WEATHER, 0.0), 0.0, 1.0)
	_ash_weight = clampf(ambient_fields.get(RECORDS.SOLSTHEIM_ASH_WEATHER, 0.0), 0.0, 1.0)
	_stardust_weight = clampf(ambient_fields.get(RECORDS.SOVNGARDE_CLEAR, 0.0), 0.0, 1.0)
	_room_dust_weight = clampf(ambient_fields.get(RECORDS.BLUE_PALACE_FOG, 0.0), 0.0, 1.0)
	_blowing_grass_weight = clampf(ambient_fields.get(RECORDS.BLOWING_GRASS_WEATHER, 0.0), 0.0, 1.0)
	for record_id: int in fields:
		var strength: Vector3 = fields[record_id]
		var particle_record: int = RECORDS.PARTICLES.get(record_id, 0)
		match particle_record:
			RECORDS.RAIN:
				_weights[Field.RAIN] += RECORDS.precipitation_envelope(strength.x, false)
			RECORDS.STORM_RAIN:
				_weights[Field.STORM_RAIN] += RECORDS.precipitation_envelope(strength.x, true)
			RECORDS.MAGIC_STORM_RAIN:
				_magic_storm_rain_weight += RECORDS.precipitation_envelope(strength.x, true)
			RECORDS.LIGHT_SNOW:
				_light_snow_weight += RECORDS.precipitation_envelope(strength.y, false)
			RECORDS.SNOW:
				var snow := RECORDS.precipitation_envelope(strength.y, false)
				_weights[Field.SNOW] += snow
				if record_id == RECORDS.CAMERA_SNOW:
					_weights[Field.LOFTED_SNOW] += snow
					_weights[Field.CLOSE_SOFT_SNOW] += snow
			RECORDS.STORM_SNOW:
				_weights[Field.STORM_SNOW] += RECORDS.precipitation_envelope(strength.y, true)
	# Keep the field within its budget across interrupted transitions.
	var rain_scale := clampf(rain_density, 0.0, 1.0) / maxf(1.0, _weights[Field.RAIN] + _weights[Field.STORM_RAIN] + _magic_storm_rain_weight)
	var snow_scale := clampf(snow_density, 0.0, 1.0) / maxf(1.0, _weights[Field.SNOW] + _weights[Field.STORM_SNOW] + _light_snow_weight)
	_weights[Field.RAIN] *= rain_scale
	_weights[Field.STORM_RAIN] *= rain_scale
	_magic_storm_rain_weight *= rain_scale
	_weights[Field.SNOW] *= snow_scale
	_weights[Field.STORM_SNOW] *= snow_scale
	_light_snow_weight *= snow_scale
	if camera_snow_envelope >= 0.0:
		# NNAM activation is independent of the SPGD precipitation gate.
		_weights[Field.LOFTED_SNOW] = camera_snow_envelope
		_weights[Field.CLOSE_SOFT_SNOW] = camera_snow_envelope
	_weights[Field.LOFTED_SNOW] *= clampf(snow_density, 0.0, 1.0)
	_weights[Field.CLOSE_SOFT_SNOW] *= clampf(snow_density, 0.0, 1.0)
	_set_environment(wind, daylight, effect_tint, night_skylight)


func _set_environment(wind: Vector2, daylight: float, effect_tint: Color, night_skylight: Color) -> void:
	_wind = wind
	_daylight = clampf(daylight, 0.0, 1.0)
	_effect_tint = effect_tint
	_night_irradiance = Vector3(night_skylight.r, night_skylight.g, night_skylight.b) * 0.38


## Keep the short flash in sync with the sky even between weather uniform updates.
func set_lightning(amount: float, direction: Vector3) -> void:
	var flash := clampf(amount, 0.0, 1.0)
	if is_equal_approx(flash, _flash) and (flash <= DRY or direction.is_equal_approx(_flash_direction)):
		return
	_flash = flash
	_flash_direction = direction
	for emitter: GPUParticles3D in _emitters + _source_emitters:
		if emitter.emitting:
			_set_flash_uniforms(emitter.draw_pass_1.surface_get_material(0) as ShaderMaterial)


func _set_flash_uniforms(surface: ShaderMaterial) -> void:
	if surface.shader in [BLACKREACH_MOTE_SURFACE, SOLSTHEIM_ASH_SURFACE, SOVNGARDE_STARDUST_SURFACE, BLUE_PALACE_DUST_SURFACE, BLOWING_GRASS_SURFACE]:
		return
	surface.set_shader_parameter(&"lightning_flash", _flash)
	surface.set_shader_parameter(&"lightning_direction", _flash_direction)


func get_exposure() -> float:
	return _exposure


func _physics_process(delta: float) -> void:
	_ray_time -= delta
	if _ray_time <= 0.0:
		var wet := _has_precipitation()
		_ray_time = 0.22 if wet else 0.33
		var camera := _camera()
		if camera:
			_sample_exposure(camera, wet)
	_exposure = move_toward(_exposure, _exposure_target, delta * 2.8)


func _sample_exposure(camera: Camera3D, sample_eaves: bool) -> void:
	var eye := camera.get_camera_transform().origin
	_refresh_water(eye)
	if eye.y < _water_y:
		_exposure_target = 0.0
		return
	var query := PhysicsRayQueryParameters3D.create(eye, eye + Vector3.UP * 72.0)
	var ancestor: Node = camera.get_parent()
	while ancestor:
		if ancestor is CollisionObject3D:
			query.exclude = [ancestor.get_rid()]
			break
		ancestor = ancestor.get_parent()
	query.hit_from_inside = true
	var space := get_world_3d().direct_space_state
	if not space.intersect_ray(query).is_empty():
		_exposure_target = 0.0
		return
	_exposure_target = 1.0
	if sample_eaves:
		# Sample the border of the shelter as the camera approaches an eave.
		# The center sample alone decides whether the viewpoint is fully covered.
		for offset: Vector3 in EAVE_SAMPLES:
			query.from = eye + offset
			query.to = query.from + Vector3.UP * 72.0
			if not space.intersect_ray(query).is_empty():
				_exposure_target -= 0.16


func _refresh_water(eye: Vector3) -> void:
	if not Engine.is_editor_hint() and not _found_scene and get_tree().current_scene:
		_found_scene = true
		var terrains := get_tree().current_scene.find_children("*", "CrimsonTerrain", true, false)
		if not terrains.is_empty():
			_terrain = terrains[0] as Node3D
	_water_y = NO_WATER
	if not is_instance_valid(_terrain) or not _terrain.get("water_enabled"):
		return
	var authored := _terrain.to_local(eye)
	var streaming := _terrain.get_parent()
	if streaming and streaming.has_method("get_origin_offset"):
		var origin: Vector3 = streaming.call("get_origin_offset")
		authored += origin
	var extent := Vector2(_terrain.get("cell_count")) * float(_terrain.get("cell_size"))
	if Rect2(Vector2.ZERO, extent).has_point(Vector2(authored.x, authored.z)):
		_water_y = _terrain.to_global(Vector3.UP * float(_terrain.get("water_level"))).y


func _process(delta: float) -> void:
	var camera := _camera()
	if not camera or not _has_precipitation():
		_stop_emission()
		return
	var camera_transform := camera.get_camera_transform()
	var eye := camera_transform.origin
	var camera_cut := _last_eye.is_finite() and eye.distance_squared_to(_last_eye) > 900.0
	if camera_cut:
		_field_shift += eye - _last_eye
	_last_eye = eye
	_uniform_time -= delta
	var refresh := camera_cut or _uniform_time <= 0.0
	if refresh:
		_uniform_time = 0.08
	var capture := _capture_transform(eye)
	var move_capture := not _height_field.visible or not _height_field.global_transform.is_equal_approx(capture)
	_capture_time -= delta
	if move_capture:
		_height_field.global_transform = capture
		_height_field.show()
		_capture_time = 1.5
	elif _capture_time <= 0.0:
		# Streaming and opening doors can change geometry under a stationary camera.
		RenderingServer.particles_collision_height_field_update(_height_field.get_base())
		_capture_time = 1.5
	refresh = refresh or move_capture
	var irradiance := _particle_irradiance() if refresh else Vector3.ZERO
	for field in _emitters.size():
		var intensity := _weights[field]
		if _native_fields and field >= Field.SNOW and field < Field.LOFTED_SNOW:
			intensity = 0.0
		if field >= Field.LOFTED_SNOW:
			# Camera-attached snow stays outside roofs and disappears below water.
			intensity *= _exposure if eye.y >= _water_y else 0.0
		_update_emitter(field, intensity, camera_transform, refresh, irradiance)
	for field in _source_emitters.size():
		var intensity := 0.0
		if _native_fields:
			match field:
				BLACKREACH_MOTE_FIELD:
					intensity = _mote_weight
				LIGHT_SNOW_SOURCE_FIELD:
					intensity = _light_snow_weight
				SOLSTHEIM_ASH_FIELD:
					intensity = _ash_weight
				SOVNGARDE_STARDUST_FIELD:
					intensity = _stardust_weight
				BLUE_PALACE_DUST_FIELD:
					intensity = _room_dust_weight
				MAGIC_STORM_RAIN_FIELD:
					intensity = _magic_storm_rain_weight
				BLOWING_GRASS_FIELD:
					intensity = _blowing_grass_weight
				_:
					intensity = _weights[field]
		_update_source_emitter(field, intensity, eye, delta, refresh, irradiance)


func _update_source_emitter(field: int, intensity: float, eye: Vector3, delta: float,
		refresh: bool, irradiance: Vector3) -> void:
	var emitter := _source_emitters[field]
	if intensity <= 0.0:
		if emitter.emitting:
			emitter.emitting = false
			emitter.hide()
		return
	var profile: Dictionary = SPGD_PROFILES[field]
	var box := float(profile.box) / REFERENCE_UNITS_PER_METRE
	var air := _wind * SPGD_WIND_SCALE
	var velocity := Vector3(air.x, -float(profile.gravity) / REFERENCE_UNITS_PER_METRE, air.y)
	_source_phases[field] = (_source_phases[field] + velocity * delta).posmod(box)
	_source_angles[field] = fposmod(_source_angles[field] + deg_to_rad(float(profile.rotation)) * delta, TAU)
	emitter.global_position = eye
	emitter.amount_ratio = intensity
	var motion := emitter.process_material as ShaderMaterial
	var phase := (_source_phases[field] - (eye - _field_shift) + Vector3.ONE * (box * 0.5)).posmod(box)
	motion.set_shader_parameter(&"field_phase", phase)
	motion.set_shader_parameter(&"field_velocity", velocity)
	motion.set_shader_parameter(&"field_angle", _source_angles[field])
	motion.set_shader_parameter(&"water_height", _water_y)
	var lit_surface := field not in [BLACKREACH_MOTE_FIELD, SOLSTHEIM_ASH_FIELD, SOVNGARDE_STARDUST_FIELD, BLUE_PALACE_DUST_FIELD, BLOWING_GRASS_FIELD]
	if lit_surface and (refresh or not emitter.emitting):
		var surface := emitter.draw_pass_1.surface_get_material(0) as ShaderMaterial
		surface.set_shader_parameter(&"sky_irradiance", irradiance if refresh else _particle_irradiance())
		surface.set_shader_parameter(&"outdoor_exposure", _exposure)
		_set_flash_uniforms(surface)
		if field < Field.SNOW or field == MAGIC_STORM_RAIN_FIELD:
			surface.set_shader_parameter(&"daylight", _daylight)
	if not emitter.emitting:
		emitter.show()
		emitter.restart()
		emitter.emitting = true


func _capture_transform(eye: Vector3) -> Transform3D:
	# Upstream depth sees the windward side of roofs. Both phases can share a
	# single capture through a transition, aligned with the denser falling field.
	var magic_rain_load := 3.0 * _magic_storm_rain_weight
	var rain_load := _weights[Field.RAIN] + 2.0 * _weights[Field.STORM_RAIN] + magic_rain_load
	var snow_load := 3.0 * _weights[Field.SNOW] + 6.0 * _weights[Field.STORM_SNOW] + _light_snow_weight
	var drift_per_fall := _wind * (0.045 if rain_load >= snow_load else 0.22)
	if _native_fields:
		var snow_gravity := lerpf(100.0, float(SPGD_PROFILES[LIGHT_SNOW_SOURCE_FIELD].gravity),
				_light_snow_weight / maxf(snow_load, DRY))
		var rain_gravity := lerpf(675.0, float(SPGD_PROFILES[MAGIC_STORM_RAIN_FIELD].gravity),
				magic_rain_load / maxf(rain_load, DRY))
		var gravity := rain_gravity if rain_load >= snow_load else snow_gravity
		if maxf(_ash_weight, _room_dust_weight) > maxf(rain_load, snow_load):
			var ambient_field := BLUE_PALACE_DUST_FIELD if _room_dust_weight > _ash_weight else SOLSTHEIM_ASH_FIELD
			gravity = float(SPGD_PROFILES[ambient_field].gravity)
		drift_per_fall = _wind * SPGD_WIND_SCALE / (gravity / REFERENCE_UNITS_PER_METRE)
	# Quantize the slant so gusts don't regenerate the depth texture each frame.
	drift_per_fall = drift_per_fall.limit_length(0.87).snapped(Vector2(0.125, 0.125))
	var upstream := Vector3(-drift_per_fall.x, 1.0, -drift_per_fall.y).normalized()
	var basis := Basis(Quaternion(Vector3.UP, upstream))
	return Transform3D(basis, eye.snapped(OCCLUSION_CELL) + upstream * 36.0)


func _has_precipitation() -> bool:
	if _magic_storm_rain_weight > 0.0 or _blowing_grass_weight > 0.0:
		return true
	if _mote_weight > 0.0 or _light_snow_weight > 0.0 or _ash_weight > 0.0 or _stardust_weight > 0.0 or _room_dust_weight > 0.0:
		return true
	for weight in _weights:
		if weight > 0.0:
			return true
	return false


func _stop_emission() -> void:
	if is_instance_valid(_height_field) and _height_field.visible:
		for emitter: GPUParticles3D in _emitters + _source_emitters:
			emitter.emitting = false
			emitter.hide()
		_height_field.hide()
	_last_eye = Vector3.INF


func _exit_tree() -> void:
	_stop_emission()
	_editor_camera = null
	_editor_environment = null
	_terrain = null
	_found_scene = false


func _update_emitter(field: int, intensity: float, camera_transform: Transform3D, refresh: bool, irradiance: Vector3) -> void:
	var emitter := _emitters[field]
	if intensity <= 0.0:
		if emitter.emitting:
			emitter.emitting = false
			emitter.hide()
		return
	emitter.global_transform = camera_transform if field >= Field.LOFTED_SNOW else Transform3D(Basis.IDENTITY, camera_transform.origin)
	emitter.amount_ratio = intensity
	if refresh or not emitter.emitting:
		_update_materials(field, emitter, intensity, irradiance if refresh else _particle_irradiance())
	if not emitter.emitting:
		emitter.show()
		emitter.emitting = true


func _update_materials(field: int, emitter: GPUParticles3D, intensity: float, irradiance: Vector3) -> void:
	var motion := emitter.process_material as ShaderMaterial
	motion.set_shader_parameter(&"wind", _wind)
	motion.set_shader_parameter(&"field_shift", _field_shift)
	motion.set_shader_parameter(&"water_height", _water_y)
	var surface := emitter.draw_pass_1.surface_get_material(0) as ShaderMaterial
	surface.set_shader_parameter(&"sky_irradiance", irradiance)
	surface.set_shader_parameter(&"outdoor_exposure", _exposure)
	_set_flash_uniforms(surface)
	if field < Field.SNOW:
		motion.set_shader_parameter(&"collision_basis", _height_field.global_basis)
		motion.set_shader_parameter(&"contacts_only", _native_fields)
		surface.set_shader_parameter(&"daylight", _daylight)
	if field >= Field.LOFTED_SNOW:
		surface.set_shader_parameter(&"intensity", intensity)


func _particle_irradiance() -> Vector3:
	var sky_tint := Vector3(0.84, 0.91, 1.0)
	var environment := _editor_environment if Engine.is_editor_hint() else get_world_3d().environment
	if environment:
		var sky_color := environment.ambient_light_color.srgb_to_linear()
		var peak := maxf(sky_color.r, maxf(sky_color.g, sky_color.b))
		if peak > 0.001:
			sky_tint = sky_tint.lerp(Vector3(sky_color.r, sky_color.g, sky_color.b) / peak, 0.58)
	var irradiance := Vector3(0.007, 0.010, 0.014).lerp(sky_tint, _daylight)
	irradiance += _night_irradiance
	return irradiance * Vector3(_effect_tint.r, _effect_tint.g, _effect_tint.b)
