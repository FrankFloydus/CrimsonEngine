extends RefCounted
## Produces the native grade's adapted luminance texture and bright-pass bloom.
## Each RenderSceneBuffersRD owns its own history, including editor cameras.

const CONTEXT := &"native_weather_frame_inputs"
const HISTORY := &"luminance_history"
const BLOOM_HORIZONTAL := &"bloom_horizontal"
const BLOOM_FINAL := &"bloom_final"
const WORKGROUP_SIZE := 8
const TEXTURE_USAGE := (RenderingDevice.TEXTURE_USAGE_STORAGE_BIT | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
		| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT)

enum Pass {
	DOWNSAMPLE_RGB,
	RGB_TO_LUMINANCE,
	DOWNSAMPLE_LUMINANCE,
	ADAPT_HISTORY,
	BRIGHT_PASS_HORIZONTAL,
	BRIGHT_PASS_VERTICAL,
}

const GLSL := """
#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D source_image;
layout(rgba16f, set = 0, binding = 1) uniform restrict image2D target_image;

layout(push_constant, std430) uniform Settings {
	// pass index, signed scene input scale, exposure history seeded, reserved
	vec4 stage;
	// X and Y update rates, reset serial, reserved
	vec4 adaptation;
	// receive threshold, source gain, filter radius, reserved
	vec4 bloom;
} settings;

const vec3 LUMA = vec3(0.2125, 0.7154, 0.0721);

vec3 encode_scene(vec3 value) {
	vec3 c = max(value, vec3(0.0));
	vec3 encoded = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
	return mix(encoded, 12.92 * c, lessThanEqual(c, vec3(0.0031308)));
}

vec3 sample_scene_texel(ivec2 p, ivec2 size) {
	return encode_scene(texelFetch(source_image, clamp(p, ivec2(0), size - 1), 0).rgb);
}

vec3 sample_encoded_scene(vec2 uv, ivec2 source_size) {
	float scale = settings.stage.y;
	if (scale >= 0.0) {
		return textureLod(source_image, uv, 0.0).rgb * scale;
	}
	// Godot starts with linear texels. Encode the texels before interpolation so
	// filtering computes the same quantity as a scene stored in the native domain.
	vec2 texel = uv * vec2(source_size) - 0.5;
	ivec2 p = ivec2(floor(texel));
	vec2 f = fract(texel);
	vec3 bot = mix(sample_scene_texel(p, source_size), sample_scene_texel(p + ivec2(1, 0), source_size), f.x);
	vec3 top = mix(sample_scene_texel(p + ivec2(0, 1), source_size), sample_scene_texel(p + ivec2(1, 1), source_size), f.x);
	return mix(bot, top, f.y) * -scale;
}

vec3 downsample_four(vec2 uv, ivec2 source_size, bool scene) {
	vec3 sum = vec3(0.0);
	for (int y = -1; y <= 1; y += 2) {
		for (int x = -1; x <= 1; x += 2) {
			vec2 q = uv + vec2(x, y) / vec2(source_size);
			sum += scene ? sample_encoded_scene(q, source_size) : textureLod(source_image, q, 0.0).rgb;
		}
	}
	return sum * 0.25;
}

float downsample_sixteen(vec2 uv, ivec2 source_size) {
	float sum = 0.0;
	for (int y = 0; y < 4; ++y) {
		for (int x = 0; x < 4; ++x) {
			vec2 q = uv + (vec2(x, y) - 1.5) / vec2(source_size);
			sum += textureLod(source_image, q, 0.0).r;
		}
	}
	return sum * 0.0625;
}

vec2 step_exposure(vec2 previous, float measured) {
	vec2 change = vec2(measured) - previous;
	vec2 step = change * settings.adaptation.xy;
	return previous + sign(step) * min(abs(change), max(abs(step), vec2(1.0 / 256.0)));
}

vec3 filter_bloom(vec2 uv, ivec2 source_size, bool horizontal) {
	// The stock tap tables are normalized discrete Gaussians with sigma equal
	// to half the radius. Threshold and gain are applied once to the first axis.
	int radius = int(settings.bloom.z);
	vec2 axis = horizontal ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
	vec3 sum = vec3(0.0);
	float weight_sum = 0.0;
	float sigma = float(radius) * 0.5;
	for (int i = -radius; i <= radius; ++i) {
		vec2 sample_uv = uv + axis * float(i) / vec2(source_size);
		vec3 sample_rgb = textureLod(source_image, sample_uv, 0.0).rgb;
		if (horizontal) {
			sample_rgb = max(sample_rgb - settings.bloom.x, vec3(0.0)) * settings.bloom.y;
		}
		float distance = float(i) / sigma;
		float weight = exp(-0.5 * distance * distance);
		sum += sample_rgb * weight;
		weight_sum += weight;
	}
	return sum / weight_sum;
}

void main() {
	ivec2 size = imageSize(target_image);
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, size))) {
		return;
	}
	ivec2 source_size = textureSize(source_image, 0);
	vec2 uv = (vec2(p) + 0.5) / vec2(size);
	int stage = int(settings.stage.x);
	vec4 result = vec4(0.0);
	if (stage == 0) {
		result = vec4(downsample_four(uv, source_size, true), 1.0);
	} else if (stage == 1) {
		result = vec4(vec3(dot(downsample_four(uv, source_size, false), LUMA)), 1.0);
	} else if (stage == 2) {
		result = vec4(vec3(downsample_sixteen(uv, source_size)), 1.0);
	} else if (stage == 3) {
		float measured = texelFetch(source_image, p, 0).r;
		bool seeded = settings.stage.z > 0.5;
		vec4 previous = seeded ? imageLoad(target_image, p) : vec4(0.0);
		if (isnan(measured) || isinf(measured)) {
			measured = seeded ? previous.r : 0.001;
		}
		bool reset = !seeded || previous.z != settings.adaptation.z;
		vec2 adapted = reset ? vec2(measured) : step_exposure(previous.xy, measured);
		result = vec4(adapted, settings.adaptation.z, 1.0);
	} else {
		result = vec4(filter_bloom(uv, source_size, stage == 4), 1.0);
	}
	imageStore(target_image, p, result);
}
"""

var _device: RenderingDevice
var _sampler := RID()
var _nearest_sampler := RID()
var _shader := RID()
var _pipeline := RID()
var _attempted := false
var _lock := Mutex.new()
var _exposure := false
var _bloom := false
var _rates := Vector2.ZERO
var _bloom_settings := Vector3.ZERO
var _serial := 0
var _probe: Dictionary


## The weather values are the already blended native HNAM image-space values.
## Use a fixed frame delta for an editor scrub or a deterministic capture.
func configure(dynamic_exposure: bool, dynamic_bloom: bool, frame_delta: float,
		eye_adapt_speed: float, eye_adapt_strength: float, bloom_threshold: float,
		bloom_scale: float, bloom_radius: int) -> void:
	var exponent := 30.0 * maxf(frame_delta, 0.0)
	var speed := 0.02 * maxf(eye_adapt_speed, 0.0)
	var strength := maxf(0.4 * eye_adapt_strength, 0.001)
	var rates := Vector2(1.0 - pow(maxf(0.0, 1.0 - speed / strength), exponent),
			1.0 - pow(maxf(0.0, 1.0 - speed), exponent))
	# The native bloom pass expands by 1.2 to evaluate the cutoff, then
	# restores the framebuffer range. Only the threshold scale survives.
	var bloom := Vector3(bloom_threshold / 1.2, maxf(bloom_scale, 0.0), clampi(bloom_radius, 1, 7))
	_lock.lock()
	if _exposure != dynamic_exposure:
		_serial = (_serial + 1) % 1024
	_exposure = dynamic_exposure
	_bloom = dynamic_bloom
	_rates = rates
	_bloom_settings = bloom
	_lock.unlock()


## Editor time jumps start a new adaptation history. Live weather blends keep it.
func reset_exposure() -> void:
	_lock.lock()
	_serial = (_serial + 1) % 1024
	_lock.unlock()


## Read back one viewport frame asynchronously for diagnosis. The bloom bounds
## are normalized viewport coordinates, with y = 0 at the top.
func request_frame_probe(label: String, bloom_region: Rect2 = Rect2(Vector2.ZERO, Vector2.ONE)) -> void:
	_lock.lock()
	_probe = {"label": label, "bloom_region": bloom_region}
	_lock.unlock()


func _report_history(bytes: PackedByteArray, label: String) -> void:
	var values: Array[Vector2] = []
	for offset in range(0, bytes.size(), 8):
		values.append(Vector2(bytes.decode_half(offset), bytes.decode_half(offset + 2)))
	print("WEATHER_HDR_PROBE ", label, " adapted XY ", values)


func _report_bloom(bytes: PackedByteArray, label: String, size: Vector2i, bounds: Rect2) -> void:
	var minimum := Vector3.INF
	var maximum := -Vector3.INF
	var total := Vector3.ZERO
	var count := 0
	var origin := Vector2i((bounds.position * Vector2(size)).floor()).max(Vector2i.ZERO)
	var end := Vector2i((bounds.end * Vector2(size)).ceil()).min(size)
	for y in range(origin.y, end.y):
		for x in range(origin.x, end.x):
			var offset := (y * size.x + x) * 8
			var color := Vector3(bytes.decode_half(offset), bytes.decode_half(offset + 2), bytes.decode_half(offset + 4))
			minimum = minimum.min(color)
			maximum = maximum.max(color)
			total += color
			count += 1
	if count > 0:
		print("WEATHER_HDR_PROBE ", label, " bloom ", count, " texels min ", minimum,
				" max ", maximum, " mean ", total / float(count), " bounds ", bounds)


func _prepare() -> bool:
	if _pipeline.is_valid():
		return true
	if _attempted:
		return false
	_attempted = true
	_device = RenderingServer.get_rendering_device()
	var source := RDShaderSource.new()
	source.source_compute = GLSL
	var spirv := _device.shader_compile_spirv_from_source(source)
	if not spirv.compile_error_compute.is_empty():
		push_error("Weather image-space meter could not compile: " + spirv.compile_error_compute)
		return false
	_shader = _device.shader_create_from_spirv(spirv, "Weather image-space frame inputs")
	if not _shader.is_valid():
		return false
	_pipeline = _device.compute_pipeline_create(_shader)
	var sampler := RDSamplerState.new()
	sampler.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	sampler.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	_sampler = _device.sampler_create(sampler)
	_nearest_sampler = _device.sampler_create(RDSamplerState.new())
	return _pipeline.is_valid() and _sampler.is_valid() and _nearest_sampler.is_valid()


func _target(buffers: RenderSceneBuffersRD, name: StringName, size: Vector2i, view: int) -> RID:
	if not buffers.has_texture(CONTEXT, name):
		buffers.create_texture(CONTEXT, name, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT,
				TEXTURE_USAGE, RenderingDevice.TEXTURE_SAMPLES_1, size, buffers.get_view_count(), 1, false, false)
	return buffers.get_texture_slice(CONTEXT, name, view, 0, 1, 1)


func _reduce_size(size: Vector2i) -> Vector2i:
	return Vector2i(maxi(2, ceili(float(size.x) * 0.25)), maxi(2, ceili(float(size.y) * 0.25)))


func _dispatch(source: RID, target: RID, size: Vector2i, pass_id: Pass, scale: float,
		rates: Vector2, serial: int, bloom: Vector3, seeded: bool = false, linear: bool = true) -> void:
	var image := RDUniform.new()
	image.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	image.binding = 1
	image.add_id(target)
	var sampled := RDUniform.new()
	sampled.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	sampled.binding = 0
	sampled.add_id(_sampler if linear else _nearest_sampler)
	sampled.add_id(source)
	var uniforms := UniformSetCacheRD.get_cache(_shader, 0, [sampled, image])
	if not uniforms.is_valid():
		return
	var parameters := PackedFloat32Array([
		float(pass_id), scale, float(seeded), 0.0,
		rates.x, rates.y, float(serial), 0.0,
		bloom.x, bloom.y, bloom.z, 0.0,
	]).to_byte_array()
	var list := _device.compute_list_begin()
	_device.compute_list_bind_compute_pipeline(list, _pipeline)
	_device.compute_list_bind_uniform_set(list, uniforms, 0)
	_device.compute_list_set_push_constant(list, parameters, parameters.size())
	_device.compute_list_dispatch(list, ceili(float(size.x) / WORKGROUP_SIZE),
			ceili(float(size.y) / WORKGROUP_SIZE), 1)
	_device.compute_list_end()


func render(buffers: RenderSceneBuffersRD, view: int, scene: RID, scale: float) -> Dictionary:
	_lock.lock()
	var exposure := _exposure
	var bloom := _bloom
	var rates := _rates
	var serial := _serial
	var bloom_settings := _bloom_settings
	var probe := {}
	if view == 0 and (exposure or bloom):
		probe = _probe
		_probe = {}
	_lock.unlock()
	if not (exposure or bloom) or not _prepare():
		return {}
	var size := _reduce_size(buffers.get_internal_size())
	var reduced_rgb := _target(buffers, &"reduced_rgb", size, view)
	_dispatch(scene, reduced_rgb, size, Pass.DOWNSAMPLE_RGB, scale, rates, serial, bloom_settings)
	var result := {}
	if exposure:
		var history_layer := StringName("%s_%d" % [HISTORY, view])
		var seeded := buffers.has_texture(CONTEXT, history_layer)
		var last := reduced_rgb
		var level := 0
		size = _reduce_size(size)
		var next := _target(buffers, &"luminance_reduction_0", size, view)
		_dispatch(last, next, size, Pass.RGB_TO_LUMINANCE, scale, rates, serial, bloom_settings, false, false)
		while size != Vector2i(2, 2):
			last = next
			size = _reduce_size(size)
			level += 1
			next = _target(buffers, StringName("luminance_reduction_%d" % level), size, view)
			_dispatch(last, next, size, Pass.DOWNSAMPLE_LUMINANCE, scale, rates, serial,
					bloom_settings, false, seeded and size == Vector2i(2, 2))
		var history := _target(buffers, history_layer, size, view)
		_dispatch(next, history, size, Pass.ADAPT_HISTORY, scale, rates, serial, bloom_settings, seeded)
		result.adaptation = history
		if not probe.is_empty():
			_device.texture_get_data_async(buffers.get_texture(CONTEXT, history_layer), view,
					_report_history.bind(probe.label))
	if bloom:
		size = (buffers.get_internal_size() / 4).max(Vector2i.ONE)
		var horizontal := _target(buffers, BLOOM_HORIZONTAL, size, view)
		var filtered := _target(buffers, BLOOM_FINAL, size, view)
		_dispatch(reduced_rgb, horizontal, size, Pass.BRIGHT_PASS_HORIZONTAL, scale, rates, serial, bloom_settings)
		_dispatch(horizontal, filtered, size, Pass.BRIGHT_PASS_VERTICAL, scale, rates, serial, bloom_settings)
		result.bloom = filtered
		if not probe.is_empty():
			_device.texture_get_data_async(buffers.get_texture(CONTEXT, BLOOM_FINAL), view,
					_report_bloom.bind(probe.label, size, probe.bloom_region))
	return result


func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and is_instance_valid(_device):
		if _shader.is_valid():
			_device.free_rid(_shader)
		if _sampler.is_valid():
			_device.free_rid(_sampler)
		if _nearest_sampler.is_valid():
			_device.free_rid(_nearest_sampler)
