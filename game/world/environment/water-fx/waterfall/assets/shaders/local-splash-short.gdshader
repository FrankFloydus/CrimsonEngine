
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, shadows_disabled, ambient_light_disabled;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec3 gravity;
uniform float seed_phase;
uniform bool long_emitter = false;

varying flat float droplet;
varying flat float event_age;
varying flat float event_seed;
varying float splash_strength;

float noise_hash(vec2 p) {
	vec3 h = fract(vec3(p.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float splash_noise(vec2 p) {
	vec2 cell = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(noise_hash(cell), noise_hash(cell + vec2(1.0, 0.0)), f.x),
			mix(noise_hash(cell + vec2(0.0, 1.0)), noise_hash(cell + 1.0), f.x), f.y);
}

float wet_branch(vec2 point, vec2 bottom, vec2 tip, float base_width) {
	vec2 axis = tip - bottom;
	float lane = clamp(dot(point - bottom, axis) / dot(axis, axis), 0.0, 1.0);
	float separation = distance(point, bottom + lane * axis);
	float width = mix(base_width, 0.024, lane);
	return (1.0 - smoothstep(width * 0.32, width, separation))
			* smoothstep(0.0, 0.18, lane) * (1.0 - smoothstep(0.79, 1.0, lane));
}

float wet_bead(vec2 point, vec2 center, float radius) {
	float separation = length((point - center) * vec2(0.91, 1.08));
	return 1.0 - smoothstep(radius * 0.33, radius, separation);
}

void vertex() {
	droplet = COLOR.a;
	event_age = 0.0;
	event_seed = 0.0;
	splash_strength = 1.0;
	if (droplet > 0.5) {
		float age = fract(TIME / 0.60 + COLOR.r);
		float seconds = age * 0.60;
		event_age = age;
		event_seed = COLOR.b;
		vec3 velocity = vec3(UV2.x, COLOR.g * 3.2, UV2.y);
		VERTEX += velocity * seconds + 0.5 * gravity * seconds * seconds;
		vec4 center = MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
		float projection_depth = abs(PROJECTION_MATRIX[3][3]) < 0.5 ? max(0.12, -center.z) : 1.0;
		float pixel_size = 2.0 * projection_depth / max(abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y, 1.0);
		float diameter = long_emitter ? mix(0.086, 0.133, COLOR.b) : mix(0.046, 0.084, COLOR.b);
		diameter *= mix(0.39, 1.21, smoothstep(0.0, 0.82, age));
		float visible_size = max(diameter, pixel_size * 1.9);
		splash_strength = smoothstep(0.0, 0.09, age) * (1.0 - smoothstep(0.34, 0.98, age));
		splash_strength *= pow(diameter / max(visible_size, 0.001), 1.16) * smoothstep(-0.027, 0.045, VERTEX.y);
		VERTEX += inverse(mat3(MODELVIEW_MATRIX)) * vec3((UV - vec2(0.5)) * visible_size, 0.0);
	} else {
		float along = UV.y;
		float side = 1.0 - abs(UV.x * 2.0 - 1.0);
		float flutter = sin(UV2.x * 9.3 + along * 8.7 - TIME * 14.4 + seed_phase);
		VERTEX.y += flutter * mix(0.006, 0.024, COLOR.g) * sin(along * PI) * side;
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float density = 0.0;
	float aeration = 0.0;
	if (droplet > 0.5) {
		// Each sprite begins as a torn fork of water and disperses into
		// detached beads. Keeping the shape sparse preserves subpixel detail.
		float variation = fract(event_seed * 7.13);
		float turn = event_seed < 0.5 ? -1.0 : 1.0;
		float angle = -(long_emitter ? 0.31 : 0.16) * (1.0 - 2.0 * variation)
				+ turn * mix(0.07, 0.97, variation) * event_age;
		mat2 roll = mat2(vec2(cos(angle), sin(angle)), vec2(-sin(angle), cos(angle)));
		vec2 p = roll * point;
		float split = smoothstep(0.14, 0.74, event_age);
		vec2 left_tip = vec2(-mix(0.27, 0.52, split), mix(0.28, 0.51, variation));
		vec2 right_tip = vec2(mix(0.29, 0.60, split), mix(0.33, 0.51, event_seed));
		float left = wet_branch(p, vec2(-0.14, -0.38), left_tip, mix(0.10, 0.16, event_seed));
		float right = wet_branch(p, vec2(0.12, -0.35), right_tip, mix(0.11, 0.18, variation));
		float lip = wet_bead(p, vec2(-0.04, -0.35), mix(0.13, 0.24, variation)) * (1.0 - 0.72 * split);
		float pieces = max(wet_bead(p, left_tip * 0.88, mix(0.09, 0.16, event_seed)),
				wet_bead(p, right_tip * 0.87, mix(0.075, 0.14, variation)));
		pieces = max(pieces, wet_bead(p, vec2(0.03 * turn, 0.03 + 0.54 * split), 0.09) * 0.61);
		float lacing = splash_noise(p * vec2(7.7, 11.0) + vec2(event_seed * 19.5, event_age * 2.2));
		float crest = max(max(left, right) * mix(0.52, 1.0, lacing), lip * 0.82);
		density = splash_strength * mix(crest, max(pieces * 0.83, crest * 0.13), split);
		aeration = mix(0.95, 0.50, smoothstep(0.15, 0.83, event_age)) * mix(0.64, 1.0, lacing);
	} else {
		// The contact film is independent from airborne motion. Its rapid
		// scroll falls through the shape, with a slower transverse offset.
		float t = TIME;
		float across = UV2.x;
		float around = COLOR.b * 2.7 + seed_phase;
		vec2 motion_uv = vec2(across + t / 33.333, -UV2.y + t / 2.667);
		float rolls = splash_noise(motion_uv * vec2(3.8, 4.31) + vec2(around, 1.80));
		float lace = splash_noise(motion_uv * vec2(13.8, 9.6) + vec2(rolls * 1.1 - around, seed_phase));
		float rim = abs(point.x + (rolls - 0.5) * mix(0.34, 0.57, COLOR.g));
		float edge = 1.0 - smoothstep(mix(0.18, 0.30, lace), 0.97, rim);
		float front = smoothstep(0.015, 0.22, UV.y);
		float tail = 1.0 - smoothstep(0.38, 0.98, UV.y + (lace - 0.5) * 0.18);
		aeration = smoothstep(0.28, 0.75, 0.48 * rolls + 0.52 * lace);
		density = edge * front * tail * aeration * COLOR.r;
	}
	if (density < 0.007) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
	float intersection = 1.0;
	if (depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 hit = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		float gap = VERTEX.z - hit.z / max(hit.w, 0.00001);
		intersection = smoothstep(0.001, mix(0.055, 0.085, droplet), gap);
	}
	float close = smoothstep(0.28, 0.81, -VERTEX.z);
	vec3 pale_water = mix(vec3(0.32, 0.39, 0.37), vec3(0.75, 0.80, 0.76), aeration);
	ALBEDO = pale_water;
	EMISSION = pale_water * mix(0.055, 0.105, droplet) * EXPOSURE;
	ROUGHNESS = mix(0.73, 0.90, aeration);
	SPECULAR = 0.0;
	float opacity = droplet > 0.5 ? (long_emitter ? 0.72 : 0.86) : 1.0;
	ALPHA = density * intersection * close * opacity;
}

void light() {
	vec3 light_color = LIGHT_COLOR * 0.318309886;
	DIFFUSE_LIGHT += min(light_color * 0.35, vec3(0.28)) * ATTENUATION;
}
