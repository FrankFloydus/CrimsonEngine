#ifdef CASCADE_OPAQUE_BODY
render_mode depth_draw_opaque, cull_back, diffuse_burley, specular_schlick_ggx, specular_occlusion_disabled;
#else
render_mode blend_mix, depth_draw_never, cull_back, diffuse_burley, specular_schlick_ggx, specular_occlusion_disabled;
#endif

uniform vec4 water_tint : source_color = vec4(0.42, 0.60, 0.56, 1.0);
uniform float seed_phase = 0.0;
uniform float flow_rate = 1.0;
uniform float flow_acceleration = 1.0;
uniform float freefall = 0.0;
uniform bool aerated_plunge = false;
uniform float fall_arc_length = 12.0;
uniform vec2 river_transition = vec2(-1.0);
uniform bool cascade_foam_texture_enabled = false;
uniform sampler2D cascade_foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D cascade_detail_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform vec3 flow_across = vec3(1.0, 0.0, 0.0);
#ifndef CASCADE_OPAQUE_BODY
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
#ifndef CASCADE_IMMERSED_TAIL
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear_mipmap;
#endif
#endif

varying flat vec3 span_axis_view;

vec3 flow_fields(vec2 flow, float phase, float mip_bias) {
	vec2 course = vec2(flow.x * 0.145 + phase, flow.y * 0.84 + flow.x * 0.037);
	course += vec2(sin(flow.y * 1.19 + flow.x * 0.65), sin(flow.x * 0.94 - flow.y * 0.74)) * 0.081;
	vec2 course_cross = vec2(flow.x * 0.218 - flow.y * 0.137, flow.y * 1.61 - flow.x * 0.112 + phase);
	if (cascade_foam_texture_enabled) {
		vec3 first = texture(cascade_detail_texture, course, mip_bias).rgb;
		vec3 second = texture(cascade_detail_texture, course_cross, mip_bias).rgb;
		return vec3(mix(first.g, second.g, 0.34), mix(first.b, second.r, 0.43), mix(first.r, second.b, 0.25));
	}
	// Smooth waves for river scenes without an authored flow field.
	float swell = sin(flow.x * 1.08 + flow.y * 4.19 + phase) * sin(flow.x * 0.27 - flow.y * 0.86);
	float ripples = sin(flow.x * 3.01 - flow.y * 9.42) * sin(flow.x * 1.39 + flow.y * 7.02 + phase);
	return 0.5 + vec3(0.23 * swell + 0.16 * ripples, 0.15 * swell + 0.21 * ripples, 0.27 * swell - 0.18 * ripples);
}

float wave_height(vec3 fields) {
	return (fields.x - 0.5) * mix(0.041, 0.079, freefall) + (fields.y - 0.5) * 0.026;
}

vec3 body_fields(vec2 metres, float mip_bias) {
	float length_fraction = metres.y / fall_arc_length;
	// Carry reflected features from the roll into the falling body. The
	// slower lateral drift is independent of the downstream carrier.
	float v = 0.51 * length_fraction + 0.24 * smoothstep(0.0, 0.28, length_fraction);
	v = v * (1.0 + 0.011 * sin(TIME * TAU / 6.467)) - TIME / 8.333;
	float u = metres.x * 0.18 * (1.0 + 0.014 * sin(TIME * TAU / 6.667)) + seed_phase + 0.027 * sin(TIME * TAU / 7.4);
	vec2 first = vec2(u + sin(length_fraction * 3.91 + metres.x * 0.41) * 0.043, v);
	vec2 second = vec2(u * 1.40 - 0.11 * length_fraction, v + 0.32);
	if (cascade_foam_texture_enabled) {
		vec3 swell = texture(cascade_foam_texture, first, mip_bias).rgb;
		vec3 crossflow = texture(cascade_foam_texture, second, mip_bias).rgb;
		vec2 detail_uv = vec2(metres.x * 0.36 + 0.13 * u, v * 2.71 - 0.034 * metres.x);
		vec3 detail = texture(cascade_detail_texture, detail_uv, mip_bias + 0.20).rgb;
		return vec3(0.36 * swell.g + 0.18 * crossflow.b + 0.46 * detail.g,
				0.34 * swell.b + 0.20 * crossflow.r + 0.46 * detail.b, mix(swell.r, detail.r, 0.59));
	}
	return vec3(0.5) + 0.17 * sin(vec3(first.x, first.y, second.x + second.y) * TAU);
}

vec3 falling_fields(vec2 metres, vec2 flow, float developed, float mip_bias) {
	if (developed <= 0.0) {
		return flow_fields(flow, seed_phase, mip_bias);
	}
	vec3 body = body_fields(metres, mip_bias);
	if (developed >= 1.0) {
		return body;
	}
	return mix(flow_fields(flow, seed_phase, mip_bias), body, developed);
}

float body_window(vec2 uv) {
	float bank = smoothstep(0.095, 0.25, min(uv.x, 1.0 - uv.x));
	// Keep the depth-writing body and its transition below the upstream roll.
	// A lit core this close to the lip otherwise replaces the thin flowing
	// water at a grazing angle with a bright band across the entire crest.
	float lip = smoothstep(0.22, 0.49, uv.y);
	// The opaque sheet reaches the receiving water and is immersed by the
	// authored mesh. A UV cutout at the toe exposes a seam above the pool.
	return bank * lip;
}

void vertex() {
#ifdef CASCADE_IMMERSED_TAIL
	// Bias toward the visible side only where the two draws overlap.
	VERTEX += NORMAL * 0.007 * (1.0 - smoothstep(0.931, 0.951, UV.y));
#endif
	span_axis_view = normalize(mat3(MODELVIEW_MATRIX) * flow_across);
}

vec3 view_at(vec2 uv, float depth, mat4 inverse_projection) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 p = inverse_projection * vec4(uv * 2.0 - 1.0, depth, 1.0);
	return p.xyz / max(p.w, 0.00001);
}

vec3 to_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(pow((max(color, vec3(0.0)) + 0.055) / 1.055, vec3(2.4)), color / 12.92, lessThanEqual(color, vec3(0.04045)));
#else
	return color;
#endif
}

vec3 from_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, color * 12.92, lessThanEqual(color, vec3(0.0031308)));
#else
	return color;
#endif
}

#include "waterfall-body-light.gdshaderinc"

void fragment() {
#ifdef CASCADE_IMMERSED_TAIL
	if (!aerated_plunge || UV.y <= 0.876 || UV.y >= 1.072 || body_window(UV) < 0.028) {
		discard;
	}
#endif
	float distance_along = max(UV2.y, 0.0);
	float speed = sqrt(flow_rate * flow_rate + 2.0 * flow_acceleration * distance_along);
	float travel = 2.0 * distance_along / (flow_rate + speed) - TIME;
	vec2 flow = vec2(UV2.x, travel);
	// The fine flow texture is still visible on the upper sheet. Use its
	// averaged levels where the lower sheet is already veiled by spray.
	float spray_overlap = aerated_plunge ? smoothstep(0.37, 0.84, UV.y) : 0.0;
	float mip_bias = 1.60 * spray_overlap;
	vec2 metres = vec2(UV2.x, distance_along);
	float developed = aerated_plunge ? smoothstep(0.107, 0.439, UV.y) : 0.0;
	vec3 fields = falling_fields(metres, flow, developed, mip_bias);
	float surge = fields.x;
	float chop = fields.y;
	// Derive the slopes in stream coordinates, independent of triangle or
	// screen-space grid boundaries. The wider taps also filter pixel glints.
	const float METRE_TAP = 0.11;
	float height = wave_height(fields);
	vec3 across_field = falling_fields(metres + vec2(METRE_TAP, 0.0), flow + vec2(METRE_TAP, 0.0), developed, mip_bias);
	vec3 along_field = falling_fields(metres + vec2(0.0, METRE_TAP), flow + vec2(0.0, METRE_TAP / speed), developed, mip_bias);
	vec2 slope = (vec2(wave_height(across_field), wave_height(along_field)) - height) / METRE_TAP;
	vec3 geometric = normalize(NORMAL);
	vec3 across = normalize(span_axis_view - geometric * dot(span_axis_view, geometric));
	vec3 along = cross(across, geometric);
	vec3 gradient = (across * slope.x + along * slope.y) / max(1.0, 4.5 * length(slope));
	gradient *= 1.0 - 0.23 * spray_overlap;
	gradient *= 1.0 - 0.15 * developed * smoothstep(0.33, 0.60, UV.y);
	float rolled_surface = aerated_plunge ? smoothstep(0.008, 0.140, UV.y) * (1.0 - smoothstep(0.58, 0.88, UV.y)) : 0.0;
	// The reflective shoulders carry broad slopes between finer streaks.
	vec3 surface = normalize(geometric - gradient * (1.0 + 0.25 * rolled_surface));
	NORMAL = surface;
	float inside_body = aerated_plunge ? body_window(UV) : 0.0;
	float body_roll = smoothstep(0.22, 0.74, 0.66 * surge + 0.34 * chop);
	float body_aeration = smoothstep(0.46, 0.91, UV.y) * mix(0.26, 0.75, body_roll);
	vec3 body_albedo = mix(vec3(0.125, 0.165, 0.158), vec3(0.224, 0.261, 0.244), body_roll);
	body_albedo += vec3(0.088, 0.091, 0.081) * body_aeration;
	vec3 body_fill = vec3(0.037, 0.041, 0.038) + vec3(0.055, 0.049, 0.042) * body_aeration;
	float body_roughness = 0.36 + 0.11 * body_roll + 0.12 * body_aeration;
	float body_specular = 0.29;
	vec3 roll_reflection = vec3(0.0);
	float wet_roughness = 0.25;
	if (rolled_surface > 0.0 && cascade_foam_texture_enabled) {
		vec3 up_view = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
		vec3 eye_view = normalize(VIEW);
		float sky_hemisphere = smoothstep(-0.53, 0.57, dot(reflect(-eye_view, surface), up_view));
		float view_tilt = pow(1.0 - max(0.0, dot(eye_view, surface)), 2.0);
		float face_tilt = 1.0 - abs(dot(geometric, up_view));
		float rolled_contour = smoothstep(0.003, 0.19, face_tilt);
		float light_lane = smoothstep(0.24, 0.76, 0.57 * surge + 0.22 * chop + 0.21 * fields.z);
		float scattered_light = rolled_surface * mix(0.42, 1.0, rolled_contour) * mix(0.34, 1.0, light_lane);
		float crown_response = 1.0 - smoothstep(0.22, 0.49, UV.y);
		vec3 roll_tint = mix(vec3(0.086, 0.086, 0.078), vec3(0.163, 0.163, 0.147), crown_response);
		roll_reflection = roll_tint * scattered_light *
				(0.29 + 0.49 * sky_hemisphere + 0.22 * view_tilt);
		wet_roughness = mix(0.30, 0.18, light_lane);
	}

	if (aerated_plunge && cascade_foam_texture_enabled) {
		vec3 body_up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
		light_falling_body(metres, UV.y, developed, mip_bias, fields, geometric, surface,
				normalize(VIEW), body_up, body_albedo, body_fill, body_roughness, body_specular);
	}
	body_fill += roll_reflection;
	body_roughness = mix(body_roughness, wet_roughness, 0.29 * rolled_surface);
	body_specular = mix(body_specular, 0.41, 0.31 * rolled_surface);
#ifdef CASCADE_OPAQUE_BODY
	if (inside_body < 0.11 || UV.y > 0.934) {
		discard;
	}
	ALBEDO = from_linear(body_albedo);
	EMISSION = from_linear(body_fill * EXPOSURE);
	ROUGHNESS = body_roughness;
	SPECULAR = body_specular;
#else
#ifdef CASCADE_IMMERSED_TAIL
	// The drawn overlap has the same body response as the opaque face. Once
	// separate from it, the transparent course loses light and coverage into
	// the receiving pool without replacing the opaque bed depth.
	float immersion = smoothstep(0.939, 1.026, UV.y);
	body_albedo = mix(body_albedo, vec3(0.105, 0.145, 0.130), 0.72 * immersion);
	body_fill *= 1.0 - 0.85 * immersion;
	body_roughness = mix(body_roughness, 0.65, immersion);
	body_specular *= 1.0 - 0.86 * immersion;
	ALBEDO = from_linear(body_albedo);
	EMISSION = from_linear(body_fill * EXPOSURE);
	ROUGHNESS = body_roughness;
	SPECULAR = body_specular;
	float tail_start = smoothstep(0.885, 0.923, UV.y);
	float terminal_foam = (fields.z - 0.5) * 0.010;
	float tail_fade = 0.87 * (1.0 - smoothstep(0.938, 1.018, UV.y + terminal_foam)) +
			0.13 * (1.0 - smoothstep(0.958, 1.067, UV.y));
	float tail_edge = smoothstep(0.035, 0.110, inside_body);
	float depth = texture(scene_depth, SCREEN_UV).r;
	float bed_gap = depth > 0.000001 ? max(0.0, VERTEX.z - view_at(SCREEN_UV, depth, INV_PROJECTION_MATRIX).z) : 1.0;
	float bed_fade = mix(1.0, smoothstep(0.003, 0.17, bed_gap), smoothstep(0.945, 0.988, UV.y));
	ALPHA = tail_start * tail_fade * tail_edge * bed_fade;
#else
	vec3 eye = normalize(VIEW);
	vec3 up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	float facing = clamp(dot(surface, eye), 0.0, 1.0);
	float fresnel = 0.021 + 0.979 * pow(1.0 - facing, 5.0);
	float pitch = 1.0 - abs(dot(geometric, up));
	float lane_phase = 0.64 * sin(UV2.x * 0.78 + seed_phase) + 0.36 * sin(UV2.x * 1.83 - seed_phase * 0.54);
	float rolled_t = UV.y + 0.033 * lane_phase * smoothstep(0.0, 0.12, UV.y);
	float crest = river_transition.x > 0.0 ? freefall * (1.0 - smoothstep(0.25, 0.55, rolled_t)) : 0.0;
	float entrainment = mix(1.0, smoothstep(0.21, 0.50, rolled_t) * smoothstep(0.12, 0.40, pitch), crest);

	// Measure opaque rock behind the sheet. Weight the refracted sample only
	// when it is still behind the sheet, so a bank cannot bleed into the flow.
	float raw_depth = texture(scene_depth, SCREEN_UV).r;
	vec3 bottom = view_at(SCREEN_UV, raw_depth, INV_PROJECTION_MATRIX);
	float gap = raw_depth > 0.000001 ? max(0.0, VERTEX.z - bottom.z) : 1.8;
	float ray_length = clamp(gap * 0.64 / max(eye.z, 0.35), 0.0, 0.58) * mix(1.0, 0.51, crest);
	vec3 bent = refract(-eye, surface, 0.75);
	vec4 refracted = PROJECTION_MATRIX * vec4(VERTEX + bent * ray_length, 1.0);
	vec2 warped_uv = clamp(refracted.xy / max(refracted.w, 0.0001) * 0.5 + 0.5, vec2(0.002), vec2(0.998));
	float warped_depth = texture(scene_depth, warped_uv).r;
	float behind_gap = VERTEX.z - view_at(warped_uv, warped_depth, INV_PROJECTION_MATRIX).z;
	float bend_weight = smoothstep(0.02, 0.16, behind_gap) * smoothstep(0.015, 0.13, gap) * step(0.000001, warped_depth);
	vec2 scene_uv = mix(SCREEN_UV, warped_uv, bend_weight);
	vec3 behind = to_linear(textureLod(scene_color, scene_uv, 0.38).rgb);
	float thickness = min(gap * 0.84 + 0.085, 1.36);
	vec3 transmittance = exp(-thickness * vec3(2.05, 1.00, 0.76));
	vec3 water = mix(vec3(0.050, 0.076, 0.073), water_tint.rgb, 0.018);
	float churn = smoothstep(1.05, 3.2, flow_acceleration) * smoothstep(0.17, 0.83, UV.y);
	// Air entrained in a taller drop varies in independently moving pockets.
	// It scatters environmental light and reduces see-through at the plunge.
	float cross_eddy = fields.z;
	float bubbles = smoothstep(0.13, 0.91, 0.48 * surge + 0.32 * chop + 0.20 * cross_eddy);
	float released = smoothstep(0.035, 0.47, UV.y) * entrainment;
	float milkiness = freefall * released * (0.54 + 0.46 * bubbles);
	transmittance *= 1.0 - 0.88 * milkiness;
	// The lip is still coherent water. An angle- and travel-weighted ramp
	// builds the diffuse light below it without blowing out the crest.
	float steep = smoothstep(0.04, 0.61, pitch);
	float fall_face = smoothstep(0.31, 0.73, UV.y) * steep;
	// Thin water can show rock through the lip. The aerated curtain below
	// scatters that contrast, otherwise the cliff silhouette reads as a seam.
	float descending = smoothstep(0.02, 0.32, pitch);
	float aerated_core = freefall * smoothstep(0.075, 0.31, UV.y) * descending * entrainment;
	vec3 scatter = vec3(0.32, 0.354, 0.337) * (milkiness * mix(0.29, 0.88, fall_face));
	scatter += vec3(0.050, 0.060, 0.057) * aerated_core * (0.64 + 0.36 * bubbles);
	// The falling water aerates just above the strike, joining the receiving foam
	// before the refractive sheet blends into the receiving surface.
	float plunge_foam = freefall * smoothstep(0.73, 0.94, UV.y) * mix(0.27, 1.0, fields.z);
	scatter += vec3(0.098, 0.106, 0.102) * plunge_foam;
	float entrained_air = 0.0;
	if (aerated_plunge) {
		// Match the whitewater at the toe to the foaming pool. Air builds
		// from the lowest third in pockets that ride the falling flow.
		vec2 pocket_uv = vec2(metres.x * 0.105 + seed_phase, 0.33 * travel + 0.037 * metres.x);
		vec3 pockets_field = texture(cascade_detail_texture, pocket_uv, 1.0 + mip_bias).rgb;
		float patch = 0.65 * pockets_field.g + 0.35 * pockets_field.b;
		float toe_progress = smoothstep(0.57, 0.97, UV.y + 0.055 * lane_phase + 0.26 * (patch - 0.5));
		float pockets = smoothstep(0.24, 0.72, 0.64 * patch + 0.36 * cross_eddy);
		float froth = smoothstep(0.31, 0.78, 0.63 * cross_eddy + 0.37 * chop);
		entrained_air = toe_progress * mix(0.39, 1.0, pockets) * mix(0.68, 1.0, froth);
		transmittance *= 1.0 - entrained_air * 0.73;
		scatter += vec3(0.30, 0.291, 0.264) * entrained_air;
	}
	float optical_coverage = mix(0.94, 0.74 + 0.23 * bubbles, freefall * released);
	ALBEDO = from_linear((water * (vec3(1.0) - transmittance) * (1.0 - fresnel)
			+ vec3(0.012, 0.017, 0.016) * churn + scatter) * optical_coverage);
	// At the free edge of a tall fall the screen buffer can contain only
	// sky. That distant color gets little transmission through aerated water.
	float sky_leak = mix(1.0, 0.53, freefall * smoothstep(0.4, 1.8, gap));
	// The screen sample already contains the background. Composite its
	// transmission once, avoiding a second unwarped copy of a rock edge.
	vec3 transmission = mix(vec3(1.0), transmittance * ((1.0 - fresnel) * 0.87 * sky_leak), optical_coverage);
	// Before the water rolls over, conserve body light at the grazing
	// shoulder. The full curtain absorbs and scatters farther down.
	vec3 crest_transmission = exp(-min(gap * 0.43 + 0.055, 0.76) * vec3(1.05, 0.73, 0.60)) * (1.0 - 0.71 * fresnel);
	transmission = mix(transmission, crest_transmission, crest);
	vec3 whitewater_fill = vec3(0.068, 0.063, 0.054) * entrained_air;
	EMISSION = from_linear((behind * transmission * (1.0 - 0.95 * aerated_core) + whitewater_fill + roll_reflection) * EXPOSURE);
	ROUGHNESS = 0.092 + 0.045 * surge + 0.036 * churn + freefall * (0.185 + 0.19 * milkiness);
	SPECULAR = mix(mix(0.44, mix(0.045, 0.17, smoothstep(0.20, 0.67, UV.y)), freefall), 0.33, crest) * sqrt(optical_coverage);
	ROUGHNESS = mix(ROUGHNESS, wet_roughness, 0.29 * rolled_surface);
	SPECULAR = mix(SPECULAR, 0.38, 0.32 * rolled_surface);
	float bank_feather = mix(0.092, 0.076 + 0.075 * cross_eddy, freefall);
	bank_feather = mix(bank_feather, 0.16 + 0.058 * cross_eddy, crest);
	float edges = smoothstep(0.0, bank_feather, min(UV.x, 1.0 - UV.x));
	// The actual river shader backs these two fades on identical triangles.
	float entry_progress = clamp(UV.y / max(river_transition.x, 0.0001), 0.0, 1.0);
	float entry_warp = 0.46 * lane_phase * entry_progress * (1.0 - entry_progress) * freefall;
	float entry = river_transition.x > 0.0 ? smoothstep(0.0, 1.0, entry_progress + entry_warp) : 1.0;
	float exit_fade = 1.0 - smoothstep(river_transition.y >= 0.0 ? river_transition.y : 0.95, 1.0, UV.y);
	ALPHA = edges * entry * exit_fade * water_tint.a;
	if (aerated_plunge) {
		// Match the feathered sheet's optical response to the underlying
		// depth-writing body before handing over between the surfaces.
		float body_blend = smoothstep(0.025, 0.095, inside_body);
		ALBEDO = mix(ALBEDO, from_linear(body_albedo), body_blend);
		EMISSION = mix(EMISSION, from_linear(body_fill * EXPOSURE), body_blend);
		ROUGHNESS = mix(ROUGHNESS, body_roughness, body_blend);
		SPECULAR = mix(SPECULAR, body_specular, body_blend);
		ALPHA = mix(ALPHA, exit_fade, body_blend) * (1.0 - smoothstep(0.15, 0.36, inside_body));
	}
#endif
#endif
}
