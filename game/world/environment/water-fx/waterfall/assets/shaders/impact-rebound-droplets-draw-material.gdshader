
shader_type spatial;
render_mode blend_add, depth_draw_never, cull_disabled, shadows_disabled, ambient_light_disabled;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform bool authored = false;

varying flat float lifetime;
varying flat float brightness;
varying flat float pixel_coverage;

void vertex() {
	lifetime = clamp(INSTANCE_CUSTOM.y / max(INSTANCE_CUSTOM.w, 0.001), 0.0, 1.0);
	brightness = INSTANCE_CUSTOM.z;
	mat4 particle = MODELVIEW_MATRIX;
	float diameter = INSTANCE_CUSTOM.x;

	// Preserve energy when a distant droplet is smaller than a pixel.
	// A tiny round footprint survives filtering without a velocity streak.
	float projective = abs(PROJECTION_MATRIX[3][3]) < 0.5 ? max(0.14, -particle[3].z) : 1.0;
	float pixel_size = 2.0 * projective / max(abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y, 1.0);
	float visible_size = max(diameter, pixel_size * 2.70);
	pixel_coverage = min(1.0, 0.25 + 1.04 * sqrt(diameter / max(visible_size, 0.001)));
	MODELVIEW_MATRIX = mat4(vec4(visible_size, 0.0, 0.0, 0.0), vec4(0.0, visible_size, 0.0, 0.0),
			vec4(0.0, 0.0, 1.0, 0.0), particle[3]);
	MODELVIEW_NORMAL_MATRIX = mat3(1.0);
	if (authored) {
		vec2 projected = particle[2].xy;
		float speed = length(projected);
		vec2 direction = speed > 0.01 ? projected / speed : vec2(0.0, 1.0);
		float stretch = mix(1.0, 2.9, smoothstep(0.05, 1.78, speed));
		MODELVIEW_MATRIX[0].xy = vec2(direction.y, -direction.x) * visible_size;
		MODELVIEW_MATRIX[1].xy = direction * (visible_size * stretch);
		pixel_coverage /= sqrt(stretch);
	}
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float round_mask = 1.0 - smoothstep(0.06, 0.96, dot(point, point));
	if (round_mask < 0.006 || pixel_coverage < 0.014) {
		discard;
	}
	float contact = 1.0;
	float depth = texture(scene_depth, SCREEN_UV).r;
	if (depth > 0.000001) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 opaque = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		float gap = VERTEX.z - opaque.z / max(opaque.w, 0.00001);
		contact = smoothstep(0.0, authored ? 0.42 : 0.095, gap);
	}
	float entry = smoothstep(0.0, 0.075, lifetime);
	float exit = 1.0 - smoothstep(0.78, 1.0, lifetime);
	float near_fade = smoothstep(0.38, 1.1, -VERTEX.z);
	float far_fade = 1.0 - smoothstep(24.0, 48.0, -VERTEX.z);
	vec3 body_color = vec3(0.61, 0.68, 0.665);
	ALBEDO = body_color;
	float glint = smoothstep(0.31, 0.93, brightness);
	EMISSION = body_color * mix(0.43, authored ? 1.30 : 1.86, glint) * EXPOSURE;
	ROUGHNESS = 0.87;
	SPECULAR = 0.0;
	ALPHA = round_mask * pixel_coverage * contact * entry * exit * near_fade * far_fade * mix(0.52, 0.98, glint);
}

void light() {
	vec3 light_color = LIGHT_COLOR / 3.14159265;
	DIFFUSE_LIGHT += min(light_color * 0.20, vec3(0.20)) * ATTENUATION;
}
