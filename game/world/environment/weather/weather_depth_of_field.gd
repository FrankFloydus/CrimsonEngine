@tool
extends CompositorEffect
## Depth-aware optical blur. The cleared reverse-Z background is isolated from
## geometry in both directions of the filter, including multisampled edges.

const FRAME_CONTEXT := &"weather_depth_of_field"
const SCRATCH := &"horizontal_blur"
const WORKGROUP_SIZE := 8
const GLSL := """
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D source_color;
layout(set = 0, binding = 1) uniform sampler2D source_depth;
layout(rgba16f, set = 0, binding = 2) uniform writeonly restrict image2D target;
#ifdef WEATHER_MSAA
layout(set = 0, binding = 3) uniform sampler2DMS sample_depth;
#endif

layout(push_constant, std430) uniform Settings {
	// focus distance, transition width, pixel radius, sky radius fraction
	vec4 lens;
	// z and w coefficients for both clip-space projection columns
	vec4 camera;
	// axis, near enabled, number of depth samples, reserved
	vec4 pass;
} settings;

float eye_distance(float depth) {
	vec4 projection = settings.camera;
	// Solve depth = clip.z / clip.w for -view.z using the actual
	// reverse-Z projection. This works for perspective and orthographic.
	return (projection.z - depth * projection.w) / (projection.x - depth * projection.y);
}

bool uniform_silhouette(ivec2 p, bool sky) {
#ifdef WEATHER_MSAA
	// Resolved color at a partially covered pixel contains both sky and
	// geometry. Leave those pixels intact and keep them out of the kernel.
	int sample_count = int(settings.pass.z);
	for (int i = 0; i < sample_count; ++i) {
		if ((texelFetch(sample_depth, p, i).r <= 0.0) != sky) {
			return false;
		}
	}
#endif
	return true;
}

float circle_of_confusion(float distance, bool sky) {
	if (sky) {
		return settings.lens.z * settings.lens.w;
	}
	float focus = settings.lens.x;
	float width = settings.lens.y;
	float far_blur = smoothstep(focus, focus + width, distance);
	float near_blur = settings.pass.y > 0.0
		? 1.0 - smoothstep(focus - width, focus, distance)
		: 0.0;
	return settings.lens.z * max(far_blur, near_blur);
}

void main() {
	ivec2 size = imageSize(target);
	ivec2 p = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(p, size))) {
		return;
	}
	vec4 color = texelFetch(source_color, p, 0);
	float depth = texelFetch(source_depth, p, 0).r;
	bool sky = depth <= 0.0;
	float distance = sky ? 0.0 : eye_distance(depth);
	float radius = circle_of_confusion(distance, sky);
	if (radius <= 0.5 || !uniform_silhouette(p, sky)) {
		imageStore(target, p, color);
		return;
	}

	ivec2 axis = settings.pass.x == 0.0 ? ivec2(1, 0) : ivec2(0, 1);
	int steps = min(int(ceil(radius)), 4);
	vec3 weighted_color = color.rgb;
	float weight_sum = 1.0;
	for (int step = -steps; step <= steps; ++step) {
		if (step == 0) {
			continue;
		}
		float sample_ratio = float(step) / float(steps);
		int offset = int(round(sample_ratio * radius));
		if (offset == 0) {
			continue;
		}
		ivec2 q = p + axis * offset;
		if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) {
			continue;
		}
		float tap_depth = texelFetch(source_depth, q, 0).r;
		if ((tap_depth <= 0.0) != sky || !uniform_silhouette(q, sky)) {
			continue;
		}
		float weight = exp2(-3.5 * sample_ratio * sample_ratio);
		if (!sky) {
			float difference = abs(eye_distance(tap_depth) - distance);
			weight *= 1.0 - smoothstep(max(0.35, 0.035 * distance), max(1.25, 0.18 * distance), difference);
		}
		weighted_color += texelFetch(source_color, q, 0).rgb * weight;
		weight_sum += weight;
	}
	color.rgb = mix(color.rgb, weighted_color / weight_sum, smoothstep(0.5, 1.5, radius));
	imageStore(target, p, color);
}
"""

var _device: RenderingDevice
var _sampler := RID()
var _shaders: Array[RID] = [RID(), RID()]
var _pipelines: Array[RID] = [RID(), RID()]
var _attempted := [false, false]
var _setup_lock := Mutex.new()
var _lens := Vector4.ZERO
var _near_enabled := false


func _init() -> void:
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	access_resolved_color = true
	access_resolved_depth = true
	enabled = false
	if RenderingServer.get_current_rendering_method() == "forward_plus":
		_device = RenderingServer.get_rendering_device()


## The amount uses CameraAttributesPractical units. Set sky_factor to zero to
## preserve the sky, or blend it independently of the geometry blur.
func configure(distance_metres: float, transition_metres: float, amount: float, sky_factor: float = 0.0, near_enabled: bool = false) -> void:
	const NATIVE_RADIUS_SCALE := 64.0
	var lens := Vector4(maxf(0.01, distance_metres), maxf(0.01, transition_metres),
			clampf(amount * NATIVE_RADIUS_SCALE, 0.0, 16.0), clampf(sky_factor, 0.0, 1.0))
	_setup_lock.lock()
	_lens = lens
	_near_enabled = near_enabled
	_setup_lock.unlock()
	var active := is_instance_valid(_device) and lens.z > 0.5
	if enabled != active:
		enabled = active


func _prepare_pipeline(multisample: bool) -> bool:
	var variant := int(multisample)
	if _pipelines[variant].is_valid():
		return true
	if _attempted[variant]:
		return false
	_attempted[variant] = true
	var source := RDShaderSource.new()
	source.source_compute = "#version 450\n" + ("#define WEATHER_MSAA\n" if multisample else "") + GLSL
	var spirv := _device.shader_compile_spirv_from_source(source)
	if not spirv.compile_error_compute.is_empty():
		push_error("Weather depth of field could not compile: " + spirv.compile_error_compute)
		return false
	_shaders[variant] = _device.shader_create_from_spirv(spirv, "Weather depth of field")
	if not _shaders[variant].is_valid():
		return false
	_pipelines[variant] = _device.compute_pipeline_create(_shaders[variant])
	if not _sampler.is_valid():
		_sampler = _device.sampler_create(RDSamplerState.new())
	return _pipelines[variant].is_valid() and _sampler.is_valid()


func _sampled_uniform(binding: int, texture: RID) -> RDUniform:
	var uniform := RDUniform.new()
	uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	uniform.binding = binding
	uniform.add_id(_sampler)
	uniform.add_id(texture)
	return uniform


func _bindings(shader: RID, source: RID, depth: RID, destination: RID, multisample_depth: RID) -> RID:
	var output_image := RDUniform.new()
	output_image.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	output_image.binding = 2
	output_image.add_id(destination)
	var inputs: Array[RDUniform] = [_sampled_uniform(0, source), _sampled_uniform(1, depth), output_image]
	if multisample_depth.is_valid():
		inputs.append(_sampled_uniform(3, multisample_depth))
	return UniformSetCacheRD.get_cache(shader, 0, inputs)


func _render_callback(callback_type: int, render_data: RenderData) -> void:
	if not is_instance_valid(_device) or callback_type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT:
		return
	_setup_lock.lock()
	var lens := _lens
	var near_enabled := _near_enabled
	_setup_lock.unlock()
	if lens.z <= 0.5:
		return

	var buffers := render_data.get_render_scene_buffers() as RenderSceneBuffersRD
	if buffers == null:
		return
	var size := buffers.get_internal_size()
	var view_count := buffers.get_view_count()
	if size.x <= 0 or size.y <= 0 or view_count < 1:
		return
	var multisample := buffers.get_msaa_3d() != RenderingServer.VIEWPORT_MSAA_DISABLED
	if not _prepare_pipeline(multisample):
		return
	var variant := int(multisample)
	var sample_count := 1 << int(buffers.get_msaa_3d())
	var usage := RenderingDevice.TEXTURE_USAGE_STORAGE_BIT | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	if not buffers.has_texture(FRAME_CONTEXT, SCRATCH):
		buffers.create_texture(FRAME_CONTEXT, SCRATCH, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT,
				usage, RenderingDevice.TEXTURE_SAMPLES_1, size, view_count, 1, false, false)
	var scene := render_data.get_render_scene_data()
	var groups_x := ceili(float(size.x) / WORKGROUP_SIZE)
	var groups_y := ceili(float(size.y) / WORKGROUP_SIZE)
	lens.z *= float(size.x) / maxf(1.0, float(buffers.get_target_size().x))

	for view in view_count:
		var color := buffers.get_color_layer(view)
		var depth := buffers.get_depth_layer(view)
		var samples := buffers.get_depth_layer(view, true) if multisample else RID()
		var scratch := buffers.get_texture_slice(FRAME_CONTEXT, SCRATCH, view, 0, 1, 1)
		if not color.is_valid() or not depth.is_valid() or not scratch.is_valid() or (multisample and not samples.is_valid()):
			continue
		var first := _bindings(_shaders[variant], color, depth, scratch, samples)
		var second := _bindings(_shaders[variant], scratch, depth, color, samples)
		if not first.is_valid() or not second.is_valid():
			continue
		var projection := scene.get_view_projection(view)
		var constants := PackedFloat32Array([
			lens.x, lens.y, lens.z, lens.w,
			projection.z.z, projection.z.w, projection.w.z, projection.w.w,
			0.0, float(near_enabled), float(sample_count), 0.0,
		])
		var list := _device.compute_list_begin()
		_device.compute_list_bind_compute_pipeline(list, _pipelines[variant])
		_device.compute_list_bind_uniform_set(list, first, 0)
		_device.compute_list_set_push_constant(list, constants.to_byte_array(), 48)
		_device.compute_list_dispatch(list, groups_x, groups_y, 1)
		_device.compute_list_add_barrier(list)
		constants[8] = 1.0
		_device.compute_list_bind_uniform_set(list, second, 0)
		_device.compute_list_set_push_constant(list, constants.to_byte_array(), 48)
		_device.compute_list_dispatch(list, groups_x, groups_y, 1)
		_device.compute_list_end()


func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and is_instance_valid(_device):
		for shader in _shaders:
			if shader.is_valid():
				_device.free_rid(shader)
		if _sampler.is_valid():
			_device.free_rid(_sampler)
