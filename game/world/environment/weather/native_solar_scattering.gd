@tool
extends CompositorEffect
## Additive exterior sunlight volume in the weather's depth partition. Each
## camera samples its own froxels, directional shadows and depth-tested history.

const CONTEXT := &"exterior_solar_volume"
const GRID := Vector3i(320, 192, 90)
const NOISE_SIZE := 32
const METRES_PER_UNIT := 0.0142875
const SOURCE_NEAR_DISTANCE := 15.0 * METRES_PER_UNIT
const LEGACY_FRAME_STRENGTH := 0.6
const TEMPORAL_WEIGHT := 0.75
const TEXTURE_USAGE := RenderingDevice.TEXTURE_USAGE_STORAGE_BIT | RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT

const SETTINGS := """
#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(std140, set = 0, binding = 0) uniform Settings {
	mat4 inverse_projection;
	mat4 noise_from_view;
	vec4 sun_phase;
	vec4 light_intensity;
	vec4 depth_parameters;
	vec4 density_parameters;
	vec4 history_parameters;
	vec4 eye_offset;
	mat4 to_shadow[4];
	vec4 shadow_rect[4];
	vec4 shadow_split;
	vec4 shadow_limits;
} settings;

vec3 view_position(vec2 uv, float reversed_depth) {
	vec4 position = settings.inverse_projection * vec4(uv * 2.0 - 1.0, reversed_depth, 1.0);
	return position.xyz / position.w;
}
"""

const INTEGRATE := """
layout(r16f, set = 0, binding = 1) uniform restrict writeonly image3D prefix_volume;
layout(set = 0, binding = 2) uniform sampler3D density_field;
layout(set = 0, binding = 3) uniform sampler2D directional_atlas;

float sunlight_visibility(vec3 position) {
	int count = int(settings.shadow_limits.w);
	if (count == 0) {
		return 1.0;
	}
	vec3 center_view = position + settings.eye_offset.xyz;
	float depth = -center_view.z;
	int cascade = 0;
	while (cascade < count - 1 && depth > settings.shadow_split[cascade]) {
		++cascade;
	}
	if (depth > settings.shadow_split[cascade]) {
		return 1.0;
	}
	vec4 sample_point = settings.to_shadow[cascade] * vec4(center_view, 1.0);
	vec3 projected = sample_point.xyz / sample_point.w;
	vec4 tile = settings.shadow_rect[cascade];
	if (any(lessThan(projected.xy, tile.xy)) || any(greaterThan(projected.xy, tile.zw)) || projected.z < 0.0 || projected.z > 1.0) {
		return 1.0;
	}
	vec2 texel_radius = 0.5 / vec2(textureSize(directional_atlas, 0));
	float blocker = textureLod(directional_atlas, clamp(projected.xy, tile.xy + texel_radius, tile.zw - texel_radius), 0.0).r;
	// The source uses a depth bias only on the first cascade. This atlas uses reversed Z.
	float visibility = step(blocker, projected.z + (cascade == 0 ? 0.01 : 0.0));
	float blend_out = smoothstep(settings.shadow_limits.y, max(settings.shadow_limits.y + 0.001, settings.shadow_limits.z), depth);
	return mix(1.0, visibility, settings.shadow_limits.x * (1.0 - blend_out));
}

void main() {
	ivec2 cell = ivec2(gl_GlobalInvocationID.xy);
	ivec3 size = imageSize(prefix_volume);
	if (any(greaterThanEqual(cell, size.xy))) {
		return;
	}
	int sample_index = int(settings.density_parameters.w);
	vec3 jitter = 0.001 * vec3(ivec3(sample_index >> 2, sample_index >> 1, sample_index) & 1);
	vec2 uv = vec2(cell) / vec2(size.xy) + jitter.xy;
	vec3 near_point = view_position(uv, 1.0);
	bool ortho = settings.depth_parameters.w > 0.5;
	vec3 ray = ortho ? vec3(0.0, 0.0, -1.0) : normalize(near_point);
	float near_depth = settings.depth_parameters.x;
	float far_depth = settings.depth_parameters.y;
	float inverse_power = 1.0 / settings.depth_parameters.z;
	float g = settings.sun_phase.w;
	float phase = (1.0 - g * g) / (12.5663706144 * (1.0 - g * dot(ray, settings.sun_phase.xyz)));
	float phase_contribution = mix(1.0, phase, settings.density_parameters.y);
	float prefix = 0.0;
	for (int z = 0; z < size.z; ++z) {
		float raw_depth = pow(clamp(float(z) / float(size.z) + jitter.z, 0.0, 1.0), inverse_power);
		float depth = ortho ? mix(near_depth, far_depth, raw_depth) :
				near_depth * far_depth / mix(far_depth, near_depth, raw_depth);
		vec3 position = ortho ? vec3(near_point.xy, -depth) : ray * (depth / -ray.z);
		vec3 relative = mat3(settings.noise_from_view) * position;
		vec3 noise_uv = relative * settings.density_parameters.z + settings.noise_from_view[3].xyz;
		float noise = textureLod(density_field, noise_uv, 0.0).r;
		float vertical = 1.0 - 0.75 * smoothstep(0.0, 2.143125, relative.y);
		float density = mix(1.0, noise * vertical, settings.density_parameters.x);
		prefix += sunlight_visibility(position) * density * phase_contribution;
		imageStore(prefix_volume, ivec3(cell, z), vec4(prefix / float(size.z)));
	}
}
"""

const COMPOSITE := """
layout(rgba16f, set = 0, binding = 1) uniform restrict image2D scene_color;
layout(set = 0, binding = 2) uniform sampler2D scene_depth;
layout(set = 0, binding = 3) uniform sampler3D prefix_volume;
layout(set = 0, binding = 4) uniform sampler2D previous_history;
layout(rg16f, set = 0, binding = 5) uniform restrict writeonly image2D current_history;
layout(set = 0, binding = 6) uniform sampler2D velocity;

float pixel_noise(ivec2 pixel) {
	// Keep the subpixel dither stable during motion without a visible repeating tile.
	uint bits = uint(pixel.x) * 0x1f123bb5u ^ uint(pixel.y) * 0x5f356495u;
	bits = (bits ^ (bits >> 16u)) * 0x7feb352du;
	bits = (bits ^ (bits >> 15u)) * 0x846ca68bu;
	bits = bits ^ (bits >> 16u);
	return float(bits & 0xffffu) / 131070.0;
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(scene_color);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
	float depth = texelFetch(scene_depth, pixel, 0).r;
	float near_distance = settings.depth_parameters.x;
	float far_distance = settings.depth_parameters.y;
	float axial_depth = clamp(-view_position(uv, max(depth, 0.000001)).z, near_distance, far_distance);
	float distance_fraction = (axial_depth - near_distance) / (far_distance - near_distance);
	if (settings.depth_parameters.w < 0.5) {
		distance_fraction *= far_distance / axial_depth;
	}
	float source_depth = depth <= 0.0 ? 1.0 : clamp(distance_fraction, 0.0, 1.0);
	float depth_slice = pow(source_depth, settings.depth_parameters.z);
	float sample_value = textureLod(prefix_volume, vec3(uv, min(depth_slice, 0.9999)), 0.0).r;
	float illumination = settings.light_intensity.w * sample_value;
	illumination = max(0.0, illumination + (pixel_noise(pixel) - 0.25) / 32.0 * min(settings.light_intensity.w, 1.0));
	if (settings.history_parameters.x > 0.0) {
		vec2 old_uv = uv + texelFetch(velocity, pixel, 0).rg;
		if (all(greaterThanEqual(old_uv, vec2(0.0))) && all(lessThan(old_uv, vec2(1.0)))) {
			ivec2 old_pixel = ivec2(old_uv * vec2(size));
			vec2 old = texelFetch(previous_history, old_pixel, 0).rg;
			float accepted = 1.0 - smoothstep(0.0, 0.01, abs(source_depth - old.y));
			illumination = mix(illumination, old.x, accepted * settings.history_parameters.x);
		}
	}
	imageStore(current_history, pixel, vec4(illumination, source_depth, 0.0, 0.0));
	vec4 color = imageLoad(scene_color, pixel);
	color.rgb += settings.light_intensity.rgb * illumination;
	imageStore(scene_color, pixel, color);
}
"""

var _device: RenderingDevice
var _compiled := false
var _shadow_bridge := false
var _integrate_shader := RID()
var _integrate_pipeline := RID()
var _composite_shader := RID()
var _composite_pipeline := RID()
var _sampler := RID()
var _repeater := RID()
var _noise := RID()
var _dummy_shadow := RID()
var _settings_buffers: Array[RID] = []
var _history_frames: Dictionary[RID, int] = {}
var _lock := Mutex.new()
var _direction := Vector3.UP
var _strength := 0.0
var _light := Color.WHITE
var _depth_power := 1.0
var _density := Vector3.ZERO
var _noise_frequency := 1.0
var _noise_drift := Vector3.ZERO
var _wind_rng := RandomNumberGenerator.new()
var _world_offset := Vector3.ZERO
var _last_time := -1.0
var _history_invalidated := true


func _init() -> void:
	effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	access_resolved_color = true
	access_resolved_depth = true
	needs_motion_vectors = true
	_wind_rng.seed = 0x6423A
	_shadow_bridge = ClassDB.class_has_method(&"RenderData", &"get_directional_shadow_data")
	enabled = false
	if RenderingServer.get_current_rendering_method() == "forward_plus":
		_device = RenderingServer.get_rendering_device()


func configure(direction: Vector3, sunlight: Color, sample: Dictionary, intensity_scale: float = 1.0,
		wind: Vector2 = Vector2.ZERO, seconds: float = 0.0, world_offset: Vector3 = Vector3.ZERO) -> void:
	var intensity := maxf(float(sample.volume_intensity) * intensity_scale, 0.0)
	var color := sunlight.lerp(sample.record_volume_color, float(sample.volume_color_contribution))
	var density := Vector3(clampf(float(sample.volume_density), 0.0, 1.0),
			clampf(float(sample.volume_phase_contribution), 0.0, 1.0),
			clampf(float(sample.volume_scattering), -0.98, 0.98))
	var size := maxf(float(sample.get("volume_size", 1.0)), 0.01)
	var speed := wind.normalized() * float(sample.get("volume_wind_speed", 0.0)) * 0.2 * _wind_rng.randf()
	var sink := float(sample.get("volume_fall_speed", 0.0)) * _wind_rng.randf()
	var offset_rate := Vector3(-speed.x, sink, -speed.y) * (METRES_PER_UNIT * size)
	_lock.lock()
	if _last_time >= 0.0:
		_noise_drift += offset_rate * clampf(seconds - _last_time, 0.0, 0.25)
	_last_time = seconds
	var strength := intensity if _shadow_bridge else intensity * LEGACY_FRAME_STRENGTH
	_history_invalidated = _history_invalidated or absf(strength - _strength) > 0.12 or world_offset != _world_offset
	_direction = direction.normalized()
	_strength = strength
	_light = color
	_density = density
	_depth_power = maxf(float(sample.volume_range_factor), 0.05)
	_noise_frequency = 0.0125 / (METRES_PER_UNIT * size)
	_world_offset = world_offset
	_lock.unlock()
	enabled = intensity > 0.0 and is_instance_valid(_device)


func _new_shader(body: String, label: String) -> RID:
	var source := RDShaderSource.new()
	source.source_compute = SETTINGS + body
	var spirv := _device.shader_compile_spirv_from_source(source)
	if not spirv.compile_error_compute.is_empty():
		push_error(label + ": " + spirv.compile_error_compute)
		return RID()
	return _device.shader_create_from_spirv(spirv, label)


func _create_noise() -> RID:
	var noise := FastNoiseLite.new()
	noise.seed = 0x645A5
	noise.noise_type = FastNoiseLite.TYPE_SIMPLEX_SMOOTH
	noise.fractal_type = FastNoiseLite.FRACTAL_NONE
	noise.frequency = 80.0 / float(NOISE_SIZE)
	var texels := PackedByteArray()
	texels.resize(NOISE_SIZE * NOISE_SIZE * NOISE_SIZE)
	var index := 0
	for z in NOISE_SIZE:
		for y in NOISE_SIZE:
			for x in NOISE_SIZE:
				texels[index] = roundi(clampf(0.5 + 0.5 * noise.get_noise_3d(x + 0.2, y, z), 0.0, 1.0) * 255.0)
				index += 1
	var format := RDTextureFormat.new()
	format.format = RenderingDevice.DATA_FORMAT_R8_UNORM
	format.texture_type = RenderingDevice.TEXTURE_TYPE_3D
	format.width = NOISE_SIZE
	format.height = NOISE_SIZE
	format.depth = NOISE_SIZE
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	return _device.texture_create(format, RDTextureView.new(), [texels])


func _prepare() -> bool:
	if _compiled:
		return _integrate_pipeline.is_valid() and _composite_pipeline.is_valid() and _sampler.is_valid() \
				and _repeater.is_valid() and _noise.is_valid() and _dummy_shadow.is_valid()
	_compiled = true
	_integrate_shader = _new_shader(INTEGRATE, "Exterior solar volume")
	_composite_shader = _new_shader(COMPOSITE, "Exterior solar composite")
	if not _integrate_shader.is_valid() or not _composite_shader.is_valid():
		return false
	_integrate_pipeline = _device.compute_pipeline_create(_integrate_shader)
	_composite_pipeline = _device.compute_pipeline_create(_composite_shader)
	var sampling := RDSamplerState.new()
	sampling.mag_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	sampling.min_filter = RenderingDevice.SAMPLER_FILTER_LINEAR
	_sampler = _device.sampler_create(sampling)
	sampling.repeat_u = RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	sampling.repeat_v = RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	sampling.repeat_w = RenderingDevice.SAMPLER_REPEAT_MODE_REPEAT
	_repeater = _device.sampler_create(sampling)
	_noise = _create_noise()
	var empty := RDTextureFormat.new()
	empty.format = RenderingDevice.DATA_FORMAT_R8_UNORM
	empty.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	_dummy_shadow = _device.texture_create(empty, RDTextureView.new(), [PackedByteArray([0])])
	return _prepare()


func _render_callback(callback_type: int, data: RenderData) -> void:
	if callback_type != effect_callback_type or not _prepare():
		return
	var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
	if buffers == null:
		return
	var scene := data.get_render_scene_data()
	var camera := scene.get_cam_transform()
	var frame := Engine.get_frames_drawn()
	_lock.lock()
	var direction := camera.basis.inverse() * _direction
	var intensity := _strength
	var light := _light
	var power := _depth_power
	var optical := _density
	var frequency := _noise_frequency
	var offset := _world_offset + _noise_drift
	var reset := _history_invalidated
	_history_invalidated = false
	_lock.unlock()
	if reset:
		_history_frames.clear()
	var shadow: Dictionary = data.call(&"get_directional_shadow_data", direction) if _shadow_bridge else {}
	for eye in buffers.get_view_count():
		_draw_eye(buffers, scene, eye, camera, offset, frame, direction, light, intensity, optical, power, frequency, shadow)


func _draw_eye(buffers: RenderSceneBuffersRD, scene: RenderSceneData, eye: int, camera: Transform3D,
		offset: Vector3, frame: int, direction: Vector3, light: Color, intensity: float, optical: Vector3,
		power: float, frequency: float, shadow: Dictionary) -> void:
	var color := buffers.get_color_layer(eye)
	var depth := buffers.get_depth_layer(eye)
	if not color.is_valid() or not depth.is_valid():
		return
	var velocity := buffers.get_velocity_layer(eye)
	var history_a := _history_texture(buffers, &"history_a", eye)
	var history_b := _history_texture(buffers, &"history_b", eye)
	var prefix := _volume_texture(buffers, eye)
	if not history_a.is_valid() or not history_b.is_valid() or not prefix.is_valid():
		return
	var history_ready: bool = velocity.is_valid() and _history_frames.get(history_a, -2) == frame - 1
	if not velocity.is_valid():
		velocity = _dummy_shadow
	for stale: RID in _history_frames.keys():
		if not _device.texture_is_valid(stale):
			_history_frames.erase(stale)
	var projection := scene.get_view_projection(eye)
	var inverse := projection.inverse()
	var far := inverse * Vector4(0, 0, 0, 1)
	var distance := maxf(SOURCE_NEAR_DISTANCE + 0.01, -far.z / maxf(far.w, 0.00000001))
	var eye_offset := scene.get_view_eye_offset(eye)
	var frequency_origin := (camera.origin + camera.basis * eye_offset + offset) * frequency
	var noise_origin := Vector3(fposmod(frequency_origin.x, 1.0), fposmod(frequency_origin.y, 1.0), fposmod(frequency_origin.z, 1.0))
	var values := PackedFloat32Array()
	_append_matrix(values, inverse)
	for axis in [camera.basis.x, camera.basis.y, camera.basis.z, noise_origin]:
		values.append_array(PackedFloat32Array([axis.x, axis.y, axis.z, 0.0]))
	values.append_array(PackedFloat32Array([
		direction.x, direction.y, direction.z, optical.z,
		light.r, light.g, light.b, intensity,
		SOURCE_NEAR_DISTANCE, distance, power, float(projection.is_orthogonal()),
		optical.x, optical.y, frequency, float(frame & 7),
		TEMPORAL_WEIGHT if history_ready else 0.0, 0.0, 0.0, 0.0,
		eye_offset.x, eye_offset.y, eye_offset.z, 0.0,
	]))
	var matrices: Array = shadow.get("matrices", [])
	var rects: Array = shadow.get("atlas_rects", [])
	for cascade in 4:
		_append_matrix(values, matrices[cascade] if cascade < matrices.size() else Projection())
	for cascade in 4:
		var rect: Rect2 = rects[cascade] if cascade < rects.size() else Rect2()
		values.append_array(PackedFloat32Array([rect.position.x, rect.position.y, rect.end.x, rect.end.y]))
	var splits: Vector4 = shadow.get("splits", Vector4.ZERO)
	var fade: Vector2 = shadow.get("fade", Vector2.ZERO)
	values.append_array(PackedFloat32Array([splits.x, splits.y, splits.z, splits.w,
		float(shadow.get("opacity", 0.0)), fade.x, fade.y, float(matrices.size())]))
	var bytes := values.to_byte_array()
	if eye >= _settings_buffers.size():
		_settings_buffers.append(_device.uniform_buffer_create(bytes.size(), bytes))
	else:
		_device.buffer_update(_settings_buffers[eye], 0, bytes.size(), bytes)
	var settings_rid := _settings_buffers[eye]
	var atlas: RID = shadow.get("texture", _dummy_shadow)
	var integration_bindings := UniformSetCacheRD.get_cache(_integrate_shader, 0, [
		_uniform(0, RenderingDevice.UNIFORM_TYPE_UNIFORM_BUFFER, settings_rid),
		_uniform(1, RenderingDevice.UNIFORM_TYPE_IMAGE, prefix),
		_uniform(2, RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, _noise, _repeater),
		_uniform(3, RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, atlas, _sampler),
	])
	var even_frame := (frame & 1) == 0
	var composite_bindings := UniformSetCacheRD.get_cache(_composite_shader, 0, [
		_uniform(0, RenderingDevice.UNIFORM_TYPE_UNIFORM_BUFFER, settings_rid),
		_uniform(1, RenderingDevice.UNIFORM_TYPE_IMAGE, color),
		_uniform(2, RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, depth, _sampler),
		_uniform(3, RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, prefix, _sampler),
		_uniform(4, RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, history_b if even_frame else history_a, _sampler),
		_uniform(5, RenderingDevice.UNIFORM_TYPE_IMAGE, history_a if even_frame else history_b),
		_uniform(6, RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, velocity, _sampler),
	])
	if not integration_bindings.is_valid() or not composite_bindings.is_valid():
		return
	var size := buffers.get_internal_size()
	var list := _device.compute_list_begin()
	_device.compute_list_bind_compute_pipeline(list, _integrate_pipeline)
	_device.compute_list_bind_uniform_set(list, integration_bindings, 0)
	_device.compute_list_dispatch(list, ceili(GRID.x / 8.0), ceili(GRID.y / 8.0), 1)
	_device.compute_list_add_barrier(list)
	_device.compute_list_bind_compute_pipeline(list, _composite_pipeline)
	_device.compute_list_bind_uniform_set(list, composite_bindings, 0)
	_device.compute_list_dispatch(list, ceili(size.x / 8.0), ceili(size.y / 8.0), 1)
	_device.compute_list_end()
	_history_frames[history_a] = frame


func _history_texture(buffers: RenderSceneBuffersRD, name: StringName, eye: int) -> RID:
	if not buffers.has_texture(CONTEXT, name):
		buffers.create_texture(CONTEXT, name, RenderingDevice.DATA_FORMAT_R16G16_SFLOAT, TEXTURE_USAGE,
				RenderingDevice.TEXTURE_SAMPLES_1, buffers.get_internal_size(), buffers.get_view_count(), 1, true, false)
	return buffers.get_texture_slice(CONTEXT, name, eye, 0, 1, 1)


func _volume_texture(buffers: RenderSceneBuffersRD, eye: int) -> RID:
	var name := StringName("prefix_%d" % eye)
	if not buffers.has_texture(CONTEXT, name):
		var format := RDTextureFormat.new()
		format.format = RenderingDevice.DATA_FORMAT_R16_SFLOAT
		format.texture_type = RenderingDevice.TEXTURE_TYPE_3D
		format.width = GRID.x
		format.height = GRID.y
		format.depth = GRID.z
		format.usage_bits = TEXTURE_USAGE
		buffers.create_texture_from_format(CONTEXT, name, format, RDTextureView.new(), true)
	return buffers.get_texture(CONTEXT, name)


func _append_matrix(output: PackedFloat32Array, matrix: Projection) -> void:
	for axis in [matrix.x, matrix.y, matrix.z, matrix.w]:
		output.append_array(PackedFloat32Array([axis.x, axis.y, axis.z, axis.w]))


func _uniform(index: int, kind: RenderingDevice.UniformType, resource: RID, sampler: RID = RID()) -> RDUniform:
	var uniform := RDUniform.new()
	uniform.binding = index
	uniform.uniform_type = kind
	if sampler.is_valid():
		uniform.add_id(sampler)
	uniform.add_id(resource)
	return uniform


func _notification(what: int) -> void:
	if what != NOTIFICATION_PREDELETE or not is_instance_valid(_device):
		return
	for rid in [_integrate_pipeline, _composite_pipeline, _integrate_shader, _composite_shader, _sampler, _repeater, _noise, _dummy_shadow] + _settings_buffers:
		if rid.is_valid():
			_device.free_rid(rid)
