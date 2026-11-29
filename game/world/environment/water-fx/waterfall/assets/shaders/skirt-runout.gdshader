shader_type spatial;
render_mode unshaded, blend_mix, depth_draw_never, cull_disabled, shadows_disabled;

uniform sampler2D foam_fields : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform float phase_offset = 0.0;

global uniform vec3 crimson_water_effect_light;

const vec3 STRIP_PHASE = vec3(0.2391, 1.0283, 0.5347);

float hash(vec2 point) {
	vec3 bits = fract(vec3(point.xyx) * 0.1031);
	bits += dot(bits, bits.yzx + 33.33);
	return fract((bits.x + bits.y) * bits.z);
}

float puff(vec2 point, vec2 center, vec2 extent) {
	float distance = length((point - center) / extent);
	return 1.0 - smoothstep(0.49, 1.0, distance);
}

void fragment() {
	int strip = clamp(int(round(COLOR.r * 3.0)), 0, 2);
	// Each sheet sees a short window into one tall strip. All three windows
	// follow the same scroll clock, with separate origins along the strip.
	float strip_v = STRIP_PHASE[strip] + UV.y * 0.1206 - TIME / 6.333333 + phase_offset;
	float cell = fract(strip_v) * 9.0;
	float index = floor(cell);
	float phase = fract(cell);
	float shape = hash(vec2(index, 9.81));
	float rise = hash(vec2(index, 23.76));
	vec2 field_uv = vec2(UV.x * 1.61 + shape * 1.48, strip_v * 6.0);
	vec3 detail = texture(foam_fields, field_uv).rgb;
	vec2 sample_point = vec2(UV.x, phase) + (detail.gb - 0.5) * vec2(0.09, 0.073);
	float center = mix(0.36, 0.63, shape);
	float sheet = puff(sample_point, vec2(0.43, center), vec2(0.46, mix(0.18, 0.33, rise)));
	float shoulder = puff(sample_point, vec2(0.69, center - 0.062), vec2(0.27, 0.17));
	float wisp = puff(sample_point, vec2(0.29, center + 0.112), vec2(0.28, 0.135));
	float packet = max(sheet, max(shoulder * 0.83, wisp * 0.66));
	packet *= mix(0.39, 1.0, smoothstep(0.19, 0.76, dot(detail, vec3(0.51, 0.35, 0.14))));
	float facing = abs(dot(normalize(NORMAL), normalize(VIEW)));
	float angle_fade = smoothstep(0.1736, 0.4226, facing);
	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 bed = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float separation = VERTEX.z - bed.z / max(bed.w, 0.00001);
	float contact = smoothstep(0.018, 0.40, separation);
	float light = mix(0.62, 1.0, smoothstep(0.15, 0.72, detail.r));
	ALBEDO = vec3(0.91, 0.88, 0.81) * light * mix(vec3(1.0), crimson_water_effect_light, 0.6471);
	ALPHA = packet * COLOR.a * angle_fade * contact * 0.70;
}
