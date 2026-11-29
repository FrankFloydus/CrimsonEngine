
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, specular_disabled, shadows_disabled;

uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform float size_scale = 1.0;
uniform float source_phase : hint_range(0.0, 8.0, 0.05) = 0.0;
uniform float knot_opacity : hint_range(0.0, 1.0, 0.01) = 1.0;
uniform float film_opacity : hint_range(0.0, 1.0, 0.01) = 1.0;

varying flat float particle_age;
varying flat float is_film;
varying flat vec2 stamp_seed;
varying float local_height;
varying float distance_downstream;

float hash(vec2 point) {
	vec3 value = fract(vec3(point.xyx) * 0.1031);
	value += dot(value, value.yzx + 33.33);
	return fract((value.x + value.y) * value.z);
}

float value_noise(vec2 point) {
	vec2 cell = floor(point);
	vec2 blend = fract(point);
	blend *= blend * (3.0 - 2.0 * blend);
	return mix(mix(hash(cell), hash(cell + vec2(1.0, 0.0)), blend.x),
			mix(hash(cell + vec2(0.0, 1.0)), hash(cell + vec2(1.0, 1.0)), blend.x), blend.y);
}

vec2 turn(vec2 point, float angle) {
	float s = sin(angle);
	float c = cos(angle);
	return vec2(c * point.x - s * point.y, s * point.x + c * point.y);
}

void vertex() {
	is_film = step(0.5, COLOR.g);
	// Respawn each world-space patch with different parameters. Keeping its
	// seed fixed for its lifetime keeps the film coherent while it travels.
	float lifetime = mix(0.6667, mix(0.467, 1.0, UV2.x), is_film);
	float clock = TIME / lifetime + COLOR.r + source_phase;
	float cycle = floor(clock);
	particle_age = fract(clock);
	float elapsed = particle_age * lifetime;
	stamp_seed = vec2(hash(vec2(UV2.y * 74.7, cycle)), hash(vec2(COLOR.a * 126.7, cycle + 43.82)));

	vec3 source = VERTEX;
	source.x += (stamp_seed.x - 0.5) * 0.88 * size_scale;
	source.z += (stamp_seed.y - 0.5) * mix(0.58, 1.26, is_film) * size_scale;
	float azimuth = TAU * hash(stamp_seed * vec2(21.3, 33.1));
	float cone = mix(0.157, 1.001, is_film) * sqrt(hash(stamp_seed * 52.61));
	float speed = mix(mix(2.9, 5.51, stamp_seed.y), mix(1.41, 5.61, stamp_seed.y), is_film);
	vec2 radial = source.xz - vec2(0.12, 0.52) * size_scale;
	float radial_length = length(radial);
	vec2 radial_direction = radial / max(radial_length, 0.19 * size_scale);
	float impulse = mix(2.75, 3.35, is_film) * (1.0 - smoothstep(0.15, 3.24 * size_scale, radial_length));
	vec2 lateral_velocity = vec2(cos(azimuth), sin(azimuth)) * (sin(cone) * speed);
	lateral_velocity += radial_direction * impulse + vec2(0.0, mix(0.84, 1.14, is_film));

	vec3 center = source;
	center.xz += lateral_velocity * elapsed * (1.0 - 0.17 * elapsed) * size_scale;
	center.y += (cos(cone) * speed * elapsed - 4.75 * elapsed * elapsed) * size_scale;

	// The original effects use compact particle silhouettes. A partly tilted
	// affine plane gives the flying film rotation without a fixed ribbon.
	mat3 local_from_world = inverse(mat3(MODEL_MATRIX));
	vec3 eye = local_from_world * (CAMERA_POSITION_WORLD - MODEL_MATRIX[3].xyz);
	vec3 view_ray = normalize(eye - center);
	vec3 fixed_normal = normalize(vec3(cos(azimuth), 0.64 * (COLOR.b - 0.41), sin(azimuth)));
	vec3 plane_normal = normalize(view_ray + fixed_normal * mix(0.16, 0.43, is_film));
	vec3 view_right = normalize(local_from_world * INV_VIEW_MATRIX[0].xyz);
	vec3 right = normalize(view_right - plane_normal * dot(plane_normal, view_right));
	vec3 up = normalize(cross(plane_normal, right));
	float spin = mix(mix(0.174, 1.397, UV2.x), mix(0.349, 0.873, UV2.x), is_film);
	spin *= stamp_seed.x < 0.5 ? -1.0 : 1.0;
	float rotation = mix((COLOR.b - 0.5) * TAU, (stamp_seed.y - 0.5) * 0.74, is_film) + spin * elapsed;
	float film_size = mix(0.25, 1.253, smoothstep(0.0, 0.66, particle_age));
	film_size -= 0.053 * smoothstep(0.66, 1.0, particle_age);
	float radius = mix(mix(0.63, 1.02, COLOR.a), mix(0.41, 0.63, COLOR.a), is_film) * size_scale;
	radius *= mix(1.0 - 0.5 * particle_age, film_size, is_film);
	vec2 quad = turn((UV * 2.0 - 1.0) * vec2(mix(1.10, 1.15, is_film), mix(1.0, 0.87, is_film)), rotation);
	vec3 point = center + radius * (right * quad.x + up * quad.y);
	local_height = point.y;
	distance_downstream = point.z;
	NORMAL = normalize(mix(plane_normal, vec3(0.0, 1.0, 0.0), 0.45));
	VERTEX = point;
}

float filtered_noise(vec2 point) {
	vec2 width = fwidth(point);
	float resolve = 1.0 - smoothstep(0.29, 0.93, max(width.x, width.y));
	return mix(0.5, value_noise(point), resolve);
}

float ellipse(vec2 point, vec2 center, vec2 radius) {
	return (length((point - center) / radius) - 1.0) * min(radius.x, radius.y);
}

float union_smooth(float a, float b, float width) {
	float blend = clamp(0.5 + (b - a) / (2.0 * width), 0.0, 1.0);
	return mix(b, a, blend) - width * blend * (1.0 - blend);
}

float film_distance(vec2 point) {
	// Asymmetric, wrinkled collecting sheet with broad joined lobes. The
	// porous margin opens around a pair of larger holes instead of filaments.
	float style = hash(floor(stamp_seed * 4.0) + vec2(6.13, 8.52));
	vec2 main = turn(point, (style - 0.5) * 0.82);
	float low = filtered_noise(main * 2.6 + stamp_seed * 19.7);
	float crease = filtered_noise(main * vec2(6.3, 5.1) - stamp_seed * 12.3);
	main += vec2(low - 0.5, crease - 0.5) * vec2(0.21, 0.12);
	float body = ellipse(main, vec2(-0.065, -0.035), vec2(0.49, 0.47));
	float shoulder = ellipse(main, vec2(0.24, 0.29 - style * 0.31), vec2(0.39, 0.31));
	float tip = ellipse(main, vec2(-0.33 + style * 0.17, 0.39), vec2(0.21, 0.36));
	float lower = ellipse(main, vec2(style * 0.29, -0.32), vec2(0.43, 0.24));
	float sheet = union_smooth(union_smooth(body, shoulder, 0.16), union_smooth(tip, lower, 0.15), 0.12);
	float hole = ellipse(main, vec2(0.38 - style * 0.27, -0.092 - style * 0.29), vec2(0.13, 0.19));
	float tear = ellipse(main, vec2(0.48 - style * 0.26, 0.29), vec2(0.21, 0.14));
	return max(sheet, max(-hole, -tear)) + (crease - 0.5) * 0.050;
}

vec2 film_color_and_alpha(vec2 point) {
	float distance = film_distance(point);
	float aa = 0.018 + fwidth(distance) * 0.64;
	float cover = 1.0 - smoothstep(-aa, aa, distance);
	vec2 travel_axis = turn(point, (stamp_seed.x - 0.5) * 1.68);
	float thickness = filtered_noise(travel_axis * vec2(3.8, 5.2) - stamp_seed * 36.2);
	float fold = filtered_noise(travel_axis * vec2(7.9, 16.2) + stamp_seed * 15.5);
	float breaks = filtered_noise(travel_axis * vec2(15.5, 24.0) - stamp_seed * 47.2);
	float crests = smoothstep(0.58, 0.79, fold * 0.73 + breaks * 0.27);
	float tear_edge = 1.0 - smoothstep(0.017, 0.083 + aa, abs(distance));
	float tear_glints = tear_edge * smoothstep(0.56, 0.77, breaks) * smoothstep(0.33, 0.65, fold);
	// Wet films remain semi-transparent between their small, broken glints.
	// Coverage follows the water in the sheet instead of its bright contour.
	float gray = clamp(0.16 + 0.29 * thickness + 0.55 * max(crests, tear_glints), 0.0, 1.0);
	float wet_coverage = smoothstep(0.15, 0.79, thickness * 0.77 + fold * 0.23);
	return vec2(gray, cover * mix(0.25, 0.96, wet_coverage));
}

vec2 knot_color_and_alpha(vec2 point) {
	// One evolving compact knot represents an aerated drop cluster. It
	// shrinks as separate threads scatter, while the mist is handled elsewhere.
	float time = particle_age * 2.75;
	vec2 flutter = vec2(sin(time * 2.1 + stamp_seed.x * TAU), cos(time * 1.56 - stamp_seed.y * TAU)) * 0.10;
	float broad = filtered_noise(point * 2.8 + flutter * 2.0 + stamp_seed * 24.0);
	float ridged = filtered_noise(point * vec2(5.2, 6.1) - vec2(time, 0.31 * time) + stamp_seed * 8.0);
	float bubbles = filtered_noise(point * 10.2 + vec2(time * 2.13, -0.79 * time) - stamp_seed * 19.1);
	vec2 main = turn(point, stamp_seed.y * 2.2);
	float body = ellipse(main, vec2(-0.055, 0.18) - flutter, vec2(0.57, 0.49));
	float side = ellipse(main, vec2(0.31, -0.08) + flutter, vec2(0.38, 0.44));
	float foot = ellipse(main, vec2(-0.27, -0.26) + flutter * 0.45, vec2(0.35, 0.36));
	float shape = union_smooth(union_smooth(body, side, 0.17), foot, 0.14);
	float contour = shape + (broad - 0.5) * 0.28 + (ridged - 0.5) * 0.095;
	float aa = 0.042 + fwidth(contour) * 0.64;
	float cover = 1.0 - smoothstep(-0.25 - aa, 0.06 + aa, contour);
	float density = broad * 0.50 + ridged * 0.37 + bubbles * 0.13;
	float bright = smoothstep(0.26, 0.77, density + (1.0 - smoothstep(0.05, 0.25, abs(contour))) * 0.055);
	return vec2(bright, cover * mix(0.32, 0.91, bright));
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	vec2 mask = is_film > 0.5 ? film_color_and_alpha(point) : knot_color_and_alpha(point);
	float life_alpha = smoothstep(0.0, mix(0.20, 0.19, is_film), particle_age) *
			(1.0 - smoothstep(mix(0.78, 0.22, is_film), 1.0, particle_age));
	float pool_edge = 0.013 + fwidth(local_height) * 0.52;
	// The pool is transparent and absent from scene depth. As plates arc
	// downstream, dissolve them above the water rather than let the bottom
	// of the card appear to float across the surface.
	float dispersal = smoothstep(1.8, 4.0, distance_downstream / size_scale);
	float above_pool = smoothstep(-0.035 - pool_edge, mix(0.13, 0.82, dispersal) + pool_edge, local_height);
	float runout = 1.0 - smoothstep(2.7, 4.7, distance_downstream / size_scale);
	float quad_edge = 1.0 - smoothstep(0.87, 1.0, max(abs(point.x), abs(point.y)));

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 solid = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float gap = VERTEX.z - solid.z / max(solid.w, 0.00001);
	float depth_width = min(0.22, fwidth(VERTEX.z) * 0.52);
	float depth_fade = smoothstep(0.009, mix(0.39, 0.075, is_film) * size_scale + depth_width, gap);
	float near_fade = smoothstep(0.14, 0.66, -VERTEX.z);

	vec3 film_tone = mix(vec3(0.24, 0.30, 0.29), vec3(0.94, 0.92, 0.87), mask.x);
	vec3 knot_tone = mix(vec3(0.48, 0.51, 0.46), vec3(0.92, 0.91, 0.85), mask.x);
	ALBEDO = mix(knot_tone, film_tone, is_film);
	EMISSION = ALBEDO * mix(0.083, 0.154, mask.x);
	ALPHA = mask.y * mix(0.60 * knot_opacity, 0.66 * film_opacity, is_film) * life_alpha * above_pool * runout * quad_edge * depth_fade * near_fade;
}
