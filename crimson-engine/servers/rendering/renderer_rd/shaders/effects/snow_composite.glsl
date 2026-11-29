#[vertex]

#version 450

#VERSION_DEFINES

#ifdef USE_MULTIVIEW
#extension GL_EXT_multiview : require
#endif

void main() {
	const vec2 vertices[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
	gl_Position = vec4(vertices[gl_VertexIndex], 0.0, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

#ifdef USE_MULTIVIEW
#extension GL_EXT_multiview : require
#define VIEW_INDEX gl_ViewIndex
#define VIEW_TEXTURE sampler2DArray
#define SAMPLE_AT(uv) vec3(uv, float(VIEW_INDEX))
#else
#define VIEW_INDEX 0
#define VIEW_TEXTURE sampler2D
#define SAMPLE_AT(uv) uv
#endif

layout(push_constant, std430) uniform Params {
	vec4 inverse_depth[2];
	vec4 sample_bounds;
	vec4 dark_color;
	vec2 inverse_size;
}
params;

layout(set = 0, binding = 0) uniform VIEW_TEXTURE scene_depth;
layout(set = 0, binding = 1) uniform VIEW_TEXTURE scene_color;
#ifdef PREPARE_INPUTS

layout(location = 0) out vec4 opaque_color;
layout(location = 1) out vec2 linear_depth;

void main() {
	vec2 uv = gl_FragCoord.xy * params.inverse_size;
	float depth = texture(scene_depth, SAMPLE_AT(uv)).r;
	vec4 inverse = params.inverse_depth[VIEW_INDEX];
	float distance = 70.0 * abs((inverse.x * depth + inverse.y) / (inverse.z * depth + inverse.w));
	linear_depth = vec2(distance, depth > 0.0 ? 1.0 : 0.0);
	opaque_color = texture(scene_color, SAMPLE_AT(uv));
}

#else

layout(set = 0, binding = 2) uniform VIEW_TEXTURE snow_diffuse_coverage;
layout(set = 0, binding = 3) uniform VIEW_TEXTURE snow_specular;
layout(location = 0) out vec4 color_delta;

vec3 filter_sample(vec2 uv, vec3 center, float center_depth) {
	uv = clamp(uv, params.sample_bounds.xy, params.sample_bounds.zw);
	float discontinuity = clamp(abs(center_depth - texture(scene_depth, SAMPLE_AT(uv)).r) * 0.05, 0.0, 1.0);
	return mix(texture(scene_color, SAMPLE_AT(uv)).rgb, center, discontinuity);
}

void main() {
	vec2 uv = gl_FragCoord.xy * params.inverse_size;
	float coverage = clamp(texture(snow_diffuse_coverage, SAMPLE_AT(uv)).a, 0.0, 1.0);
	vec2 depth_sample = texture(scene_depth, SAMPLE_AT(uv)).rg;
	if (coverage <= 0.00001 || depth_sample.g < 0.5) {
		discard;
	}

	vec3 center = texture(scene_color, SAMPLE_AT(uv)).rgb;
	float depth = max(depth_sample.r, 0.00001);
	// The reference kernel is diagonal in screen space and shrinks with camera depth.
	vec2 stride = vec2(0.078125, 0.138890) * (50.0 / depth);
	const float offsets[5] = float[](0.08, 0.32, 0.72, 1.28, 2.0);
	const vec3 weights[5] = vec3[](
			vec3(0.079380303621, 0.113490998745, 0.077180199325),
			vec3(0.020926099271, 0.035860799253, 0.082190401852),
			vec3(0.006436849944, 0.013099900447, 0.036389999092),
			vec3(0.000842139998, 0.002820180031, 0.019283099100),
			vec3(0.000050756600, 0.000184770994, 0.004716909956));
	vec3 scattered = center * vec3(0.784727990627, 0.669085979462, 0.560478985310);
	for (int i = 0; i < 5; i++) {
		vec2 offset = offsets[i] * stride;
		scattered += weights[i] * (filter_sample(uv - offset, center, depth) + filter_sample(uv + offset, center, depth));
	}

	float luminance = dot(scattered, vec3(0.30, 0.59, 0.11));
	vec3 low_light = max(mix(params.dark_color.rgb * 0.10, center, luminance), vec3(0.0));
	vec3 lit_snow = mix(low_light, scattered, luminance);
	float highlight = texture(snow_specular, SAMPLE_AT(uv)).r;
	color_delta = vec4(coverage * (lit_snow - center) + vec3(highlight), 0.0);
}

#endif
