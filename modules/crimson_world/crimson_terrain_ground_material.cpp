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

uniform vec3 meadow_dark : source_color = vec3(0.24, 0.30, 0.16);
uniform vec3 meadow_light : source_color = vec3(0.41, 0.46, 0.25);
uniform vec3 earth_tint : source_color = vec3(0.39, 0.30, 0.19);
uniform vec3 stone_tint : source_color = vec3(0.45, 0.42, 0.36);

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
	float landscape = ground_noise(UV * 0.047);
	float patches = ground_noise(UV * 0.32 + 19.0);
	vec3 meadow = mix(meadow_dark, meadow_light, 0.68 * landscape + 0.32 * patches);
	float exposed_earth = smoothstep(0.45, 0.8, patches * 0.75 + landscape * 0.25);
	vec3 soil = mix(meadow, earth_tint, exposed_earth * 0.65);

	float stone = smoothstep(0.23, 0.60, 1.0 - surface_up + (landscape - 0.5) * 0.19);
	float detail_fade = 1.0 - smoothstep(0.045, 0.32, max(length(dFdx(UV)), length(dFdy(UV))));
	float grain = 0.5;
	if (detail_fade > 0.0) {
		vec2 grain_uv = UV * 6.5 + vec2(0.21, 0.62) * elevation;
		grain = mix(0.5, ground_noise(grain_uv), detail_fade);
	}
	vec3 rock = stone_tint * (0.83 + 0.27 * patches);
	ALBEDO = mix(soil, rock, stone) * (0.84 + grain * 0.32);
	ROUGHNESS = mix(0.91, 0.76, stone);
	SPECULAR = mix(0.25, 0.34, stone);

	// Perturb the lighting normal with small-scale ground relief where it is resolved.
	float relief = (grain - 0.5) * mix(0.015, 0.026, stone);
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
