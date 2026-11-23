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

#include "player_character.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/reflection_probe.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/capsule_shape_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"

#ifdef TOOLS_ENABLED
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#endif

namespace {
// Reserve render layer 20 while the water-only probe is active. Reflection probes'
// capture and receiving masks let terrain water keep its capture separate from props.
constexpr uint32_t WATER_REFLECTION_LAYER = 1u << 19;
constexpr float WATER_REFLECTION_EDGE_MARGIN = 40.0f;
constexpr float WATER_REFLECTION_HEIGHT_LIMIT = 78.0f;
constexpr float WATER_REFLECTION_HORIZONTAL_UPDATE = 12.0f;
constexpr float WATER_REFLECTION_VERTICAL_UPDATE = 3.0f;
constexpr uint64_t WATER_REFLECTION_UPDATE_INTERVAL_MSEC = 1250;
constexpr float WATER_REFLECTION_COLOR_THRESHOLD = 0.035f;
constexpr real_t WATER_REFLECTION_KEY_DIRECTION_DOT = 0.999390827; // Cosine of 2 degrees.

float water_reflection_color_delta(const Color &p_a, const Color &p_b) {
	const Color delta = p_a - p_b;
	return MAX(Math::abs(delta.r), MAX(Math::abs(delta.g), Math::abs(delta.b)));
}

Vector3 water_rgb(const Color &p_color) {
	return Vector3(p_color.r, p_color.g, p_color.b);
}

bool has_baked_terrain_contact(const CharacterBody3D &p_body, const StreamingWorld &p_streaming, const Vector3 &p_water_up) {
	const Node *live_cells = p_streaming.get_node_or_null(NodePath("LiveCells"));
	if (!live_cells) {
		return false;
	}
	for (int index = 0; index < p_body.get_slide_collision_count(); ++index) {
		const PS3DT::MotionResult motion = p_body.get_slide_collision(index);
		for (int contact = 0; contact < motion.collision_count; ++contact) {
			const PS3DT::MotionCollision &hit = motion.collisions[contact];
			const Node *collider = ObjectDB::get_instance<Node>(hit.collider_id);
			const Node *tile = collider ? collider->get_parent() : nullptr;
			if (tile && tile->get_parent() == live_cells && collider->get_name() == SNAME("TerrainBody") &&
					hit.normal.dot(p_water_up) > 0.5) {
				return true;
			}
		}
	}
	return false;
}

constexpr const char *WATER_SHADER = R"CRIMSON_WATER(
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled, diffuse_burley, specular_schlick_ggx, specular_occlusion_disabled;

uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform sampler2D scene_color : hint_screen_texture, repeat_disable, filter_linear_mipmap;
uniform sampler2D swell_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D crosswind_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D ripple_normals : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D water_flow_map : repeat_disable, filter_linear_mipmap;
uniform bool water_flow_enabled = false;
uniform float water_flow_speed = 1.0;
uniform vec2 terrain_extent = vec2(1.0);
uniform vec4 weather_water_tint = vec4(1.0);
uniform bool water_profile_enabled = false;
uniform bool water_staged_ssr_enabled = false;
uniform sampler2D water_ssr_raw : hint_default_black, repeat_disable, filter_linear;
uniform sampler2D water_ssr_filtered : hint_default_black, repeat_disable, filter_linear;
uniform vec3 water_ssr_eye;
uniform vec3 water_ssr_camera_right;
uniform vec3 water_ssr_camera_backward;
uniform vec2 water_ssr_projection_scale;
uniform vec3 water_shallow_color = vec3(0.063, 0.218, 0.174);
uniform vec3 water_deep_color = vec3(0.013, 0.086, 0.093);
uniform vec3 water_reflection_tint = vec3(0.0);
uniform vec3 water_optics_fog = vec3(0.0, 6.0, 1.0);
uniform vec4 water_optics_surface = vec4(1.0, 0.0204, 0.036, 1.0);
uniform vec4 water_optics_depth = vec4(0.0);
uniform vec4 water_optics_sun = vec4(1.0, 0.0, 1.0, 0.0);
uniform vec3 water_solar_direction = vec3(0.0);
uniform vec3 water_solar_radiance = vec3(0.0);
uniform float weather_rain_intensity = 0.0;
uniform sampler2D rain_ripple_field : repeat_disable, filter_linear;
uniform vec2 rain_field_origin;
uniform float rain_field_span = 0.0;
uniform bool wading_wakes_enabled = false;
uniform sampler2D water_wake_field : repeat_disable, filter_linear;
uniform vec2 wake_field_origin;
uniform float wake_field_span = 0.0;
uniform vec3 underwater_haze = vec3(0.023, 0.078, 0.094);
uniform bool underwater_surface_visible = false;
varying vec2 surface_xz;

vec3 water_to_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(pow((max(color, vec3(0.0)) + 0.055) / 1.055, vec3(2.4)), color / 12.92, lessThanEqual(color, vec3(0.04045)));
#else
	return color;
#endif
}

vec3 water_from_linear(vec3 color) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return mix(1.055 * pow(max(color, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, color * 12.92, lessThanEqual(color, vec3(0.0031308)));
#else
	return color;
#endif
}

float ndc_depth(float depth) {
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	return depth * 2.0 - 1.0;
#else
	return depth;
#endif
}

vec3 view_position(vec2 screen_uv, float depth, mat4 inverse_projection) {
	vec4 position = inverse_projection * vec4(screen_uv * 2.0 - 1.0, ndc_depth(depth), 1.0);
	return position.xyz / position.w;
}

float ray_depth_difference(vec2 uv, float ray_z, mat4 inverse_projection, out float depth) {
	depth = textureLod(scene_depth, uv, 0.0).r;
	// Zero is the far-plane clear value in Godot's reverse-Z depth buffer.
	if (depth <= 0.0) {
		return 1.0;
	}
	vec2 view_zw = (inverse_projection * vec4(uv * 2.0 - 1.0, ndc_depth(depth), 1.0)).zw;
	return ray_z - view_zw.x / view_zw.y;
}

float reflection_depth_support(vec2 uv, float expected_z, float tolerance, mat4 inverse_projection) {
	float depth;
	float deviation = abs(ray_depth_difference(uv, expected_z, inverse_projection, depth));
	return depth > 0.0 ? 1.0 - smoothstep(0.45 * tolerance, tolerance, deviation) : 0.0;
}

vec4 trace_bank_reflection(vec3 surface, vec3 direction, vec3 water_up, float roughness, float grazing, mat4 projection, mat4 inverse_projection) {
	const float reach = 260.0;
	vec3 origin = surface + water_up * 0.065;
	vec4 clip_origin = projection * vec4(origin, 1.0);
	vec4 clip_direction = projection * vec4(direction, 0.0);
	float last_distance = 0.0;
	float last_difference = 1.0;
	float distance = 0.23;
	float step_size = 0.33;
	for (int step_index = 0; step_index < 23; step_index++) {
		vec4 clip = clip_origin + clip_direction * distance;
		if (clip.w <= 0.0 || distance > reach) {
			break;
		}
		vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
		if (any(lessThanEqual(uv, vec2(0.001))) || any(greaterThanEqual(uv, vec2(0.999)))) {
			break;
		}
		float depth;
		float difference = ray_depth_difference(uv, origin.z + direction.z * distance, inverse_projection, depth);
		if (difference <= 0.0 && last_difference > 0.0) {
			float lower = last_distance;
			float upper = distance;
			// Refine the first front-to-back hit before accepting the sampled surface.
			for (int refine = 0; refine < 5; refine++) {
				float next = (lower + upper) * 0.5;
				vec4 sample_clip = clip_origin + clip_direction * next;
				vec2 sample_uv = sample_clip.xy / sample_clip.w * 0.5 + 0.5;
				float sample_depth;
				float sample_difference = ray_depth_difference(sample_uv, origin.z + direction.z * next, inverse_projection, sample_depth);
				if (sample_difference > 0.0) {
					lower = next;
				} else {
					upper = next;
					uv = sample_uv;
					depth = sample_depth;
					difference = sample_difference;
				}
			}
			vec3 hit = view_position(uv, depth, inverse_projection);
			float hit_height = dot(hit - surface, water_up);
			float thickness = clamp(0.14 + abs(hit.z) * 0.002, 0.14, 0.85);
			if (hit_height > 0.015 && -difference < thickness) {
				vec2 edge = min(uv, vec2(1.0) - uv);
				float confidence = smoothstep(0.005, 0.08, min(edge.x, edge.y));
				confidence *= 1.0 - smoothstep(reach * 0.62, reach, upper);
				confidence *= 1.0 - smoothstep(thickness * 0.35, thickness, -difference);
				float mip = roughness * roughness * 12.0;
				if (grazing > 0.0) {
					// A point hit on the depth silhouette has little support across the reflected pixel.
					vec2 texel = 1.0 / vec2(textureSize(scene_depth, 0));
					vec2 span = texel * mix(1.0, 2.0, grazing);
					float tolerance = max(thickness, abs(hit.z) * 5.0 * max(texel.x, texel.y));
					float support = 0.25 * (
							reflection_depth_support(uv + vec2(span.x, 0.0), hit.z, tolerance, inverse_projection) +
							reflection_depth_support(uv - vec2(span.x, 0.0), hit.z, tolerance, inverse_projection) +
							reflection_depth_support(uv + vec2(0.0, span.y), hit.z, tolerance, inverse_projection) +
							reflection_depth_support(uv - vec2(0.0, span.y), hit.z, tolerance, inverse_projection));
					confidence *= mix(1.0, support * smoothstep(0.015, 0.18, hit_height), grazing);
					mip = max(mip, 2.65 * grazing);
				}
				return vec4(textureLod(scene_color, uv, mip).rgb, confidence);
			}
			// Track the last coarse endpoint, not the refined hit, for the next segment.
			difference = -1.0;
		}
		last_distance = distance;
		last_difference = difference;
		distance += step_size;
		step_size = min(step_size * 1.23 + 0.10, 38.0);
	}
	return vec4(0.0);
}

void vertex() {
	// Sample wave phases in authored terrain space, independent of the floating origin.
	surface_xz = VERTEX.xz + terrain_extent * 0.5;
}

vec2 sample_wave(sampler2D normal_texture, mat2 rotation, float period, vec2 scroll, vec4 flow_offsets, float flow_blend) {
	vec2 coordinates = rotation * surface_xz / period + TIME * scroll;
	vec2 normal_xy;
	if (water_flow_enabled) {
		vec2 first = texture(normal_texture, coordinates + rotation * flow_offsets.xy / period).xy;
		vec2 second = texture(normal_texture, coordinates + rotation * flow_offsets.zw / period).xy;
		normal_xy = dot(flow_offsets, flow_offsets) > 0.0 ? mix(first, second, flow_blend) : first;
	} else {
		normal_xy = texture(normal_texture, coordinates).xy;
	}
	return transpose(rotation) * (normal_xy * 2.0 - 1.0);
}

vec3 sample_water_underside(vec3 point, vec3 incident, vec3 upward_normal, vec3 up,
		vec2 screen_uv, mat4 projection, mat4 inverse_projection, float inverse_exposure) {
	// From below, incident light outside Snell's window reflects back into the water.
	const float water_ior = 1.333;
	vec3 air_ray = refract(incident, -upward_normal, water_ior);
	float facing = clamp(dot(incident, upward_normal), 0.0, 1.0);
	float reflection_weight = 1.0;
	vec3 transmitted = vec3(0.0);
	float upward_exit = dot(air_ray, up);
	if (upward_exit > 0.0) {
		float air_facing = clamp(dot(air_ray, upward_normal), 0.0, 1.0);
		float s = (water_ior * facing - air_facing) / max(water_ior * facing + air_facing, 0.001);
		float p = (facing - water_ior * air_facing) / max(facing + water_ior * air_facing, 0.001);
		reflection_weight = mix(1.0, 0.5 * (s * s + p * p), smoothstep(0.0, 0.06, upward_exit));
		float depth = textureLod(scene_depth, screen_uv, 0.0).r;
		float reach = 24.0;
		if (depth > 0.0) {
			reach = clamp(distance(point, view_position(screen_uv, depth, inverse_projection)), 0.15, 42.0);
		}
		vec4 clip = projection * vec4(point + air_ray * reach, 1.0);
		vec2 air_uv = clip.xy / max(clip.w, 0.001) * 0.5 + 0.5;
		vec2 edge = min(air_uv, vec2(1.0) - air_uv);
		float confidence = clip.w > 0.0 ? smoothstep(0.003, 0.095, min(edge.x, edge.y)) : 0.0;
		if (confidence > 0.0) {
			float shifted_depth = textureLod(scene_depth, air_uv, 0.0).r;
			if (shifted_depth > 0.0) {
				vec3 air_hit = view_position(air_uv, shifted_depth, inverse_projection);
				confidence *= smoothstep(0.0, 0.18, dot(air_hit - point, up));
			}
		}
		transmitted = textureLod(scene_color, mix(screen_uv, air_uv, confidence), 0.25).rgb;
	}

	vec3 reflected = underwater_haze / max(inverse_exposure, 0.0001);
	vec3 water_ray = reflect(incident, -upward_normal);
	if (reflection_weight > 0.06 && dot(water_ray, up) < -0.001) {
		vec4 hit = trace_bank_reflection(point, water_ray, -up, 0.23, 0.0, projection, inverse_projection);
		reflected = mix(reflected, hit.rgb, hit.a * 0.72);
	}
	return mix(transmitted, reflected, reflection_weight);
}

void fragment() {
	vec4 flow_offsets = vec4(0.0);
	float flow_blend = 0.0;
	if (water_flow_enabled) {
		// Linear RG encodes signed local X/Z velocity across the authored terrain extent.
		vec2 velocity = texture(water_flow_map, surface_xz / terrain_extent).rg * 2.0 - 1.0;
		float strength = length(velocity);
		// Both 127 and 128 must decode to still water in an 8-bit flow map.
		if (strength > 0.006) {
			const float flow_period = 4.0;
			float phase = fract(TIME / flow_period);
			vec2 travel = -velocity * (water_flow_speed * flow_period / max(1.0, strength));
			flow_offsets = vec4(travel * phase, travel * fract(phase + 0.5));
			// Crossfade the two phases while each wrapped sample has zero weight.
			flow_blend = abs(2.0 * phase - 1.0);
		}
	}
	vec2 swell = sample_wave(swell_normals, mat2(vec2(0.94, 0.342), vec2(-0.342, 0.94)), 24.0, vec2(-0.027, 0.014), flow_offsets, flow_blend);
	vec2 crosswind = sample_wave(crosswind_normals, mat2(vec2(0.423, 0.906), vec2(-0.906, 0.423)), 11.0, vec2(0.023, -0.058), flow_offsets, flow_blend);
	vec2 ripples = sample_wave(ripple_normals, mat2(vec2(0.669, -0.743), vec2(0.743, 0.669)), 5.3, vec2(-0.082, -0.029), flow_offsets, flow_blend);
	vec2 wave_slope = swell * 0.58 + crosswind * 0.35 + ripples * 0.23;
	vec2 surface_normal = wave_slope;

	// A finer sample only contributes where the eye can resolve capillary waves.
	vec2 footprint_x = dFdx(surface_xz);
	vec2 footprint_y = dFdy(surface_xz);
	float footprint = sqrt(abs(footprint_x.x * footprint_y.y - footprint_x.y * footprint_y.x));
	float pixel_span = max(length(footprint_x), length(footprint_y));
	float rain_crest = 0.0;
	if (weather_rain_intensity > 0.0 && rain_field_span > 0.0) {
		vec2 rain_uv = (surface_xz - rain_field_origin) / rain_field_span;
		vec2 edge = min(rain_uv, vec2(1.0) - rain_uv);
		float within_field = smoothstep(0.0, 0.12, min(edge.x, edge.y));
		float rain_weight = within_field * (1.0 - smoothstep(0.028, 0.14, pixel_span));
		if (rain_weight > 0.0) {
			vec3 impact = textureLod(rain_ripple_field, rain_uv, 0.0).rgb;
			surface_normal += (impact.rg - vec2(0.5)) * (0.27 * rain_weight);
			rain_crest = impact.b * rain_weight;
		}
	}
	float wake_crest = 0.0;
	if (wading_wakes_enabled && wake_field_span > 0.0) {
		vec2 wake_uv = (surface_xz - wake_field_origin) / wake_field_span;
		vec2 edge = min(wake_uv, vec2(1.0) - wake_uv);
		float weight = smoothstep(0.0, 0.035, min(edge.x, edge.y)) * (1.0 - smoothstep(0.045, 0.22, pixel_span));
		if (weight > 0.0) {
			vec3 wake = textureLod(water_wake_field, wake_uv, 0.0).rgb;
			surface_normal += (wake.rg - vec2(0.5)) * (0.32 * weight);
			wake_crest = wake.b * weight;
		}
	}
	float capillary_weight = (1.0 - smoothstep(0.007, 0.032, footprint)) *
			(1.0 - smoothstep(6.0, 17.0, length(VERTEX)));
	if (capillary_weight > 0.0) {
		mat2 rotation = mat2(vec2(0.966, -0.259), vec2(0.259, 0.966));
		vec2 uv = rotation * surface_xz / 0.93 + vec2(0.43, 0.71) + TIME * vec2(0.137, -0.043);
		// Explicit gradients keep anisotropic mip selection well defined inside this branch.
		vec2 capillary = textureGrad(ripple_normals, uv, rotation * footprint_x / 0.93, rotation * footprint_y / 0.93).xy;
		surface_normal += transpose(rotation) * (capillary * 2.0 - 1.0) * (0.30 * capillary_weight);
	}

	mat3 view_normal_matrix = mat3(VIEW_MATRIX) * MODEL_NORMAL_MATRIX;
	vec3 up = normalize(view_normal_matrix * vec3(0.0, 1.0, 0.0));
	NORMAL = normalize(view_normal_matrix * vec3(surface_normal.x, 1.0, surface_normal.y));
	vec3 viewer = abs(PROJECTION_MATRIX[3][3]) > 0.5 ? vec3(0.0, 0.0, 1.0) : VIEW;
	if (!FRONT_FACING) {
		if (!underwater_surface_visible) {
			discard;
		}
		EMISSION = sample_water_underside(VERTEX, -viewer, NORMAL, up, SCREEN_UV, PROJECTION_MATRIX, INV_PROJECTION_MATRIX, EXPOSURE) * EXPOSURE;
		NORMAL = -NORMAL;
		ALBEDO = vec3(0.0);
		ROUGHNESS = 1.0;
		SPECULAR = 0.0;
		ALPHA = 1.0;
	} else {

		float depth = textureLod(scene_depth, SCREEN_UV, 0.0).r;
		vec3 bed = depth > 0.0 ? view_position(SCREEN_UV, depth, INV_PROJECTION_MATRIX) : VERTEX - up * 40.0;
		float depth_y = max(dot(VERTEX - bed, up), 0.0);
		vec4 depth_gains = vec4(1.0);
		float reflection_normal_strength = 1.0;
		float optical_path = 0.0;
		float optical_far = max(water_optics_fog.y, max(water_optics_fog.x, 0.0) + 0.001);
		if (water_profile_enabled) {
			optical_path = depth > 0.0 ? distance(VERTEX, bed) : optical_far;
			float along_view = clamp(optical_path / optical_far, 0.0, 1.0);
			float below_surface = depth > 0.0 ? clamp(depth_y / optical_far, 0.0, 1.0) : 1.0;
			depth_gains = mix(vec4(1.0), vec4(vec2(along_view), vec2(below_surface)), water_optics_depth);
			surface_normal += wave_slope * (depth_gains.z - 1.0);
			reflection_normal_strength = water_optics_surface.w;
		}
		vec3 optical_normal = normalize(view_normal_matrix * vec3(surface_normal.x, 1.0, surface_normal.y));
		NORMAL = normalize(view_normal_matrix * vec3(surface_normal.x * reflection_normal_strength, 1.0, surface_normal.y * reflection_normal_strength));

		vec2 refraction_uv = SCREEN_UV;
		if (water_profile_enabled) {
			// Displace on the surface plane in meters before projecting into the scene buffers.
			vec3 displacement = (optical_normal - up * dot(optical_normal, up)) * (water_optics_surface.z * depth_gains.y);
			vec4 clip = PROJECTION_MATRIX * vec4(VERTEX + displacement, 1.0);
			if (clip.w > 0.0) {
				vec2 shifted_uv = clip.xy / clip.w * 0.5 + 0.5;
				if (all(greaterThan(shifted_uv, vec2(0.002))) && all(lessThan(shifted_uv, vec2(0.998)))) {
					refraction_uv = shifted_uv;
				}
			}
		} else {
			refraction_uv = clamp(SCREEN_UV + (optical_normal - up).xy * (0.036 * smoothstep(0.0, 1.35, depth_y)),
					vec2(0.002), vec2(0.998));
		}
		float shifted_depth = textureLod(scene_depth, refraction_uv, 0.0).r;
		vec3 shifted_bed = shifted_depth > 0.0 ? view_position(refraction_uv, shifted_depth, INV_PROJECTION_MATRIX) : VERTEX;
		// A refracted sample has to land on an opaque surface below the water plane.
		float safe_offset = smoothstep(0.012, 0.48, dot(VERTEX - shifted_bed, up)) *
				smoothstep(0.012, 0.53, VERTEX.z - shifted_bed.z);
		vec3 refracted_bed = mix(bed, shifted_bed, safe_offset);
		vec3 behind = vec3(0.0);
		if (depth > 0.0 || safe_offset > 0.0) {
			behind = textureLod(scene_color, mix(SCREEN_UV, refraction_uv, safe_offset), 0.0).rgb;
		}

		float normal_incidence = water_profile_enabled ? water_optics_surface.y : 0.0204;
		float facing = clamp(dot(viewer, optical_normal), 0.0, 1.0);
		float fresnel = normal_incidence + (1.0 - normal_incidence) * pow(1.0 - facing, 5.0);
		vec3 transmission;
		vec3 water_tint;
		float distant_blend = 0.0;
		if (water_profile_enabled) {
			float clear_fraction = clamp((optical_far - optical_path) / (optical_far - water_optics_fog.x), 0.0, 1.0);
			float transmitted = pow(clear_fraction, water_optics_fog.z);
			transmission = vec3(transmitted);
			water_tint = mix(water_shallow_color, water_deep_color, clamp(optical_path / optical_far, 0.0, 1.0));
			distant_blend = smoothstep(57.0, 117.0, length(VERTEX));
			fresnel = mix(fresnel, 1.0, distant_blend);
		} else {
			transmission = exp(-vec3(0.49, 0.22, 0.145) * min(distance(VERTEX, refracted_bed), 48.0));
			water_tint = mix(vec3(0.063, 0.218, 0.174), vec3(0.013, 0.086, 0.093), smoothstep(0.35, 7.0, depth_y));
		}

		float shore = smoothstep(0.015, 0.045, depth_y) * (1.0 - smoothstep(0.12, 0.46, depth_y));
		float lace = smoothstep(-0.17, 0.24, crosswind.y + ripples.x * 0.6);
		float foam = 0.30 * shore * lace;

		// Water tint and foam are shaded by the same lights and shadows as the shore.
		vec3 impact_scatter = vec3(0.065, 0.088, 0.094) * (rain_crest + wake_crest * 0.85) * (1.0 - foam);
		vec3 surface_color = (mix(water_tint * (vec3(1.0) - transmission) * (1.0 - fresnel), vec3(0.53, 0.66, 0.62), foam) + impact_scatter) * weather_water_tint.rgb;
		ALBEDO = water_profile_enabled ? water_from_linear(surface_color) : surface_color;
		// Broaden specular highlights only where unresolved normals would flicker.
		vec2 dx = dFdx(surface_normal);
		vec2 dy = dFdy(surface_normal);
		float base_roughness = mix(0.115, 0.31, foam) + rain_crest * 0.05 + wake_crest * 0.035;
		float specular_variance = min(0.014, 0.32 * (dot(dx, dx) + dot(dy, dy)));
		ROUGHNESS = sqrt(base_roughness * base_roughness + specular_variance);
		SPECULAR = water_profile_enabled ? 0.0 : sqrt(normal_incidence / 0.16);

		float view_elevation = dot(viewer, up);
		float grazing = 1.0 - smoothstep(0.045, 0.45, view_elevation);
		bool staged_reflection = false;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		// The source belongs to one camera. The same terrain can be drawn in another viewport.
		staged_reflection = water_profile_enabled && water_staged_ssr_enabled &&
				all(equal(textureSize(water_ssr_raw, 0), ivec2(ceil(VIEWPORT_SIZE * 0.5)))) &&
				distance(INV_VIEW_MATRIX[3].xyz, water_ssr_eye) < 0.025 &&
				dot(INV_VIEW_MATRIX[0].xyz, water_ssr_camera_right) > 0.99999 &&
				dot(INV_VIEW_MATRIX[2].xyz, water_ssr_camera_backward) > 0.99999 &&
				distance(abs(vec2(PROJECTION_MATRIX[0][0], PROJECTION_MATRIX[1][1])), water_ssr_projection_scale) < 0.001;
#endif
		// Broad waves guide shallow screen-space rays. Fine ripples still affect the lighting normal.
		vec2 broad_slope = (swell * 0.58 + crosswind * 0.14) * depth_gains.z;
		vec2 reflection_slope = mix(surface_normal, broad_slope, grazing);
		if (water_profile_enabled) {
			// A reflected bank follows the main swell without jumping with capillary detail.
			reflection_slope = swell * (0.34 * depth_gains.z);
		}
		reflection_slope *= reflection_normal_strength;
		vec3 trace_normal = normalize(view_normal_matrix * vec3(reflection_slope.x, 1.0, reflection_slope.y));
		vec3 reflection = reflect(-viewer, trace_normal);
		vec4 screen_reflection = vec4(0.0);
		float ray_elevation = dot(reflection, up);
		float reflection_weight = smoothstep(0.002, 0.10, ray_elevation) * smoothstep(0.015, 0.10, view_elevation);
		float trace_facing = water_profile_enabled ? max(view_elevation, 0.0) : facing;
		vec3 footprint_origin_offset = vec3(0.0);
		vec3 footprint_ray_offset = vec3(0.0);
		if (water_profile_enabled && !staged_reflection) {
			// Evaluate the reflected footprint before the per-fragment visibility tests.
			footprint_origin_offset = (dFdy(VERTEX) + dFdx(VERTEX) * 0.54) * 3.75;
			footprint_ray_offset = (dFdy(reflection) + dFdx(reflection) * 0.54) * 3.75;
		}
		if (staged_reflection) {
			// The flat-plane pass owns coverage. Animated surface normals only steer this lookup.
			vec3 plane_normal = normalize(vec3(surface_normal.x, 1.0, surface_normal.y));
			// Map east and north from the water plane into the top-left-origin texture.
			vec2 reflection_warp = vec2(plane_normal.x, -plane_normal.z) * 0.05;
			vec2 reflection_uv = clamp(SCREEN_UV + reflection_warp, vec2(0.0), vec2(1.0));
			vec4 raw_reflection = texture(water_ssr_raw, reflection_uv);
			vec4 filtered_reflection = texture(water_ssr_filtered, reflection_uv);
			screen_reflection = mix(raw_reflection, filtered_reflection, 0.30);
			screen_reflection.a = clamp(screen_reflection.a * 1.30, 0.0, 1.0) * (1.0 - distant_blend);
		} else if (trace_facing < 0.78 && reflection_weight > 0.0 && distant_blend < 1.0) {
			screen_reflection = trace_bank_reflection(VERTEX, reflection, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
			if (water_profile_enabled && grazing > 0.20) {
				float footprint_length = length(footprint_origin_offset);
				float footprint_scale = min(footprint_length, 0.72) / max(footprint_length, 0.0001);
				vec3 first_direction = normalize(reflection + footprint_ray_offset * footprint_scale);
				vec3 second_direction = normalize(reflection - footprint_ray_offset * footprint_scale);
				vec4 first_hit = trace_bank_reflection(VERTEX + footprint_origin_offset * footprint_scale, first_direction, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
				vec4 second_hit = trace_bank_reflection(VERTEX - footprint_origin_offset * footprint_scale, second_direction, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
				float neighbor_weight = 0.34 * smoothstep(0.20, 0.45, grazing);
				float center_weight = 1.0 - 2.0 * neighbor_weight;
				// Filter coverage and premultiplied color together so a missed ray fades to the probe.
				vec3 premultiplied_color = screen_reflection.rgb * (screen_reflection.a * center_weight) +
						(first_hit.rgb * first_hit.a + second_hit.rgb * second_hit.a) * neighbor_weight;
				float coverage = screen_reflection.a * center_weight + (first_hit.a + second_hit.a) * neighbor_weight;
				screen_reflection = vec4(premultiplied_color / max(coverage, 0.00001), coverage);
			}
			screen_reflection.a *= reflection_weight * (1.0 - smoothstep(0.61, 0.78, trace_facing)) * (1.0 - distant_blend);
		}
		float transmitted_weight = (1.0 - fresnel) * (1.0 - foam);
		if (water_profile_enabled) {
			// Keep authored reflection color and the captured scene contribution independent.
			float reflected_weight = fresnel * depth_gains.x * (1.0 - foam);
			float reflectivity = water_optics_surface.x;
			REFLECTION_OVERRIDE = vec4(water_to_linear(screen_reflection.rgb), screen_reflection.a);
			REFLECTION_WEIGHT = vec4(vec3(reflectivity * reflected_weight), 1.0);
			vec3 reflection_color = water_reflection_tint * weather_water_tint.rgb * ((1.0 - reflectivity) * reflected_weight);
			vec3 solar = vec3(0.0);
			if (dot(water_solar_direction, water_solar_direction) > 0.0 && any(greaterThan(water_solar_radiance, vec3(0.0))) &&
					max(water_optics_sun.y, water_optics_sun.w) > 0.0) {
				vec3 sun = normalize(mat3(VIEW_MATRIX) * water_solar_direction);
				float above_horizon = step(0.0001, dot(up, sun));
				float direct_alignment = clamp(dot(reflect(-viewer, optical_normal), sun), 0.0, 1.0);
				float broad = pow(direct_alignment, water_optics_sun.x) * water_optics_sun.y;
				const vec3 local_sparkle_axis = vec3(-0.099, 0.99, -0.099);
				vec3 sparkle_axis = normalize(view_normal_matrix * local_sparkle_axis) * length(local_sparkle_axis);
				float sparkle_alignment = clamp(dot(optical_normal, sparkle_axis), 0.0, 1.0);
				float sparkle = pow(sparkle_alignment, water_optics_sun.z) * water_optics_sun.w;
				solar = water_solar_radiance * (broad + sparkle) * (above_horizon * depth_gains.w * (1.0 - foam));
			}
			vec3 transmitted_color = water_to_linear(behind) * transmission * transmitted_weight;
			EMISSION = water_from_linear((transmitted_color + reflection_color + solar) * EXPOSURE);
		} else {
			screen_reflection.a *= (1.0 - foam);
			RADIANCE = screen_reflection;
			// Screen color is already lit. Add only its transmitted portion at render exposure.
			EMISSION = behind * transmission * transmitted_weight * EXPOSURE;
		}
		ALPHA = 1.0;
	}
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

void CrimsonTerrain::set_water_scene_reflections(bool p_enabled) {
	if (water_scene_reflections == p_enabled) {
		return;
	}
	water_scene_reflections = p_enabled;
	_refresh_water_surface();
}

void CrimsonTerrain::set_water_flow_map(const Ref<Texture2D> &p_texture) {
	if (water_flow_map == p_texture) {
		return;
	}
	water_flow_map = p_texture;
	_update_water_flow_uniforms();
}

void CrimsonTerrain::set_water_flow_speed(real_t p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed) || p_speed < 0.0);
	if (water_flow_speed == p_speed) {
		return;
	}
	water_flow_speed = p_speed;
	_update_water_flow_uniforms();
}

void CrimsonTerrain::_update_water_flow_uniforms() {
	if (!water_surface) {
		return;
	}
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	material->set_shader_parameter(SNAME("water_flow_map"), water_flow_map);
	material->set_shader_parameter(SNAME("water_flow_speed"), water_flow_speed);
	material->set_shader_parameter(SNAME("water_flow_enabled"), water_flow_map.is_valid() && water_flow_speed > 0.0);
}

void CrimsonTerrain::_update_water_profile_uniforms() {
	if (!water_surface) {
		return;
	}
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	material->set_shader_parameter(SNAME("water_profile_enabled"), water_profile.is_valid());
	if (water_profile.is_null()) {
		_stop_staged_water_reflections();
		return;
	}

	material->set_shader_parameter(SNAME("water_shallow_color"), water_rgb(water_profile->get_shallow_color().srgb_to_linear()));
	material->set_shader_parameter(SNAME("water_deep_color"), water_rgb(water_profile->get_deep_color().srgb_to_linear()));
	material->set_shader_parameter(SNAME("water_reflection_tint"), water_rgb(water_profile->get_reflection_tint().srgb_to_linear()));
	material->set_shader_parameter(SNAME("water_optics_fog"), Vector3(water_profile->get_optical_fog_near(),
			water_profile->get_optical_fog_far(), water_profile->get_optical_fog_exponent()));
	material->set_shader_parameter(SNAME("water_optics_surface"), Vector4(water_profile->get_reflectivity(), water_profile->get_fresnel_f0(),
			water_profile->get_refraction_displacement(), water_profile->get_reflection_normal_strength()));
	material->set_shader_parameter(SNAME("water_optics_depth"), Vector4(water_profile->get_reflection_depth_weight(), water_profile->get_refraction_depth_weight(),
			water_profile->get_normal_depth_weight(), water_profile->get_specular_depth_weight()));
	material->set_shader_parameter(SNAME("water_optics_sun"), Vector4(water_profile->get_sun_specular_power(), water_profile->get_sun_specular_magnitude(),
			water_profile->get_sparkle_power(), water_profile->get_sparkle_magnitude()));
	material->set_shader_parameter(SNAME("water_solar_direction"), water_solar_direction);
	material->set_shader_parameter(SNAME("water_solar_radiance"), water_rgb(water_solar_radiance));
}

void CrimsonTerrain::set_water_origin_cell(Vector2i p_origin) {
	if (water_origin_cell != p_origin) {
		if (water_reflection_probe) {
			const Vector2 offset = Vector2(water_origin_cell - p_origin) * real_t(cell_size);
			water_reflection_probe->set_position(water_reflection_probe->get_position() + Vector3(offset.x, 0.0, offset.y));
			water_reflection_probe->reset_physics_interpolation();
		}
		water_origin_cell = p_origin;
		_refresh_water_surface();
		if (water_surface) {
			water_surface->reset_physics_interpolation();
		}
	}
}

void CrimsonTerrain::set_water_reflection_sky(const Color &p_top, const Color &p_horizon, const Color &p_lower) {
	// A world can publish its sky before the terrain creates or shows its probe.
	water_reflection_sky_top = p_top;
	water_reflection_sky_horizon = p_horizon;
	water_reflection_sky_lower = p_lower;
}

void CrimsonTerrain::set_water_reflection_key(const Vector3 &p_direction, const Color &p_radiance) {
	ERR_FAIL_COND(!p_direction.is_finite() || !Math::is_finite(p_radiance.r) || !Math::is_finite(p_radiance.g) || !Math::is_finite(p_radiance.b));
	water_reflection_key_direction = p_direction.normalized();
	water_reflection_key_radiance = p_radiance;
}

void CrimsonTerrain::set_water_solar_light(const Vector3 &p_direction, const Color &p_radiance) {
	ERR_FAIL_COND(!p_direction.is_finite() || !Math::is_finite(p_radiance.r) || !Math::is_finite(p_radiance.g) || !Math::is_finite(p_radiance.b));
	const Vector3 direction = p_direction.normalized();
	if (water_solar_direction == direction && water_solar_radiance == p_radiance) {
		return;
	}
	water_solar_direction = direction;
	water_solar_radiance = p_radiance;
	if (water_surface && water_profile.is_valid()) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("water_solar_direction"), direction);
		material->set_shader_parameter(SNAME("water_solar_radiance"), water_rgb(p_radiance));
	}
}

void CrimsonTerrain::set_water_weather_tint(const Color &p_tint) {
	ERR_FAIL_COND(!Math::is_finite(p_tint.r) || !Math::is_finite(p_tint.g) || !Math::is_finite(p_tint.b));
	const Color tint(MAX(p_tint.r, 0.0f), MAX(p_tint.g, 0.0f), MAX(p_tint.b, 0.0f));
	if (water_weather_tint == tint) {
		return;
	}
	water_weather_tint = tint;
	if (water_surface) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("weather_water_tint"), tint);
	}
}

void CrimsonTerrain::set_water_weather_rain(real_t p_intensity) {
	ERR_FAIL_COND(!Math::is_finite(p_intensity));
	const real_t intensity = CLAMP(p_intensity, 0.0, 1.0);
	if (water_weather_rain == intensity) {
		return;
	}
	water_weather_rain = intensity;
	if (water_surface) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("weather_rain_intensity"), intensity);
	}
	if (intensity <= 0.0) {
		_hide_water_rain();
	}
}

void CrimsonTerrain::_set_water_view_processing() {
	const bool active = is_inside_tree() && water_surface && water_enabled && has_terrain() &&
			DisplayServer::get_singleton()->get_name() != "headless";
	set_process_internal(active || (Engine::get_singleton()->is_editor_hint() && show_terrain_overview));
	if (!active) {
		_hide_water_rain();
		_hide_water_wake();
		_set_water_wet_view(false);
	}
}

void CrimsonTerrain::_hide_water_rain() {
	if (water_rain_field_visible) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("rain_field_span"), 0.0);
		material->set_shader_parameter(SNAME("rain_ripple_field"), Variant());
		water_rain_field_visible = false;
	}
	water_rain_field.stop();
}

void CrimsonTerrain::_update_water_rain(const Vector3 &p_eye, const Vector2 &p_extent) {
	const real_t height = p_eye.y - water_level;
	const Vector2 authored = Vector2(p_eye.x, p_eye.z) + Vector2(water_origin_cell) * real_t(cell_size);
	const Rect2 water_area(Vector2(), p_extent);
	if (height <= -CrimsonWaterRain::FIELD_SPAN * 0.45 || height >= CrimsonWaterRain::FIELD_SPAN * 0.9 ||
			!water_area.grow(CrimsonWaterRain::FIELD_SPAN * 0.5).has_point(authored)) {
		_hide_water_rain();
		return;
	}
	const Vector2 old_origin = water_rain_field.get_origin();
	water_rain_field.update(this, authored, water_weather_rain, get_process_delta_time());
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	if (!water_rain_field_visible) {
		const Ref<Texture2D> texture = water_rain_field.get_texture();
		if (texture.is_null()) {
			return;
		}
		material->set_shader_parameter(SNAME("rain_ripple_field"), texture);
		material->set_shader_parameter(SNAME("rain_field_span"), CrimsonWaterRain::FIELD_SPAN);
		material->set_shader_parameter(SNAME("rain_field_origin"), water_rain_field.get_origin());
		water_rain_field_visible = true;
	} else if (old_origin != water_rain_field.get_origin()) {
		material->set_shader_parameter(SNAME("rain_field_origin"), water_rain_field.get_origin());
	}
}

void CrimsonTerrain::_hide_water_wake() {
	if (water_wake_field_visible) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("wading_wakes_enabled"), false);
		material->set_shader_parameter(SNAME("water_wake_field"), Variant());
		water_wake_field_visible = false;
	}
	water_wake_field.stop();
	water_wake_source = ObjectID();
	water_wake_entry_cooldown = 0.0;
}

void CrimsonTerrain::_update_water_wake(const Vector3 &p_eye, const Vector2 &p_extent) {
	const StreamingWorld *streaming = Object::cast_to<StreamingWorld>(get_parent());
	const CharacterBody3D *body = streaming && !streaming->get_streaming_source().is_empty()
			? Object::cast_to<CharacterBody3D>(streaming->get_node_or_null(streaming->get_streaming_source()))
			: nullptr;
	if (!body && !water_wake_field.is_active()) {
		water_wake_source = ObjectID();
		return;
	}

	const Vector2 authored_origin = Vector2(water_origin_cell) * real_t(cell_size);
	const Vector2 center = Vector2(p_eye.x, p_eye.z) + authored_origin;
	const double delta = get_process_delta_time();
	Vector2 contact_from;
	Vector2 contact_to;
	real_t radius = 0.22;
	real_t strength = 0.0;
	if (body) {
		const PlayerCharacter *player = Object::cast_to<PlayerCharacter>(body);
		const Vector3 local = to_local(body->get_global_position());
		const Vector3 feet(local.x + authored_origin.x, local.y, local.z + authored_origin.y);
		contact_to = Vector2(feet.x, feet.z);
		const ObjectID source = body->get_instance_id();
		const bool same_actor = water_wake_source == source;
		const Vector3 last = same_actor ? water_wake_last_contact : feet;
		water_wake_entry_cooldown = same_actor ? MAX(0.0, water_wake_entry_cooldown - delta) : 0.0;
		water_wake_source = source;
		water_wake_last_contact = feet;
		contact_from = Vector2(last.x, last.z);
		const real_t depth = water_level - feet.y;
		const bool near_visible_water = Rect2(Vector2(), p_extent).has_point(contact_to) &&
				MAX(Math::abs(contact_to.x - center.x), Math::abs(contact_to.y - center.y)) < CrimsonWaterWake::FIELD_SPAN * 0.48;
		if (delta > 0.0 && near_visible_water && depth > 0.0 && depth < 2.4) {
			const Vector3 velocity = get_global_basis().inverse().xform(body->get_real_velocity());
			const real_t speed = Vector2(velocity.x, velocity.z).length();
			const real_t travel = contact_from.distance_to(contact_to);
			const bool entered = water_wake_entry_cooldown == 0.0 && last.y >= water_level && velocity.y < -0.45 &&
					last.y - feet.y <= MAX(real_t(0.35), -velocity.y * real_t(delta) * 2.5);
			const bool supported = player ? player->has_movement_support() : body->is_on_floor();
			const bool walked = supported && speed > 0.12 && travel > 0.0005 && depth > 0.025;
			const bool continuous = travel <= MAX(real_t(0.75), speed * real_t(delta) * 2.5);
			// A real streamed floor contact resolves narrow shallows omitted by the distant heightfield.
			if (continuous && (walked || entered) && (_is_wet_near_point(Vector3(feet.x, -0.005, feet.z), p_extent) ||
				(walked && has_baked_terrain_contact(*body, *streaming, get_global_basis().get_column(Vector3::AXIS_Y).normalized())))) {
				if (entered) {
					water_wake_entry_cooldown = 0.25;
				}
				if (last.y > water_level) {
					contact_from = contact_from.lerp(contact_to, (last.y - water_level) / (last.y - feet.y));
				}
				real_t height = 1.8;
				if (player) {
					const CollisionShape3D *collision = Object::cast_to<CollisionShape3D>(player->get_node_or_null(player->get_collision_path()));
					if (collision) {
						const Ref<CapsuleShape3D> capsule = collision->get_shape();
						if (capsule.is_valid()) {
							height = capsule->get_height();
							radius = CLAMP(capsule->get_radius() * real_t(0.63), real_t(0.09), real_t(0.42));
						}
					}
				}
				const real_t depth_contact = Math::smoothstep(real_t(0.025), real_t(0.19), depth) *
						(real_t(1.0) - Math::smoothstep(height * real_t(0.75), height, depth));
				const real_t contact = entered ? MAX(real_t(0.45), depth_contact) : depth_contact;
				const real_t motion = entered ? MAX(speed, -velocity.y * real_t(0.55)) : speed;
				strength = contact * CLAMP(motion / real_t(3.4), real_t(0.0), real_t(1.0));
			}
		}
	} else {
		water_wake_source = ObjectID();
	}

	const Vector2 old_origin = water_wake_field.get_origin();
	water_wake_field.update(center, contact_from, contact_to, radius, strength, delta);
	if (!water_wake_field.is_active()) {
		if (water_wake_field_visible) {
			_hide_water_wake();
		}
		return;
	}
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	if (!water_wake_field_visible) {
		const Ref<Texture2D> texture = water_wake_field.get_texture();
		if (texture.is_valid()) {
			material->set_shader_parameter(SNAME("water_wake_field"), texture);
			material->set_shader_parameter(SNAME("wake_field_span"), CrimsonWaterWake::FIELD_SPAN);
			material->set_shader_parameter(SNAME("wake_field_origin"), water_wake_field.get_origin());
			material->set_shader_parameter(SNAME("wading_wakes_enabled"), true);
			water_wake_field_visible = true;
		}
	} else if (old_origin != water_wake_field.get_origin()) {
		material->set_shader_parameter(SNAME("wake_field_origin"), water_wake_field.get_origin());
	}
}

bool CrimsonTerrain::_is_wet_near_point(const Vector3 &p_point, const Vector2 &p_extent) {
	const Vector2 position(p_point.x, p_point.z);
	if (p_point.y >= 0.0 || !Rect2(Vector2(), p_extent).has_point(position)) {
		return false;
	}

	// Editing already owns the detailed surface. Runtime can classify the water
	// column with the compact bake without bringing the full sculpt data into play.
	const bool detailed = _has_height_data();
	if (!detailed) {
		const String path = get_distant_heightfield_path();
		if (water_ground_heightfield_path != path) {
			water_ground_heightfield_path = path;
			water_ground_heightfield = ResourceLoader::exists(path, "Image") ? ResourceLoader::load(path, "Image") : Ref<Resource>();
		}
		if (water_ground_heightfield.is_null() || water_ground_heightfield->get_format() != Image::FORMAT_RF ||
				water_ground_heightfield->get_size() != cell_count * DISTANT_SEGMENTS_PER_CELL + Vector2i(1, 1)) {
			return true;
		}
	}

	const int segments = detailed ? SEGMENTS_PER_CELL : DISTANT_SEGMENTS_PER_CELL;
	const Size2i sample_count = cell_count * segments + Vector2i(1, 1);
	const Vector2 sample = position * (real_t(segments) / cell_size);
	const Vector2i northwest = Vector2i(sample.floor()).min(sample_count - Vector2i(2, 2));
	const Vector2 weight = sample - Vector2(northwest);
	const auto height = [&](int p_x, int p_z) -> real_t {
		const Vector2i texel = northwest + Vector2i(p_x, p_z);
		return detailed ? heights[texel.y * sample_count.x + texel.x] : water_ground_heightfield->get_pixelv(texel).r;
	};
	const real_t ne = height(1, 0);
	const real_t sw = height(0, 1);
	// Interpolate the same two triangles used by a baked terrain quad.
	const real_t ground = weight.x + weight.y <= 1.0
			? height(0, 0) * (1.0 - weight.x - weight.y) + ne * weight.x + sw * weight.y
			: height(1, 1) * (weight.x + weight.y - 1.0) + ne * (1.0 - weight.y) + sw * (1.0 - weight.x);
	return ground < water_level && p_point.y + water_level + 0.01 >= ground;
}

void CrimsonTerrain::_set_water_wet_view(bool p_enabled) {
	if (water_has_wet_view == p_enabled) {
		return;
	}
	water_has_wet_view = p_enabled;
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	material->set_shader_parameter(SNAME("underwater_surface_visible"), p_enabled);
	if (!p_enabled) {
		water_immersion.stop();
	}
}

void CrimsonTerrain::_update_water_immersion(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent) {
	const Transform3D water_from_camera = p_world_from_water.affine_inverse() * p_camera->get_camera_transform();
	const Projection projection = p_camera->get_camera_projection();
	Vector3 corners[8];
	if (!projection.get_endpoints(water_from_camera, corners)) {
		_set_water_wet_view(false);
		return;
	}
	// The near plane can straddle the surface while the eye is still above it.
	const Vector3 center = (corners[4] + corners[5] + corners[6] + corners[7]) * 0.25;
	bool wet = _is_wet_near_point(center, p_extent);
	for (int i = 4; i < 8 && !wet; ++i) {
		wet = _is_wet_near_point(corners[i], p_extent);
	}
	_set_water_wet_view(wet);
	if (!wet) {
		return;
	}
	_stop_staged_water_reflections();
	const Ref<Environment> environment = get_world_3d()->get_environment();
	const real_t energy = environment.is_valid() ? environment->get_ambient_light_energy() : 1.0;
	const real_t illumination = Math::lerp(real_t(0.13), real_t(1.0), CLAMP(energy * real_t(1.25), real_t(0.0), real_t(1.0)));
	const Color haze = Color(0.036, 0.083, 0.075) * water_weather_tint * illumination;
	if (water_underwater_haze != haze) {
		water_underwater_haze = haze;
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("underwater_haze"), Vector3(haze.r, haze.g, haze.b));
	}
	water_immersion.update(p_camera, p_world_from_water, p_extent, haze);
}

void CrimsonTerrain::_update_staged_water_reflections(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent) {
	if (water_profile.is_null() || water_has_wet_view || p_camera->get_projection() != Camera3D::PROJECTION_PERSPECTIVE ||
			(p_camera->get_cull_mask() & water_surface->get_layer_mask()) == 0) {
		_stop_staged_water_reflections();
		return;
	}
	const Transform3D eye = p_camera->get_camera_transform();
	const Vector3 up = p_world_from_water.basis.get_column(2).cross(p_world_from_water.basis.get_column(0)).normalized();
	const real_t height = (eye.origin - p_world_from_water.origin).dot(up);
	if (height <= 0.01 || height >= 117.0) {
		_stop_staged_water_reflections();
		return;
	}

	water_screen_reflections.update(p_camera, p_world_from_water, p_extent);
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	const bool ready = water_screen_reflections.is_ready();
	if (ready) {
		const Ref<Texture2D> raw = water_screen_reflections.get_raw_texture();
		const Ref<Texture2D> filtered = water_screen_reflections.get_filtered_texture();
		if (water_ssr_raw != raw || water_ssr_filtered != filtered) {
			material->set_shader_parameter(SNAME("water_ssr_raw"), raw);
			material->set_shader_parameter(SNAME("water_ssr_filtered"), filtered);
			water_ssr_raw = raw;
			water_ssr_filtered = filtered;
		}
		if (!water_ssr_enabled || water_ssr_camera != eye) {
			material->set_shader_parameter(SNAME("water_ssr_eye"), eye.origin);
			material->set_shader_parameter(SNAME("water_ssr_camera_right"), eye.basis.get_column(0));
			material->set_shader_parameter(SNAME("water_ssr_camera_backward"), eye.basis.get_column(2));
			water_ssr_camera = eye;
		}
		const Projection projection = p_camera->get_camera_projection();
		const Vector2 scale(Math::abs(projection.columns[0].x), Math::abs(projection.columns[1].y));
		if (!water_ssr_enabled || water_ssr_projection_scale != scale) {
			material->set_shader_parameter(SNAME("water_ssr_projection_scale"), scale);
			water_ssr_projection_scale = scale;
		}
	}
	if (water_ssr_enabled != ready) {
		material->set_shader_parameter(SNAME("water_staged_ssr_enabled"), ready);
		water_ssr_enabled = ready;
	}
}

void CrimsonTerrain::_stop_staged_water_reflections() {
	if (water_surface && (water_ssr_enabled || water_ssr_raw.is_valid() || water_ssr_filtered.is_valid())) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("water_staged_ssr_enabled"), false);
		material->set_shader_parameter(SNAME("water_ssr_raw"), Ref<Texture2D>());
		material->set_shader_parameter(SNAME("water_ssr_filtered"), Ref<Texture2D>());
		water_ssr_enabled = false;
		water_ssr_raw.unref();
		water_ssr_filtered.unref();
	}
	water_screen_reflections.stop();
}

void CrimsonTerrain::_update_water_view() {
	if (!water_surface || !water_enabled || !has_terrain()) {
		return;
	}
	Camera3D *camera = _get_water_camera();
	if (!camera) {
		_stop_staged_water_reflections();
		_hide_water_rain();
		_hide_water_wake();
		_set_water_wet_view(false);
		return;
	}
	const Vector2 extent = Vector2(cell_count) * real_t(cell_size);
	const Vector3 eye = to_local(camera->get_camera_transform().origin);
	if (water_weather_rain > 0.0) {
		_update_water_rain(eye, extent);
	}
	_update_water_wake(eye, extent);
	const Vector2 authored_origin = Vector2(water_origin_cell) * real_t(cell_size);
	const Transform3D world_from_water = get_global_transform() * Transform3D(Basis(), Vector3(-authored_origin.x, water_level, -authored_origin.y));
	_update_water_immersion(camera, world_from_water, extent);
	_update_staged_water_reflections(camera, world_from_water, extent);
}

void CrimsonTerrain::_stop_water_reflection_updates() {
	if (water_reflection_probe) {
		water_reflection_probe->hide();
	}
	if (water_surface && water_surface->get_layer_mask() == WATER_REFLECTION_LAYER) {
		water_surface->set_layer_mask(1);
	}
	if (is_inside_tree()) {
		SceneTree *tree = get_tree();
		const Callable update = callable_mp(this, &CrimsonTerrain::_update_water_reflection_probe);
		if (tree->is_connected(SNAME("process_frame"), update)) {
			tree->disconnect(SNAME("process_frame"), update);
		}
	}
	water_reflection_next_update = 0;
}

Camera3D *CrimsonTerrain::_get_water_camera() const {
	Camera3D *camera = get_viewport()->get_camera_3d();
#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_editor_hint()) {
		Node3DEditor *editor = Node3DEditor::get_singleton();
		camera = editor && editor->is_visible_in_tree() && editor->get_last_used_viewport()->is_visible_in_tree()
				? editor->get_last_used_viewport()->get_camera_3d()
				: nullptr;
	}
#endif
	return camera && camera->get_world_3d() == get_world_3d() ? camera : nullptr;
}

void CrimsonTerrain::_update_water_reflection_probe() {
	const Camera3D *camera = _get_water_camera();
	if (!camera) {
		return;
	}
	const Transform3D eye_transform = camera->get_camera_transform();
	const Vector3 camera_position = to_local(eye_transform.origin);
	const Vector2 extent = Vector2(cell_count) * real_t(cell_size);
	const Vector2 origin = Vector2(water_origin_cell) * real_t(cell_size);
	const Vector2 authored_xz = Vector2(camera_position.x, camera_position.z) + origin;
	const real_t camera_height = camera_position.y - water_level;
	const real_t camera_far = camera->get_far();
	const Rect2 probe_area(Vector2(), extent);
	const bool capture = camera_height > 0.05 && camera_height < WATER_REFLECTION_HEIGHT_LIMIT &&
			Math::is_finite(camera_far) && camera_far > 0.01 &&
			probe_area.grow(WATER_REFLECTION_EDGE_MARGIN).has_point(authored_xz) &&
			-eye_transform.basis.get_column(2).y < 0.5 &&
			(camera->get_cull_mask() & WATER_REFLECTION_LAYER) != 0;
	if (!capture) {
		if (water_reflection_probe && water_reflection_probe->is_visible()) {
			water_reflection_probe->hide();
			water_surface->set_layer_mask(1);
			water_reflection_next_update = 0;
		}
		return;
	}

	// ReflectionProbe clamps its range to preserve depth precision with a 1 cm near plane.
	const float capture_far = MIN(float(camera_far), 262'144.0f);
	// The renderer can extend the capture to fit its influence box. Keep that box inside short clips.
	const Vector3 probe_size = Vector3(1500.0, 340.0, 1500.0).min(Vector3(capture_far, capture_far, capture_far) * 2.0);
	const uint32_t cull_mask = camera->get_cull_mask() & ~WATER_REFLECTION_LAYER;
	if (!water_reflection_probe) {
		water_reflection_probe = memnew(ReflectionProbe);
		water_reflection_probe->set_name(SNAME("TerrainWaterReflection"));
		water_reflection_probe->set_size(probe_size);
		water_reflection_probe->set_max_distance(capture_far);
		water_reflection_probe->set_blend_distance(160.0);
		water_reflection_probe->set_mesh_lod_threshold(4.0);
		water_reflection_probe->set_intensity(0.58);
		water_reflection_probe->set_ambient_mode(ReflectionProbe::AMBIENT_DISABLED);
		water_reflection_probe->set_cull_mask(cull_mask);
		water_reflection_probe->set_reflection_mask(WATER_REFLECTION_LAYER);
		water_reflection_probe->set_position(camera_position);
		water_surface->set_layer_mask(WATER_REFLECTION_LAYER);
		add_child(water_reflection_probe, false, INTERNAL_MODE_BACK);
	}
	const Ref<Environment> environment = get_world_3d()->get_environment();
	const Color ambient = environment.is_valid() ? environment->get_ambient_light_color() : Color();
	const float ambient_energy = environment.is_valid() ? environment->get_ambient_light_energy() : 0.0f;
	const float fog_density = environment.is_valid() ? environment->get_fog_density() : 0.0f;
	const uint64_t now = OS::get_singleton()->get_ticks_msec();
	const Vector3 drift = camera_position - water_reflection_probe->get_position();
	const bool moved = Vector2(drift.x, drift.z).length_squared() >= WATER_REFLECTION_HORIZONTAL_UPDATE * WATER_REFLECTION_HORIZONTAL_UPDATE ||
			Math::abs(drift.y) >= WATER_REFLECTION_VERTICAL_UPDATE;
	const bool range_changed = capture_far != water_reflection_probe->get_max_distance();
	const bool key_turned = !water_reflection_key_direction.is_zero_approx() && water_reflection_color_delta(water_reflection_key_radiance, Color()) > 0.0f &&
			water_reflection_key_direction.dot(water_reflection_captured_key_direction) < WATER_REFLECTION_KEY_DIRECTION_DOT;
	const bool light_changed = Math::abs(ambient_energy - water_reflection_ambient_energy) > 0.08f ||
			Math::abs(fog_density - water_reflection_fog_density) > 0.00015f ||
			water_reflection_color_delta(ambient, water_reflection_ambient) > 0.07f ||
			water_reflection_color_delta(water_reflection_sky_top, water_reflection_captured_sky_top) > WATER_REFLECTION_COLOR_THRESHOLD ||
			water_reflection_color_delta(water_reflection_sky_horizon, water_reflection_captured_sky_horizon) > WATER_REFLECTION_COLOR_THRESHOLD ||
			water_reflection_color_delta(water_reflection_sky_lower, water_reflection_captured_sky_lower) > WATER_REFLECTION_COLOR_THRESHOLD ||
			water_reflection_color_delta(water_reflection_key_radiance, water_reflection_captured_key_radiance) > WATER_REFLECTION_COLOR_THRESHOLD || key_turned;
	if (now < water_reflection_next_update || (!moved && !range_changed && !light_changed && cull_mask == water_reflection_probe->get_cull_mask() && water_reflection_probe->is_visible())) {
		return;
	}

	water_surface->set_layer_mask(WATER_REFLECTION_LAYER);
	if (cull_mask != water_reflection_probe->get_cull_mask()) {
		water_reflection_probe->set_cull_mask(cull_mask);
	}
	if (range_changed) {
		water_reflection_probe->set_size(probe_size);
		water_reflection_probe->set_max_distance(capture_far);
	}
	water_reflection_probe->set_position(camera_position);
	water_reflection_probe->reset_physics_interpolation();
	water_reflection_probe->show();
	// Requeue the cached probe after a significant view or lighting change.
	water_reflection_probe->set_update_mode(ReflectionProbe::UPDATE_ONCE);
	water_reflection_captured_sky_top = water_reflection_sky_top;
	water_reflection_captured_sky_horizon = water_reflection_sky_horizon;
	water_reflection_captured_sky_lower = water_reflection_sky_lower;
	water_reflection_captured_key_direction = water_reflection_key_direction;
	water_reflection_captured_key_radiance = water_reflection_key_radiance;
	water_reflection_ambient = ambient;
	water_reflection_ambient_energy = ambient_energy;
	water_reflection_fog_density = fog_density;
	water_reflection_next_update = now + WATER_REFLECTION_UPDATE_INTERVAL_MSEC;
}

void CrimsonTerrain::_refresh_water_surface() {
	if (is_inside_tree() && has_terrain()) {
		const Ref<World3D> world = get_viewport()->find_world_3d();
		if (world.is_valid()) {
			const StringName group = vformat("_crimson_water_%d", world->get_scenario().get_id());
			if (group != water_rendering_group) {
				if (water_rendering_group != StringName()) {
					remove_from_group(water_rendering_group);
				}
				water_rendering_group = group;
				add_to_group(water_rendering_group);
			}
		}
	}
	if (!is_inside_tree() || !water_enabled || !has_terrain()) {
		if (water_surface) {
			water_surface->hide();
		}
		_stop_staged_water_reflections();
		_stop_water_reflection_updates();
		_set_water_view_processing();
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
		material->set_shader_parameter(SNAME("weather_water_tint"), water_weather_tint);
		material->set_shader_parameter(SNAME("weather_rain_intensity"), water_weather_rain);
		water_surface->set_material_override(material);
		_update_water_flow_uniforms();
		_update_water_profile_uniforms();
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
	_set_water_view_processing();
	if (water_scene_reflections && DisplayServer::get_singleton()->get_name() != "headless" &&
			RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus") {
		SceneTree *tree = get_tree();
		const Callable update = callable_mp(this, &CrimsonTerrain::_update_water_reflection_probe);
		if (!tree->is_connected(SNAME("process_frame"), update)) {
			tree->connect(SNAME("process_frame"), update);
		}
	} else {
		_stop_water_reflection_updates();
	}
}
