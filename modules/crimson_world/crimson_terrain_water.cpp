/**************************************************************************/
/*  crimson_terrain_water.cpp                                                  */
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

#include "crimson_terrain.h"

#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

namespace {
constexpr const char *WATER_SHADER = R"CRIMSON_WATER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_burley, specular_schlick_ggx;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear;
uniform vec2 terrain_extent = vec2(1.0);
varying vec2 surface_xz;

vec3 view_position(vec2 screen_uv, float depth, mat4 inverse_projection) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	float ndc_depth = depth * 2.0 - 1.0;
#else
	float ndc_depth = depth;
#endif
	vec4 position = inverse_projection * vec4(screen_uv * 2.0 - 1.0, ndc_depth, 1.0);
	return position.xyz / max(abs(position.w), 0.000001);
}

void vertex() {
	// Sample wave phases in authored terrain space, independent of the floating origin.
	surface_xz = VERTEX.xz + terrain_extent * 0.5;
}

void fragment() {
	vec2 wind_a = vec2(0.8, 0.6);
	vec2 wind_b = vec2(-0.3846154, 0.9230769);
	float bend_a = sin(dot(surface_xz, wind_b) * 0.31 + TIME * 0.29);
	float bend_b = sin(dot(surface_xz, wind_a) * 0.47 - TIME * 0.37);
	float phase_a = dot(surface_xz, wind_a) * 1.84 - TIME * 1.45 + 1.54 * bend_a + 0.48 * bend_b;
	float phase_b = dot(surface_xz, wind_b) * 3.36 - TIME * 1.18 + 1.68 * bend_b - 0.57 * bend_a;
	float footprint = max(length(fwidth(surface_xz)), 0.001);
	vec2 slope = wind_a * (0.115 * cos(phase_a) / (1.0 + footprint * 0.95));
	slope += wind_b * (0.088 * cos(phase_b) / (1.0 + footprint * 1.8));
	mat3 modelview = mat3(VIEW_MATRIX * MODEL_MATRIX);
	vec3 up = normalize(modelview * vec3(0.0, 1.0, 0.0));
	NORMAL = normalize(modelview * vec3(-slope.x, 1.0, -slope.y));

	float depth = textureLod(scene_depth, SCREEN_UV, 0.0).r;
	vec3 bed = view_position(SCREEN_UV, depth, INV_PROJECTION_MATRIX);
	float depth_y = depth > 0.0 ? max(dot(VERTEX - bed, up), 0.0) : 40.0;
	float path_length = min(max(VERTEX.z - bed.z, depth_y), 40.0);

	vec2 refraction_uv = clamp(SCREEN_UV + (NORMAL - up).xy * (0.036 * smoothstep(0.0, 1.35, depth_y)),
			vec2(0.002), vec2(0.998));
	float shifted_depth = textureLod(scene_depth, refraction_uv, 0.0).r;
	vec3 shifted_bed = view_position(refraction_uv, shifted_depth, INV_PROJECTION_MATRIX);
	// Keep opaque banks and objects from smearing into the water.
	float safe_offset = smoothstep(0.004, 0.45, dot(VERTEX - shifted_bed, up));
	refraction_uv = mix(SCREEN_UV, refraction_uv, safe_offset);

	vec3 behind = textureLod(scene_color, refraction_uv, 0.0).rgb * EXPOSURE;
	vec3 extinction = exp(-vec3(0.62, 0.24, 0.15) * path_length);
	vec3 deep_tint = vec3(0.018, 0.15, 0.19);
	vec3 water_tint = mix(vec3(0.041, 0.30, 0.29), deep_tint, smoothstep(0.35, 5.5, depth_y));
	vec3 transmission = behind * extinction + water_tint * (vec3(1.0) - extinction);

	float angle = clamp(dot(VIEW, NORMAL), 0.0, 1.0);
	float fresnel = 0.045 + 0.82 * pow(1.0 - angle, 4.6);
	vec3 reflected = mat3(INV_VIEW_MATRIX) * reflect(-VIEW, NORMAL);
	vec3 sky = mix(vec3(0.38, 0.53, 0.61), vec3(0.14, 0.33, 0.50), clamp(reflected.y, 0.0, 1.0));

	float shore = smoothstep(0.015, 0.045, depth_y) * (1.0 - smoothstep(0.12, 0.46, depth_y));
	float lace = smoothstep(-0.2, 1.1, sin(phase_a + phase_b * 0.31));
	float foam = 0.31 * shore * mix(0.5, 1.0, lace);
	vec3 color = mix(mix(transmission, sky, fresnel), vec3(0.64, 0.82, 0.80), foam);

	ALBEDO = vec3(0.011, 0.037, 0.042) + vec3(0.04) * foam;
	ROUGHNESS = mix(0.105, 0.23, shore);
	SPECULAR = 0.48;
	// The opaque scene is already composited into transmission above.
	EMISSION = color * 0.91;
	ALPHA = 1.0;
}
)CRIMSON_WATER";
} // namespace

void CrimsonTerrain::set_water_enabled(bool p_enabled) {
	if (water_enabled == p_enabled) {
		return;
	}
	water_enabled = p_enabled;
	_refresh_water_surface();
}

void CrimsonTerrain::set_water_level(real_t p_level) {
	ERR_FAIL_COND(!Math::is_finite(p_level));
	if (water_level == p_level) {
		return;
	}
	water_level = p_level;
	_refresh_water_surface();
}

void CrimsonTerrain::set_water_origin_cell(Vector2i p_origin) {
	if (water_origin_cell != p_origin) {
		water_origin_cell = p_origin;
		_refresh_water_surface();
		if (water_surface) {
			water_surface->reset_physics_interpolation();
		}
	}
}

void CrimsonTerrain::_refresh_water_surface() {
	if (!is_inside_tree() || !water_enabled || !has_terrain()) {
		if (water_surface) {
			water_surface->hide();
		}
		return;
	}

	if (!water_surface) {
		water_surface = memnew(MeshInstance3D);
		water_surface->set_name(SNAME("TerrainWater"));
		water_surface->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		water_surface->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
		Ref<PlaneMesh> plane;
		plane.instantiate();
		water_surface->set_mesh(plane);
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(WATER_SHADER);
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_name("Crimson Water");
		material->set_shader(shader);
		water_surface->set_material_override(material);
		add_child(water_surface, false, INTERNAL_MODE_BACK);
	}

	const Size2 extent = Vector2(cell_count) * real_t(cell_size);
	const Ref<PlaneMesh> plane = water_surface->get_mesh();
	if (plane->get_size() != extent) {
		plane->set_size(extent);
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("terrain_extent"), extent);
	}
	const Vector2 origin = Vector2(water_origin_cell) * real_t(cell_size);
	const Vector2 center = extent * real_t(0.5) - origin;
	water_surface->set_position(Vector3(center.x, water_level, center.y));
	water_surface->show();
}
