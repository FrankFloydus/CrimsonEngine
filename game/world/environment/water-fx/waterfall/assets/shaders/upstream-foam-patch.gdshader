
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, shadows_disabled;

uniform sampler2D foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform bool foam_texture_enabled = false;
uniform int effect_kind = 0;
uniform vec2 extent_meters = vec2(2.0, 4.0);
uniform float flow_scale = 1.0;
uniform float seed_phase = 0.0;

const int SKIRT_JETS = 0;
const int CREST_STRIP = 1;
const int UPSTREAM_PATCH = 2;

float foam_hash(vec2 point) {
	vec3 h = fract(vec3(point.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float foam_noise(vec2 point) {
	vec2 cell = floor(point);
	vec2 t = fract(point);
	t = t * t * (3.0 - 2.0 * t);
	return mix(mix(foam_hash(cell), foam_hash(cell + vec2(1.0, 0.0)), t.x),
			mix(foam_hash(cell + vec2(0.0, 1.0)), foam_hash(cell + vec2(1.0)), t.x), t.y);
}

vec3 film(vec2 coords) {
	if (foam_texture_enabled) {
		return texture(foam_texture, coords).rgb;
	}
	return vec3(foam_noise(coords * vec2(13.0, 11.0)),
			foam_noise(coords * vec2(6.8, 4.8)),
			foam_noise(coords * vec2(3.7, 9.2)));
}

void fragment() {
	float u = UV.x * 2.0 - 1.0;
	float v = UV.y;
	float t = TIME * flow_scale;
	float phase = seed_phase + COLOR.r * 2.19;
	float coherence = 0.0;
	float froth = 0.0;
	float coverage = 0.0;
	if (effect_kind == SKIRT_JETS) {
		// The skirt scrolls a sparse strip along fixed curved meshes.
		// Short clumps in that strip pass through over a fraction of a second.
		float ribbon_curve = (u * 0.14 + sin(u * 4.1 + phase) * 0.057) * sin(PI * v);
		float strip_v = (v + ribbon_curve) * 0.8396 - t / 6.333333 + phase;
		float cell_position = fract(strip_v) * 9.0;
		float cell = floor(cell_position);
		float progress = fract(cell_position);
		float variant = foam_hash(vec2(cell, phase));
		vec3 body = film(vec2(u * 0.78 + phase, strip_v * 5.0));
		vec3 edge = film(vec2(u * 1.41 + phase + body.g * 0.18, strip_v * 7.0));
		float streak_start = mix(0.12, 0.33, variant) + (edge.g - 0.5) * 0.14;
		float streak_width = mix(0.33, 0.76, variant);
		float packet = smoothstep(streak_start - 0.10, streak_start + 0.09, progress) *
				(1.0 - smoothstep(streak_start + streak_width - 0.21, streak_start + streak_width, progress));
		float across = abs(u + (variant - 0.5) * 0.53 + (body.g - 0.5) * 0.31);
		float sides = 1.0 - smoothstep(0.17 + 0.30 * body.g, 0.98, across);
		float ends = smoothstep(0.0, 0.11, v) * (1.0 - smoothstep(0.71, 1.0, v));
		float facing = abs(dot(normalize(NORMAL), normalize(VIEW)));
		coverage = 0.70 * sides * ends * packet * smoothstep(0.174, 0.423, facing);
		coherence = 0.59 * body.g + 0.41 * edge.r;
		froth = 0.62 * body.r + 0.38 * edge.b;
	} else {
		// A bright short crest trace slips over slower, porous sheets.
		// The receiving pool uses the same three rates at a wider spacing.
		bool crest = effect_kind == CREST_STRIP;
		bool upstream = effect_kind == UPSTREAM_PATCH;
		float horizontal = clamp(extent_meters.x * (upstream ? 0.37 : 0.50), 0.76, 4.6);
		float longitudinal = clamp(extent_meters.y * (upstream ? 0.27 : 0.34), 0.81, 4.3);
		vec2 coords = vec2(u * horizontal * 0.5 + phase, v * longitudinal);
		float short_period = upstream ? 3.333 : 2.0;
		float long_period = upstream ? 3.333 : (crest ? 13.333 : 6.667);
		vec3 quick = film(coords + vec2(v * 0.28, -t / short_period));
		vec3 middle = film(coords * vec2(0.74, 1.20) + vec2(-phase + quick.g * 0.11, -t / (upstream ? long_period : 6.667)));
		vec3 slow = film(coords * vec2(1.18, 0.78) + vec2(phase + v * 0.34, -t / long_period));
		coherence = 0.46 * middle.g + 0.33 * slow.b + 0.21 * quick.g;
		froth = 0.53 * quick.r + 0.47 * middle.r;
		float torn_rim = abs(u + (slow.g - 0.5) * (upstream ? 0.66 : 0.38));
		float sides = 1.0 - smoothstep(crest ? 0.25 : 0.39, 0.99, torn_rim);
		float ends = smoothstep(0.0, upstream ? 0.28 : 0.14, v)
				* (1.0 - smoothstep(crest ? 0.74 : 0.63, 0.99, v));
		float broken = smoothstep(upstream ? 0.33 : 0.20, 0.69, coherence);
		coverage = sides * ends * mix(0.24, 0.87, broken) * (upstream ? 0.39 : (crest ? 0.77 : 0.62));
	}

	float contrast = 0.61 * coherence + 0.39 * froth;
	float aa = min(fwidth(contrast), 0.11);
	float whitewater = smoothstep(0.27 - aa, 0.68 + aa, contrast);
	coverage *= effect_kind == SKIRT_JETS ? mix(0.28, 1.0, whitewater) : whitewater;
	if (coverage <= 0.008) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float gap = VERTEX.z - opaque.z / max(opaque.w, 0.00001);
	float intersection = smoothstep(0.014, effect_kind == SKIRT_JETS ? 0.20 : 0.13, gap);
	vec3 normal = FRONT_FACING ? NORMAL : -NORMAL;
	NORMAL = normalize(mix(normal, vec3(0.0, 0.0, 1.0), 0.20));
	vec3 foam_color = mix(vec3(0.37, 0.43, 0.38), vec3(0.69, 0.73, 0.67), whitewater);
	if (effect_kind == SKIRT_JETS) {
		foam_color = mix(vec3(0.61, 0.62, 0.59), vec3(0.80, 0.81, 0.76), whitewater);
	}
	ALBEDO = foam_color;
	SPECULAR = 0.08;
	ROUGHNESS = 0.82;
	ALPHA = min(coverage, 0.72) * intersection;
}
