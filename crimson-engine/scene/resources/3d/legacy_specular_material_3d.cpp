/**************************************************************************/
/*  legacy_specular_material_3d.cpp                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "legacy_specular_material_3d.h"

#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

Mutex LegacySpecularMaterial3D::shader_mutex;
RID LegacySpecularMaterial3D::shaders[LegacySpecularMaterial3D::SHADER_VARIANT_COUNT];

RID LegacySpecularMaterial3D::_get_shared_shader() const {
	const bool projection_enabled = snow_projection.is_valid() && !mountain_snow_overlay_enabled;
	const bool projection_active = projection_enabled && snow_projection->get_coverage() > 0.0f;
	const bool snow_lighting = !mountain_snow_overlay_enabled && (snow_surface || projection_active);
	const bool rock_weather = pale_in_blizzard && !mountain_snow_overlay_enabled &&
			ProjectSettings::get_singleton()->has_setting(SNAME("shader_globals/crimson_blizzard_rock_paleness"));
	const int variant = (alpha_scissor_enabled ? SHADER_ALPHA_SCISSOR : 0) | (two_sided ? SHADER_TWO_SIDED : 0) |
			(mountain_snow_overlay_enabled ? SHADER_MOUNTAIN_SNOW_OVERLAY : 0) | (wind_enabled ? SHADER_WIND : 0) |
			(projection_enabled ? SHADER_SNOW_PROJECTION : 0) | (snow_lighting ? SHADER_SNOW_LIGHTING : 0) |
			(rock_weather ? SHADER_PALE_IN_BLIZZARD : 0);
	MutexLock lock(shader_mutex);
	RID &shader = shaders[variant];
	if (shader.is_null()) {
		String code = "shader_type spatial;\nrender_mode diffuse_lambert, specular_disabled";
		if (two_sided) {
			code += ", cull_disabled";
		}
		if (mountain_snow_overlay_enabled) {
			code += ", blend_mix, depth_draw_never";
		}
		code += ";\n";

		if (alpha_scissor_enabled) {
			code += "uniform float alpha_scissor_threshold = 0.5;\n";
		}
		code += mountain_snow_overlay_enabled ? "const bool snow_overlay = true;\n" : "const bool snow_overlay = false;\n";
		if (rock_weather) {
			code += "global uniform float crimson_blizzard_rock_paleness;\n";
		}

		if (snow_lighting) {
			code += R"(
uniform bool snow_surface = false;
uniform bool snow_mask_from_albedo_alpha = false;
varying float snow_fraction;
varying float base_snow_fraction;
varying vec3 snow_geometry_normal;
)";
		}
		if (projection_enabled && snow_lighting) {
			code += R"(
uniform vec3 snow_projection_direction = vec3(0.0, 1.0, 0.0);
uniform float snow_projection_coverage = 0.5;
uniform float snow_projection_slope_cosine = 0.34202014;
uniform float snow_projection_edge_softness = 0.1;
uniform float snow_projection_base_fade_metres = 0.0;
uniform sampler2D snow_projection_noise_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool snow_projection_has_noise_texture = false;
uniform float snow_projection_noise_repeat_metres = 8.0;
uniform float snow_projection_noise_strength = 0.25;
uniform vec4 snow_projection_albedo_color : source_color = vec4(1.0);
uniform sampler2D snow_projection_albedo_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float snow_projection_texture_repeat_metres = 24.0;
uniform sampler2D snow_projection_normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool snow_projection_has_normal_texture = false;
uniform float snow_projection_normal_strength = 0.65;
uniform sampler2D snow_projection_detail_normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool snow_projection_has_detail_normal_texture = false;
uniform float snow_projection_detail_repeat_metres = 3.0;
uniform float snow_projection_detail_normal_strength = 0.25;
uniform vec4 snow_projection_specular_color : source_color = vec4(1.0);
uniform float snow_projection_specular_strength = 0.12;
uniform float snow_projection_specular_exponent = 30.0;
uniform sampler2D snow_projection_gloss_texture : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
varying vec3 projected_snow_highlight;
varying vec3 snow_base_normal;
varying float projected_snow_fraction;
varying vec3 snow_projection_offset_world;
)";
		}
		if (wind_enabled) {
			// Wind materials remain valid in projects that do not declare a world wind.
			if (ProjectSettings::get_singleton()->has_setting(SNAME("shader_globals/crimson_vegetation_wind"))) {
				code += "global uniform vec2 crimson_vegetation_wind;\n";
			} else {
				code += "const vec2 crimson_vegetation_wind = vec2(0.0);\n";
			}
			code += vformat("const float wind_amplitude_limit = float(%s);\n", WIND_AMPLITUDE_LIMIT);
			code += R"(
uniform float wind_strength = 0.05;
uniform float wind_plant_height = 1.0;
uniform float wind_root_height = 0.0;
uniform float wind_speed = 1.0;
)";
		}

		code += R"(

uniform vec4 albedo_color : source_color = vec4(1.0);
uniform sampler2D albedo_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float albedo_desaturation = 0.0;
uniform bool vertex_color_use_as_albedo = false;

uniform bool normal_enabled = false;
uniform sampler2D normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float normal_scale = 1.0;

uniform vec3 uv1_scale = vec3(1.0);
uniform vec3 uv1_offset = vec3(0.0);
uniform bool uv1_triplanar = false;
uniform float uv1_triplanar_sharpness = 1.0;

uniform bool specular_enabled = true;
uniform vec4 specular_color : source_color = vec4(1.0);
uniform float specular_strength = 1.0;
uniform float specular_exponent = 30.0;
uniform sampler2D gloss_texture : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool gloss_from_normal_alpha = false;
uniform bool has_gloss_texture = false;
uniform sampler2D shininess_texture : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool has_shininess_texture = false;
uniform float shininess_texture_min = 4.0;
uniform float shininess_texture_max = 256.0;

uniform bool mountain_enabled = false;
uniform float mountain_snow_amount = 1.0;
uniform float mountain_rock_roughness = 0.83;
uniform sampler2D mountain_rock_roughness_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool has_mountain_rock_roughness_texture = false;
uniform vec4 mountain_snow_albedo_color : source_color = vec4(1.0);
uniform sampler2D mountain_snow_albedo_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float mountain_snow_repeat_metres = 2.8;
uniform sampler2D mountain_snow_normal_texture : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool has_mountain_snow_normal_texture = false;
uniform float mountain_snow_normal_scale = 0.65;
uniform float mountain_snow_roughness = 0.94;
uniform sampler2D mountain_snow_roughness_texture : filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool has_mountain_snow_roughness_texture = false;

uniform bool emission_enabled = false;
uniform vec4 emission_color : source_color = vec4(1.0);
uniform sampler2D emission_texture : source_color, hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float emission_energy = 1.0;

uniform bool foliage_soft_lighting_enabled = false;
uniform sampler2D foliage_soft_lighting_mask : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float foliage_soft_lighting_rolloff = 0.2;

uniform bool wet_waterline_enabled = false;
instance uniform float rock_waterline = 0.0;
uniform float wet_reach = 0.46;
uniform float wet_darkening = 0.73;
uniform vec4 wet_specular_color : source_color = vec4(0.737255, 0.780392, 0.792157, 1.0);
uniform float wet_specular_strength = 2.25;
uniform float wet_specular_exponent = 142.0;
uniform float wet_shininess_texture_min = 4.0;
uniform float wet_shininess_texture_max = 256.0;
uniform bool wet_use_mineral_mask = false;
uniform bool moss_enabled = false;

varying vec3 projection_position;
varying vec3 projection_normal;
varying float height_from_pivot;
varying vec3 dry_highlight;
varying vec3 wet_highlight;
varying vec2 exponents;
varying vec3 foliage_soft_mask;

struct SurfaceProjection {
	vec2 x;
	vec2 y;
	vec2 z;
	vec3 weights;
	vec3 facing;
};

vec3 axis_lengths(mat3 basis) {
	return max(vec3(length(basis[0]), length(basis[1]), length(basis[2])), vec3(0.0001));
}

void vertex() {
	mat3 basis = mat3(MODEL_MATRIX);
	vec3 object_scale = axis_lengths(basis);
	// Scale the object-space projection in metres and keep it attached to the
	// surface when world-space origin rebasing changes the mesh's translation.
	projection_position = VERTEX * object_scale;
	projection_normal = NORMAL / object_scale;
	vec3 offset_world = basis * VERTEX;
	height_from_pivot = offset_world.y;
)";
		if (projection_enabled && snow_lighting) {
			// The offset is measured from the mesh pivot, independent of translation.
			code += "\tsnow_projection_offset_world = offset_world;\n";
		}
		if (wind_enabled) {
			code += R"(
	float wind_velocity = length(crimson_vegetation_wind);
	float wind_height = (VERTEX.y - wind_root_height) / wind_plant_height;
	if (wind_velocity > 0.0001 && wind_height > 0.0 && wind_strength > 0.0 && abs(determinant(basis)) > 0.00000001) {
		vec2 downwind = crimson_vegetation_wind / wind_velocity;
		vec2 crosswind = vec2(-downwind.y, downwind.x);

		// A plant's phase follows its rotation and scale, even if stream
		// rebasing changes its position or a foliage batch is rebuilt.
		float phase = dot(basis[0] / object_scale.x, vec3(4.83, 2.36, 3.71))
				+ dot(object_scale, vec3(2.13, 4.41, 1.68));
		float time = TIME * wind_speed;
		float gust = 0.5 + 0.5 * sin(time * 0.73 + phase);
		float sway = 0.47 + 0.23 * sin(time * 1.52 + phase) + 0.25 * gust * gust;
		float flutter = 0.13 * sin(time * 2.71 + 1.91 * phase);
		// Strength is a fraction of plant height at 10 m/s.
		float amplitude = wind_strength * wind_plant_height * object_scale.y * min(wind_velocity * 0.1, wind_amplitude_limit);
		vec2 displacement = amplitude * (downwind * sway + crosswind * flutter);
		vec3 bend = inverse(basis) * vec3(displacement.x, 0.0, displacement.y);
		float mask = min(wind_height, 1.0);
		VERTEX += bend * mask * mask;

		// Transform the lighting basis with the derivative of the same bend.
		float slope = wind_height < 1.0 ? 2.0 * mask / wind_plant_height : 0.0;
		float bend_denominator = max(1.0 + bend.y * slope, 0.1);
		NORMAL.y -= dot(NORMAL, bend) * slope / bend_denominator;
		NORMAL = normalize(NORMAL);
		TANGENT += bend * TANGENT.y * slope;
		BINORMAL += bend * BINORMAL.y * slope;
	}
)";
		}
		code += R"(
}

SurfaceProjection triplanar_projection(vec3 position, vec3 local_normal, vec3 offset, float sharpness) {
	SurfaceProjection projection;
	projection.facing = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), local_normal));
	projection.x = vec2(-position.z * projection.facing.x, position.y) + offset.zy;
	projection.y = vec2(position.x * projection.facing.y, -position.z) + offset.xz;
	projection.z = vec2(position.x * projection.facing.z, position.y) + offset.xy;
	projection.weights = pow(max(abs(local_normal), vec3(0.0001)), vec3(sharpness));
	projection.weights /= dot(projection.weights, vec3(1.0));
	return projection;
}

SurfaceProjection surface_projection(vec2 base_uv, vec3 local_normal) {
	if (uv1_triplanar) {
		return triplanar_projection(projection_position * uv1_scale, local_normal, uv1_offset, uv1_triplanar_sharpness);
	}
	SurfaceProjection projection;
	projection.z = base_uv * uv1_scale.xy + uv1_offset.xy;
	return projection;
}

vec4 sample_triplanar(sampler2D map, SurfaceProjection projection) {
	vec4 z = texture(map, projection.z);
	return texture(map, projection.x) * projection.weights.x
			+ texture(map, projection.y) * projection.weights.y + z * projection.weights.z;
}

vec4 sample_surface(sampler2D map, SurfaceProjection projection) {
	if (uv1_triplanar) {
		return sample_triplanar(map, projection);
	}
	return texture(map, projection.z);
}

vec3 triplanar_relief(vec2 x, vec2 y, vec2 z, SurfaceProjection projection) {
	return vec3(0.0, x.y, -x.x * projection.facing.x) * projection.weights.x
			+ vec3(y.x * projection.facing.y, 0.0, -y.y) * projection.weights.y
			+ vec3(z.x * projection.facing.z, z.y, 0.0) * projection.weights.z;
}

)";
		if (projection_enabled && snow_lighting) {
			code += R"(
float snow_hash(vec2 position) {
	vec3 scrambled = fract(position.xyx * 0.1031);
	scrambled += dot(scrambled, scrambled.yzx + 33.33);
	return fract((scrambled.x + scrambled.y) * scrambled.z);
}

float snow_noise(vec2 position) {
	vec2 cell = floor(position);
	vec2 fraction = fract(position);
	vec2 weight = fraction * fraction * (3.0 - 2.0 * fraction);
	float lower = mix(snow_hash(cell), snow_hash(cell + vec2(1.0, 0.0)), weight.x);
	float upper = mix(snow_hash(cell + vec2(0.0, 1.0)), snow_hash(cell + vec2(1.0, 1.0)), weight.x);
	return mix(lower, upper, weight.y);
}

vec3 snow_map_gradient(vec2 packed_normal, float strength) {
	vec2 relief = packed_normal * 2.0 - 1.0;
	float z = sqrt(max(1.0 - dot(relief, relief), 0.0));
	return vec3(relief * strength, max(z, 0.01));
}
)";
		}
		code += R"(
void fragment() {
	vec3 local_normal = normalize(projection_normal);
	SurfaceProjection projection = surface_projection(UV, local_normal);
	bool combined_mountain = mountain_enabled && !snow_overlay;
	vec4 albedo_sample = sample_surface(albedo_texture, projection);
)";
		if (snow_lighting) {
			code += R"(
	base_snow_fraction = snow_surface ? (snow_mask_from_albedo_alpha ? clamp(albedo_sample.a, 0.0, 1.0) : 1.0) : 0.0;
	snow_fraction = base_snow_fraction;
)";
		}
		code += R"(
	if (vertex_color_use_as_albedo) {
		albedo_sample *= COLOR;
	}
)";
		if (mountain_snow_overlay_enabled) {
			if (alpha_scissor_enabled) {
				// A texture cutout stays a cutout while the snow mask remains
				// continuous. The transparent pass does not enter the depth or
				// shadow passes.
				code += "	if (albedo_sample.a * albedo_color.a < alpha_scissor_threshold) { discard; }\n";
			}
			code += "	ALPHA = clamp(COLOR.r, 0.0, 1.0);\n";
		} else if (alpha_scissor_enabled) {
			// Keep the atlas sample and UV projection identical in color and depth passes.
			code += R"(
	ALPHA = albedo_sample.a * albedo_color.a;
	ALPHA_SCISSOR_THRESHOLD = alpha_scissor_threshold;
)";
		}

		code += R"(
	vec3 texture_color = albedo_sample.rgb;
	float luminance = dot(texture_color, vec3(0.2126, 0.7152, 0.0722));
	vec3 albedo = mix(texture_color, vec3(luminance), albedo_desaturation);
	float moss = 0.0;
	if (moss_enabled) {
		moss = smoothstep(-0.16, 0.80, local_normal.y) * 0.83;
		vec3 moss_color = mix(vec3(0.020, 0.028, 0.009), vec3(0.105, 0.127, 0.031),
				smoothstep(0.035, 0.28, luminance));
		albedo = mix(albedo, moss_color, moss);
	}

	vec3 unperturbed_normal = NORMAL;
	float slope = 0.0;
	float normal_alpha = 1.0;
	if (normal_enabled || gloss_from_normal_alpha || (wet_waterline_enabled && wet_use_mineral_mask)) {
		vec4 detail_z = texture(normal_texture, projection.z);
		vec2 normal_z = detail_z.xy * 2.0 - 1.0;
		normal_alpha = detail_z.a;
		slope = length(normal_z);
		if (uv1_triplanar) {
			vec4 detail_x = texture(normal_texture, projection.x);
			vec4 detail_y = texture(normal_texture, projection.y);
			vec2 normal_x = detail_x.xy * 2.0 - 1.0;
			vec2 normal_y = detail_y.xy * 2.0 - 1.0;
			normal_alpha = dot(vec3(detail_x.a, detail_y.a, detail_z.a), projection.weights);
			vec3 orientation = mix(vec3(1.0), vec3(-1.0), lessThan(uv1_scale, vec3(0.0)));
			vec3 perturbation = triplanar_relief(normal_x, normal_y, normal_z, projection) * orientation;
			slope = length(perturbation);
			if (normal_enabled) {
				mat3 model_to_view = mat3(VIEW_MATRIX * MODEL_MATRIX);
				vec3 bumped = local_normal + normal_scale * perturbation;
				NORMAL = normalize(model_to_view * (bumped / axis_lengths(model_to_view)));
			}
		} else if (normal_enabled) {
			vec2 orientation = mix(vec2(1.0), vec2(-1.0), lessThan(uv1_scale.xy, vec2(0.0)));
)";
		if (projection_enabled) {
			code += R"(
			// Resolve the same mesh tangent-space normal before layering the
			// projected snow normal in view space.
			vec2 relief = normal_z * orientation;
			float z = sqrt(max(1.0 - dot(relief, relief), 0.0));
			vec3 mapped = TANGENT * relief.x + BINORMAL * relief.y + NORMAL * z;
			NORMAL = normalize(mix(NORMAL, mapped, normal_scale));
)";
		} else {
			code += R"(
			if (combined_mountain) {
				vec2 relief = normal_z * orientation;
				float z = sqrt(max(1.0 - dot(relief, relief), 0.0));
				vec3 mapped = TANGENT * relief.x + BINORMAL * relief.y + NORMAL * z;
				NORMAL = normalize(mix(NORMAL, mapped, normal_scale));
			} else {
				// The engine supplies the mesh tangent basis for UV normal maps.
				NORMAL_MAP = vec3(detail_z.rg * orientation + (1.0 - orientation) * 0.5, 1.0);
				NORMAL_MAP_DEPTH = normal_scale;
			}
)";
		}
		code += R"(
		}
	}

	float gloss = 1.0;
	if (gloss_from_normal_alpha) {
		gloss = normal_alpha;
	} else if (has_gloss_texture) {
		gloss = sample_surface(gloss_texture, projection).r;
	}
	exponents = vec2(specular_exponent, wet_specular_exponent);
	if (has_shininess_texture) {
		float shininess = sample_surface(shininess_texture, projection).r;
		exponents = mix(vec2(shininess_texture_min, wet_shininess_texture_min),
				vec2(shininess_texture_max, wet_shininess_texture_max), shininess);
	}

	float wetness = 0.0;
	float wet_gloss = gloss;
	if (wet_waterline_enabled) {
		float edge_variation = 0.0;
		if (wet_use_mineral_mask) {
			float smoothness = 1.0 - smoothstep(0.12, 0.58, slope);
			float mineral = mix(0.035, 0.29, smoothstep(0.055, 0.30, luminance))
					* mix(0.36, 1.0, smoothness);
			if (!has_gloss_texture && !gloss_from_normal_alpha) {
				wet_gloss = mineral;
			}
			edge_variation = (mineral - 0.125) * 0.30;
		}
		float contact_height = height_from_pivot - rock_waterline;
		wetness = 1.0 - smoothstep(0.02, wet_reach, contact_height + edge_variation);
		albedo *= mix(1.02, wet_darkening, wetness);
	}
	ALBEDO = albedo * albedo_color.rgb;
)";
		if (rock_weather) {
			code += R"(
	float rock_paleness = crimson_blizzard_rock_paleness;
)";
			if (snow_lighting) {
				code += "\trock_paleness *= 1.0 - base_snow_fraction;\n";
			}
			code += R"(
	if (rock_paleness > 0.0) {
		float rock_luminance = dot(ALBEDO, vec3(0.2126, 0.7152, 0.0722));
		vec3 paler_rock = mix(ALBEDO, vec3(rock_luminance), 0.55);
		float lift = (OUTPUT_IS_SRGB ? 0.28 : 0.09) * (1.0 - clamp(rock_luminance, 0.0, 1.0));
		ALBEDO = mix(ALBEDO, paler_rock + vec3(lift), rock_paleness);
	}
)";
		}
		code += R"(	ROUGHNESS = 1.0;
	if (combined_mountain) {
		float rock_roughness = has_mountain_rock_roughness_texture ?
				sample_surface(mountain_rock_roughness_texture, projection).g : mountain_rock_roughness;
		ROUGHNESS = rock_roughness;
)";
		if (!projection_enabled) {
			code += R"(
		float snow_cover = clamp(COLOR.r * mountain_snow_amount, 0.0, 1.0);
		SurfaceProjection snow = triplanar_projection(projection_position / mountain_snow_repeat_metres, local_normal, vec3(0.0), 5.0);
		vec3 snow_albedo = sample_triplanar(mountain_snow_albedo_texture, snow).rgb * mountain_snow_albedo_color.rgb;
		float snow_roughness = has_mountain_snow_roughness_texture ?
				sample_triplanar(mountain_snow_roughness_texture, snow).g : mountain_snow_roughness;
		ALBEDO = mix(ALBEDO, snow_albedo, snow_cover);
		ROUGHNESS = mix(rock_roughness, snow_roughness, snow_cover);

		vec3 snow_normal = normalize(unperturbed_normal);
		if (has_mountain_snow_normal_texture) {
			vec2 normal_x = texture(mountain_snow_normal_texture, snow.x).rg * 2.0 - 1.0;
			vec2 normal_y = texture(mountain_snow_normal_texture, snow.y).rg * 2.0 - 1.0;
			vec2 normal_z = texture(mountain_snow_normal_texture, snow.z).rg * 2.0 - 1.0;
			vec3 relief = triplanar_relief(normal_x, normal_y, normal_z, snow) * mountain_snow_normal_scale;
			mat3 model_to_view = mat3(VIEW_MATRIX * MODEL_MATRIX);
			snow_normal = normalize(model_to_view * ((local_normal + relief) / axis_lengths(model_to_view)));
		}
		NORMAL = normalize(mix(normalize(NORMAL), snow_normal, snow_cover));
)";
		}
		code += R"(

		// Convert a perceptual roughness width to the legacy Blinn-Phong lobe.
		float alpha = max(ROUGHNESS * ROUGHNESS, 0.0625);
		exponents.x = clamp(2.0 / (alpha * alpha) - 2.0, 1.0, 510.0);
		gloss *= min((exponents.x + 2.0) / 130.0, 1.0);
	}
	dry_highlight = specular_enabled ? specular_color.rgb * (specular_strength * gloss * (1.0 - wetness)) : vec3(0.0);
	wet_highlight = wet_specular_color.rgb * (wet_specular_strength * wet_gloss * wetness * (1.0 - 0.85 * moss));
)";
		if (snow_lighting) {
			code += R"(
	vec3 snow_material_color = ALBEDO;
	snow_geometry_normal = normalize(unperturbed_normal);
)";
			if (projection_enabled) {
				code += R"(
	projected_snow_highlight = vec3(0.0);
	snow_base_normal = normalize(NORMAL);
	vec3 direction = snow_projection_direction;
	vec3 axis = abs(direction.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
	vec3 tangent_world = normalize(cross(direction, axis));
	vec3 bitangent_world = cross(direction, tangent_world);
	vec2 coords = vec2(dot(tangent_world, snow_projection_offset_world), dot(bitangent_world, snow_projection_offset_world));
	vec2 noise_uv = coords / snow_projection_noise_repeat_metres;
	float noise_factor = snow_projection_has_noise_texture ? texture(snow_projection_noise_texture, noise_uv).r :
			mix(snow_noise(noise_uv), snow_noise(noise_uv * 2.07 + vec2(17.4, 12.6)), 0.33);
	vec3 surface_world_normal = normalize(mat3(INV_VIEW_MATRIX) * unperturbed_normal);
	vec3 base_world_normal = normalize(mat3(INV_VIEW_MATRIX) * snow_base_normal);
	// Let the rock normal map break up coverage along local cracks and ledges.
	float alignment = dot(base_world_normal, direction) * COLOR.a;
	float threshold = mix(1.0 + snow_projection_edge_softness, snow_projection_slope_cosine, snow_projection_coverage);
	float snow_margin = alignment - threshold - noise_factor * snow_projection_noise_strength;
	float edge = clamp(fwidth(snow_margin), snow_projection_edge_softness, 2.0 * snow_projection_edge_softness);
	// Prevent the normal map from depositing snow on the underside of the mesh.
	float exposure = smoothstep(0.0, 0.15, dot(surface_world_normal, direction));
	float projected_cover = snow_projection_coverage > 0.0 ? smoothstep(-edge, edge, snow_margin) * exposure : 0.0;
	if (snow_projection_base_fade_metres > 0.0) {
		float fade = snow_projection_base_fade_metres;
		projected_cover *= smoothstep(0.35 * fade, fade, projection_position.y);
	}
	projected_snow_fraction = projected_cover;
	vec2 coords_dx = dFdx(coords);
	vec2 coords_dy = dFdy(coords);
	if (projected_cover > 0.0) {
		float repeat_metres = snow_projection_texture_repeat_metres;
		vec2 uv = coords / repeat_metres;
		vec2 uv_dx = coords_dx / repeat_metres;
		vec2 uv_dy = coords_dy / repeat_metres;
		vec3 projected_color = textureGrad(snow_projection_albedo_texture, uv, uv_dx, uv_dy).rgb * snow_projection_albedo_color.rgb;
		float projected_gloss = textureGrad(snow_projection_gloss_texture, uv, uv_dx, uv_dy).r;
		ALBEDO = mix(ALBEDO, projected_color, projected_cover);

		vec2 relief = vec2(0.0);
		if (snow_projection_has_normal_texture) {
			vec3 mapped = snow_map_gradient(textureGrad(snow_projection_normal_texture, uv, uv_dx, uv_dy).rg, snow_projection_normal_strength);
			relief += mapped.xy / mapped.z;
		}
		if (snow_projection_has_detail_normal_texture) {
			float detail_repeat = snow_projection_detail_repeat_metres;
			vec3 detail = snow_map_gradient(textureGrad(snow_projection_detail_normal_texture, coords / detail_repeat,
					coords_dx / detail_repeat, coords_dy / detail_repeat).rg, snow_projection_detail_normal_strength);
			relief += detail.xy / detail.z;
		}
		vec3 snow_relief = tangent_world * relief.x + bitangent_world * relief.y;
		snow_relief -= base_world_normal * dot(snow_relief, base_world_normal);
		// The snow maps add detail without replacing the underlying rock relief.
		NORMAL = normalize(mat3(VIEW_MATRIX) * (base_world_normal + snow_relief * projected_cover));

		float snow_weight = projected_cover + base_snow_fraction * (1.0 - projected_cover);
		snow_material_color = mix(snow_material_color, projected_color, projected_cover / snow_weight);
		snow_fraction = snow_weight;
		dry_highlight *= 1.0 - projected_cover;
		wet_highlight *= 1.0 - projected_cover;
		projected_snow_highlight = specular_enabled ?
				snow_projection_specular_color.rgb * (snow_projection_specular_strength * projected_gloss * projected_cover) : vec3(0.0);
	}
)";
			}
			code += R"(
	SNOW_COVERAGE = snow_fraction;
	SNOW_DIFFUSE = snow_material_color;
	SNOW_SPECULAR = 0.0;
)";
		}
		code += R"(
	foliage_soft_mask = foliage_soft_lighting_enabled ? sample_surface(foliage_soft_lighting_mask, projection).rgb : vec3(0.0);
	EMISSION = emission_enabled ? sample_surface(emission_texture, projection).rgb * emission_color.rgb * emission_energy : vec3(0.0);
	SPECULAR = 0.0;
}

void light() {
	vec3 irradiance = LIGHT_COLOR * (ATTENUATION / PI);
	vec3 lighting_normal = NORMAL;
)";
		if (projection_enabled && snow_lighting) {
			code += R"(
	// Keep the base relief in direct lighting while the normal buffer takes
	// the layered snow detail.
	lighting_normal = normalize(snow_base_normal);
)";
		}
		code += R"(
	float normal_dot_light = dot(lighting_normal, LIGHT);
	vec3 diffuse = vec3(max(normal_dot_light, 0.0));
	if (foliage_soft_lighting_enabled && LIGHT_IS_DIRECTIONAL) {
		float wrapped = smoothstep(-foliage_soft_lighting_rolloff, 1.0, normal_dot_light);
		float front = smoothstep(0.0, 1.0, normal_dot_light);
		diffuse += foliage_soft_mask * max(wrapped - front, 0.0);
	}
	DIFFUSE_LIGHT += irradiance * diffuse;
	vec3 halfway = LIGHT + VIEW;
	halfway *= inversesqrt(max(dot(halfway, halfway), 0.000001));
	float aligned = clamp(dot(lighting_normal, halfway), 0.0, 1.0);
	float light_specular = LIGHT_IS_DIRECTIONAL ? SPECULAR_AMOUNT : SPECULAR_AMOUNT * 0.5;
	vec3 base_specular = irradiance * light_specular * (dry_highlight * pow(aligned, exponents.x)
			+ wet_highlight * pow(aligned, exponents.y));
)";
		if (snow_lighting) {
			code += R"(
	vec3 base_snow_specular = base_specular * base_snow_fraction;
	SPECULAR_LIGHT += base_specular - base_snow_specular;
	if (snow_fraction > 0.0) {
		float mapped_grazing = 1.0 - clamp(dot(lighting_normal, VIEW), 0.0, 1.0);
		float geometry_grazing = 1.0 - clamp(dot(snow_geometry_normal, VIEW), 0.0, 1.0);
		float rim = LIGHT_IS_DIRECTIONAL && specular_enabled ?
				mapped_grazing * mapped_grazing * geometry_grazing * geometry_grazing * geometry_grazing : 0.0;
		float base_rim_fraction = snow_fraction;
		vec3 projected_specular = vec3(0.0);
)";
			if (projection_enabled) {
				code += R"(
		base_rim_fraction -= projected_snow_fraction;
		// A directional light uses the snow rim in place of the broad
		// specular lobe. Local lights still respect the authored exponent.
		float projected_light = LIGHT_IS_DIRECTIONAL ? rim : light_specular * pow(aligned, snow_projection_specular_exponent);
		projected_specular = irradiance * projected_snow_highlight * projected_light;
)";
			}
			code += R"(
		vec3 rim_specular = irradiance * (0.3 * rim * base_rim_fraction);
		vec3 snow_specular = base_snow_specular + projected_specular + rim_specular;
		SNOW_SPECULAR += dot(snow_specular, vec3(0.2126, 0.7152, 0.0722)) / snow_fraction;
		if (!SNOW_COMPOSITE_ACTIVE) {
			SPECULAR_LIGHT += snow_specular;
		}
	}
)";
		} else {
			code += "\tSPECULAR_LIGHT += base_specular;\n";
		}
		code += R"(
}
)";
		RenderingServer *rendering_server = RenderingServer::get_singleton();
		shader = rendering_server->shader_create();
		rendering_server->shader_set_code(shader, code);
	}
	return shader;
}

void LegacySpecularMaterial3D::cleanup_shader() {
	MutexLock lock(shader_mutex);
	for (RID &shader : shaders) {
		if (shader.is_valid()) {
			RenderingServer::get_singleton()->free_rid(shader);
			shader = RID();
		}
	}
}

LegacySpecularMaterial3D::LegacySpecularMaterial3D() {
	_set_material(RenderingServer::get_singleton()->material_create());
	_update_shader();
}

void LegacySpecularMaterial3D::_update_shader() {
	RenderingServer::get_singleton()->material_set_shader(_get_material(), _get_shared_shader());
}

RID LegacySpecularMaterial3D::get_shader_rid() const {
	return _get_shared_shader();
}

void LegacySpecularMaterial3D::_set_parameter(const StringName &p_name, const Variant &p_value) {
	RenderingServer::get_singleton()->material_set_param(_get_material(), p_name, p_value);
}

void LegacySpecularMaterial3D::set_albedo_color(Color p_value) {
	albedo_color = p_value;
	_set_parameter(SNAME("albedo_color"), albedo_color);
	emit_changed();
}

void LegacySpecularMaterial3D::set_albedo_texture(const Ref<Texture2D> &p_texture) {
	albedo_texture = p_texture;
	_set_parameter(SNAME("albedo_texture"), p_texture.is_valid() ? Variant(p_texture->get_rid()) : Variant());
	emit_changed();
}

void LegacySpecularMaterial3D::set_albedo_desaturation(float p_value) {
	albedo_desaturation = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("albedo_desaturation"), albedo_desaturation);
	emit_changed();
}

void LegacySpecularMaterial3D::set_alpha_scissor_enabled(bool p_value) {
	if (alpha_scissor_enabled == p_value) {
		return;
	}
	alpha_scissor_enabled = p_value;
	_update_shader();
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_alpha_scissor_threshold(float p_value) {
	alpha_scissor_threshold = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("alpha_scissor_threshold"), alpha_scissor_threshold);
	emit_changed();
}

void LegacySpecularMaterial3D::set_two_sided(bool p_value) {
	if (two_sided == p_value) {
		return;
	}
	two_sided = p_value;
	_update_shader();
	emit_changed();
}

void LegacySpecularMaterial3D::set_vertex_color_use_as_albedo(bool p_value) {
	vertex_color_use_as_albedo = p_value;
	_set_parameter(SNAME("vertex_color_use_as_albedo"), vertex_color_use_as_albedo);
	emit_changed();
}

void LegacySpecularMaterial3D::set_normal_enabled(bool p_value) {
	normal_enabled = p_value;
	_set_parameter(SNAME("normal_enabled"), normal_enabled);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_normal_texture(const Ref<Texture2D> &p_texture) {
	normal_texture = p_texture;
	_set_parameter(SNAME("normal_texture"), p_texture.is_valid() ? Variant(p_texture->get_rid()) : Variant());
	emit_changed();
}

void LegacySpecularMaterial3D::set_normal_scale(float p_value) {
	normal_scale = MAX(p_value, 0.0f);
	_set_parameter(SNAME("normal_scale"), normal_scale);
	emit_changed();
}

void LegacySpecularMaterial3D::set_uv1_scale(Vector3 p_value) {
	uv1_scale = p_value;
	_set_parameter(SNAME("uv1_scale"), uv1_scale);
	emit_changed();
}

void LegacySpecularMaterial3D::set_uv1_offset(Vector3 p_value) {
	uv1_offset = p_value;
	_set_parameter(SNAME("uv1_offset"), uv1_offset);
	emit_changed();
}

void LegacySpecularMaterial3D::set_uv1_triplanar(bool p_value) {
	uv1_triplanar = p_value;
	_set_parameter(SNAME("uv1_triplanar"), uv1_triplanar);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_uv1_triplanar_sharpness(float p_value) {
	uv1_triplanar_sharpness = CLAMP(p_value, 0.0f, 20.0f);
	_set_parameter(SNAME("uv1_triplanar_sharpness"), uv1_triplanar_sharpness);
	emit_changed();
}

void LegacySpecularMaterial3D::set_specular_enabled(bool p_value) {
	specular_enabled = p_value;
	_set_parameter(SNAME("specular_enabled"), specular_enabled);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_specular_color(Color p_value) {
	specular_color = p_value;
	_set_parameter(SNAME("specular_color"), specular_color);
	emit_changed();
}

void LegacySpecularMaterial3D::set_specular_strength(float p_value) {
	specular_strength = MAX(p_value, 0.0f);
	_set_parameter(SNAME("specular_strength"), specular_strength);
	emit_changed();
}

void LegacySpecularMaterial3D::set_specular_exponent(float p_value) {
	specular_exponent = MAX(p_value, 1.0f);
	_set_parameter(SNAME("specular_exponent"), specular_exponent);
	emit_changed();
}

void LegacySpecularMaterial3D::set_gloss_texture(const Ref<Texture2D> &p_texture) {
	gloss_texture = p_texture;
	_set_parameter(SNAME("gloss_texture"), p_texture.is_valid() ? Variant(p_texture->get_rid()) : Variant());
	_set_parameter(SNAME("has_gloss_texture"), p_texture.is_valid());
	emit_changed();
}

void LegacySpecularMaterial3D::set_gloss_from_normal_alpha(bool p_value) {
	gloss_from_normal_alpha = p_value;
	_set_parameter(SNAME("gloss_from_normal_alpha"), gloss_from_normal_alpha);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_shininess_texture(const Ref<Texture2D> &p_texture) {
	shininess_texture = p_texture;
	_set_parameter(SNAME("shininess_texture"), p_texture.is_valid() ? Variant(p_texture->get_rid()) : Variant());
	_set_parameter(SNAME("has_shininess_texture"), p_texture.is_valid());
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_shininess_texture_min(float p_value) {
	shininess_texture_min = MAX(p_value, 1.0f);
	_set_parameter(SNAME("shininess_texture_min"), shininess_texture_min);
	emit_changed();
}

void LegacySpecularMaterial3D::set_shininess_texture_max(float p_value) {
	shininess_texture_max = MAX(p_value, 1.0f);
	_set_parameter(SNAME("shininess_texture_max"), shininess_texture_max);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_enabled(bool p_value) {
	mountain_enabled = p_value;
	_set_parameter(SNAME("mountain_enabled"), mountain_enabled);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_overlay_enabled(bool p_value) {
	if (mountain_snow_overlay_enabled == p_value) {
		return;
	}
	mountain_snow_overlay_enabled = p_value;
	_update_shader();
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_amount(float p_value) {
	mountain_snow_amount = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("mountain_snow_amount"), mountain_snow_amount);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_rock_roughness(float p_value) {
	mountain_rock_roughness = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("mountain_rock_roughness"), mountain_rock_roughness);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_rock_roughness_texture(const Ref<Texture2D> &p_value) {
	mountain_rock_roughness_texture = p_value;
	_set_parameter(SNAME("mountain_rock_roughness_texture"), mountain_rock_roughness_texture.is_valid() ? Variant(mountain_rock_roughness_texture->get_rid()) : Variant());
	_set_parameter(SNAME("has_mountain_rock_roughness_texture"), mountain_rock_roughness_texture.is_valid());
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_albedo_color(Color p_value) {
	mountain_snow_albedo_color = p_value;
	_set_parameter(SNAME("mountain_snow_albedo_color"), mountain_snow_albedo_color);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_albedo_texture(const Ref<Texture2D> &p_value) {
	mountain_snow_albedo_texture = p_value;
	_set_parameter(SNAME("mountain_snow_albedo_texture"), mountain_snow_albedo_texture.is_valid() ? Variant(mountain_snow_albedo_texture->get_rid()) : Variant());
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_repeat_metres(float p_value) {
	mountain_snow_repeat_metres = MAX(p_value, 0.1f);
	_set_parameter(SNAME("mountain_snow_repeat_metres"), mountain_snow_repeat_metres);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_normal_texture(const Ref<Texture2D> &p_value) {
	mountain_snow_normal_texture = p_value;
	_set_parameter(SNAME("mountain_snow_normal_texture"), mountain_snow_normal_texture.is_valid() ? Variant(mountain_snow_normal_texture->get_rid()) : Variant());
	_set_parameter(SNAME("has_mountain_snow_normal_texture"), mountain_snow_normal_texture.is_valid());
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_normal_scale(float p_value) {
	mountain_snow_normal_scale = CLAMP(p_value, 0.0f, 4.0f);
	_set_parameter(SNAME("mountain_snow_normal_scale"), mountain_snow_normal_scale);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_roughness(float p_value) {
	mountain_snow_roughness = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("mountain_snow_roughness"), mountain_snow_roughness);
	emit_changed();
}

void LegacySpecularMaterial3D::set_mountain_snow_roughness_texture(const Ref<Texture2D> &p_value) {
	mountain_snow_roughness_texture = p_value;
	_set_parameter(SNAME("mountain_snow_roughness_texture"), mountain_snow_roughness_texture.is_valid() ? Variant(mountain_snow_roughness_texture->get_rid()) : Variant());
	_set_parameter(SNAME("has_mountain_snow_roughness_texture"), mountain_snow_roughness_texture.is_valid());
	emit_changed();
}

void LegacySpecularMaterial3D::set_snow_projection(const Ref<SnowProjection> &p_value) {
	if (snow_projection == p_value) {
		return;
	}
	const Callable changed = callable_mp(this, &LegacySpecularMaterial3D::_snow_projection_changed);
	if (snow_projection.is_valid()) {
		snow_projection->disconnect(SNAME("changed"), changed);
	}
	snow_projection = p_value;
	if (snow_projection.is_valid()) {
		snow_projection->connect(SNAME("changed"), changed);
	}
	_snow_projection_changed();
}

void LegacySpecularMaterial3D::_snow_projection_changed() {
	_update_shader();
	const auto bind_texture = [this](const StringName &p_parameter, const Ref<Texture2D> &p_texture) {
		_set_parameter(p_parameter, p_texture.is_valid() ? Variant(p_texture->get_rid()) : Variant());
	};
	if (snow_projection.is_valid()) {
		const SnowProjection &projection = *snow_projection.ptr();
		_set_parameter(SNAME("snow_projection_direction"), projection.get_direction().normalized());
		_set_parameter(SNAME("snow_projection_coverage"), projection.get_coverage());
		_set_parameter(SNAME("snow_projection_slope_cosine"), Math::cos(Math::deg_to_rad(projection.get_maximum_slope_degrees())));
		_set_parameter(SNAME("snow_projection_edge_softness"), projection.get_edge_softness());
		_set_parameter(SNAME("snow_projection_base_fade_metres"), projection.get_base_fade_metres());
		bind_texture(SNAME("snow_projection_noise_texture"), projection.get_noise_texture());
		_set_parameter(SNAME("snow_projection_has_noise_texture"), projection.get_noise_texture().is_valid());
		_set_parameter(SNAME("snow_projection_noise_repeat_metres"), projection.get_noise_repeat_metres());
		_set_parameter(SNAME("snow_projection_noise_strength"), projection.get_noise_strength());
		_set_parameter(SNAME("snow_projection_albedo_color"), projection.get_albedo_color());
		bind_texture(SNAME("snow_projection_albedo_texture"), projection.get_albedo_texture());
		_set_parameter(SNAME("snow_projection_texture_repeat_metres"), projection.get_texture_repeat_metres());
		bind_texture(SNAME("snow_projection_normal_texture"), projection.get_normal_texture());
		_set_parameter(SNAME("snow_projection_has_normal_texture"), projection.get_normal_texture().is_valid());
		_set_parameter(SNAME("snow_projection_normal_strength"), projection.get_normal_strength());
		bind_texture(SNAME("snow_projection_detail_normal_texture"), projection.get_detail_normal_texture());
		_set_parameter(SNAME("snow_projection_has_detail_normal_texture"), projection.get_detail_normal_texture().is_valid());
		_set_parameter(SNAME("snow_projection_detail_repeat_metres"), projection.get_detail_repeat_metres());
		_set_parameter(SNAME("snow_projection_detail_normal_strength"), projection.get_detail_normal_strength());
		_set_parameter(SNAME("snow_projection_specular_color"), projection.get_specular_color());
		_set_parameter(SNAME("snow_projection_specular_strength"), projection.get_specular_strength());
		_set_parameter(SNAME("snow_projection_specular_exponent"), projection.get_specular_exponent());
		bind_texture(SNAME("snow_projection_gloss_texture"), projection.get_gloss_texture());
	} else {
		_set_parameter(SNAME("snow_projection_noise_texture"), Variant());
		_set_parameter(SNAME("snow_projection_albedo_texture"), Variant());
		_set_parameter(SNAME("snow_projection_normal_texture"), Variant());
		_set_parameter(SNAME("snow_projection_detail_normal_texture"), Variant());
		_set_parameter(SNAME("snow_projection_gloss_texture"), Variant());
	}
	emit_changed();
}

void LegacySpecularMaterial3D::set_snow_surface(bool p_value) {
	if (snow_surface == p_value) {
		return;
	}
	snow_surface = p_value;
	_update_shader();
	_set_parameter(SNAME("snow_surface"), snow_surface);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_snow_mask_from_albedo_alpha(bool p_value) {
	snow_mask_from_albedo_alpha = p_value;
	_set_parameter(SNAME("snow_mask_from_albedo_alpha"), snow_mask_from_albedo_alpha);
	emit_changed();
}

void LegacySpecularMaterial3D::set_pale_in_blizzard(bool p_enabled) {
	if (pale_in_blizzard == p_enabled) {
		return;
	}
	pale_in_blizzard = p_enabled;
	_update_shader();
	emit_changed();
}

void LegacySpecularMaterial3D::set_emission_enabled(bool p_value) {
	emission_enabled = p_value;
	_set_parameter(SNAME("emission_enabled"), emission_enabled);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_emission_color(Color p_value) {
	emission_color = p_value;
	_set_parameter(SNAME("emission_color"), emission_color);
	emit_changed();
}

void LegacySpecularMaterial3D::set_emission_texture(const Ref<Texture2D> &p_value) {
	emission_texture = p_value;
	_set_parameter(SNAME("emission_texture"), emission_texture.is_valid() ? Variant(emission_texture->get_rid()) : Variant());
	emit_changed();
}

void LegacySpecularMaterial3D::set_emission_energy(float p_value) {
	emission_energy = MAX(p_value, 0.0f);
	_set_parameter(SNAME("emission_energy"), emission_energy);
	emit_changed();
}

void LegacySpecularMaterial3D::set_foliage_soft_lighting_enabled(bool p_value) {
	foliage_soft_lighting_enabled = p_value;
	_set_parameter(SNAME("foliage_soft_lighting_enabled"), foliage_soft_lighting_enabled);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_foliage_soft_lighting_mask(const Ref<Texture2D> &p_texture) {
	foliage_soft_lighting_mask = p_texture;
	_set_parameter(SNAME("foliage_soft_lighting_mask"), p_texture.is_valid() ? Variant(p_texture->get_rid()) : Variant());
	emit_changed();
}

void LegacySpecularMaterial3D::set_foliage_soft_lighting_rolloff(float p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	foliage_soft_lighting_rolloff = CLAMP(p_value, 0.0f, 10.0f);
	_set_parameter(SNAME("foliage_soft_lighting_rolloff"), foliage_soft_lighting_rolloff);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wind_enabled(bool p_value) {
	if (wind_enabled == p_value) {
		return;
	}
	wind_enabled = p_value;
	_update_shader();
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_wind_strength(float p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	wind_strength = CLAMP(p_value, 0.0f, 0.25f);
	_set_parameter(SNAME("wind_strength"), wind_strength);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wind_plant_height(float p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	wind_plant_height = MAX(p_value, 0.01f);
	_set_parameter(SNAME("wind_plant_height"), wind_plant_height);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wind_root_height(float p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	wind_root_height = p_value;
	_set_parameter(SNAME("wind_root_height"), wind_root_height);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wind_speed(float p_value) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	wind_speed = CLAMP(p_value, 0.0f, 4.0f);
	_set_parameter(SNAME("wind_speed"), wind_speed);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_waterline_enabled(bool p_value) {
	wet_waterline_enabled = p_value;
	_set_parameter(SNAME("wet_waterline_enabled"), wet_waterline_enabled);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_reach(float p_value) {
	wet_reach = MAX(p_value, 0.0201f);
	_set_parameter(SNAME("wet_reach"), wet_reach);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_darkening(float p_value) {
	wet_darkening = CLAMP(p_value, 0.0f, 1.0f);
	_set_parameter(SNAME("wet_darkening"), wet_darkening);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_specular_color(Color p_value) {
	wet_specular_color = p_value;
	_set_parameter(SNAME("wet_specular_color"), wet_specular_color);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_specular_strength(float p_value) {
	wet_specular_strength = MAX(p_value, 0.0f);
	_set_parameter(SNAME("wet_specular_strength"), wet_specular_strength);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_specular_exponent(float p_value) {
	wet_specular_exponent = MAX(p_value, 1.0f);
	_set_parameter(SNAME("wet_specular_exponent"), wet_specular_exponent);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_shininess_texture_min(float p_value) {
	wet_shininess_texture_min = MAX(p_value, 1.0f);
	_set_parameter(SNAME("wet_shininess_texture_min"), wet_shininess_texture_min);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_shininess_texture_max(float p_value) {
	wet_shininess_texture_max = MAX(p_value, 1.0f);
	_set_parameter(SNAME("wet_shininess_texture_max"), wet_shininess_texture_max);
	emit_changed();
}

void LegacySpecularMaterial3D::set_wet_use_mineral_mask(bool p_value) {
	wet_use_mineral_mask = p_value;
	_set_parameter(SNAME("wet_use_mineral_mask"), wet_use_mineral_mask);
	notify_property_list_changed();
	emit_changed();
}

void LegacySpecularMaterial3D::set_moss_enabled(bool p_value) {
	moss_enabled = p_value;
	_set_parameter(SNAME("moss_enabled"), moss_enabled);
	emit_changed();
}

void LegacySpecularMaterial3D::_validate_property(PropertyInfo &p_property) const {
	// Keep hidden controls serialized so switching an effect off preserves its authored settings.
	if (!(p_property.usage & PROPERTY_USAGE_EDITOR)) {
		return;
	}

	const String &name = p_property.name;
	const bool uses_highlight_maps = specular_enabled || wet_waterline_enabled;
	bool visible = true;
	if (name == "alpha_scissor_threshold") {
		visible = alpha_scissor_enabled;
	} else if (name == "normal_texture") {
		visible = normal_enabled || (uses_highlight_maps && gloss_from_normal_alpha) || (wet_waterline_enabled && wet_use_mineral_mask);
	} else if (name == "normal_scale") {
		visible = normal_enabled || bool(get_meta(SNAME("crimson_terrain_normal_from_diffuse"), false)) ||
				bool(get_meta(SNAME("crimson_legacy_ground_texture"), false));
	} else if (name == "uv1_triplanar_sharpness") {
		visible = uv1_triplanar;
	} else if (name.begins_with("specular_") && name != "specular_enabled") {
		visible = specular_enabled;
	} else if (name == "gloss_texture") {
		visible = uses_highlight_maps && !gloss_from_normal_alpha;
	} else if (name == "gloss_from_normal_alpha" || name == "shininess_texture") {
		visible = uses_highlight_maps;
	} else if (name.begins_with("shininess_texture_")) {
		visible = specular_enabled && shininess_texture.is_valid();
	} else if (name.begins_with("mountain_rock_roughness")) {
		visible = mountain_enabled;
	} else if (name == "snow_mask_from_albedo_alpha") {
		visible = snow_surface;
	} else if (name.begins_with("emission_") && name != "emission_enabled") {
		visible = emission_enabled;
	} else if (name.begins_with("foliage_soft_lighting_") && name != "foliage_soft_lighting_enabled") {
		visible = foliage_soft_lighting_enabled;
	} else if (name.begins_with("wind_") && name != "wind_enabled") {
		visible = wind_enabled;
	} else if (name.begins_with("wet_shininess_texture_")) {
		visible = wet_waterline_enabled && shininess_texture.is_valid();
	} else if (name.begins_with("wet_") && name != "wet_waterline_enabled") {
		visible = wet_waterline_enabled;
	}

	if (!visible) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void LegacySpecularMaterial3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_albedo_color", "value"), &LegacySpecularMaterial3D::set_albedo_color);
	ClassDB::bind_method(D_METHOD("get_albedo_color"), &LegacySpecularMaterial3D::get_albedo_color);
	ClassDB::bind_method(D_METHOD("set_albedo_texture", "texture"), &LegacySpecularMaterial3D::set_albedo_texture);
	ClassDB::bind_method(D_METHOD("get_albedo_texture"), &LegacySpecularMaterial3D::get_albedo_texture);
	ClassDB::bind_method(D_METHOD("set_albedo_desaturation", "value"), &LegacySpecularMaterial3D::set_albedo_desaturation);
	ClassDB::bind_method(D_METHOD("get_albedo_desaturation"), &LegacySpecularMaterial3D::get_albedo_desaturation);

	ClassDB::bind_method(D_METHOD("set_alpha_scissor_enabled", "value"), &LegacySpecularMaterial3D::set_alpha_scissor_enabled);
	ClassDB::bind_method(D_METHOD("is_alpha_scissor_enabled"), &LegacySpecularMaterial3D::is_alpha_scissor_enabled);
	ClassDB::bind_method(D_METHOD("set_alpha_scissor_threshold", "value"), &LegacySpecularMaterial3D::set_alpha_scissor_threshold);
	ClassDB::bind_method(D_METHOD("get_alpha_scissor_threshold"), &LegacySpecularMaterial3D::get_alpha_scissor_threshold);
	ClassDB::bind_method(D_METHOD("set_two_sided", "value"), &LegacySpecularMaterial3D::set_two_sided);
	ClassDB::bind_method(D_METHOD("is_two_sided"), &LegacySpecularMaterial3D::is_two_sided);
	ClassDB::bind_method(D_METHOD("set_vertex_color_use_as_albedo", "value"), &LegacySpecularMaterial3D::set_vertex_color_use_as_albedo);
	ClassDB::bind_method(D_METHOD("is_vertex_color_used_as_albedo"), &LegacySpecularMaterial3D::is_vertex_color_used_as_albedo);

	ClassDB::bind_method(D_METHOD("set_normal_enabled", "value"), &LegacySpecularMaterial3D::set_normal_enabled);
	ClassDB::bind_method(D_METHOD("is_normal_enabled"), &LegacySpecularMaterial3D::is_normal_enabled);
	ClassDB::bind_method(D_METHOD("set_normal_texture", "texture"), &LegacySpecularMaterial3D::set_normal_texture);
	ClassDB::bind_method(D_METHOD("get_normal_texture"), &LegacySpecularMaterial3D::get_normal_texture);
	ClassDB::bind_method(D_METHOD("set_normal_scale", "value"), &LegacySpecularMaterial3D::set_normal_scale);
	ClassDB::bind_method(D_METHOD("get_normal_scale"), &LegacySpecularMaterial3D::get_normal_scale);

	ClassDB::bind_method(D_METHOD("set_uv1_scale", "value"), &LegacySpecularMaterial3D::set_uv1_scale);
	ClassDB::bind_method(D_METHOD("get_uv1_scale"), &LegacySpecularMaterial3D::get_uv1_scale);
	ClassDB::bind_method(D_METHOD("set_uv1_offset", "value"), &LegacySpecularMaterial3D::set_uv1_offset);
	ClassDB::bind_method(D_METHOD("get_uv1_offset"), &LegacySpecularMaterial3D::get_uv1_offset);
	ClassDB::bind_method(D_METHOD("set_uv1_triplanar", "value"), &LegacySpecularMaterial3D::set_uv1_triplanar);
	ClassDB::bind_method(D_METHOD("is_uv1_triplanar"), &LegacySpecularMaterial3D::is_uv1_triplanar);
	ClassDB::bind_method(D_METHOD("set_uv1_triplanar_sharpness", "value"), &LegacySpecularMaterial3D::set_uv1_triplanar_sharpness);
	ClassDB::bind_method(D_METHOD("get_uv1_triplanar_sharpness"), &LegacySpecularMaterial3D::get_uv1_triplanar_sharpness);

	ClassDB::bind_method(D_METHOD("set_specular_enabled", "value"), &LegacySpecularMaterial3D::set_specular_enabled);
	ClassDB::bind_method(D_METHOD("is_specular_enabled"), &LegacySpecularMaterial3D::is_specular_enabled);
	ClassDB::bind_method(D_METHOD("set_specular_color", "value"), &LegacySpecularMaterial3D::set_specular_color);
	ClassDB::bind_method(D_METHOD("get_specular_color"), &LegacySpecularMaterial3D::get_specular_color);
	ClassDB::bind_method(D_METHOD("set_specular_strength", "value"), &LegacySpecularMaterial3D::set_specular_strength);
	ClassDB::bind_method(D_METHOD("get_specular_strength"), &LegacySpecularMaterial3D::get_specular_strength);
	ClassDB::bind_method(D_METHOD("set_specular_exponent", "value"), &LegacySpecularMaterial3D::set_specular_exponent);
	ClassDB::bind_method(D_METHOD("get_specular_exponent"), &LegacySpecularMaterial3D::get_specular_exponent);
	ClassDB::bind_method(D_METHOD("set_gloss_texture", "texture"), &LegacySpecularMaterial3D::set_gloss_texture);
	ClassDB::bind_method(D_METHOD("get_gloss_texture"), &LegacySpecularMaterial3D::get_gloss_texture);
	ClassDB::bind_method(D_METHOD("set_gloss_from_normal_alpha", "value"), &LegacySpecularMaterial3D::set_gloss_from_normal_alpha);
	ClassDB::bind_method(D_METHOD("is_gloss_from_normal_alpha"), &LegacySpecularMaterial3D::is_gloss_from_normal_alpha);
	ClassDB::bind_method(D_METHOD("set_shininess_texture", "texture"), &LegacySpecularMaterial3D::set_shininess_texture);
	ClassDB::bind_method(D_METHOD("get_shininess_texture"), &LegacySpecularMaterial3D::get_shininess_texture);
	ClassDB::bind_method(D_METHOD("set_shininess_texture_min", "value"), &LegacySpecularMaterial3D::set_shininess_texture_min);
	ClassDB::bind_method(D_METHOD("get_shininess_texture_min"), &LegacySpecularMaterial3D::get_shininess_texture_min);
	ClassDB::bind_method(D_METHOD("set_shininess_texture_max", "value"), &LegacySpecularMaterial3D::set_shininess_texture_max);
	ClassDB::bind_method(D_METHOD("get_shininess_texture_max"), &LegacySpecularMaterial3D::get_shininess_texture_max);

	ClassDB::bind_method(D_METHOD("set_mountain_enabled", "value"), &LegacySpecularMaterial3D::set_mountain_enabled);
	ClassDB::bind_method(D_METHOD("is_mountain_enabled"), &LegacySpecularMaterial3D::is_mountain_enabled);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_overlay_enabled", "value"), &LegacySpecularMaterial3D::set_mountain_snow_overlay_enabled);
	ClassDB::bind_method(D_METHOD("is_mountain_snow_overlay_enabled"), &LegacySpecularMaterial3D::is_mountain_snow_overlay_enabled);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_amount", "value"), &LegacySpecularMaterial3D::set_mountain_snow_amount);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_amount"), &LegacySpecularMaterial3D::get_mountain_snow_amount);
	ClassDB::bind_method(D_METHOD("set_mountain_rock_roughness", "value"), &LegacySpecularMaterial3D::set_mountain_rock_roughness);
	ClassDB::bind_method(D_METHOD("get_mountain_rock_roughness"), &LegacySpecularMaterial3D::get_mountain_rock_roughness);
	ClassDB::bind_method(D_METHOD("set_mountain_rock_roughness_texture", "value"), &LegacySpecularMaterial3D::set_mountain_rock_roughness_texture);
	ClassDB::bind_method(D_METHOD("get_mountain_rock_roughness_texture"), &LegacySpecularMaterial3D::get_mountain_rock_roughness_texture);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_albedo_color", "value"), &LegacySpecularMaterial3D::set_mountain_snow_albedo_color);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_albedo_color"), &LegacySpecularMaterial3D::get_mountain_snow_albedo_color);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_albedo_texture", "value"), &LegacySpecularMaterial3D::set_mountain_snow_albedo_texture);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_albedo_texture"), &LegacySpecularMaterial3D::get_mountain_snow_albedo_texture);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_repeat_metres", "value"), &LegacySpecularMaterial3D::set_mountain_snow_repeat_metres);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_repeat_metres"), &LegacySpecularMaterial3D::get_mountain_snow_repeat_metres);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_normal_texture", "value"), &LegacySpecularMaterial3D::set_mountain_snow_normal_texture);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_normal_texture"), &LegacySpecularMaterial3D::get_mountain_snow_normal_texture);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_normal_scale", "value"), &LegacySpecularMaterial3D::set_mountain_snow_normal_scale);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_normal_scale"), &LegacySpecularMaterial3D::get_mountain_snow_normal_scale);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_roughness", "value"), &LegacySpecularMaterial3D::set_mountain_snow_roughness);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_roughness"), &LegacySpecularMaterial3D::get_mountain_snow_roughness);
	ClassDB::bind_method(D_METHOD("set_mountain_snow_roughness_texture", "value"), &LegacySpecularMaterial3D::set_mountain_snow_roughness_texture);
	ClassDB::bind_method(D_METHOD("get_mountain_snow_roughness_texture"), &LegacySpecularMaterial3D::get_mountain_snow_roughness_texture);

	ClassDB::bind_method(D_METHOD("set_snow_projection", "projection"), &LegacySpecularMaterial3D::set_snow_projection);
	ClassDB::bind_method(D_METHOD("get_snow_projection"), &LegacySpecularMaterial3D::get_snow_projection);
	ClassDB::bind_method(D_METHOD("set_snow_surface", "enabled"), &LegacySpecularMaterial3D::set_snow_surface);
	ClassDB::bind_method(D_METHOD("is_snow_surface"), &LegacySpecularMaterial3D::is_snow_surface);
	ClassDB::bind_method(D_METHOD("set_snow_mask_from_albedo_alpha", "enabled"), &LegacySpecularMaterial3D::set_snow_mask_from_albedo_alpha);
	ClassDB::bind_method(D_METHOD("is_snow_mask_from_albedo_alpha"), &LegacySpecularMaterial3D::is_snow_mask_from_albedo_alpha);
	ClassDB::bind_method(D_METHOD("set_pale_in_blizzard", "enabled"), &LegacySpecularMaterial3D::set_pale_in_blizzard);
	ClassDB::bind_method(D_METHOD("is_pale_in_blizzard"), &LegacySpecularMaterial3D::is_pale_in_blizzard);

	ClassDB::bind_method(D_METHOD("set_emission_enabled", "value"), &LegacySpecularMaterial3D::set_emission_enabled);
	ClassDB::bind_method(D_METHOD("is_emission_enabled"), &LegacySpecularMaterial3D::is_emission_enabled);
	ClassDB::bind_method(D_METHOD("set_emission_color", "value"), &LegacySpecularMaterial3D::set_emission_color);
	ClassDB::bind_method(D_METHOD("get_emission_color"), &LegacySpecularMaterial3D::get_emission_color);
	ClassDB::bind_method(D_METHOD("set_emission_texture", "value"), &LegacySpecularMaterial3D::set_emission_texture);
	ClassDB::bind_method(D_METHOD("get_emission_texture"), &LegacySpecularMaterial3D::get_emission_texture);
	ClassDB::bind_method(D_METHOD("set_emission_energy", "value"), &LegacySpecularMaterial3D::set_emission_energy);
	ClassDB::bind_method(D_METHOD("get_emission_energy"), &LegacySpecularMaterial3D::get_emission_energy);

	ClassDB::bind_method(D_METHOD("set_foliage_soft_lighting_enabled", "value"), &LegacySpecularMaterial3D::set_foliage_soft_lighting_enabled);
	ClassDB::bind_method(D_METHOD("is_foliage_soft_lighting_enabled"), &LegacySpecularMaterial3D::is_foliage_soft_lighting_enabled);
	ClassDB::bind_method(D_METHOD("set_foliage_soft_lighting_mask", "texture"), &LegacySpecularMaterial3D::set_foliage_soft_lighting_mask);
	ClassDB::bind_method(D_METHOD("get_foliage_soft_lighting_mask"), &LegacySpecularMaterial3D::get_foliage_soft_lighting_mask);
	ClassDB::bind_method(D_METHOD("set_foliage_soft_lighting_rolloff", "value"), &LegacySpecularMaterial3D::set_foliage_soft_lighting_rolloff);
	ClassDB::bind_method(D_METHOD("get_foliage_soft_lighting_rolloff"), &LegacySpecularMaterial3D::get_foliage_soft_lighting_rolloff);

	ClassDB::bind_method(D_METHOD("set_wind_enabled", "enabled"), &LegacySpecularMaterial3D::set_wind_enabled);
	ClassDB::bind_method(D_METHOD("is_wind_enabled"), &LegacySpecularMaterial3D::is_wind_enabled);
	ClassDB::bind_method(D_METHOD("set_wind_strength", "strength"), &LegacySpecularMaterial3D::set_wind_strength);
	ClassDB::bind_method(D_METHOD("get_wind_strength"), &LegacySpecularMaterial3D::get_wind_strength);
	ClassDB::bind_method(D_METHOD("set_wind_plant_height", "height"), &LegacySpecularMaterial3D::set_wind_plant_height);
	ClassDB::bind_method(D_METHOD("get_wind_plant_height"), &LegacySpecularMaterial3D::get_wind_plant_height);
	ClassDB::bind_method(D_METHOD("set_wind_root_height", "height"), &LegacySpecularMaterial3D::set_wind_root_height);
	ClassDB::bind_method(D_METHOD("get_wind_root_height"), &LegacySpecularMaterial3D::get_wind_root_height);
	ClassDB::bind_method(D_METHOD("set_wind_speed", "speed"), &LegacySpecularMaterial3D::set_wind_speed);
	ClassDB::bind_method(D_METHOD("get_wind_speed"), &LegacySpecularMaterial3D::get_wind_speed);
	ClassDB::bind_method(D_METHOD("get_wind_cull_margin"), &LegacySpecularMaterial3D::get_wind_cull_margin);

	ClassDB::bind_method(D_METHOD("set_wet_waterline_enabled", "value"), &LegacySpecularMaterial3D::set_wet_waterline_enabled);
	ClassDB::bind_method(D_METHOD("is_wet_waterline_enabled"), &LegacySpecularMaterial3D::is_wet_waterline_enabled);
	ClassDB::bind_method(D_METHOD("set_wet_reach", "value"), &LegacySpecularMaterial3D::set_wet_reach);
	ClassDB::bind_method(D_METHOD("get_wet_reach"), &LegacySpecularMaterial3D::get_wet_reach);
	ClassDB::bind_method(D_METHOD("set_wet_darkening", "value"), &LegacySpecularMaterial3D::set_wet_darkening);
	ClassDB::bind_method(D_METHOD("get_wet_darkening"), &LegacySpecularMaterial3D::get_wet_darkening);
	ClassDB::bind_method(D_METHOD("set_wet_specular_color", "value"), &LegacySpecularMaterial3D::set_wet_specular_color);
	ClassDB::bind_method(D_METHOD("get_wet_specular_color"), &LegacySpecularMaterial3D::get_wet_specular_color);
	ClassDB::bind_method(D_METHOD("set_wet_specular_strength", "value"), &LegacySpecularMaterial3D::set_wet_specular_strength);
	ClassDB::bind_method(D_METHOD("get_wet_specular_strength"), &LegacySpecularMaterial3D::get_wet_specular_strength);
	ClassDB::bind_method(D_METHOD("set_wet_specular_exponent", "value"), &LegacySpecularMaterial3D::set_wet_specular_exponent);
	ClassDB::bind_method(D_METHOD("get_wet_specular_exponent"), &LegacySpecularMaterial3D::get_wet_specular_exponent);
	ClassDB::bind_method(D_METHOD("set_wet_shininess_texture_min", "value"), &LegacySpecularMaterial3D::set_wet_shininess_texture_min);
	ClassDB::bind_method(D_METHOD("get_wet_shininess_texture_min"), &LegacySpecularMaterial3D::get_wet_shininess_texture_min);
	ClassDB::bind_method(D_METHOD("set_wet_shininess_texture_max", "value"), &LegacySpecularMaterial3D::set_wet_shininess_texture_max);
	ClassDB::bind_method(D_METHOD("get_wet_shininess_texture_max"), &LegacySpecularMaterial3D::get_wet_shininess_texture_max);
	ClassDB::bind_method(D_METHOD("set_wet_use_mineral_mask", "value"), &LegacySpecularMaterial3D::set_wet_use_mineral_mask);
	ClassDB::bind_method(D_METHOD("is_wet_use_mineral_mask"), &LegacySpecularMaterial3D::is_wet_use_mineral_mask);

	ClassDB::bind_method(D_METHOD("set_moss_enabled", "value"), &LegacySpecularMaterial3D::set_moss_enabled);
	ClassDB::bind_method(D_METHOD("is_moss_enabled"), &LegacySpecularMaterial3D::is_moss_enabled);

	ADD_GROUP("Albedo", "albedo_");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "albedo_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_albedo_color", "get_albedo_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "albedo_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_albedo_texture", "get_albedo_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "albedo_desaturation", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_albedo_desaturation", "get_albedo_desaturation");

	ADD_GROUP("Normal Map", "normal_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "normal_enabled"), "set_normal_enabled", "is_normal_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "normal_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_normal_texture", "get_normal_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "normal_scale", PROPERTY_HINT_RANGE, "0.0,2.0,0.01,or_greater"), "set_normal_scale", "get_normal_scale");

	ADD_GROUP("Specular", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "specular_enabled"), "set_specular_enabled", "is_specular_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "specular_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_specular_color", "get_specular_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,or_greater"), "set_specular_strength", "get_specular_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "specular_exponent", PROPERTY_HINT_RANGE, "1.0,256.0,0.1,or_greater"), "set_specular_exponent", "get_specular_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "gloss_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_gloss_texture", "get_gloss_texture");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "gloss_from_normal_alpha"), "set_gloss_from_normal_alpha", "is_gloss_from_normal_alpha");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "shininess_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_shininess_texture", "get_shininess_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shininess_texture_min", PROPERTY_HINT_RANGE, "1.0,256.0,0.1,or_greater"), "set_shininess_texture_min", "get_shininess_texture_min");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shininess_texture_max", PROPERTY_HINT_RANGE, "1.0,256.0,0.1,or_greater"), "set_shininess_texture_max", "get_shininess_texture_max");

	ADD_GROUP("Texture Mapping", "uv1_");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "uv1_scale"), "set_uv1_scale", "get_uv1_scale");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "uv1_offset"), "set_uv1_offset", "get_uv1_offset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "uv1_triplanar"), "set_uv1_triplanar", "is_uv1_triplanar");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "uv1_triplanar_sharpness", PROPERTY_HINT_RANGE, "0.0,20.0,0.01"), "set_uv1_triplanar_sharpness", "get_uv1_triplanar_sharpness");

	ADD_GROUP("Geometry", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "alpha_scissor_enabled"), "set_alpha_scissor_enabled", "is_alpha_scissor_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "alpha_scissor_threshold", PROPERTY_HINT_RANGE, "0.0,1.0,0.001"), "set_alpha_scissor_threshold", "get_alpha_scissor_threshold");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "two_sided"), "set_two_sided", "is_two_sided");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "vertex_color_use_as_albedo"), "set_vertex_color_use_as_albedo", "is_vertex_color_used_as_albedo");

	ADD_GROUP("Surface Effects", "");
	ADD_SUBGROUP("Snow", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "snow_projection", PROPERTY_HINT_RESOURCE_TYPE, SnowProjection::get_class_static()), "set_snow_projection", "get_snow_projection");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "snow_surface"), "set_snow_surface", "is_snow_surface");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "snow_mask_from_albedo_alpha"), "set_snow_mask_from_albedo_alpha", "is_snow_mask_from_albedo_alpha");

	ADD_SUBGROUP("Rock Weather", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "pale_in_blizzard"), "set_pale_in_blizzard", "is_pale_in_blizzard");

	ADD_SUBGROUP("Mountain Rock", "mountain_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mountain_enabled"), "set_mountain_enabled", "is_mountain_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "mountain_snow_overlay_enabled", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_overlay_enabled", "is_mountain_snow_overlay_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_snow_amount", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_amount", "get_mountain_snow_amount");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_rock_roughness", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_mountain_rock_roughness", "get_mountain_rock_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mountain_rock_roughness_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_mountain_rock_roughness_texture", "get_mountain_rock_roughness_texture");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "mountain_snow_albedo_color", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_albedo_color", "get_mountain_snow_albedo_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mountain_snow_albedo_texture", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_albedo_texture", "get_mountain_snow_albedo_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_snow_repeat_metres", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_repeat_metres", "get_mountain_snow_repeat_metres");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mountain_snow_normal_texture", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_normal_texture", "get_mountain_snow_normal_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_snow_normal_scale", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_normal_scale", "get_mountain_snow_normal_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_snow_roughness", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_roughness", "get_mountain_snow_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "mountain_snow_roughness_texture", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_mountain_snow_roughness_texture", "get_mountain_snow_roughness_texture");

	ADD_SUBGROUP("Emission", "emission_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "emission_enabled"), "set_emission_enabled", "is_emission_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "emission_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_emission_color", "get_emission_color");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "emission_texture", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_emission_texture", "get_emission_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "emission_energy", PROPERTY_HINT_RANGE, "0.0,16.0,0.01,or_greater"), "set_emission_energy", "get_emission_energy");

	ADD_SUBGROUP("Vegetation", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "foliage_soft_lighting_enabled"), "set_foliage_soft_lighting_enabled", "is_foliage_soft_lighting_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "foliage_soft_lighting_mask", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_foliage_soft_lighting_mask", "get_foliage_soft_lighting_mask");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "foliage_soft_lighting_rolloff", PROPERTY_HINT_RANGE, "0.0,10.0,0.01"), "set_foliage_soft_lighting_rolloff", "get_foliage_soft_lighting_rolloff");

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "wind_enabled"), "set_wind_enabled", "is_wind_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_strength", PROPERTY_HINT_RANGE, "0.0,0.25,0.001"), "set_wind_strength", "get_wind_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_plant_height", PROPERTY_HINT_RANGE, "0.01,50.0,0.01,or_greater,suffix:m"), "set_wind_plant_height", "get_wind_plant_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_root_height", PROPERTY_HINT_RANGE, "-50.0,50.0,0.01,or_less,or_greater,suffix:m"), "set_wind_root_height", "get_wind_root_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wind_speed", PROPERTY_HINT_RANGE, "0.0,4.0,0.01"), "set_wind_speed", "get_wind_speed");

	ADD_SUBGROUP("River Bank", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "wet_waterline_enabled"), "set_wet_waterline_enabled", "is_wet_waterline_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wet_reach", PROPERTY_HINT_RANGE, "0.02,2.0,0.01,or_greater"), "set_wet_reach", "get_wet_reach");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wet_darkening", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_wet_darkening", "get_wet_darkening");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "wet_specular_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_wet_specular_color", "get_wet_specular_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wet_specular_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,or_greater"), "set_wet_specular_strength", "get_wet_specular_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wet_specular_exponent", PROPERTY_HINT_RANGE, "1.0,256.0,0.1,or_greater"), "set_wet_specular_exponent", "get_wet_specular_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wet_shininess_texture_min", PROPERTY_HINT_RANGE, "1.0,256.0,0.1,or_greater"), "set_wet_shininess_texture_min", "get_wet_shininess_texture_min");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "wet_shininess_texture_max", PROPERTY_HINT_RANGE, "1.0,256.0,0.1,or_greater"), "set_wet_shininess_texture_max", "get_wet_shininess_texture_max");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "wet_use_mineral_mask"), "set_wet_use_mineral_mask", "is_wet_use_mineral_mask");

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "moss_enabled"), "set_moss_enabled", "is_moss_enabled");
}
