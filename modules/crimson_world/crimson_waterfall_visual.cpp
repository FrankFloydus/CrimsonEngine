#include "crimson_waterfall_visual.h"

#include "crimson_waterfall_crossflow.h"
#include "crimson_waterfall_impact_film.h"
#include "crimson_waterfall_impact_vapor.h"
#include "crimson_waterfall_local_splash.h"
#include "crimson_waterfall_placed_foam.h"
#include "crimson_waterfall_rebound.h"
#include "crimson_waterfall_strike.h"

#include "core/object/object.h"
#include "scene/3d/gpu_particles_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"
#include "scene/resources/particle_process_material.h"
#include "scene/resources/shader.h"

namespace {

const char *const WATER_SHEET_SHADER = R"SHADER(
shader_type spatial;
#ifdef CASCADE_OPAQUE_BODY
render_mode depth_draw_opaque, cull_back, diffuse_burley, specular_schlick_ggx, specular_occlusion_disabled;
#else
render_mode blend_mix, depth_draw_never, cull_back, diffuse_burley, specular_schlick_ggx, specular_occlusion_disabled;
#endif

instance uniform vec3 crimson_water_effect_light : instance_index(4) = vec3(1.0);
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
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear_mipmap;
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
	float v = 0.34 * length_fraction + 0.31 * smoothstep(0.0, 0.23, length_fraction) - TIME / 8.333;
	float u = metres.x * 0.18 + seed_phase + sin(TIME * 0.66) * 0.027;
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
	float toe = 1.0 - smoothstep(0.81, 0.99, uv.y);
	return bank * lip * toe;
}

void vertex() {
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

void fragment() {
	float distance_along = max(UV2.y, 0.0);
	float speed = sqrt(flow_rate * flow_rate + 2.0 * flow_acceleration * distance_along);
	float travel = 2.0 * distance_along / (flow_rate + speed) - TIME;
	vec2 flow = vec2(UV2.x, travel);
	// The fine flow texture is still visible on the upper sheet. Use its
	// averaged levels where the lower sheet is already veiled by spray.
	float spray_overlap = aerated_plunge ? smoothstep(0.37, 0.84, UV.y) : 0.0;
	float mip_bias = 1.60 * spray_overlap;
	vec2 metres = vec2(UV2.x, distance_along);
	float developed = aerated_plunge ? smoothstep(0.22, 0.43, UV.y) : 0.0;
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
	vec3 surface = normalize(geometric - gradient);
	NORMAL = surface;
	float inside_body = aerated_plunge ? body_window(UV) : 0.0;
	float body_roll = smoothstep(0.22, 0.74, 0.66 * surge + 0.34 * chop);
	float body_aeration = smoothstep(0.46, 0.91, UV.y) * mix(0.26, 0.75, body_roll);
	vec3 body_albedo = mix(vec3(0.125, 0.165, 0.158), vec3(0.224, 0.261, 0.244), body_roll);
	body_albedo += vec3(0.088, 0.091, 0.081) * body_aeration;
	vec3 body_fill = vec3(0.037, 0.041, 0.038) + vec3(0.055, 0.049, 0.042) * body_aeration;
	float body_roughness = 0.36 + 0.11 * body_roll + 0.12 * body_aeration;
	const float BODY_SPECULAR = 0.29;
#ifdef CASCADE_OPAQUE_BODY
	if (inside_body < 0.11) {
		discard;
	}
	ALBEDO = from_linear(body_albedo);
	EMISSION = from_linear(body_fill * crimson_water_effect_light * EXPOSURE);
	ROUGHNESS = body_roughness;
	SPECULAR = BODY_SPECULAR;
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
	vec3 whitewater_fill = vec3(0.068, 0.063, 0.054) * entrained_air * crimson_water_effect_light;
	EMISSION = from_linear((behind * transmission * (1.0 - 0.95 * aerated_core) + whitewater_fill) * EXPOSURE);
	ROUGHNESS = 0.092 + 0.045 * surge + 0.036 * churn + freefall * (0.185 + 0.19 * milkiness);
	SPECULAR = mix(mix(0.44, mix(0.045, 0.17, smoothstep(0.20, 0.67, UV.y)), freefall), 0.33, crest) * sqrt(optical_coverage);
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
		EMISSION = mix(EMISSION, from_linear(body_fill * crimson_water_effect_light * EXPOSURE), body_blend);
		ROUGHNESS = mix(ROUGHNESS, body_roughness, body_blend);
		SPECULAR = mix(SPECULAR, BODY_SPECULAR, body_blend);
		ALPHA = mix(ALPHA, 1.0, body_blend) * (1.0 - smoothstep(0.15, 0.36, inside_body));
	}
#endif
}
)SHADER";

const char *const WATER_FOAM_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_lambert_wrap, shadows_disabled;

instance uniform vec3 crimson_water_effect_light : instance_index(4) = vec3(1.0);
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

float hash_cell(vec2 p) {
	vec3 q = fract(vec3(p.xyx) * 0.1031);
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

float breakup(vec2 p) {
	vec2 cell = floor(p);
	vec2 t = fract(p);
	t = t * t * (3.0 - 2.0 * t);
	return mix(mix(hash_cell(cell), hash_cell(cell + vec2(1, 0)), t.x),
			mix(hash_cell(cell + vec2(0, 1)), hash_cell(cell + vec2(1, 1)), t.x), t.y);
}

float foam_coverage(float texture_value, float turbulence, float edge_width) {
	// Stronger agitation lowers the opacity threshold. The texture itself
	// keeps holes in the foam, even when the patch passes the wake envelope.
	float low = mix(0.72, 0.37, turbulence);
	float high = mix(0.94, 0.76, turbulence);
	return smoothstep(low - edge_width, high + edge_width, texture_value) * smoothstep(0.12, 0.74, turbulence);
}

void fragment() {
	float distance_along = max(UV2.y, 0.0);
	float speed = sqrt(flow_rate * flow_rate + 2.0 * flow_acceleration * distance_along);
	float travel = 2.0 * distance_along / (flow_rate + speed) - TIME;
	// The two foam fields cross the sheet in opposite directions. Their short
	// lifetimes and differently oriented patches break up the falling current.
	float lane = UV2.x;
	vec2 primary = vec2(lane * 0.57 + travel * 0.095 + seed_phase,
			travel * 1.03 + lane * 0.059 + 0.115 * sin(lane * 0.77 - travel * 0.63));
	vec2 crossing = vec2(lane * 0.82 - travel * 0.19,
			travel * 1.89 - lane * 0.13 + 0.17 * sin(lane * 1.06 + travel));
	if (aerated_plunge) {
		float length_fraction = distance_along / fall_arc_length;
		float v = 0.34 * length_fraction + 0.31 * smoothstep(0.0, 0.23, length_fraction);
		float shell_phase = v * 2.56 - TIME / 3.20;
		float cross_phase = v * 1.54 - TIME / 3.00;
		float watershed_phase = 0.27 * smoothstep(0.38, 0.62, UV.x);
		primary = vec2(lane * 0.20 + seed_phase + watershed_phase +
				0.041 * sin(shell_phase * 3.2 + lane * 0.69), shell_phase);
		crossing = vec2(lane * 0.24 + 0.03 * cross_phase + 0.047 * sin(lane * 0.73), cross_phase + lane * 0.006);
	}
	float front = breakup(primary * vec2(3.1, 1.7));
	float wake = breakup(crossing * vec2(2.0, 1.9));
	float lace = breakup(primary * 18.0);
	float flecks = breakup(crossing * 23.0);
	float spray_overlap = aerated_plunge ? smoothstep(0.37, 0.84, UV.y) : 0.0;
	if (cascade_foam_texture_enabled) {
		vec3 first = texture(cascade_foam_texture, primary, 1.44 * spray_overlap).rgb;
		vec3 second = texture(cascade_foam_texture, crossing, 1.74 * spray_overlap).rgb;
		lace = 0.82 * first.r + 0.18 * first.b;
		flecks = 0.83 * second.r + 0.17 * second.b;
		front = mix(front, first.g, 0.56);
		wake = mix(wake, second.b, 0.51);
		if (aerated_plunge) {
			vec2 detail_uv = vec2(lane * 0.51 + 0.077 * primary.y + 0.04 * seed_phase, 2.05 * primary.y);
			vec3 detail = texture(cascade_detail_texture, detail_uv, 0.6 + spray_overlap).rgb;
			lace = mix(lace, detail.g, 0.65);
			flecks = mix(flecks, detail.r, 0.57);
		}
	}
	float aeration = mix(0.26, 0.84, smoothstep(1.05, 3.2, flow_acceleration));
	float turnover = freefall * smoothstep(0.06, 0.45, UV.y);
	float lace_edge = min(fwidth(lace) * 0.55, 0.09) * spray_overlap;
	float flecks_edge = min(fwidth(flecks) * 0.55, 0.09) * spray_overlap;
	float main_foam = foam_coverage(lace, min(1.0, 0.24 + 0.76 * front + turnover * 0.27), lace_edge);
	float lateral_foam = foam_coverage(flecks, min(1.0, 0.18 + 0.82 * wake + turnover * 0.21), flecks_edge);
	float broken_foam = main_foam + 0.57 * lateral_foam * (1.0 - 0.66 * main_foam);
	float bank = smoothstep(0.026, 0.16, min(UV.x, 1.0 - UV.x));
	float entry = max(0.28, river_transition.x);
	float exit_fade = river_transition.y >= 0.0 ? river_transition.y : 0.86;
	float joins = smoothstep(0.035, entry, UV.y) * (1.0 - smoothstep(exit_fade, 1.0, UV.y));
	// Foam gathers in irregular threads. Gaps between the ribbons retain
	// the changing water surface, especially near the crest.
	float threads = 0.5 + 0.32 * sin(lane * 1.67 + sin(travel * 0.82 + seed_phase) * 0.46)
			+ 0.18 * sin(lane * 3.17 - travel * 0.39 + seed_phase);
	float lanes = mix(0.40, 1.0, smoothstep(0.22, 0.72, threads));
	float skin = mix(0.32, 0.61, smoothstep(0.24, 0.81, UV.y));
	float coverage = broken_foam * (aeration + turnover * 0.26) * bank * joins * lanes * skin;
	if (river_transition.x > 0.0) {
		vec3 up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
		float pitch = 1.0 - abs(dot(normalize(NORMAL), up));
		float rolled_t = UV.y + 0.045 * (threads - 0.5);
		float developed = smoothstep(0.21, 0.55, rolled_t) * smoothstep(0.07, 0.32, pitch);
		float lip_lace = 0.18 + 0.34 * smoothstep(0.51, 0.82, threads);
		float after_roll = smoothstep(0.42, 0.63, UV.y);
		coverage *= mix(1.0, mix(lip_lace, 1.0, max(developed, after_roll)), freefall);
	}
	ALBEDO = mix(vec3(0.34, 0.37, 0.355), vec3(0.57, 0.61, 0.57), max(lace, flecks));
	ROUGHNESS = 0.72;
	SPECULAR = 0.19;
	ALPHA = min(coverage, 0.33) * water_tint.a;
	if (aerated_plunge) {
		float texture_mask = 0.68 * lace + 0.32 * flecks;
		float texture_edge = min(fwidth(texture_mask), 0.11);
		float opacity_ramp = smoothstep(0.19, 0.48, UV.y) * mix(0.51, 0.91, smoothstep(0.16, 0.89, UV.y));
		float cutoff = mix(0.48, 0.19, opacity_ramp);
		float plateau = mix(0.81, 0.73, opacity_ramp);
		float foam = smoothstep(cutoff - texture_edge, plateau + texture_edge, texture_mask);
		ALBEDO = mix(vec3(0.36, 0.40, 0.39), vec3(0.56, 0.59, 0.55), foam);
		EMISSION = vec3(0.030, 0.034, 0.030) * foam * crimson_water_effect_light * EXPOSURE;
		ALPHA = min(coverage * 0.36 + (0.09 + 0.49 * foam) * opacity_ramp * bank * joins, 0.49) * water_tint.a;
	}
}
)SHADER";

const char *const WATER_SIDE_STREAM_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec4 water_tint : source_color = vec4(0.81, 0.88, 0.87, 1.0);
uniform float flow_rate = 1.0;
uniform float flow_acceleration = 1.0;
uniform float seed_phase = 0.0;
uniform sampler2D cascade_foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;
uniform bool cascade_foam_texture_enabled = false;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

float stream_hash(vec2 cell) {
	vec3 q = fract(vec3(cell.xyx) * 0.1031);
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

float stream_noise(vec2 p) {
	vec2 cell = floor(p);
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(stream_hash(cell), stream_hash(cell + vec2(1.0, 0.0)), f.x),
			mix(stream_hash(cell + vec2(0.0, 1.0)), stream_hash(cell + vec2(1.0, 1.0)), f.x), f.y);
}

void fragment() {
	float distance_along = UV2.y;
	float speed = sqrt(flow_rate * flow_rate + 2.0 * flow_acceleration * distance_along);
	float travel = distance_along * 2.0 / (flow_rate + speed) - TIME;
	float offset = UV2.x + seed_phase;
	float across = UV.x * 2.0 - 1.0;
	float surge = stream_noise(vec2(offset + across * 2.3, travel * 4.7 + across * 0.46));
	float threads = stream_noise(vec2(offset * 1.83 + across * 8.4 + 0.68 * surge, travel * 8.6));
	float droplets = stream_noise(vec2(offset * 2.31 + across * 14.1 - travel, travel * 16.0));
	if (cascade_foam_texture_enabled) {
		vec2 course = vec2(offset + across * 0.36 + 0.095 * surge, travel * 1.34 + 0.11 * across);
		vec2 sweep = vec2(offset * 1.27 - across * 0.65 + 0.12 * threads, travel * 1.97 - 0.21 * across);
		vec3 first = texture(cascade_foam_texture, course).rgb;
		vec3 second = texture(cascade_foam_texture, sweep).rgb;
		threads = mix(threads, first.b, 0.64);
		droplets = mix(droplets, second.r, 0.68);
	}
	float torn_edge = abs(across + (surge - 0.5) * 0.30);
	float edge = 1.0 - smoothstep(0.27 + 0.27 * threads, 0.97, torn_edge);
	float ends = smoothstep(0.05, 0.39, UV.y) * (1.0 - smoothstep(0.82, 1.0, UV.y));
	float spume = smoothstep(0.32, 0.72, 0.37 * surge + 0.48 * threads + 0.15 * droplets);
	float breakup = smoothstep(0.21, 0.64, 0.49 * threads + 0.51 * surge);
	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 opaque = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float contact = smoothstep(0.027, 0.26, VERTEX.z - opaque.z / max(opaque.w, 0.00001));
	vec3 normal = normalize(NORMAL);
	// Broken sheets cling to the shoulder, where aeration reads through the
	// darker rock without the long specular band of a polished ribbon.
	vec3 up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	NORMAL = normalize(normal + up * 0.31);
	vec3 water = mix(vec3(0.092, 0.135, 0.126), water_tint.rgb, 0.035);
	ALBEDO = mix(water, vec3(0.35, 0.39, 0.365), spume);
	ROUGHNESS = 0.58 + 0.23 * spume;
	SPECULAR = 0.15 - 0.078 * spume;
	ALPHA = edge * ends * contact * (0.16 + 0.49 * spume) * (0.25 + 0.75 * breakup) * water_tint.a;
}
)SHADER";

const char *const WATER_IMPACT_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, shadows_disabled;

uniform vec4 water_tint : source_color = vec4(0.81, 0.88, 0.87, 1.0);
uniform float flow_rate = 0.6;
uniform float seed_phase = 0.0;
uniform float impact_energy = 0.5;
uniform float plunge_scale = 0.0;
uniform vec3 impact_downstream = vec3(0.0, 0.0, 1.0);
uniform bool cascade_foam_texture_enabled = false;
uniform sampler2D cascade_foam_texture : repeat_enable, filter_linear_mipmap_anisotropic;

float hash_cell(vec2 cell) {
	vec3 h = fract(vec3(cell.xyx) * 0.1031);
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float foam_noise(vec2 position) {
	vec2 cell = floor(position);
	vec2 blend = fract(position);
	blend = blend * blend * (3.0 - 2.0 * blend);
	return mix(
		mix(hash_cell(cell), hash_cell(cell + vec2(1.0, 0.0)), blend.x),
		mix(hash_cell(cell + vec2(0.0, 1.0)), hash_cell(cell + vec2(1.0)), blend.x), blend.y);
}

float impact_front(float lane) {
	return 0.22 + 0.49 * foam_noise(vec2(lane * 0.91 + seed_phase, 0.67));
}

float breaking_surface(vec2 meters, float time, float side) {
	float from_strike = meters.y - impact_front(meters.x);
	float envelope = smoothstep(-0.42, 0.13, from_strike) * (1.0 - smoothstep(0.24, 1.75, from_strike));
	float swell = foam_noise(vec2(meters.x * 1.06 + meters.y * 0.83 + seed_phase, meters.y * 2.35 - time * 2.1));
	float chop = foam_noise(vec2(meters.x * 2.55 - meters.y * 1.10, meters.y * 3.1 - time * 3.25 + seed_phase));
	float breaker = smoothstep(0.33, 0.84, 0.76 * swell + 0.24 * chop);
	return envelope * side * (0.038 + 0.39 * breaker);
}

void vertex() {
	if (plunge_scale > 0.0) {
		const float step_meters = 0.13;
		vec2 point = UV2;
		float time = TIME * flow_rate;
		float side = smoothstep(0.025, 0.17, min(UV.x, 1.0 - UV.x));
		float lift = breaking_surface(point, time, side);
		float across = breaking_surface(point + vec2(step_meters, 0.0), time, side) - lift;
		float along = breaking_surface(point + vec2(0.0, step_meters), time, side) - lift;
		vec3 cross_stream = cross(vec3(0.0, 1.0, 0.0), impact_downstream);
		VERTEX.y += plunge_scale * lift;
		NORMAL = normalize(NORMAL - plunge_scale * (across * cross_stream + along * impact_downstream) / step_meters);
	}
}

void fragment() {
	vec2 meters = UV2;
	float t = TIME * flow_rate;
	float agitation = foam_noise(vec2(meters.x * 2.65 + seed_phase, meters.y * 5.2 - t * 2.35));
	float eddies = foam_noise(vec2(meters.x * 4.1 + seed_phase, meters.y * 1.35 - t * 2.75));
	float flecks = foam_noise(vec2(meters.x * 13.0 + eddies * 3.0, meters.y * 5.6 - t * 4.5));
	// The toe strikes at slightly different points across the rock ledge.
	float strike = foam_noise(vec2(meters.x * 0.84 + seed_phase, 0.67));
	float break_in_crest = foam_noise(vec2(meters.x * 1.62 - seed_phase, t * 0.6));
	float toe = impact_front(meters.x) + (agitation - 0.5) * 0.49;
	float span = mix(0.48, 1.04, impact_energy) * mix(0.68, 1.23, strike);
	float distance = meters.y - toe;
	float contact = (1.0 - smoothstep(0.06, span * mix(1.0, 1.55, plunge_scale), abs(distance))) *
			smoothstep(-0.76, -0.03, distance);
	float boil = agitation * 0.42 + flecks * 0.26 + break_in_crest * 0.32;
	contact *= mix(smoothstep(0.30, 0.71, boil), 0.18 + 0.82 * smoothstep(0.28, 0.71, boil), plunge_scale);
	// A recirculating boil sheds short, disconnected foam streaks downstream.
	float wake = smoothstep(0.05, 0.28, UV.y) * (1.0 - smoothstep(0.52, 1.0, UV.y));
	float antialias = min(fwidth(eddies), 0.11);
	float strands = smoothstep(0.61 - antialias, 0.77 + antialias, eddies * 0.72 + flecks * 0.28);
	// Advect independent foam scales. The second scale crosses the larger
	// streaks and prevents the individual patches from reading as a grid.
	vec2 drift = vec2(meters.x + 0.13 * agitation, meters.y - t * 0.60);
	vec2 crossing = mat2(vec2(0.71, 0.71), vec2(-0.71, 0.71)) * (drift + vec2(0.15, -t * 0.12));
	float clusters = foam_noise(crossing * vec2(20.0, 26.0));
	if (cascade_foam_texture_enabled) {
		float lace = texture(cascade_foam_texture, drift * vec2(0.78, 0.87) + vec2(seed_phase, 0.37)).r;
		float flecks = texture(cascade_foam_texture, crossing * vec2(1.62, 1.87) + vec2(0.23, -seed_phase)).r;
		clusters = 0.63 * lace + 0.37 * flecks;
	}
	float foam_detail = smoothstep(0.29, 0.82, clusters);
	float broken_edges = mix(0.11, 0.29, 0.58 * agitation + 0.42 * clusters);
	float edge = smoothstep(0.019, broken_edges, min(UV.x, 1.0 - UV.x));
	// Dense foam firms up around a strike, then peels into islands in the pool.
	// The original texture can leave dark water visible inside those islands.
	float rebound = contact * (mix(0.035, 0.32, plunge_scale) + (0.68 + 0.30 * impact_energy) * foam_detail);
	float islands = smoothstep(0.33, 0.66, 0.58 * eddies + 0.42 * clusters);
	float trail = wake * mix(strands, max(strands, islands * 0.74), plunge_scale) *
			(0.07 + (0.31 + 0.27 * impact_energy) * foam_detail);
	float foam = edge * (rebound + trail);
	vec3 spume_color = mix(vec3(0.35, 0.36, 0.34), vec3(0.65, 0.68, 0.65), foam_detail);
	vec3 up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	vec3 crest_normal = dot(NORMAL, up) < 0.0 ? -NORMAL : NORMAL;
	NORMAL = normalize(mix(up, crest_normal, plunge_scale * 0.59));
	ALBEDO = mix(spume_color, water_tint.rgb, 0.07);
	ROUGHNESS = mix(0.87, 0.72, foam_detail);
	SPECULAR = mix(0.09, 0.15, foam_detail);
	ALPHA = min(foam, 0.85) * water_tint.a;
}
)SHADER";

const char *const WATER_MIST_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, depth_test_disabled, cull_front, diffuse_lambert_wrap, shadows_disabled;

uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform vec4 water_tint : source_color = vec4(0.2, 0.45, 0.5, 1.0);
uniform float flow_rate = 0.6;
uniform float seed_phase = 0.0;
uniform float plume_density = 1.0;
uniform float plume_opacity = 0.62;
uniform float plume_rise = 1.0;
uniform float plunge_scale = 0.0;

varying vec3 local_point;
varying flat vec3 local_eye;
varying flat vec3 local_forward;
uniform vec4 receiver_plane_local = vec4(0.0, 1.0, 0.0, 0.0);

float hash_cell(vec3 cell) {
	vec3 h = fract(cell * vec3(0.1031, 0.1030, 0.0973));
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float mist_noise(vec3 point) {
	vec3 cell = floor(point);
	vec3 t = fract(point);
	t = t * t * (3.0 - 2.0 * t);
	vec4 slice0 = vec4(
			hash_cell(cell), hash_cell(cell + vec3(1.0, 0.0, 0.0)),
			hash_cell(cell + vec3(0.0, 1.0, 0.0)), hash_cell(cell + vec3(1.0, 1.0, 0.0)));
	cell.z += 1.0;
	vec4 slice1 = vec4(
			hash_cell(cell), hash_cell(cell + vec3(1.0, 0.0, 0.0)),
			hash_cell(cell + vec3(0.0, 1.0, 0.0)), hash_cell(cell + vec3(1.0, 1.0, 0.0)));
	vec4 corners = mix(slice0, slice1, t.z);
	return mix(mix(corners.x, corners.y, t.x), mix(corners.z, corners.w, t.x), t.y);
}

float sample_plume(vec3 point, float time) {
	// The wide pool layer drifts more than it rises. The toe and lift use a
	// faster updraft. Smaller curls move with that updraft and fold within it.
	vec3 travel = mix(vec3(0.0, 1.10, 0.39),
			vec3(0.24 * sin(seed_phase), plume_rise * 1.87, 1.42), plunge_scale);
	vec3 billow_uv = point * mix(vec3(3.7, 3.0, 3.4), vec3(5.2, 2.8, 3.8), plunge_scale)
			+ vec3(seed_phase, 0.0, 0.0) - time * travel;
	float eddy = mist_noise(billow_uv);
	vec3 fold = (eddy - 0.5) * vec3(0.48, 1.42, -1.05) * plunge_scale;
	float grain = mist_noise(billow_uv * 2.42 + fold + vec3(-time * 0.47, -time * 0.68, seed_phase));
	float breakup = (eddy - 0.5) * mix(0.42, 0.62, plunge_scale) + (grain - 0.5) * mix(0.25, 0.36, plunge_scale);
	float edge = smoothstep(0.02, 0.53, 1.0 - length(point) + breakup);
	float body = smoothstep(mix(0.35, 0.40, plunge_scale), mix(0.79, 0.72, plunge_scale), 0.59 * eddy + 0.41 * grain);
	return edge * body * mix(1.0, mix(0.42, 0.63, plunge_scale), smoothstep(-0.10, 0.80, point.y));
}

void vertex() {
	local_point = VERTEX;
	mat4 view_to_local = inverse(MODELVIEW_MATRIX);
	local_eye = view_to_local[3].xyz;
	local_forward = -view_to_local[2].xyz;
}

void fragment() {
	// The proxy box bounds an ellipsoid. Integrate its density from the camera
	// to the opaque depth, so rocks split the mist and it reads from either bank.
	float proxy_depth = max(-VERTEX.z, 0.00001);
	vec3 ray_origin = local_eye;
	vec3 ray = (local_point - local_eye) / proxy_depth;
	if (PROJECTION_MATRIX[3][3] > 0.5) {
		ray = local_forward;
		ray_origin = local_point - ray * proxy_depth;
	}
	float inv_ray_length_sq = 1.0 / max(dot(ray, ray), 0.00001);
	float center_depth = -dot(ray_origin, ray) * inv_ray_length_sq;
	vec3 nearest = ray_origin + center_depth * ray;
	float radius_sq = 1.0 - dot(nearest, nearest);
	if (radius_sq <= 0.0) {
		discard;
	}
	float half_span = sqrt(radius_sq * inv_ray_length_sq);
	float first = max(0.0, center_depth - half_span);
	float end = center_depth + half_span;

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
	vec4 hit = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
	float opaque_depth = depth > 0.000001 ? -hit.z / max(hit.w, 0.00001) : end + 1.0;
	end = min(end, opaque_depth);
	if (end <= first) {
		discard;
	}

	float time = TIME * flow_rate;
	const int sample_count = 6;
	float step_depth = (end - first) / float(sample_count);
	vec3 step_local = ray * step_depth;
	vec3 cursor = ray_origin + ray * (first + step_depth * 0.5);
	float optical_depth = 0.0;
	for (int i = 0; i < sample_count; ++i) {
		// Fade each density sample into the opaque surface, so the vapor does
		// not carve a hard white outline around foreground rocks.
		float sample_depth = first + (float(i) + 0.5) * step_depth;
		float contact = smoothstep(0.0, 0.43, opaque_depth - sample_depth);
		// The transparent water is absent from the opaque depth buffer.
		float above_water = dot(receiver_plane_local.xyz, cursor) + receiver_plane_local.w;
		float pool_clip = smoothstep(0.0, 0.24, above_water);
		optical_depth += sample_plume(cursor, time) * contact * pool_clip;
		cursor += step_local;
	}
	optical_depth *= step_depth * plume_density;
	NORMAL = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	ALBEDO = mix(mix(vec3(0.28, 0.30, 0.30), vec3(0.42, 0.43, 0.414), plunge_scale), water_tint.rgb, 0.015);
	ROUGHNESS = 0.96;
	SPECULAR = 0.0;
	ALPHA = (1.0 - exp(-optical_depth)) * plume_opacity * water_tint.a;
}
)SHADER";

const char *const WATER_SPRAY_SHADER = R"SHADER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_lambert_wrap, shadows_disabled;

uniform vec4 water_tint : source_color = vec4(0.81, 0.88, 0.87, 1.0);
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

varying flat float age;
varying flat float spray_seed;

float bead(vec2 point, vec2 center, float radius, float aspect) {
	vec2 local = (point - center) * vec2(aspect, 1.0 / aspect);
	float distance_squared = dot(local, local);
	float size_squared = radius * radius;
	return 1.0 - smoothstep(size_squared * 0.21, size_squared, distance_squared);
}

void vertex() {
	age = clamp(INSTANCE_CUSTOM.y / max(INSTANCE_CUSTOM.w, 0.00001), 0.0, 1.0);
	spray_seed = fract(INSTANCE_CUSTOM.x * 0.159154943);
	VERTEX.xy *= mix(0.81, 1.15, age);
}

void fragment() {
	// Small, separated bubbles of aerated water expand briefly in flight.
	// Their masks never extend across the card or form a continuous streak.
	vec2 p = UV * 2.0 - 1.0;
	float spread = mix(0.74, 1.20, smoothstep(0.04, 0.78, age));
	float side = spray_seed < 0.5 ? -1.0 : 1.0;
	float variation = fract(spray_seed * 11.31);
	vec2 main_center = vec2(-side * 0.19, mix(-0.14, 0.11, variation));
	vec2 companion_center = vec2(side * 0.39, mix(-0.42, 0.01, variation));
	vec2 tiny_center = vec2(side * 0.16, mix(0.44, 0.57, variation));
	float main_bead = bead(p, main_center * spread, mix(0.27, 0.40, variation), mix(0.87, 1.12, spray_seed));
	float companion = bead(p, companion_center * spread, mix(0.14, 0.22, spray_seed), 1.08) * 0.58;
	float tiny = bead(p, tiny_center * spread, mix(0.083, 0.16, spray_seed), 0.94) * 0.38;
	float breakup = mix(0.87, 0.35, smoothstep(0.17, 0.68, age));
	float life = smoothstep(0.0, 0.10, age) * (1.0 - smoothstep(0.29, 0.83, age));
	float coverage = max(main_bead * breakup, max(companion, tiny)) * life;
	if (coverage <= 0.008) {
		discard;
	}

	float depth = texture(scene_depth, SCREEN_UV).r;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(SCREEN_UV, depth) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(SCREEN_UV * 2.0 - 1.0, depth);
#endif
	vec4 hit = INV_PROJECTION_MATRIX * vec4(ndc, 1.0);
	float gap = -hit.z / max(hit.w, 0.00001) + VERTEX.z;
	float intersection = smoothstep(0.012, 0.12, gap);

	NORMAL = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0) + vec3(0.0, 0.0, 0.42));
	vec3 scatter = mix(vec3(0.27, 0.30, 0.29), vec3(0.46, 0.48, 0.45), variation);
	ALBEDO = mix(scatter, water_tint.rgb, 0.09);
	ROUGHNESS = 0.84;
	SPECULAR = 0.06;
	ALPHA = coverage * intersection * water_tint.a * 0.58;
}
)SHADER";

struct FallRow {
	Vector3 center;
	Vector3 across;
	real_t width = 0.0;
	real_t breakup = 0.0;
	real_t left_edge = 0.0;
	real_t right_edge = 0.0;
	real_t distance = 0.0;
};

struct FallShape {
	Vector3 landing;
	Vector3 downstream;
	Vector3 entry_across;
	Vector3 across;
	real_t lip_width = 0.0;
	real_t landing_width = 0.0;
	Vector3 entry_control;
	Vector3 exit_control;
	Vector3 horizontal_landing;
	real_t entry_grade = 0.0;
	real_t exit_grade = 0.0;
	real_t exponent = 0.0;
	real_t phase = 0.0;
	real_t crest_roll = 0.0;
	real_t toe_start = 0.83;

	FallRow sample(real_t p_t) const {
		FallRow row;
		row.center = Vector3().bezier_interpolate(entry_control, exit_control, horizontal_landing, p_t);
		const Vector3 tangent = Vector3().bezier_derivative(entry_control, exit_control, horizontal_landing, p_t);
		const Vector3 up(0, 1, 0);
		if (p_t == 0.0) {
			row.across = entry_across;
		} else if (p_t == 1.0) {
			row.across = across;
		} else if (tangent.length_squared() > 0.000001f) {
			row.across = up.cross(tangent).normalized();
		} else {
			row.across = entry_across.rotated(up, entry_across.signed_angle_to(across, up) * p_t);
		}
		// The fast part of the drop starts below the approach. Ease the last
		// part into the landing's grade so the pool meets the cascade cleanly.
		const real_t fade = 1.0 - p_t;
		if (p_t < toe_start) {
			const real_t profile = Math::pow(p_t, exponent);
			// Round the entrance into the drop while preserving its exact
			// starting tangent and returning to the body with continuous curvature.
			const real_t roll_t = CLAMP((p_t - real_t(0.17)) / real_t(0.37), real_t(0.0), real_t(1.0));
			const real_t roll_fade = real_t(1.0) - roll_t * roll_t * roll_t *
					(real_t(10.0) + roll_t * (real_t(-15.0) + real_t(6.0) * roll_t));
			const real_t rolled_profile = profile + crest_roll * roll_fade * (p_t * p_t - profile);
			row.center.y = landing.y * rolled_profile + entry_grade * p_t * fade * fade;
		} else {
			const real_t toe_length = 1.0 - toe_start;
			const real_t toe_y = landing.y * Math::pow(toe_start, exponent) + entry_grade * toe_start * toe_length * toe_length;
			const real_t toe_grade = landing.y * exponent * Math::pow(toe_start, exponent - real_t(1.0)) +
					entry_grade * toe_length * (1.0 - 3.0 * toe_start);
			const real_t toe_curvature = landing.y * exponent * (exponent - real_t(1.0)) *
							Math::pow(toe_start, exponent - real_t(2.0)) + entry_grade * (6.0 * toe_start - 4.0);
			// Match the first two derivatives at the join and flatten the
			// curvature into the receiving reach. A cubic only matches slope.
			const real_t a1 = toe_grade * toe_length;
			const real_t a2 = toe_curvature * toe_length * toe_length * real_t(0.5);
			const real_t rise = landing.y - toe_y - a1 - a2;
			const real_t grade_change = exit_grade * toe_length - a1 - 2.0 * a2;
			const real_t a3 = 10.0 * rise - 4.0 * grade_change - a2;
			const real_t a4 = -15.0 * rise + 7.0 * grade_change + 2.0 * a2;
			const real_t a5 = 6.0 * rise - 3.0 * grade_change - a2;
			const real_t t = (p_t - toe_start) / toe_length;
			row.center.y = toe_y + t * (a1 + t * (a2 + t * (a3 + t * (a4 + t * a5))));
		}
		const real_t interior = Math::sin(Math::PI * p_t);
		row.width = Math::lerp(lip_width, landing_width, Math::smoothstep(real_t(0.24), real_t(1.0), p_t)) * (1.0 - 0.17 * interior * interior);
		// Keep each end exact and break the edges through the reach.
		row.breakup = interior * interior * MIN(real_t(0.14), lip_width * real_t(0.021));
		row.left_edge = row.breakup * Math::sin(p_t * real_t(18.3) + phase) * 1.48;
		row.right_edge = row.breakup * Math::sin(p_t * real_t(22.7) - phase + real_t(1.4)) * 1.28;
		return row;
	}

	real_t lateral(const FallRow &p_row, real_t p_column) const {
		return (p_column - 0.5) * p_row.width + p_row.left_edge * Math::pow(real_t(1.0) - p_column, real_t(3.0)) +
				p_row.right_edge * Math::pow(p_column, real_t(3.0));
	}

	Vector3 point(const FallRow &p_row, real_t p_t, real_t p_column) const {
		Vector3 point = p_row.center + p_row.across * lateral(p_row, p_column);
		const real_t cross_flow = p_column * Math::TAU;
		point.y += p_row.breakup * (Math::sin(cross_flow * real_t(2.17) + p_t * real_t(2.5) + phase) * 0.61 +
									   Math::sin(cross_flow * real_t(3.81) - p_t * real_t(3.3)) * 0.19);
		// Rounded folds send the freefall out from the cliff while maintaining
		// both joins and the bank contact at the outside edges.
		const real_t freefall = Math::smoothstep(real_t(3.4), real_t(8.3), -landing.y);
		const real_t envelope = Math::sin(Math::PI * p_t);
		const real_t inner = Math::smoothstep(real_t(0.0), real_t(0.18), MIN(p_column, real_t(1.0) - p_column));
		const real_t waves = 0.49 + 0.30 * Math::sin(cross_flow * 2.62 - p_t * 7.1 + phase) +
				0.20 * Math::sin(cross_flow * 5.16 + p_t * 5.3);
		point += downstream * (freefall * envelope * envelope * inner * (0.13 + waves * 0.77));
		return point;
	}
};

// Cache IDs only. Shader resources follow the lifetime of the materials that use
// them, so they do not outlive the rendering server on editor shutdown.
Ref<Shader> get_shader(ObjectID &r_cached, const String &p_code, bool p_weather_effect = false) {
	Ref<Shader> shader = ObjectDB::get_instance<Shader>(r_cached);
	if (shader.is_null()) {
		shader.instantiate();
		if (p_weather_effect) {
			shader->set_name("Crimson Water Weather Effect");
		}
		shader->set_code(p_code);
		r_cached = shader->get_instance_id();
	}
	return shader;
}

Ref<ShaderMaterial> make_material(const Ref<Shader> &p_shader, const Color &p_tint,
		real_t p_flow_rate, real_t p_phase, int p_priority) {
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(p_shader);
	material->set_render_priority(p_priority);
	material->set_shader_parameter(SNAME("water_tint"), p_tint);
	material->set_shader_parameter(SNAME("flow_rate"), p_flow_rate);
	material->set_shader_parameter(SNAME("seed_phase"), p_phase);
	return material;
}

MeshInstance3D *add_visual(Node3D *p_parent, const StringName &p_name, const Ref<Mesh> &p_mesh,
		const Ref<ShaderMaterial> &p_material, real_t p_view_distance) {
	MeshInstance3D *visual = memnew(MeshInstance3D);
	visual->set_name(p_name);
	visual->set_mesh(p_mesh);
	visual->set_material_override(p_material);
	visual->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	visual->set_visibility_range_end(p_view_distance);
	p_parent->add_child(visual, false, Node::INTERNAL_MODE_BACK);
	return visual;
}

struct WaterMesh {
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedVector2Array flow_uvs;
	PackedFloat32Array river_vertex_data;
	PackedFloat32Array rapid_flow;
	PackedFloat32Array impact_flow;
	PackedInt32Array indices;

	Ref<ArrayMesh> bake_columns(int p_columns, int p_first, int p_last, const Vector3 &p_origin) const {
		WaterMesh part;
		const int stride = p_columns + 1;
		for (int row = 0; row < vertices.size() / stride; ++row) {
			for (int column = p_first; column <= p_last; ++column) {
				const int index = row * stride + column;
				part.vertices.push_back(vertices[index] - p_origin);
				part.normals.push_back(normals[index]);
				part.uvs.push_back(uvs[index]);
				part.flow_uvs.push_back(flow_uvs[index]);
			}
		}
		part.append_grid_indices(0, vertices.size() / stride - 1, p_last - p_first);
		return part.bake();
	}

	void append_grid_indices(int p_first, int p_rows, int p_columns) {
		const int stride = p_columns + 1;
		for (int row = 0; row < p_rows; ++row) {
			for (int column = 0; column < p_columns; ++column) {
				const int top = p_first + row * stride + column;
				indices.push_back(top);
				indices.push_back(top + 1);
				indices.push_back(top + stride);
				indices.push_back(top + 1);
				indices.push_back(top + stride + 1);
				indices.push_back(top + stride);
			}
		}
	}

	void append_sheet(const FallShape &p_shape, const Vector<FallRow> &p_profile, int p_columns,
			real_t p_start, real_t p_width, real_t p_offset) {
		const int first = vertices.size();
		const int rows = p_profile.size() - 1;
		for (int i = 0; i <= rows; ++i) {
			const real_t t = real_t(i) / rows;
			// Sample the continuous profile for shading. A full mesh-row
			// secant makes the landing appear steep even when its grade matches.
			constexpr real_t NORMAL_STEP = 0.002;
			const real_t before_t = MAX(t - NORMAL_STEP, real_t(0.0));
			const real_t after_t = MIN(t + NORMAL_STEP, real_t(1.0));
			const FallRow before = p_shape.sample(before_t);
			const FallRow after = p_shape.sample(after_t);
			const FallRow &row = p_profile[i];
			for (int column = 0; column <= p_columns; ++column) {
				const real_t u = real_t(column) / p_columns;
				const real_t lane = p_start + u * p_width;
				const Vector3 du = p_shape.point(row, t, MIN(lane + 0.01, real_t(1.0))) -
						p_shape.point(row, t, MAX(lane - 0.01, real_t(0.0)));
				const Vector3 dt = p_shape.point(after, after_t, lane) - p_shape.point(before, before_t, lane);
				const Vector3 normal = dt.cross(du).normalized();
				vertices.push_back(p_shape.point(row, t, lane) + normal * p_offset);
				normals.push_back(normal);
				uvs.push_back(Vector2(u, t));
				flow_uvs.push_back(Vector2(p_shape.lateral(row, lane), row.distance));
			}
		}
		append_grid_indices(first, rows, p_columns);
	}

	void append_river_transition(const WaterMesh &p_sheet, const Vector<FallRow> &p_profile, int p_columns,
			int p_begin, int p_end, int p_solid_row, real_t p_course_origin, const Vector3 &p_rapid_flow, real_t p_impact_strength = 0.0) {
		const int first = vertices.size();
		const int stride = p_columns + 1;
		const real_t solid_distance = p_profile[p_solid_row].distance;
		const real_t outer_distance = p_profile[p_begin == 0 ? p_end : p_begin].distance;
		const real_t fade_length = outer_distance - solid_distance;
		const real_t join_distance = p_profile[p_begin == 0 ? p_begin : p_end].distance;
		for (int row = p_begin; row <= p_end; ++row) {
			const real_t fade = Math::abs(fade_length) > 0.00001 ?
					CLAMP((p_profile[row].distance - solid_distance) / fade_length, real_t(0.0), real_t(1.0)) : real_t(0.0);
			const Vector3 across = p_profile[row].across;
			const Vector2 heading(-across.z, across.x);
			const real_t delta = p_profile[row].distance - join_distance;
			const real_t phase = p_rapid_flow.x + delta / MAX(p_rapid_flow.z, real_t(1.0));
			for (int column = 0; column <= p_columns; ++column) {
				const int index = row * stride + column;
				vertices.push_back(p_sheet.vertices[index]);
				normals.push_back(p_sheet.normals[index]);
				uvs.push_back(Vector2(p_sheet.uvs[index].x, p_course_origin + p_profile[row].distance));
				flow_uvs.push_back(heading);
				river_vertex_data.push_back(p_sheet.flow_uvs[index].x);
				river_vertex_data.push_back(fade);
				rapid_flow.push_back(phase);
				rapid_flow.push_back(p_rapid_flow.y);
				impact_flow.push_back(p_impact_strength > 0.0 ? delta : 0.0);
				impact_flow.push_back(p_impact_strength);
			}
		}
		append_grid_indices(first, p_end - p_begin, p_columns);
	}

	Ref<ArrayMesh> bake() const {
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = vertices;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		if (!flow_uvs.is_empty()) {
			arrays[Mesh::ARRAY_TEX_UV2] = flow_uvs;
		}
		arrays[Mesh::ARRAY_INDEX] = indices;
		uint64_t format = 0;
		if (!river_vertex_data.is_empty()) {
			arrays[Mesh::ARRAY_CUSTOM0] = river_vertex_data;
			arrays[Mesh::ARRAY_CUSTOM1] = rapid_flow;
			arrays[Mesh::ARRAY_CUSTOM2] = impact_flow;
			format = (uint64_t(Mesh::ARRAY_CUSTOM_RG_FLOAT) << Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT) |
					(uint64_t(Mesh::ARRAY_CUSTOM_RG_FLOAT) << Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT) |
					(uint64_t(Mesh::ARRAY_CUSTOM_RG_FLOAT) << Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT);
		}
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, Array(), Dictionary(), format);
		return mesh;
	}
};

Ref<ArrayMesh> make_side_streams(const FallShape &p_shape, uint32_t p_seed) {
	struct Stream {
		real_t start;
		real_t end;
		real_t entrance_inset;
		real_t release_inset;
		real_t width;
		real_t peel;
	};
	constexpr Stream streams[] = {
		{ 0.35f, 0.982f, 1.43f, 0.33f, 1.05f, 0.28f },
		{ 0.47f, 0.994f, 1.83f, 0.79f, 0.76f, 0.17f },
	};
	constexpr int ROWS = 32;
	constexpr int COLUMNS = 6;
	constexpr int STRIDE = COLUMNS + 1;
	const real_t width_scale = CLAMP(p_shape.lip_width / real_t(14.0), real_t(0.045), real_t(1.24));
	const real_t seed = real_t(p_seed % 101) * real_t(0.317);
	const Vector3 up(0, 1, 0);
	WaterMesh mesh;

	for (int bank : { -1, 1 }) {
		int stream_index = 0;
		for (const Stream &stream : streams) {
			const real_t phase = seed + real_t(bank * 2.27) + real_t(stream_index++) * real_t(2.08);
			const int first = mesh.vertices.size();
			Vector3 previous_center;
			real_t distance = 0.0;
			for (int i = 0; i <= ROWS; ++i) {
				const real_t progress = real_t(i) / ROWS;
				const real_t start = stream.start + bank * real_t(0.024);
				const real_t t = Math::lerp(start, stream.end + bank * real_t(0.004), progress);
				const FallRow row = p_shape.sample(t);
				const Vector3 downstream = row.across.cross(up);
				const real_t leave = Math::smoothstep(real_t(0.54), real_t(0.86), t);
				const real_t settle = Math::smoothstep(real_t(0.72), real_t(1.0), progress);
				const real_t drift = Math::sin(phase + t * real_t(19.2)) * real_t(0.16) +
						Math::sin(phase * real_t(1.94) - t * real_t(34.8)) * real_t(0.10);
				const real_t width = stream.width * width_scale * (real_t(0.78) + leave * real_t(0.28) + drift) *
						(real_t(1.0) - settle * real_t(0.45));
				const real_t inset = (Math::lerp(stream.entrance_inset, stream.release_inset, leave) +
						leave * drift * real_t(0.27) + settle * real_t(0.09)) * width_scale / row.width;
				const real_t lane = real_t(0.5) + bank * (real_t(0.5) - MIN(inset, real_t(0.42)));
				const real_t release = leave * (real_t(1.0) - settle * real_t(0.82));
				const Vector3 offset = downstream * (stream.peel * release);
				const Vector3 center = p_shape.point(row, t, lane) + offset;
				if (i > 0) {
					distance += previous_center.distance_to(center);
				}
				previous_center = center;

				for (int j = 0; j <= COLUMNS; ++j) {
					const real_t u = real_t(j) / COLUMNS;
					const real_t x = u * real_t(2.0) - real_t(1.0);
					const real_t outer = bank * x;
					const real_t edge_tear = drift * leave * MAX(outer, real_t(0.0));
					const real_t sample = lane + (x * real_t(0.5) + bank * edge_tear) * width / row.width;
					const real_t on_face = CLAMP(sample, real_t(0.0), real_t(1.0));
					// Most of the sheet follows the wet face. Only the outer
					// edge wriggles forward as it clears the shoulder.
					const real_t fold = release * width * (real_t(0.07) * (real_t(1.0) - x * x) +
							real_t(0.10) * outer * Math::sin(t * real_t(16.4) + phase));
					const Vector3 point = p_shape.point(row, t, on_face) + row.across * ((sample - on_face) * row.width) +
							offset + downstream * fold;
					mesh.vertices.push_back(point);
					mesh.uvs.push_back(Vector2(u, progress));
					mesh.flow_uvs.push_back(Vector2(phase, distance));
				}
			}

			for (int i = 0; i <= ROWS; ++i) {
				const int row = first + i * STRIDE;
				const int before = first + MAX(0, i - 1) * STRIDE;
				const int after = first + MIN(ROWS, i + 1) * STRIDE;
				for (int j = 0; j <= COLUMNS; ++j) {
					const Vector3 along = mesh.vertices[after + j] - mesh.vertices[before + j];
					const Vector3 across = mesh.vertices[row + MIN(COLUMNS, j + 1)] - mesh.vertices[row + MAX(0, j - 1)];
					mesh.normals.push_back(along.cross(across).normalized());
				}
			}
			mesh.append_grid_indices(first, ROWS, COLUMNS);
		}
	}
	return mesh.bake();
}

Ref<ArrayMesh> make_impact_mesh(const FallShape &p_shape, real_t p_width, real_t p_tail, real_t p_grade, real_t p_plunge) {
	// The first tightly sampled rows can roll into shallow breakers. The
	// remainder follows the pool plane and sheds foam downstream.
	constexpr real_t START = -0.19;
	const int columns = p_plunge > 0.15 ? int(CLAMP(Math::ceil(p_width * 5.5), real_t(12.0), real_t(84.0))) : 2;
	const int rows = p_plunge > 0.15 ? 36 : 5;
	const int stride = columns + 1;
	const Vector3 up(0, 1, 0);
	const Vector3 transverse = up.cross(p_shape.downstream);
	const Vector3 normal = (up - p_shape.downstream * p_grade).normalized();
	WaterMesh footprint;

	for (int row = 0; row <= rows; ++row) {
		const real_t t = real_t(row) / rows;
		const real_t distance = Math::lerp(START, p_tail, t * (real_t(0.53) + t * real_t(0.47)));
		const real_t width = Math::lerp(real_t(0.84), real_t(1.0), Math::smoothstep(START, real_t(0.50), distance)) *
				Math::lerp(real_t(1.0), real_t(0.62), Math::smoothstep(real_t(0.23), real_t(1.0), t));
		const Vector3 center = p_shape.landing + p_shape.downstream * distance +
				up * (real_t(0.023) + p_grade * MAX(distance, real_t(0.0)));
		for (int column = 0; column <= columns; ++column) {
			const real_t u = real_t(column) / columns;
			const real_t lateral = (u - real_t(0.5)) * p_width * width;
			footprint.vertices.push_back(center + transverse * lateral);
			footprint.normals.push_back(normal);
			footprint.uvs.push_back(Vector2(u, (distance - START) / (p_tail - START)));
			footprint.flow_uvs.push_back(Vector2(lateral, distance - START));
		}
	}
	for (int row = 0; row < rows; ++row) {
		for (int column = 0; column < columns; ++column) {
			const int corner = row * stride + column;
			for (int index : { corner, corner + 1, corner + stride, corner + 1, corner + stride + 1, corner + stride }) {
				footprint.indices.push_back(index);
			}
		}
	}
	return footprint.bake();
}

void add_impact_spray(Node3D *p_parent, const FallShape &p_shape, const Ref<Shader> &p_shader,
		const Color &p_tint, real_t p_energy, real_t p_width, real_t p_plunge, uint32_t p_seed) {
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(p_shader);
	material->set_render_priority(10);
	material->set_shader_parameter(SNAME("water_tint"), p_tint);
	Ref<QuadMesh> drop_mesh;
	drop_mesh.instantiate();
	const real_t bead_cluster_size = Math::lerp(real_t(0.052), real_t(0.093), p_energy);
	drop_mesh->set_size(Vector2(bead_cluster_size, bead_cluster_size).lerp(Vector2(0.15, 0.142), p_plunge));
	drop_mesh->set_material(material);

	Ref<ParticleProcessMaterial> process;
	process.instantiate();
	process->set_emission_shape(ParticleProcessMaterial::EMISSION_SHAPE_BOX);
	process->set_emission_box_extents(Vector3(p_width * 0.38, Math::lerp(real_t(0.017), real_t(0.051), p_plunge),
			Math::lerp(real_t(0.21), real_t(0.39), p_plunge)));
	process->set_direction(Vector3(0.0, 0.61, 0.79));
	process->set_spread(Math::lerp(real_t(18.0), real_t(28.0), p_energy));
	process->set_gravity(Vector3(0.0, Math::lerp(real_t(-7.5), real_t(-14.8), p_plunge), 0.0));
	process->set_param(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY,
			Vector2(Math::lerp(real_t(0.78), real_t(1.52), p_energy) + p_plunge * real_t(0.50),
					Math::lerp(real_t(1.58), real_t(2.78), p_energy) + p_plunge * real_t(0.92)));
	process->set_param(ParticleProcessMaterial::PARAM_ANGLE, Vector2(0.0, 360.0));
	process->set_param(ParticleProcessMaterial::PARAM_SCALE, Vector2(0.50, 1.11));
	process->set_lifetime_randomness(0.48);
	process->set_attractor_interaction_enabled(false);

	GPUParticles3D *spray = memnew(GPUParticles3D);
	spray->set_name(SNAME("ImpactSpray"));
	spray->set_use_local_coordinates(true);
	spray->set_use_fixed_seed(true);
	spray->set_seed(p_seed ^ 0x497134fdu);
	const real_t spray_density = Math::lerp(real_t(6.5), real_t(9.8), p_energy);
	spray->set_amount(int(CLAMP(p_width * spray_density, real_t(12.0), Math::lerp(real_t(68.0), real_t(96.0), p_plunge))));
	const real_t lifetime = Math::lerp(real_t(0.28), real_t(0.43), p_energy);
	spray->set_lifetime(lifetime);
	spray->set_pre_process_time(lifetime);
	spray->set_randomness_ratio(0.48);
	spray->set_draw_order(GPUParticles3D::DRAW_ORDER_VIEW_DEPTH);
	spray->set_transform_align(GPUParticles3D::TRANSFORM_ALIGN_Z_BILLBOARD);
	spray->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	spray->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	spray->set_visibility_range_end(61.0);
	const real_t spread = p_width * 0.5 + real_t(1.45);
	spray->set_visibility_aabb(AABB(Vector3(-spread, -1.0, -0.8), Vector3(2.0 * spread, 2.0, 3.0)));
	spray->set_process_material(process);
	spray->set_draw_pass_mesh(0, drop_mesh);
	const Vector3 up(0, 1, 0);
	const Basis frame(up.cross(p_shape.downstream), up, p_shape.downstream);
	spray->set_transform(Transform3D(frame,
			p_shape.landing + p_shape.downstream * Math::lerp(real_t(0.23), real_t(0.43), p_plunge) +
					up * Math::lerp(real_t(0.065), real_t(0.125), p_plunge)));
	p_parent->add_child(spray, false, Node::INTERNAL_MODE_BACK);
}

Basis water_surface_basis(const Vector3 &p_tangent, const Vector3 &p_across) {
	const Vector3 downstream = p_tangent.normalized();
	const Vector3 surface_normal = downstream.cross(p_across).normalized();
	return Basis(surface_normal.cross(downstream), surface_normal, downstream);
}

Transform3D splash_on_face(const FallShape &p_shape, const Vector<FallRow> &p_profile, const Vector3 &p_hint) {
	const int rows = p_profile.size() - 1;
	real_t best_distance = INFINITY;
	real_t lane = 0.5;
	int best_row = 0;
	for (int index = 0; index <= rows; ++index) {
		const FallRow &row = p_profile[index];
		const real_t candidate_lane = CLAMP(real_t(0.5) + (p_hint - row.center).dot(row.across) / row.width,
				real_t(0.04), real_t(0.96));
		const Vector3 point = p_shape.point(row, real_t(index) / rows, candidate_lane);
		const real_t distance = point.distance_squared_to(p_hint);
		if (distance < best_distance) {
			best_distance = distance;
			best_row = index;
			lane = candidate_lane;
		}
	}
	const real_t t = real_t(best_row) / rows;
	const real_t before = MAX(t - 0.005, real_t(0.0));
	const real_t after = MIN(t + 0.005, real_t(1.0));
	const Vector3 tangent = p_shape.point(p_shape.sample(after), after, lane) -
			p_shape.point(p_shape.sample(before), before, lane);
	const Basis basis = water_surface_basis(tangent, p_profile[best_row].across);
	return Transform3D(basis, p_shape.point(p_profile[best_row], t, lane) + basis.get_column(1) * 0.055);
}

struct PlacedCascadeEffects {
	Vector<Node3D *> bodies;
	Node3D *churn = nullptr;
};

PlacedCascadeEffects add_placed_effects(Node3D *p_waterfall, const CrimsonWaterfallTransition &p_transition,
		const FallShape &p_shape, const Vector<FallRow> &p_profile, const Vector3 &p_upstream,
		const Vector3 &p_downstream, real_t p_speed, const Ref<Texture2D> &p_foam) {
	PlacedCascadeEffects result;
	if (!p_transition.effect_layout) {
		return result;
	}

	Node3D *container = memnew(Node3D);
	container->set_name(SNAME("MixwaterEffects"));
	p_waterfall->add_child(container, false, Node::INTERNAL_MODE_BACK);
	const Basis inlet = water_surface_basis(p_upstream, p_shape.entry_across);
	const Basis outlet = water_surface_basis(p_downstream, p_shape.across);
	for (int i = 0; i < p_transition.effect_layout->get_child_count(); ++i) {
		const Node3D *marker = Object::cast_to<Node3D>(p_transition.effect_layout->get_child(i));
		if (!marker || !marker->has_meta(SNAME("source_form_id")) || !marker->has_meta(SNAME("role"))) {
			continue;
		}
		const String source_id = marker->get_meta(SNAME("source_form_id"));
		const StringName role = marker->get_meta(SNAME("role"));
		const bool body = role == SNAME("face_lobe");
		const bool churn = role == SNAME("toe_churn");
		const bool is_crest_splash = role == SNAME("crest_small_spray") || role == SNAME("crest_long_spray");
		const bool is_face_splash = role == SNAME("face_small_spray") || role == SNAME("face_long_spray");
		const bool crest_strip = role == SNAME("crest_strip");
		const bool approach_patch = role == SNAME("approach_rapids");
		const bool skirt = role == SNAME("toe_skirt");
		const bool pool_rapids = role == SNAME("pool_rapids");
		if (!(body || churn || is_crest_splash || is_face_splash || crest_strip || approach_patch || skirt || pool_rapids)) {
			continue;
		}

		const Transform3D authored = p_transition.effect_layout_to_river * marker->get_transform();
		const Vector3 offset = authored.origin - p_waterfall->get_position();
		Transform3D frame((skirt || pool_rapids || churn) ? outlet : inlet, offset);
		if (is_face_splash || (is_crest_splash && offset.dot(inlet.get_column(2)) > 0.0)) {
			frame = splash_on_face(p_shape, p_profile, offset);
		}
		Node3D *effect = memnew(Node3D);
		effect->set_name(marker->get_name());
		effect->set_position(frame.origin);
		effect->set_meta(SNAME("source_form_id"), source_id);
		effect->set_meta(SNAME("role"), role);
		container->add_child(effect);
		frame.origin = Vector3();
		const uint32_t seed = source_id.hash();
		const real_t yaw = marker->get_rotation().y;
		frame.basis.rotate(frame.basis.get_column(1), yaw);
		if (body) {
			result.bodies.push_back(effect);
		} else if (churn) {
			result.churn = effect;
		} else if (is_crest_splash || is_face_splash) {
			const bool long_splash = role == SNAME("crest_long_spray") || role == SNAME("face_long_spray");
			frame.basis.scale(Vector3(1, 1, 1) * authored.basis.get_scale().x);
			add_crimson_waterfall_local_splash(effect, frame, long_splash, seed);
		} else {
			const Vector2 size = marker->get_meta(SNAME("size_m"), Vector2());
			CrimsonWaterfallFoamKind kind = CrimsonWaterfallFoamKind::POOL_RAPIDS;
			if (crest_strip) {
				kind = CrimsonWaterfallFoamKind::CREST_STRIP;
			} else if (approach_patch) {
				kind = CrimsonWaterfallFoamKind::UPSTREAM_PATCH;
			} else if (skirt) {
				kind = CrimsonWaterfallFoamKind::SKIRT_JETS;
			}
			add_crimson_waterfall_placed_foam(effect, kind, frame, size, p_speed, p_foam, seed);
			if (skirt) {
				add_crimson_waterfall_impact_vapor(effect, frame, Vector2(size.x * 0.91, size.y * 1.23), true, seed);
			}
		}
	}
	return result;
}

} // namespace

Node3D *create_crimson_waterfall_visual(const Vector3 &p_top, const Vector3 &p_bottom,
		const Vector3 &p_downstream, real_t p_width, real_t p_flow_speed, const Color &p_tint,
		uint32_t p_seed, real_t p_landing_width, const Vector3 &p_upstream, const Ref<Texture2D> &p_foam_texture,
		const CrimsonWaterfallTransition &p_transition, const Ref<Texture2D> &) {
	ERR_FAIL_COND_V(!p_top.is_finite() || !p_bottom.is_finite() || !p_downstream.is_finite() || !p_upstream.is_finite() ||
					!Math::is_finite(p_width) || !Math::is_finite(p_flow_speed) || !Math::is_finite(p_landing_width) ||
					p_width <= 0.0 || p_top.y - p_bottom.y < 0.15,
			nullptr);
	const Vector3 landing = p_bottom - p_top;
	ERR_FAIL_COND_V(!landing.is_finite(), nullptr);
	Vector3 downstream(p_downstream.x, 0, p_downstream.z);
	if (downstream.is_zero_approx()) {
		downstream = Vector3(landing.x, 0, landing.z);
	}
	if (downstream.is_zero_approx()) {
		downstream = Vector3(0, 0, 1);
	}
	downstream.normalize();
	const real_t drop = -landing.y;
	const real_t freefall = Math::smoothstep(real_t(3.4), real_t(8.3), drop);
	const bool authored_assembly = p_transition.outlet_impact_strength > 1.5;
	const real_t fall_speed = Math::sqrt(drop);
	const real_t width = MAX(p_width, real_t(0.15));
	const real_t end_width = p_landing_width > 0.0 ? p_landing_width : width * 1.18;
	const Vector3 horizontal_landing(landing.x, 0.0, landing.z);
	const real_t run = horizontal_landing.length();
	const Vector3 chord = run > 0.001f ? horizontal_landing / run : downstream;
	const Vector3 upstream = Vector3(p_upstream.x, 0.0, p_upstream.z).normalized();
	const bool inlet = p_transition.river_material.is_valid() && p_transition.inlet && !upstream.is_zero_approx();
	const bool outlet = p_transition.river_material.is_valid() && p_transition.outlet;
	const Vector3 entry_direction = (inlet || upstream.dot(chord) > 0.15f) ? upstream : chord;
	const Vector3 exit_direction = (outlet || downstream.dot(chord) > 0.15f) ? downstream : chord;
	const real_t entry_length = run * 0.33;
	const real_t exit_length = run * 0.29;
	const Vector3 up(0, 1, 0);
	const FallShape shape = { landing, downstream, up.cross(entry_direction), up.cross(exit_direction), width, end_width,
		entry_direction * entry_length, horizontal_landing - exit_direction * exit_length, horizontal_landing,
		CLAMP(p_upstream.y * entry_length * real_t(3.0), -drop * real_t(0.30), real_t(0.0)),
		CLAMP(p_downstream.y * exit_length * real_t(3.0), -drop * real_t(0.8), real_t(0.0)),
		Math::lerp(real_t(2.20), real_t(2.57), Math::smoothstep(real_t(0.10), real_t(0.40), drop / MAX(run, real_t(0.1)))),
		real_t(p_seed % 101) * real_t(1.731),
		inlet ? real_t(0.48) * freefall : real_t(0.0),
		authored_assembly ? real_t(0.935) : real_t(0.83) };
	const real_t rate = CLAMP((MAX(p_flow_speed, real_t(0.30)) + fall_speed * 1.42) / MAX(drop, real_t(1.0)), real_t(0.22), real_t(2.7));
	const real_t phase = real_t(p_seed % 997) * 0.037;

	Node3D *waterfall = memnew(Node3D);
	waterfall->set_name(SNAME("Waterfall"));
	waterfall->set_position(p_top);
	static ObjectID water_shader_id;
	const Ref<Shader> water_shader = get_shader(water_shader_id, WATER_SHEET_SHADER, true);
	const int rows = int(CLAMP((run + drop) * real_t(2.5), real_t(18.0), real_t(52.0)));
	const int columns = int(CLAMP(width * real_t(1.5), real_t(8.0), real_t(20.0)));
	Vector<FallRow> profile;
	profile.resize(rows + 1);
	FallRow *samples = profile.ptrw();
	for (int i = 0; i <= rows; ++i) {
		samples[i] = shape.sample(real_t(i) / rows);
		if (i > 0) {
			samples[i].distance = samples[i - 1].distance + samples[i - 1].center.distance_to(samples[i].center);
		}
	}
	WaterMesh sheet;
	sheet.append_sheet(shape, profile, columns, 0.0, 1.0, 0.0);
	WaterMesh river_transition_mesh;
	Vector2 river_transition(-1.0, -1.0);
	const int stride = columns + 1;
	const real_t total_distance = samples[rows].distance;
	if (inlet) {
		const Vector3 crest_normal = p_upstream.cross(shape.entry_across).normalized();
		for (int column = 0; column < stride; ++column) {
			sheet.normals.set(column, crest_normal);
		}
		const real_t transfer_length = Math::lerp(CLAMP(total_distance * real_t(0.095), real_t(0.34), real_t(1.55)),
				CLAMP(total_distance * real_t(0.22), real_t(1.05), real_t(3.0)), freefall);
		const int transfer_limit = int(Math::lerp(real_t(rows / 5), rows * real_t(0.43), freefall));
		int end = 1;
		while (end < transfer_limit && samples[end].distance < transfer_length) {
			++end;
		}
		const real_t interval = MAX(samples[end].distance - samples[end - 1].distance, real_t(0.00001));
		const real_t fraction = CLAMP((transfer_length - samples[end - 1].distance) / interval, real_t(0.0), real_t(1.0));
		river_transition.x = (real_t(end - 1) + fraction) / rows;
		// Feather the underlay past the crossfade. Its bank edges can still
		// show through the falling sheet after the center becomes opaque.
		river_transition_mesh.append_river_transition(sheet, profile, columns, 0, end + 2, end, p_transition.course_distance, p_transition.crest_flow);
	}
	if (outlet) {
		const Vector3 toe_normal = p_downstream.cross(shape.across).normalized();
		for (int column = 0; column < stride; ++column) {
			sheet.normals.set(rows * stride + column, toe_normal);
		}
		const real_t transfer_length = CLAMP(total_distance * real_t(0.072), real_t(0.28), real_t(1.12));
		int begin = rows - 1;
		while (begin > rows - rows / 7 && total_distance - samples[begin].distance < transfer_length) {
			--begin;
		}
		const real_t interval = MAX(samples[begin + 1].distance - samples[begin].distance, real_t(0.00001));
		const real_t fraction = CLAMP((total_distance - transfer_length - samples[begin].distance) / interval, real_t(0.0), real_t(1.0));
		river_transition.y = (real_t(begin) + fraction) / rows;
		// The downstream river currently advances its phase by the drop chord.
		const real_t outlet_origin = p_transition.course_distance + landing.length() - total_distance;
		river_transition_mesh.append_river_transition(sheet, profile, columns, begin - 2, rows, begin, outlet_origin, p_transition.outlet_flow,
				p_transition.outlet_impact_strength);
	}
	if (!river_transition_mesh.vertices.is_empty()) {
		MeshInstance3D *transition = add_visual(waterfall, SNAME("RiverTransition"), river_transition_mesh.bake(),
				p_transition.river_material, p_transition.visibility_distance);
		transition->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	}
	const real_t inlet_speed = MAX(real_t(0.35), p_flow_speed);
	const real_t acceleration = 9.81 * drop / MAX(landing.length(), real_t(0.15));
	const PlacedCascadeEffects placed = add_placed_effects(waterfall, p_transition, shape, profile, p_upstream,
			p_downstream, inlet_speed, p_foam_texture);
	const bool has_opaque_body = authored_assembly && placed.bodies.size() == 2;
	Ref<Texture2D> face_flow_texture = p_foam_texture;
	if (has_opaque_body && p_transition.effect_layout->has_meta(SNAME("face_flow_texture"))) {
		const Ref<Texture2D> authored_texture = p_transition.effect_layout->get_meta(SNAME("face_flow_texture"));
		if (authored_texture.is_valid()) {
			face_flow_texture = authored_texture;
		}
	}
	const Ref<ShaderMaterial> sheet_material = make_material(water_shader, p_tint, inlet_speed, phase, 5);
	sheet_material->set_shader_parameter(SNAME("flow_acceleration"), acceleration);
	if (face_flow_texture.is_valid()) {
		sheet_material->set_shader_parameter(SNAME("cascade_foam_texture"), face_flow_texture);
		sheet_material->set_shader_parameter(SNAME("cascade_detail_texture"), p_foam_texture.is_valid() ? p_foam_texture : face_flow_texture);
		sheet_material->set_shader_parameter(SNAME("cascade_foam_texture_enabled"), true);
	}
	sheet_material->set_shader_parameter(SNAME("flow_across"), shape.across);
	sheet_material->set_shader_parameter(SNAME("freefall"), freefall);
	sheet_material->set_shader_parameter(SNAME("river_transition"), river_transition);
	sheet_material->set_shader_parameter(SNAME("aerated_plunge"), has_opaque_body);
	sheet_material->set_shader_parameter(SNAME("fall_arc_length"), total_distance);

	// Use the whole flow envelope for the broken crossflow. Fixed longitudinal
	// bands would reinforce the same stripes at every frame and viewing angle.
	static ObjectID foam_shader_id;
	const Ref<Shader> foam_shader = get_shader(foam_shader_id, WATER_FOAM_SHADER, true);
	const Ref<ShaderMaterial> foam_material = make_material(foam_shader, p_tint, inlet_speed, phase + 2.91, 6);
	foam_material->set_shader_parameter(SNAME("flow_acceleration"), acceleration);
	foam_material->set_shader_parameter(SNAME("freefall"), freefall);
	foam_material->set_shader_parameter(SNAME("river_transition"), river_transition);
	foam_material->set_shader_parameter(SNAME("aerated_plunge"), has_opaque_body);
	foam_material->set_shader_parameter(SNAME("fall_arc_length"), total_distance);
	if (face_flow_texture.is_valid()) {
		foam_material->set_shader_parameter(SNAME("cascade_foam_texture"), face_flow_texture);
		foam_material->set_shader_parameter(SNAME("cascade_detail_texture"), p_foam_texture.is_valid() ? p_foam_texture : face_flow_texture);
		foam_material->set_shader_parameter(SNAME("cascade_foam_texture_enabled"), true);
	}
	if (placed.bodies.size() == 2) {
		Node3D *first = placed.bodies[0];
		Node3D *second = placed.bodies[1];
		if (first->get_position().dot(shape.entry_across) > second->get_position().dot(shape.entry_across)) {
			SWAP(first, second);
		}
		const Vector3 split = (first->get_position() + second->get_position()) * 0.5;
		const int middle_column = CLAMP(int(Math::round(columns * (0.5 + split.dot(shape.entry_across) / width))),
				1, columns - 1);
		// Both meshes inherit the same seam vertices, normals and continuous flow coordinates.
		const Ref<ArrayMesh> first_mesh = sheet.bake_columns(columns, 0, middle_column, first->get_position());
		const Ref<ArrayMesh> second_mesh = sheet.bake_columns(columns, middle_column, columns, second->get_position());
		add_visual(first, SNAME("WaterSheet"), first_mesh, sheet_material, 200.0);
		add_visual(second, SNAME("WaterSheet"), second_mesh, sheet_material, 200.0);
		add_visual(first, SNAME("WhitewaterFoam"), first_mesh, foam_material, 170.0);
		add_visual(second, SNAME("WhitewaterFoam"), second_mesh, foam_material, 170.0);
		if (has_opaque_body) {
			static ObjectID core_shader_id;
			const Ref<Shader> core_shader = get_shader(core_shader_id, String("#define CASCADE_OPAQUE_BODY\n") + WATER_SHEET_SHADER, true);
			const Ref<ShaderMaterial> core_material = make_material(core_shader, p_tint, inlet_speed, phase, 0);
			core_material->set_shader_parameter(SNAME("flow_acceleration"), acceleration);
			core_material->set_shader_parameter(SNAME("flow_across"), shape.across);
			core_material->set_shader_parameter(SNAME("freefall"), freefall);
			core_material->set_shader_parameter(SNAME("aerated_plunge"), true);
			core_material->set_shader_parameter(SNAME("fall_arc_length"), total_distance);
			if (face_flow_texture.is_valid()) {
				core_material->set_shader_parameter(SNAME("cascade_foam_texture"), face_flow_texture);
				core_material->set_shader_parameter(SNAME("cascade_detail_texture"), p_foam_texture.is_valid() ? p_foam_texture : face_flow_texture);
				core_material->set_shader_parameter(SNAME("cascade_foam_texture_enabled"), true);
			}
			WaterMesh core = sheet;
			Vector3 *vertices = core.vertices.ptrw();
			for (int i = 0; i < core.vertices.size(); ++i) {
				vertices[i] -= core.normals[i] * real_t(0.037);
			}
			add_visual(first, SNAME("OpaqueBody"), core.bake_columns(columns, 0, middle_column, first->get_position()),
					core_material, 200.0);
			add_visual(second, SNAME("OpaqueBody"), core.bake_columns(columns, middle_column, columns, second->get_position()),
					core_material, 200.0);
		}
	} else {
		const Ref<ArrayMesh> surface_mesh = sheet.bake();
		add_visual(waterfall, SNAME("WaterSheet"), surface_mesh, sheet_material, 200.0);
		add_visual(waterfall, SNAME("WhitewaterFoam"), surface_mesh, foam_material, 170.0);
	}

	if (freefall > 0.35) {
		static ObjectID side_stream_shader_id;
		const Ref<Shader> shader = get_shader(side_stream_shader_id, WATER_SIDE_STREAM_SHADER);
		const Ref<ShaderMaterial> material = make_material(shader, p_tint, inlet_speed, phase + 1.73, 7);
		material->set_shader_parameter(SNAME("flow_acceleration"), acceleration);
		if (p_foam_texture.is_valid()) {
			material->set_shader_parameter(SNAME("cascade_foam_texture"), p_foam_texture);
			material->set_shader_parameter(SNAME("cascade_foam_texture_enabled"), true);
		}
		MeshInstance3D *streams = add_visual(waterfall, SNAME("SideStreams"), make_side_streams(shape, p_seed), material, 110.0);
		streams->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	}

	const bool use_surface_impact = crimson_waterfall_uses_surface_impact(drop);
	if (use_surface_impact && outlet) {
		// The surface disturbance, low outgoing splash and suspended droplets
		// share the same strike cross-section and downstream orientation.
		const real_t spray_width = MIN(end_width * real_t(0.87), width * real_t(1.02));
		const real_t grade = CLAMP(p_downstream.y, real_t(-0.4), real_t(0.4));
		const Vector3 across = up.cross(shape.downstream);
		const Vector3 pool_up = (up - shape.downstream * grade).normalized();
		const Basis water_frame(across, pool_up, across.cross(pool_up));
		const real_t runout = CLAMP(real_t(2.3) + drop * real_t(0.43), real_t(3.2), real_t(8.3));
		const real_t eject_speed = CLAMP(Math::sqrt(real_t(19.62) * drop) * real_t(0.39), real_t(2.3), real_t(7.5));
		Node3D *impact = placed.churn ? placed.churn : waterfall;
		if (placed.churn) {
			const Transform3D churn_frame(water_frame, Vector3());
			add_crimson_waterfall_impact_film(impact, churn_frame, spray_width, drop, p_seed);
			add_crimson_waterfall_impact_vapor(impact, churn_frame, Vector2(spray_width * 0.74, 5.1), false, p_seed);
			add_crimson_waterfall_rebound(impact, Vector3(), shape.downstream, spray_width, drop, grade, p_seed, true);
		} else {
			add_crimson_waterfall_strike(impact, shape.landing, shape.downstream, spray_width, drop, grade, p_seed);
			add_crimson_waterfall_crossflow(impact, Transform3D(water_frame, shape.landing), spray_width, runout, eject_speed,
					p_foam_texture, p_seed);
			add_crimson_waterfall_rebound(impact, shape.landing, shape.downstream, spray_width, drop, grade, p_seed);
		}
		return waterfall;
	}

	static ObjectID impact_shader_id;
	const Ref<Shader> impact_shader = get_shader(impact_shader_id, WATER_IMPACT_SHADER);
	const real_t breaker_scale = use_surface_impact ? real_t(0.0) : freefall;
	const real_t impact_energy = Math::smoothstep(real_t(0.80), real_t(2.60), drop);
	const real_t impact_width = MIN(end_width * 0.75, width * 0.92);
	const real_t tail_limit = Math::lerp(real_t(3.9), real_t(7.7), Math::smoothstep(real_t(3.0), real_t(9.0), drop));
	const real_t tail_length = CLAMP(fall_speed * 1.60 + impact_width * 0.29, real_t(0.78), tail_limit);
	const real_t receiving_grade = CLAMP(p_downstream.y, real_t(-0.4), real_t(0.4));
	const Ref<ShaderMaterial> impact_material = make_material(impact_shader, p_tint, rate, phase + 6.3, 8);
	impact_material->set_shader_parameter(SNAME("impact_energy"), impact_energy);
	impact_material->set_shader_parameter(SNAME("plunge_scale"), breaker_scale);
	impact_material->set_shader_parameter(SNAME("impact_downstream"), shape.downstream);
	if (p_foam_texture.is_valid()) {
		impact_material->set_shader_parameter(SNAME("cascade_foam_texture"), p_foam_texture);
		impact_material->set_shader_parameter(SNAME("cascade_foam_texture_enabled"), true);
	}
	MeshInstance3D *impact = add_visual(waterfall, SNAME("ImpactFoam"), make_impact_mesh(shape, impact_width, tail_length, receiving_grade, breaker_scale),
			impact_material, 125.0);
	impact->set_extra_cull_margin(0.45 * breaker_scale);
	if (use_surface_impact) {
		return waterfall;
	}
	static ObjectID mist_shader_id;
	const Ref<Shader> mist_shader = get_shader(mist_shader_id, WATER_MIST_SHADER);
	Ref<BoxMesh> mist_proxy;
	mist_proxy.instantiate();
	mist_proxy->set_size(Vector3(2, 2, 2));
	const real_t plume_height = CLAMP(real_t(0.28) + fall_speed * real_t(0.36) + impact_energy * real_t(0.58) +
			freefall * real_t(0.31), real_t(0.29), real_t(2.8));
	const Vector3 transverse = up.cross(shape.downstream);
	const Vector3 lifted = shape.sample(0.69).center;
	const Vector3 receiver_normal_local = (up - shape.downstream * receiving_grade).normalized();
	// The shallow cascades retain their localized, depth-clipped mist.
	constexpr const char *plume_names[] = { "MistPlumeToe", "MistPlumeLift" };
	const real_t plume_scales[] = { 1.0, Math::lerp(real_t(0.72), real_t(0.81), freefall) };
	const real_t offsets[] = { Math::lerp(real_t(-0.16), real_t(-0.035), freefall), 0.24 };
	const real_t plunge_opacity[] = { 0.17, 0.12 };
	const real_t rise_rate[] = { 0.95, 1.10 };
	for (int i = 0; i < 2; ++i) {
		const real_t scale = plume_scales[i];
		const real_t plume_width = CLAMP(impact_width * Math::lerp(real_t(0.44), real_t(0.87), impact_energy) * scale,
				real_t(0.22), Math::lerp(real_t(5.1), real_t(12.4), freefall));
		const real_t plume_depth = (Math::lerp(real_t(0.47), real_t(1.81), impact_energy) + freefall * real_t(3.8)) * scale;
		const Ref<ShaderMaterial> material = make_material(mist_shader, p_tint,
				Math::lerp(rate * real_t(0.55), real_t(1.18), freefall), phase + 7.0 + i * 2.67, 9);
		material->set_shader_parameter(SNAME("plume_density"), Math::lerp(real_t(0.44), real_t(1.10), impact_energy) * scale *
				(1.0 + freefall * (i == 0 ? real_t(0.08) : real_t(0.02))));
		material->set_shader_parameter(SNAME("plume_opacity"), Math::lerp(real_t(0.62), plunge_opacity[i], freefall));
		material->set_shader_parameter(SNAME("plume_rise"), rise_rate[i]);
		material->set_shader_parameter(SNAME("plunge_scale"), freefall);
		MeshInstance3D *plume = add_visual(waterfall, StringName(plume_names[i]), mist_proxy, material, 78.0);
		const Vector3 base = i == 1 ? shape.landing.lerp(lifted, impact_energy * Math::lerp(real_t(0.83), real_t(0.14), freefall)) : shape.landing;
		const real_t travel = Math::lerp(real_t(i == 0 ? 0.42 : 0.10), real_t(i == 0 ? 0.90 : 0.66), freefall);
		const real_t height = plume_height * scale * Math::lerp(real_t(1.0), rise_rate[i], freefall);
		const Vector3 center = base + transverse * (offsets[i] * impact_width) + shape.downstream * travel +
				up * (height * Math::lerp(real_t(0.39), real_t(0.43), freefall));
		const Basis bounds(transverse * (plume_width * real_t(0.5)), up * (height * real_t(0.5)),
				shape.downstream * (plume_depth * real_t(0.5)));
		plume->set_transform(Transform3D(bounds, center));
		const Vector3 plane_normal = bounds.xform_inv(receiver_normal_local);
		material->set_shader_parameter(SNAME("receiver_plane_local"), Vector4(plane_normal.x, plane_normal.y, plane_normal.z,
				receiver_normal_local.dot(center - shape.landing)));
	}

	static ObjectID spray_shader_id;
	add_impact_spray(waterfall, shape, get_shader(spray_shader_id, WATER_SPRAY_SHADER), p_tint, impact_energy, impact_width, freefall, p_seed);
	return waterfall;
}
