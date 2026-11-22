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

namespace {
constexpr const char *GROUND_SHADER = R"(
shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform vec3 soil_dark : source_color = vec3(0.290, 0.228, 0.184);
uniform vec3 soil_light : source_color = vec3(0.370, 0.297, 0.240);
uniform vec3 stone_tint : source_color = vec3(0.367, 0.347, 0.319);

varying float surface_up;
varying float elevation;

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
	surface_up = clamp(NORMAL.y, 0.0, 1.0);
	elevation = VERTEX.y;
}

void fragment() {
	// UVs store authored X/Z in meters, shared across cells and independent of the floating origin.
	float ground_tone = ground_noise(UV * 0.055) - 0.5;
	float soil_structure = ground_noise(UV * 0.8 + 19.0) - 0.5;
	vec3 soil = mix(soil_dark, soil_light, 0.5 + ground_tone * 0.38 + soil_structure * 0.20);

	float stone = smoothstep(0.40, 0.78, 1.0 - surface_up + ground_tone * 0.07);
	float detail_fade = 1.0 - smoothstep(0.040, 0.16, max(length(dFdx(UV)), length(dFdy(UV))));
	float grain = 0.5;
	if (detail_fade > 0.0) {
		vec2 grain_uv = UV * 11.0 + vec2(0.21, 0.62) * elevation;
		grain = mix(0.5, ground_noise(grain_uv), detail_fade);
	}
	vec3 rock = stone_tint * (1.0 + soil_structure * 0.08);
	ALBEDO = mix(soil, rock, stone) * (0.94 + grain * 0.12);
	ROUGHNESS = mix(0.96, 0.85, stone);
	SPECULAR = mix(0.21, 0.26, stone);

	// Perturb the lighting normal with small-scale ground relief where it is resolved.
	float relief = (grain - 0.5) * mix(0.007, 0.012, stone);
	vec3 tangent_x = cross(dFdy(VERTEX), NORMAL);
	vec3 tangent_y = cross(NORMAL, dFdx(VERTEX));
	float determinant = dot(dFdx(VERTEX), tangent_x);
	if (abs(determinant) > 0.000001) {
		vec3 gradient = sign(determinant) * (dFdx(relief) * tangent_x + dFdy(relief) * tangent_y);
		NORMAL = normalize(abs(determinant) * NORMAL - gradient);
	}
}
)";
} // namespace

Ref<ShaderMaterial> create_crimson_terrain_ground_material() {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(GROUND_SHADER);

	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_name("Crimson Ground");
	material->set_shader(shader);
	return material;
}
