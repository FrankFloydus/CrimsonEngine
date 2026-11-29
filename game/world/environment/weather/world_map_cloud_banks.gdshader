shader_type spatial;
render_mode unshaded, blend_mix, cull_disabled, depth_draw_never, shadows_disabled, fog_disabled;

uniform sampler2D bank_art : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest;
uniform vec2 art_phase = vec2(0.0);
uniform float u_drift;
uniform float bank_opacity = 0.5;
uniform float facing_opacity = 1.0;
uniform float terrain_fade_distance = 16.0;
uniform vec4 shadow_color : source_color = vec4(0.57, 0.64, 0.69, 1.0);
uniform vec4 light_color : source_color = vec4(0.92, 0.94, 0.95, 1.0);

varying vec3 world_position;

void vertex() {
	world_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	float bank_weight = COLOR.a;
	vec4 art = texture(bank_art, UV + art_phase + vec2(u_drift, 0.0));
	// Dense edges retain large cloud bodies. Inland, only the brightest filaments
	// survive the opacity response, keeping the map readable under all four shelves.
	float mask_floor = mix(0.81, 0.51, bank_weight);
	float relief = dot(art.rgb, vec3(0.2126, 0.7152, 0.0722));
	float cloud_density = art.a + (relief - 0.33) * 0.25;
	float opacity = smoothstep(mask_floor, min(mask_floor + 0.36, 1.0), cloud_density);
	float facing = max(normalize(CAMERA_POSITION_WORLD - world_position).y, 0.0);
	opacity *= bank_weight * bank_opacity * mix(0.76, facing_opacity, facing);
	if (opacity < 0.003) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
	if (depth > 0.0) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
		vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
		vec4 ground = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
		float separation = VERTEX.z - ground.z / ground.w;
		opacity *= smoothstep(0.0, terrain_fade_distance, separation);
	}
	ALBEDO = mix(shadow_color.rgb, light_color.rgb, smoothstep(0.12, 0.70, relief));
	ALPHA = opacity;
}
