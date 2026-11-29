shader_type spatial;
render_mode unshaded, blend_mix, fog_disabled, cull_disabled, depth_draw_never;

const float REFERENCE_UNITS_PER_METRE = 70.0;
uniform vec2 spgd_half_size = vec2(0.4);
varying float opacity;
varying float shape_rank;

void vertex() {
	vec3 center = MODEL_MATRIX[3].xyz;
	vec4 clip_center = PROJECTION_MATRIX * VIEW_MATRIX * vec4(center, 1.0);
	vec2 half_extent = spgd_half_size / REFERENCE_UNITS_PER_METRE;
	float rotation = INSTANCE_CUSTOM.z + INSTANCE_CUSTOM.y;
	float c = cos(rotation);
	float s = sin(rotation);
	vec2 corner = mat2(vec2(c, s), vec2(-s, c)) * ((UV * 2.0 - 1.0) * half_extent);
	// Integrate subpixel coverage instead of letting distant motes blink out.
	float minimum_diameter = 1.4;
	vec2 minimum_extent = minimum_diameter * abs(clip_center.w) / VIEWPORT_SIZE;
	vec2 footprint = max(half_extent, minimum_extent);
	POSITION = clip_center + vec4(corner * (footprint / half_extent), 0.0, 0.0);
	opacity = COLOR.a * (half_extent.x * half_extent.y) / (footprint.x * footprint.y);
	shape_rank = floor(INSTANCE_CUSTOM.w * 16.0);
	if (COLOR.a <= 0.0) {
		POSITION = vec4(0.0, 0.0, 0.0, -1.0);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	// Loose clusters give the small glowing motes a soft, irregular profile.
	vec2 offset = 0.21 * vec2(cos(shape_rank * 2.39996), sin(shape_rank * 2.39996));
	vec2 core = point + offset * 0.37;
	vec2 lobe = point - offset;
	float body = exp(-4.9 * dot(core, core));
	float fleck = exp(-8.8 * dot(lobe, lobe));
	float envelope = 1.0 - smoothstep(0.70, 1.0, length(point));
	ALBEDO = vec3(0.74, 0.75, 0.76);
	ALPHA = opacity * envelope * (0.37 * body + 0.12 * fleck);
}
