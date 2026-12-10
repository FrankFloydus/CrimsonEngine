#[compute]

#version 450

#VERSION_DEFINES

#define BLOCK_SIZE 8

layout(local_size_x = BLOCK_SIZE, local_size_y = BLOCK_SIZE, local_size_z = 1) in;

shared float tmp_data[BLOCK_SIZE * BLOCK_SIZE];

#ifdef READ_TEXTURE

//use for main texture
layout(set = 0, binding = 0) uniform sampler2D source_texture;

#else

//use for intermediate textures
layout(r32f, set = 0, binding = 0) uniform restrict readonly image2D source_luminance;

#endif

layout(r32f, set = 1, binding = 0) uniform restrict writeonly image2D dest_luminance;

#ifdef WRITE_LUMINANCE
layout(set = 2, binding = 0) uniform sampler2D prev_luminance;
#endif

layout(push_constant, std430) uniform Params {
	ivec2 source_size;
	float max_luminance;
	float min_luminance;
	float exposure_adjust;
	float bright_scene_ev_step;
	float dark_scene_ev_step;
	uint set_immediate;
	uint source_pixel_count;
}
params;

void main() {
	uint t = gl_LocalInvocationID.y * BLOCK_SIZE + gl_LocalInvocationID.x;
	ivec2 pos = ivec2(gl_GlobalInvocationID.xy);

	if (all(lessThan(pos, params.source_size))) {
#ifdef READ_TEXTURE
		vec3 v = texelFetch(source_texture, pos, 0).rgb;
		tmp_data[t] = max(v.r, max(v.g, v.b));
#else
		tmp_data[t] = imageLoad(source_luminance, pos).r;
#endif
	} else {
		tmp_data[t] = 0.0;
	}
	groupMemoryBarrier();
	barrier();

	uint size = (BLOCK_SIZE * BLOCK_SIZE) >> 1;

	do {
		if (t < size) {
			tmp_data[t] += tmp_data[t + size];
		}
		groupMemoryBarrier();
		barrier();

		size >>= 1;
	} while (size >= 1);

	if (t == 0) {
		// Carry sums through intermediate tiles, so a partially filled tile keeps the same weight per pixel.
		float luminance = tmp_data[0];
#ifdef WRITE_LUMINANCE
		float avg = luminance / float(params.source_pixel_count);
		float target = clamp(isnan(avg) ? params.min_luminance : avg, params.min_luminance, params.max_luminance);
		float prev_lum = texelFetch(prev_luminance, ivec2(0, 0), 0).r; //1 pixel previous exposure
		if (params.set_immediate != 0u || !(prev_lum > 0.0) || isinf(prev_lum)) {
			luminance = target;
		} else {
#ifdef ADAPT_EXPOSURE_EV
			float previous_ev = log2(clamp(prev_lum, params.min_luminance, params.max_luminance));
			float ev_delta = clamp(log2(target) - previous_ev, -params.dark_scene_ev_step, params.bright_scene_ev_step);
			luminance = clamp(exp2(previous_ev + ev_delta), params.min_luminance, params.max_luminance);
#else
			luminance = clamp(mix(prev_lum, avg, params.exposure_adjust), params.min_luminance, params.max_luminance);
#endif
		}
#endif
		imageStore(dest_luminance, ivec2(gl_WorkGroupID.xy), vec4(luminance));
	}
}
