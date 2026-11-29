shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled, fog_disabled;

uniform sampler2D artwork : source_color, filter_linear_mipmap, repeat_enable;
uniform int horizon_row = -1;
uniform bool horizon_fill = false;

varying float dome_elevation;

void vertex() {
	dome_elevation = normalize(VERTEX).y;
}

void fragment() {
	vec2 art_uv = UV;
	if (horizon_row >= 0) {
		art_uv.y = (float(horizon_row) + clamp(UV.y, 0.004, 0.996)) * 0.25;
	}
	vec4 art = horizon_fill ? vec4(0.53, 0.68, 0.82, 0.55) : texture(artwork, art_uv);
	ALBEDO = art.rgb;
	float lower_edge = horizon_fill ? smoothstep(-0.20, -0.09, dome_elevation) : 1.0;
	ALPHA = art.a * COLOR.a * lower_edge * 0.72;
}
