@tool
extends RefCounted
## Maps exterior image spaces onto the scene's existing filmic response.
## The midday blizzard is the grading reference for the sky and flake materials.
const NoiseField := preload("res://world/environment/weather/cloud_field.res")
const NativeGrade := preload("native_weather_grade.gd")
const NativeFrameInputs := preload("native_weather_frame_inputs.gd")
const NativeSolarScattering := preload("native_solar_scattering.gd")
const WeatherDepthOfField := preload("res://world/environment/weather/weather_depth_of_field.gd")
const REFERENCE_TINT := Color("#d1dbe1")
const METRES_PER_UNIT := 0.0142875
const MIDDLE_GREY := 0.18
const OUTDOOR_FRAMEBUFFER_RANGE := 1.2

var weather_volume_scale := 1.0
var weather_depth_blur_scale := 1.0

const FOG_SHADER := """
shader_type fog;
uniform sampler3D field : filter_linear, repeat_enable;
uniform vec3 origin_offset;
uniform vec3 drift;
uniform float scale;
uniform float density;
uniform vec3 scatter_color;
void fog() {
	vec3 p = WORLD_POSITION + origin_offset - drift;
	float mist = textureLod(field, p * scale, 0.0).r;
	DENSITY = density * mix(0.55, 1.45, mist);
	ALBEDO = scatter_color;
}
"""

var _env: Environment
var _viewport: Viewport
var _world_env: WorldEnvironment
var _authored_camera: CameraAttributes
var _authored_compositor: Compositor
var _weather_compositor: Compositor
var _weather_dof: WeatherDepthOfField
var _native_grade: NativeGrade
var _native_frame_inputs: NativeFrameInputs
var _solar_scattering: NativeSolarScattering
var _streaming: StreamingWorld
var _solar_origin := Vector3.ZERO
var _camera: CameraAttributesPractical
var _base: Dictionary
var _levels := PackedFloat32Array()
var _radius := 7.0
var _forward := false
var _native_outdoor_framebuffer := false
var _authored_outdoor_framebuffer_range := 1.0
var _curve := Gradient.new()
var _lut := GradientTexture1D.new()
var _adjusted_lut: Texture
var _adjusted_lut_source: Array[Image] = []
var _last_tint := Vector3(INF, INF, INF)
var _volume: FogVolume
var _material := ShaderMaterial.new()
var _drift := Vector3.ZERO
var _last_tick := Time.get_ticks_msec()


func _init(world_env: WorldEnvironment, env: Environment, viewport: Viewport = null, scattering_parent: Node = null, streaming: StreamingWorld = null, use_source_pipeline: bool = false) -> void:
	_world_env = world_env
	_env = env
	_viewport = viewport if viewport else world_env.get_viewport()
	_authored_camera = world_env.camera_attributes
	_authored_compositor = world_env.compositor
	_streaming = streaming
	_forward = RenderingServer.get_current_rendering_method() == "forward_plus"
	_base = {
		"exposure": env.tonemap_exposure, "white": env.tonemap_white, "bloom": env.glow_bloom,
		"threshold": env.glow_hdr_threshold, "intensity": env.glow_intensity,
		"saturation": env.adjustment_saturation if env.adjustment_enabled else 1.0,
		"brightness": env.adjustment_brightness if env.adjustment_enabled else 1.0,
		"contrast": env.adjustment_contrast if env.adjustment_enabled else 1.0,
		"lut": env.adjustment_color_correction if env.adjustment_enabled else null,
		"volume": env.volumetric_fog_enabled, "manual_grade": env.adjustment_enabled,
	}
	# Explicit author grading keeps the Environment color correction path.
	var source_grade := use_source_pipeline and not env.adjustment_enabled
	for i in 7:
		_levels.append(env.get_glow_level(i))
	_cache_authored_lut()
	_curve.offsets = PackedFloat32Array([0.0, 0.5, 1.0])
	_lut.gradient = _curve
	_lut.width = 256
	# A physical camera or a camera-specific cutscene exposure remains under its author's control.
	if world_env.camera_attributes == null:
		_camera = CameraAttributesPractical.new()
		world_env.camera_attributes = _camera
	elif world_env.camera_attributes is CameraAttributesPractical:
		_camera = world_env.camera_attributes.duplicate()
		world_env.camera_attributes = _camera
	if _forward:
		if _camera != null:
			_weather_dof = WeatherDepthOfField.new()
			var effects: Array[CompositorEffect] = []
			if _authored_compositor != null:
				effects.assign(_authored_compositor.compositor_effects)
			if source_grade:
				_solar_scattering = NativeSolarScattering.new()
				effects.append(_solar_scattering)
			effects.append(_weather_dof)
			if source_grade:
				_native_grade = NativeGrade.new()
				_native_frame_inputs = NativeFrameInputs.new()
				_native_grade.set_frame_inputs(_native_frame_inputs)
				effects.append(_native_grade)
				NativeGrade.prepare_environment(_env, _camera)
				_native_outdoor_framebuffer = _env.has_method(&"set_outdoor_fog_framebuffer_range")
				if _native_outdoor_framebuffer:
					_authored_outdoor_framebuffer_range = float(_env.call(&"get_outdoor_fog_framebuffer_range"))
					_env.call(&"set_outdoor_fog_framebuffer_range", OUTDOOR_FRAMEBUFFER_RANGE)
			_weather_compositor = Compositor.new()
			_weather_compositor.compositor_effects = effects
			world_env.compositor = _weather_compositor
	if _forward and not uses_source_pipeline():
		var shader := Shader.new()
		shader.code = FOG_SHADER
		_material.shader = shader
		_material.set_shader_parameter(&"field", NoiseField)
		_volume = FogVolume.new()
		_volume.name = "ExteriorLightScattering"
		_volume.shape = RenderingServer.FOG_VOLUME_SHAPE_WORLD
		_volume.material = _material
		_volume.visible = false
		var host: Node = scattering_parent if scattering_parent else world_env
		host.add_child(_volume, false, Node.INTERNAL_MODE_BACK)
		if _streaming == null and host.get_parent():
			_streaming = host.get_parent().get_node_or_null("StreamingWorld") as StreamingWorld
		if not _base.volume:
			env.volumetric_fog_density = 0.0
			env.volumetric_fog_sky_affect = 0.0
			env.volumetric_fog_gi_inject = 0.0
			env.volumetric_fog_ambient_inject = 0.12
	if _streaming != null:
		_streaming.origin_shifted.connect(_set_origin)
		_set_origin(_streaming.get_origin_offset())


func dispose() -> void:
	var owns_compositor := is_instance_valid(_world_env) and _weather_compositor != null and _world_env.compositor == _weather_compositor
	if _native_outdoor_framebuffer and is_instance_valid(_env):
		var owns_range := owns_compositor or not is_instance_valid(_world_env) or _world_env.environment != _env
		var active_range := float(_env.call(&"get_outdoor_fog_framebuffer_range"))
		if owns_range and is_equal_approx(active_range, OUTDOOR_FRAMEBUFFER_RANGE):
			_env.call(&"set_outdoor_fog_framebuffer_range", _authored_outdoor_framebuffer_range)
		_native_outdoor_framebuffer = false
	if is_instance_valid(_world_env) and _camera != null and _world_env.camera_attributes == _camera:
		_world_env.camera_attributes = _authored_camera
	if owns_compositor:
		_world_env.compositor = _authored_compositor
	if is_instance_valid(_streaming) and _streaming.origin_shifted.is_connected(_set_origin):
		_streaming.origin_shifted.disconnect(_set_origin)
	if is_instance_valid(_volume) and not _volume.is_queued_for_deletion():
		_volume.hide()
		var host := _volume.get_parent()
		if host:
			host.remove_child(_volume)
		_volume.queue_free()
	_volume = null


func _set_origin(offset: Vector3) -> void:
	_solar_origin = offset
	if _volume != null:
		_material.set_shader_parameter(&"origin_offset", offset)


func apply(optics: Dictionary, daylight: float, clear_fraction: float, wind: Vector2 = Vector2.RIGHT,
		daylight_balance: float = 0.0, daylight_thunder: float = 0.0) -> void:
	if optics.is_empty():
		return
	daylight_balance = clampf(daylight_balance, 0.0, 1.0)
	if uses_source_pipeline():
		var frame_delta := _viewport.get_process_delta_time() if is_instance_valid(_viewport) else 1.0 / 60.0
		_native_frame_inputs.configure(true, true, frame_delta, optics.eye_adapt_speed,
				optics.eye_adapt_strength, optics.bloom_threshold, optics.bloom_scale, roundi(optics.bloom_radius))
		var tint: Color = optics.record_tint_color
		# An older engine still needs the combined grade's framebuffer scale.
		var input_range := 1.0 if _native_outdoor_framebuffer else OUTDOOR_FRAMEBUFFER_RANGE
		_native_grade.configure(optics, Vector2(0.18, 0.18), Vector3(tint.r, tint.g, tint.b),
				Vector3.ZERO, NativeGrade.InputEncoding.NATIVE_VALUES, float(_base.exposure) / input_range, 1.0, daylight_balance)
		_apply_camera(optics, daylight)
		return
	var storm_grade := 0.0 if _base.manual_grade else clampf(daylight_thunder, 0.0, 1.0)
	var contrast := lerpf(float(optics.contrast), maxf(1.0, float(optics.contrast) - 0.15), storm_grade)
	# Dense fog and overcast can carry bright authored colors even at midnight.
	# Keep their hues and lower exposure only when the night fog is luminous.
	var bright_fog := smoothstep(0.014, 0.102, (optics.graded_fog_far as Color).get_luminance())
	_env.tonemap_exposure = _base.exposure / (1.0 + 1.4 * bright_fog * pow(1.0 - daylight, 1.2))
	_env.tonemap_white = _base.white * pow(optics.hdr_white / 0.875, 0.60)
	_env.adjustment_enabled = true
	_env.adjustment_saturation = _base.saturation * lerpf(pow(optics.saturation / 2.1, 0.52), 1.0, daylight_balance)
	_env.adjustment_brightness = _base.brightness * pow(optics.brightness / 1.225, 0.54)
	# Godot contrast pivots around display grey, with a softer shoulder in low light.
	var contrast_factor := pow(contrast / 1.65, 0.50)
	var weather_contrast := lerpf(maxf(0.94, contrast_factor), contrast_factor, daylight)
	_env.adjustment_contrast = _base.contrast * lerpf(weather_contrast, 1.0, daylight_balance)
	var tint: Color = optics.tint_color
	if storm_grade > 0.0:
		tint = _daylight_storm_tint(tint.linear_to_srgb(), storm_grade).srgb_to_linear()
	_apply_tint(tint, optics.tint_amount * (1.0 - daylight_balance))
	if _env.glow_enabled:
		_env.glow_hdr_threshold = _base.threshold * pow(optics.bloom_threshold / 0.50, 0.70)
		_env.glow_intensity = _base.intensity * pow(optics.bloom_scale / 2.0, 0.50)
		# Glow has a threshold at the source. Its subthreshold bloom floor controls spill into dim areas.
		_env.glow_bloom = _base.bloom * clampf(1.30 - 0.60 * optics.bloom_receive_threshold, 0.0, 1.3)
		if not is_equal_approx(_radius, optics.bloom_radius):
			_radius = optics.bloom_radius
			for i in 7:
				_env.set_glow_level(i, clampf(_levels[i] * pow(maxf(_radius, 0.1) / 7.0, i * 0.5), 0.0, 1.0))
	if _camera != null:
		_apply_camera(optics, daylight)
	if _volume != null:
		_apply_volume(optics, daylight, clear_fraction, wind)


# The image-space tint uses display-encoded RGB. Keep its luminance fixed
# so the cooler tone does not shift the daylight exposure.
func _daylight_storm_tint(tint: Color, weight: float) -> Color:
	var cool := tint * Color(0.88, 1.03, 1.03)
	cool *= tint.get_luminance() / maxf(cool.get_luminance(), 0.0001)
	cool.a = tint.a
	return tint.lerp(cool, weight)


func uses_source_pipeline() -> bool:
	return _native_grade != null


func outdoor_framebuffer_gain() -> float:
	if not _native_outdoor_framebuffer:
		return 1.0
	return 1.0 / maxf(float(_env.call(&"get_outdoor_fog_framebuffer_range")), 0.001)


func set_solar_scattering(direction: Vector3, sunlight: Color, optics: Dictionary, wind: Vector2, seconds: float) -> void:
	if _solar_scattering != null:
		# Visibility is a per-volume-sample property. The weather contributes
		# the authored intensity and density rather than an overall cloud multiplier.
		_solar_scattering.configure(direction, sunlight, optics, weather_volume_scale, wind, seconds, _solar_origin)


func _chroma(color: Color) -> Vector3:
	var mean := maxf((color.r + color.g + color.b) / 3.0, 0.03)
	return Vector3(color.r, color.g, color.b) / mean - Vector3.ONE


func _cache_authored_lut() -> void:
	if _base.lut is Texture3D:
		_adjusted_lut_source.assign(_base.lut.get_data())
	elif _base.lut is Texture2D:
		var image: Image = _base.lut.get_image()
		if image != null and not image.is_empty():
			_adjusted_lut_source.append(image)


func _apply_tint(linear_tint: Color, amount: float) -> void:
	if _base.lut != null and _adjusted_lut_source.is_empty():
		_cache_authored_lut()
		if _adjusted_lut_source.is_empty():
			return
	var tint := (_chroma(linear_tint.linear_to_srgb()) * amount - _chroma(REFERENCE_TINT) * 0.8) * 0.2
	if tint.distance_squared_to(_last_tint) < 0.000004:
		return
	_last_tint = tint
	if tint.length_squared() < 0.000001:
		_env.adjustment_color_correction = _base.lut
		return
	if not _adjusted_lut_source.is_empty():
		_compose_tint(tint)
		return
	_curve.colors = PackedColorArray([Color.BLACK, Color(0.5 + tint.x, 0.5 + tint.y, 0.5 + tint.z), Color.WHITE])
	if _env.adjustment_color_correction != _lut:
		_env.adjustment_color_correction = _lut


func _compose_tint(tint: Vector3) -> void:
	var slices: Array[Image] = []
	for source in _adjusted_lut_source:
		var image := source.duplicate() as Image
		if image.is_compressed() and image.decompress() != OK:
			return
		image.clear_mipmaps()
		image.convert(Image.FORMAT_RGBAH)
		for y in image.get_height():
			for x in image.get_width():
				var color := image.get_pixel(x, y)
				for channel in 3:
					var value := clampf(color[channel], 0.0, 1.0)
					color[channel] = maxf(0.0, color[channel] + 4.0 * value * (1.0 - value) * tint[channel])
				image.set_pixel(x, y, color)
		slices.append(image)
	if _base.lut is Texture3D:
		if _adjusted_lut == null:
			var volume := ImageTexture3D.new()
			if volume.create(Image.FORMAT_RGBAH, slices[0].get_width(), slices[0].get_height(), slices.size(), false, slices) != OK:
				return
			_adjusted_lut = volume
		else:
			(_adjusted_lut as ImageTexture3D).update(slices)
	elif _adjusted_lut == null:
		_adjusted_lut = ImageTexture.create_from_image(slices[0])
	else:
		(_adjusted_lut as ImageTexture).update(slices[0])
	if _env.adjustment_color_correction != _adjusted_lut:
		_env.adjustment_color_correction = _adjusted_lut


func _apply_camera(o: Dictionary, daylight: float) -> void:
	if _forward and not uses_source_pipeline():
		var adapt: float = o.eye_adapt_strength
		if _camera.auto_exposure_enabled != (adapt > 0.0):
			_camera.auto_exposure_enabled = adapt > 0.0
		# Keep adaptation around the scene exposure. Night retains a narrower metering range.
		var stops := clampf(adapt * 0.064 * lerpf(0.58, 1.0, daylight), 0.0, 0.68)
		var mid_iso := MIDDLE_GREY * _camera.exposure_sensitivity / 0.125
		_camera.auto_exposure_scale = MIDDLE_GREY
		_camera.auto_exposure_min_sensitivity = mid_iso * pow(2.0, -stops)
		_camera.auto_exposure_max_sensitivity = mid_iso * pow(2.0, stops)
		_camera.auto_exposure_speed = maxf(o.eye_adapt_speed / 25.0, 0.01)
	if RenderingServer.get_current_rendering_method() == "gl_compatibility":
		return
	var focus: float = maxf(0.0, o.dof_distance) * METRES_PER_UNIT
	var width := maxf(1.0, o.dof_range * METRES_PER_UNIT)
	# The reference capture is 2560 pixels wide. Godot's amount maps to a 64-pixel
	# radius, so maintain the blur's angular size at the actual viewport resolution.
	var screen_scale := _viewport.get_visible_rect().size.x / 2560.0 if _viewport else 1.0
	var amount := clampf(o.dof_strength * o.dof_blur_radius * 0.9 * screen_scale / 64.0, 0.0, 0.15) * weather_depth_blur_scale
	var sky_factor := smoothstep(0.05, 0.95, o.dof_affects_sky)
	var near_on := amount > 0.001 and focus > 1.0
	_camera.dof_blur_far_distance = maxf(0.01, focus)
	_camera.dof_blur_near_distance = maxf(0.01, focus)
	_camera.dof_blur_near_transition = width
	var active_camera := _viewport.get_camera_3d() if is_instance_valid(_viewport) else null
	var active_compositor := active_camera.compositor if active_camera != null else null
	# The editor preview binds its compositor on the RenderingServer camera.
	# During play, the terrain water wrapper inherits the world effects.
	if _weather_dof != null and (Engine.is_editor_hint() or active_compositor == null or _weather_dof in active_compositor.compositor_effects):
		_weather_dof.configure(focus, width, amount, sky_factor, near_on)
		_camera.dof_blur_amount = amount
		_camera.dof_blur_far_transition = width
		_camera.dof_blur_near_enabled = false
		_camera.dof_blur_far_enabled = false
		return
	if _weather_dof != null:
		_weather_dof.configure(focus, width, 0.0)
	# Camera-specific compositors retain their native lens settings.
	var far_on := amount * sky_factor > 0.001
	if _camera.dof_blur_near_enabled != near_on:
		_camera.dof_blur_near_enabled = near_on
	if _camera.dof_blur_far_enabled != far_on:
		_camera.dof_blur_far_enabled = far_on
	_camera.dof_blur_amount = amount * (1.0 if near_on else sky_factor)
	_camera.dof_blur_far_transition = width / maxf(sky_factor, 0.01)


func _apply_volume(o: Dictionary, daylight: float, clear_fraction: float, wind: Vector2) -> void:
	var now := Time.get_ticks_msec()
	var elapsed := minf(1.0, (now - _last_tick) * 0.001)
	_last_tick = now
	# Density stays present in overcast and twilight. The direct term sets the
	# brighter part of the scattering range without disabling the volume.
	var direct := smoothstep(0.03, 0.45, clear_fraction) * smoothstep(0.025, 0.55, daylight)
	var energy := lerpf(0.31 + 0.21 * daylight, 1.0, direct)
	var density: float = o.volume_density * o.volume_intensity * energy * weather_volume_scale * 0.00072
	var active := density > (0.000008 if _volume.visible else 0.000015)
	if _env.volumetric_fog_enabled != (active or _base.volume):
		_env.volumetric_fog_enabled = active or _base.volume
	if _volume.visible != active:
		_volume.visible = active
	if not active:
		return
	if not _base.volume:
		_env.volumetric_fog_length = maxf(4.0, o.volume_range_factor * 3.0)
		_env.volumetric_fog_anisotropy = clampf(o.volume_phase_contribution * o.volume_scattering, -0.9, 0.9)
	var albedo := Color.WHITE.lerp(o.volume_color, o.volume_color_contribution) * float(o.volume_scattering)
	_material.set_shader_parameter(&"scatter_color", Vector3(albedo.r, albedo.g, albedo.b))
	_material.set_shader_parameter(&"density", density)
	_material.set_shader_parameter(&"scale", 1.0 / maxf(1.0, o.volume_size * 4.0))
	var lateral := wind.normalized() * float(o.volume_wind_speed)
	_drift += Vector3(lateral.x, -o.volume_fall_speed, lateral.y) * METRES_PER_UNIT * elapsed
	_material.set_shader_parameter(&"drift", _drift)
