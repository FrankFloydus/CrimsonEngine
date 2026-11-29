
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec4 water_tint : source_color = vec4(0.81, 0.88, 0.87, 1.0);
uniform float flow_rate = 1.0;
uniform float flow_acceleration = 1.0;
uniform float seed_phase = 0.0;
uniform sampler2D cascade_foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform bool cascade_foam_texture_enabled = false;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

float stream_hash(vec2 cell) {
	vec3 q = fract(vec3(cell.xyx) * 0.1031);
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

float stream_noise(vec2 p) {
	vec2 cell = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(stream_hash(cell), stream_hash(cell + vec2(1.0, 0.0)), f.x),
			mix(stream_hash(cell + vec2(0.0, 1.0)), stream_hash(cell + vec2(1.0, 1.0)), f.x), f.y);
}

void fragment() {
	float distance_along = UV2.y;
	float speed = sqrt(flow_rate * flow_rate + 2.0 * flow_acceleration * distance_along);
	float travel = distance_along * 2.0 / (flow_rate + speed) - TIME;
	float offset = UV2.x + seed_phase;
	float across = UV.x * 2.0 - 1.0;
	float surge = stream_noise(vec2(offset + across * 2.3, travel * 4.7 + across * 0.46));
	float threads = stream_noise(vec2(offset * 1.83 + across * 8.4 + 0.68 * surge, travel * 8.6));
	float droplets = stream_noise(vec2(offset * 2.31 + across * 14.1 - travel, travel * 16.0));
	if (cascade_foam_texture_enabled) {
		vec2 course = vec2(offset + across * 0.36 + 0.095 * surge, travel * 1.34 + 0.11 * across);
		vec2 sweep = vec2(offset * 1.27 - across * 0.65 + 0.12 * threads, travel * 1.97 - 0.21 * across);
		vec3 first = texture(cascade_foam_texture, course).rgb;
		vec3 second = texture(cascade_foam_texture, sweep).rgb;
		threads = mix(threads, first.b, 0.64);
		droplets = mix(droplets, second.r, 0.68);
	}
	float torn_edge = abs(across + (surge - 0.5) * 0.30);
	float edge = 1.0 - smoothstep(0.27 + 0.27 * threads, 0.97, torn_edge);
	float ends = smoothstep(0.05, 0.39, UV.y) * (1.0 - smoothstep(0.82, 1.0, UV.y));
	float spume = smoothstep(0.32, 0.72, 0.37 * surge + 0.48 * threads + 0.15 * droplets);
	float breakup = smoothstep(0.21, 0.64, 0.49 * threads + 0.51 * surge);
	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float contact = smoothstep(0.027, 0.26, VERTEX.z - opaque.z / max(opaque.w, 0.00001));
	vec3 normal = normalize(NORMAL);
	// Broken sheets cling to the shoulder, where aeration reads through the
	// darker rock without the long specular band of a polished ribbon.
	vec3 up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	NORMAL = normalize(normal + up * 0.31);
	vec3 water = mix(vec3(0.092, 0.135, 0.126), water_tint.rgb, 0.035);
	ALBEDO = mix(water, vec3(0.35, 0.39, 0.365), spume);
	ROUGHNESS = 0.58 + 0.23 * spume;
	SPECULAR = 0.15 - 0.078 * spume;
	ALPHA = edge * ends * contact * (0.16 + 0.49 * spume) * (0.25 + 0.75 * breakup) * water_tint.a;
}
