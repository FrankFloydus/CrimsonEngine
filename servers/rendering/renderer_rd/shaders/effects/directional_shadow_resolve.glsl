#[compute]

#version 450

#VERSION_DEFINES

#include "../light_data_inc.glsl"
#include "../directional_fixed_mask_inc.glsl"

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D camera_depth;
layout(set = 0, binding = 1) uniform texture2D directional_atlas;
layout(set = 0, binding = 2) uniform sampler shadow_compare;
layout(set = 0, binding = 3, std140) uniform DirectionalLights {
	DirectionalLightData data[2];
} lights;
layout(rgba8, set = 0, binding = 4) uniform restrict writeonly image2D mask_image;

layout(push_constant, std430) uniform Params {
	mat4 inv_projection;
	vec4 projection_depth;
	ivec2 size;
	uint light_count;
	uint use_receiver_normal;
} params;

vec3 unproject(ivec2 pixel, float depth) {
	vec2 uv = (vec2(pixel) + 0.5) / vec2(params.size);
	vec4 homogeneous = params.inv_projection * vec4(uv * 2.0 - 1.0, depth, 1.0);
	return homogeneous.xyz / homogeneous.w;
}

vec3 relative_position(ivec2 pixel, vec3 center) {
	float depth = texelFetch(camera_depth, pixel, 0).r;
	if (depth == 0.0) {
		return vec3(0.0, 0.0, 1e5);
	}
	return unproject(pixel, depth) - center;
}

float project_depth(float z) {
	return (params.projection_depth.x * z + params.projection_depth.y) /
			(params.projection_depth.z * z + params.projection_depth.w);
}

float resolve_split(uint light_index, vec3 vertex, vec3 normal, int split, mat4 matrix, vec2 texel_size) {
	vec3 direction = lights.data[light_index].shadow_direction.xyz;
	vec3 depth_bias = direction * lights.data[light_index].shadow_bias[split];
	vec4 coordinate;
	if (params.use_receiver_normal != 0u) {
		vec3 normal_bias = normal * ((1.0 - max(0.0, dot(direction, -normal))) *
				lights.data[light_index].shadow_normal_bias[split]);
		normal_bias -= direction * dot(direction, normal_bias);
		coordinate = matrix * vec4(vertex + depth_bias + normal_bias, 1.0);
	} else {
		// Use only the cascade's light-depth offset. Keep the receiver's XY projection exact.
		coordinate = matrix * vec4(vertex, 1.0);
		coordinate.z += (matrix * vec4(depth_bias, 0.0)).z;
	}
	return sample_fixed_directional_mask(directional_atlas, shadow_compare, coordinate.xyz / coordinate.w, texel_size);
}

float resolve_light(uint index, vec3 vertex, vec3 normal, float depth, vec2 texel_size) {
	if (lights.data[index].shadow_opacity <= 0.001 || lights.data[index].softshadow_angle > 0.0) {
		return 1.0;
	}
	vec4 split = lights.data[index].shadow_split_offsets;
	float view_depth = -vertex.z;
	int cascade;
	float visibility;
	if (view_depth < split.x || split.y <= 0.0) {
		cascade = 0;
		visibility = resolve_split(index, vertex, normal, 0, lights.data[index].shadow_matrix1, texel_size);
	} else if (view_depth < split.y || split.z <= 0.0) {
		cascade = 1;
		visibility = resolve_split(index, vertex, normal, 1, lights.data[index].shadow_matrix2, texel_size);
	} else if (view_depth < split.z) {
		cascade = 2;
		visibility = resolve_split(index, vertex, normal, 2, lights.data[index].shadow_matrix3, texel_size);
	} else {
		return resolve_split(index, vertex, normal, 3, lights.data[index].shadow_matrix4, texel_size);
	}
	float split_end = split[cascade];
	float overlap_begin = max(0.9 * split_end, cascade > 0 ? split[cascade - 1] : 0.0);
	if (!lights.data[index].blend_splits || split[cascade + 1] <= split_end || view_depth <= overlap_begin) {
		return visibility;
	}

	float blend = 1.0 - smoothstep(project_depth(-split_end), project_depth(-overlap_begin), depth);
	if (blend <= 0.0) {
		return visibility;
	}
	float next_visibility;
	if (cascade == 0) {
		next_visibility = resolve_split(index, vertex, normal, 1, lights.data[index].shadow_matrix2, texel_size);
	} else if (cascade == 1) {
		next_visibility = resolve_split(index, vertex, normal, 2, lights.data[index].shadow_matrix3, texel_size);
	} else {
		next_visibility = resolve_split(index, vertex, normal, 3, lights.data[index].shadow_matrix4, texel_size);
	}
	return mix(visibility, next_visibility, blend);
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, params.size))) {
		return;
	}

	float depth = texelFetch(camera_depth, pixel, 0).r;
	if (depth <= 0.0 || any(lessThan(pixel, ivec2(1))) || any(greaterThanEqual(pixel, params.size - ivec2(1)))) {
		imageStore(mask_image, pixel, vec4(0.0));
		return;
	}

	vec3 vertex = unproject(pixel, depth);
	vec3 normal = vec3(0.0);
	if (params.use_receiver_normal != 0u) {
		vec3 left = -relative_position(pixel - ivec2(1, 0), vertex);
		vec3 right = relative_position(pixel + ivec2(1, 0), vertex);
		vec3 top = -relative_position(pixel - ivec2(0, 1), vertex);
		vec3 bottom = relative_position(pixel + ivec2(0, 1), vertex);
		vec3 dx = abs(left.z) < abs(right.z) ? left : right;
		vec3 dy = abs(top.z) < abs(bottom.z) ? top : bottom;
		normal = cross(dx, dy);
		float normal_size = length(normal);
		float usable_depth_delta = max(0.02, abs(vertex.z) * 0.025);
		if (abs(dx.z) > usable_depth_delta || abs(dy.z) > usable_depth_delta || normal_size < 1e-10) {
			imageStore(mask_image, pixel, vec4(0.0));
			return;
		}
		normal /= normal_size;
		normal *= normal.z < 0.0 ? -1.0 : 1.0;
	}

	vec2 texel_size = 1.0 / vec2(textureSize(sampler2DShadow(directional_atlas, shadow_compare), 0));
	vec2 visibility = vec2(1.0);
	for (uint index = 0u; index < params.light_count; ++index) {
		visibility[index] = resolve_light(index, vertex, normal, depth, texel_size);
	}
	uint depth_code = 1u + uint(round(clamp(depth, 0.0, 1.0) * 65534.0));
	vec2 depth_bytes = vec2(depth_code & 255u, depth_code >> 8u) / 255.0;
	imageStore(mask_image, pixel, vec4(visibility, depth_bytes));
}
