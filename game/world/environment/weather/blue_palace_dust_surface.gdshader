shader_type spatial;
render_mode unshaded, blend_add, fog_disabled, cull_disabled, depth_draw_never;

const float REFERENCE_UNITS_PER_METRE = 70.0;
uniform vec2 spgd_half_size = vec2(1.0);
uniform vec2 center_offset = vec2(100.0, 200.0);
varying float opacity;
varying flat float variant;

void vertex() {
	vec3 center = MODEL_MATRIX[3].xyz;
	vec4 clip_center = PROJECTION_MATRIX * VIEW_MATRIX * vec4(center, 1.0);
	vec2 half_extent = spgd_half_size / REFERENCE_UNITS_PER_METRE;
	vec2 minimum_extent = 1.38 * abs(clip_center.w) / VIEWPORT_SIZE;
	vec2 footprint = max(half_extent, minimum_extent);
	float angle = INSTANCE_CUSTOM.y + INSTANCE_CUSTOM.z;
	float cosine = cos(angle);
	float sine = sin(angle);
	mat2 roll = mat2(vec2(cosine, sine), vec2(-sine, cosine));
	vec2 corner = roll * ((UV * 2.0 - 1.0) * footprint);
	float displacement = INSTANCE_CUSTOM.x * (center_offset.y - center_offset.x) / REFERENCE_UNITS_PER_METRE;
	POSITION = clip_center + vec4(corner + roll[1] * displacement, 0.0, 0.0);
	opacity = COLOR.a * (half_extent.x * half_extent.y) / (footprint.x * footprint.y);
	variant = floor(clamp(INSTANCE_CUSTOM.w, 0.0, 0.9999) * 16.0);
	if (COLOR.a <= 0.0) {
		POSITION = vec4(0.0, 0.0, 0.0, -1.0);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float phase = 2.399963 * (variant + 1.0);
	float shape = fract((variant + 0.4) * 0.618034);
	vec2 direction = vec2(cos(phase), sin(phase));
	vec2 warp = point + 0.095 * vec2(cos(point.y * 5.0 + phase), sin(point.x * 6.4 - phase));
	vec2 core = (warp + direction * 0.12) * vec2(1.06, 0.95) / mix(0.77, 1.15, shape);
	vec2 rim = warp - direction * 0.39;
	float diffuse_body = exp(-3.3 * dot(core, core));
	float thin_lobe = exp(-7.0 * dot(rim, rim));
	float broad_edge = 1.0 - smoothstep(0.71, 1.0, length(point));
	float mask = broad_edge * (0.56 * diffuse_body + mix(0.12, 0.23, shape) * thin_lobe);
	float shade = mix(0.75, 0.39, smoothstep(0.12, 0.65, mask));
	ALBEDO = vec3(shade);
	ALPHA = opacity * mask;
}
