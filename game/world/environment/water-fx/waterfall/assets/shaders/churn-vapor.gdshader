shader_type spatial;
render_mode blend_mix, cull_disabled, depth_draw_never, ambient_light_disabled, shadows_disabled, specular_disabled;

uniform sampler2D vapor_field : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform float seed;
uniform float opacity_multiplier : hint_range(0.0, 1.5, 0.01) = 1.0;

varying flat float is_puff;
varying flat float cycle;
varying flat float opacity;
varying flat float variant;
varying float puff_age;

void vertex() {
	is_puff = COLOR.r;
	cycle = COLOR.b;
	opacity = COLOR.g;
	variant = COLOR.a;
	puff_age = 0.0;
	if (is_puff > 0.5) {
		// Eleven slots support the full 1.167-second lifetime at nine launches per second.
		const float CHURN_PERIOD = 11.0 / 9.0;
		float slot_phase = round(cycle * 11.0) / 11.0;
		float birth_clock = TIME / CHURN_PERIOD + slot_phase + seed;
		float launch_number = floor(birth_clock);
		float life_roll = fract(sin((launch_number + seed) * 39.43 + cycle * 49.32) * 455.148);
		float lifespan = mix(0.50, 1.1667, life_roll);
		float age = min(fract(birth_clock) * CHURN_PERIOD / lifespan, 1.0);
		float turn = fract(sin((launch_number + seed) * 17.32 + cycle * 18.41) * 372.627);
		puff_age = age;

		// The churn rises around vertical. The two independently placed
		// skirt effects carry vapor nearly horizontally.
		float launch = fract(sin((launch_number - seed) * 10.11 + cycle * 31.44) * 286.113);
		float azimuth = turn * TAU;
		float pitch = 0.4712 * sqrt(launch);
		vec3 direction = vec3(sin(azimuth) * sin(pitch), cos(pitch), cos(azimuth) * sin(pitch));
		float travel = mix(2.32, 4.31, launch) * (1.0 - exp(-0.62 * age * lifespan)) / 0.62;
		VERTEX += direction * travel;

		mat3 view_to_local = inverse(mat3(MODELVIEW_MATRIX));
		vec3 right = normalize(view_to_local[0]);
		vec3 camera_up = normalize(view_to_local[1]);
		vec2 corner = UV * 2.0 - 1.0;
		float radius = 0.889 * mix(0.95, 1.05, variant) * (1.0 + 2.0 * pow(age, 0.60));
		float tilt = (turn - 0.5) * 0.84 + (variant - 0.5) * 0.30 * age;
		corner = mat2(vec2(cos(tilt), sin(tilt)), vec2(-sin(tilt), cos(tilt))) * corner;
		VERTEX += right * corner.x * radius * 1.12 + camera_up * corner.y * radius;
	} else {
		float advect = seed + cycle + TIME * 0.31;
		VERTEX.y += sin(advect * 6.283 + UV.x * 5.6 - UV.y * 5.1) * sin(UV.y * 3.14159) * 0.038;
	}
}

float depth_fade(vec2 screen_uv, float view_z, mat4 inverse_projection, float soft_distance) {
	float depth = texture(scene_depth, screen_uv).r;
	if (depth <= 0.000001) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 hit = inverse_projection * vec4(screen_uv * 2.0 - 1.0, depth, 1.0);
	float gap = view_z - hit.z / max(0.0001, hit.w);
	return smoothstep(0.008, soft_distance, gap);
}

void fragment() {
	float coverage;
	float density;
	if (is_puff > 0.5) {
		vec2 point = UV * 2.0 - 1.0;
		vec2 drift = vec2(cycle * 5.7 + seed, -puff_age * 0.44 + variant * 3.1);
		vec2 coarse = texture(vapor_field, point * vec2(0.21, 0.23) + drift).rg;
		float billow = texture(vapor_field, point * vec2(0.34, 0.39) + drift + (coarse - 0.5) * 0.11).r;
		vec2 distortion = vec2(coarse.r - 0.5, coarse.g - 0.5) * (0.24 + puff_age * 0.11);
		vec2 outline = (point + distortion) * vec2(0.86, 1.04);
		float edge = 1.0 - smoothstep(0.20, 0.89, length(outline) + (0.5 - billow) * 0.16);
		float perimeter = 1.0 - smoothstep(0.82, 1.0, max(abs(point.x), abs(point.y)));
		float lifetime = smoothstep(0.0, 0.05, puff_age) * (1.0 - smoothstep(0.30, 0.99, puff_age));
		density = smoothstep(0.30, 0.74, 0.48 * billow + 0.52 * coarse.r);
		coverage = edge * perimeter * lifetime * opacity * density;
	} else {
		float run = UV.y;
		float lateral = UV.x * 2.0 - 1.0;
		float clock = TIME * mix(0.24, 0.56, variant);
		vec2 moving = vec2(UV.x * 0.78 + seed + cycle, run * 0.91 - clock + cycle * 3.1);
		vec2 coarse = texture(vapor_field, moving + vec2(run * 0.15, 0.0)).rg;
		float rolling = texture(vapor_field, moving * vec2(0.81, 1.47) + vec2(cycle + 0.12 * (coarse.g - 0.5), -clock * 0.44)).r;
		float texture_density = 0.66 * coarse.r + 0.34 * rolling;
		density = smoothstep(0.30, 0.71, texture_density);

		float irregular_side = abs(lateral + (coarse.g - 0.5) * 0.26);
		float side = 1.0 - smoothstep(0.21, 0.95, irregular_side + run * 0.09);
		float tail = 1.0 - smoothstep(0.44 + coarse.r * 0.22, 0.98, run);
		float front = smoothstep(0.01, 0.21, run);
		float facing = abs(dot(normalize(NORMAL), normalize(VIEW)));
		float angular = smoothstep(0.07, mix(0.37, 0.57, variant), facing);
		coverage = side * tail * front * angular * opacity * density;
	}

	vec3 water_white = mix(vec3(0.67, 0.70, 0.69), vec3(0.94, 0.92, 0.87), density);
	ALBEDO = water_white;
	EMISSION = water_white * mix(0.22, 0.42, density) * EXPOSURE;
	ALPHA = coverage * opacity_multiplier * depth_fade(SCREEN_UV, VERTEX.z, INV_PROJECTION_MATRIX, is_puff > 0.5 ? 0.36 : 0.22);
}

void light() {
	vec3 incoming = LIGHT_COLOR * 0.318309886;
	float luma = dot(incoming, vec3(0.2126, 0.7152, 0.0722));
	float forward = max(0.0, dot(-LIGHT, VIEW));
	vec3 sky = mix(vec3(luma), incoming, 0.37);
	DIFFUSE_LIGHT += ALBEDO * min(sky * (0.32 + 0.16 * forward * forward), vec3(0.31)) * ATTENUATION;
}
