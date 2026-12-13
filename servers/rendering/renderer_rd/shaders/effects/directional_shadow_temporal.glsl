#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D raw_mask;
layout(set = 0, binding = 1) uniform sampler2D previous_mask;
layout(set = 0, binding = 2) uniform sampler2D camera_depth;
layout(rgba8, set = 0, binding = 3) uniform restrict writeonly image2D stabilized_mask;

layout(push_constant, std430) uniform Params {
	mat4 previous_from_current;
	ivec2 size;
	uint eligible_lights;
	uint pad;
} params;

uint depth_code(vec4 value) {
	uvec2 bytes = uvec2(round(value.ba * 255.0));
	return bytes.x + (bytes.y << 8u);
}

bool include_neighbor_range(ivec2 pixel, uint center_depth, inout vec2 minimum, inout vec2 maximum) {
	vec4 neighbor = texelFetch(raw_mask, pixel, 0);
	uint neighbor_depth = depth_code(neighbor);
	// Ignore unrelated surfaces. This clamps history, and never averages neighboring values.
	if (neighbor_depth != 0u && abs(int(neighbor_depth) - int(center_depth)) <= 10) {
		minimum = min(minimum, neighbor.rg);
		maximum = max(maximum, neighbor.rg);
		return true;
	}
	return false;
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, params.size))) {
		return;
	}

	vec4 current = texelFetch(raw_mask, pixel, 0);
	uint current_code = depth_code(current);
	if (params.eligible_lights == 0u || current_code == 0u ||
			any(lessThan(pixel, ivec2(1))) || any(greaterThanEqual(pixel, params.size - ivec2(1)))) {
		imageStore(stabilized_mask, pixel, current);
		return;
	}

	vec2 uv = (vec2(pixel) + 0.5) / vec2(params.size);
	float depth = texelFetch(camera_depth, pixel, 0).r;
	vec4 projected = params.previous_from_current * vec4(uv * 2.0 - 1.0, depth, 1.0);
	if (projected.w <= 0.0) {
		imageStore(stabilized_mask, pixel, current);
		return;
	}
	vec3 previous_ndc = projected.xyz / projected.w;
	vec2 previous_uv = previous_ndc.xy * 0.5 + 0.5;
	if (any(lessThan(previous_uv, vec2(0.0))) || any(greaterThanEqual(previous_uv, vec2(1.0))) ||
			previous_ndc.z <= 0.0 || previous_ndc.z > 1.0) {
		imageStore(stabilized_mask, pixel, current);
		return;
	}

	ivec2 previous_pixel = ivec2(previous_uv * vec2(params.size));
	vec4 history = texelFetch(previous_mask, previous_pixel, 0);
	uint previous_code = depth_code(history);
	uint expected_code = 1u + uint(round(previous_ndc.z * 65534.0));
	if (previous_code == 0u || abs(int(previous_code) - int(expected_code)) > 3) {
		imageStore(stabilized_mask, pixel, current);
		return;
	}

	vec2 minimum = current.rg;
	vec2 maximum = current.rg;
	uint matching_neighbors = uint(include_neighbor_range(pixel - ivec2(1, 0), current_code, minimum, maximum));
	matching_neighbors += uint(include_neighbor_range(pixel + ivec2(1, 0), current_code, minimum, maximum));
	matching_neighbors += uint(include_neighbor_range(pixel - ivec2(0, 1), current_code, minimum, maximum));
	matching_neighbors += uint(include_neighbor_range(pixel + ivec2(0, 1), current_code, minimum, maximum));

	for (uint i = 0u; i < 2u; ++i) {
		if ((params.eligible_lights & (1u << i)) != 0u) {
			float delta = abs(current[i] - history[i]);
			float weight = 0.48 * (1.0 - smoothstep(0.15, 0.48, delta));
			float slack = 0.0;
			if (matching_neighbors == 4u && delta < 0.1875) {
				// Retain a small amount of valid history when a low-contrast edge vanishes from this surface.
				float flat_neighborhood = 1.0 - smoothstep(4.0 / 255.0, 24.0 / 255.0, maximum[i] - minimum[i]);
				float weak_change = 1.0 - smoothstep(0.0625, 0.1875, delta);
				slack = (12.0 / 255.0) * flat_neighborhood * weak_change;
			}
			float bounded_history = clamp(history[i], minimum[i] - slack, maximum[i] + slack);
			current[i] = mix(current[i], bounded_history, weight);
		}
	}
	imageStore(stabilized_mask, pixel, current);
}
