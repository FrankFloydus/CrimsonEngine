shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_front, ambient_light_disabled, shadows_disabled, specular_disabled;

uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform sampler2D vapor_field : repeat_enable, filter_linear_mipmap;
uniform vec3 half_size = vec3(3.45, 2.00, 2.55);
uniform float extinction : hint_range(0.0, 2.0) = 0.9;
uniform float phase = 0.0;

// Local stream velocities in meters per second. +Z points downstream.
uniform vec3 skirt_flow = vec3(0.02, -1.40, 1.25);
uniform vec3 fill_flow = vec3(0.03, -0.86, -3.34);

varying vec3 local_position;
varying flat vec3 local_eye;
varying flat vec3 local_view_direction;

void vertex() {
	mat4 view_to_local = inverse(MODELVIEW_MATRIX);
	local_position = VERTEX;
	local_eye = view_to_local[3].xyz;
	local_view_direction = -view_to_local[2].xyz;
}

float density_at(vec3 point) {
	vec3 bounds = point / half_size;
	float up = bounds.y * 0.5 + 0.5;
	float spread = smoothstep(-0.40, 0.74, bounds.z);
	// The dense skirt fog scrolls down and out in a rooted volume. The
	// independently emitted steam rises, and the angled fill carries a
	// second, opposing strand underneath it.
	vec3 skirt_point = point - skirt_flow * TIME;
	vec3 fill_point = point - fill_flow * TIME;
	vec2 fog_uv = vec2(skirt_point.x + 0.48 * skirt_point.z, skirt_point.y - 0.28 * skirt_point.z) * vec2(0.20, 0.27);
	vec2 fill_uv = vec2(fill_point.z - 0.50 * fill_point.x, fill_point.y + 0.32 * fill_point.x) * vec2(0.24, 0.39);
	vec2 swell = textureLod(vapor_field, fog_uv + vec2(phase, 0.0), 0.0).rg;
	float fold = textureLod(vapor_field, fill_uv + vec2(0.0, phase * 0.73) + (swell - 0.5) * 0.10, 0.0).r;
	float shoulder = abs(bounds.x + 0.16 * bounds.z + (swell.g - 0.5) * 0.24);
	float sides = 1.0 - smoothstep(0.30 + 0.16 * spread, 0.94, shoulder);
	float along = smoothstep(-0.98, -0.68, bounds.z) * (1.0 - smoothstep(0.38, 0.92, bounds.z));
	float outlets = 0.13 * sin(bounds.x * 5.1 + phase * 6.283 - TIME * 0.47);
	float crest = (0.83 + (swell.r - 0.5) * 0.55 + (fold - 0.5) * 0.24 + outlets) * (1.0 - spread * 0.35);
	float vertical = smoothstep(0.025, 0.12, up) * (1.0 - smoothstep(crest * 0.52, min(crest + 0.1, 0.99), up));
	float broken_fill = smoothstep(0.33, 0.66, 0.61 * swell.r + 0.39 * fold);
	float openings = 1.0 - smoothstep(0.27, 0.68, up) * (1.0 - broken_fill) * 0.60;
	return vertical * sides * along * mix(0.11, 1.0, broken_fill) * openings;
}

void fragment() {
	float proxy_depth = max(-VERTEX.z, 0.0001);
	vec3 origin = local_eye;
	vec3 ray = (local_position - origin) / proxy_depth;
	if (PROJECTION_MATRIX[3][3] > 0.5) {
		ray = local_view_direction;
		origin = local_position - ray * proxy_depth;
	}
	vec3 safe_ray = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(ray, vec3(0.0))) * max(abs(ray), vec3(0.0001));
	vec3 back = (-half_size - origin) / safe_ray;
	vec3 front = (half_size - origin) / safe_ray;
	vec3 near_hit = min(back, front);
	vec3 far_hit = max(back, front);
	float start = max(0.015, max(near_hit.x, max(near_hit.y, near_hit.z)));
	float exit_depth = min(far_hit.x, min(far_hit.y, far_hit.z));
	float depth = texture(scene_depth, SCREEN_UV).r;
	float opaque_depth = exit_depth + 1.0;
	if (depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 hit = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		opaque_depth = -hit.z / max(hit.w, 0.00001);
	}
	float end = min(exit_depth, opaque_depth);
	if (end <= start) {
		discard;
	}

	const int MAX_SAMPLES = 28;
	float metres_per_depth = length(ray);
	// Keep sampling locations stable against the silhouette. Only the final
	// segment shortens when rock or the opaque part of the fall occludes vapor.
	float step_depth = max(0.18 / metres_per_depth, (exit_depth - start) / float(MAX_SAMPLES));
	float optical_depth = 0.0;
	float visible_depth = start;
	bool found_visible_depth = false;
	for (int i = 0; i < MAX_SAMPLES; i++) {
		float segment_start = start + float(i) * step_depth;
		float segment = min(step_depth, end - segment_start);
		if (segment <= 0.0 || optical_depth >= 1.50) {
			break;
		}
		float distance = segment_start + segment * 0.5;
		float contact = smoothstep(0.0, 0.19, (opaque_depth - distance) * metres_per_depth);
		optical_depth += density_at(origin + ray * distance) * segment * metres_per_depth * extinction * contact;
		if (!found_visible_depth && optical_depth >= 0.003) {
			visible_depth = distance;
			found_visible_depth = true;
		}
	}
	float coverage = 1.0 - exp(-optical_depth);
	if (coverage < 0.003) {
		discard;
	}
	// Use the first visible density, rather than the proxy box's back face,
	// for depth testing against the depth already written by the river.
	vec4 projected = PROJECTION_MATRIX * vec4(0.0, 0.0, -visible_depth, 1.0);
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	DEPTH = projected.z / projected.w * 0.5 + 0.5;
#else
	DEPTH = projected.z / projected.w;
#endif
	vec3 water_white = mix(vec3(0.70, 0.72, 0.71), vec3(0.91, 0.89, 0.85), sqrt(coverage));
	ALBEDO = water_white;
	EMISSION = water_white * mix(0.10, 0.31, coverage) * EXPOSURE;
	ROUGHNESS = 1.0;
	ALPHA = coverage * 0.90 * smoothstep(0.003, 0.018, coverage);
}

void light() {
	if (LIGHT_IS_DIRECTIONAL) {
		vec3 incoming = LIGHT_COLOR * 0.318309886;
		float luma = dot(incoming, vec3(0.2126, 0.7152, 0.0722));
		float forward = max(0.0, dot(-LIGHT, VIEW));
		vec3 skylight = mix(vec3(luma), incoming, 0.28);
		DIFFUSE_LIGHT += ALBEDO * min(skylight * (0.52 + 0.15 * forward), vec3(0.45)) * ATTENUATION;
	}
}
