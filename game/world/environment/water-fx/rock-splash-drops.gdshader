shader_type spatial;
render_mode blend_mix, unshaded, cull_disabled, depth_draw_never;

uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

group_uniforms SplashAppearance;
uniform vec4 water_color : source_color = vec4(0.85, 0.88, 0.85, 1.0);
uniform float opacity : hint_range(0.0, 1.0, 0.01) = 0.46;
uniform float size_multiplier : hint_range(0.2, 3.0, 0.01) = 1.0;
uniform float detail_scale : hint_range(0.25, 2.0, 0.01) = 1.0;
uniform float soft_intersection : hint_range(0.005, 0.3, 0.005) = 0.026;
group_uniforms;

varying flat float age;
varying flat float shape_seed;

void vertex() {
	age = clamp(INSTANCE_CUSTOM.y / max(INSTANCE_CUSTOM.w, 0.001), 0.0, 1.0);
	shape_seed = INSTANCE_CUSTOM.z;
	// The silhouette expands late in its life, independently of flight direction.
	float growth = mix(1.0, 0.968, smoothstep(0.0, 0.5, age)) + 0.532 * pow(2.0 * max(age - 0.5, 0.0), 1.45);
	float extent = size_multiplier * length(MODELVIEW_MATRIX[0].xyz) * growth;

	MODELVIEW_MATRIX[0] = vec4(extent, 0.0, 0.0, 0.0);
	MODELVIEW_MATRIX[1] = vec4(0.0, extent, 0.0, 0.0);
	MODELVIEW_MATRIX[2] = vec4(0.0, 0.0, 1.0, 0.0);
	MODELVIEW_NORMAL_MATRIX = mat3(1.0);
}

vec3 mark_random(float index) {
	vec3 value = fract(vec3(index + shape_seed * 113.0) * vec3(0.1031, 0.1030, 0.0973));
	value += dot(value, value.yxz + 33.33);
	return fract((value.xxy + value.yxx) * value.zyx);
}

float water_pin(vec2 delta, float radius, float antialias) {
	float distance = length(delta);
	float edge = min(0.85 * radius, max(0.6 * radius, antialias));
	return 1.0 - smoothstep(0.28 * radius, radius + edge, distance);
}

void fragment() {
	vec2 point = vec2(UV.x * 2.0 - 1.0, 1.0 - UV.y * 2.0);
	float antialias = 0.5 * max(length(dFdx(point)), length(dFdy(point)));
	float breakup = smoothstep(0.04, 0.44, age);
	float tilt = (shape_seed - 0.5) * 0.25;
	float cup_x = point.x / mix(0.56, 0.69, smoothstep(0.0, 0.28, age));
	float cup_floor = -0.53 + 0.29 * cup_x * cup_x + tilt * cup_x;
	float height = point.y - cup_floor;
	float phase = shape_seed * TAU;
	float broken_edge = 0.57 + 0.26 * sin(cup_x * 17.0 + phase)
			+ 0.17 * sin(cup_x * 39.0 - phase);
	float cup_width = 1.0 - smoothstep(0.55, 0.97, abs(cup_x));
	float height_limit = mix(0.15, 0.37, smoothstep(0.03, 0.23, age)) * broken_edge;
	float sheet_edge = smoothstep(-0.035, 0.040, height)
			* (1.0 - smoothstep(0.45, 1.0, height / max(height_limit, 0.01)));
	float gaps = 0.28 + 0.72 * smoothstep(-0.45, 0.72,
			sin(cup_x * 20.0 + height * 12.0 + phase) + 0.34 * sin(cup_x * 43.0 - height * 26.0));
	float sheet = 0.56 * cup_width * sheet_edge * gaps * (1.0 - smoothstep(0.14, 0.51, age));
	float rim_distance = (height - height_limit * 0.56) / (0.106 * detail_scale);
	float lip = exp2(-3.2 * rim_distance * rim_distance);
	lip *= 0.62 * cup_width * smoothstep(0.24, 0.78, broken_edge) * (1.0 - smoothstep(0.16, 0.48, age));

	// The torn splash at the waterline breaks into independently moving droplets.
	float splash = max(sheet, lip);
	for (int index = 0; index < 15; index++) {
		vec3 variation = mark_random(float(index) + 1.0);
		float lane = ((float(index) + variation.x) / 15.0) * 2.0 - 1.0;
		float escape = smoothstep(0.015 + 0.13 * variation.z, 0.47 + 0.25 * variation.x, age);
		float rise = mix(0.14, 1.25, variation.y * variation.y);
		vec2 launch = vec2(lane * 0.48, -0.41 + 0.20 * lane * lane + tilt * lane + 0.30 * (variation.z - 0.5));
		vec2 center = launch + vec2((lane * 0.33 + (variation.y - 0.5) * 0.28) * escape, rise * (0.08 + escape));
		float radius = mix(0.021, 0.066, variation.z * variation.z) * mix(1.0, 0.55, breakup) * detail_scale;
		vec2 delta = (point - center) * vec2(mix(0.85, 1.0, breakup), 1.0);
		float visibility = 1.0 - smoothstep(0.30 + 0.28 * variation.x, 0.66 + 0.29 * variation.x, age);
		float grain = water_pin(delta, radius, antialias) * mix(0.47, 1.0, variation.y);
		splash = max(splash, grain * visibility);
	}

	float contact = 1.0;
	float raw_depth = texture(scene_depth, SCREEN_UV).r;
	if (raw_depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		raw_depth = raw_depth * 2.0 - 1.0;
#endif
		vec4 ground = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, raw_depth, 1.0);
		float gap = VERTEX.z - ground.z / max(ground.w, 0.00001);
		contact = smoothstep(0.002, soft_intersection, gap);
	}
	float life = smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.48, 1.0, age));
	ALBEDO = water_color.rgb;
	float edge = 1.0 - smoothstep(0.82, 1.0, max(abs(point.x), abs(point.y)));
	ALPHA = splash * life * contact * edge * opacity * water_color.a;
}

