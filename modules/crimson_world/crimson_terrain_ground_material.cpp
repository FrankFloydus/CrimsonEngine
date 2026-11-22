/**************************************************************************/
/*  crimson_terrain_ground_material.cpp                                  */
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
#include "crimson_terrain_ground_material.h"

#include "crimson_ground_albedo.gen.h"

#include "core/io/image.h"
#include "scene/resources/image_texture.h"
#include "servers/rendering/rendering_server.h"

#include <cstring>

namespace {
constexpr int PAINT_SLOTS = 4;
constexpr real_t DISABLED_MAP = -1.0;
constexpr int SURFACE_SLOTS = 6;

constexpr const char *SURFACE_NAMES[SURFACE_SLOTS] = {
	"paint_base", "paint_layer_1", "paint_layer_2", "paint_layer_3", "auto_rock", "auto_mud"
};

constexpr const char *GROUND_SHADER_HEADER = R"(
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform sampler2D soil_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 soil_color_gain = vec3(1.0);
uniform bool paint_base_enabled = false;
uniform vec3 paint_layers_enabled = vec3(0.0);
uniform sampler2D fine_paint_mask : filter_linear, repeat_disable;
uniform bool fine_paint_enabled = false;
uniform vec4 fine_paint_uv = vec4(1.0, 1.0, 0.0, 0.0);

uniform bool terrain_auto_enabled = false;
uniform bool auto_rock_enabled = false;
uniform bool auto_mud_enabled = false;
uniform vec2 terrain_slope_angles = vec2(28.0, 44.0);
uniform float terrain_shore_height = 2.0;
uniform float terrain_water_level = 0.0;
uniform bool terrain_water_enabled = false;
)";

constexpr const char *GROUND_SHADER_BODY = R"(
varying vec3 authored_normal;
varying float authored_height;

const vec3 LUMINANCE = vec3(0.2126, 0.7152, 0.0722);

struct Projection {
	vec3 position;
	vec3 dx;
	vec3 dy;
	vec3 weights;
	vec3 direction;
};

struct Surface {
	vec3 albedo;
	vec3 world_normal;
	vec3 orm;
	float specular;
	float fallback_relief;
	float ao_light_affect;
};

void vertex() {
	authored_normal = NORMAL;
	authored_height = VERTEX.y;
}

float ground_hash(vec2 point) {
	vec3 value = fract(vec3(point.x, point.y, point.x) * vec3(0.1031, 0.1030, 0.0973));
	value += dot(value, value.yzx + 33.33);
	return fract((value.x + value.y) * value.z);
}

float ground_noise(vec2 point) {
	vec2 origin = floor(point);
	vec2 blend = fract(point);
	blend = blend * blend * (3.0 - 2.0 * blend);
	return mix(
		mix(ground_hash(origin), ground_hash(origin + vec2(1.0, 0.0)), blend.x),
		mix(ground_hash(origin + vec2(0.0, 1.0)), ground_hash(origin + vec2(1.0)), blend.x),
		blend.y);
}

vec3 sample_color(sampler2D albedo, vec2 position, vec2 dx, vec2 dy, vec3 tint, bool enabled) {
	if (enabled) {
		return textureGrad(albedo, position, dx, dy).rgb * tint;
	}
	return tint;
}

vec3 sample_normal(sampler2D normal_texture, vec2 position, vec2 dx, vec2 dy, float strength, bool enabled) {
	if (enabled) {
		vec2 detail = textureGrad(normal_texture, position, dx, dy).xy * 2.0 - 1.0;
		float height = sqrt(max(0.0, 1.0 - dot(detail, detail)));
		return normalize(vec3(detail * strength, max(0.001, height)));
	}
	return vec3(0.0, 0.0, 1.0);
}

#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
float read_map_channel(vec4 value, float channel) {
	if (channel >= 4.0) {
		return dot(value.rgb, vec3(1.0 / 3.0));
	}
	return value[int(channel)];
}

vec3 sample_surface_maps(sampler2D ao, sampler2D roughness, sampler2D metallic,
		vec2 pos, vec2 dx, vec2 dy, vec3 channels) {
	vec3 values = vec3(1.0);
	if (channels.x >= 0.0) {
		values.x = read_map_channel(textureGrad(ao, pos, dx, dy), channels.x);
	}
	if (channels.y >= 0.0) {
		values.y = read_map_channel(textureGrad(roughness, pos, dx, dy), channels.y);
	}
	if (channels.z >= 0.0) {
		values.z = read_map_channel(textureGrad(metallic, pos, dx, dy), channels.z);
	}
	return values;
}
#endif

void add_surface(inout Surface result, Projection projection, vec3 geometry_normal, float weight,
		sampler2D albedo_texture, sampler2D normal_texture, vec3 tint,
		vec3 uv_scale, vec3 uv_offset, vec4 properties, vec3 texture_flags
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		, sampler2D ao_texture, sampler2D roughness_texture, sampler2D metallic_texture, vec4 maps
#endif
		) {
	if (weight <= 0.0) {
		return;
	}

	vec3 pos = projection.position * uv_scale + uv_offset;
	vec3 dx = projection.dx * uv_scale;
	vec3 dy = projection.dy * uv_scale;
	bool has_albedo = texture_flags.x > 0.5;
	bool has_normal = texture_flags.y > 0.5;
	vec3 surface_color = vec3(0.0);
	vec3 perturbation = vec3(0.0);
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	vec3 surface_maps = vec3(0.0);
#else
	vec3 surface_maps = vec3(1.0);
#endif

	// Reorient tangent-space detail into each axis projection before blending.
	// Keeping the geometric normal separate makes flat normal maps neutral on every slope.
	if (projection.weights.x > 0.001) {
		vec2 uv = vec2(-projection.direction.x, 1.0);
		surface_color += sample_color(albedo_texture, pos.zy * uv, dx.zy * uv, dy.zy * uv, tint, has_albedo) * projection.weights.x;
		vec3 detail = sample_normal(normal_texture, pos.zy * uv, dx.zy * uv, dy.zy * uv, properties.w, has_normal);
		perturbation += vec3(0.0, -detail.y, -detail.x * projection.direction.x) * projection.weights.x;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		surface_maps += sample_surface_maps(ao_texture, roughness_texture, metallic_texture, pos.zy * uv, dx.zy * uv, dy.zy * uv, maps.xyz) * projection.weights.x;
#endif
	}
	if (projection.weights.y > 0.001) {
		vec2 uv = vec2(1.0, projection.direction.y);
		surface_color += sample_color(albedo_texture, pos.xz * uv, dx.xz * uv, dy.xz * uv, tint, has_albedo) * projection.weights.y;
		vec3 detail = sample_normal(normal_texture, pos.xz * uv, dx.xz * uv, dy.xz * uv, properties.w, has_normal);
		perturbation += vec3(detail.x, 0.0, -detail.y * projection.direction.y) * projection.weights.y;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		surface_maps += sample_surface_maps(ao_texture, roughness_texture, metallic_texture, pos.xz * uv, dx.xz * uv, dy.xz * uv, maps.xyz) * projection.weights.y;
#endif
	}
	if (projection.weights.z > 0.001) {
		vec2 uv = vec2(projection.direction.z, 1.0);
		surface_color += sample_color(albedo_texture, pos.xy * uv, dx.xy * uv, dy.xy * uv, tint, has_albedo) * projection.weights.z;
		vec3 detail = sample_normal(normal_texture, pos.xy * uv, dx.xy * uv, dy.xy * uv, properties.w, has_normal);
		perturbation += vec3(detail.x * projection.direction.z, -detail.y, 0.0) * projection.weights.z;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		surface_maps += sample_surface_maps(ao_texture, roughness_texture, metallic_texture, pos.xy * uv, dx.xy * uv, dy.xy * uv, maps.xyz) * projection.weights.z;
#endif
	}

	perturbation -= dot(geometry_normal, perturbation) * geometry_normal;
	result.albedo += surface_color * weight;
	result.world_normal += normalize(geometry_normal + perturbation) * weight;
	result.orm += vec3(1.0, properties.x, properties.y) * surface_maps * weight;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
	result.ao_light_affect += maps.w * weight;
#endif
	result.specular += properties.z * weight;
	if (texture_flags.z > 0.5) {
		result.fallback_relief += dot(surface_color, LUMINANCE) * weight;
	}
}

void fragment() {
	vec3 manual = fine_paint_enabled ? texture(fine_paint_mask, UV * fine_paint_uv.xy + fine_paint_uv.zw).rgb : COLOR.rgb * (1.0 - COLOR.a);
	manual = clamp(manual, vec3(0.0), vec3(1.0)) * paint_layers_enabled;
	float manual_sum = dot(manual, vec3(1.0));
	manual /= max(manual_sum, 1.0);
	float base_weight = max(0.0, 1.0 - manual_sum);

	vec3 geometry_normal = normalize(authored_normal);
	float rock_weight = 0.0;
	float mud_weight = 0.0;
	if (terrain_auto_enabled && base_weight > 0.0) {
		float slope = degrees(acos(clamp(geometry_normal.y, 0.0, 1.0)));
		if (auto_rock_enabled) {
			rock_weight = terrain_slope_angles.y > terrain_slope_angles.x
					? smoothstep(terrain_slope_angles.x, terrain_slope_angles.y, slope)
					: step(terrain_slope_angles.x, slope);
		}
		if (auto_mud_enabled && terrain_water_enabled && terrain_shore_height > 0.0) {
			float water_delta = authored_height - terrain_water_level;
			float below_shore = smoothstep(-terrain_shore_height * 2.0, -terrain_shore_height, water_delta);
			float above_shore = 1.0 - smoothstep(terrain_shore_height * 0.25, terrain_shore_height, water_delta);
			mud_weight = below_shore * above_shore * (1.0 - rock_weight);
		}
		rock_weight *= base_weight;
		mud_weight *= base_weight;
		base_weight -= rock_weight + mud_weight;
	}

	// The mesh UV is the authored X/Z position in metres, including on distant tiles.
	// The projection remains fixed across cell seams and origin shifts.
	vec2 warp = vec2(ground_noise(UV * 0.2 + vec2(13.7, 2.1)), ground_noise(UV * 0.2 + vec2(43.9, 25.3))) - 0.5;
	vec3 position = vec3(UV.x + warp.x * 2.875, authored_height, UV.y + warp.y * 2.875);
	vec3 axis_weights = pow(abs(geometry_normal), vec3(4.0));
	axis_weights /= max(0.0001, dot(axis_weights, vec3(1.0)));
	vec3 direction = sign(geometry_normal + vec3(0.000001));
	Projection projection = Projection(position, dFdx(position), dFdy(position), axis_weights, direction);
	Surface result = Surface(vec3(0.0), vec3(0.0), vec3(0.0), 0.0, 0.0, 0.0);

	if (paint_base_enabled) {
		add_surface(result, projection, geometry_normal, base_weight, paint_base_albedo, paint_base_normal, paint_base_tint.rgb, paint_base_uv_scale, paint_base_uv_offset, paint_base_surface, paint_base_flags TERRAIN_PBR_paint_base);
	} else {
		vec3 gain = OUTPUT_IS_SRGB ? pow(soil_color_gain, vec3(0.455)) : soil_color_gain;
		add_surface(result, projection, geometry_normal, base_weight, soil_albedo, soil_albedo, gain, vec3(0.4), vec3(0.0), vec4(0.92, 0.0, 0.24, 1.0), vec3(1.0, 0.0, 1.0) TERRAIN_PBR_FALLBACK);
	}
	add_surface(result, projection, geometry_normal, manual.x, paint_layer_1_albedo, paint_layer_1_normal, paint_layer_1_tint.rgb, paint_layer_1_uv_scale, paint_layer_1_uv_offset, paint_layer_1_surface, paint_layer_1_flags TERRAIN_PBR_paint_layer_1);
	add_surface(result, projection, geometry_normal, manual.y, paint_layer_2_albedo, paint_layer_2_normal, paint_layer_2_tint.rgb, paint_layer_2_uv_scale, paint_layer_2_uv_offset, paint_layer_2_surface, paint_layer_2_flags TERRAIN_PBR_paint_layer_2);
	add_surface(result, projection, geometry_normal, manual.z, paint_layer_3_albedo, paint_layer_3_normal, paint_layer_3_tint.rgb, paint_layer_3_uv_scale, paint_layer_3_uv_offset, paint_layer_3_surface, paint_layer_3_flags TERRAIN_PBR_paint_layer_3);
	add_surface(result, projection, geometry_normal, rock_weight, auto_rock_albedo, auto_rock_normal, auto_rock_tint.rgb, auto_rock_uv_scale, auto_rock_uv_offset, auto_rock_surface, auto_rock_flags TERRAIN_PBR_auto_rock);
	add_surface(result, projection, geometry_normal, mud_weight, auto_mud_albedo, auto_mud_normal, auto_mud_tint.rgb, auto_mud_uv_scale, auto_mud_uv_offset, auto_mud_surface, auto_mud_flags TERRAIN_PBR_auto_mud);

	ALBEDO = result.albedo;
	AO = result.orm.x;
	AO_LIGHT_AFFECT = result.ao_light_affect;
	ROUGHNESS = result.orm.y;
	METALLIC = result.orm.z;
	SPECULAR = result.specular;
	vec3 out_normal = normalize(mat3(VIEW_MATRIX) * MODEL_NORMAL_MATRIX * result.world_normal);

	// Preserve the built-in and migrated texture-only relief around the authored normal layers.
	float footprint = max(length(dFdx(UV)), length(dFdy(UV)));
	float relief = result.fallback_relief * 0.005;
	vec3 dx = dFdx(VERTEX);
	vec3 dy = dFdy(VERTEX);
	vec3 tangent_x = cross(dy, out_normal);
	vec3 tangent_y = cross(out_normal, dx);
	float determinant = dot(dx, tangent_x);
	vec3 gradient = dFdx(relief) * tangent_x + dFdy(relief) * tangent_y;
	if (abs(determinant) > 0.000001) {
		float relief_weight = 1.0 - smoothstep(0.038, 0.18, footprint);
		out_normal = normalize(abs(determinant) * out_normal - sign(determinant) * gradient * relief_weight);
	}
	NORMAL = out_normal;
}
)";

struct TerrainMaterialInput {
	Ref<Texture2D> albedo;
	Ref<Texture2D> normal;
	Color tint = Color(1, 1, 1);
	Vector3 uv_scale = Vector3(0.4, 0.4, 0.4);
	Vector3 uv_offset;
	Vector4 surface = Vector4(0.92, 0.0, 0.24, 1.0);
	bool automatic_relief = false;
	Ref<Texture2D> ao;
	Ref<Texture2D> roughness;
	Ref<Texture2D> metallic;
	Vector3 map_channels = Vector3(DISABLED_MAP, DISABLED_MAP, DISABLED_MAP);
	real_t ao_light_affect = 0.0;
};

StringName surface_parameter(int p_slot, const char *p_suffix) {
	return StringName(String(SURFACE_NAMES[p_slot]) + p_suffix);
}

String ground_shader_code() {
	String code = GROUND_SHADER_HEADER;
	code += R"(
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
#define TERRAIN_PBR_FALLBACK , soil_albedo, soil_albedo, soil_albedo, vec4(-1.0, -1.0, -1.0, 0.0)
#else
#define TERRAIN_PBR_FALLBACK
#endif
)";
	for (const char *name : SURFACE_NAMES) {
		const String prefix = name;
		code += "uniform sampler2D " + prefix + "_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform sampler2D " + prefix + "_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform vec4 " + prefix + "_tint : source_color = vec4(1.0);\n";
		code += "uniform vec3 " + prefix + "_uv_scale = vec3(0.4);\n";
		code += "uniform vec3 " + prefix + "_uv_offset = vec3(0.0);\n";
		code += "uniform vec4 " + prefix + "_surface = vec4(0.92, 0.0, 0.24, 1.0);\n";
		code += "uniform vec3 " + prefix + "_flags = vec3(1.0, 0.0, 1.0);\n";
		code += "#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS\n";
		code += "uniform sampler2D " + prefix + "_ao : filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform sampler2D " + prefix + "_roughness : filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform sampler2D " + prefix + "_metallic : filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform vec4 " + prefix + "_maps = vec4(-1.0, -1.0, -1.0, 0.0);\n";
		code += "#define TERRAIN_PBR_" + prefix + " , " + prefix + "_ao, " + prefix + "_roughness, " + prefix + "_metallic, " + prefix + "_maps\n";
		code += "#else\n#define TERRAIN_PBR_" + prefix + "\n#endif\n";
	}
	code += GROUND_SHADER_BODY;
	return code;
}

void bind_surface(const Ref<ShaderMaterial> &p_material, int p_slot, const TerrainMaterialInput &p_inputs) {
	p_material->set_shader_parameter(surface_parameter(p_slot, "_albedo"), p_inputs.albedo.is_valid() ? Variant(p_inputs.albedo) : Variant());
	p_material->set_shader_parameter(surface_parameter(p_slot, "_normal"), p_inputs.normal.is_valid() ? Variant(p_inputs.normal) : Variant());
	p_material->set_shader_parameter(surface_parameter(p_slot, "_tint"), p_inputs.tint);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_uv_scale"), p_inputs.uv_scale);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_uv_offset"), p_inputs.uv_offset);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_surface"), p_inputs.surface);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_flags"), Vector3(p_inputs.albedo.is_valid(), p_inputs.normal.is_valid(), p_inputs.automatic_relief));
	if (RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus") {
		p_material->set_shader_parameter(surface_parameter(p_slot, "_ao"), p_inputs.ao.is_valid() ? Variant(p_inputs.ao) : Variant());
		p_material->set_shader_parameter(surface_parameter(p_slot, "_roughness"), p_inputs.roughness.is_valid() ? Variant(p_inputs.roughness) : Variant());
		p_material->set_shader_parameter(surface_parameter(p_slot, "_metallic"), p_inputs.metallic.is_valid() ? Variant(p_inputs.metallic) : Variant());
		p_material->set_shader_parameter(surface_parameter(p_slot, "_maps"), Vector4(p_inputs.map_channels.x, p_inputs.map_channels.y, p_inputs.map_channels.z, p_inputs.ao_light_affect));
	}
}

bool is_albedo_uniform(const StringName &p_name) {
	return p_name == SNAME("terrain_albedo") || p_name == SNAME("albedo_texture") || p_name == SNAME("texture_albedo");
}

StringName get_shader_albedo_uniform(const Ref<ShaderMaterial> &p_material) {
	const Ref<Shader> shader = p_material->get_shader();
	if (shader.is_null() || shader->get_mode() != Shader::MODE_SPATIAL) {
		return StringName();
	}
	List<PropertyInfo> uniforms;
	shader->get_shader_uniform_list(&uniforms);
	StringName albedo;
	for (const PropertyInfo &uniform : uniforms) {
		if (uniform.type == Variant::OBJECT && is_albedo_uniform(uniform.name)) {
			if (uniform.name == SNAME("terrain_albedo")) {
				return uniform.name;
			}
			albedo = uniform.name;
		}
	}
	List<StringName> default_textures;
	shader->get_default_texture_parameter_list(&default_textures);
	for (const StringName &parameter : default_textures) {
		if (is_albedo_uniform(parameter)) {
			return parameter;
		}
	}
	return albedo;
}

Ref<Texture2D> get_shader_texture(const Ref<ShaderMaterial> &p_material, const StringName &p_name) {
	Ref<Texture2D> texture = p_material->get_shader_parameter(p_name);
	if (texture.is_null()) {
		texture = p_material->get_shader()->get_default_texture_parameter(p_name);
	}
	return texture;
}

Variant get_shader_value(const Ref<ShaderMaterial> &p_material, const StringName &p_name) {
	Variant value = p_material->get_shader_parameter(p_name);
	if (value.get_type() == Variant::NIL) {
		value = RenderingServer::get_singleton()->shader_get_parameter_default(p_material->get_shader()->get_rid(), p_name);
	}
	return value;
}

void read_shader_scalar(const Ref<ShaderMaterial> &p_material, const StringName &p_name, real_t &r_value) {
	const Variant value = get_shader_value(p_material, p_name);
	if (value.is_num()) {
		r_value = value;
	}
}

void read_standard_maps(const Ref<BaseMaterial3D> &p_material, TerrainMaterialInput &r_inputs) {
	const Ref<Texture2D> orm = p_material->get_texture(BaseMaterial3D::TEXTURE_ORM);
	if (orm.is_valid()) {
		r_inputs.ao = orm;
		r_inputs.roughness = orm;
		r_inputs.metallic = orm;
		r_inputs.map_channels = Vector3(0, 1, 2);
		r_inputs.surface.x = 1.0;
		r_inputs.surface.y = 1.0;
	} else {
		if (p_material->get_feature(BaseMaterial3D::FEATURE_AMBIENT_OCCLUSION)) {
			r_inputs.ao = p_material->get_texture(BaseMaterial3D::TEXTURE_AMBIENT_OCCLUSION);
			if (r_inputs.ao.is_valid()) {
				r_inputs.map_channels.x = p_material->get_ao_texture_channel();
			}
		}
		r_inputs.roughness = p_material->get_texture(BaseMaterial3D::TEXTURE_ROUGHNESS);
		if (r_inputs.roughness.is_valid()) {
			r_inputs.map_channels.y = p_material->get_roughness_texture_channel();
		}
		r_inputs.metallic = p_material->get_texture(BaseMaterial3D::TEXTURE_METALLIC);
		if (r_inputs.metallic.is_valid()) {
			r_inputs.map_channels.z = p_material->get_metallic_texture_channel();
		}
	}
	r_inputs.ao_light_affect = p_material->get_ao_light_affect();
}

real_t get_shader_map_channel(const Ref<ShaderMaterial> &p_material, const Ref<Texture2D> &p_texture, const StringName &p_channel) {
	if (p_texture.is_null()) {
		return DISABLED_MAP;
	}
	real_t channel = 0.0;
	read_shader_scalar(p_material, p_channel, channel);
	return CLAMP(Math::round(channel), real_t(0.0), real_t(4.0));
}

TerrainMaterialInput read_material(const Ref<Material> &p_material) {
	TerrainMaterialInput result;
	const Ref<BaseMaterial3D> standard = p_material;
	if (standard.is_valid()) {
		result.albedo = standard->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
		result.tint = standard->get_albedo();
		result.uv_scale *= standard->get_uv1_scale();
		result.uv_offset = standard->get_uv1_offset();
		if (standard->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING)) {
			result.normal = standard->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
		}
		result.surface = Vector4(standard->get_roughness(), standard->get_metallic(), standard->get_specular(), standard->get_normal_scale());
		result.automatic_relief = result.normal.is_null() && standard->has_meta(SNAME("crimson_legacy_ground_texture"));
		read_standard_maps(standard, result);
		return result;
	}

	const Ref<ShaderMaterial> shader_material = p_material;
	if (shader_material.is_null()) {
		return result;
	}
	result.albedo = get_shader_texture(shader_material, get_shader_albedo_uniform(shader_material));
	result.normal = get_shader_texture(shader_material, SNAME("terrain_normal"));
	if (result.normal.is_null()) {
		result.normal = get_shader_texture(shader_material, SNAME("normal_texture"));
	}
	if (result.normal.is_null()) {
		result.normal = get_shader_texture(shader_material, SNAME("texture_normal"));
	}
	const Variant tint = get_shader_value(shader_material, SNAME("terrain_color"));
	if (tint.get_type() == Variant::COLOR) {
		result.tint = tint;
	} else if (tint.get_type() == Variant::VECTOR4) {
		const Vector4 color = tint;
		result.tint = Color(color.x, color.y, color.z, color.w);
	}
	const Variant scale = get_shader_value(shader_material, SNAME("terrain_uv_scale"));
	if (scale.get_type() == Variant::VECTOR2) {
		const Vector2 uv = scale;
		result.uv_scale = Vector3(uv.x, uv.y, uv.y);
	} else if (scale.get_type() == Variant::VECTOR3) {
		result.uv_scale = scale;
	}
	const Variant offset = get_shader_value(shader_material, SNAME("terrain_uv_offset"));
	if (offset.get_type() == Variant::VECTOR2) {
		const Vector2 uv = offset;
		result.uv_offset = Vector3(uv.x, uv.y, uv.y);
	} else if (offset.get_type() == Variant::VECTOR3) {
		result.uv_offset = offset;
	}
	read_shader_scalar(shader_material, SNAME("terrain_roughness"), result.surface.x);
	read_shader_scalar(shader_material, SNAME("terrain_metallic"), result.surface.y);
	read_shader_scalar(shader_material, SNAME("terrain_specular"), result.surface.z);
	read_shader_scalar(shader_material, SNAME("terrain_normal_strength"), result.surface.w);
	read_shader_scalar(shader_material, SNAME("terrain_ao_light_affect"), result.ao_light_affect);
	result.ao = get_shader_texture(shader_material, SNAME("terrain_ao_texture"));
	result.roughness = get_shader_texture(shader_material, SNAME("terrain_roughness_texture"));
	result.metallic = get_shader_texture(shader_material, SNAME("terrain_metallic_texture"));
	result.map_channels = Vector3(
			get_shader_map_channel(shader_material, result.ao, SNAME("terrain_ao_channel")),
			get_shader_map_channel(shader_material, result.roughness, SNAME("terrain_roughness_channel")),
			get_shader_map_channel(shader_material, result.metallic, SNAME("terrain_metallic_channel")));
	return result;
}

void bind_paint_enabled(const Ref<ShaderMaterial> &p_material, const bool *p_enabled) {
	p_material->set_shader_parameter(SNAME("paint_base_enabled"), p_enabled[0]);
	p_material->set_shader_parameter(SNAME("paint_layers_enabled"), Vector3(p_enabled[1], p_enabled[2], p_enabled[3]));
}

Ref<ImageTexture> load_ground_albedo() {
	PackedByteArray png;
	ERR_FAIL_COND_V(png.resize(sizeof(crimson_ground_albedo_png)) != OK, Ref<ImageTexture>());
	std::memcpy(png.ptrw(), crimson_ground_albedo_png, png.size());

	Ref<Image> image;
	image.instantiate();
	ERR_FAIL_COND_V(image->load_png_from_buffer(png) != OK, Ref<ImageTexture>());
	ERR_FAIL_COND_V(image->generate_mipmaps() != OK, Ref<ImageTexture>());
	return ImageTexture::create_from_image(image);
}
} // namespace

Ref<ShaderMaterial> create_crimson_terrain_ground_material() {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(ground_shader_code());

	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_name("Crimson Ground");
	material->set_shader(shader);

	material->set_shader_parameter(SNAME("soil_albedo"), load_ground_albedo());
	return material;
}

void update_crimson_terrain_ground_material(const Ref<ShaderMaterial> &p_material) {
	if (p_material.is_null() || p_material->get_name() != "Crimson Ground") {
		return;
	}
	const Ref<Shader> shader = p_material->get_shader();
	if (shader.is_null()) {
		return;
	}
	const String code = shader->get_code();
	if (code.contains("uniform bool fine_paint_enabled") || !code.contains("uniform vec3 soil_color_gain")) {
		return;
	}
	if (!code.contains("uniform sampler2D soil_normal : hint_normal")) {
		shader->set_code(ground_shader_code());
		return;
	}

	const Ref<ImageTexture> albedo = load_ground_albedo();
	ERR_FAIL_COND(albedo.is_null());
	const StringName gain_uniform = SNAME("soil_color_gain");
	const Variant saved_gain = p_material->get_shader_parameter(gain_uniform);
	shader->set_code(ground_shader_code());
	p_material->set_shader_parameter(SNAME("soil_albedo"), albedo);
	p_material->set_shader_parameter(SNAME("soil_normal"), Variant());
	if (saved_gain.get_type() == Variant::VECTOR3) {
		const Vector3 gain = saved_gain;
		if (gain.is_equal_approx(Vector3(0.15, 0.18, 0.15)) || gain.is_equal_approx(Vector3(0.185, 0.185, 0.185))) {
			p_material->set_shader_parameter(gain_uniform, Variant());
		}
	}
}

void set_crimson_terrain_ground_paint_palette(const Ref<ShaderMaterial> &p_material, const TypedArray<Texture2D> &p_textures) {
	ERR_FAIL_COND(p_material.is_null());
	bool enabled[PAINT_SLOTS] = {};
	for (int slot = 0; slot < PAINT_SLOTS; ++slot) {
		TerrainMaterialInput inputs;
		inputs.albedo = slot < p_textures.size() ? Ref<Texture2D>(p_textures[slot]) : Ref<Texture2D>();
		inputs.automatic_relief = true;
		enabled[slot] = inputs.albedo.is_valid();
		bind_surface(p_material, slot, inputs);
	}
	bind_paint_enabled(p_material, enabled);
}

void set_crimson_terrain_ground_materials(const Ref<ShaderMaterial> &p_material, const TypedArray<Material> &p_materials) {
	ERR_FAIL_COND(p_material.is_null());
	bool enabled[PAINT_SLOTS] = {};
	for (int slot = 0; slot < PAINT_SLOTS; ++slot) {
		const Ref<Material> material = slot < p_materials.size() ? Ref<Material>(p_materials[slot]) : Ref<Material>();
		enabled[slot] = is_crimson_terrain_material_supported(material);
		bind_surface(p_material, slot, enabled[slot] ? read_material(material) : TerrainMaterialInput());
	}
	bind_paint_enabled(p_material, enabled);
}

void set_crimson_terrain_ground_auto(const Ref<ShaderMaterial> &p_material, bool p_enabled,
		const Ref<Material> &p_rock, const Ref<Material> &p_mud, Vector2 p_slope_degrees,
		real_t p_shore_height, real_t p_water_level, bool p_water_enabled) {
	ERR_FAIL_COND(p_material.is_null());
	p_material->set_shader_parameter(SNAME("terrain_auto_enabled"), p_enabled);
	p_material->set_shader_parameter(SNAME("terrain_slope_angles"), p_slope_degrees);
	p_material->set_shader_parameter(SNAME("terrain_water_enabled"), p_water_enabled);
	p_material->set_shader_parameter(SNAME("terrain_water_level"), p_water_level);
	p_material->set_shader_parameter(SNAME("terrain_shore_height"), p_shore_height);

	const bool rock_enabled = p_enabled && is_crimson_terrain_material_supported(p_rock);
	const bool mud_enabled = p_enabled && is_crimson_terrain_material_supported(p_mud);
	p_material->set_shader_parameter(SNAME("auto_rock_enabled"), rock_enabled);
	p_material->set_shader_parameter(SNAME("auto_mud_enabled"), mud_enabled);
	bind_surface(p_material, 4, rock_enabled ? read_material(p_rock) : TerrainMaterialInput());
	bind_surface(p_material, 5, mud_enabled ? read_material(p_mud) : TerrainMaterialInput());
}

bool is_crimson_terrain_material_supported(const Ref<Material> &p_material) {
	if (p_material.is_null()) {
		return false;
	}
	if (Object::cast_to<BaseMaterial3D>(p_material.ptr())) {
		return true;
	}
	const Ref<ShaderMaterial> material = p_material;
	return material.is_valid() && get_shader_albedo_uniform(material) != StringName();
}

Ref<Texture2D> get_crimson_terrain_material_preview_texture(const Ref<Material> &p_material) {
	if (!is_crimson_terrain_material_supported(p_material)) {
		return Ref<Texture2D>();
	}
	return read_material(p_material).albedo;
}
