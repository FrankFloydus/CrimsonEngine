shader_type spatial;
render_mode unshaded, blend_add, fog_disabled, cull_disabled, depth_draw_never;

const float REFERENCE_UNITS_PER_METRE = 70.0;

uniform vec2 spgd_half_size = vec2(1.0);
uniform vec2 center_offset = vec2(50.0, 195.0);
varying float opacity;
varying flat float variant;

void vertex() {
	vec3 center = MODEL_MATRIX[3].xyz;
	vec4 projected_center = PROJECTION_MATRIX * VIEW_MATRIX * vec4(center, 1.0);
	float angle = INSTANCE_CUSTOM.y + INSTANCE_CUSTOM.z;
	float cosine = cos(angle);
	float sine = sin(angle);
	mat2 roll = mat2(vec2(cosine, sine), vec2(-sine, cosine));
	vec2 half_extent = spgd_half_size / REFERENCE_UNITS_PER_METRE;
	vec2 minimum_extent = 1.4 * abs(projected_center.w) / VIEWPORT_SIZE;
	vec2 footprint = max(half_extent, minimum_extent);
	vec2 corner = roll * ((UV * 2.0 - 1.0) * footprint);

	// The native snow-type vertex pass offsets the center separately from its corners.
	float displacement = INSTANCE_CUSTOM.x * (center_offset.y - center_offset.x);
	vec2 offset = roll[1] * displacement / REFERENCE_UNITS_PER_METRE;
	POSITION = projected_center + vec4(corner + offset, 0.0, 0.0);
	opacity = COLOR.a * (half_extent.x * half_extent.y) / (footprint.x * footprint.y);
	variant = floor(INSTANCE_CUSTOM.w * 16.0);
	if (COLOR.a <= 0.0) {
		POSITION = vec4(0.0, 0.0, 0.0, -1.0);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;

	// Charred grains have a dense core, a weaker off-center fragment, and a soft rim.
	float phase = (variant + 1.0) * 2.399963;
	vec2 direction = vec2(cos(phase), sin(phase));
	float span = mix(0.78, 1.16, fract(variant * 0.618034));
	vec2 distorted = point + 0.09 * vec2(
			sin(point.y * 6.8 + phase),
			cos(point.x * 5.7 - phase));
	vec2 core = (distorted + 0.13 * direction) * vec2(0.94, 1.05) / span;
	vec2 fragment_position = distorted - 0.34 * direction;
	float body = exp(-4.15 * dot(core, core));
	float fleck = exp(-10.8 * dot(fragment_position, fragment_position));
	float resolved = 1.0 - smoothstep(0.14, 0.55, length(fwidth(point)));
	float texture_grain = 1.0 + 0.10 * resolved * sin(17.0 * point.x + 9.0 * point.y + phase)
			* cos(15.0 * point.y - 7.0 * point.x - phase);
	float envelope = 1.0 - smoothstep(0.68, 1.0, length(point));
	float mask = envelope * (0.46 * body + mix(0.10, 0.17, fract(0.37 * variant)) * fleck) * texture_grain;

	// Dense char contributes less RGB than the surrounding fine material.
	ALBEDO = vec3(mix(0.033, 0.012, smoothstep(0.10, 0.48, mask)));
	ALPHA = opacity * mask;
}
