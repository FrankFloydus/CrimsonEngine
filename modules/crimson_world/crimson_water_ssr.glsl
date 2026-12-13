#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba16f, set = 0, binding = 2) uniform writeonly image2D reflection_output;

#ifdef MODE_TRACE

layout(set = 0, binding = 0) uniform sampler2D scene_depth;
layout(set = 0, binding = 1) uniform sampler2D scene_color;
layout(rgba32f, set = 0, binding = 4) uniform writeonly image2D reflection_camera;

layout(set = 0, binding = 3, std140) uniform TraceParameters {
	mat4 projection;
	mat4 inv_projection;
	mat4 water_from_view;
	vec4 extent_near_far;
	vec4 eye_projection_x;
	vec4 right_projection_y;
	vec4 backward_valid;
} params;

const int COARSE_STEPS = 15;
const int FINE_STEPS = 16;
const float TRACE_RADIUS = 0.4;
const float DEVICE_DEPTH_THICKNESS = 0.001;
const float PATH_FADE = 2.5;

vec4 unproject(vec2 uv, float depth) {
	return params.inv_projection * vec4(uv * 2.0 - 1.0, depth, 1.0);
}

bool inside_viewport(vec2 uv) {
	return all(greaterThanEqual(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)));
}

vec4 trace_reflection(vec2 uv) {
	// Intersect the nominal water plane against the resolved opaque depth.
	vec4 far_h = unproject(uv, 0.0);
	vec4 near_h = far_h + params.inv_projection[2];
	if (abs(far_h.w) < 1e-8 || abs(near_h.w) < 1e-8) {
		return vec4(0.0);
	}
	vec3 near_view = near_h.xyz / near_h.w;
	vec3 view_segment = far_h.xyz / far_h.w - near_view;
	vec3 near_water = (params.water_from_view * vec4(near_view, 1.0)).xyz;
	vec3 water_segment = (params.water_from_view * vec4(view_segment, 0.0)).xyz;
	if (params.water_from_view[3].y <= 0.0 || near_water.y <= 0.0 || water_segment.y >= -1e-6) {
		return vec4(0.0);
	}
	float water_fraction = -near_water.y / water_segment.y;
	vec2 water_xz = near_water.xz + water_segment.xz * water_fraction;
	if (water_fraction >= 1.0 || any(lessThan(water_xz, vec2(0.0))) || any(greaterThanEqual(water_xz, params.extent_near_far.xy))) {
		return vec4(0.0);
	}
	vec3 water_view = near_view + view_segment * water_fraction;
	vec4 water_clip = params.projection * vec4(water_view, 1.0);
	float water_depth = water_clip.z / water_clip.w;
	if (textureLod(scene_depth, uv, 0.0).r > water_depth + 1e-6) {
		return vec4(0.0);
	}

	// Transform the plane normal by the inverse transpose, also for scaled terrain.
	vec3 view_up = normalize(vec3(params.water_from_view[0].y, params.water_from_view[1].y, params.water_from_view[2].y));
	vec3 ray = reflect(normalize(view_segment), view_up);
	float ray_distance = params.extent_near_far.w;
	if (ray.z > 1e-6) {
		ray_distance = min(ray_distance, (-params.extent_near_far.z - water_view.z) / ray.z);
	} else if (ray.z < -1e-6) {
		ray_distance = min(ray_distance, (-params.extent_near_far.w - water_view.z) / ray.z);
	}
	if (ray_distance <= 0.0) {
		return vec4(0.0);
	}
	vec4 ray_clip = params.projection * vec4(water_view + ray * ray_distance, 1.0);
	vec3 ray_ndc = ray_clip.xyz / ray_clip.w;
	vec2 uv_segment = ray_ndc.xy * 0.5 + 0.5 - uv;
	float uv_length = length(uv_segment);
	// The resolved texture and corrected projection both use a downward screen Y axis.
	if (uv_length < 1e-5 || uv_segment.y > 0.0 || ray_ndc.z > water_depth) {
		return vec4(0.0);
	}
	float interval = min(1.0, TRACE_RADIUS / uv_length);
	float coarse_stride = interval / float(COARSE_STEPS + 1);
	vec2 uv_step = uv_segment * coarse_stride;
	float depth_step = (ray_ndc.z - water_depth) * coarse_stride;

	// Scene depth grows towards the camera in reverse Z. The first crossing
	// brackets a possible hit between successive coarse samples.
	for (int coarse = 1; coarse <= COARSE_STEPS; ++coarse) {
		vec2 coarse_uv = uv + uv_step * float(coarse);
		if (!inside_viewport(coarse_uv)) {
			break;
		}
		float coarse_depth = water_depth + depth_step * float(coarse);
		if (textureLod(scene_depth, coarse_uv, 0.0).r <= max(coarse_depth, 0.0)) {
			continue;
		}
		for (int fine = 0; fine < FINE_STEPS; ++fine) {
			float offset = float(coarse - 1) + float(fine) / float(FINE_STEPS);
			vec2 hit_uv = uv + uv_step * offset;
			float surface_depth = textureLod(scene_depth, hit_uv, 0.0).r;
			float thickness = surface_depth - (water_depth + depth_step * offset);
			if (surface_depth <= 0.0 || thickness <= 0.0 || thickness >= DEVICE_DEPTH_THICKNESS) {
				continue;
			}
			vec4 hit_view = unproject(hit_uv, surface_depth);
			if ((params.water_from_view * hit_view).y <= 0.0) {
				continue;
			}
			vec2 radial = hit_uv * 2.0 - 1.0;
			float coverage = clamp(1.0 - dot(radial, radial), 0.0, 1.0);
			coverage *= max(0.0, 1.0 - PATH_FADE * length(hit_uv - uv));
			if (coverage > 0.0) {
				return vec4(textureLod(scene_color, hit_uv, 0.0).rgb, coverage);
			}
		}
		break;
	}
	return vec4(0.0);
}

#endif // MODE_TRACE

#ifdef MODE_BLUR

layout(set = 0, binding = 0) uniform sampler2D reflection_input;
layout(push_constant, std430) uniform BlurParameters {
	ivec2 direction;
} blur;

vec4 filter_reflection(ivec2 pixel, ivec2 size) {
	const float weights[5] = float[5](0.202360, 0.179044, 0.124009, 0.067234, 0.028532);
	ivec2 last_pixel = size - ivec2(1);
	vec4 reflection = texelFetch(reflection_input, pixel, 0) * weights[0];
	for (int tap = 1; tap < 5; ++tap) {
		ivec2 offset = blur.direction * (tap * 2);
		vec4 before = texelFetch(reflection_input, clamp(pixel - offset, ivec2(0), last_pixel), 0);
		vec4 after = texelFetch(reflection_input, clamp(pixel + offset, ivec2(0), last_pixel), 0);
		reflection += (before + after) * weights[tap];
	}
	return reflection;
}

#endif // MODE_BLUR

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(reflection_output);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
#ifdef MODE_TRACE
	if (all(equal(pixel, ivec2(0)))) {
		imageStore(reflection_camera, ivec2(0, 0), params.eye_projection_x);
		imageStore(reflection_camera, ivec2(1, 0), params.right_projection_y);
		imageStore(reflection_camera, ivec2(2, 0), params.backward_valid);
	}
	vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
	imageStore(reflection_output, pixel, trace_reflection(uv));
#else
	imageStore(reflection_output, pixel, filter_reflection(pixel, size));
#endif
}
