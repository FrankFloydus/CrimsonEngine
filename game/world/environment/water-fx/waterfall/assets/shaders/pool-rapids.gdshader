shader_type spatial;
render_mode unshaded, blend_mix, depth_draw_never, cull_back, shadows_disabled;

uniform sampler2D foam_fields : repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec2 footprint_meters = vec2(3.93, 5.44);
uniform vec2 tile_meters = vec2(5.82, 7.16);
uniform vec2 lane_center = vec2(0.115, -0.05);
uniform vec2 texture_offset = vec2(0.1016, 0.12);
uniform float scroll_period : hint_range(0.1, 12.0) = 6.6667;
uniform bool geometry_alpha = false;
uniform vec4 foam_color : source_color = vec4(0.85, 0.86, 0.82, 0.8);
uniform float lighting_influence : hint_range(0.0, 1.0) = 0.74901961;

global uniform vec3 crimson_water_effect_light;

varying vec2 lane_position;

void vertex() {
	lane_position = VERTEX.xz;
}

void fragment() {
	// Each runout sheet has its own repeat, masked footprint, and ordered
	// alpha blend. Positive local Z follows the saved downstream heading.
	vec2 uv = (lane_position - lane_center + footprint_meters * 0.5) / tile_meters + texture_offset;
	uv.y -= fract(TIME / scroll_period);
	vec3 fields = texture(foam_fields, uv).rgb;
	vec2 footprint = (lane_position - lane_center) / (footprint_meters * 0.5);
	float cross_stream = abs(footprint.x + 0.16 * sin(PI * footprint.y));
	float downstream = abs(footprint.y);
	float width = geometry_alpha ? 0.30 : 0.64;
	float vertex_coverage = (1.0 - smoothstep(width, 1.0, cross_stream)) *
			(1.0 - smoothstep(0.58, 1.0, downstream));
	float texture_coverage = clamp(0.085 + dot(fields, vec3(0.32, 0.025, 0.46)), 0.0, 1.0);
	float color_curve = smoothstep(0.12, 0.59, texture_coverage);
	if (geometry_alpha) {
		// The shortest highlight texture carries almost solid alpha.
		// The narrow authored lane determines its transparency.
		texture_coverage = 1.0;
		vertex_coverage *= 0.27;
	}

	float depth = textureLod(scene_depth, SCREEN_UV, 0.0).r;
	float bed_support = 1.0;
	if (depth > 0.0) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
		depth = depth * 2.0 - 1.0;
#endif
		vec4 bed = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
		vec3 view_up = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0));
		bed_support = smoothstep(0.015, 0.30, dot(VERTEX - bed.xyz / bed.w, view_up));
	}
	float mesh_edge = min(min(UV.x, 1.0 - UV.x), min(UV.y, 1.0 - UV.y));
	ALBEDO = foam_color.rgb * mix(0.47, 1.0, color_curve) *
			mix(vec3(1.0), crimson_water_effect_light, lighting_influence);
	ALPHA = foam_color.a * texture_coverage * vertex_coverage * bed_support * smoothstep(0.0, 0.08, mesh_edge);
}
