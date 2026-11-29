shader_type spatial;
render_mode unshaded, fog_disabled, blend_mix, depth_draw_never, cull_disabled;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform bool embers = false;
uniform float soft_depth = 1.4285714;
uniform float camera_near = 0.05;
uniform float tint = 0.90197;

varying flat vec3 particle;
varying flat float depth;

void vertex() {
	vec4 center = VIEW_MATRIX * MODEL_MATRIX[3];
	vec2 corner = UV * 2.0 - 1.0;
	float angle = INSTANCE_CUSTOM.z;
	mat2 roll = mat2(vec2(cos(angle), sin(angle)), vec2(-sin(angle), cos(angle)));
	POSITION = PROJECTION_MATRIX * (center + vec4(roll * corner * INSTANCE_CUSTOM.y, 0.0, 0.0));
	depth = -center.z;
	particle = vec3(INSTANCE_CUSTOM.x, INSTANCE_CUSTOM.w, INSTANCE_CUSTOM.y);
	if (particle.z <= 0.0 || depth <= camera_near) {
		POSITION = vec4(0.0, 0.0, 0.0, -1.0);
	}
}

float scene_fade(vec2 screen_uv, mat4 inverse_projection) {
	float scene_z = texture(scene_depth, screen_uv).r;
	if (scene_z <= 0.000001) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(screen_uv, scene_z) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(screen_uv * 2.0 - 1.0, scene_z);
#endif
	vec4 world_z = inverse_projection * vec4(ndc, 1.0);
	return clamp((-world_z.z / max(world_z.w, 0.00001) - depth) / max(soft_depth, 0.00001), 0.0, 1.0);
}

void fragment() {
	vec2 point = UV * 2.0 - 1.0;
	float age = particle.x;
	float grain = particle.y;
	float opacity;
	if (embers) {
		float variant = floor(grain * 13.0);
		float phase = variant * 2.399963;
		float radius = length(point * vec2(0.82, 1.12));
		float angle = atan(point.y, point.x);
		float shell = 1.0 - radius + 0.17 * cos(angle * 3.0 + phase) + 0.11 * sin(angle * 5.0 - phase);
		float dissolve_progress = fract(grain + age * mix(150.0, 200.0, grain) / 64.0);
		float dissolve = 0.25 + 0.47 * dissolve_progress;
		float edge = shell - dissolve;
		float aa = clamp(fwidth(edge), 0.015, 0.30);
		float chips = smoothstep(-aa * 0.52, aa * 0.80, edge);
		float heat = clamp(0.76 + 0.32 * shell - 0.57 * age + grain * 0.13, 0.0, 1.0);
		vec3 char = vec3(0.055, 0.012, 0.004);
		vec3 copper = vec3(0.69, 0.10, 0.014);
		vec3 yellow = vec3(1.00, 0.66, 0.15);
		ALBEDO = mix(mix(char, copper, smoothstep(0.24, 0.70, heat)), yellow,
				smoothstep(0.63, 0.93, heat) * smoothstep(0.0, 0.30, edge));
		opacity = chips * clamp(min(age / 0.05, (1.0 - age) / 0.50), 0.0, 1.0);
	} else {
		float shape = floor(grain * 4.0);
		float phase = shape * 2.399963;
		vec2 center = vec2(cos(phase), sin(phase)) * 0.09;
		vec2 flake = (point - center) * vec2(1.0, 1.20);
		float radius = length(flake);
		float edge = 0.57 - radius + 0.078 * cos(atan(flake.y, flake.x) * 3.0 + phase);
		float aa = clamp(fwidth(edge), 0.02, 0.35);
		float soft_shape = smoothstep(-aa, 0.10 + aa, edge) * mix(0.42, 1.0, 1.0 - smoothstep(0.04, 0.53, radius));
		ALBEDO = vec3(tint);
		opacity = 0.90 * soft_shape * clamp(min(age / 0.10, (1.0 - age) / 0.10), 0.0, 1.0);
	}
	ALPHA = opacity * scene_fade(SCREEN_UV, INV_PROJECTION_MATRIX);
}
