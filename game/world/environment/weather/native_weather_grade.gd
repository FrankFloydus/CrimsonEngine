@tool
extends CompositorEffect
## Applies the weather's image-space transform to the composited HDR scene.
## Uses per-viewport luminance history and bloom when frame inputs are supplied.

enum InputEncoding {
	NATIVE_VALUES,
	GODOT_LINEAR,
}

const WORKGROUP_SIZE := 8
const SETTINGS_SIZE := 64
const GLSL := """
#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(rgba16f, set = 0, binding = 0) uniform restrict image2D scene_color;
#ifdef FRAME_METER
layout(set = 0, binding = 1) uniform sampler2D exposure_texture;
#endif
#ifdef FRAME_BLOOM
layout(set = 0, binding = 2) uniform sampler2D bloom_texture;
#endif

layout(push_constant, std430) uniform Settings {
	// adapted average, target average, reciprocal white squared, bloom receive threshold
	vec4 exposure;
	// saturation, brightness, contrast, tint weight
	vec4 grade;
	// authored tint RGB, display inverse gamma
	vec4 tint;
	// native bloom RGB, scene input encoding scale and flag
	vec4 bloom;
} settings;

const vec3 LUMA = vec3(0.2125, 0.7154, 0.0721);

vec3 encode_scene(vec3 linear_color) {
	vec3 color = max(linear_color, vec3(0.0));
	vec3 encoded = 1.055 * pow(color, vec3(1.0 / 2.4)) - 0.055;
	return mix(encoded, 12.92 * color, lessThanEqual(color, vec3(0.0031308)));
}

vec3 decode_display(vec3 color) {
	vec3 linear_color = pow((color + 0.055) / 1.055, vec3(2.4));
	return mix(linear_color, color / 12.92, lessThanEqual(color, vec3(0.04045)));
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, imageSize(scene_color)))) {
		return;
	}
	vec4 incoming = imageLoad(scene_color, pixel);
	// A negative scale opts into an sRGB input bridge for Godot's linear buffer.
	// Natively encoded surfaces can already be in the numeric domain under test.
	float encoded_scale = settings.bloom.w;
	vec3 scene = (encoded_scale < 0.0 ? encode_scene(incoming.rgb) : incoming.rgb) * abs(encoded_scale);
	vec2 exposure = settings.exposure.xy;
	vec3 bloom = settings.bloom.rgb;
	vec2 uv = (vec2(pixel) + 0.5) / vec2(imageSize(scene_color));
#ifdef FRAME_METER
	exposure = textureLod(exposure_texture, uv, 0.0).xy;
#endif
#ifdef FRAME_BLOOM
	bloom += textureLod(bloom_texture, uv, 0.0).rgb;
#endif
	float average = max(exposure.x, 0.001);
	float source_luma = max(dot(scene, LUMA), 0.00001);
	float exposed_luma = source_luma * exposure.y / average;
	float white_factor = settings.exposure.z;
	float mapped_luma = exposed_luma * (1.0 + white_factor * exposed_luma) / (1.0 + exposed_luma);
	float bloom_weight = clamp(settings.exposure.w - mapped_luma, 0.0, 1.0);
	vec3 composite = scene * (mapped_luma / source_luma) + bloom * bloom_weight;

	float composite_luma = dot(composite, LUMA);
	vec3 saturated = mix(vec3(composite_luma), composite, settings.grade.x);
	vec3 tinted = mix(saturated, composite_luma * settings.tint.rgb, settings.grade.w);
	vec3 contrasted = mix(vec3(average), tinted * settings.grade.y, settings.grade.z);
	vec3 display_color = pow(clamp(contrasted, vec3(0.0), vec3(1.0)), vec3(settings.tint.w));
	// Keep the display result in Godot's linear storage convention. The built-in
	// final blit can then encode to the SDR target exactly once.
	imageStore(scene_color, pixel, vec4(decode_display(display_color), incoming.a));
}
"""

var _device: RenderingDevice
var _shaders: Array[RID] = [RID(), RID(), RID(), RID()]
var _pipelines: Array[RID] = [RID(), RID(), RID(), RID()]
var _attempted := [false, false, false, false]
var _sampler := RID()
var _settings_lock := Mutex.new()
var _settings := PackedByteArray()
var _scene_scale := 1.0
var _frame_inputs: RefCounted


func _init() -> void:
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	access_resolved_color = true
	enabled = false
	if RenderingServer.get_current_rendering_method() == "forward_plus":
		_device = RenderingServer.get_rendering_device()


## Present the graded frame through a linear final blit.
static func prepare_environment(environment: Environment, camera: CameraAttributes = null) -> void:
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	environment.tonemap_exposure = 1.0
	environment.glow_enabled = false
	environment.adjustment_enabled = false
	if camera != null:
		camera.auto_exposure_enabled = false


## The tint must be the normalized authored RGB bytes. Pass a linear Color
## through linear_to_srgb() before calling this if the weather track decoded it.
## adapted.x is both the exposure denominator and the contrast pivot.
func configure(image_space: Dictionary, adapted: Vector2, tint_rgb: Vector3,
		bloom_rgb: Vector3 = Vector3.ZERO, input_encoding: int = InputEncoding.GODOT_LINEAR,
		input_scale: float = 1.0, inverse_gamma: float = 1.0, daylight_balance: float = 0.0) -> void:
	var white := 1.10 * maxf(float(image_space.hdr_white), 0.001)
	var signed_scale := maxf(input_scale, 0.000001)
	if input_encoding == InputEncoding.GODOT_LINEAR:
		signed_scale = -signed_scale
	daylight_balance = clampf(daylight_balance, 0.0, 1.0)
	var settings := PackedFloat32Array([
		maxf(adapted.x, 0.001), maxf(adapted.y, 0.0), 1.0 / (white * white),
		float(image_space.bloom_receive_threshold),
		lerpf(float(image_space.saturation), 1.0, daylight_balance),
		float(image_space.brightness),
		lerpf(float(image_space.contrast), 1.0, daylight_balance),
		float(image_space.tint_amount) * (1.0 - daylight_balance),
		tint_rgb.x, tint_rgb.y, tint_rgb.z, maxf(inverse_gamma, 0.001),
		bloom_rgb.x, bloom_rgb.y, bloom_rgb.z, signed_scale,
	]).to_byte_array()
	_settings_lock.lock()
	_settings = settings
	_scene_scale = signed_scale
	_settings_lock.unlock()
	enabled = is_instance_valid(_device)


## Supply a configured instance of native_weather_frame_inputs.gd to enable
## GPU metering and bloom. Leaving it empty keeps the fixture's explicit inputs.
func set_frame_inputs(inputs: RefCounted) -> void:
	_settings_lock.lock()
	_frame_inputs = inputs
	_settings_lock.unlock()


func _prepare_pipeline(variant: int) -> bool:
	if _pipelines[variant].is_valid():
		return true
	if _attempted[variant]:
		return false
	_attempted[variant] = true
	var definitions := ""
	if variant & 1:
		definitions += "#define FRAME_METER\n"
	if variant & 2:
		definitions += "#define FRAME_BLOOM\n"
	var source := RDShaderSource.new()
	source.source_compute = GLSL.replace("#version 450\n", "#version 450\n" + definitions)
	var spirv := _device.shader_compile_spirv_from_source(source)
	if not spirv.compile_error_compute.is_empty():
		push_error("Weather image-space prototype could not compile: " + spirv.compile_error_compute)
		return false
	_shaders[variant] = _device.shader_create_from_spirv(spirv, "Weather image-space prototype")
	if not _shaders[variant].is_valid():
		return false
	_pipelines[variant] = _device.compute_pipeline_create(_shaders[variant])
	if variant != 0 and not _sampler.is_valid():
		var sampler := RDSamplerState.new()
		sampler.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
		sampler.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
		_sampler = _device.sampler_create(sampler)
	return _pipelines[variant].is_valid()


func _sampled_uniform(binding: int, texture: RID) -> RDUniform:
	var uniform := RDUniform.new()
	uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	uniform.binding = binding
	uniform.add_id(_sampler)
	uniform.add_id(texture)
	return uniform


func _render_callback(callback_type: int, render_data: RenderData) -> void:
	if not is_instance_valid(_device) or callback_type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT:
		return
	var buffers := render_data.get_render_scene_buffers() as RenderSceneBuffersRD
	if buffers == null:
		return
	var size := buffers.get_internal_size()
	if size.x <= 0 or size.y <= 0:
		return
	_settings_lock.lock()
	var settings := _settings
	var frame_inputs := _frame_inputs
	var scene_scale := _scene_scale
	_settings_lock.unlock()
	if settings.size() != SETTINGS_SIZE:
		return
	var groups_x := ceili(float(size.x) / WORKGROUP_SIZE)
	var groups_y := ceili(float(size.y) / WORKGROUP_SIZE)
	for view in buffers.get_view_count():
		var texture := buffers.get_color_layer(view)
		if not texture.is_valid():
			continue
		var textures: Dictionary = frame_inputs.render(buffers, view, texture, scene_scale) if frame_inputs else {}
		var exposure: RID = textures.get("adaptation", RID())
		var bloom: RID = textures.get("bloom", RID())
		var variant := int(exposure.is_valid()) + 2 * int(bloom.is_valid())
		if not _prepare_pipeline(variant):
			continue
		var image := RDUniform.new()
		image.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
		image.binding = 0
		image.add_id(texture)
		var bindings: Array[RDUniform] = [image]
		if exposure.is_valid():
			bindings.append(_sampled_uniform(1, exposure))
		if bloom.is_valid():
			bindings.append(_sampled_uniform(2, bloom))
		var uniforms := UniformSetCacheRD.get_cache(_shaders[variant], 0, bindings)
		if not uniforms.is_valid():
			continue
		var list := _device.compute_list_begin()
		_device.compute_list_bind_compute_pipeline(list, _pipelines[variant])
		_device.compute_list_bind_uniform_set(list, uniforms, 0)
		_device.compute_list_set_push_constant(list, settings, SETTINGS_SIZE)
		_device.compute_list_dispatch(list, groups_x, groups_y, 1)
		_device.compute_list_end()


func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and is_instance_valid(_device):
		for shader in _shaders:
			if shader.is_valid():
				_device.free_rid(shader)
		if _sampler.is_valid():
			_device.free_rid(_sampler)
