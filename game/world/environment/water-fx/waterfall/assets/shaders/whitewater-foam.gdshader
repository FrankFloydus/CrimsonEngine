shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_lambert_wrap, shadows_disabled;

uniform sampler2D foam_fields : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D flow_fields : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform float fall_arc_length : hint_range(1.0, 100.0) = 13.656074;
uniform float scroll_period : hint_range(0.1, 30.0) = 3.2;
uniform vec2 tile_repeats = vec2(13.26, 1.39956);
uniform float softness : hint_range(0.015, 0.45) = 0.055;
uniform float foam_opacity : hint_range(0.0, 1.0) = 0.92;

float depth_fade(vec2 screen_uv, float view_z, mat4 inverse_projection, float around_join, float view_to_normal) {
	float depth = texture(scene_depth, screen_uv).r;
	bool has_opaque = depth > 0.000001;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = inverse_projection * vec4(screen_uv * 2.0 - 1.0, depth, 1.0);
	float gap = has_opaque ? view_z - opaque.z / max(opaque.w, 0.00001) : 2.0;
	// Inside the joined water profiles, replace the occluder discontinuity
	// with the real separation between the foam and its solid backing.
	// Continue to feather actual intersections against nearby terrain.
	const float BODY_CLEARANCE = 0.037;
	float backing_gap = BODY_CLEARANCE / max(view_to_normal, 0.10);
	float contact = smoothstep(0.003, 0.021, gap * view_to_normal);
	float regular_fade = smoothstep(0.003, softness, gap);
	float joined_fade = smoothstep(0.003, softness, backing_gap) * contact;
	return mix(regular_fade, joined_fade, around_join);
}

float shell_alpha(float texture_alpha, float vertex_alpha) {
	// The authored fade moves the alpha response progressively into darker
	// parts of the texture along the fall, as a two-coordinate palette does.
	float onset = max(0.025, 0.63 - 0.70 * vertex_alpha);
	float blend_width = mix(0.30, 0.10, smoothstep(0.58, 0.90, vertex_alpha));
	float footprint = min(fwidth(texture_alpha) * 0.43, 0.08);
	float coverage = smoothstep(onset - footprint, onset + blend_width + footprint, texture_alpha);
	return coverage * 0.59 * smoothstep(0.02, 0.69, vertex_alpha);
}

void fragment() {
	float down = UV.y;
	float course = clamp(UV2.y / fall_arc_length, 0.0, 1.0);
	// Track the visible run from the upper waterline to the strike. Foam
	// stretches as the falling current accelerates around the shoulder.
	float launch_curve = (1.0 - exp(-6.0 * course)) / (1.0 - exp(-6.0));
	float travel = 0.63 * course + 0.37 * launch_curve;
	vec2 coords = vec2(UV.x * tile_repeats.x, travel * tile_repeats.y - TIME / scroll_period);
	vec3 lanes = texture(flow_fields, vec2(UV.x * 3.1, 0.53 * coords.y)).rgb;
	vec3 film = texture(foam_fields, coords + vec2(0.19 * (lanes.b - 0.5), 0.06 * lanes.g)).rgb;

	float border = smoothstep(0.018, 0.14, min(UV.x, 1.0 - UV.x));
	float plunge = 1.0 - smoothstep(0.94, 1.0, down);
	float vertex_profile = 0.56 * smoothstep(0.04, 0.33, down) + 0.365 * smoothstep(0.02, 0.93, down);
	float vertex_alpha = vertex_profile * border * plunge;
	// Keep finer openings within the broad ribbons moving with the film.
	vec2 grain_course = coords * vec2(1.33, 2.14) + vec2(0.41, 0.39);
	float grain = texture(foam_fields, grain_course).b;
	float texture_alpha = clamp(mix(film.r, film.g, 0.69) + 0.20 * (grain - 0.5), 0.0, 1.0);
	float shade = mix(mix(film.g, film.b, 0.27), grain, 0.11);
	vec3 foam_color = mix(vec3(0.18, 0.25, 0.23), vec3(0.73, 0.75, 0.71), shade);
	ALBEDO = foam_color;
	EMISSION = foam_color * (0.033 + 0.031 * shade) * EXPOSURE;
	ROUGHNESS = 0.72;
	SPECULAR = 0.105;
	float behind_body = smoothstep(0.113, 0.153, min(UV.x, 1.0 - UV.x));
	float body_join = smoothstep(0.877, 0.922, down) * (1.0 - smoothstep(0.961, 0.991, down)) * behind_body;
	vec3 eye = normalize(VIEW);
	float view_to_normal = abs(dot(normalize(NORMAL), eye)) / max(abs(eye.z), 0.15);
	ALPHA = shell_alpha(texture_alpha, vertex_alpha) * foam_opacity *
			depth_fade(SCREEN_UV, VERTEX.z, INV_PROJECTION_MATRIX, body_join, view_to_normal);
}
