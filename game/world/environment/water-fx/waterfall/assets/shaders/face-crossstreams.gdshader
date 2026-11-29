shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_lambert_wrap, shadows_disabled;

uniform sampler2D flow_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform float scroll_period : hint_range(0.1, 30.0) = 3.0;
uniform float opacity : hint_range(0.0, 1.0) = 0.78;
uniform float surface_offset : hint_range(0.0, 0.12) = 0.022;
uniform float fall_height : hint_range(0.5, 120.0) = 10.65;
instance uniform float phase = 0.0;
instance uniform float lobe_u_start = 0.0;

// Lower and upper across-lobe centers, half-width, and upper extent above the toe.
// The last two pairs follow the measured near-bank lanes rather than peeling away.
const vec4 COURSES[7] = vec4[7](
	vec4(0.308, 0.492, 0.049, 0.98), vec4(0.414, 0.528, 0.035, 0.70),
	vec4(0.574, 0.698, 0.050, 0.98), vec4(0.685, 0.737, 0.035, 0.68),
	vec4(0.813, 0.894, 0.049, 0.97), vec4(0.952, 0.962, 0.028, 0.65),
	vec4(1.001, 0.988, 0.028, 1.02)
);

varying float local_height;

void vertex() {
	local_height = VERTEX.y;
	VERTEX += NORMAL * surface_offset;
}

float palette_coverage(float texture_alpha, float fade_alpha) {
	// The opacity input shifts the threshold as well as attenuating the plateau.
	float onset = 0.73 - 1.02 * fade_alpha;
	float shoulder = 0.97 - 0.95 * fade_alpha * fade_alpha;
	float footprint = min(fwidth(texture_alpha) * 0.4, 0.08);
	return (0.40 + 0.23 * fade_alpha) * smoothstep(0.02, 0.21, fade_alpha) *
			smoothstep(onset - footprint, shoulder + footprint, texture_alpha);
}

float depth_coverage(vec2 screen_uv, float view_z, mat4 inverse_projection) {
	float depth = texture(scene_depth, screen_uv).r;
	if (depth <= 0.000001) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = (depth * 2.0) - 1.0;
#endif
	vec4 scene = inverse_projection * vec4(screen_uv * 2.0 - 1.0, depth, 1.0);
	float gap = view_z - scene.z / max(scene.w, 0.00001);
	return clamp(gap / 0.05, 0.0, 1.0);
}

void fragment() {
	float down = UV.y;
	float span = (UV.x - lobe_u_start) * 2.0;
	float height = 1.0 + local_height / fall_height;
	float elevation_turn = smoothstep(0.54, 0.88, height);
	float flow_time = TIME / scroll_period;
	float flow_v = 3.17 * down + 1.59 * smoothstep(0.03, 0.64, down) - flow_time;
	float silhouette_fade = 1.0 - smoothstep(0.985, 1.0, span);
	float angle_fade = smoothstep(0.1736, 0.4226, dot(normalize(NORMAL), normalize(VIEW)));
	float common_fade = opacity * silhouette_fade * angle_fade * depth_coverage(SCREEN_UV, VERTEX.z, INV_PROJECTION_MATRIX);
	float coverage = 0.0;
	float shade = 0.0;
	for (int i = 0; i < 7; i++) {
		vec4 measured = COURSES[i];
		float lane = mix(measured.x, measured.y, elevation_turn);
		// The other placed instance measures about one percent farther across its lobe.
		lane += lobe_u_start < 0.25 ? 0.009 : 0.0;
		float delta = (span - lane) / measured.z;
		float wake = 1.0 - smoothstep(0.18, 1.0, abs(delta));
		float core = 1.0 - smoothstep(0.02, 0.59, abs(delta + 0.10));
		float vertex_alpha = mix(wake * 0.61, max(wake * 0.61, core), 0.7);
		float interval = (1.0 - smoothstep(measured.w - 0.19, measured.w, height)) * smoothstep(-0.01, 0.11, height);
		float phase_bias = float(i) * 0.279;
		vec2 coordinates = vec2(0.34 * delta + phase + float(i) * 0.143, flow_v + phase_bias);
		vec3 film = texture(flow_texture, coordinates).rgb;
		vec3 detail = texture(flow_texture, coordinates * vec2(1.72, 2.3) + vec2(0.21, 0.63)).rgb;
		float tile_alpha = mix(film.g, detail.r, 0.31);
		float birth = smoothstep(0.36, 0.70, texture(flow_texture, vec2(0.61 * phase_bias, 0.57 * flow_v + phase)).g);
		float layer = palette_coverage(tile_alpha, common_fade * vertex_alpha * interval * mix(0.31, 1.0, birth));
		coverage = max(coverage, layer);
		shade = max(shade, layer * (0.54 * film.g + 0.46 * detail.b));
	}
	ALBEDO = mix(vec3(0.28, 0.33, 0.30), vec3(0.72, 0.76, 0.70), clamp(shade / max(coverage, 0.006), 0.0, 1.0));
	ROUGHNESS = 0.79;
	SPECULAR = 0.10;
	ALPHA = coverage;
}
