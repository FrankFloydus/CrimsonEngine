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

#include "core/io/image.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

namespace {
constexpr const char *WATER_SHADER = R"CRIMSON_WATER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_back, diffuse_burley, specular_schlick_ggx;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear;
uniform sampler2D swell_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D crosswind_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D ripple_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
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

vec2 sample_wave(sampler2D normal_texture, mat2 rotation, float period, vec2 scroll) {
	vec2 coordinates = rotation * surface_xz / period + TIME * scroll;
	return transpose(rotation) * (texture(normal_texture, coordinates).xy * 2.0 - 1.0);
}

void fragment() {
	vec2 swell = sample_wave(swell_normals, mat2(vec2(0.94, 0.342), vec2(-0.342, 0.94)), 24.0, vec2(-0.027, 0.014));
	vec2 crosswind = sample_wave(crosswind_normals, mat2(vec2(0.423, 0.906), vec2(-0.906, 0.423)), 11.0, vec2(0.023, -0.058));
	vec2 ripples = sample_wave(ripple_normals, mat2(vec2(0.669, -0.743), vec2(0.743, 0.669)), 5.3, vec2(-0.082, -0.029));
	vec2 surface_normal = swell * 0.58 + crosswind * 0.35 + ripples * 0.23;

	// A finer sample only contributes where the eye can resolve capillary waves.
	vec2 footprint_x = dFdx(surface_xz);
	vec2 footprint_y = dFdy(surface_xz);
	float footprint = sqrt(abs(footprint_x.x * footprint_y.y - footprint_x.y * footprint_y.x));
	float capillary_weight = (1.0 - smoothstep(0.007, 0.032, footprint)) *
			(1.0 - smoothstep(6.0, 17.0, length(VERTEX)));
	if (capillary_weight > 0.0) {
		mat2 rotation = mat2(vec2(0.966, -0.259), vec2(0.259, 0.966));
		vec2 uv = rotation * surface_xz / 0.93 + vec2(0.43, 0.71) + TIME * vec2(0.137, -0.043);
		// Explicit gradients keep anisotropic mip selection well defined inside this branch.
		vec2 capillary = textureGrad(ripple_normals, uv, rotation * footprint_x / 0.93, rotation * footprint_y / 0.93).xy;
		surface_normal += transpose(rotation) * (capillary * 2.0 - 1.0) * (0.30 * capillary_weight);
	}

	mat3 modelview = mat3(VIEW_MATRIX * MODEL_MATRIX);
	vec3 up = normalize(modelview * vec3(0.0, 1.0, 0.0));
	NORMAL = normalize(modelview * vec3(surface_normal.x, 1.0, surface_normal.y));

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
	vec3 deep_tint = vec3(0.012, 0.092, 0.113);
	vec3 water_tint = mix(vec3(0.034, 0.205, 0.190), deep_tint, smoothstep(0.35, 5.5, depth_y));
	vec3 transmission = behind * extinction + water_tint * (vec3(1.0) - extinction);

	float angle = clamp(dot(VIEW, NORMAL), 0.0, 1.0);
	float fresnel = 0.035 + 0.79 * pow(1.0 - angle, 4.8);
	vec3 reflected = mat3(INV_VIEW_MATRIX) * reflect(-VIEW, NORMAL);
	vec3 sky = mix(vec3(0.25, 0.37, 0.45), vec3(0.075, 0.21, 0.34), clamp(reflected.y, 0.0, 1.0));

	float shore = smoothstep(0.015, 0.045, depth_y) * (1.0 - smoothstep(0.12, 0.46, depth_y));
	float lace = smoothstep(-0.17, 0.24, crosswind.y + ripples.x * 0.6);
	float foam = 0.25 * shore * mix(0.3, 1.0, lace);
	vec3 color = mix(mix(transmission, sky, fresnel), vec3(0.64, 0.82, 0.80), foam);

	ALBEDO = vec3(0.011, 0.037, 0.042) + vec3(0.04) * foam;
	// Broaden specular highlights only where unresolved normals would flicker.
	vec2 dx = dFdx(surface_normal);
	vec2 dy = dFdy(surface_normal);
	float base_roughness = mix(0.17, 0.27, shore);
	float specular_variance = min(0.014, 0.32 * (dot(dx, dx) + dot(dy, dy)));
	ROUGHNESS = sqrt(base_roughness * base_roughness + specular_variance);
	SPECULAR = 0.43;
	// The opaque scene is already composited into transmission above.
	EMISSION = color * 0.91;
	ALPHA = 1.0;
}
)CRIMSON_WATER";

float lattice_height(int p_x, int p_y, const Vector2i &p_period, uint32_t p_seed) {
	uint32_t value = uint32_t(p_x % p_period.x) * 0x8da6b343u;
	value ^= uint32_t(p_y % p_period.y) * 0xd8163841u;
	value ^= p_seed * 0xcb1ab31fu;
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	return float(value >> 8) * (2.0f / 16777215.0f) - 1.0f;
}

float periodic_wave_height(const Vector2 &p_uv, const Vector2i &p_period, uint32_t p_seed) {
	const Vector2 position = p_uv * Vector2(p_period);
	const Vector2i base(position.floor());
	Vector2 blend = position - Vector2(base);
	blend = blend * blend * blend * (blend * (blend * 6.0 - Vector2(15.0, 15.0)) + Vector2(10.0, 10.0));
	const float top = Math::lerp(lattice_height(base.x, base.y, p_period, p_seed), lattice_height(base.x + 1, base.y, p_period, p_seed), float(blend.x));
	const float bottom = Math::lerp(lattice_height(base.x, base.y + 1, p_period, p_seed), lattice_height(base.x + 1, base.y + 1, p_period, p_seed), float(blend.x));
	return Math::lerp(top, bottom, float(blend.y));
}

Ref<ImageTexture> make_wave_normals(int p_size, const Vector2i &p_period, uint32_t p_seed) {
	const int size = p_size;
	PackedFloat32Array heights;
	ERR_FAIL_COND_V(heights.resize(size * size) != OK, Ref<ImageTexture>());
	float *values = heights.ptrw();

	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const Vector2 uv(real_t(x) / size, real_t(y) / size);
			values[y * size + x] = 0.70f * periodic_wave_height(uv, p_period, p_seed) +
					0.22f * periodic_wave_height(uv, p_period * 2, p_seed + 37) +
					0.08f * periodic_wave_height(uv, p_period * 4, p_seed + 73);
		}
	}

	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize(size * size * 3) != OK, Ref<ImageTexture>());
	uint8_t *bytes = pixels.ptrw();
	const real_t slope_scale = size * 0.19 / MAX(p_period.x, p_period.y);
	const auto encode = [](real_t p_component) -> uint8_t {
		return uint8_t(Math::round((p_component * 0.5 + 0.5) * 255.0));
	};
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const real_t dx = (values[y * size + (x + size - 1) % size] - values[y * size + (x + 1) % size]) * slope_scale;
			const real_t dy = (values[((y + size - 1) % size) * size + x] - values[((y + 1) % size) * size + x]) * slope_scale;
			const Vector3 normal = Vector3(dx, dy, 1.0).normalized();
			const int pixel = (y * size + x) * 3;
			bytes[pixel] = encode(normal.x);
			bytes[pixel + 1] = encode(normal.y);
			bytes[pixel + 2] = encode(normal.z);
		}
	}

	Ref<Image> image = Image::create_from_data(size, size, false, Image::FORMAT_RGB8, pixels);
	image->generate_mipmaps(true);
	return ImageTexture::create_from_image(image);
}
} // namespace

void CrimsonTerrain::set_water_enabled(bool p_enabled) {
	if (water_enabled == p_enabled) {
		return;
	}
	water_enabled = p_enabled;
	_refresh_water_surface();
	_refresh_ground_material();
	emit_signal(SNAME("water_settings_changed"));
}

void CrimsonTerrain::set_water_level(real_t p_level) {
	ERR_FAIL_COND(!Math::is_finite(p_level));
	if (water_level == p_level) {
		return;
	}
	water_level = p_level;
	_refresh_water_surface();
	_refresh_ground_material();
	emit_signal(SNAME("water_settings_changed"));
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
		material->set_shader_parameter(SNAME("swell_normals"), make_wave_normals(256, Vector2i(6, 10), 127));
		material->set_shader_parameter(SNAME("crosswind_normals"), make_wave_normals(256, Vector2i(9, 7), 293));
		material->set_shader_parameter(SNAME("ripple_normals"), make_wave_normals(512, Vector2i(11, 13), 467));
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
