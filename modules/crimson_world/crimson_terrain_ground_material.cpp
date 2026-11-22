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

#include <cstring>
#include <iterator>

namespace {
constexpr const char *GROUND_SHADER = R"(
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform sampler2D soil_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 soil_color_gain = vec3(1.0);
uniform sampler2D paint_base_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D paint_layer_1_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D paint_layer_2_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D paint_layer_3_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform bool paint_base_enabled = false;
uniform vec3 paint_layers_enabled = vec3(0.0);

const vec3 LUMINANCE = vec3(0.2126, 0.7152, 0.0722);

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

void fragment() {
	// A continuous offset breaks up repeats and stays fixed in authored terrain coordinates.
	vec2 warp = vec2(ground_noise(UV * 0.2 + vec2(13.7, 2.1)), ground_noise(UV * 0.2 + vec2(43.9, 25.3))) - 0.5;
	vec2 soil_uv = UV * 0.4 + warp * 1.15;
	// Missing vertex colors read as white, with alpha 1. Native paint data uses alpha 0.
	vec3 weights = clamp(COLOR.rgb, vec3(0.0), vec3(1.0)) * (1.0 - COLOR.a) * paint_layers_enabled;
	float weight_sum = dot(weights, vec3(1.0));
	weights /= max(weight_sum, 1.0);
	float base_weight = max(0.0, 1.0 - weight_sum);
	vec2 uv_dx = dFdx(soil_uv);
	vec2 uv_dy = dFdy(soil_uv);

	vec3 soil = vec3(0.0);
	if (base_weight > 0.0) {
		vec3 base = paint_base_enabled ? textureGrad(paint_base_albedo, soil_uv, uv_dx, uv_dy).rgb : textureGrad(soil_albedo, soil_uv, uv_dx, uv_dy).rgb;
		vec3 gain = OUTPUT_IS_SRGB ? pow(soil_color_gain, vec3(0.455)) : soil_color_gain;
		soil += base * (paint_base_enabled ? vec3(1.0) : gain) * base_weight;
	}
	if (weights.x > 0.0) {
		soil += textureGrad(paint_layer_1_albedo, soil_uv, uv_dx, uv_dy).rgb * weights.x;
	}
	if (weights.y > 0.0) {
		soil += textureGrad(paint_layer_2_albedo, soil_uv, uv_dx, uv_dy).rgb * weights.y;
	}
	if (weights.z > 0.0) {
		soil += textureGrad(paint_layer_3_albedo, soil_uv, uv_dx, uv_dy).rgb * weights.z;
	}
	ALBEDO = soil;
	ROUGHNESS = 0.92;
	SPECULAR = 0.24;

	// Approximate subtle relief from this image and fade it as it becomes subpixel.
	float footprint = max(length(dFdx(UV)), length(dFdy(UV)));
	float relief = dot(soil, LUMINANCE) * 0.005;
	vec3 dx = dFdx(VERTEX);
	vec3 dy = dFdy(VERTEX);
	vec3 tangent_x = cross(dy, NORMAL);
	vec3 tangent_y = cross(NORMAL, dx);
	float determinant = dot(dx, tangent_x);
	vec3 gradient = dFdx(relief) * tangent_x + dFdy(relief) * tangent_y;
	if (abs(determinant) > 0.000001) {
		float relief_weight = 1.0 - smoothstep(0.038, 0.18, footprint);
		NORMAL = normalize(abs(determinant) * NORMAL - sign(determinant) * gradient * relief_weight);
	}
}
)";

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
	shader->set_code(GROUND_SHADER);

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
	if (code == GROUND_SHADER || !code.contains("uniform vec3 soil_color_gain")) {
		return;
	}
	if (!code.contains("uniform sampler2D soil_normal : hint_normal")) {
		shader->set_code(GROUND_SHADER);
		return;
	}

	const Ref<ImageTexture> albedo = load_ground_albedo();
	ERR_FAIL_COND(albedo.is_null());
	const StringName gain_uniform = SNAME("soil_color_gain");
	const Variant saved_gain = p_material->get_shader_parameter(gain_uniform);
	shader->set_code(GROUND_SHADER);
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

	const StringName paint_albedos[] = {
		SNAME("paint_base_albedo"),
		SNAME("paint_layer_1_albedo"),
		SNAME("paint_layer_2_albedo"),
		SNAME("paint_layer_3_albedo"),
	};
	Vector3 layers_enabled;
	bool base_enabled = false;
	for (int slot = 0; slot < int(std::size(paint_albedos)); ++slot) {
		const Ref<Texture2D> texture = slot < p_textures.size() ? Ref<Texture2D>(p_textures[slot]) : Ref<Texture2D>();
		p_material->set_shader_parameter(paint_albedos[slot], texture.is_valid() ? Variant(texture) : Variant());
		if (slot == 0) {
			base_enabled = texture.is_valid();
		} else {
			layers_enabled[slot - 1] = texture.is_valid() ? 1.0 : 0.0;
		}
	}
	p_material->set_shader_parameter(SNAME("paint_base_enabled"), base_enabled);
	p_material->set_shader_parameter(SNAME("paint_layers_enabled"), layers_enabled);
}
