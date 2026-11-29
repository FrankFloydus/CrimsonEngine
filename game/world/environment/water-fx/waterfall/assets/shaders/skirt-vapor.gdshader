
shader_type spatial;
render_mode blend_mix, cull_disabled, depth_draw_never, ambient_light_disabled, shadows_disabled, specular_disabled;

uniform sampler2D vapor_field : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform vec2 area;
uniform bool skirt;
uniform float seed;
uniform float opacity_multiplier : hint_range(0.0, 1.5, 0.01) = 1.0;

varying flat float is_puff;
varying flat float cycle;
varying flat float opacity;
varying flat float variant;
varying float puff_age;
varying float puff_reach;
varying flat float puff_density_scale;

void vertex() {
	is_puff = step(0.5, COLOR.r);
	cycle = COLOR.b;
	opacity = COLOR.g;
	variant = COLOR.a;
	puff_age = 0.0;
	puff_reach = 0.0;
	puff_density_scale = 1.0;
	if (is_puff > 0.5) {
		float lifespan = skirt ? mix(1.08, 2.66, variant) : mix(0.50, 1.16, variant);
		float birth_clock = TIME / lifespan + cycle;
		float age = fract(birth_clock);
		float turn = fract(sin((floor(birth_clock) + seed) * 17.32 + cycle * 18.41) * 372.627);
		// The loose vapor follows moving parcels. Fade both ends of the
		// lifetime so resetting an emitter never jumps a visible sprite.
		puff_age = age;
		// A few well-separated parcels leave each skirt's denser body.
		bool fast_puff = skirt && COLOR.r < 0.9;
		vec3 flight = vec3(0.0, 0.0, 1.0);
		if (fast_puff) {
			// The two skirt emitters throw mist forward just above the pool.
			// Their overlay films and central churn use separate motion.
			float speed_roll = fract(sin((floor(birth_clock) - seed) * 28.74 + cycle * 49.36) * 323.537);
			float launch_speed = mix(2.44, 7.32, speed_roll);
			float pitch = radians(16.76 + (variant - 0.5) * 9.0);
			float splay = (turn - 0.5) * 0.30;
			flight = vec3(sin(splay) * cos(pitch), sin(pitch), cos(splay) * cos(pitch));

			// Scene scaling adjusts the footprint. It must not also slow the launch.
			vec3 scale = max(vec3(length(MODEL_MATRIX[0].xyz), length(MODEL_MATRIX[1].xyz),
					length(MODEL_MATRIX[2].xyz)), vec3(0.0001));
			vec3 local_flight = flight / scale;
			float travel_m = launch_speed * (1.0 - exp(-0.22 * age * lifespan)) / 0.22;
			float local_run = travel_m * local_flight.z;
			float limit = max(area.y * 0.92, 0.0001);
			puff_reach = local_run / limit;
			VERTEX += local_flight * min(travel_m, limit / local_flight.z);
			flight = local_flight;
		} else {
			float travel = (1.0 - exp(-1.28 * age)) / 0.722;
			VERTEX.z += area.y * travel * (skirt ? mix(0.38, 0.86, turn) : mix(0.31, 0.61, turn));
			float lift = skirt ? min(area.y * 0.35, 2.2) : min(area.y * 0.23, 1.2);
			VERTEX.y += lift * (sin(age * 2.07) * (0.58 + 0.42 * variant) + age * 0.13);
			VERTEX.x += area.y * (turn - 0.5) * 0.37 * travel;
		}

		mat3 view_to_local = inverse(mat3(MODELVIEW_MATRIX));
		vec3 right = normalize(view_to_local[0]);
		vec3 camera_up = normalize(view_to_local[1]);
		vec2 corner = UV * 2.0 - 1.0;
		float radius = min(area.x, area.y * 1.45) * mix(0.075, skirt ? 0.27 : 0.205, smoothstep(0.01, 0.88, age));
		radius *= mix(0.78, 1.15, variant) * (fast_puff ? 0.83 : 1.0);
		float tilt = (turn - 0.5) * 0.84 + (variant - 0.5) * 0.30 * age;
		if (fast_puff) {
			vec3 view_flight = normalize(mat3(MODELVIEW_MATRIX) * flight);
			float visible_motion = length(view_flight.xy);
			vec2 along = normalize(view_flight.xy + vec2(0.0001, 0.0));
			vec2 crosswise = vec2(-along.y, along.x);
			float elongation = mix(1.0, 1.48, smoothstep(0.15, 0.82, visible_motion));
			corner = mat2(along, crosswise) * vec2(corner.x * elongation, corner.y);
		} else {
			corner = mat2(vec2(cos(tilt), sin(tilt)), vec2(-sin(tilt), cos(tilt))) * corner;
			corner.x *= skirt ? 1.30 : 1.12;
		}
		vec2 puff_size = vec2(radius);
		if (skirt && !fast_puff) {
			// The mature skirt cloud grows early in its life. The low
			// runout parcels retain their original, narrower silhouettes.
			float birth_radius = 0.566 * mix(0.95, 1.05, variant);
			float world_radius = birth_radius * (1.0 + 2.0 * pow(age, 0.59));
			mat3 world_basis = mat3(MODEL_MATRIX);
			vec2 axis_scale = max(vec2(length(world_basis * right), length(world_basis * camera_up)), vec2(0.0001));
			vec2 world_span = world_radius * vec2(0.82, 1.0);
			// Counter the softer horizontal contour in the mask. Spread the
			// same vapor over the opening footprint instead of whitening it.
			corner.x /= 1.30;
			puff_size = world_span / axis_scale;
			float old_area = 1.30 * radius * radius * axis_scale.x * axis_scale.y;
			float new_area = world_span.x * world_span.y;
			puff_density_scale = clamp(mix(1.0, old_area / new_area, 0.40), 0.62, 1.2);
		}
		VERTEX += right * corner.x * puff_size.x + camera_up * corner.y * puff_size.y;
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
		float lifetime = smoothstep(0.015, skirt ? 0.19 : 0.11, puff_age) *
				(1.0 - smoothstep(0.50, 0.99, puff_age));
		density = smoothstep(0.30, 0.74, 0.48 * billow + 0.52 * coarse.r);
		float runout = 1.0 - smoothstep(0.68, 1.0, puff_reach);
		coverage = edge * perimeter * lifetime * runout * opacity * puff_density_scale * density * (skirt ? 1.20 : 1.0);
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
