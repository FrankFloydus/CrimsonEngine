shader_type spatial;
render_mode unshaded, blend_mix, cull_disabled, depth_draw_never, shadows_disabled;

uniform sampler2D bank_atlas : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest;
uniform vec3 bank_color = vec3(0.66, 0.70, 0.74);
uniform vec3 distant_color = vec3(0.64, 0.69, 0.73);
uniform float drift;
uniform float density = 1.0;
uniform float flash;
uniform bool in_weather = false;
instance uniform vec2 row_limits = vec2(0.0, 0.20);
instance uniform float phase;
instance uniform float detail_layer : hint_range(0.0, 1.0) = 0.0;
instance uniform float distant_opacity : hint_range(0.0, 1.0) = 1.0;
instance uniform float sheet_opacity : hint_range(0.0, 1.0) = 1.0;
instance uniform float source_opacity = 1.0;

varying float sheet_facing;

void vertex() {
	vec3 sheet_normal = normalize(MODEL_NORMAL_MATRIX * vec3(0.0, 0.0, 1.0));
	vec3 to_camera = normalize(CAMERA_POSITION_WORLD - MODEL_MATRIX[3].xyz);
	sheet_facing = abs(dot(sheet_normal, to_camera));
}

void fragment() {
	vec2 uv = UV;
	float wind_phase = TAU * (drift + phase);
	uv.x = mix(uv.x, 1.0 - uv.x, step(0.55, phase));
	uv.x += 0.04 * sin(wind_phase + uv.y * 1.25);
	uv.y = mix(row_limits.x, row_limits.y, clamp(uv.y, 0.0, 1.0));
	vec4 art = texture(bank_atlas, uv);
	float opacity = art.a * COLOR.a * density * source_opacity * sheet_opacity;
	float relief = dot(art.rgb, vec3(0.2126, 0.7152, 0.0722));
	vec3 tint = bank_color;
	float relief_gain = mix(0.86, 1.28, relief);
	if (in_weather) {
		float distance_to_eye = length(VERTEX);
		float near_fade = smoothstep(38.0, 125.0, distance_to_eye);
		float far_fade = 1.0 - smoothstep(3100.0, 5400.0, distance_to_eye);
		float detail_fade = 1.0 - smoothstep(620.0, 1740.0, distance_to_eye);
		float distance_mix = smoothstep(420.0, 2400.0, distance_to_eye);
		// Each bank sheet keeps one continuous opacity field through its bends.
		float overhead = -(mat3(INV_VIEW_MATRIX) * normalize(VERTEX)).y;
		float overhead_fade = 1.0 - 0.78 * smoothstep(0.14, 0.48, overhead);
		float grazing_fade = smoothstep(0.075, 0.42, sheet_facing);
		opacity *= near_fade * far_fade * mix(1.0, detail_fade, detail_layer) * overhead_fade * grazing_fade;
		opacity *= mix(1.0, distant_opacity, distance_mix);
		tint = mix(bank_color, distant_color, distance_mix);
		relief_gain = mix(relief_gain, 1.0, 0.72 * distance_mix);
		float depth = texture(scene_depth, SCREEN_UV).r;
		if (depth > 0.0) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
			vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
			vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
			vec4 ground = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
			float separation = VERTEX.z - ground.z / ground.w;
			opacity *= smoothstep(0.0, 28.0, separation);
		}
	}
	ALBEDO = tint * relief_gain + flash * vec3(0.20, 0.24, 0.30);
	ALPHA = clamp(opacity, 0.0, 1.0);
}
