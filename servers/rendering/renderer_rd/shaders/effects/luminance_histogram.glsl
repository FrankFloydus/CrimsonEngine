#[compute]

#version 450

#VERSION_DEFINES

#define BIN_COUNT 64u

const float MIDDLE_GRAY = 0.18;
const float FIRST_EV = -10.0;
const float LAST_EV = 20.0;
const float BIN_EV_WIDTH = (LAST_EV - FIRST_EV) / float(BIN_COUNT - 1u);
const float LOW_PERCENTILE = 0.10;
const float HIGH_PERCENTILE = 0.90;
const uint SAMPLE_MASS = 1024u;

layout(push_constant, std430) uniform Params {
	ivec2 source_size;
	uint sample_stride;
	uint tile_count;
	float minimum_white_luminance;
	float maximum_white_luminance;
	float compensation_ev;
	float step_seconds;
	float bright_speed;
	float dark_speed;
	uint immediate;
	uint padding;
} params;

#ifdef HISTOGRAM_BUILD
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(set = 0, binding = 0) uniform sampler2D hdr_source;
layout(set = 1, binding = 0, std430) restrict writeonly buffer TileBins {
	uint values[];
} tile_bins;

shared uint tile_mass[BIN_COUNT];

uvec2 sample_position(uvec2 sample_index, uvec2 start) {
	uvec2 extent = min(uvec2(params.sample_stride), uvec2(params.source_size) - start);
	if (params.sample_stride == 1u) {
		return start;
	}
	// Fixed phase per cell prevents periodic geometry from matching a regular sample lattice.
	uint hash = sample_index.x * 1597334677u ^ sample_index.y * 3812015801u;
	hash = (hash ^ (hash >> 16u)) * 0x7feb352du;
	hash = (hash ^ (hash >> 15u)) * 0x846ca68bu;
	hash ^= hash >> 16u;
	return start + uvec2(hash, hash >> 16u) % extent;
}

void add_sample(uvec2 sample_index) {
	uvec2 start = sample_index * params.sample_stride;
	if (any(greaterThanEqual(start, uvec2(params.source_size)))) {
		return;
	}
	vec3 rgb = texelFetch(hdr_source, ivec2(sample_position(sample_index, start)), 0).rgb;
	if (any(isnan(rgb))) {
		return;
	}
	float luminance = dot(max(rgb, vec3(0.0)), vec3(1.0 / 3.0));
	float ev = clamp(log2(max(luminance, exp2(FIRST_EV))), FIRST_EV, LAST_EV);
	float position = (ev - FIRST_EV) / BIN_EV_WIDTH;
	uint left_bin = min(uint(position), BIN_COUNT - 1u);
	uint right_mass = left_bin < BIN_COUNT - 1u ? 2u * uint(round(fract(position) * float(SAMPLE_MASS / 2u))) : 0u;
	uint left_mass = SAMPLE_MASS - right_mass;
	// Integer half-sample units keep the first-bin influence exact on both GPU APIs.
	left_mass = left_bin == 0u ? left_mass / 2u : left_mass;
	if (left_mass != 0u) {
		atomicAdd(tile_mass[left_bin], left_mass);
	}
	if (right_mass != 0u) {
		atomicAdd(tile_mass[left_bin + 1u], right_mass);
	}
}

void main() {
	uint lane = gl_LocalInvocationIndex;
	tile_mass[lane] = 0u;
	barrier();
	// A lane covers four samples from a 16x16 tile. Group rows never overlap.
	uvec2 base = gl_WorkGroupID.xy * 16u + gl_LocalInvocationID.xy;
	add_sample(base);
	add_sample(base + uvec2(8u, 0u));
	add_sample(base + uvec2(0u, 8u));
	add_sample(base + uvec2(8u, 8u));
	barrier();
	uint tile_index = gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x;
	tile_bins.values[tile_index * BIN_COUNT + lane] = tile_mass[lane];
}
#else
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(set = 0, binding = 0, std430) restrict readonly buffer TileBins {
	uint values[];
} tile_bins;
layout(r32f, set = 1, binding = 0) uniform restrict writeonly image2D destination;
layout(set = 2, binding = 0) uniform sampler2D previous;
layout(set = 3, binding = 0) uniform sampler2D compensation_lut;
#ifdef HISTOGRAM_LOCAL_EXPOSURE
layout(r32f, set = 4, binding = 0) uniform restrict writeonly image2D local_compensation;
#endif

shared uint merged[BIN_COUNT];

float resolve_trimmed_luminance() {
	uint total = 0u;
	for (uint index = 0u; index < BIN_COUNT; ++index) {
		total += merged[index];
	}
	if (total == 0u) {
		return params.minimum_white_luminance;
	}

	float low_cut = float(total) * LOW_PERCENTILE;
	float high_cut = float(total) * HIGH_PERCENTILE;
	float accumulated_mass = 0.0;
	float accepted_mass = 0.0;
	float accumulated_ev = 0.0;
	for (uint index = 0u; index < BIN_COUNT; ++index) {
		float bin_mass = float(merged[index]);
		if (bin_mass == 0.0) {
			continue;
		}
		float next_mass = accumulated_mass + bin_mass;
		float accepted = max(0.0, min(high_cut, next_mass) - max(low_cut, accumulated_mass));
		accumulated_ev += accepted * (FIRST_EV + float(index) * BIN_EV_WIDTH);
		accepted_mass += accepted;
		accumulated_mass = next_mass;
		if (accumulated_mass >= high_cut) {
			break;
		}
	}
	return exp2(accumulated_ev / accepted_mass);
}

float resolve_compensation(float measured) {
	float measured_ev = log2(measured / MIDDLE_GRAY);
	float point = clamp((measured_ev - FIRST_EV) / (LAST_EV - FIRST_EV), 0.0, 1.0);
	float samples = float(textureSize(compensation_lut, 0).x);
	float center = (point * (samples - 1.0) + 0.5) / samples;
	return textureLod(compensation_lut, vec2(center, 0.5), 0.0).r * exp2(params.compensation_ev);
}

float exponential_weight(float stops) {
	// Use a short expansion near zero, where subtracting exp2 from one loses precision.
	const float logarithm_of_two = 0.69314718056;
	float x = logarithm_of_two * stops;
	if (abs(x) < 0.001) {
		return x * (1.0 - x * (0.5 - x / 6.0));
	}
	return 1.0 - exp2(-stops);
}

float adapt_white_luminance(float target, float previous_white) {
	const float transition = 1.5;
	const float reference_step = 1.0 / 60.0;
	float previous_ev = log2(previous_white);
	float difference = log2(target) - previous_ev;
	float speed = difference > 0.0 ? params.bright_speed : params.dark_speed;
	if (speed < 0.000001 || params.step_seconds <= 0.0) {
		return previous_white;
	}
	float step_ev = min(abs(difference), speed * params.step_seconds);
	if (abs(difference) <= transition) {
		float normalized_slope = reference_step * speed / (transition * exponential_weight(reference_step * speed));
		step_ev = abs(difference) * min(1.0, exponential_weight(params.step_seconds * speed) * normalized_slope);
	}
	return exp2(previous_ev + sign(difference) * step_ev);
}

float effective_luminance(float measured, float history, float compensation) {
	float target = clamp(measured / MIDDLE_GRAY, params.minimum_white_luminance, params.maximum_white_luminance);
	float white = target;
	if (params.immediate == 0u) {
		// R32 history stores the effective denominator. Pull current compensation out for adaptation.
		float previous_white = history > 0.0 && !isinf(history) ? history * compensation / MIDDLE_GRAY : compensation;
		white = adapt_white_luminance(target, previous_white);
	}
	white = clamp(white, params.minimum_white_luminance, params.maximum_white_luminance);
	return MIDDLE_GRAY * max(0.0001, white) / compensation;
}

void main() {
	uint bin_index = gl_LocalInvocationIndex;
	uint sum = 0u;
	for (uint tile = 0u; tile < params.tile_count; ++tile) {
		sum += tile_bins.values[tile * BIN_COUNT + bin_index];
	}
	merged[bin_index] = sum;
	barrier();
	if (bin_index == 0u) {
		float measured = resolve_trimmed_luminance();
		float history = texelFetch(previous, ivec2(0), 0).r;
		float compensation = resolve_compensation(measured);
		imageStore(destination, ivec2(0), vec4(effective_luminance(measured, history, compensation)));
#ifdef HISTOGRAM_LOCAL_EXPOSURE
		imageStore(local_compensation, ivec2(0), vec4(compensation));
#endif
	}
}
#endif
