shader_type spatial;
render_mode unshaded, blend_add, fog_disabled, cull_disabled, depth_draw_never;

const float REFERENCE_UNITS_PER_METRE = 70.0;
uniform vec2 spgd_half_size = vec2(0.32);
uniform vec2 center_offset = vec2(0.0, 0.2);

varying float particle_alpha;
varying flat float variant;

void vertex() {
	vec3 center = MODEL_MATRIX[3].xyz;
	vec4 clip_center = PROJECTION_MATRIX * VIEW_MATRIX * vec4(center, 1.0);
	float angle = INSTANCE_CUSTOM.y + INSTANCE_CUSTOM.z;
	float cosine = cos(angle);
	float sine = sin(angle);
	mat2 roll = mat2(vec2(cosine, sine), vec2(-sine, cosine));
	vec2 half_extent = spgd_half_size / REFERENCE_UNITS_PER_METRE;
	vec2 raster_extent = 1.36 * abs(clip_center.w) / VIEWPORT_SIZE;
	vec2 footprint = max(half_extent, raster_extent);
	vec2 corner = roll * ((UV * 2.0 - 1.0) * footprint);
	float displacement = INSTANCE_CUSTOM.x * (center_offset.y - center_offset.x) / REFERENCE_UNITS_PER_METRE;
	POSITION = clip_center + vec4(corner + roll[1] * displacement, 0.0, 0.0);

	particle_alpha = COLOR.a * (half_extent.x * half_extent.y) / (footprint.x * footprint.y);
	variant = floor(clamp(INSTANCE_CUSTOM.w, 0.0, 0.9999) * 16.0);
	if (COLOR.a <= 0.0) {
		POSITION = vec4(0.0, 0.0, 0.0, -1.0);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float rank = fract((variant + 0.35) * 0.618034);
	float secondary = fract((variant + 0.73) * 0.414214);
	vec2 center = 0.14 * vec2(cos(variant * 2.4), sin(variant * 2.4));
	vec2 offset = point - center;
	// Compact translucent facets surrounded by faint scatter.
	float width = mix(0.12, 0.30, rank);
	float height = mix(0.29, 0.57, secondary);
	float bevel = max(abs(offset.x) / width + 0.68 * abs(offset.y) / height, abs(offset.y) / height);
	float aa = max(0.40 * fwidth(bevel), 0.045);
	float core = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, bevel);
	float glow = exp(-dot(offset, offset) * mix(2.3, 4.7, rank));
	float edge = 1.0 - smoothstep(0.70, 1.0, length(point));
	float coverage = mix(0.085, 0.18, secondary) * glow + 0.84 * core;
	float facet = smoothstep(-0.07, 0.10, offset.x + (secondary - 0.64) * offset.y);
	float intensity = mix(0.025, mix(0.062, 0.66, pow(rank, 2.1)) * mix(0.60, 1.24, facet), core);
	ALBEDO = vec3(0.91, 0.96, 1.0) * intensity;
	ALPHA = particle_alpha * edge * coverage;
}
