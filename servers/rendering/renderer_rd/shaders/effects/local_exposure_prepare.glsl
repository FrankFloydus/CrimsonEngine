#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D source;
layout(r16f, set = 1, binding = 0) uniform restrict writeonly image2D destination;

layout(push_constant, std430) uniform Params {
	ivec2 source_size;
	ivec2 reduced_size;
	float gaussian_sigma;
	uint blur_axis;
} params;

int reflect_coordinate(int coordinate, int extent) {
	int wrapped = coordinate % (2 * extent);
	wrapped = wrapped < 0 ? wrapped + 2 * extent : wrapped;
	return wrapped < extent ? wrapped : 2 * extent - wrapped - 1;
}

#ifdef REDUCE_BLOCK
shared float lane_sum[64];

float read_quad(ivec2 origin) {
	ivec2 first = origin;
	ivec2 second = origin + 1;
	if (any(greaterThanEqual(second, params.source_size))) {
		ivec2 period = max(2 * (params.source_size - 1), ivec2(1));
		ivec2 a = first % period;
		ivec2 b = second % period;
		first = min(a, period - a);
		second = min(b, period - b);
	}
	vec2 uv = (0.5 * vec2(first + second) + 0.5) / vec2(params.source_size);
	return dot(max(textureLod(source, uv, 0.0).rgb, vec3(0.0)), vec3(1.0 / 3.0));
}

void main() {
	uint lane = gl_LocalInvocationIndex;
	ivec2 origin = ivec2(gl_WorkGroupID.xy) * 32 + ivec2(gl_LocalInvocationID.xy) * 2;
	lane_sum[lane] = read_quad(origin) + read_quad(origin + ivec2(16, 0)) + read_quad(origin + ivec2(0, 16)) + read_quad(origin + ivec2(16));
	barrier();
	for (uint step = 32u; step != 0u; step >>= 1u) {
		if (lane < step) {
			lane_sum[lane] += lane_sum[lane + step];
		}
		barrier();
	}
	if (lane == 0u) {
		imageStore(destination, ivec2(gl_WorkGroupID.xy), vec4(log2(max(lane_sum[0] / 256.0, exp2(-10.0)))));
	}
}
#else
void main() {
	ivec2 position = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(position, params.reduced_size))) {
		return;
	}
	int radius = int(ceil(params.gaussian_sigma * 3.0));
	float denominator = 2.0 * params.gaussian_sigma * params.gaussian_sigma;
	float sum = 0.0;
	float weights = 0.0;
	for (int tap = -radius; tap <= radius; ++tap) {
		ivec2 neighbor = position;
		neighbor[params.blur_axis] = reflect_coordinate(position[params.blur_axis] + tap, params.reduced_size[params.blur_axis]);
		float weight = exp(-float(tap * tap) / denominator);
		sum += weight * texelFetch(source, neighbor, 0).r;
		weights += weight;
	}
	imageStore(destination, position, vec4(sum / weights));
}
#endif
