shader_type spatial;
render_mode diffuse_burley;

#include "foliage_bend.gdshaderinc"

uniform sampler2D bark_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec4 bark_tint : source_color = vec4(0.94, 0.91, 0.84, 1.0);
uniform float grain_depth : hint_range(0.0, 1.0, 0.01) = 0.28;
uniform float plant_height : hint_range(0.05, 30.0, 0.01) = 10.3;
uniform float wind_meters : hint_range(0.0, 0.04, 0.001) = 0.04;
uniform float wind_speed : hint_range(0.0, 3.0, 0.01) = 0.74;
uniform float origin_cell_size = 125.0;

varying float plant_height_ratio;

void vertex() {
	plant_height_ratio = clamp(VERTEX.y / max(plant_height, 0.01), 0.0, 1.0);
	vec2 wind = foliage_wind_in_mesh(MODEL_MATRIX, TIME * wind_speed, wind_meters, origin_cell_size);
	VERTEX.xz += wind * plant_height_ratio * plant_height_ratio;
	NORMAL = foliage_bent_normal(NORMAL, wind, plant_height_ratio, plant_height);
}

void fragment() {
	vec3 wood = texture(bark_texture, UV).rgb;
	float grain = dot(wood, vec3(0.2126, 0.7152, 0.0722));
	float phase = 8.0 * UV.x + 0.16 * sin(TAU * (0.31 * UV.y + 3.0 * UV.x));
	float vein = sin(TAU * phase);
	// The carved bark lobe fades as a grain approaches pixel width.
	float relief = vein * (1.0 - smoothstep(0.08, 0.42, fwidth(phase))) * grain_depth;
	NORMAL_MAP = normalize(vec3(relief, 0.03 * relief, 1.0)) * 0.5 + 0.5;

	float rooted = smoothstep(0.0, 0.13, plant_height_ratio);
	float tone = mix(0.87, 1.0, rooted) * mix(0.94, 1.04, COLOR.r);
	ALBEDO = wood * bark_tint.rgb * tone;
	AO = mix(0.79, 1.0, rooted);
	ROUGHNESS = mix(0.97, 0.82, smoothstep(0.04, 0.46, grain));
	SPECULAR = 0.21;
}
