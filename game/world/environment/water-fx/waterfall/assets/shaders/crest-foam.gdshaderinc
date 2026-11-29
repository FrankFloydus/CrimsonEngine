uniform sampler2D foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform float scroll_period : hint_range(0.1, 30.0) = 2.0;
uniform bool compact_strip = true;
uniform vec2 texture_repeats = vec2(1.98, 1.52);
uniform vec2 texture_offset = vec2(0.0);
uniform float lane_offset = 0.0;
uniform float opacity : hint_range(0.0, 1.0) = 0.80;
instance uniform float seed_phase = 0.0;
instance uniform float flow_scale : hint_range(0.0, 3.0) = 1.0;

vec4 crest_foam(vec2 uv, float time_seconds) {
	float u = uv.x * 2.0 - 1.0;
	float v = uv.y;
	float strip_v = compact_strip ? (v - 0.56) / 0.44 : v;
	vec2 coords = vec2(uv.x, strip_v) * texture_repeats + texture_offset;
	coords.x += seed_phase + 0.09 * sin(strip_v * 4.6 + seed_phase);
	coords.y += -time_seconds * flow_scale / scroll_period;
	vec3 field = texture(foam_texture, coords).rgb;
	float rim = abs(u - lane_offset + 0.14 * sin(v * 4.7 + seed_phase));
	float width = compact_strip ? 0.36 : 0.24;
	float across = 1.0 - smoothstep(width, 0.99, rim);
	float along = smoothstep(0.0, 0.24, strip_v) * (1.0 - smoothstep(0.67, 1.0, strip_v));
	float vertex_opacity = across * along;
	float texture_alpha = compact_strip ? mix(0.86, 1.0, field.g) : mix(field.r, field.g, 0.32);
	float crest = compact_strip ? field.g : mix(field.g, field.b, 0.45);
	vec3 shaded = mix(vec3(0.31, 0.38, 0.36), vec3(0.64, 0.68, 0.64), crest);
	return vec4(shaded, vertex_opacity * texture_alpha * opacity);
}

float crest_depth_fade(vec2 screen_uv, float view_z, mat4 inverse_projection) {
	float depth = texture(scene_depth, screen_uv).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = inverse_projection * vec4(screen_uv * 2.0 - 1.0, depth, 1.0);
	float gap = view_z - opaque.z / max(opaque.w, 0.00001);
	return smoothstep(0.014, 0.13, gap);
}

void fragment() {
	vec4 foam = crest_foam(UV, TIME);
	ALBEDO = foam.rgb;
	ROUGHNESS = 0.86;
	SPECULAR = 0.0;
	ALPHA = foam.a * crest_depth_fade(SCREEN_UV, VERTEX.z, INV_PROJECTION_MATRIX);
}
