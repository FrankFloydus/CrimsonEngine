shader_type spatial;
render_mode unshaded, fog_disabled, blend_mix, depth_draw_never, cull_disabled;

uniform sampler3D cloud_field : repeat_enable, filter_linear;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec4 tint : source_color = vec4(0.5215687, 0.5215687, 0.5215687, 1.0);
uniform float soft_depth : hint_range(0.0, 5.0, 0.01) = 1.071429;
uniform float effect_opacity : hint_range(0.0, 2.0, 0.01) = 0.0;
uniform float camera_near = 0.05;

varying flat vec3 particle;


void vertex() {
	particle = INSTANCE_CUSTOM.xyz;
}


float surface_coverage(vec2 screen_uv, float particle_depth, mat4 inv_projection) {
	float depth = texture(scene_depth, screen_uv).r;
	if (depth <= 0.000001) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(screen_uv, depth) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(screen_uv * 2.0 - 1.0, depth);
#endif
	vec4 surface = inv_projection * vec4(ndc, 1.0);
	float surface_depth = -surface.z / max(surface.w, 0.00001);
	return clamp((surface_depth - particle_depth) / max(soft_depth, 0.00001), 0.0, 1.0);
}


void fragment() {
	float particle_depth = -VERTEX.z;
	float near_coverage = smoothstep(camera_near, camera_near + 0.45, particle_depth);
	float opacity = particle.x * effect_opacity * near_coverage * surface_coverage(SCREEN_UV, particle_depth, INV_PROJECTION_MATRIX);
	if (opacity < 0.002) {
		discard;
	}
	vec2 point = (UV - 0.5) * 2.0;
	vec2 outline = vec2(point.x * 0.94, point.y + 0.12 * point.x);
	float edge_distance = dot(outline, outline);
	float feather = 1.0 - smoothstep(0.15, 0.88, edge_distance);
	vec3 field_uv = vec3(point * vec2(0.37, 0.49) + particle.y * vec2(2.37, 4.79), particle.y * 5.13 + particle.z * 0.21);
	vec2 billows = texture(cloud_field, field_uv).rg;
	float folds = texture(cloud_field, field_uv * 1.71 + vec3(billows - 0.5, 0.37) * 0.34).g;
	float breaks = smoothstep(0.18, 0.72, billows.r * 0.60 + folds * 0.40);
	float haze = feather * breaks;
	ALBEDO = tint.rgb;
	// Original cloud data supplies the spatial field. This bounded response
	// follows the source mask's translucent range throughout each lifetime.
	ALPHA = opacity * tint.a * 0.59 * smoothstep(0.0, 0.74, haze);
}
