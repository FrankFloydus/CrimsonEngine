shader_type spatial;
render_mode unshaded, blend_mix, depth_draw_never, cull_back, shadows_disabled;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D foam_fields : repeat_enable, filter_linear_mipmap_anisotropic;
uniform vec4 foam_tint : source_color = vec4(0.87, 0.88, 0.83, 1.0);
uniform vec2 footprint_meters = vec2(6.66, 8.72);
uniform vec2 tile_meters = vec2(3.0, 1.92);
uniform vec2 flow_center = vec2(0.0, -0.65);
uniform vec2 texture_offset = vec2(0.17, 0.63);
uniform vec2 inner_fade_meters = vec2(0.63, 1.12);
// First and second angular harmonics in receiving-pool coordinates.
uniform vec4 radial_stretch = vec4(0.0);
uniform float angular_shear = -0.30;
uniform float phase_offset : hint_range(0.0, 1.0) = 0.0;
uniform float mid_footprint_opacity : hint_range(0.0, 1.0) = 0.80;
uniform float contact_band_influence : hint_range(0.0, 1.0) = 0.0;
uniform float lighting_influence : hint_range(0.0, 1.0) = 0.74901961;

global uniform vec3 crimson_water_effect_light;

instance uniform vec4 pool_foam_project_x;
instance uniform vec4 pool_foam_project_z;
instance uniform vec4 pool_foam_tuning;

varying vec2 foam_position;
varying vec3 water_coverage;

void vertex() {
	vec4 world_position = MODEL_MATRIX * vec4(VERTEX, 1.0);
	foam_position = vec2(dot(pool_foam_project_x, world_position), dot(pool_foam_project_z, world_position));
	water_coverage = vec3(min(UV.x, 1.0 - UV.x), CUSTOM0.y, CUSTOM2.y);
}

float foam_alpha(vec3 fields) {
	// Keep the connected crests in the project's whitewater field, with
	// softer wash between the bright ridges.
	float coverage = 0.04 + dot(fields, vec3(0.33, 0.055, 0.46));
	return clamp(coverage, 0.0, 1.0);
}

float flow_alpha(vec2 offset, float radius) {
	const float angular_repeats = 5.0 / TAU;
	float angle = atan(offset.y, offset.x + 0.00001);
	float phase = fract(TIME * pool_foam_tuning.y / 1.5 + phase_offset);
	vec2 normal = offset / max(radius, 0.001);
	vec2 twice_angle = vec2(normal.x * normal.x - normal.y * normal.y, 2.0 * normal.x * normal.y);
	// Each ripple film spreads from the impact, with different spacing along
	// and across its footprint. Its measured scroll period stays constant.
	float radial_phase = radius * (1.0 + dot(radial_stretch.xy, normal) + dot(radial_stretch.zw, twice_angle));
	vec2 uv = vec2(angle * angular_repeats + angular_shear * radius / tile_meters.x,
			radial_phase / tile_meters.y - phase) + texture_offset;

	// The angular wrap joins at an integer repeat. Explicit gradients preserve
	// the mip selection across that seam, including the directional spacing.
	vec2 angular_gradient = vec2(-normal.y, normal.x) * (angular_repeats / max(radius, inner_fade_meters.x));
	vec2 across_gradient = angular_gradient + normal * (angular_shear / tile_meters.x);
	vec2 cosine_gradient = vec2(2.0 * normal.x, -2.0 * normal.y) - normal * twice_angle.x;
	vec2 sine_gradient = 2.0 * normal.yx - normal * twice_angle.y;
	vec2 outward_gradient = (normal + radial_stretch.xy + radial_stretch.z * cosine_gradient +
			radial_stretch.w * sine_gradient) / tile_meters.y;
	vec2 dx = dFdx(offset);
	vec2 dy = dFdy(offset);
	return foam_alpha(textureGrad(foam_fields, uv, vec2(dot(across_gradient, dx), dot(outward_gradient, dx)),
			vec2(dot(across_gradient, dy), dot(outward_gradient, dy))).rgb);
}

float footprint_opacity(vec2 offset) {
	float radius = length(offset / (footprint_meters * 0.5));
	float edge = pow(radius, mix(1.35, 0.73, pool_foam_tuning.z));
	// Shape the opacity from the broad and compact draws' measured vertex
	// alpha percentiles. The field reaches zero at the footprint boundary.
	float opacity = mix(1.0, mid_footprint_opacity, smoothstep(0.22, 0.50, edge));
	opacity = mix(opacity, 0.25, smoothstep(0.50, 0.71, edge));
	return opacity * (1.0 - smoothstep(0.71, 1.0, edge));
}

float submerged_bed_support(vec2 screen_uv, vec3 view_position, vec3 view_up, mat4 inverse_projection) {
	float depth = textureLod(scene_depth, screen_uv, 0.0).r;
	if (depth <= 0.0) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 2.0 - 1.0;
#endif
	vec4 bed = inverse_projection * vec4(screen_uv * 2.0 - 1.0, depth, 1.0);
	float bed_depth = dot(view_position - bed.xyz / bed.w, view_up);
	return smoothstep(0.015, 0.30, bed_depth);
}

void fragment() {
	vec2 offset = foam_position - flow_center;
	float radius = length(offset);
	// The marker shapes the footprint in reference coordinates, while
	// the source scroll period and foam wavelength are in physical metres.
	vec2 projection_scale = vec2(length(pool_foam_project_x.xyz), length(pool_foam_project_z.xyz));
	vec2 offset_meters = offset / max(projection_scale, vec2(0.0001));
	// The plunge foam originates on the visible rim around the strike.
	// Leaving the source's transparent center removes the polar pinch.
	float film = flow_alpha(offset_meters, length(offset_meters)) * smoothstep(inner_fade_meters.x, inner_fade_meters.y, radius);

	float contact = 1.0 - smoothstep(0.25, 1.45, abs(foam_position.y + 0.50));
	float contact_gain = mix(1.0, pool_foam_tuning.w, contact * contact_band_influence);
	float bank = smoothstep(0.0, 0.061, water_coverage.x);
	float backing = 1.0 - smoothstep(0.0, 1.0, water_coverage.y);
	float receiving = smoothstep(1.48, 1.75, water_coverage.z);
	vec3 view_up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
	float depth_support = submerged_bed_support(SCREEN_UV, VERTEX, view_up, INV_PROJECTION_MATRIX);
	float distance_fade = 1.0 - smoothstep(85.0, 110.0, length(VERTEX));
	float opacity = film * footprint_opacity(offset) * contact_gain * pool_foam_tuning.x;
	ALBEDO = foam_tint.rgb * mix(vec3(1.0), crimson_water_effect_light, lighting_influence);
	ALPHA = clamp(opacity * bank * backing * receiving * depth_support * distance_fade * foam_tint.a, 0.0, 1.0);
}
