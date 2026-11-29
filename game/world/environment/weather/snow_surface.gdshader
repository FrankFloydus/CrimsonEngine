shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_lambert;

#include "res://world/materials/diffuse_gloss.gdshaderinc"

// A translucent snow coating on the original surface. All distances are metres.
uniform sampler3D drift_field : repeat_enable, filter_linear;
uniform sampler2D rock_normal : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform bool has_rock_normal = false;
uniform float settled : hint_range(0.0, 1.0) = 0.0;
uniform vec3 origin_offset = vec3(0.0);
uniform float water_height = -1000000.0;

group_uniforms SnowDetail;
uniform sampler2D snow_albedo : source_color, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D snow_normal : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D specular_mask : hint_default_black, repeat_enable, filter_linear_mipmap_anisotropic;
uniform float repeats_per_metre : hint_range(0.05, 4.0, 0.01) = 0.5;
uniform float normal_strength : hint_range(0.0, 2.0, 0.01) = 0.55;
uniform float gloss_strength : hint_range(0.0, 1.0, 0.01) = 0.15;
uniform float gloss_exponent : hint_range(1.0, 100.0, 1.0) = 22.0;
group_uniforms Windpack;
uniform bool use_exposed_windpack = false;
uniform sampler2D packed_albedo : source_color, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D packed_normal : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D packed_specular : hint_default_black, repeat_enable, filter_linear_mipmap_anisotropic;
group_uniforms;

const vec3 SNOW_U = vec3(0.916, 0.0, 0.401);
const vec3 SNOW_V = vec3(-0.401, 0.0, 0.916);
varying vec3 authored;
varying vec3 world_normal;
varying float snow_gloss;
varying float snow_gloss_exponent;

struct SnowTile {
	vec3 albedo;
	vec2 normal_xy;
	float gloss;
};

SnowTile sample_snow_tile(sampler2D albedo_map, sampler2D normal_map, sampler2D gloss_map, vec2 uv, vec2 dx, vec2 dy) {
	return SnowTile(
			textureGrad(albedo_map, uv, dx, dy).rgb,
			textureGrad(normal_map, uv, dx, dy).rg * 2.0 - 1.0,
			textureGrad(gloss_map, uv, dx, dy).r);
}

void vertex() {
	authored = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz + origin_offset;
	world_normal = MODEL_NORMAL_MATRIX * NORMAL;
}

void fragment() {
	vec3 slope = normalize(world_normal);
	// Dry lee slopes retain snow. Steep, overhanging and submerged rock sheds it.
	float retention = smoothstep(0.38, 0.89, slope.y + dot(slope.xz, vec2(0.07, -0.025)));
	retention *= smoothstep(water_height + 0.12, water_height + 0.95, authored.y);
	float distance_m = length(VERTEX);
	if (retention < 0.005 || distance_m > 700.0) {
		discard;
	}

	vec2 axis = vec2(dot(authored, SNOW_U), dot(authored, SNOW_V));
	// Use the volume for where snow lies. The authored tiles supply the grain.
	vec3 broad = textureLod(drift_field, vec3(axis / vec2(83.0, 76.0), 0.23 + authored.y * 0.004), 0.0).rgb;
	float scoured = mix(broad.r, broad.b, 0.22) - 0.5;
	float coverage_variation = mix(0.40, 0.17, smoothstep(0.26, 0.76, settled));
	float depth = settled * retention + scoured * coverage_variation;
	float crust = smoothstep(0.16, 0.72, depth) * smoothstep(0.015, 0.18, settled);
	float opacity = crust * mix(0.60, 0.96, retention) * (1.0 - smoothstep(500.0, 700.0, distance_m));
	// Every map uses the same world projection on both sides of a terrain cell.
	vec2 warp = (broad.rg - 0.5) * 0.38;
	vec2 tile_uv = axis * repeats_per_metre + warp;
	vec2 tile_dx = dFdx(tile_uv);
	vec2 tile_dy = dFdy(tile_uv);
	vec2 packed_uv = axis * 0.42 + warp;
	vec2 packed_dx = dFdx(packed_uv);
	vec2 packed_dy = dFdy(packed_uv);
	if (opacity < 0.008) {
		discard;
	}

	SnowTile tile = sample_snow_tile(snow_albedo, snow_normal, specular_mask, tile_uv, tile_dx, tile_dy);
	snow_gloss_exponent = gloss_exponent;
	if (use_exposed_windpack) {
		float exposure = 1.0 - slope.y + dot(slope.xz, SNOW_U.xz) * 0.12 + (broad.g - 0.5) * 0.21;
		float packed_weight = smoothstep(0.10, 0.34, exposure);
		if (packed_weight > 0.001) {
			SnowTile packed_tile = sample_snow_tile(packed_albedo, packed_normal, packed_specular, packed_uv, packed_dx, packed_dy);
			tile = SnowTile(mix(tile.albedo, packed_tile.albedo, packed_weight),
					mix(tile.normal_xy, packed_tile.normal_xy, packed_weight),
					mix(tile.gloss, packed_tile.gloss, packed_weight));
			snow_gloss_exponent = mix(gloss_exponent, 30.0, packed_weight);
		}
	}
	ALBEDO = tile.albedo * mix(0.96, 1.03, broad.b);
	SPECULAR = 0.0;
	ROUGHNESS = 0.90;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	REFLECTION_WEIGHT = vec4(0.0, 0.0, 0.0, 1.0);
#endif
	ALPHA = opacity;
	vec3 geometric_normal = normalize(NORMAL);
	vec3 bed_normal = geometric_normal;

	// Preserve the relief of the authored ridge texture under a shallow coating.
	if (has_rock_normal) {
		vec2 detail_xy = texture(rock_normal, UV).rg * 2.0 - 1.0;
		float detail_z = sqrt(max(0.0, 1.0 - dot(detail_xy, detail_xy)));
		vec3 rock_detail = TANGENT * detail_xy.x + BINORMAL * detail_xy.y + geometric_normal * detail_z;
		bed_normal = normalize(mix(geometric_normal, rock_detail, mix(0.82, 0.27, crust)));
	}

	// Convert the OpenGL normal map into a surface gradient. Terrain meshes
	// do not need mesh tangents for this world-projected texture.
	vec2 snow_xy = tile.normal_xy;
	float snow_z = sqrt(max(0.0625, 1.0 - dot(snow_xy, snow_xy)));
	vec3 snow_gradient = mat3(VIEW_MATRIX) * (SNOW_U * snow_xy.x - SNOW_V * snow_xy.y) / snow_z;
	snow_gradient -= bed_normal * dot(bed_normal, snow_gradient);
	NORMAL = normalize(bed_normal + snow_gradient * normal_strength * mix(0.48, 1.0, crust));
	snow_gloss = tile.gloss * gloss_strength;
}

void light() {
	vec3 irradiance = LIGHT_COLOR * (ATTENUATION / PI);
	float facing = smoothstep(0.0, 0.24, dot(NORMAL, LIGHT));
	diffuse_gloss_light(NORMAL, LIGHT, VIEW, irradiance, vec3(snow_gloss * facing),
			snow_gloss_exponent, DIFFUSE_LIGHT, SPECULAR_LIGHT);
}
