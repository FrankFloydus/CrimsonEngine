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
#include "crimson_terrain_profile_shader.h"

#include "core/os/mutex.h"
#include "crimson_ground_albedo.gen.h"
#include "crimson_terrain.h"

#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "dread_material_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/mesh.h"
#include "servers/rendering/rendering_server.h"

#include <cstring>

namespace {
constexpr int PAINT_SLOTS = 4;
constexpr real_t DISABLED_MAP = -1.0;
constexpr real_t SLOPE_FILTER_SPACING_METERS = 1.0;
constexpr int SURFACE_SLOTS = 7;
constexpr const char *TERRAIN_WEATHER_INCLUDE = "res://shaders/landscape/terrain_weather.gdshaderinc";
constexpr const char *TERRAIN_SNOW_DEFINE = "#define TERRAIN_SNOW\n";
constexpr const char *SURFACE_NAMES[SURFACE_SLOTS] = {
	"paint_base", "paint_layer_1", "paint_layer_2", "paint_layer_3", "auto_rock", "auto_mud", "auto_cover"
};

enum TerrainSnowMode {
	TERRAIN_SNOW_NONE,
	TERRAIN_SNOW_FULL,
	TERRAIN_SNOW_ALBEDO_ALPHA,
};

int slope_filter_tap(int p_segments, int p_cell_size) {
	return MAX(1, int(Math::round(SLOPE_FILTER_SPACING_METERS * p_segments / p_cell_size)));
}

uint8_t encode_slope(real_t p_degrees) {
	return uint8_t(Math::round(CLAMP(p_degrees, real_t(0.0), real_t(90.0)) * (255.0 / 90.0)));
}

struct HeightSlopeSampler {
	const float *samples;
	int width;
	int depth;
	real_t spacing;
	int tap;

	real_t slope(int p_x, int p_z) const {
		const int x = CLAMP(p_x, 0, width - 1);
		const int z = CLAMP(p_z, 0, depth - 1);
		const int left = MAX(x - 1, 0);
		const int right = MIN(x + 1, width - 1);
		const int front = MAX(z - 1, 0);
		const int back = MIN(z + 1, depth - 1);
		const real_t dx = (samples[z * width + right] - samples[z * width + left]) / ((right - left) * spacing);
		const real_t dz = (samples[back * width + x] - samples[front * width + x]) / ((back - front) * spacing);
		return Math::rad_to_deg(Math::atan(Math::sqrt(dx * dx + dz * dz)));
	}

	uint8_t filtered_slope(int p_x, int p_z) const {
		const real_t corners = slope(p_x - tap, p_z - tap) + slope(p_x + tap, p_z - tap) +
				slope(p_x - tap, p_z + tap) + slope(p_x + tap, p_z + tap);
		const real_t sides = slope(p_x - tap, p_z) + slope(p_x + tap, p_z) +
				slope(p_x, p_z - tap) + slope(p_x, p_z + tap);
		return encode_slope((corners + sides * 2.0 + slope(p_x, p_z) * 4.0) * (1.0 / 16.0));
	}
};

template <typename SampleSlope>
Ref<Image> make_slope_mask(int p_segments, int p_filter_tap, const SampleSlope &p_sample_slope, bool p_legacy_edges,
		const Ref<Image> &p_previous = Ref<Image>(), const Rect2i &p_changed = Rect2i()) {
	const int intervals = MIN(p_segments, CRIMSON_TERRAIN_SLOPE_MASK_SEGMENTS);
	const int side = intervals + 1;
	const Vector2i one(1, 1);
	const Vector2i first = p_previous.is_valid() ? p_changed.position : Vector2i();
	const Vector2i last = p_previous.is_valid() ? p_changed.get_end() - one : one * intervals;
	// Compute the original filter on just the required source rectangle.
	// Keep the full cell as the interpolation domain, including the endpoints.
	const Vector2i begin = first * p_segments / intervals;
	const Vector2i end = (last * p_segments + one * (intervals - 1)) / intervals;
	const Vector2i extent = end - begin + one * (2 * p_filter_tap + 1);
	Vector<float> source;
	ERR_FAIL_COND_V(source.resize(extent.x * extent.y) != OK, Ref<Image>());
	float *sample = source.ptrw();
	for (int z = begin.y - p_filter_tap; z <= end.y + p_filter_tap; ++z) {
		for (int x = begin.x - p_filter_tap; x <= end.x + p_filter_tap; ++x) {
			*sample++ = p_sample_slope(x, z);
		}
	}
	PackedByteArray pixels = p_previous.is_valid() ? p_previous->get_data() : PackedByteArray();
	ERR_FAIL_COND_V(pixels.resize(side * side) != OK, Ref<Image>());
	uint8_t *pixel = pixels.ptrw();
	const float *slope_samples = source.ptr();
	const auto filtered_slope = [&](int x, int z) -> real_t {
		const float *front = slope_samples + (z - begin.y) * extent.x;
		const float *middle_row = front + p_filter_tap * extent.x;
		const float *back = middle_row + p_filter_tap * extent.x;
		const int left = x - begin.x;
		const int center = left + p_filter_tap;
		const int right = center + p_filter_tap;
		const real_t middle = middle_row[center];
		const real_t distance_to_edge = MIN(MIN(x, z), MIN(p_segments - x, p_segments - z));
		if (p_legacy_edges && distance_to_edge == 0.0) {
			return middle;
		}
		const real_t corners = front[left] + front[right] + back[left] + back[right];
		const real_t sides = middle_row[left] + middle_row[right] + front[center] + back[center];
		const real_t filtered = (corners + sides * 2.0 + middle * 4.0) * (1.0 / 16.0);
		// A legacy mesh keeps its shared gradient in its edge normals.
		return p_legacy_edges ? Math::lerp(middle, filtered, Math::smoothstep(real_t(0.0), real_t(2 * p_filter_tap), distance_to_edge)) : filtered;
	};
	for (int z = first.y; z <= last.y; ++z) {
		const int base_z = z * p_segments / intervals;
		const int fraction_z = z * p_segments % intervals;
		for (int x = first.x; x <= last.x; ++x) {
			const int base_x = x * p_segments / intervals;
			const int fraction_x = x * p_segments % intervals;
			const auto sample_row = [&](int p_row) {
				const real_t left = filtered_slope(base_x, p_row);
				return fraction_x == 0 ? left : Math::lerp(left, filtered_slope(base_x + 1, p_row), real_t(fraction_x) / intervals);
			};
			const real_t front = sample_row(base_z);
			const real_t slope = fraction_z == 0 ? front : Math::lerp(front, sample_row(base_z + 1), real_t(fraction_z) / intervals);
			pixel[z * side + x] = encode_slope(slope);
		}
	}
	return Image::create_from_data(side, side, false, Image::FORMAT_R8, pixels);
}

constexpr const char *TERRAIN_LOD_UNIFORMS = R"(
uniform sampler2D terrain_lod_heightmap : filter_nearest_mipmap, repeat_disable;
uniform vec4 terrain_section_layout = vec4(0.0);
uniform vec2 terrain_lod_center;
uniform vec4 terrain_lod_west;
uniform vec4 terrain_lod_east;
uniform vec4 terrain_lod_north;
uniform vec4 terrain_lod_south;
uniform vec2 terrain_lod_uv_offset;
)";

constexpr const char *GROUND_SHADER_HEADER = R"(
shader_type spatial;

render_mode diffuse_burley, specular_schlick_ggx;
uniform bool terrain_direct_specular_enabled = true;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
#define TERRAIN_SURFACE_MAPS
#endif

uniform sampler2D soil_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 soil_color_gain = vec3(1.0);
uniform bool terrain_unassigned_base_grid = false;
#ifdef TERRAIN_KIT_CELL_BORDERS
uniform float kit_cell_border_size = 0.0;
uniform sampler2D kit_region_overlay : source_color, filter_linear, repeat_disable;
uniform vec4 kit_region_uv;
uniform bool kit_region_overlay_enabled = false;
uniform bool kit_rule_diagnostic = false;
#endif
uniform bool paint_base_enabled = false;
uniform vec3 paint_layers_enabled = vec3(0.0);
uniform sampler2D fine_paint_mask : filter_linear, repeat_disable;
uniform bool fine_paint_enabled = false;
uniform vec4 fine_paint_uv = vec4(1.0, 1.0, 0.0, 0.0);
uniform sampler2D terrain_auto_slope_mask : filter_linear, repeat_disable;
uniform bool terrain_visibility_enabled = false;
uniform sampler2D terrain_visibility_mask : filter_linear, repeat_disable;
uniform vec4 terrain_visibility_uv;
uniform bool terrain_auto_slope_mask_enabled = false;
uniform vec4 terrain_auto_slope_uv = vec4(1.0, 1.0, 0.0, 0.0);

uniform bool terrain_auto_enabled = false;
uniform bool auto_rock_enabled = false;
uniform bool auto_mud_enabled = false;
uniform bool auto_cover_enabled = false;
uniform vec2 terrain_slope_angles = vec2(28.0, 44.0);
uniform bool terrain_rock_elevation_enabled = false;
uniform vec2 terrain_rock_elevation = vec2(14.0, 18.0);
uniform float terrain_shore_height = 2.0;
uniform float terrain_water_level = 0.0;
uniform bool terrain_water_enabled = false;
uniform float terrain_cover_amount = 0.45;
uniform float terrain_pattern_scale = 85.0;
uniform float terrain_transition_breakup = 0.55;
uniform float terrain_macro_variation = 0.28;
uniform vec2 terrain_far_blend = vec2(42.0, 180.0);
uniform float terrain_height_blend = 0.55;
uniform vec4 terrain_height_from_alpha = vec4(0.0);
)";

constexpr const char *GROUND_SHADER_BODY = R"(
varying vec3 authored_normal;
varying float authored_height;

const vec3 LUMINANCE = vec3(0.2126, 0.7152, 0.0722);

struct PlaneProjection {
	vec2 uv;
	vec2 dx;
	vec2 dy;
};

struct Projection {
	vec3 position;
	vec3 dx;
	vec3 dy;
	vec3 weights;
	vec3 direction;
	float far_mix;
#ifdef TERRAIN_SNOW
	float snow_mix;
#endif
};

struct LayerProjection {
	PlaneProjection x;
	PlaneProjection y;
	PlaneProjection z;
};

struct Surface {
	vec3 albedo;
	vec3 world_normal;
	float ao;
	float fallback_relief;
	float ao_light_affect;
	vec4 pbr; // Roughness, metallic, specular, weather coverage.
	vec2 deposits;
};

vec2 terrain_retention(vec4 response, float facing) {
	vec2 limit = clamp(response.zw, vec2(0.0), vec2(90.0));
	vec2 edge = cos(radians(limit));
	vec2 soft = cos(radians(max(limit - vec2(6.0), vec2(0.0))));
	return response.xy * smoothstep(edge, max(soft, edge + vec2(0.00001)), vec2(facing));
}

)";

constexpr const char *TERRAIN_LOD_VERTEX = R"(
#ifdef TERRAIN_LIVE_PREVIEW
uniform float edit_grid_spacing = 0.0;
uniform vec4 edit_grid_bounds;

// Match the six incident unit triangle normals in sample_normal(). The
// extra row/column on each side carries the adjacent cell's heights.
vec3 edit_triangle(float dx, float dz) {
	return normalize(vec3(-dx, edit_grid_spacing, -dz));
}

vec3 edit_normal(ivec2 at, float h) {
	float n = texelFetch(terrain_lod_heightmap, at + ivec2(0, -1), 0).r;
	float s = texelFetch(terrain_lod_heightmap, at + ivec2(0, 1), 0).r;
	float w = texelFetch(terrain_lod_heightmap, at + ivec2(-1, 0), 0).r;
	float e = texelFetch(terrain_lod_heightmap, at + ivec2(1, 0), 0).r;
	vec3 sum = vec3(0.0);
	if (float(at.y) > edit_grid_bounds.y) {
		if (float(at.x) > edit_grid_bounds.x) {
			float nw = texelFetch(terrain_lod_heightmap, at - ivec2(1), 0).r;
			sum += edit_triangle(n - nw, h - n) + edit_triangle(h - w, w - nw);
		}
		if (float(at.x) < edit_grid_bounds.z) {
			sum += edit_triangle(e - h, h - n);
		}
	}
	if (float(at.y) < edit_grid_bounds.w) {
		if (float(at.x) > edit_grid_bounds.x) {
			sum += edit_triangle(h - w, s - h);
		}
		if (float(at.x) < edit_grid_bounds.z) {
			float se = texelFetch(terrain_lod_heightmap, at + ivec2(1), 0).r;
			sum += edit_triangle(e - h, se - e) + edit_triangle(se - s, s - h);
		}
	}
	return normalize(sum);
}
#endif

float terrain_component_lod(vec4 bounds, mat4 model, vec3 eye, mat4 projection) {
	float half_width = terrain_section_layout.w * 0.5;
	vec3 local_center = vec3(bounds.x + half_width, (bounds.y + bounds.w) * 0.5, bounds.z + half_width);
	vec3 world_center = (model * vec4(local_center, 1.0)).xyz;
	float vertical_extent = bounds.w > bounds.y ? (bounds.w - bounds.y) * 0.5 : 1.0;
	vec3 local_extent = vec3(half_width, vertical_extent, half_width);
	vec3 sphere_extent = abs(model[0].xyz) * local_extent.x +
			abs(model[1].xyz) * local_extent.y + abs(model[2].xyz) * local_extent.z;
	float screen_multiple = 0.5 * max(abs(projection[0][0]), abs(projection[1][1]));
	vec3 delta = eye - world_center;
	float distance_squared = abs(projection[3][3]) > 0.0001 ? 1.0 : max(dot(delta, delta), 0.0001);
	float screen_squared = dot(sphere_extent, sphere_extent) * screen_multiple * screen_multiple / distance_squared;
	if (screen_squared > 0.16) {
		return clamp((0.25 - screen_squared) / 0.09, 0.0, 1.0);
	}
	return min(terrain_section_layout.z, 1.0 + log(0.16 / max(screen_squared, 0.0000001)) / log(9.0));
}

float decode_terrain_height(vec4 packed_sample) {
	vec2 bytes = floor(packed_sample.rg * 255.0 + 0.5);
	return (bytes.x * 256.0 + bytes.y - 32768.0) * (1.0 / 128.0);
}

void vertex() {
#ifdef TERRAIN_DIAGNOSTIC_LOD
	landscape_active_geometry_lod = landscape_diagnostic_base_lod;
#endif
	if (terrain_section_layout.x > 0.0) {
		float quads = terrain_section_layout.x;
		float sections = terrain_section_layout.y;
		float tile_width = terrain_section_layout.w;
		vec2 packed_grid = round(VERTEX.xz * (quads * sections / tile_width));
		vec2 section = clamp(floor(packed_grid / quads), vec2(0.0), vec2(sections - 1.0));
		vec2 input_index = packed_grid - section * quads;
		vec3 eye = MAIN_CAM_INV_VIEW_MATRIX[3].xyz;
		float center_lod = terrain_component_lod(vec4(0.0, terrain_lod_center.x, 0.0, terrain_lod_center.y), MODEL_MATRIX, eye, MAIN_CAM_PROJECTION_MATRIX);
#ifdef TERRAIN_DIAGNOSTIC_LOD
		landscape_active_geometry_lod = floor(center_lod);
#endif
		float mesh_scale = exp2(-floor(center_lod));
		vec2 mesh_index = floor(input_index * mesh_scale);
		vec2 section_position = mesh_index / ((quads + 1.0) * mesh_scale - 1.0);
		vec2 delta = 2.0 * (section_position + section) / sections - vec2(1.0);
		float border = max(abs(delta.x), abs(delta.y));
		float influence = clamp(1.0 - (1.0 - border) * 10.0, 0.0, 1.0);
		float effective_lod = center_lod;
		if (influence > 0.0) {
			vec4 neighbor = abs(delta.x) > abs(delta.y) ? (delta.x < 0.0 ? terrain_lod_west : terrain_lod_east) :
					(delta.y < 0.0 ? terrain_lod_north : terrain_lod_south);
			float edge_lod = terrain_component_lod(neighbor, MODEL_MATRIX, eye, MAIN_CAM_PROJECTION_MATRIX);
			effective_lod = mix(center_lod, max(center_lod, edge_lod), influence);
		}
		float lod0 = floor(effective_lod);
		float lod1 = min(lod0 + 1.0, terrain_section_layout.z);
		float blend = fract(effective_lod);
		vec2 lod_index0 = floor(mesh_index * exp2(floor(center_lod) - lod0));
		vec2 lod_index1 = floor(lod_index0 * exp2(lod0 - lod1));
		float mip_side0 = (quads + 1.0) * exp2(-lod0);
		float mip_side1 = (quads + 1.0) * exp2(-lod1);
		vec4 sample0 = texelFetch(terrain_lod_heightmap, ivec2(section * mip_side0 + lod_index0), int(lod0));
		vec4 sample1 = texelFetch(terrain_lod_heightmap, ivec2(section * mip_side1 + lod_index1), int(lod1));
		vec2 section_uv = mix(lod_index0 / (mip_side0 - 1.0), lod_index1 / (mip_side1 - 1.0), blend);
		vec2 morphed_position = (section + section_uv) * (tile_width / sections);
		UV += terrain_lod_uv_offset + morphed_position - VERTEX.xz;
		VERTEX.xz = morphed_position;
		VERTEX.y = mix(decode_terrain_height(sample0), decode_terrain_height(sample1), blend);
		vec2 normal_xz = mix(sample0.ba, sample1.ba, blend) * 2.0 - vec2(1.0);
		NORMAL = vec3(normal_xz.x, sqrt(max(1.0 - dot(normal_xz, normal_xz), 0.0)), normal_xz.y);
	}
#ifdef TERRAIN_LIVE_PREVIEW
	if (edit_grid_spacing > 0.0) {
		ivec2 at = ivec2(round(VERTEX.xz / edit_grid_spacing)) + ivec2(1);
		VERTEX.y = texelFetch(terrain_lod_heightmap, at, 0).r;
		NORMAL = edit_normal(at, VERTEX.y);
	}
#endif
	authored_normal = NORMAL;
	authored_height = VERTEX.y;
}
)";

constexpr const char *GROUND_SHADER_SURFACE = R"(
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

float layer_texture_mix(Projection projection, float snow_mode) {
#ifdef TERRAIN_SNOW
	if (snow_mode > 0.5) {
		return max(projection.far_mix, projection.snow_mix);
	}
#endif
	return projection.far_mix;
}

LayerProjection project_layer(Projection projection, vec3 scale, vec3 offset, vec3 plane_uv) {
	vec2 face_x = vec2(-projection.direction.x, 1.0);
	vec2 face_y = vec2(1.0, projection.direction.y);
	vec2 face_z = vec2(projection.direction.z, 1.0);
	if (plane_uv.x > 0.5) {
		// Mesh U/V controls repeat on each terrain projection in authored metres.
		mat2 rotation = mat2(plane_uv.yz, vec2(-plane_uv.z, plane_uv.y));
		vec2 x = face_x * scale.xy;
		vec2 y = face_y * scale.xy;
		vec2 z = face_z * scale.xy;
		return LayerProjection(
				PlaneProjection(rotation * (projection.position.zy * x) + offset.xy, rotation * (projection.dx.zy * x), rotation * (projection.dy.zy * x)),
				PlaneProjection(rotation * (projection.position.xz * y) + offset.xy, rotation * (projection.dx.xz * y), rotation * (projection.dy.xz * y)),
				PlaneProjection(rotation * (projection.position.xy * z) + offset.xy, rotation * (projection.dx.xy * z), rotation * (projection.dy.xy * z)));
	}
	vec3 pos = projection.position * scale + offset;
	vec3 dx = projection.dx * scale;
	vec3 dy = projection.dy * scale;
	return LayerProjection(
			PlaneProjection(pos.zy * face_x, dx.zy * face_x, dy.zy * face_x),
			PlaneProjection(pos.xz * face_y, dx.xz * face_y, dy.xz * face_y),
			PlaneProjection(pos.xy * face_z, dx.xy * face_z, dy.xy * face_z));
}

vec4 sample_plane(sampler2D map, PlaneProjection plane, float far_mix) {
	if (far_mix <= 0.001) {
		return textureGrad(map, plane.uv, plane.dx, plane.dy);
	}
	// A wider repeat with a fixed phase breaks the close texture pattern. All
	// channels follow the same coordinates and derivative footprint.
	const float far_scale = 0.35;
	vec4 far_value = textureGrad(map, plane.uv * far_scale + vec2(0.31, 0.57), plane.dx * far_scale, plane.dy * far_scale);
	if (far_mix >= 0.999) {
		return far_value;
	}
	return mix(textureGrad(map, plane.uv, plane.dx, plane.dy), far_value, far_mix);
}

vec4 sample_color(sampler2D albedo, PlaneProjection plane, float far_mix, vec4 tint, bool enabled) {
	vec4 color = enabled ? sample_plane(albedo, plane, far_mix) : vec4(1.0);
	color.rgb = mix(color.rgb, vec3(dot(color.rgb, LUMINANCE)), tint.a) * tint.rgb;
	return color;
}

vec3 sample_normal(sampler2D normal_texture, PlaneProjection plane, float far_mix, float strength, bool enabled,
		vec3 plane_uv, vec2 uv_scale, vec2 normal_options) {
	if (enabled) {
		vec3 detail = sample_plane(normal_texture, plane, far_mix).rgb * 2.0 - 1.0;
		if (normal_options.y > 0.5) {
			detail.y = -detail.y;
		}
		float height = normal_options.x > 0.5 ? detail.z : sqrt(max(0.0, 1.0 - dot(detail.xy, detail.xy)));
		if (plane_uv.x > 0.5) {
			mat2 inverse_rotation = mat2(vec2(plane_uv.y, -plane_uv.z), plane_uv.zy);
			vec2 orientation = mix(vec2(1.0), vec2(-1.0), lessThan(uv_scale, vec2(0.0)));
			detail.xy = (inverse_rotation * detail.xy) * orientation;
		}
		return normalize(vec3(detail.xy * strength * mix(1.0, 0.72, far_mix), max(0.001, height)));
	}
	return vec3(0.0, 0.0, 1.0);
}

#ifdef TERRAIN_SURFACE_MAPS
float sample_surface_channel(sampler2D map, PlaneProjection plane, float distance_mix, float channel) {
	vec4 value = sample_plane(map, plane, distance_mix);
	return channel >= 4.0 ? dot(value.rgb, vec3(1.0 / 3.0)) : value[int(channel)];
}

vec3 sample_surface_maps(sampler2D ao_map, sampler2D roughness_map, sampler2D metallic_map, PlaneProjection plane,
		float distance_mix, vec4 channels) {
	if (channels.w > 0.5) {
		return sample_plane(ao_map, plane, distance_mix).rgb;
	}
	return vec3(
			channels.x >= 0.0 ? sample_surface_channel(ao_map, plane, distance_mix, channels.x) : 1.0,
			channels.y >= 0.0 ? sample_surface_channel(roughness_map, plane, distance_mix, channels.y) : 1.0,
			channels.z >= 0.0 ? sample_surface_channel(metallic_map, plane, distance_mix, channels.z) : 1.0);
}
#endif

float sample_projected_channel(sampler2D mask, PlaneProjection plane, float far_mix, bool alpha_channel) {
	vec4 value = sample_plane(mask, plane, far_mix);
	return alpha_channel ? value.a : value.r;
}

float sample_layer_channel(sampler2D mask, Projection projection, vec3 scale, vec3 offset, vec3 plane_uv, float snow_mode, bool alpha_channel) {
	LayerProjection planes = project_layer(projection, scale, offset, plane_uv);
	float texture_mix = layer_texture_mix(projection, snow_mode);
	float value = 0.0;
	if (projection.weights.x > 0.001) {
		value += projection.weights.x * sample_projected_channel(mask, planes.x, texture_mix, alpha_channel);
	}
	if (projection.weights.y > 0.001) {
		value += projection.weights.y * sample_projected_channel(mask, planes.y, texture_mix, alpha_channel);
	}
	if (projection.weights.z > 0.001) {
		value += projection.weights.z * sample_projected_channel(mask, planes.z, texture_mix, alpha_channel);
	}
	return value;
}

void add_surface(inout Surface result, Projection projection, vec3 geometry_normal, float weight,
		sampler2D albedo_texture, sampler2D normal_texture, vec4 tint,
		vec3 uv_scale, vec3 uv_offset, float normal_strength, vec4 texture_flags, vec3 plane_uv, vec2 normal_options, vec4 pbr, vec4 response
#ifdef TERRAIN_SURFACE_MAPS
		, sampler2D ao_texture, sampler2D roughness_texture, sampler2D metallic_texture, vec4 pbr_channels, float ao_light_affect
#endif
		) {
	if (weight <= 0.0) {
		return;
	}

	LayerProjection layers = project_layer(projection, uv_scale, uv_offset, plane_uv);
	float texture_mix = layer_texture_mix(projection, texture_flags.w);
	bool has_albedo = texture_flags.x > 0.5;
	bool has_normal = texture_flags.y > 0.5;
	vec3 surface_color = vec3(0.0);
	vec3 perturbation = vec3(0.0);
#ifdef TERRAIN_SURFACE_MAPS
	vec3 maps = vec3(0.0);
#endif

	// Reorient tangent-space detail into each axis projection before blending.
	// Keeping the geometric normal separate makes flat normal maps neutral on every slope.
	if (projection.weights.x > 0.001) {
		PlaneProjection plane = layers.x;
		vec4 color = sample_color(albedo_texture, plane, texture_mix, tint, has_albedo);
		surface_color += color.rgb * projection.weights.x;
		vec3 detail = sample_normal(normal_texture, plane, texture_mix, normal_strength, has_normal, plane_uv, uv_scale.xy, normal_options);
		perturbation += vec3(0.0, -detail.y, -detail.x * projection.direction.x) * projection.weights.x;
#ifdef TERRAIN_SURFACE_MAPS
		maps += sample_surface_maps(ao_texture, roughness_texture, metallic_texture, plane, texture_mix, pbr_channels) * projection.weights.x;
#endif
	}
	if (projection.weights.y > 0.001) {
		PlaneProjection plane = layers.y;
		vec4 color = sample_color(albedo_texture, plane, texture_mix, tint, has_albedo);
		surface_color += color.rgb * projection.weights.y;
		vec3 detail = sample_normal(normal_texture, plane, texture_mix, normal_strength, has_normal, plane_uv, uv_scale.xy, normal_options);
		perturbation += vec3(detail.x, 0.0, -detail.y * projection.direction.y) * projection.weights.y;
#ifdef TERRAIN_SURFACE_MAPS
		maps += sample_surface_maps(ao_texture, roughness_texture, metallic_texture, plane, texture_mix, pbr_channels) * projection.weights.y;
#endif
	}
	if (projection.weights.z > 0.001) {
		PlaneProjection plane = layers.z;
		vec4 color = sample_color(albedo_texture, plane, texture_mix, tint, has_albedo);
		surface_color += color.rgb * projection.weights.z;
		vec3 detail = sample_normal(normal_texture, plane, texture_mix, normal_strength, has_normal, plane_uv, uv_scale.xy, normal_options);
		perturbation += vec3(detail.x * projection.direction.z, -detail.y, 0.0) * projection.weights.z;
#ifdef TERRAIN_SURFACE_MAPS
		maps += sample_surface_maps(ao_texture, roughness_texture, metallic_texture, plane, texture_mix, pbr_channels) * projection.weights.z;
#endif
	}

	perturbation -= dot(geometry_normal, perturbation) * geometry_normal;
	result.albedo += surface_color * weight;
	result.world_normal += normalize(geometry_normal + perturbation) * weight;
#ifdef TERRAIN_SURFACE_MAPS
	result.ao += maps.r * weight;
	result.ao_light_affect += ao_light_affect * weight;
	pbr.xy *= maps.gb;
#else
	result.ao += weight;
#endif
	result.pbr += pbr * weight;
	result.deposits += terrain_retention(response, geometry_normal.y) * pbr.w * weight;
	if (texture_flags.z > 0.5) {
		float relief_strength = plane_uv.x > 0.5 ? normal_strength : 1.0;
		result.fallback_relief += dot(surface_color, LUMINANCE) * weight * relief_strength;
	}
}

float terrain_rule_weight(vec2 limits, float value) {
	return limits.y > limits.x ? smoothstep(limits.x, limits.y, value) : step(limits.x, value);
}

float terrain_unassigned_grid_color(vec2 ground_position) {
	vec2 footprint = max(fwidth(ground_position), vec2(0.001));
	float fade = smoothstep(0.08, 0.5, max(footprint.x, footprint.y));
	float square = mod(floor(ground_position.x) + floor(ground_position.y), 2.0);
	vec2 edge_distance = abs(fract(ground_position + 0.5) - 0.5);
	vec2 line = 1.0 - smoothstep(vec2(0.018), vec2(0.018) + footprint, edge_distance);
	float checker = mix(0.16, 0.32, square);
	return mix(mix(checker, 0.085, max(line.x, line.y)), 0.24, fade);
}

vec4 terrain_auto_weights(float slope, float height, float pattern, float detail, out float wetness) {
	float edge_breakup = (pattern - 0.5) * terrain_transition_breakup;
	float rock = 0.0;
	if (auto_rock_enabled) {
		float slope_width = max(terrain_slope_angles.y - terrain_slope_angles.x, 0.0);
		// A rule with coincident thresholds still needs enough transition to avoid a hard contour.
		vec2 slope_band = terrain_slope_angles;
		if (slope_width < 4.0) {
			slope_band = vec2(clamp(0.5 * (slope_band.x + slope_band.y) - 2.0, 0.0, 86.0));
			slope_band.y += 4.0;
		}
		rock = smoothstep(slope_band.x, slope_band.y, slope + edge_breakup * min(slope_width, 16.0));
		if (terrain_rock_elevation_enabled) {
			float height_width = max(terrain_rock_elevation.y - terrain_rock_elevation.x, 0.0);
			float exposed = terrain_rule_weight(terrain_rock_elevation, height + edge_breakup * min(height_width, 9.0));
			// Elevation favors exposed high ground without washing out foothills.
			rock = max(rock, exposed * exposed * exposed);
		}
	}

	float shore = 0.0;
	wetness = 0.0;
	if (auto_mud_enabled && terrain_water_enabled && terrain_shore_height > 0.0) {
		float water_delta = height - terrain_water_level;
		float bank = water_delta / terrain_shore_height + edge_breakup * 0.6;
		float below = smoothstep(-1.75, -0.50, bank);
		float above = 1.0 - smoothstep(0.15, 1.0, bank);
		float gentle = 1.0 - smoothstep(16.0, 42.0, slope);
		shore = below * above * gentle * (1.0 - rock);
		wetness = (1.0 - smoothstep(-0.1, 0.85, bank)) * mix(0.54, 1.0, detail);
	}

	float cover = 0.0;
	if (auto_cover_enabled && terrain_cover_amount > 0.0) {
		float threshold = mix(0.77, 0.35, terrain_cover_amount);
		float patches = smoothstep(threshold - 0.10, threshold + 0.11, pattern);
		float gentle = 1.0 - smoothstep(10.0, 33.0, slope);
		cover = (1.0 - rock - shore) * patches * gentle * min(terrain_cover_amount * 1.85, 1.0);
	}
	return vec4(max(0.0, 1.0 - rock - shore - cover), rock, shore, cover);
}

vec4 terrain_height_blend_weights(vec4 weights, Projection projection) {
	if (terrain_height_blend <= 0.0 || !any(greaterThan(terrain_height_from_alpha, vec4(0.5))) || max(max(weights.x, weights.y), max(weights.z, weights.w)) >= 0.999) {
		return weights;
	}
	vec4 heights = vec4(0.5);
	if (weights.x > 0.0 && terrain_height_from_alpha.x > 0.5) {
		heights.x = sample_layer_channel(paint_base_albedo, projection, paint_base_uv_scale, paint_base_uv_offset, paint_base_plane_uv, paint_base_flags.w, true);
	}
	if (weights.y > 0.0 && terrain_height_from_alpha.y > 0.5) {
		heights.y = sample_layer_channel(auto_rock_albedo, projection, auto_rock_uv_scale, auto_rock_uv_offset, auto_rock_plane_uv, auto_rock_flags.w, true);
	}
	if (weights.z > 0.0 && terrain_height_from_alpha.z > 0.5) {
		heights.z = sample_layer_channel(auto_mud_albedo, projection, auto_mud_uv_scale, auto_mud_uv_offset, auto_mud_plane_uv, auto_mud_flags.w, true);
	}
	if (weights.w > 0.0 && terrain_height_from_alpha.w > 0.5) {
		heights.w = sample_layer_channel(auto_cover_albedo, projection, auto_cover_uv_scale, auto_cover_uv_offset, auto_cover_plane_uv, auto_cover_flags.w, true);
	}
	// Shift only an existing overlap. A height mask cannot introduce a layer
	// outside its coverage or consume an authored paint weight.
	float average_height = dot(weights, heights);
	weights *= max(vec4(0.06), 1.0 + (heights - average_height) * terrain_height_blend * 2.25);
	return weights / dot(weights, vec4(1.0));
}

)";

constexpr const char *GROUND_SHADER_FRAGMENT = R"(
void fragment() {
	if (terrain_visibility_enabled) {
		vec2 visibility_uv = UV * terrain_visibility_uv.xy + terrain_visibility_uv.zw;
		if (all(greaterThanEqual(visibility_uv, vec2(0.0))) && all(lessThanEqual(visibility_uv, vec2(1.0))) &&
				texture(terrain_visibility_mask, visibility_uv).r > (2.0 / 3.0)) {
			discard;
		}
	}
	vec3 manual = fine_paint_enabled ? texture(fine_paint_mask, UV * fine_paint_uv.xy + fine_paint_uv.zw).rgb : COLOR.rgb * (1.0 - COLOR.a);
	manual = clamp(manual, vec3(0.0), vec3(1.0)) * paint_layers_enabled;
	float manual_sum = dot(manual, vec3(1.0));
	manual /= max(manual_sum, 1.0);
	float automatic_budget = max(0.0, 1.0 - manual_sum);

	vec3 geometry_normal = normalize(authored_normal);

	// The mesh UV is the authored X/Z position in metres, including on distant tiles.
	// The projection remains fixed across cell seams and origin shifts.
	vec3 authored_position = vec3(UV.x, authored_height, UV.y);
	vec3 authored_dx = dFdx(authored_position);
	vec3 authored_dy = dFdy(authored_position);
	vec3 face_normal = cross(authored_dx, authored_dy);
	float face_size_squared = dot(face_normal, face_normal);
	vec3 face_axes = abs(geometry_normal);
	if (face_size_squared > 0.000000000001) {
		face_axes = abs(face_normal) * inversesqrt(face_size_squared);
	}
	vec2 warp_uv = terrain_profile_count > 0 ? UV + terrain_profile_origin : UV;
	vec2 warp = vec2(ground_noise(warp_uv * 0.2 + vec2(13.7, 2.1)), ground_noise(warp_uv * 0.2 + vec2(43.9, 25.3))) - 0.5;
	float warp_strength = terrain_auto_enabled || terrain_profile_count > 0 ? 0.92 : 2.875;
	vec3 position = authored_position + vec3(warp.x, 0.0, warp.y) * warp_strength;
	vec3 axis_weights = pow(abs(geometry_normal), vec3(4.0));
	// A smoothed crest normal can point up even on a nearly vertical triangle.
	// Use face derivatives only to reject projections that are nearly edge-on.
	// The interpolated normal controls the blend across the remaining axes.
	axis_weights *= smoothstep(vec3(0.015), vec3(0.08), face_axes);
	if (dot(axis_weights, vec3(1.0)) < 0.0001) {
		axis_weights = pow(face_axes, vec3(4.0));
	}
	axis_weights /= max(0.0001, dot(axis_weights, vec3(1.0)));
	vec3 direction = sign(geometry_normal + vec3(0.000001));
	float far_mix = 0.0;
	if (terrain_auto_enabled && terrain_far_blend.y > 0.0) {
		far_mix = terrain_rule_weight(terrain_far_blend, length(VERTEX));
	}
#ifdef TERRAIN_SNOW
	// Blend the usual and wide repeats with a stable field in authored metres.
	// Preserve the texture gradients and apply the same blend to every map.
	float snow_mix = mix(0.20, 0.64, ground_noise(UV * 0.18 + vec2(51.2, 15.7)));
	Projection projection = Projection(position, dFdx(position), dFdy(position), axis_weights, direction, far_mix, snow_mix);
#else
	Projection projection = Projection(position, dFdx(position), dFdy(position), axis_weights, direction, far_mix);
#endif
	Surface result = Surface(vec3(0.0), vec3(0.0), 0.0, 0.0, 0.0, vec4(0.0), vec2(0.0));
	if (terrain_generated_count > 0 && automatic_budget > 0.0) {
		// Generated paint projects in world metres without changing the UVs
		// or gradients used by manual paint and the remaining base material.
		Projection generated_projection = projection;
		generated_projection.position = authored_position;
		generated_projection.dx = authored_dx;
		generated_projection.dy = authored_dy;
		automatic_budget *= apply_generated_paint(result, generated_projection, geometry_normal, UV, automatic_budget);
	} else if (terrain_profile_count > 0 && automatic_budget > 0.0) {
		float profile_slope = terrain_auto_slope_mask_enabled
				? 90.0 * texture(terrain_auto_slope_mask, UV * terrain_auto_slope_uv.xy + terrain_auto_slope_uv.zw).r
				: degrees(acos(clamp(geometry_normal.y, 0.0, 1.0)));
		automatic_budget *= apply_terrain_profiles(result, projection, geometry_normal, UV, profile_slope, length(VERTEX), automatic_budget);
	}
	if (automatic_budget > 0.0) {
		vec4 weights = vec4(automatic_budget, 0.0, 0.0, 0.0);
		float wetness = 0.0;
		float broad = 0.5;
		float detail = 0.5;
		if (terrain_auto_enabled && automatic_budget > 0.0) {
			vec2 field = UV / terrain_pattern_scale;
			broad = ground_noise(field + vec2(14.3, 32.1));
			detail = ground_noise(field * 3.7 + vec2(6.2, 66.9));
			float pattern = mix(broad, detail, 0.28);
			float slope = terrain_auto_slope_mask_enabled
					? 90.0 * texture(terrain_auto_slope_mask, UV * terrain_auto_slope_uv.xy + terrain_auto_slope_uv.zw).r
					: degrees(acos(clamp(geometry_normal.y, 0.0, 1.0)));
			weights = terrain_height_blend_weights(terrain_auto_weights(slope, authored_height, pattern, detail, wetness), projection) * automatic_budget;
		}
		float base_weight = weights.x;
		float rock_weight = weights.y;
		float mud_weight = weights.z;
		float cover_weight = weights.w;
		vec3 regional_albedo = result.albedo;

		if (paint_base_enabled) {
			add_surface(result, projection, geometry_normal, base_weight, paint_base_albedo, paint_base_normal, paint_base_tint, paint_base_uv_scale, paint_base_uv_offset, paint_base_normal_strength, paint_base_flags, paint_base_plane_uv, paint_base_normal_options, paint_base_pbr, paint_base_response TERRAIN_MAPS_paint_base);
		} else if (terrain_unassigned_base_grid) {
			float grid = terrain_unassigned_grid_color(UV);
			result.albedo += vec3(OUTPUT_IS_SRGB ? pow(grid, 0.455) : grid) * base_weight;
			result.world_normal += geometry_normal * base_weight;
			result.ao += base_weight;
			result.pbr += vec4(1.0, 0.0, 0.0, 0.0) * base_weight;
		} else {
			vec3 gain = OUTPUT_IS_SRGB ? pow(soil_color_gain, vec3(0.455)) : soil_color_gain;
			add_surface(result, projection, geometry_normal, base_weight, soil_albedo, soil_albedo, vec4(gain, 0.0), vec3(0.4), vec3(0.0), 1.0, vec4(1.0, 0.0, 1.0, 0.0), vec3(0.0, 1.0, 0.0), vec2(0.0), vec4(0.92, 0.0, 0.25, 0.0), vec4(0.0) TERRAIN_MAPS_FALLBACK);
		}
		add_surface(result, projection, geometry_normal, rock_weight, auto_rock_albedo, auto_rock_normal, auto_rock_tint, auto_rock_uv_scale, auto_rock_uv_offset, auto_rock_normal_strength, auto_rock_flags, auto_rock_plane_uv, auto_rock_normal_options, auto_rock_pbr, auto_rock_response TERRAIN_MAPS_auto_rock);
		add_surface(result, projection, geometry_normal, mud_weight, auto_mud_albedo, auto_mud_normal, auto_mud_tint, auto_mud_uv_scale, auto_mud_uv_offset, auto_mud_normal_strength, auto_mud_flags, auto_mud_plane_uv, auto_mud_normal_options, auto_mud_pbr, auto_mud_response TERRAIN_MAPS_auto_mud);
		add_surface(result, projection, geometry_normal, cover_weight, auto_cover_albedo, auto_cover_normal, auto_cover_tint, auto_cover_uv_scale, auto_cover_uv_offset, auto_cover_normal_strength, auto_cover_flags, auto_cover_plane_uv, auto_cover_normal_options, auto_cover_pbr, auto_cover_response TERRAIN_MAPS_auto_cover);

		if (terrain_auto_enabled && automatic_budget > 0.0) {
			float variation = clamp(mix(broad, detail, 0.22) * 1.4 - 0.2, 0.0, 1.0);
			vec3 tone = mix(vec3(0.67, 0.73, 0.72), vec3(1.25, 1.17, 1.04), variation);
			float bank_wetness = wetness * mud_weight / automatic_budget;
			vec3 color_gain = mix(vec3(1.0), tone, terrain_macro_variation) * mix(vec3(1.0), vec3(0.68, 0.76, 0.81), bank_wetness);
			result.albedo = regional_albedo + (result.albedo - regional_albedo) * color_gain;
			result.pbr.x -= wetness * mud_weight * 0.18;
		}
	}

	add_surface(result, projection, geometry_normal, manual.x, paint_layer_1_albedo, paint_layer_1_normal, paint_layer_1_tint, paint_layer_1_uv_scale, paint_layer_1_uv_offset, paint_layer_1_normal_strength, paint_layer_1_flags, paint_layer_1_plane_uv, paint_layer_1_normal_options, paint_layer_1_pbr, paint_layer_1_response TERRAIN_MAPS_paint_layer_1);
	add_surface(result, projection, geometry_normal, manual.y, paint_layer_2_albedo, paint_layer_2_normal, paint_layer_2_tint, paint_layer_2_uv_scale, paint_layer_2_uv_offset, paint_layer_2_normal_strength, paint_layer_2_flags, paint_layer_2_plane_uv, paint_layer_2_normal_options, paint_layer_2_pbr, paint_layer_2_response TERRAIN_MAPS_paint_layer_2);
	add_surface(result, projection, geometry_normal, manual.z, paint_layer_3_albedo, paint_layer_3_normal, paint_layer_3_tint, paint_layer_3_uv_scale, paint_layer_3_uv_offset, paint_layer_3_normal_strength, paint_layer_3_flags, paint_layer_3_plane_uv, paint_layer_3_normal_options, paint_layer_3_pbr, paint_layer_3_response TERRAIN_MAPS_paint_layer_3);
	// Named target surfaces.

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

	ALBEDO = result.albedo;
	ROUGHNESS = clamp(result.pbr.x, 0.045, 1.0);
	METALLIC = clamp(result.pbr.y, 0.0, 1.0);
	SPECULAR = terrain_direct_specular_enabled ? clamp(result.pbr.z, 0.0, 1.0) : 0.0;
	AO = clamp(result.ao, 0.0, 1.0);
	AO_LIGHT_AFFECT = result.ao_light_affect;
#ifdef TERRAIN_USE_DYNAMIC_SKY
	vec3 world_position = (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec3 world_geometry_normal = normalize(MODEL_NORMAL_MATRIX * geometry_normal);
	APPLY_TERRAIN_WEATHER(world_position, world_geometry_normal, vec4(result.pbr.w, result.deposits, result.pbr.w));
#endif
#ifdef TERRAIN_KIT_CELL_BORDERS
	// Both overlays share the Kit variant. Draw the yellow cell grid last
	// so it remains legible over regions, independent of either toggle.
	if (kit_region_overlay_enabled) {
		vec4 kit_tint = texture(kit_region_overlay, UV * kit_region_uv.xy + kit_region_uv.zw);
		// Borders are rasterized from the editable polygons. A colour or
		// falloff gradient alone must never create a white line.
		if (kit_rule_diagnostic) {
			// At full opacity the measurement is independent of underlying
			// paint, snow and direct light. Ordinary region tints stay lit.
			ALBEDO *= 1.0 - kit_tint.a;
			SPECULAR *= 1.0 - kit_tint.a;
			METALLIC *= 1.0 - kit_tint.a;
			EMISSION = mix(EMISSION, kit_tint.rgb, kit_tint.a);
		} else {
			ALBEDO = mix(ALBEDO, kit_tint.rgb, kit_tint.a);
			EMISSION += kit_tint.rgb * (0.55 * kit_tint.a);
		}
	}
	// UVs are partition-local metres. Integer dash counts keep the pattern
	// continuous across streaming partitions and floating-origin changes.
	if (kit_cell_border_size > 0.0) {
		vec2 cell_uv = UV / kit_cell_border_size;
		vec2 pixel = max(fwidth(cell_uv), vec2(0.0000001));
		vec2 edge = abs(fract(cell_uv + 0.5) - 0.5) / pixel;
		float count = max(1.0, round(kit_cell_border_size / 1.5));
		vec2 phase = abs(fract(cell_uv.yx * count + 0.5) - 0.5);
		vec2 span = pixel.yx * count;
		vec2 aa = clamp(span * 0.5, vec2(0.005), vec2(0.16));
		vec2 dash = 1.0 - smoothstep(vec2(0.31) - aa, vec2(0.31) + aa, phase);
		dash = mix(dash, vec2(0.68), smoothstep(vec2(0.20), vec2(0.55), span));
		vec2 line = (1.0 - smoothstep(vec2(0.36), vec2(1.25), edge)) * dash;
		vec2 halo = (1.0 - smoothstep(vec2(1.0), vec2(2.0), edge)) * dash;
		float core = max(line.x, line.y);
		ALBEDO = mix(ALBEDO, vec3(0.02, 0.012, 0.0), max(halo.x, halo.y) * 0.7);
		ALBEDO = mix(ALBEDO, vec3(1.0, 0.82, 0.025), core);
		EMISSION += vec3(1.0, 0.78, 0.005) * core;
	}
#endif
}
)";

struct TerrainMaterialInput {
	Ref<Texture2D> albedo;
	Ref<Texture2D> normal;
	Color tint = Color(1, 1, 1, 0);
	Vector3 uv_scale = Vector3(0.4, 0.4, 0.4);
	Vector3 uv_offset;
	Vector3 plane_uv = Vector3(0.0, 1.0, 0.0);
	Vector2 normal_options;
	real_t normal_strength = 1.0;
	bool automatic_relief = false;
	TerrainSnowMode snow_mode = TERRAIN_SNOW_NONE;
	Ref<Texture2D> ao;
	Ref<Texture2D> roughness_map;
	Ref<Texture2D> metallic_map;
	Vector3 map_channels = Vector3(DISABLED_MAP, DISABLED_MAP, DISABLED_MAP);
	real_t ao_light_affect = 0.0;
	Vector4 response = Vector4(1, 1, 55, 35);
	Vector4 pbr = Vector4(0.92, 0.0, 0.35, 0.0);
	bool orm = false;
};

String surface_prefix(int p_slot) {
	return p_slot < SURFACE_SLOTS ? String(SURFACE_NAMES[p_slot]) : vformat("paint_named_%d", p_slot - SURFACE_SLOTS);
}

StringName surface_parameter(int p_slot, const char *p_suffix) {
	return StringName(surface_prefix(p_slot) + p_suffix);
}

String surface_shader_uniforms(const String &prefix) {
		String code;
		code += "uniform sampler2D " + prefix + "_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform sampler2D " + prefix + "_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform vec4 " + prefix + "_tint : source_color = vec4(1.0, 1.0, 1.0, 0.0);\n";
		code += "uniform vec3 " + prefix + "_uv_scale = vec3(0.4);\n";
		code += "uniform vec3 " + prefix + "_uv_offset = vec3(0.0);\n";
		code += "uniform float " + prefix + "_normal_strength = 1.0;\n";
		code += "uniform vec4 " + prefix + "_flags = vec4(0.0);\n";
		code += "uniform vec3 " + prefix + "_plane_uv = vec3(0.0, 1.0, 0.0);\n";
		code += "uniform vec2 " + prefix + "_normal_options = vec2(0.0);\n";
		code += "uniform vec4 " + prefix + "_response = vec4(1.0, 1.0, 55.0, 35.0);\n";
		code += "uniform vec4 " + prefix + "_pbr = vec4(0.92, 0.0, 0.35, 0.0);\n";
		code += "#ifdef TERRAIN_SURFACE_MAPS\n";
		code += "uniform sampler2D " + prefix + "_ao : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform sampler2D " + prefix + "_roughness_map : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform sampler2D " + prefix + "_metallic_map : hint_default_white, filter_linear_mipmap_anisotropic, repeat_enable;\n";
		code += "uniform vec4 " + prefix + "_pbr_channels = vec4(-1.0, -1.0, -1.0, 0.0);\n";
		code += "uniform float " + prefix + "_ao_light_affect = 0.0;\n";
		code += "#define TERRAIN_MAPS_" + prefix + " , " + prefix + "_ao, " + prefix + "_roughness_map, " + prefix + "_metallic_map, " + prefix + "_pbr_channels, " + prefix + "_ao_light_affect\n";
		code += "#else\n#define TERRAIN_MAPS_" + prefix + "\n#endif\n";
		return code;
}

String ground_shader_code() {
	String code = GROUND_SHADER_HEADER;
	if (ResourceLoader::exists(TERRAIN_WEATHER_INCLUDE)) {
		code += "#define TERRAIN_USE_DYNAMIC_SKY\n";
		code += String("#include \"") + TERRAIN_WEATHER_INCLUDE + "\"\n";
	}
	code += TERRAIN_LOD_UNIFORMS;
	code += R"(
#ifdef TERRAIN_SURFACE_MAPS
#define TERRAIN_MAPS_FALLBACK , soil_albedo, soil_albedo, soil_albedo, vec4(-1.0, -1.0, -1.0, 0.0), 0.0
#else
#define TERRAIN_MAPS_FALLBACK
#endif
)";
	for (const char *name : SURFACE_NAMES) {
		code += surface_shader_uniforms(name);
	}
	code += GROUND_SHADER_BODY;
	code += TERRAIN_LOD_VERTEX;
	code += GROUND_SHADER_SURFACE;
	code += CRIMSON_TERRAIN_PROFILE_SHADER;
	code += GROUND_SHADER_FRAGMENT;
	return code;
}

bool has_ground_snow_shader(const String &p_code) {
	return p_code.contains(TERRAIN_SNOW_DEFINE);
}

String enable_ground_snow_shader(const String &p_code) {
	return has_ground_snow_shader(p_code) ? p_code :
			p_code.replace("shader_type spatial;\n", String("shader_type spatial;\n") + TERRAIN_SNOW_DEFINE);
}

String named_ground_shader_code(const String &p_base_code, int p_extra_layers) {
	String uniforms = "uniform sampler2DArray terrain_named_weights : filter_linear, repeat_disable;\nuniform vec4 terrain_named_weight_uv;\n";
	String weight_fetch = "vec2 named_uv = UV * terrain_named_weight_uv.xy + terrain_named_weight_uv.zw;\n"
						  "vec4 named_primary = texture(terrain_named_weights, vec3(named_uv, 0.0));\n"
						  "vec3 manual = named_primary.rgb;\n";
	String weight_sum = "float manual_sum = dot(manual, vec3(1.0));\n";
	String normalized = "float total_weight = max(manual_sum + named_primary.a, 1.0);\nmanual /= total_weight;\n";
	String surfaces;
	for (int index = 0; index < p_extra_layers; ++index) {
		const String prefix = surface_prefix(SURFACE_SLOTS + index);
		const String weight = prefix + "_weight";
		const String atlas_channel = String::chr("rgba"[index % 4]);
		uniforms += surface_shader_uniforms(prefix);
		weight_fetch += vformat("float %s = texture(terrain_named_weights, vec3(named_uv, %d.0)).%s;\n", weight, 1 + index / 4, atlas_channel);
		weight_sum += "manual_sum += " + weight + ";\n";
		normalized += weight + " /= total_weight;\n";
		surfaces += "add_surface(result, projection, geometry_normal, " + weight + ", " + prefix + "_albedo, " + prefix + "_normal, " + prefix + "_tint, " +
				prefix + "_uv_scale, " + prefix + "_uv_offset, " + prefix + "_normal_strength, " + prefix + "_flags, " +
				prefix + "_plane_uv, " + prefix + "_normal_options, " + prefix + "_pbr, " + prefix + "_response TERRAIN_MAPS_" + prefix + ");\n";
	}
	String code = p_base_code;
	code = code.replace("void fragment() {", uniforms + "void fragment() {");
	code = code.replace("vec3 manual = fine_paint_enabled ? texture(fine_paint_mask, UV * fine_paint_uv.xy + fine_paint_uv.zw).rgb : COLOR.rgb * (1.0 - COLOR.a);", weight_fetch);
	code = code.replace("float manual_sum = dot(manual, vec3(1.0));", weight_sum);
	code = code.replace("manual /= max(manual_sum, 1.0);", normalized);
	code = code.replace("float automatic_budget = max(0.0, 1.0 - manual_sum);", "float automatic_budget = 1.0 - manual_sum / total_weight;");
	code = code.replace("// Named target surfaces.", surfaces);
	return code;
}

const String &default_ground_shader_code() {
	static const String code = ground_shader_code();
	return code;
}

Mutex ground_shaders_mutex;
HashMap<String, HashMap<int, Ref<Shader>>> ground_shaders;

Ref<Shader> get_ground_shader(const String &p_base_code, int p_named_layers = 0) {
	MutexLock lock(ground_shaders_mutex);
	Ref<Shader> &shader = ground_shaders[p_base_code][p_named_layers];
	if (shader.is_null()) {
		shader.instantiate();
		shader->set_code(p_named_layers == 0 ? p_base_code : named_ground_shader_code(p_base_code, p_named_layers));
	}
	return shader;
}

Ref<Shader> get_named_base_shader(const Ref<ShaderMaterial> &p_material) {
	const StringName key = SNAME("_crimson_named_target_base_shader");
	return p_material->has_meta(key) ? Ref<Shader>(p_material->get_meta(key)) : Ref<Shader>();
}

void bind_surface(const Ref<ShaderMaterial> &p_material, int p_slot, const TerrainMaterialInput &p_inputs) {
	p_material->set_shader_parameter(surface_parameter(p_slot, "_albedo"), p_inputs.albedo.is_valid() ? Variant(p_inputs.albedo) : Variant());
	p_material->set_shader_parameter(surface_parameter(p_slot, "_normal"), p_inputs.normal.is_valid() ? Variant(p_inputs.normal) : Variant());
	p_material->set_shader_parameter(surface_parameter(p_slot, "_tint"), p_inputs.tint);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_uv_scale"), p_inputs.uv_scale);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_uv_offset"), p_inputs.uv_offset);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_normal_strength"), p_inputs.normal_strength);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_flags"), Vector4(p_inputs.albedo.is_valid(), p_inputs.normal.is_valid(), p_inputs.automatic_relief, p_inputs.snow_mode));
	p_material->set_shader_parameter(surface_parameter(p_slot, "_plane_uv"), p_inputs.plane_uv);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_normal_options"), p_inputs.normal_options);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_response"), p_inputs.response);
	p_material->set_shader_parameter(surface_parameter(p_slot, "_pbr"), p_inputs.pbr);
	if (RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus") {
		p_material->set_shader_parameter(surface_parameter(p_slot, "_ao"), p_inputs.ao.is_valid() ? Variant(p_inputs.ao) : Variant());
		p_material->set_shader_parameter(surface_parameter(p_slot, "_roughness_map"), p_inputs.roughness_map.is_valid() ? Variant(p_inputs.roughness_map) : Variant());
		p_material->set_shader_parameter(surface_parameter(p_slot, "_metallic_map"), p_inputs.metallic_map.is_valid() ? Variant(p_inputs.metallic_map) : Variant());
		p_material->set_shader_parameter(surface_parameter(p_slot, "_pbr_channels"), Vector4(p_inputs.map_channels.x, p_inputs.map_channels.y, p_inputs.map_channels.z, p_inputs.orm));
		p_material->set_shader_parameter(surface_parameter(p_slot, "_ao_light_affect"), p_inputs.ao_light_affect);
	}
}

bool is_albedo_uniform(const StringName &p_name) {
	return p_name == SNAME("terrain_albedo") || p_name == SNAME("albedo_texture") || p_name == SNAME("texture_albedo") || p_name == SNAME("diffuse_map");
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
			if (uniform.name == SNAME("terrain_albedo") || uniform.name == SNAME("diffuse_map")) {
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

bool get_shader_bool(const Ref<ShaderMaterial> &p_material, const StringName &p_name) {
	const Variant value = get_shader_value(p_material, p_name);
	return value.get_type() == Variant::BOOL && bool(value);
}

Color get_shader_color(const Ref<ShaderMaterial> &p_material, const StringName &p_name) {
	const Variant value = get_shader_value(p_material, p_name);
	if (value.get_type() == Variant::COLOR) {
		return value;
	}
	if (value.get_type() == Variant::VECTOR4) {
		const Vector4 color = value;
		return Color(color.x, color.y, color.z, color.w);
	}
	return Color(1, 1, 1);
}

TerrainMaterialInput read_diffuse_gloss_material(const Ref<ShaderMaterial> &p_material) {
	TerrainMaterialInput result;
	result.albedo = get_shader_texture(p_material, SNAME("diffuse_map"));
	result.normal = get_shader_texture(p_material, SNAME("normal_map"));
	result.tint = get_shader_color(p_material, SNAME("diffuse_color"));
	result.tint.a = 0.0;
	read_shader_scalar(p_material, SNAME("normal_strength"), result.normal_strength);
	result.normal_strength = Math::is_finite(result.normal_strength) ? MAX(result.normal_strength, real_t(0.0)) : 1.0;
	result.normal_options = Vector2(get_shader_bool(p_material, SNAME("normal_use_rgb")), get_shader_bool(p_material, SNAME("normal_flip_y")));
	result.automatic_relief = get_shader_bool(p_material, SNAME("normal_from_diffuse"));

	const Variant scale = get_shader_value(p_material, SNAME("uv_scale"));
	const Variant offset = get_shader_value(p_material, SNAME("uv_offset"));
	const Vector2 uv_scale = scale.get_type() == Variant::VECTOR2 ? Vector2(scale) : Vector2(1.0, 1.0);
	const Vector2 uv_offset = offset.get_type() == Variant::VECTOR2 ? Vector2(offset) : Vector2();
	result.uv_scale = Vector3(uv_scale.x, uv_scale.y, uv_scale.y);
	result.uv_offset = Vector3(uv_offset.x, uv_offset.y, uv_offset.y);
	real_t uv_rotation = 0.0;
	read_shader_scalar(p_material, SNAME("uv_rotation"), uv_rotation);
	uv_rotation = Math::is_finite(uv_rotation) ? uv_rotation : 0.0;
	result.plane_uv = Vector3(1.0, Math::cos(uv_rotation), Math::sin(uv_rotation));

	if (result.automatic_relief) {
		result.normal.unref();
	}
	// Approximate the original Blinn exponent with GGX perceptual roughness.
	real_t exponent = 30.0;
	read_shader_scalar(p_material, SNAME("gloss_exponent"), exponent);
	exponent = Math::is_finite(exponent) ? MAX(exponent, real_t(1.0)) : 30.0;
	result.pbr.x = Math::sqrt(Math::sqrt(2.0 / (exponent + 2.0)));
	real_t strength = 1.0;
	read_shader_scalar(p_material, SNAME("gloss_strength"), strength);
	result.pbr.z = Math::is_finite(strength) ? CLAMP(strength * 0.5, 0.0, 1.0) : 0.5;
	return result;
}

void read_standard_surface_maps(const Ref<BaseMaterial3D> &p_material, TerrainMaterialInput &r_inputs) {
	r_inputs.ao = p_material->get_texture(BaseMaterial3D::TEXTURE_ORM);
	r_inputs.orm = r_inputs.ao.is_valid();
	if (!r_inputs.orm) {
		if (p_material->get_feature(BaseMaterial3D::FEATURE_AMBIENT_OCCLUSION)) {
			r_inputs.ao = p_material->get_texture(BaseMaterial3D::TEXTURE_AMBIENT_OCCLUSION);
			if (r_inputs.ao.is_valid()) {
				r_inputs.map_channels.x = p_material->get_ao_texture_channel();
			}
		}
		r_inputs.roughness_map = p_material->get_texture(BaseMaterial3D::TEXTURE_ROUGHNESS);
		if (r_inputs.roughness_map.is_valid()) {
			r_inputs.map_channels.y = p_material->get_roughness_texture_channel();
		}
		r_inputs.metallic_map = p_material->get_texture(BaseMaterial3D::TEXTURE_METALLIC);
		if (r_inputs.metallic_map.is_valid()) {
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
		result.tint.a = 0.0;
		result.uv_scale = standard->get_uv1_scale();
		result.uv_offset = standard->get_uv1_offset();
		if (standard->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING)) {
			result.normal = standard->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
		}
		result.normal_strength = standard->get_normal_scale();
		result.automatic_relief = result.normal.is_null() && (standard->has_meta(SNAME("crimson_legacy_ground_texture")) ||
				bool(standard->get_meta(SNAME("crimson_terrain_normal_from_diffuse"), false)));
		if (bool(standard->get_meta(SNAME("crimson_terrain_snow_surface"), false))) {
			result.snow_mode = result.albedo.is_valid() && bool(standard->get_meta(SNAME("crimson_terrain_snow_from_albedo_alpha"), false)) ?
					TERRAIN_SNOW_ALBEDO_ALPHA : TERRAIN_SNOW_FULL;
		}
		const Ref<WeatherMaterial3D> weather = p_material;
		const real_t rotation = weather.is_valid() ? -weather->get_uv1_rotation() : 0.0;
		result.plane_uv = Vector3(!standard->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR) || rotation != 0.0, Math::cos(rotation), Math::sin(rotation));
		result.pbr = Vector4(standard->get_roughness(), standard->get_metallic(),
				standard->get_specular_mode() == BaseMaterial3D::SPECULAR_DISABLED ? 0.0 : standard->get_specular(),
				weather.is_valid() && weather->is_weather_enabled());
		result.response = DreadMaterial3D::response_for(standard.ptr());
		read_standard_surface_maps(standard, result);
		return result;
	}

	const Ref<ShaderMaterial> shader_material = p_material;
	if (shader_material.is_null()) {
		return result;
	}
	const StringName albedo_uniform = get_shader_albedo_uniform(shader_material);
	if (albedo_uniform == SNAME("diffuse_map")) {
		return read_diffuse_gloss_material(shader_material);
	}
	result.albedo = get_shader_texture(shader_material, albedo_uniform);
	result.normal = get_shader_texture(shader_material, SNAME("terrain_normal"));
	if (result.normal.is_null()) {
		result.normal = get_shader_texture(shader_material, SNAME("normal_texture"));
	}
	if (result.normal.is_null()) {
		result.normal = get_shader_texture(shader_material, SNAME("texture_normal"));
	}
	result.tint = get_shader_color(shader_material, SNAME("terrain_color"));
	result.tint.a = 0.0;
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
	read_shader_scalar(shader_material, SNAME("terrain_normal_strength"), result.normal_strength);
	read_shader_scalar(shader_material, SNAME("terrain_ao_light_affect"), result.ao_light_affect);
	result.ao = get_shader_texture(shader_material, SNAME("terrain_ao_texture"));
	result.map_channels.x = get_shader_map_channel(shader_material, result.ao, SNAME("terrain_ao_channel"));
	result.roughness_map = get_shader_texture(shader_material, SNAME("terrain_roughness_texture"));
	result.map_channels.y = get_shader_map_channel(shader_material, result.roughness_map, SNAME("terrain_roughness_channel"));
	result.metallic_map = get_shader_texture(shader_material, SNAME("terrain_metallic_texture"));
	result.map_channels.z = get_shader_map_channel(shader_material, result.metallic_map, SNAME("terrain_metallic_channel"));
	read_shader_scalar(shader_material, SNAME("terrain_roughness"), result.pbr.x);
	read_shader_scalar(shader_material, SNAME("terrain_metallic"), result.pbr.y);
	read_shader_scalar(shader_material, SNAME("terrain_specular"), result.pbr.z);
	return result;
}

void bind_paint_enabled(const Ref<ShaderMaterial> &p_material, const bool *p_enabled) {
	p_material->set_shader_parameter(SNAME("paint_base_enabled"), p_enabled[0]);
	p_material->set_shader_parameter(SNAME("paint_layers_enabled"), Vector3(p_enabled[1], p_enabled[2], p_enabled[3]));
}

Ref<ShaderMaterial> get_ground_specular_pass(const Ref<ShaderMaterial> &p_material) {
	const Ref<ShaderMaterial> pass = p_material->get_next_pass();
	return pass.is_valid() && pass->has_meta(SNAME("_crimson_ground_specular_pass")) ? pass : Ref<ShaderMaterial>();
}

void bind_ground_inputs(const Ref<ShaderMaterial> &p_material,
		const TerrainMaterialInput *p_inputs, const bool *p_slots_enabled, bool p_auto_enabled,
		Vector2 p_slope_degrees, bool p_rock_elevation_enabled, Vector2 p_rock_elevation, real_t p_shore_height, real_t p_water_level, bool p_water_enabled,
		const CrimsonGroundAutoPattern &p_pattern, Vector4 p_height_from_alpha) {
	bind_paint_enabled(p_material, p_slots_enabled);
	p_material->set_shader_parameter(SNAME("terrain_auto_enabled"), p_auto_enabled);
	p_material->set_shader_parameter(SNAME("terrain_slope_angles"), p_slope_degrees);
	p_material->set_shader_parameter(SNAME("terrain_rock_elevation_enabled"), p_rock_elevation_enabled);
	p_material->set_shader_parameter(SNAME("terrain_rock_elevation"), p_rock_elevation);
	p_material->set_shader_parameter(SNAME("terrain_water_enabled"), p_water_enabled);
	p_material->set_shader_parameter(SNAME("terrain_water_level"), p_water_level);
	p_material->set_shader_parameter(SNAME("terrain_shore_height"), p_shore_height);
	p_material->set_shader_parameter(SNAME("auto_rock_enabled"), p_slots_enabled[4]);
	p_material->set_shader_parameter(SNAME("auto_mud_enabled"), p_slots_enabled[5]);
	p_material->set_shader_parameter(SNAME("auto_cover_enabled"), p_slots_enabled[6]);
	p_material->set_shader_parameter(SNAME("terrain_cover_amount"), p_pattern.cover_amount);
	p_material->set_shader_parameter(SNAME("terrain_pattern_scale"), p_pattern.pattern_scale);
	p_material->set_shader_parameter(SNAME("terrain_transition_breakup"), p_pattern.transition_breakup);
	p_material->set_shader_parameter(SNAME("terrain_macro_variation"), p_pattern.macro_variation);
	p_material->set_shader_parameter(SNAME("terrain_far_blend"), p_pattern.far_blend);
	p_material->set_shader_parameter(SNAME("terrain_height_blend"), p_pattern.height_blend);
	p_material->set_shader_parameter(SNAME("terrain_height_from_alpha"), p_height_from_alpha);
	for (int slot = 0; slot < SURFACE_SLOTS; ++slot) {
		bind_surface(p_material, slot, p_inputs[slot]);
	}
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

bool crimson_terrain_ground_has_snow(const Ref<ShaderMaterial> &p_material) {
	const Ref<Shader> shader = p_material.is_valid() ? p_material->get_shader() : Ref<Shader>();
	return shader.is_valid() && has_ground_snow_shader(shader->get_code());
}

Ref<ShaderMaterial> create_crimson_terrain_ground_material() {
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_name("Crimson Ground");
	material->set_shader(get_ground_shader(default_ground_shader_code()));

	material->set_shader_parameter(SNAME("soil_albedo"), load_ground_albedo());
	return material;
}

void release_crimson_terrain_ground_shaders() {
	MutexLock lock(ground_shaders_mutex);
	ground_shaders.clear();
}

#ifdef TOOLS_ENABLED
void set_crimson_terrain_kit_borders(const Ref<ShaderMaterial> &p_ground, float p_size) {
	if (p_ground.is_valid()) {
		// Keep the preview variant mounted even when hidden. Toggling only updates a uniform.
		p_ground->set_meta(SNAME("_terrain_kit_borders"), p_size);
		p_ground->set_shader_parameter(SNAME("kit_cell_border_size"), p_size);
	}
}

Ref<Shader> create_crimson_terrain_visualization_shader(bool p_wireframe) {
	String code = "shader_type spatial;\nrender_mode unshaded, fog_disabled, depth_draw_never";
	if (p_wireframe) {
		code += ", wireframe";
	}
	code += ";\n";
	code += TERRAIN_LOD_UNIFORMS;
	code += R"(
varying vec3 authored_normal;
varying float authored_height;
uniform bool terrain_visibility_enabled = false;
uniform sampler2D terrain_visibility_mask : filter_linear, repeat_disable;
uniform vec4 terrain_visibility_uv;
uniform sampler2D landscape_diagnostic_map : filter_linear, repeat_disable;
uniform vec4 landscape_diagnostic_uv;
uniform bool landscape_diagnostic_density = false;
)";
	if (!p_wireframe) {
		code += R"(
#define TERRAIN_DIAGNOSTIC_LOD
varying flat float landscape_active_geometry_lod;
uniform bool landscape_diagnostic_lod = false;
uniform float landscape_diagnostic_base_lod = 0.0;
uniform bool landscape_diagnostic_usage = false;
uniform vec4 landscape_diagnostic_usage_area;
uniform int landscape_diagnostic_component_vertices = 64;
uniform bool landscape_diagnostic_contribution = false;

vec3 landscape_lod_color() {
	const vec3 palette[8] = vec3[8](
		vec3(1.0, 1.0, 1.0), vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, 1.0),
		vec3(1.0, 1.0, 0.0), vec3(1.0, 0.0, 1.0), vec3(0.0, 1.0, 1.0), vec3(0.5, 0.0, 0.5)
	);
	return palette[clamp(int(landscape_active_geometry_lod), 0, 7)] * 0.2;
}

float landscape_usage_count(vec2 local, int count) {
	const int glyph_masks[10] = int[10](31599, 29850, 29671, 31207, 18925, 31183, 31695, 18727, 31727, 31215);
	int digits = count < 10 ? 1 : (count < 100 ? 2 : 3);
	int width = 4 * digits - 1;
	vec2 digit_uv = (fract(local * 2.0) - vec2(0.5)) * vec2(4.0, 2.0) + vec2(0.5);
	if (any(lessThan(digit_uv, vec2(0.0))) || any(greaterThanEqual(digit_uv, vec2(1.0)))) {
		return 0.0;
	}
	ivec2 at = ivec2(floor(digit_uv * vec2(float(width), 5.0)));
	int column = at.x % 4;
	if (column == 3) {
		return 0.0;
	}
	int digit_index = digits - 1 - at.x / 4;
	int place = digit_index == 2 ? 100 : (digit_index == 1 ? 10 : 1);
	int digit = (count / place) % 10;
	return float((glyph_masks[digit] >> (at.y * 3 + column)) & 1);
}

vec3 landscape_usage_color(vec2 patch_uv) {
	const int colors_per_component = 17;
	vec2 component = patch_uv * landscape_diagnostic_usage_area.zw;
	ivec2 at = clamp(ivec2(floor(component)), ivec2(0), ivec2(landscape_diagnostic_usage_area.zw) - ivec2(1));
	vec2 local = clamp(component - vec2(at), vec2(0.0), vec2(1.0));
	ivec2 texel = ivec2(at.x * colors_per_component, at.y);
	int count = int(round(texelFetch(landscape_diagnostic_map, texel, 0).r * 255.0));
	float vertices = float(landscape_diagnostic_component_vertices);
	vec2 core = local * ((vertices - 1.0) / vertices);
	float edge = 1.0 / vertices;
	vec3 color = vec3(0.0);
	if (count > 0 && min(core.x, core.y) > edge && max(core.x, core.y) < 1.0 - edge) {
		ivec2 grid = at + ivec2(landscape_diagnostic_usage_area.xy);
		float across = ((grid.x ^ grid.y) & 1) == 0 ? 1.0 - core.y : core.x;
		int stripe = min(clamp(int(floor(across * float(count))), 0, count - 1), colors_per_component - 2);
		color = texelFetch(landscape_diagnostic_map, texel + ivec2(stripe + 1, 0), 0).rgb * 0.5;
	}
	return color + vec3(landscape_usage_count(core, count));
}
)";
	}
	code += TERRAIN_LOD_VERTEX;
	code += R"(
void fragment() {
	if (terrain_visibility_enabled) {
		vec2 coverage_uv = UV * terrain_visibility_uv.xy + terrain_visibility_uv.zw;
		if (all(greaterThanEqual(coverage_uv, vec2(0.0))) && all(lessThanEqual(coverage_uv, vec2(1.0))) &&
				texture(terrain_visibility_mask, coverage_uv).r > (2.0 / 3.0)) {
			discard;
		}
	}
)";
	if (p_wireframe) {
		code += R"(
	ALBEDO = vec3(0.10, 0.49, 1.0);
	ALPHA = 0.9;
}
)";
	} else {
		code += R"(
	vec2 coverage_uv = UV * landscape_diagnostic_uv.xy + landscape_diagnostic_uv.zw;
	ALPHA = 1.0;
	if (landscape_diagnostic_lod) {
		ALBEDO = landscape_lod_color();
	} else if (landscape_diagnostic_usage) {
		ALBEDO = landscape_usage_color(coverage_uv);
	} else if (landscape_diagnostic_contribution) {
		ALBEDO = vec3(1.0, 0.157705, 0.0);
		ALPHA = texture(landscape_diagnostic_map, coverage_uv).r;
	} else if (landscape_diagnostic_density) {
		ivec2 dimensions = textureSize(landscape_diagnostic_map, 0);
		ivec2 at = clamp(ivec2(floor(coverage_uv * vec2(dimensions))), ivec2(0), dimensions - ivec2(1));
		ALBEDO = texelFetch(landscape_diagnostic_map, at, 0).rgb;
	} else {
		ALBEDO = texture(landscape_diagnostic_map, coverage_uv).rgb;
	}
}
)";
	}
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(code);
	return shader;
}
#endif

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

void configure_crimson_terrain_ground_material(const Ref<ShaderMaterial> &p_material,
		const TypedArray<Material> &p_materials, bool p_auto_enabled, const Ref<Material> &p_rock, const Ref<Material> &p_mud,
		Vector2 p_slope_degrees, bool p_rock_elevation_enabled, Vector2 p_rock_elevation, real_t p_shore_height, real_t p_water_level, bool p_water_enabled,
		const CrimsonGroundAutoPattern &p_pattern, bool p_include_specular) {
	ERR_FAIL_COND(p_material.is_null());
	const Ref<ShaderMaterial> old_highlight = get_ground_specular_pass(p_material);
	if (old_highlight.is_valid()) {
		p_material->set_next_pass(old_highlight->get_next_pass());
	}
	TerrainMaterialInput inputs[SURFACE_SLOTS];
	bool enabled[SURFACE_SLOTS] = {};
	Ref<Material> materials[SURFACE_SLOTS];
	for (int slot = 0; slot < PAINT_SLOTS && slot < p_materials.size(); ++slot) {
		materials[slot] = p_materials[slot];
	}
	if (p_auto_enabled) {
		materials[4] = p_rock;
		materials[5] = p_mud;
		materials[6] = p_pattern.ground_cover;
	}
	bool has_snow = false;
	for (int slot = 0; slot < SURFACE_SLOTS; ++slot) {
		enabled[slot] = is_crimson_terrain_material_supported(materials[slot]);
		if (enabled[slot]) {
			inputs[slot] = read_material(materials[slot]);
			has_snow |= inputs[slot].snow_mode != TERRAIN_SNOW_NONE;
		}
	}
	const Ref<Shader> shader = p_material->get_shader();
	const String &base_code = default_ground_shader_code();
	String code = has_snow ? enable_ground_snow_shader(base_code) : base_code;
#ifdef TOOLS_ENABLED
	if (p_material->has_meta(SNAME("_terrain_kit_borders"))) {
		code = "#define TERRAIN_KIT_CELL_BORDERS\n" + code;
	}
	if (p_material->has_meta(SNAME("_terrain_live_preview"))) {
		code = "#define TERRAIN_LIVE_PREVIEW\n" + code;
	}
#endif
	const Ref<Shader> saved_base = get_named_base_shader(p_material);
	if (saved_base.is_valid()) {
		// Leave the current variant bound until the named layers are configured or cleared.
		if (saved_base->get_code() != code) {
			p_material->set_meta(SNAME("_crimson_named_target_base_shader"), get_ground_shader(code));
		}
	} else if (shader.is_null() || shader->get_code() != code) {
		p_material->set_shader(get_ground_shader(code));
	}
	const auto uses_height_alpha = [&](int p_slot) {
		return enabled[p_slot] && inputs[p_slot].albedo.is_valid() && bool(materials[p_slot]->get_meta(SNAME("crimson_terrain_height_alpha"), false));
	};
	const Vector4 height_from_alpha(uses_height_alpha(0), uses_height_alpha(4), uses_height_alpha(5), uses_height_alpha(6));
	bind_ground_inputs(p_material, inputs, enabled, p_auto_enabled, p_slope_degrees, p_rock_elevation_enabled, p_rock_elevation, p_shore_height, p_water_level, p_water_enabled,
			p_pattern, height_from_alpha);
#ifdef TOOLS_ENABLED
	if (p_material->has_meta(SNAME("_terrain_kit_borders"))) {
		p_material->set_shader_parameter(SNAME("kit_cell_border_size"), p_material->get_meta(SNAME("_terrain_kit_borders")));
	}
#endif
	p_material->set_shader_parameter(SNAME("terrain_direct_specular_enabled"), p_include_specular);
	const StringName weather_key = SNAME("crimson_terrain_weather_source");
	const Ref<WeatherMaterial3D> weather = materials[0];
	if (weather.is_valid() && weather->is_weather_enabled()) {
		p_material->set_meta(weather_key, weather);
	} else if (p_material->has_meta(weather_key)) {
		p_material->remove_meta(weather_key);
	}
}

void set_crimson_terrain_fine_paint_parameters(const Ref<ShaderMaterial> &p_material, const Ref<Texture2D> &p_mask, const Vector4 &p_uv) {
	p_material->set_shader_parameter(SNAME("fine_paint_mask"), p_mask);
	p_material->set_shader_parameter(SNAME("fine_paint_uv"), p_uv);
	p_material->set_shader_parameter(SNAME("fine_paint_enabled"), true);
}

void set_crimson_terrain_named_paint(const Ref<ShaderMaterial> &p_material, const TypedArray<Material> &p_layers, const Ref<Texture2DArray> &p_masks, const Vector4 &p_uv) {
	ERR_FAIL_COND(p_material.is_null() || p_layers.is_empty() || p_masks.is_null());
	const Ref<Shader> current = p_material->get_shader();
	ERR_FAIL_COND(current.is_null());
	const Ref<Shader> saved_base = get_named_base_shader(p_material);
	const Ref<Shader> base = saved_base.is_valid() ? saved_base : current;
	Vector<TerrainMaterialInput> inputs;
	ERR_FAIL_COND(inputs.resize(p_layers.size()) != OK);
	bool has_snow = has_ground_snow_shader(base->get_code());
	for (int index = 0; index < p_layers.size(); ++index) {
		inputs.write[index] = read_material(p_layers[index]);
		has_snow |= inputs[index].snow_mode != TERRAIN_SNOW_NONE;
	}
	const String base_code = has_snow ? enable_ground_snow_shader(base->get_code()) : base->get_code();
	const Ref<Shader> extended = get_ground_shader(base_code, p_layers.size());
	if (current != extended) {
		p_material->set_shader(extended);
	}
	if (saved_base.is_null()) {
		p_material->set_meta(SNAME("_crimson_named_target_base_shader"), base);
	}
	p_material->set_shader_parameter(SNAME("terrain_named_weights"), p_masks);
	p_material->set_shader_parameter(SNAME("terrain_named_weight_uv"), p_uv);
	for (int index = 0; index < p_layers.size(); ++index) {
		bind_surface(p_material, SURFACE_SLOTS + index, inputs[index]);
	}
}

void clear_crimson_terrain_named_paint(const Ref<ShaderMaterial> &p_material) {
	if (p_material.is_valid() && p_material->has_meta(SNAME("_crimson_named_target_base_shader"))) {
		const Ref<Shader> base = p_material->get_meta(SNAME("_crimson_named_target_base_shader"));
		const Ref<Shader> current = p_material->get_shader();
		if (base.is_valid() && current.is_valid() && current->get_code().contains("uniform sampler2DArray terrain_named_weights")) {
			p_material->set_shader(base);
		}
		p_material->set_shader_parameter(SNAME("terrain_named_weights"), Variant());
		p_material->remove_meta(SNAME("_crimson_named_target_base_shader"));
		if (p_material->has_meta(SNAME("_crimson_named_target_count"))) {
			p_material->remove_meta(SNAME("_crimson_named_target_count"));
		}
	}
}

#ifdef TOOLS_ENABLED
Ref<Image> CrimsonTerrainLiveSlopes::update(Vector2i p_cell, int p_segments, int p_cell_size, const PackedFloat32Array &p_heights, Vector2i p_grid) {
	const int tap = slope_filter_tap(p_segments, p_cell_size);
	const int intervals = MIN(p_segments, CRIMSON_TERRAIN_SLOPE_MASK_SEGMENTS);
	const Vector2i one(1, 1);
	const Vector2i origin = p_cell * p_segments;
	const Rect2i footprint = Rect2i(origin, one * (p_segments + 1)).grow(tap + 1).intersection(Rect2i(Vector2i(), p_grid));
	DEV_ASSERT(footprint.has_area() && p_heights.size() == p_grid.x * p_grid.y);
	const float *start = p_heights.ptr() + footprint.position.y * p_grid.x + footprint.position.x;
	Cell *cached = nullptr;
	for (Cell &entry : cells) {
		if (entry.cell == p_cell && entry.segments == p_segments && entry.cell_size == p_cell_size && entry.grid == p_grid && entry.mask.is_valid()) {
			cached = &entry;
			break;
		}
	}
	if (!cached) {
		// A flat surface has a zero mask. Seeding from a corner also keeps
		// the very first tiny edit of a new level local.
		cached = &cells[next];
		next = (next + 1) % CAPACITY;
		cached->cell = p_cell;
		cached->segments = p_segments;
		cached->cell_size = p_cell_size;
		cached->grid = p_grid;
		ERR_FAIL_COND_V(cached->source.resize(footprint.get_area()) != OK, Ref<Image>());
		cached->source.fill(*start);
		const int side = intervals + 1;
		PackedByteArray zeros;
		ERR_FAIL_COND_V(zeros.resize_initialized(side * side) != OK, Ref<Image>());
		cached->mask = Image::create_from_data(side, side, false, Image::FORMAT_R8, zeros);
	}

	// Compare the authoritative heights, including the derivative halo.
	// Undo, bulk writes and edits made while unloaded may have no brush bounds.
	Vector2i first = footprint.size;
	Vector2i last(-1, -1);
	float *previous = cached->source.ptrw();
	const size_t row_bytes = footprint.size.x * sizeof(float);
	for (int z = 0; z < footprint.size.y; ++z) {
		const float *row = start + z * p_grid.x;
		float *old = previous + z * footprint.size.x;
		if (std::memcmp(old, row, row_bytes) == 0) {
			continue;
		}
		int left = 0;
		int right = footprint.size.x - 1;
		while (left <= right && row[left] == old[left]) {
			++left;
		}
		while (right >= left && row[right] == old[right]) {
			--right;
		}
		std::memcpy(old, row, row_bytes);
		if (left <= right) {
			first = first.min(Vector2i(left, z));
			last = last.max(Vector2i(right, z));
		}
	}
	if (last.x < 0) {
		return cached->mask;
	}

	// A slope reads immediate neighbours, and each filtered sample reads
	// slopes one tap away. Round outwards to include both bilinear sources.
	const Vector2i offset = footprint.position - origin;
	const Vector2i halo = one * (tap + 1);
	first = (first + offset - halo).max(Vector2i()) * intervals / p_segments;
	last = ((last + offset + halo).min(one * p_segments) * intervals + one * (p_segments - 1)) / p_segments;
	const HeightSlopeSampler sampler{ p_heights.ptr(), p_grid.x, p_grid.y, real_t(p_cell_size) / p_segments, tap };
	const auto sample_slope = [&](int p_x, int p_z) { return sampler.slope(origin.x + p_x, origin.y + p_z); };
	cached->mask = make_slope_mask(p_segments, tap, sample_slope, false, cached->mask, Rect2i(first, last - first + one));
	return cached->mask;
}

bool Terrain::update_live_height_texture(Vector2i p_cell, const Ref<ShaderMaterial> &p_ground) const {
	if (!_has_height_data() || !_is_valid_cell(p_cell) || !p_ground->has_meta(SNAME("_terrain_live_preview")) || !supports_live_height_texture()) {
		return false;
	}
	const int side = height_segments_per_cell + 3;
	const Vector2i start = p_cell * height_segments_per_cell - Vector2i(1, 1);
	const int left = MAX(0, -start.x);
	const int top = MAX(0, -start.y);
	const int right = MIN(side, _sample_width() - start.x);
	const int bottom = MIN(side, _sample_depth() - start.y);
	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize(side * side * sizeof(float)) != OK, false);
	uint8_t *dst = pixels.ptrw();
	const float *src = heights.ptr();
	for (int z = 0; z < side; ++z) {
		const int row = CLAMP(z, top, bottom - 1);
		const float *first = src + (start.y + row) * _sample_width() + (start.x + left);
		if (left) {
			memcpy(dst, first, sizeof(float));
		}
		memcpy(dst + left * sizeof(float), first, (right - left) * sizeof(float));
		if (right < side) {
			memcpy(dst + right * sizeof(float), first + (right - left - 1), sizeof(float));
		}
		dst += side * sizeof(float);
	}
	const Ref<Image> image = Image::create_from_data(side, side, false, Image::FORMAT_RF, pixels);
	Ref<ImageTexture> texture = p_ground->get_shader_parameter(SNAME("terrain_lod_heightmap"));
	if (texture.is_valid() && texture->get_size() == image->get_size() && texture->get_format() == Image::FORMAT_RF) {
		texture->update(image);
	} else {
		texture = ImageTexture::create_from_image(image);
		p_ground->set_shader_parameter(SNAME("terrain_lod_heightmap"), texture);
		p_ground->set_shader_parameter(SNAME("edit_grid_spacing"), real_t(cell_size) / height_segments_per_cell);
		p_ground->set_shader_parameter(SNAME("edit_grid_bounds"), Vector4(left, top, right - 1, bottom - 1));
	}
	// A draft world default can be the only bound profile, without any regional masks.
	if (auto_material_enabled || auto_terrain_material.is_valid() || get_world_auto_material().is_valid() || int(p_ground->get_shader_parameter(SNAME("terrain_profile_count"))) > 0) {
		const Ref<Image> slope = sculpt_session ? sculpt_session->live_slopes.update(p_cell, height_segments_per_cell, cell_size, heights, Vector2i(_sample_width(), _sample_depth())) : _make_auto_slope_mask(p_cell);
		set_crimson_terrain_slope_mask(p_ground, slope, p_cell, cell_size);
	}
	configure_height_visibility_material(p_ground, Rect2i(p_cell, Vector2i(1, 1)));
	return true;
}
#endif

int Terrain::_get_auto_slope_sample_radius() const {
	return slope_filter_tap(height_segments_per_cell, cell_size) + 1;
}

Ref<Image> Terrain::_make_auto_slope_mask(Vector2i p_cell) const {
	if (!_has_height_data() || !_is_valid_cell(p_cell)) {
		return Ref<Image>();
	}
	const Vector2i origin = p_cell * height_segments_per_cell;
	const HeightSlopeSampler sampler{ heights.ptr(), _sample_width(), _sample_depth(),
		real_t(cell_size) / height_segments_per_cell, _get_auto_slope_sample_radius() - 1 };
	const auto sample_slope = [&](int p_x, int p_z) {
		return sampler.slope(origin.x + p_x, origin.y + p_z);
	};
	return make_slope_mask(height_segments_per_cell, sampler.tap, sample_slope, false);
}

Error Terrain::_make_auto_slope_edges(PackedByteArray &r_horizontal, PackedByteArray &r_vertical) const {
	ERR_FAIL_COND_V(!_has_height_data(), ERR_UNCONFIGURED);
	constexpr int mask_segments = CRIMSON_TERRAIN_SLOPE_MASK_SEGMENTS;
	const HeightSlopeSampler sampler{ heights.ptr(), _sample_width(), _sample_depth(),
		real_t(cell_size) / height_segments_per_cell, _get_auto_slope_sample_radius() - 1 };
	const Vector2i edge_size = cell_count * mask_segments + Vector2i(1, 1);
	Error error = r_horizontal.resize((cell_count.y + 1) * edge_size.x);
	ERR_FAIL_COND_V(error != OK, error);
	error = r_vertical.resize((cell_count.x + 1) * edge_size.y);
	ERR_FAIL_COND_V(error != OK, error);
	const auto write_edges = [&](uint8_t *p_pixels, int p_line_count, int p_length, bool p_transpose) {
		for (int line = 0; line < p_line_count; ++line) {
			const int fixed = line * height_segments_per_cell;
			for (int sample = 0; sample < p_length; ++sample) {
				const int numerator = sample * height_segments_per_cell;
				const int at = numerator / mask_segments;
				const int remainder = numerator % mask_segments;
				const uint8_t first = p_transpose ? sampler.filtered_slope(fixed, at) : sampler.filtered_slope(at, fixed);
				uint8_t result = first;
				if (remainder > 0) {
					// Interpolate the old 64-interval source at the canonical 128 intervals.
					const uint8_t second = p_transpose ? sampler.filtered_slope(fixed, at + 1) : sampler.filtered_slope(at + 1, fixed);
					result = uint8_t((first * (mask_segments - remainder) + second * remainder + mask_segments / 2) / mask_segments);
				}
				*p_pixels++ = result;
			}
		}
	};
	write_edges(r_horizontal.ptrw(), cell_count.y + 1, edge_size.x, false);
	write_edges(r_vertical.ptrw(), cell_count.x + 1, edge_size.y, true);
	return OK;
}

Ref<Image> create_crimson_terrain_slope_mask_from_mesh(const Ref<Mesh> &p_mesh, int p_cell_size) {
	if (p_mesh.is_null() || p_mesh->get_surface_count() == 0 || p_cell_size <= 0) {
		return Ref<Image>();
	}
	const Array arrays = p_mesh->surface_get_arrays(0);
	const PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
	const PackedVector3Array normals = arrays[Mesh::ARRAY_NORMAL];
	const int side = int(Math::round(Math::sqrt(real_t(vertices.size()))));
	const int segments = side - 1;
	if (side * side != vertices.size() || !Terrain::is_supported_height_resolution(segments)) {
		return Ref<Image>();
	}
	const Vector3 *vertex = vertices.ptr();
	const Vector3 *normal = normals.ptr();
	const bool has_boundary_normals = normals.size() == vertices.size();
	const real_t step = real_t(p_cell_size) / segments;
	const auto sample_slope = [&](int p_x, int p_z) {
		const int x = CLAMP(p_x, 0, segments);
		const int z = CLAMP(p_z, 0, segments);
		if (has_boundary_normals && (x == 0 || x == segments || z == 0 || z == segments)) {
			// A legacy mesh retains its cross-cell gradient only in the boundary normal.
			return Math::rad_to_deg(Math::acos(CLAMP(normal[z * side + x].y, real_t(0.0), real_t(1.0))));
		}
		const int left = MAX(x - 1, 0);
		const int right = MIN(x + 1, segments);
		const int front = MAX(z - 1, 0);
		const int back = MIN(z + 1, segments);
		const real_t dx = (vertex[z * side + right].y - vertex[z * side + left].y) / ((right - left) * step);
		const real_t dz = (vertex[back * side + x].y - vertex[front * side + x].y) / ((back - front) * step);
		return Math::rad_to_deg(Math::atan(Math::sqrt(dx * dx + dz * dz)));
	};
	return make_slope_mask(segments, slope_filter_tap(segments, p_cell_size), sample_slope, true);
}

void set_crimson_terrain_slope_mask(const Ref<ShaderMaterial> &p_material, const Ref<Image> &p_mask, Vector2i p_cell, int p_cell_size) {
	if (p_mask.is_null() || p_mask->is_empty() || p_mask->get_format() != Image::FORMAT_R8 ||
			p_mask->get_width() != p_mask->get_height() || p_mask->get_width() < 2 || p_cell_size <= 0) {
		p_material->set_shader_parameter(SNAME("terrain_auto_slope_mask_enabled"), false);
		p_material->set_shader_parameter(SNAME("terrain_auto_slope_mask"), Variant());
		return;
	}
	Ref<ImageTexture> texture = p_material->get_shader_parameter(SNAME("terrain_auto_slope_mask"));
	if (texture.is_valid() && texture->get_size() == p_mask->get_size()) {
		texture->update(p_mask);
	} else {
		texture = ImageTexture::create_from_image(p_mask);
	}
	const real_t size = p_mask->get_width();
	const real_t scale = (size - 1) / (size * p_cell_size);
	const Vector2 offset = Vector2(0.5, 0.5) / size - Vector2(p_cell) * p_cell_size * scale;
	p_material->set_shader_parameter(SNAME("terrain_auto_slope_uv"), Vector4(scale, scale, offset.x, offset.y));
	p_material->set_shader_parameter(SNAME("terrain_auto_slope_mask"), texture);
	p_material->set_shader_parameter(SNAME("terrain_auto_slope_mask_enabled"), true);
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
