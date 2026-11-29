@tool
extends RefCounted
## Samples adjacent time keys in linear light, then mixes the active weather palettes.
const OpticsBlend := preload("res://world/environment/weather/optics_blend.gd")
const WeatherPostprocess := preload("res://world/environment/weather/weather_postprocess.gd")
const SkyMaterial := preload("res://world/environment/weather/northern_sky.tres")
# The exterior color clock extends the first/last climate limits by half an hour.
const COLOR_HOURS := [0.0, 5.0, 7.5, 10.0, 16.0, 18.5, 21.0, 24.0]
const PHASES := [0, 0, 1, 2, 2, 3, 0, 0]
const DAY_LEVEL := [0.0, 0.42, 1.0, 0.42]
# Stars fade through the night half of the climate color windows.
const STAR_CLOCK_ALPHA := [1.0, 0.0, 0.0, 0.0]
const STAR_ROTATION_DAYS := 1.0027
const DEFAULT_SOLAR_HORIZON := Vector2(7.5, 18.5)
# The active exterior settings come from the loaded game records.
const DEFAULT_SUN_WINDOW := Vector4(7.5, 8.0, 18.0, 18.5)
const SUN_X_EXTREME := 400.0
const SUN_NORTH_OFFSET := 40.0
const SUN_LIGHT_HEIGHT := 150.0
const SUN_LIGHT_X_SCALE := 200.0 / SUN_X_EXTREME
const DEFAULT_PHASE_DAYS := 3.0
const MOON_INITIAL_ANGLE := 90.0
const MOON_DEGREES_PER_HOUR := Vector2(15.0, 18.0)
const MOON_ORBIT_OFFSETS := Vector2(35.0, 50.0)
const MOON_FADE_LIMITS := Vector2(20.0, 35.0)
const MOON_SHADOW_EARLY_FADE := 0.5
const SOLAR_LATITUDE := 0.61
const AURORA_FADE_IN := Vector2(19.5, 20.0)
const AURORA_FADE_OUT := Vector2(5.0, 5.5)
const AURORA_RIBBON_PERIOD := 183.33334
# Renderer +X, -X, +Y, -Y, +Z, -Z. The stored faces light the opposite
# normal and the source world converts from (x, y, z) to (x, z, -y).
const AMBIENT_NORMAL_TRACKS := ["ambient_x_neg", "ambient_x_pos", "ambient_z_neg",
		"ambient_z_pos", "ambient_y_pos", "ambient_y_neg"]

var sky: ShaderMaterial
var environment: Environment
var camera_attributes: CameraAttributes
var postprocess: WeatherPostprocess
var sun: DirectionalLight3D
var moon: DirectionalLight3D
var terrain: CrimsonTerrain
var night := 0.0
var daylight := 1.0
var dry_daylight := 0.0
var atmospheric_depth := 1.0
var daylight_grade_balance := 0.38
var cloud_cover_bias := 0.0
var phase_sample := Vector3.ZERO
var effect_tint := Color.WHITE
var night_skylight := Color.BLACK
var optics := OpticsBlend.new()
var optical_state: Dictionary
var _ambient_energy := 0.0
var _ambient_color := Color.BLACK
var _ambient_directions := PackedColorArray()
var rain_airlight := Color.BLACK
var rain_sky_light := Color.BLACK
var _flash_color := Color.WHITE
var _source_flash_active := false
var _solar_color := Color.BLACK
var _solar_direction := Vector3.UP
var _solar_energy := 0.0
var _night_orbit_height := 1.0
var _climate: Resource
var _celestial_state: Dictionary = {}
var _soul_cairn_active := false
var _sovngarde_active := false
var _apocrypha_active := false
var _eclipse_active := false
var _grotto_blood_moon_weight := 0.0


func _init(world: WorldEnvironment, sunlight: DirectionalLight3D, moonlight: DirectionalLight3D, ground: CrimsonTerrain, viewport: Viewport = null, scattering_parent: Node = null) -> void:
	sun = sunlight
	moon = moonlight
	terrain = ground
	sun.sky_mode = DirectionalLight3D.SKY_MODE_LIGHT_ONLY
	moon.sky_mode = DirectionalLight3D.SKY_MODE_LIGHT_ONLY
	refresh_environment(world, world.environment, viewport, scattering_parent)


func refresh_environment(world: WorldEnvironment, authored_environment: Environment, viewport: Viewport = null, scattering_parent: Node = null) -> void:
	if postprocess:
		postprocess.dispose()
	environment = authored_environment.duplicate() if authored_environment else Environment.new()
	var dome: Sky = environment.sky.duplicate() if environment.sky else Sky.new()
	var source := sky_source(dome)
	sky = source.duplicate()
	_soul_cairn_active = false
	_sovngarde_active = false
	_apocrypha_active = false
	_eclipse_active = false
	_grotto_blood_moon_weight = 0.0
	if source != dome.sky_material:
		dome.radiance_size = Sky.RADIANCE_SIZE_64
		dome.process_mode = Sky.PROCESS_MODE_INCREMENTAL
	dome.sky_material = sky
	environment.sky = dome
	environment.background_mode = Environment.BG_SKY
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_sky_contribution = 0.0
	environment.fog_enabled = true
	environment.fog_mode = Environment.FOG_MODE_OUTDOOR
	if ClassDB.class_has_integer_constant(&"Environment", &"FOG_MODE_OUTDOOR_AXIAL"):
		environment.fog_mode = ClassDB.class_get_integer_constant(
				&"Environment", &"FOG_MODE_OUTDOOR_AXIAL") as Environment.FogMode
	environment.fog_depth_begin = 0.0
	environment.fog_light_energy = 1.0
	world.environment = environment
	var streaming := terrain.get_parent() as StreamingWorld if is_instance_valid(terrain) else null
	var built_in_sky := source.shader == SkyMaterial.shader
	postprocess = WeatherPostprocess.new(world, environment, viewport, scattering_parent, streaming, built_in_sky)
	if built_in_sky:
		sky.set_shader_parameter(&"source_weather_grade", postprocess.uses_source_pipeline())
	camera_attributes = world.camera_attributes


## A custom sky can use as many weather uniforms as it needs. The built-in material
## also supplies the weather sky when an Environment starts with a stock physical sky.
static func sky_source(dome: Sky) -> ShaderMaterial:
	var material := dome.sky_material as ShaderMaterial if dome else null
	if not material or not material.shader or material.shader.get_mode() != Shader.MODE_SKY:
		return SkyMaterial
	if material.shader == SkyMaterial.shader:
		return material
	for field: Dictionary in material.shader.get_shader_uniform_list():
		if field.name in [&"solar_direction", &"layer_opacity", &"cloud_feature_size", &"scud_wind_offset", &"cloud_layer_art",
				&"overcast_texture", &"scud_texture", &"fair_texture", &"cirrus_texture", &"horizon_texture", &"snow_ceiling_texture"]:
			return material
	return SkyMaterial


func _vector(color: Color) -> Vector3:
	return Vector3(color.r, color.g, color.b)


func sync_sky_fog() -> void:
	var energy := environment.fog_light_energy
	var near_air := environment.fog_light_color.srgb_to_linear() * energy
	var far_air := environment.fog_far_color.srgb_to_linear() * energy
	var opacity := clampf(environment.fog_density, 0.0, 1.0) if environment.fog_enabled else 0.0
	# The outdoor renderer interpolates the two air colors by the fog opacity.
	# Send the same incident radiance before the sky and terrain are graded.
	sky.set_shader_parameter(&"sky_near_fog", _vector(near_air))
	sky.set_shader_parameter(&"sky_horizon_fog", _vector(far_air))
	var framebuffer_gain := postprocess.outdoor_framebuffer_gain()
	sky.set_shader_parameter(&"source_sky_fog_far", _vector(far_air * framebuffer_gain))
	var distant_air := near_air.lerp(far_air, opacity) * framebuffer_gain
	sky.set_shader_parameter(&"sky_distant_fog", _vector(distant_air))
	sky.set_shader_parameter(&"sky_distant_fog_opacity", opacity)


func _set_ambient_directions(color_change: Color = Color.BLACK) -> void:
	var colors := PackedColorArray()
	for color: Color in _ambient_directions:
		var radiance := color + color_change
		radiance = Color(maxf(radiance.r, 0.0), maxf(radiance.g, 0.0), maxf(radiance.b, 0.0))
		colors.append(radiance.linear_to_srgb())
	environment.ambient_light_directional_colors = colors


func configure_climate(climate: Resource) -> void:
	_climate = climate


func set_celestial_state(state: Dictionary) -> void:
	_celestial_state = state.duplicate()


# The two emissive pulse channels have their own real-time loops. Tangents
# on the second set of keys are zero, so that track eases each segment.
static func _soul_cairn_pulse(seconds: float, period: float, keys: Vector4, eased: bool) -> float:
	var time := fposmod(seconds, period)
	if time < keys.x:
		return 0.0
	if time < keys.y:
		time = inverse_lerp(keys.x, keys.y, time)
		return smoothstep(0.0, 1.0, time) if eased else time
	if time < keys.z:
		time = inverse_lerp(keys.y, keys.z, time)
		return 1.0 - (smoothstep(0.0, 1.0, time) if eased else time)
	if time < keys.w:
		time = inverse_lerp(keys.z, keys.w, time)
		return 3.0 * (smoothstep(0.0, 1.0, time) if eased else time)
	time = inverse_lerp(keys.w, period, time)
	return 3.0 * (1.0 - (smoothstep(0.0, 1.0, time) if eased else time))


func set_soul_cairn_sky(weight: float, seconds: float) -> void:
	if weight <= 0.0:
		if _soul_cairn_active:
			sky.set_shader_parameter(&"soul_cairn_motion", Vector4.ZERO)
			sky.set_shader_parameter(&"soul_cairn_pulses", Vector2.ZERO)
			_soul_cairn_active = false
		return
	_soul_cairn_active = true
	sky.set_shader_parameter(&"soul_cairn_motion", Vector4(
			clampf(weight, 0.0, 1.0), fposmod(seconds, 800.0) * (TAU / 800.0),
			fposmod(seconds / (200.0 / 3.0), 1.0), fposmod(seconds / 100.0, 1.0)))
	sky.set_shader_parameter(&"soul_cairn_layers", Vector4(
			fposmod(seconds / 200.0, 1.0), fposmod(seconds / 80.0, 1.0),
			fposmod(seconds / (400.0 / 3.0), 1.0), fposmod(seconds / 166.7, 1.0)))
	sky.set_shader_parameter(&"soul_cairn_pulses", Vector2(
			_soul_cairn_pulse(seconds, 33.8333358765, Vector4(33.16666794, 33.26666641, 33.40000153, 33.5), false),
			_soul_cairn_pulse(seconds, 20.5, Vector4(19.83333397, 19.93333244, 20.03333473, 20.16666794), true)))


# The native quadratic tracks hold zero derivative at each turning point.
static func _eased_model_cycle(seconds: float, period: float, middle: float, first_value: float, middle_value: float) -> float:
	var time := fposmod(seconds, period)
	var envelope := smoothstep(0.0, middle, time) * (1.0 - smoothstep(middle, period, time))
	return lerpf(first_value, middle_value, envelope)


func set_sovngarde_sky(weight: float, seconds: float) -> void:
	if weight <= 0.0:
		if _sovngarde_active:
			sky.set_shader_parameter(&"sovngarde_motion", Vector4.ZERO)
			_sovngarde_active = false
		return
	_sovngarde_active = true
	sky.set_shader_parameter(&"sovngarde_motion", Vector4(
			clampf(weight, 0.0, 1.0), fposmod(seconds / 800.0, 1.0),
			-fposmod(seconds / 400.0, 1.0), fposmod(seconds / 200.0, 1.0)))
	sky.set_shader_parameter(&"sovngarde_sun_tracks", Vector4(
			-fposmod(seconds / 50.0, 1.0), fposmod(seconds / 100.0, 1.0),
			_eased_model_cycle(seconds, 100.0 / 3.0, 499.0 / 30.0, 1.0, 0.94),
			fposmod(seconds / 80.0, 1.0)))
	var stars := _eased_model_cycle(seconds, 40.0 / 3.0, 199.0 / 30.0, 0.0, 1.0)
	sky.set_shader_parameter(&"sovngarde_nebula_tracks", Vector4(
			lerpf(2.5, 1.0, stars), lerpf(1.0, 2.25, stars),
			_eased_model_cycle(seconds, 50.0 / 3.0, 249.0 / 30.0, 0.7, 0.6),
			fposmod(seconds / (400.0 / 3.0), 1.0)))


func set_apocrypha_sky(weight: float, seconds: float) -> void:
	if weight <= 0.0:
		if _apocrypha_active:
			sky.set_shader_parameter(&"apocrypha_motion", Vector4.ZERO)
			_apocrypha_active = false
		return
	_apocrypha_active = true
	sky.set_shader_parameter(&"apocrypha_motion", Vector4(
			clampf(weight, 0.0, 1.0), -fposmod(seconds / 400.0, 1.0),
			fposmod(seconds / 200.0, 1.0), fposmod(seconds / (200.0 / 3.0), 1.0)))


func set_eclipse_sky(weight: float, seconds: float) -> void:
	if weight <= 0.0:
		if _eclipse_active:
			sky.set_shader_parameter(&"eclipse_motion", Vector4.ZERO)
			_eclipse_active = false
		return
	_eclipse_active = true
	sky.set_shader_parameter(&"eclipse_motion", Vector4(
			clampf(weight, 0.0, 1.0), fposmod(seconds / (700.0 / 3.0), 1.0),
			-fposmod(seconds / 100.0, 1.0),
			_eased_model_cycle(seconds, 80.0 / 3.0, 40.0 / 3.0, 1.0, 0.5)))
	sky.set_shader_parameter(&"eclipse_uv_tracks", Vector4(
			fposmod(seconds / (500.0 / 3.0), 1.0), fposmod(seconds / 100.0, 1.0),
			fposmod(seconds / (140.0 / 3.0), 1.0), fposmod(seconds / (170.0 / 3.0), 1.0)))
	sky.set_shader_parameter(&"eclipse_haze_tracks", Vector4(
			fposmod(seconds / 806.033325, 1.0), -fposmod(seconds / 50.0, 1.0),
			fposmod(seconds / 90.0, 1.0),
			clampf(_eased_model_cycle(seconds, 100.0 / 3.0, 499.0 / 30.0, 1.009, 0.989), 0.0, 1.0)))


func set_grotto_blood_moon(weight: float) -> void:
	weight = clampf(weight, 0.0, 1.0)
	if weight != _grotto_blood_moon_weight:
		_grotto_blood_moon_weight = weight
		sky.set_shader_parameter(&"grotto_blood_moon_weight", weight)


## Aurora has its own hour-based envelope. The evening and morning ramps meet
## at full strength across midnight, independently of solar altitude.
static func aurora_clock_weight(hour: float) -> float:
	var local_hour := fposmod(hour, 24.0)
	var evening := clampf(inverse_lerp(AURORA_FADE_IN.x, AURORA_FADE_IN.y, local_hour), 0.0, 1.0)
	var morning := clampf(inverse_lerp(AURORA_FADE_OUT.y, AURORA_FADE_OUT.x, local_hour), 0.0, 1.0)
	return maxf(evening, morning)


func get_solar_direction(hour: float) -> Vector3:
	return _sun_disc_direction(_sample_sun_clock(hour).x)


func get_solar_visibility(hour: float) -> float:
	return _sample_sun_clock(hour).y


## Sun disc position along the east-west lane and the independent disc fade.
func _sample_sun_clock(hour: float) -> Vector2:
	var window := DEFAULT_SUN_WINDOW
	if _climate and _climate.has_method(&"sun_visibility_window"):
		window = _climate.call(&"sun_visibility_window")
	var since_rise := fposmod(hour - window.x, 24.0)
	var visible_span := window.w - window.x
	if since_rise >= visible_span:
		return Vector2(lerpf(-SUN_X_EXTREME, SUN_X_EXTREME,
				(since_rise - visible_span) / (24.0 - visible_span)), 0.0)
	var fade_span := window.y - window.x
	var opacity := 1.0
	if fade_span > 0.0:
		opacity = minf(1.0, minf(since_rise, visible_span - since_rise) / fade_span)
	return Vector2(lerpf(SUN_X_EXTREME, -SUN_X_EXTREME, since_rise / visible_span), opacity)


func _sun_disc_direction(lane: float) -> Vector3:
	return Vector3(lane, SUN_X_EXTREME - absf(lane), -SUN_NORTH_OFFSET).normalized()


func _sun_light_direction(lane: float) -> Vector3:
	return Vector3(lane * SUN_LIGHT_X_SCALE, SUN_LIGHT_HEIGHT,
			-SUN_NORTH_OFFSET * SUN_LIGHT_X_SCALE).normalized()


func _configured_solar_horizon() -> Vector2:
	if _climate and _climate.has_method(&"solar_horizon"):
		return _climate.call(&"solar_horizon")
	return DEFAULT_SOLAR_HORIZON


func _color_phase(hour: float) -> Vector3:
	if _climate and _climate.has_method(&"phase_keys"):
		return _climate.call(&"phase_keys", hour)
	var segment := 0
	while segment < COLOR_HOURS.size() - 2 and hour >= COLOR_HOURS[segment + 1]:
		segment += 1
	var fraction := inverse_lerp(COLOR_HOURS[segment], COLOR_HOURS[segment + 1], hour)
	return Vector3(PHASES[segment], PHASES[segment + 1], fraction)


## Secondary continuous orbit for the night blend and effects that share its clock.
func _night_reference_orbit(hour: float, horizon: Vector2) -> Vector3:
	var day_hours := clampf(fposmod(horizon.y - horizon.x, 24.0), 0.25, 23.75)
	var transit := horizon.x + day_hours * 0.5
	var declination := atan(-cos(day_hours * PI / 24.0) / tan(SOLAR_LATITUDE))
	var hour_angle := (hour - transit) * TAU / 24.0
	var latitude_cos := cos(SOLAR_LATITUDE)
	var latitude_sin := sin(SOLAR_LATITUDE)
	var declination_cos := cos(declination)
	var declination_sin := sin(declination)
	return Vector3(-declination_cos * sin(hour_angle),
			latitude_sin * declination_sin + latitude_cos * declination_cos * cos(hour_angle),
			latitude_cos * declination_sin - latitude_sin * declination_cos * cos(hour_angle))


## Each moon travels along a different circle offset from the shared orbital axis.
static func _moon_direction(angle: float, offset: float) -> Vector3:
	var orbital_angle := deg_to_rad(angle)
	var tilt := deg_to_rad(offset)
	var orbit_radius := cos(tilt)
	return Vector3(sin(tilt), sin(orbital_angle) * orbit_radius, -cos(orbital_angle) * orbit_radius)


static func _moon_orbital_visibility(angle: float) -> float:
	# The disc fades linearly at both ends of the visible half of its orbit.
	var from_edge := minf(angle, 180.0 - angle)
	return clampf(inverse_lerp(MOON_FADE_LIMITS.x, MOON_FADE_LIMITS.y, from_edge), 0.0, 1.0)


static func _moon_shadow_visibility(angle: float, star_visibility: float) -> float:
	# The star mask reaches full strength at the angle where the disc starts to appear.
	var from_edge := minf(angle, 180.0 - angle)
	var shadow := clampf(inverse_lerp(MOON_FADE_LIMITS.x - MOON_SHADOW_EARLY_FADE, MOON_FADE_LIMITS.x, from_edge), 0.0, 1.0)
	return minf(shadow, star_visibility)


func _source_star_visibility(hour: float) -> float:
	var windows := Vector4(COLOR_HOURS[1], COLOR_HOURS[3], COLOR_HOURS[4], COLOR_HOURS[6])
	if _climate and _climate.has_method(&"color_windows"):
		windows = _climate.call(&"color_windows")
	windows.w = minf(windows.w, 23.99)
	var h := fposmod(hour, 24.0)
	var dawn_mid := (windows.x + windows.y) * 0.5
	var dusk_mid := (windows.z + windows.w) * 0.5
	var morning := clampf(inverse_lerp(dawn_mid, windows.x, h), 0.0, 1.0)
	var evening := clampf(inverse_lerp(dusk_mid, windows.w, h), 0.0, 1.0)
	return maxf(morning, evening)


static func _moon_phase(day: int, phase_days: float) -> float:
	# Both satellites use the same eight day buckets. The shader's phase wraps
	# from new at 0 to full at 0.5, while the day sequence begins at full.
	var phase_index := floorf(fposmod(float(day), 8.0 * phase_days) / phase_days)
	return fposmod(0.5 - phase_index / 8.0, 1.0)


func _aim(light: DirectionalLight3D, direction: Vector3) -> void:
	var up := Vector3.UP if absf(direction.y) < 0.985 else Vector3.FORWARD
	var basis := Basis.looking_at(-direction, up)
	if light.is_inside_tree():
		light.global_basis = basis
	else:
		light.basis = basis


func _aurora_weights(legacy_amount: float) -> Vector4:
	if _celestial_state.has("aurora_weights"):
		return _celestial_state.aurora_weights
	var from := int(_celestial_state.get("aurora_from", -1))
	if from < 0:
		return Vector4(legacy_amount, 0.0, 0.0, 0.0)
	var to := int(_celestial_state.get("aurora_to", from))
	var blend := clampf(float(_celestial_state.get("aurora_blend", 1.0)), 0.0, 1.0)
	var result := Vector4.ZERO
	if from >= 1 and from <= 4:
		result[from - 1] += 1.0 - blend
	if to >= 1 and to <= 4:
		result[to - 1] += blend
	return result


func sample(hour: float, day: int, weather_fraction: float, opacity_keys: Array, state: Dictionary, wind: Vector2 = Vector2.RIGHT, far_fog_filter: Color = Color.WHITE) -> void:
	hour = fposmod(hour, 24.0)
	phase_sample = _color_phase(hour)
	var a := int(phase_sample.x)
	var b := int(phase_sample.y)
	var fraction := phase_sample.z
	daylight = lerpf(DAY_LEVEL[a], DAY_LEVEL[b], fraction)
	optical_state = optics.sample(a, b, fraction, weather_fraction)
	var o := optical_state
	var source_grade := postprocess.uses_source_pipeline()
	var fog_sky_radiance_gain: Color = Color.WHITE if source_grade else o.fog_sky_radiance_gain
	var floor_strength := 1.0 if source_grade else lerpf(0.016, 0.085, daylight)
	var sky_floor := Color.WHITE * float(o.sky_scale) * floor_strength
	var zenith: Color = o.graded_zenith
	var horizon: Color = o.graded_horizon
	var lower: Color = o.graded_lower
	var key: Color = o.graded_key
	var rain_weight := float(state.get("rain_weather", 0.0))
	var storm := float(state.storminess)
	var wet_weight := clampf(maxf(rain_weight, float(state.snowiness)), 0.0, 1.0)
	var wet_scene := maxf(wet_weight, float(state.get("wet_weather", 0.0)))
	dry_daylight = smoothstep(0.34, 0.78, daylight) * (1.0 - smoothstep(0.12, 0.65, wet_scene))
	dry_daylight *= 1.0 - smoothstep(0.40, 0.76, float(state.mist))
	var rainy_storm_daylight := rain_weight * smoothstep(0.42, 0.91, storm) * smoothstep(0.32, 0.75, daylight)
	var storm_daylight := smoothstep(0.22, 0.74, daylight)
	var storm_fill := float(o.thunder_scene_weight) * storm_daylight
	sky.set_shader_parameter(&"storm_deck_daylight", storm_daylight)
	var low_cover := clampf(float(state.low_cover) + cloud_cover_bias, 0.0, 1.0)
	var high_cover := clampf(float(state.high_cover) + cloud_cover_bias, 0.0, 1.0)
	# Lower thick decks occlude substantially more direct light than high veils.
	# Use one optical transmission for surface light, cloud edges and fog scattering.
	var cloud_transmission := (1.0 - 0.43 * pow(low_cover, 1.46)) * (1.0 - 0.16 * high_cover) * (1.0 - 0.10 * wet_weight)
	var direct_transmission := lerpf(1.0, cloud_transmission, atmospheric_depth)
	var mountain_air := atmospheric_depth * smoothstep(0.31, 0.86, daylight) * (1.0 - 0.84 * wet_weight)
	if source_grade:
		zenith = _source_color(zenith, o.authored_graded_zenith)
		horizon = _source_color(horizon, o.authored_graded_horizon)
		lower = _source_color(lower, o.authored_graded_lower)
		key = _source_color(key, o.authored_graded_key)
	else:
		# Keep the local daylight tint for the project's alternate sky materials.
		zenith = _blend_chroma(zenith, Color(0.37, 0.64, 1.0), 0.60 * mountain_air)
		lower = _blend_chroma(lower, Color(0.61, 0.79, 1.0), 0.38 * mountain_air)
		horizon = _blend_chroma(horizon, Color(0.75, 0.86, 1.0), 0.22 * mountain_air)
		key = _blend_chroma(key, Color(1.0, 0.98, 0.94), 0.35 * mountain_air)
	zenith += sky_floor
	horizon += sky_floor
	var opacity_a: Vector3 = opacity_keys[a]
	sky.set_shader_parameter(&"layer_opacity", opacity_a.lerp(opacity_keys[b], fraction))
	var solar_horizon := _configured_solar_horizon()
	var physical_sun := _night_reference_orbit(hour, solar_horizon)
	_night_orbit_height = physical_sun.y
	night = 1.0 - smoothstep(-0.26, -0.035, _night_orbit_height)
	var sun_clock := _sample_sun_clock(hour)
	var solar := _sun_disc_direction(sun_clock.x)
	var solar_light := _sun_light_direction(sun_clock.x)
	var rain_night := night * (1.0 - daylight)
	var fog := optics.scene_fog(o, daylight, rain_night, rain_weight)
	rain_airlight = fog.rain
	rain_sky_light = fog.rain_sky
	var elapsed_days := float(day) + hour / 24.0
	var phase_days := DEFAULT_PHASE_DAYS
	var moon_visibility := Vector2.ONE
	if _climate:
		var configured_phase: Variant = _climate.get(&"moon_phase_days")
		var configured_moons: Variant = _climate.get(&"moon_visibility")
		if configured_phase is float or configured_phase is int:
			phase_days = maxf(float(configured_phase), 0.25)
		if configured_moons is Vector2:
			moon_visibility = configured_moons.clamp(Vector2.ZERO, Vector2.ONE)
	# Resolve both angles from the world clock so scrubbing or loading the same
	# day gives the same positions as advancing to that point continuously.
	var phase := _moon_phase(day, phase_days)
	var elapsed_hours := float(day) * 24.0 + hour
	var lunar_angle := fposmod(MOON_INITIAL_ANGLE + MOON_DEGREES_PER_HOUR.x * elapsed_hours, 360.0)
	var second_angle := fposmod(MOON_INITIAL_ANGLE + MOON_DEGREES_PER_HOUR.y * elapsed_hours, 360.0)
	var lunar := _moon_direction(lunar_angle, MOON_ORBIT_OFFSETS.x)
	var second := _moon_direction(second_angle, MOON_ORBIT_OFFSETS.y)
	var star_visibility := _source_star_visibility(hour) if source_grade else lerpf(STAR_CLOCK_ALPHA[a], STAR_CLOCK_ALPHA[b], fraction)
	var moon_shadow := moon_visibility * Vector2(_moon_shadow_visibility(lunar_angle, star_visibility),
			_moon_shadow_visibility(second_angle, star_visibility))
	moon_visibility *= Vector2(_moon_orbital_visibility(lunar_angle), _moon_orbital_visibility(second_angle))
	var moon_brightness := 0.5 - 0.5 * cos(phase * TAU)
	var visible_moon := moon_visibility.x * moon_brightness
	var visible_secondary := moon_visibility.y * moon_brightness
	var reflected_moonlight := visible_moon + 0.32 * visible_secondary
	var lunar_key := lunar
	if reflected_moonlight > 0.0001:
		var weighted_direction := lunar * visible_moon + second * visible_secondary * 0.32
		if weighted_direction.length_squared() > 0.0001:
			lunar_key = weighted_direction.normalized()
	night_skylight = horizon * (night * (1.0 - daylight) * (0.50 + 2.0 * reflected_moonlight))
	var cloud_lit: Color = key.lerp(horizon, 0.12 + storm * 0.34) * lerpf(0.065, 1.70 - 0.43 * storm, daylight)
	cloud_lit *= lerpf(0.67, 1.0, direct_transmission)
	cloud_lit += night_skylight
	var cloud_shade: Color = zenith.lerp(horizon, 0.52) * lerpf(0.40, 0.68 - storm * 0.37, daylight)
	var cloud_key := solar_light.lerp(lunar_key, night * clampf(reflected_moonlight * 4.0, 0.0, 1.0))
	if cloud_key.length_squared() > 0.0001:
		cloud_key = cloud_key.normalized()
	else:
		cloud_key = solar_light
	var always_aurora: Vector4 = _celestial_state.get("aurora_always_active_weights", Vector4.ZERO)
	var aurora_weights := _aurora_weights(state.aurora) * aurora_clock_weight(hour) + always_aurora
	var sky_style := Vector3(float(_celestial_state.get("sky_style_from", 0)),
			float(_celestial_state.get("sky_style_to", 0)), float(_celestial_state.get("sky_style_blend", 1.0)))
	var animation_seconds := float(_celestial_state.get("animation_seconds", elapsed_days * 650.0))
	if aurora_weights.length_squared() <= 0.000001 and sky_style.x + sky_style.y < 0.5:
		animation_seconds = 0.0
	sky.set_shader_parameter(&"zenith_color", _vector(zenith * fog_sky_radiance_gain))
	sky.set_shader_parameter(&"horizon_color", _vector(horizon * fog_sky_radiance_gain))
	sky.set_shader_parameter(&"sky_lower_color", _vector((lower + sky_floor) * fog_sky_radiance_gain))
	sky.set_shader_parameter(&"source_sky_palette_floor", sky_floor.r if source_grade else 0.0)
	var air_transfer := 0.0 if source_grade else minf(optics.authored_color_strength / 0.65, 1.0)
	sky.set_shader_parameter(&"horizon_air_offset", o.horizon_air_offset * air_transfer)
	sky.set_shader_parameter(&"lower_air_offset", o.lower_air_offset * air_transfer)
	sky.set_shader_parameter(&"upper_air_offset", o.upper_air_offset * air_transfer)
	if source_grade:
		sky.set_shader_parameter(&"record_sky_scale", float(o.sky_scale))
		sky.set_shader_parameter(&"sun_disc_color", _vector(_source_color(o.sun, o.authored_sun)))
		sky.set_shader_parameter(&"sun_glare_color", _vector(_source_color(o.sun_glare, o.authored_sun_glare)))
	else:
		sky.set_shader_parameter(&"sun_disc_color", _vector(o.sun) * 36.0)
		sky.set_shader_parameter(&"sun_glare_color", _vector(o.sun_glare) * 4.0)
	sky.set_shader_parameter(&"glare_amount", o.sun_glare_intensity)
	var disc_enabled: bool = _climate == null or _climate.get(&"sun_disc_enabled") != false
	var glare_enabled: bool = _climate == null or _climate.get(&"sun_glare_enabled") != false
	sky.set_shader_parameter(&"sun_disc_visibility", sun_clock.y if disc_enabled else 0.0)
	sky.set_shader_parameter(&"sun_glare_visibility", sun_clock.y if glare_enabled else 0.0)
	sky.set_shader_parameter(&"sun_occlusion_visibility",
			clampf(float(_celestial_state.get("sun_occlusion_visibility", 1.0)), 0.0, 1.0))
	sky.set_shader_parameter(&"sun_cloud_light", _vector(key * fog_sky_radiance_gain) * (0.42 + 0.58 * state.sun_strength * direct_transmission)
			* smoothstep(-0.16, 0.25, _night_orbit_height))
	var winter := optics.winter_optics(o, daylight)
	sky.set_shader_parameter(&"winter_record_optics", not winter.is_empty())
	if not winter.is_empty():
		var winter_floor := Color.WHITE * float(winter.sky_scale) * lerpf(0.016, 0.085, daylight)
		sky.set_shader_parameter(&"winter_air_horizon", _vector(winter.horizon + winter_floor))
		sky.set_shader_parameter(&"winter_air_lower", _vector(winter.lower + winter_floor))
		sky.set_shader_parameter(&"winter_air_zenith", _vector(winter.zenith + winter_floor))
		var winter_fog: Color = (winter.far_fog.linear_to_srgb() * far_fog_filter).srgb_to_linear()
		sky.set_shader_parameter(&"winter_air_fog", _vector(winter_fog))
		var winter_sun := _vector(winter.key) * (0.42 + 0.58 * float(winter.sun_strength))
		sky.set_shader_parameter(&"winter_air_sun", winter_sun * smoothstep(-0.16, 0.25, _night_orbit_height))
	sky.set_shader_parameter(&"cloud_key_direction", cloud_key)
	var moon_glare: Color = _source_color(o.moon_glare, o.authored_moon_glare) if source_grade else o.moon_glare
	var star_tint: Color = _source_color(o.stars, o.authored_stars) if source_grade else o.stars
	sky.set_shader_parameter(&"moon_glare_color", _vector(moon_glare))
	sky.set_shader_parameter(&"star_tint", _vector(star_tint))
	sky.set_shader_parameter(&"star_clock_alpha", star_visibility)
	sky.set_shader_parameter(&"sky_static_tint", _vector(o.sky_statics_tint))
	sky.set_shader_parameter(&"lower_cloud_tint", _vector(o.cloud_low_tint))
	sky.set_shader_parameter(&"fill_cloud_opacity", o.cloud_fill_opacity)
	sky.set_shader_parameter(&"broad_cloud_tint", _vector(o.cloud_broad_tint))
	sky.set_shader_parameter(&"broad_cloud_opacity", o.cloud_broad_opacity)
	sky.set_shader_parameter(&"upper_cloud_tint", _vector(o.cloud_high_tint))
	sky.set_shader_parameter(&"bank_cloud_tint", _vector(o.cloud_bank_tint))
	sky.set_shader_parameter(&"distant_bank_tint", _vector(o.distant_bank_tint))
	sky.set_shader_parameter(&"fill_cloud_tint", _vector(o.cloud_fill_tint))
	sky.set_shader_parameter(&"volume_scattering_strength", float(o.volume_intensity) * float(o.volume_phase_contribution))
	sky.set_shader_parameter(&"volume_scattering_g", o.volume_scattering)
	sky.set_shader_parameter(&"sun_color", _vector(key) * (0.42 + 0.58 * state.sun_strength))
	sky.set_shader_parameter(&"cloud_lit_color", _vector(cloud_lit * fog_sky_radiance_gain))
	sky.set_shader_parameter(&"cloud_shade_color", _vector(cloud_shade * fog_sky_radiance_gain))
	sky.set_shader_parameter(&"solar_direction", solar)
	sky.set_shader_parameter(&"lunar_light_direction", physical_sun.slerp(solar, sun_clock.y))
	sky.set_shader_parameter(&"moon_direction", lunar)
	sky.set_shader_parameter(&"secondary_moon_direction", second)
	sky.set_shader_parameter(&"moon_phase", phase)
	sky.set_shader_parameter(&"secondary_moon_phase", phase)
	sky.set_shader_parameter(&"moon_visibility", moon_visibility)
	sky.set_shader_parameter(&"moon_shadow_visibility", moon_shadow)
	var star_rotation := fposmod(elapsed_days, STAR_ROTATION_DAYS) * (TAU / STAR_ROTATION_DAYS) if source_grade \
			else fposmod(elapsed_days * TAU * 1.00274, TAU)
	sky.set_shader_parameter(&"star_rotation", star_rotation)
	sky.set_shader_parameter(&"night_amount", night)
	sky.set_shader_parameter(&"aurora_amount", clampf(aurora_weights.dot(Vector4.ONE), 0.0, 1.0))
	sky.set_shader_parameter(&"aurora_weights", aurora_weights)
	sky.set_shader_parameter(&"aurora_ribbon_phase", fposmod(animation_seconds, AURORA_RIBBON_PERIOD) / AURORA_RIBBON_PERIOD)
	sky.set_shader_parameter(&"celestial_time", fposmod(animation_seconds * TAU / 512.0, TAU))
	sky.set_shader_parameter(&"sky_style", sky_style)
	sky.set_shader_parameter(&"sky_eye_height", float(_celestial_state.get("eye_height", 0.0)))
	sky.set_shader_parameter(&"atmospheric_depth", atmospheric_depth)
	sky.set_shader_parameter(&"low_cover", low_cover)
	sky.set_shader_parameter(&"high_cover", high_cover)
	for field in [&"storminess", &"snowiness", &"mist"]:
		sky.set_shader_parameter(field, state[field])

	# The light has a separate color track and remains active even after the disc fades.
	var scene_sun := lerpf(state.sun_strength, 0.70, rain_weight) * direct_transmission
	var scene_solar_gate := smoothstep(-0.035, 0.28, _night_orbit_height)
	var twilight_phase := lerpf(float(a == 1 or a == 3), float(b == 1 or b == 3), fraction)
	var twilight_sun := 0.5 * float(o.clear_scene_weight) * smoothstep(0.72, 1.0, twilight_phase)
	var solar_energy := float(o.clear_day_sunlight_scale) if source_grade else 1.0
	var lunar_energy := 0.0
	if not source_grade:
		solar_energy = lerpf(scene_solar_gate, 1.0, twilight_sun) * scene_sun * 1.55 * float(o.sunlight_scale)
		lunar_energy = reflected_moonlight * night * (1.0 - 0.70 * daylight)
		lunar_energy *= lerpf(0.034, 0.145, state.sun_strength)
	_aim(sun, solar_light)
	_aim(moon, lunar_key)
	_solar_color = key.linear_to_srgb()
	_solar_direction = solar_light
	_solar_energy = solar_energy
	sun.light_color = _solar_color
	sun.light_energy = _solar_energy
	sun.visible = solar_energy > 0.001
	var small_moon_fraction := 0.32 * visible_secondary / maxf(0.0001, reflected_moonlight)
	var moon_light := Color("#a2c0df").lerp(Color("#8bafec"), small_moon_fraction).srgb_to_linear()
	moon.light_color = moon_light.lerp(o.moon_glare, 0.18).linear_to_srgb()
	moon.light_energy = lunar_energy
	moon.visible = lunar_energy > 0.001
	var open_sky := (1.0 - low_cover) * (1.0 - 0.35 * high_cover)
	var clear_fraction := lerpf(state.sun_strength * (1.0 - state.low_cover), scene_sun * open_sky, atmospheric_depth) * scene_solar_gate
	var grade_balance := daylight_grade_balance * dry_daylight
	if not source_grade:
		grade_balance += 0.26 * rainy_storm_daylight
	postprocess.apply(o, daylight, clear_fraction, wind, grade_balance, storm_fill)
	# Clear twilight retains scene haze and diffuse fill under the sky exposure.
	var twilight_keys := Vector2(float(a == 1), float(a == 3)).lerp(
			Vector2(float(b == 1), float(b == 3)), fraction)
	var clear_scene_weight := 0.0 if source_grade else float(o.clear_scene_weight)
	var twilight := twilight_keys * clear_scene_weight
	var dusk_weight := twilight_keys.y * twilight_keys.y * twilight_keys.y * clear_scene_weight
	var dusk_chroma := Color.BLACK
	if dusk_weight > 0.0:
		# Outdoor depth fog has no sun scattering term. Use the clear dusk
		# sunlight after the authored image-space chroma calculation.
		var encoded_key: Color = o.authored_graded_key
		var key_luminance := encoded_key.get_luminance()
		var gray := Color(key_luminance, key_luminance, key_luminance)
		var saturated := gray.lerp(encoded_key, float(o.saturation))
		var tint: Color = (o.tint_color as Color).linear_to_srgb() * key_luminance
		var graded := saturated.lerp(tint, float(o.tint_amount))
		dusk_chroma = Color(maxf(0.0, graded.r), maxf(0.0, graded.g), maxf(0.0, graded.b)).srgb_to_linear()
	var ambient: Color = horizon.lerp(key, 0.18 * daylight + 0.075 * (1.0 - daylight)).lerp(o.ambient, 0.28)
	_ambient_directions.clear()
	if source_grade:
		# The renderer computes the mean and signed differences from the six
		# weather faces directly. The scalar ambient color is independent.
		ambient = _source_color(o.ambient, o.authored_ambient)
		_ambient_energy = 1.0
		for axis in AMBIENT_NORMAL_TRACKS:
			_ambient_directions.append(_source_color(o[axis], o["record_" + axis]))
	else:
		_ambient_energy = lerpf(0.52, 0.62 + 0.24 * storm, daylight)
		var day_energy := lerpf(0.21, 0.77, daylight) * (1.0 + twilight.dot(Vector2(1.20, 1.65)))
		var diffuse_energy := _ambient_energy * day_energy
		for axis in AMBIENT_NORMAL_TRACKS:
			var lobe: Color = o[axis]
			var diffuse := ambient.lerp(lobe, 0.66) * diffuse_energy
			diffuse = _blend_chroma(diffuse, dusk_chroma, 0.50 * dusk_weight)
			diffuse = _blend_chroma(diffuse, Color(0.77, 0.87, 1.0), 0.28 * mountain_air)
			var rain_fill := lobe * lerpf(0.52, 0.87, daylight) + rain_airlight * (0.11 * rain_night)
			rain_fill *= 1.0 + 0.17 * rainy_storm_daylight + 0.30 * storm_fill
			_ambient_directions.append(diffuse.lerp(rain_fill, rain_weight))
		ambient = _blend_chroma(ambient, dusk_chroma, 0.50 * dusk_weight)
	_set_ambient_directions()
	_ambient_color = ambient.linear_to_srgb()
	environment.ambient_light_color = _ambient_color
	environment.ambient_light_energy = _ambient_energy
	var near_fog: Color
	var far_fog: Color
	if source_grade:
		# Environment decodes Color on upload. Provide the record's numeric RGB to the renderer.
		near_fog = _source_color(o.graded_fog_near, o.authored_graded_fog_near)
		far_fog = _source_color(o.graded_fog_far, o.authored_graded_fog_far)
		environment.fog_light_energy = 1.0
		postprocess.set_solar_scattering(solar_light, key, o, wind, float(_celestial_state.get("animation_seconds", 0.0)))
	else:
		near_fog = _blend_chroma(_blend_chroma(fog.near, dusk_chroma, 0.80 * dusk_weight),
				Color(0.73, 0.85, 1.0), 0.25 * mountain_air)
		far_fog = _blend_chroma(_blend_chroma(fog.far, dusk_chroma, 0.95 * dusk_weight),
				Color(0.56, 0.73, 1.0), 0.64 * mountain_air)
		environment.fog_light_energy = (1.0 + twilight.dot(Vector2(2.40, 2.00))) * (1.0 + 0.17 * storm_fill)
	environment.fog_light_color = near_fog.linear_to_srgb()
	environment.fog_far_color = far_fog.linear_to_srgb()
	effect_tint = Color.WHITE.lerp(o.effect_lighting_tint, 0.56)
	_flash_color = o.authored_lightning_color if source_grade else (o.lightning_color as Color).linear_to_srgb()
	_source_flash_active = source_grade and weather_fraction >= 1.0
	sky.set_shader_parameter(&"lightning_tint", _vector(_flash_color if source_grade else _flash_color.srgb_to_linear()))
	var fog_daylight := daylight
	if _climate and _climate.has_method(&"fog_daylight"):
		fog_daylight = float(_climate.call(&"fog_daylight", hour))
	environment.fog_depth_end = lerpf(state.fog_night, state.fog_day, fog_daylight)
	if not source_grade:
		environment.fog_depth_end *= 1.0 - 0.14 * mountain_air
	environment.fog_depth_curve = lerpf(state.power_night, state.power_day, fog_daylight)
	environment.fog_density = lerpf(state.cap_night, state.cap_day, fog_daylight)
	if terrain:
		terrain.set_water_reflection_sky(zenith, horizon, ambient * 0.42)
		var glint_color := _source_color(o.graded_key, o.authored_graded_key).srgb_to_linear()
		var glint_strength := 5.0 * float(o.sun_glare_intensity) * sun_clock.y
		terrain.set_water_solar_light(solar, glint_color * glint_strength)
		if solar_energy >= lunar_energy:
			terrain.set_water_reflection_key(solar_light, key * solar_energy)
		else:
			terrain.set_water_reflection_key(lunar_key, moon.light_color.srgb_to_linear() * lunar_energy)
		terrain.set_water_weather_tint(o.water_multiplier)
		terrain.set_water_weather_rain(state.get("water_ripple", state.rain))


func _source_color(project_linear: Color, record_rgb: Color) -> Color:
	return project_linear.linear_to_srgb().lerp(record_rgb, clampf(optics.authored_color_strength / 0.65, 0.0, 1.0))


func _blend_chroma(source: Color, chroma: Color, weight: float) -> Color:
	if weight <= 0.0 or chroma.get_luminance() <= 0.0001:
		return source
	var target := chroma * (source.get_luminance() / chroma.get_luminance())
	target.a = source.a
	return source.lerp(target, weight)


func set_lightning(amount: float, direction: Vector3, bolt: Vector3 = Vector3.ZERO) -> void:
	sky.set_shader_parameter(&"lightning_direction", direction)
	sky.set_shader_parameter(&"lightning_flash", amount)
	sky.set_shader_parameter(&"lightning_bolt", bolt)
	var flash := clampf(amount, 0.0, 1.0)
	var ambient: Color
	if postprocess.uses_source_pipeline():
		var source_flash := flash if _source_flash_active else 0.0
		ambient = _source_flash_color(_ambient_color, source_flash * 0.30)
		sun.light_color = _source_flash_color(_solar_color, source_flash)
		sun.light_energy = _solar_energy
	else:
		ambient = _flash_color_limited(_ambient_color, _flash_color, flash * 0.30)
		sun.light_color = _flash_color_limited(_solar_color, _flash_color, flash)
		sun.light_energy = maxf(_solar_energy, flash * 0.47)
		# The alternate lighting path can use the flash as a replacement light overnight.
		_aim(sun, direction if _night_orbit_height < 0.0 and flash > 0.0 else _solar_direction)
		_set_ambient_directions(ambient.srgb_to_linear() - _ambient_color.srgb_to_linear())
	environment.ambient_light_color = ambient
	sun.visible = sun.light_energy > 0.001


func _source_flash_color(encoded_base: Color, flash: float) -> Color:
	if flash <= 0.0:
		return encoded_base
	var base := encoded_base.srgb_to_linear()
	return Color(minf(base.r + flash, _flash_color.r), minf(base.g + flash, _flash_color.g),
			minf(base.b + flash, _flash_color.b)).linear_to_srgb()


func _flash_color_limited(base: Color, ceiling: Color, flash: float) -> Color:
	if flash <= 0.0:
		return base
	return Color(base.r + minf(flash, maxf(ceiling.r - base.r, 0.0)),
			base.g + minf(flash, maxf(ceiling.g - base.g, 0.0)),
			base.b + minf(flash, maxf(ceiling.b - base.b, 0.0)), base.a)

