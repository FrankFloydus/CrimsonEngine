shader_type spatial;
render_mode unshaded, blend_add, fog_disabled, cull_disabled, depth_draw_never;

const float REFERENCE_UNITS_PER_METRE = 70.0;
uniform vec2 spgd_half_size = vec2(1.0);
uniform vec2 center_offset = vec2(20.0, 250.0);
varying float opacity;
varying flat float blade_variant;

void vertex() {
	vec4 center = PROJECTION_MATRIX * VIEW_MATRIX * MODEL_MATRIX[3];
	vec2 half_extent = spgd_half_size / REFERENCE_UNITS_PER_METRE;
	vec2 minimum_extent = 1.25 * abs(center.w) / VIEWPORT_SIZE;
	vec2 footprint = max(half_extent, minimum_extent);
	float angle = INSTANCE_CUSTOM.y + INSTANCE_CUSTOM.z;
	float cosine = cos(angle);
	float sine = sin(angle);
	mat2 roll = mat2(vec2(cosine, sine), vec2(-sine, cosine));
	float displacement = INSTANCE_CUSTOM.x * (center_offset.y - center_offset.x) / REFERENCE_UNITS_PER_METRE;
	vec2 corner = (UV * 2.0 - 1.0) * footprint;
	POSITION = center + vec4(roll * corner + roll[1] * displacement, 0.0, 0.0);
	opacity = COLOR.a * (half_extent.x * half_extent.y) / (footprint.x * footprint.y);
	blade_variant = floor(clamp(INSTANCE_CUSTOM.w, 0.0, 0.9999) * 8.0);
	if (COLOR.a <= 0.0) {
		POSITION = vec4(0.0, 0.0, 0.0, -1.0);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float rank = fract(0.23 + blade_variant * 0.618034);
	float bend = fract(0.37 + blade_variant * 0.754878);
	float angle = mix(-0.84, 0.81, rank);
	float sine = sin(angle);
	float cosine = cos(angle);
	vec2 blade = mat2(vec2(cosine, sine), vec2(-sine, cosine)) * point;
	float life = blade.y / mix(0.78, 1.06, bend);
	float centerline = mix(-0.22, 0.22, bend) * (1.0 - life * life);
	float transverse = blade.x - centerline + 0.025 * sin(blade.y * 6.0);
	float shoulder = sin(PI * clamp(life * 0.5 + 0.5, 0.0, 1.0));
	float width = mix(0.075, 0.16, rank) * pow(shoulder, 0.42);
	float blade_edge = max(abs(transverse) - width, abs(life) - 1.0);
	float footprint = clamp(fwidth(blade_edge), 0.012, 0.24);
	float blade_alpha = 1.0 - smoothstep(-footprint * 0.58, footprint * 0.58, blade_edge);
	float midrib = exp(-19.0 * abs(transverse)) * shoulder;
	vec3 dark_olive = vec3(0.051, 0.067, 0.017);
	vec3 warm_olive = vec3(0.107, 0.128, 0.031);
	ALBEDO = mix(dark_olive, warm_olive, clamp(rank * 0.80 + midrib * 0.20, 0.0, 1.0));
	ALPHA = opacity * blade_alpha * mix(0.76, 0.99, shoulder);
}
