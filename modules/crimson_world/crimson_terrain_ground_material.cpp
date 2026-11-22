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
#include "crimson_ground_normal.gen.h"

#include "core/io/image.h"
#include "scene/resources/image_texture.h"

#include <cstring>

namespace {
// The color and OpenGL normal maps are from Forest Leaves 04 by Rob Tuytel.
// Poly Haven, CC0: https://polyhaven.com/a/forest_leaves_04
constexpr const char *GROUND_SHADER = R"(
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform sampler2D soil_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 soil_color_gain = vec3(0.185);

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

void vertex() {
	// The heightfield normal supplies the slope along the +X direction (increasing U).
	TANGENT = normalize(vec3(NORMAL.y, -NORMAL.x, 0.0));
	BINORMAL = normalize(cross(TANGENT, NORMAL));
}

void fragment() {
	// A continuous offset breaks up repeated dark patches without changing at
	// cell boundaries or when the streaming world's origin shifts.
	vec2 warp = vec2(ground_noise(UV * 0.2 + vec2(13.7, 2.1)), ground_noise(UV * 0.2 + vec2(43.9, 25.3))) - 0.5;
	vec2 soil_uv = UV * 0.4 + warp * 1.15;
	vec3 soil = texture(soil_albedo, soil_uv).rgb;

	// Remove broad lighting baked into the scan while preserving local contrast.
	// At distance, use a footprint at least as wide as the visible texture sample.
	vec2 albedo_size = vec2(textureSize(soil_albedo, 0));
	float albedo_footprint = max(length(dFdx(soil_uv) * albedo_size), length(dFdy(soil_uv) * albedo_size));
	float mean_level = floor(log2(max(albedo_size.x, albedo_size.y)));
	float local_level = max(mean_level - 4.85, log2(max(albedo_footprint, 1.0)));
	float mean_light = dot(textureLod(soil_albedo, vec2(0.5), mean_level).rgb, LUMINANCE);
	float local_light = dot(textureLod(soil_albedo, soil_uv, local_level).rgb, LUMINANCE);
	soil *= clamp(mean_light / max(local_light, 0.0001), 0.35, 2.8);

	// A neutral exposure adjustment keeps the scan's material colors distinct.
	vec3 gain = OUTPUT_IS_SRGB ? pow(soil_color_gain, vec3(0.455)) : soil_color_gain;
	ALBEDO = soil * gain;
	ROUGHNESS = 0.92;
	SPECULAR = 0.24;

	// The color mips carry the same palette into the distant terrain.
	// Fade small-scale relief as it becomes subpixel.
	float footprint = max(length(dFdx(UV)), length(dFdy(UV)));
	NORMAL_MAP = texture(soil_normal, soil_uv).rgb;
	NORMAL_MAP_DEPTH = 0.65 * (1.0 - smoothstep(0.038, 0.18, footprint));
}
)";

Ref<ImageTexture> load_ground_texture(const unsigned char *p_data, int64_t p_size, bool p_normal_map) {
	PackedByteArray png;
	ERR_FAIL_COND_V(png.resize(p_size) != OK, Ref<ImageTexture>());
	std::memcpy(png.ptrw(), p_data, png.size());

	Ref<Image> image;
	image.instantiate();
	ERR_FAIL_COND_V(image->load_png_from_buffer(png) != OK, Ref<ImageTexture>());
	ERR_FAIL_COND_V(image->generate_mipmaps(p_normal_map) != OK, Ref<ImageTexture>());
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

	material->set_shader_parameter(SNAME("soil_albedo"), load_ground_texture(crimson_ground_albedo_png, sizeof(crimson_ground_albedo_png), false));
	material->set_shader_parameter(SNAME("soil_normal"), load_ground_texture(crimson_ground_normal_png, sizeof(crimson_ground_normal_png), true));
	return material;
}

void update_crimson_terrain_ground_shader(const Ref<ShaderMaterial> &p_material) {
	if (p_material.is_null() || p_material->get_name() != "Crimson Ground") {
		return;
	}
	const Ref<Shader> shader = p_material->get_shader();
	if (shader.is_null()) {
		return;
	}
	const String code = shader->get_code();
	if (code != GROUND_SHADER && code.contains("uniform vec3 soil_color_gain")) {
		// A baked stock material keeps its textures and settings when its shader is updated.
		const StringName gain_uniform = SNAME("soil_color_gain");
		const Variant saved_gain = p_material->get_shader_parameter(gain_uniform);
		shader->set_code(GROUND_SHADER);
		if (saved_gain.get_type() == Variant::VECTOR3 && Vector3(saved_gain).is_equal_approx(Vector3(0.15, 0.18, 0.15))) {
			p_material->set_shader_parameter(gain_uniform, Variant());
		}
	}
}
