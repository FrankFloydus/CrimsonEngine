shader_type spatial;
render_mode cull_disabled, diffuse_lambert_wrap, specular_disabled;

#include "foliage_bend.gdshaderinc"

group_uniforms Surface;
uniform sampler2D foliage_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_disable;
uniform vec4 blade_tint : source_color = vec4(1.0);
uniform vec4 base_tint : source_color = vec4(0.72, 0.72, 0.64, 1.0);
uniform float desaturation : hint_range(0.0, 1.0, 0.01) = 0.12;
uniform float pigment_variation : hint_range(0.0, 0.4, 0.01) = 0.0;
uniform float alpha_cutoff : hint_range(0.05, 0.95, 0.01) = 0.40;
uniform float roughness : hint_range(0.0, 1.0, 0.01) = 0.92;
uniform float root_occlusion : hint_range(0.0, 1.0, 0.01) = 0.71;
uniform float up_normal_weight : hint_range(0.0, 1.0, 0.01) = 0.25;
uniform float light_through : hint_range(0.0, 0.5, 0.01) = 0.16;

group_uniforms Wind;
uniform float plant_height : hint_range(0.05, 30.0, 0.01) = 0.50;
uniform float wind_meters : hint_range(0.0, 0.04, 0.001) = 0.04;
uniform float wind_speed : hint_range(0.0, 3.0, 0.01) = 1.0;
uniform float origin_cell_size = 125.0;
group_uniforms;

varying float plant_height_ratio;
varying flat float clump_pigment;

void vertex() {
	plant_height_ratio = clamp(VERTEX.y / max(plant_height, 0.01), 0.0, 1.0);
	// Authored yaw and lean vary across plants. The orientation stays constant
	// when the streaming origin shifts, so the pigment cannot jump at cell edges.
	clump_pigment = 0.0;
	if (pigment_variation > 0.0) {
		vec3 heading = normalize(MODEL_MATRIX[0].xyz);
		clump_pigment = sin(dot(heading, vec3(17.311, 11.791, 23.145))) * pigment_variation;
	}
	vec2 wind = foliage_wind_in_mesh(MODEL_MATRIX, TIME * wind_speed, wind_meters, origin_cell_size);
	VERTEX.xz += wind * plant_height_ratio * plant_height_ratio;
	NORMAL = foliage_bent_normal(NORMAL, wind, plant_height_ratio, plant_height);
}

void fragment() {
	vec4 cutout = texture(foliage_texture, UV);
	ALPHA = cutout.a;
	ALPHA_SCISSOR_THRESHOLD = alpha_cutoff;

	float rooted = smoothstep(0.015, 0.58, plant_height_ratio);
	float mesh_tone = mix(0.92, 1.045, COLOR.r);
	float pigment = dot(cutout.rgb, vec3(0.2126, 0.7152, 0.0722));
	ALBEDO = mix(cutout.rgb, vec3(pigment), desaturation) * blade_tint.rgb *
			mix(base_tint.rgb, vec3(1.0), rooted) * mesh_tone;
	ALBEDO *= (1.0 + clump_pigment * 0.42) * (vec3(1.0) + clump_pigment * vec3(0.36, -0.11, -0.32));
	AO = mix(root_occlusion, 1.0, rooted);
	ROUGHNESS = roughness;

	// The renderer supplies a face-oriented normal for two-sided cards.
	// A modest world-up bias softens the line between intersecting ribbons.
	vec3 up = (VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz;
	NORMAL = normalize(mix(NORMAL, up, up_normal_weight));
	BACKLIGHT = vec3(0.82, 1.0, 0.58) * light_through * mix(0.40, 1.0, rooted);
}
