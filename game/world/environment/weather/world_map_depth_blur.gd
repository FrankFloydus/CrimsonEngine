@tool
extends CompositorEffect
## The map lens evaluates depth once per output pixel and averages color over it.

const SOURCE_METRES_PER_UNIT := 1.0 / 70.0
const FOCUS_DISTANCE := 45000.0 * SOURCE_METRES_PER_UNIT
const MAX_BLUR := 0.45
const BLUR_PER_METRE := 0.30 * 0.00003 / SOURCE_METRES_PER_UNIT
const NEAR_BLUR_SCALE := 4.0
const BUFFER_CONTEXT := &"world_map_depth_blur"
const BLURRED_COLOR := &"blurred_color"
const WORKGROUP_SIZE := 8
const GLSL := """
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D source_color;
layout(set = 0, binding = 1) uniform sampler2D source_depth;
layout(rgba16f, set = 0, binding = 2) uniform writeonly restrict image2D target;

layout(push_constant, std430) uniform Settings {
	vec4 lens; // focal distance, blur cap, blur per metre, near-side multiplier
	vec4 projection; // z and w coefficients of the two depth projection columns
	vec4 controls; // resolved to target ratio, no-sky variant, copy pass
} settings;

void main() {
	ivec2 extent = imageSize(target);
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, extent))) {
		return;
	}
	if (settings.controls.w > 0.0) {
		imageStore(target, pixel, texelFetch(source_color, pixel, 0));
		return;
	}

	float depth = texelFetch(source_depth, pixel, 0).r;
	vec4 projection = settings.projection;
	float eye_distance = (projection.z - depth * projection.w)
		/ (projection.x - depth * projection.y);
	float distance_from_focus = eye_distance - settings.lens.x;
	float blur = min(abs(distance_from_focus) * settings.lens.z, settings.lens.y);
	if (distance_from_focus < 0.0) {
		blur *= settings.lens.w;
	}
	if (blur <= 0.0 || (settings.controls.z > 0.0 && depth <= 0.0001)) {
		imageStore(target, pixel, texelFetch(source_color, pixel, 0));
		return;
	}

	vec2 uv = (vec2(pixel) + 0.5) / vec2(extent);
	vec2 spacing = (0.5 * blur * settings.controls.xy) / vec2(extent);
	vec4 sum = vec4(0.0);
	for (int y = -3; y <= 3; ++y) {
		for (int x = -3; x <= 3; ++x) {
			sum += textureLod(source_color, uv + vec2(x, y) * spacing, 0.0);
		}
	}
	imageStore(target, pixel, sum / 49.0);
}
"""

var _device: RenderingDevice
var _shader := RID()
var _pipeline := RID()
var _color_sampler := RID()
var _depth_sampler := RID()
var _pipeline_attempted := false
var _no_sky: bool


func _init(no_sky: bool = false) -> void:
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	access_resolved_color = true
	access_resolved_depth = true
	_no_sky = no_sky
	if RenderingServer.get_current_rendering_method() == &"forward_plus":
		_device = RenderingServer.get_rendering_device()
	enabled = is_instance_valid(_device)


func _prepare_pipeline() -> bool:
	if _pipeline_attempted:
		return _pipeline.is_valid() and _color_sampler.is_valid() and _depth_sampler.is_valid()
	_pipeline_attempted = true
	var source := RDShaderSource.new()
	source.source_compute = "#version 450\n" + GLSL
	var spirv := _device.shader_compile_spirv_from_source(source)
	if not spirv.compile_error_compute.is_empty():
		push_error("World map depth blur could not compile: " + spirv.compile_error_compute)
		return false
	_shader = _device.shader_create_from_spirv(spirv, "World map depth blur")
	if not _shader.is_valid():
		return false
	_pipeline = _device.compute_pipeline_create(_shader)
	var sampler := RDSamplerState.new()
	sampler.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	sampler.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	sampler.repeat_u = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	sampler.repeat_v = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	_color_sampler = _device.sampler_create(sampler)
	_depth_sampler = _device.sampler_create(RDSamplerState.new())
	return _pipeline.is_valid() and _color_sampler.is_valid() and _depth_sampler.is_valid()


func _bindings(source: RID, depth: RID, destination: RID) -> RID:
	var inputs: Array[RDUniform] = []
	for texture: RID in [source, depth]:
		var input := RDUniform.new()
		input.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
		input.binding = inputs.size()
		input.add_id(_color_sampler if inputs.is_empty() else _depth_sampler)
		input.add_id(texture)
		inputs.append(input)
	var output := RDUniform.new()
	output.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	output.binding = inputs.size()
	output.add_id(destination)
	inputs.append(output)
	return UniformSetCacheRD.get_cache(_shader, 0, inputs)


func _render_callback(callback_type: int, render_data: RenderData) -> void:
	if callback_type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT or not is_instance_valid(_device):
		return
	var buffers := render_data.get_render_scene_buffers() as RenderSceneBuffersRD
	if buffers == null:
		return
	var size := buffers.get_internal_size()
	var views := buffers.get_view_count()
	if size.x <= 0 or size.y <= 0 or views < 1 or not _prepare_pipeline():
		return
	if not buffers.has_texture(BUFFER_CONTEXT, BLURRED_COLOR):
		var usage := RenderingDevice.TEXTURE_USAGE_STORAGE_BIT | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
		buffers.create_texture(BUFFER_CONTEXT, BLURRED_COLOR, RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT,
				usage, RenderingDevice.TEXTURE_SAMPLES_1, size, views, 1, false, false)
	var target_size := buffers.get_target_size()
	var render_scale := Vector2(size) / Vector2(maxi(target_size.x, 1), maxi(target_size.y, 1))
	var groups_x := ceili(float(size.x) / WORKGROUP_SIZE)
	var groups_y := ceili(float(size.y) / WORKGROUP_SIZE)
	var scene := render_data.get_render_scene_data()

	for view in views:
		var color := buffers.get_color_layer(view)
		var depth := buffers.get_depth_layer(view)
		var blurred := buffers.get_texture_slice(BUFFER_CONTEXT, BLURRED_COLOR, view, 0, 1, 1)
		if not color.is_valid() or not depth.is_valid() or not blurred.is_valid():
			continue
		var first := _bindings(color, depth, blurred)
		var second := _bindings(blurred, depth, color)
		if not first.is_valid() or not second.is_valid():
			continue
		var projection := scene.get_view_projection(view)
		var settings := PackedFloat32Array([
			FOCUS_DISTANCE, MAX_BLUR, BLUR_PER_METRE, NEAR_BLUR_SCALE,
			projection.z.z, projection.z.w, projection.w.z, projection.w.w,
			render_scale.x, render_scale.y, float(_no_sky), 0.0,
		])
		var list := _device.compute_list_begin()
		_device.compute_list_bind_compute_pipeline(list, _pipeline)
		_device.compute_list_bind_uniform_set(list, first, 0)
		_device.compute_list_set_push_constant(list, settings.to_byte_array(), 48)
		_device.compute_list_dispatch(list, groups_x, groups_y, 1)
		_device.compute_list_add_barrier(list)
		settings[11] = 1.0
		_device.compute_list_bind_uniform_set(list, second, 0)
		_device.compute_list_set_push_constant(list, settings.to_byte_array(), 48)
		_device.compute_list_dispatch(list, groups_x, groups_y, 1)
		_device.compute_list_end()


func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE and is_instance_valid(_device):
		if _shader.is_valid():
			_device.free_rid(_shader)
		if _color_sampler.is_valid():
			_device.free_rid(_color_sampler)
		if _depth_sampler.is_valid():
			_device.free_rid(_depth_sampler)
