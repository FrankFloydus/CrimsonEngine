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

#include "crimson_terrain_mesh_geometry.h"

#include "crimson_water_surface_material.h"
#include "player_character.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "core/templates/local_vector.h"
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
constexpr float WATER_REFLECTION_EDGE_MARGIN = 40.0f;
constexpr float WATER_REFLECTION_HEIGHT_LIMIT = 78.0f;
constexpr float WATER_REFLECTION_CAPTURE_HEIGHT = 3.0f;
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
uniform bool water_surface_river = false;
uniform vec2 water_authored_origin = vec2(0.0);
uniform float water_river_flow_speed : hint_range(0.0, 12.0, 0.05) = 0.85;
uniform bool water_river_foam_mask_enabled = false;
uniform sampler2D water_river_foam_mask : repeat_enable, filter_linear_mipmap_anisotropic;
uniform vec4 weather_water_tint = vec4(1.0);
uniform bool water_profile_enabled = false;
uniform bool water_staged_ssr_enabled = false;
uniform float water_staged_ssr_strength = 0.0;
uniform sampler2D water_ssr_raw : hint_default_black, repeat_disable, filter_linear;
uniform sampler2D water_ssr_filtered : hint_default_black, repeat_disable, filter_linear;
uniform sampler2D water_ssr_camera : hint_default_black, repeat_disable, filter_nearest;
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
// Water-surface XZ velocity and world-space speed in meters per second.
uniform vec3 weather_water_wind = vec3(0.0);
uniform vec2 weather_water_wind_phase = vec2(0.0);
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
varying vec2 river_course;
varying float river_bank_coordinate;
varying float river_backing_fade;
varying vec2 river_heading;
varying vec3 river_surface_up;
varying vec2 river_rapid_flow;
varying vec2 river_impact_flow;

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
					float full_support_height = water_surface_river ? 0.10 : 0.18;
					confidence *= mix(1.0, support * smoothstep(0.015, full_support_height, hit_height), grazing);
					mip = max(mip, (water_surface_river ? 1.4 : 2.65) * grazing);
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
	river_course = vec2(CUSTOM0.x, UV.y);
	river_bank_coordinate = UV.x;
	// Ordinary reaches store only CUSTOM0.x. The waterfall underlay uses
	// the unused second channel to feather the inner edge of each strip.
	river_backing_fade = CUSTOM0.y;
	river_heading = UV2;
	river_rapid_flow = CUSTOM1.xy;
	river_impact_flow = CUSTOM2.xy;
	river_surface_up = vec3(0.0, 1.0, 0.0);
	if (water_surface_river) {
		surface_xz = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xz + water_authored_origin;
		river_heading = (MODEL_MATRIX * vec4(UV2.x, 0.0, UV2.y, 0.0)).xz;
		river_surface_up = MODEL_NORMAL_MATRIX * NORMAL;
	}
}

)CRIMSON_WATER"
		R"CRIMSON_WATER(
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

vec2 sample_river_wave(sampler2D normal_texture, vec2 frequency, vec2 travel, mat2 heading, vec2 offset) {
	vec2 coordinates = (heading * river_course - travel) * frequency + offset;
	return transpose(heading) * (texture(normal_texture, coordinates).xy * 2.0 - 1.0);
}

float river_whitewater(vec2 course, vec2 dx, vec2 dy) {
	// The broad layer breaks up into long, fast tongues. The lace drifts at a
	// different rate and pinches the edges of those tongues into small strands.
	const vec2 billow_scale = vec2(0.139, 0.083);
	const vec2 lace_scale = vec2(0.49, 0.235);
	vec2 billow_uv = course * billow_scale + vec2(0.35, 0.57);
	vec3 billow = textureGrad(water_river_foam_mask, billow_uv, dx * billow_scale, dy * billow_scale).rgb;
	vec2 lace_uv = (course + vec2((billow.g - 0.5) * 0.46, TIME * water_river_flow_speed * 0.21)) * lace_scale;
	float lace = textureGrad(water_river_foam_mask, lace_uv, dx * lace_scale, dy * lace_scale).r;
	float tongues = smoothstep(0.46, 0.76, billow.r * 0.8 + billow.b * 0.20);
	float strands = smoothstep(0.40, 0.75, lace);
	return tongues * (0.33 + 0.67 * strands) + (1.0 - tongues) * strands * 0.13;
}

float river_impact_whitewater(vec2 course, vec2 dx, vec2 dy, float distance_from_toe, float bank) {
	// The hit renews foam at the toe. Fragments keep moving on the receiving
	// river surface as they thin out and the darker water shows through.
	const vec2 churn_scale = vec2(0.34, 0.31);
	const mat2 shear = mat2(vec2(1.0, -0.28), vec2(0.24, 1.0));
	const vec2 lace_scale = vec2(0.87, 1.04);
	course.y -= TIME * max(1.05 - water_river_flow_speed, 0.0);
	vec2 churn_uv = course * churn_scale + vec2(0.23, 0.59);
	vec3 churn = water_river_foam_mask_enabled ?
			textureGrad(water_river_foam_mask, churn_uv, dx * churn_scale, dy * churn_scale).rgb :
			textureGrad(swell_normals, churn_uv, dx * churn_scale, dy * churn_scale).xyx;
	vec2 broken_course = vec2(0.43 * (churn.g - 0.5), 0.16 * TIME * water_river_flow_speed) + course;
	vec2 lace_uv = (shear * broken_course) * lace_scale + vec2(0.69, 0.16);
	vec2 lace_dx = (shear * dx) * lace_scale;
	vec2 lace_dy = (shear * dy) * lace_scale;
	vec3 lace = water_river_foam_mask_enabled ?
			textureGrad(water_river_foam_mask, lace_uv, lace_dx, lace_dy).rgb :
			textureGrad(ripple_normals, lace_uv, lace_dx, lace_dy).xyx;
	// Different parts of the curtain feed the pool unevenly. The footprint
	// changes across the river independently of the foam traveling through it.
	vec2 feed_uv = vec2(0.43 + course.x * 0.093, 0.72 - TIME * 0.023) + vec2((churn.g - 0.5) * 0.055, 0.0);
	float feed = water_river_foam_mask_enabled ?
			textureGrad(water_river_foam_mask, feed_uv, vec2(dx.x * 0.093, 0.0), vec2(dy.x * 0.093, 0.0)).b :
			churn.g;
	float lane = smoothstep(0.10, 0.79, feed * 0.74 + churn.g * 0.26);
	float displaced_toe = distance_from_toe - (0.14 + 1.02 * churn.g);
	float reach = mix(1.18, 3.54, lane);
	float core = smoothstep(-0.91, -0.12, displaced_toe) * (1.0 - smoothstep(reach * 0.27, reach, displaced_toe));
	float pockets = smoothstep(0.16, 0.72, max(churn.r, lace.b * 0.90));
	float bubbles = smoothstep(0.14, 0.68, lace.r * 0.54 + lace.b * 0.46);
	float bands = smoothstep(0.048, 0.19 + 0.064 * churn.g, bank);
	float broken_surge = core * mix(0.38, 1.0, lane) * max(pockets * (0.45 + 0.55 * bubbles),
			bubbles * smoothstep(0.22, 0.73, churn.b) * 0.64);

	float tail = smoothstep(0.33, 1.67, distance_from_toe) *
			(1.0 - smoothstep(2.24, mix(5.15, 9.1, lane), distance_from_toe));
	float fragments = smoothstep(0.24, 0.83, churn.b * 0.62 + lace.r * 0.38) * (0.12 + 0.88 * bubbles);
	return bands * max(0.80 * broken_surge, 0.37 * fragments * tail);
}

float cascade_froth_bed(vec2 source, vec2 dx, vec2 dy, vec2 extent, float radial_tile, float phase) {
	const float wraps = 5.0 / TAU;
	const float period = 1.5;
	float radius_squared = max(dot(source, source), 0.012);
	float radius = length(source);
	float angle = atan(source.y, source.x + 0.00001);
	vec2 uv = vec2(angle * wraps + phase, radius / radial_tile - TIME / period);
	// The integer angular repeats join across the atan seam. Explicit gradients
	// keep the opposite sides of that seam from selecting a coarse mip.
	vec2 tangent_gradient = vec2(-source.y, source.x) * (wraps / radius_squared);
	vec2 radial_gradient = source / (sqrt(radius_squared) * radial_tile);
	vec2 uv_dx = vec2(dot(tangent_gradient, dx), dot(radial_gradient, dx));
	vec2 uv_dy = vec2(dot(tangent_gradient, dy), dot(radial_gradient, dy));
	vec3 mass = textureGrad(water_river_foam_mask, uv, uv_dx, uv_dy).rgb;
	vec2 lace_scale = vec2(2.0, 3.0);
	vec2 lace_uv = uv * lace_scale + vec2(0.58 + mass.g * 0.24, phase * 1.71 + mass.b * 0.18);
	vec3 lace = textureGrad(water_river_foam_mask, lace_uv, uv_dx * lace_scale, uv_dy * lace_scale).rgb;

	float reach = length(source / extent);
	float ragged_edge = reach + (mass.b - 0.5) * 0.20;
	float footprint = 1.0 - smoothstep(0.38, 1.00, ragged_edge);
	float clusters = smoothstep(0.12, 0.53, dot(mass, vec3(0.15, 0.63, 0.22)));
	float pores = smoothstep(0.22, 0.71, max(lace.r, lace.b * 0.83));
	float froth = max(clusters * (0.50 + 0.50 * pores), pores * (0.20 + 0.36 * mass.g));
	return footprint * froth;
}

float cascade_pool_aeration(vec2 pool, vec2 dx, vec2 dy, float bank) {
	// The churn anchor is offset across the stream and below the toe. Its two
	// overlapping foam beds each loop in 1.5 s, with distinct radial tiling.
	const vec2 churn = vec2(-1.52, 0.734);
	vec2 source = pool - churn;
	float broad = cascade_froth_bed(source - vec2(0.09, 0.47), dx, dy, vec2(4.18, 4.15), 1.92, 0.14);
	float burst = cascade_froth_bed(source + vec2(0.34, 0.12), dx, dy, vec2(2.58, 2.79), 4.14, 0.57);
	const vec2 contact_scale = vec2(0.30, 0.43);
	vec2 contact_uv = pool * contact_scale + vec2(0.023 * TIME, -0.53 * TIME);
	vec3 contact_field = textureGrad(water_river_foam_mask, contact_uv, dx * contact_scale, dy * contact_scale).rgb;
	const vec2 front_scale = vec2(0.105, 0.29);
	vec2 front_uv = pool * front_scale + vec2(0.17, -0.31 * TIME);
	float swell = textureGrad(water_river_foam_mask, front_uv, dx * front_scale, dy * front_scale).g;
	float front = pool.y - (swell - 0.5) * 1.45;
	float contact_slope = smoothstep(-0.47, 0.12, front) * (1.0 - smoothstep(0.50, 2.45, front));
	float clusters = smoothstep(0.20, 0.65, 0.25 * contact_field.r + 0.29 * contact_field.b + 0.46 * swell);
	float contact = contact_slope * clusters * 0.59;
	float foam = 1.0 - (1.0 - 0.72 * broad) * (1.0 - 0.71 * burst) * (1.0 - contact);
	float wet_edges = smoothstep(0.022, 0.10, bank) * smoothstep(-1.03, -0.23, pool.y);
	return min(foam * wet_edges, 0.95);
}

)CRIMSON_WATER"
		R"CRIMSON_WATER(
vec3 river_impact_ripple(vec2 pool_position) {
	// Each irregular section of the strike launches a short arc. Keep the
	// motion world-aligned by working in the receiving river's coordinates.
	const float source_spacing = 3.15;
	float source = floor(pool_position.x / source_spacing + 0.5);
	float phase_offset = fract(sin(source * 18.73 + 3.17) * 53.17);
	vec2 from_source = vec2(pool_position.x - source * source_spacing, max(pool_position.y + 0.30, 0.04));
	float lane = 1.0 - smoothstep(0.68, 1.56, abs(from_source.x));
	float distance_from_source = length(from_source * vec2(0.82, 1.0));
	float speed = 2.35 + 0.47 * phase_offset + 0.39 * min(water_river_flow_speed, 3.0);
	float cycle = fract((TIME - distance_from_source / speed) * (1.23 + 0.43 * phase_offset) + phase_offset);
	float packet = 1.0 - smoothstep(0.023, 0.16, abs(cycle - 0.38));
	float runout = smoothstep(-0.28, 0.12, pool_position.y) * (1.0 - smoothstep(1.15, 3.4, pool_position.y));
	float front = sin((cycle - 0.38) * 22.0) * packet * lane * runout;
	vec2 ripple_slope = normalize(from_source) * (front * 0.098);
	return vec3(ripple_slope, packet * lane * runout);
}

float filtered_water_glint(float alignment, float power, float variance) {
	float filtered_power = power / (1.0 + power * variance);
	return pow(max(alignment, 0.00001), filtered_power) * (filtered_power / power);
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
)CRIMSON_WATER"
		R"CRIMSON_WATER(
void fragment() {
	vec4 flow_offsets = vec4(0.0);
	float flow_blend = 0.0;
	if (water_flow_enabled && !water_surface_river) {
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
	vec2 swell;
	vec2 crosswind;
	vec2 ripples;
	vec2 wave_slope;
	vec2 river_direction = vec2(1.0, 0.0);
	mat2 course_basis = mat2(1.0);
	mat3 view_normal_matrix = mat3(VIEW_MATRIX) * MODEL_NORMAL_MATRIX;
	vec2 fast_course = vec2(river_course.x, river_rapid_flow.x - TIME * water_river_flow_speed);
	vec2 fast_dx = dFdx(fast_course);
	vec2 fast_dy = dFdy(fast_course);
	vec2 pool_course = vec2(river_course.x, river_impact_flow.x);
	vec2 pool_dx = dFdx(pool_course);
	vec2 pool_dy = dFdy(pool_course);
	// The authored cascade sets the receiving reach and transition to 2.
	// Other rivers use 1 for the existing generic surface impact.
	float impact_strength = min(river_impact_flow.y, 1.0);
	bool cascade_pool = river_impact_flow.y > 1.5 && water_river_foam_mask_enabled;
	float rapid_weight = 0.0;
	float impact_weight = 0.0;
	vec2 impact_slope = vec2(0.0);
	float impact_ripple = 0.0;
	if (water_surface_river) {
		if (dot(river_heading, river_heading) > 0.0001) {
			river_direction = normalize(river_heading);
		}
		course_basis = mat2(vec2(river_direction.y, -river_direction.x), river_direction);
		float travel = TIME * water_river_flow_speed;
		// Both coordinates are metres. Long current waves and angled wind waves
		// keep their scale through wide pools and narrow bends.
		const mat2 wind_heading = mat2(vec2(0.94, -0.342), vec2(0.342, 0.94));
		const mat2 ripple_heading = mat2(vec2(0.792, 0.610), vec2(-0.610, 0.792));
		swell = course_basis * sample_river_wave(swell_normals, vec2(0.116, 0.040), vec2(0.0, 0.62) * travel, mat2(1.0), vec2(0.18, 0.37));
		crosswind = course_basis * sample_river_wave(crosswind_normals, vec2(0.182, 0.102), vec2(0.13, 0.84) * travel, wind_heading, vec2(0.67, 0.71));
		ripples = course_basis * sample_river_wave(ripple_normals, vec2(0.365, 0.245), vec2(-0.28, 1.12) * travel, ripple_heading, vec2(0.40, 0.56));
		wave_slope = swell * 0.32 + crosswind * 0.22 + ripples * 0.17;
		rapid_weight = river_rapid_flow.y * smoothstep(0.035, 0.13, river_bank_coordinate) *
				smoothstep(0.035, 0.13, 1.0 - river_bank_coordinate) * (1.0 - smoothstep(60.0, 145.0, length(VERTEX)));
		impact_weight = impact_strength * (1.0 - smoothstep(2.1, 12.5, river_impact_flow.x)) *
				smoothstep(0.032, 0.16, min(river_bank_coordinate, 1.0 - river_bank_coordinate));
		if (rapid_weight > 0.005) {
			const vec2 scale = vec2(0.27, 0.170);
			vec2 choppy = textureGrad(crosswind_normals, fast_course * scale + vec2(0.63, 0.15), fast_dx * scale, fast_dy * scale).xy * 2.0 - 1.0;
			float rapid_slope = cascade_pool ? mix(0.28, 0.082, impact_weight) : 0.28;
			wave_slope += course_basis * choppy * (rapid_slope * rapid_weight);
		}
		if (impact_weight > 0.005) {
			if (cascade_pool) {
				// The pool current moves its normals more slowly than the
				// whitewater driven outward from the strike.
				const vec2 scale = vec2(0.257);
				vec2 chop_uv = (pool_course - vec2(-0.14, 0.72) * TIME) * scale + vec2(0.71, 0.34);
				vec2 short_chop = textureGrad(ripple_normals, chop_uv, pool_dx * scale, pool_dy * scale).xy * 2.0 - 1.0;
				impact_slope = course_basis * (short_chop * 0.17);
				wave_slope = mix(wave_slope, impact_slope + wave_slope * 0.47, impact_weight * 0.69);
			} else {
				const mat2 skew = mat2(vec2(0.83, -0.56), vec2(0.56, 0.83));
				const vec2 scale = vec2(0.81, 0.68);
				vec2 chop_uv = (skew * fast_course) * scale + vec2(0.71, 0.34);
				vec2 short_chop = textureGrad(ripple_normals, chop_uv, (skew * fast_dx) * scale, (skew * fast_dy) * scale).xy * 2.0 - 1.0;
				vec3 pulse = river_impact_ripple(pool_course);
				impact_slope = course_basis * (transpose(skew) * short_chop * 0.24 + pulse.xy);
				impact_ripple = pulse.z;
				wave_slope = mix(wave_slope, impact_slope + wave_slope * 0.15, impact_weight * 0.79);
			}
		}
		vec3 world_up = dot(river_surface_up, river_surface_up) > 0.0001 ? normalize(river_surface_up) : vec3(0.0, 1.0, 0.0);
		vec3 world_axis = abs(world_up.x) < 0.98 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
		vec3 world_z = normalize(cross(world_axis, world_up));
		vec3 world_x = cross(world_up, world_z);
		view_normal_matrix = mat3(VIEW_MATRIX) * mat3(world_x, world_up, world_z);
	} else {
		swell = sample_wave(swell_normals, mat2(vec2(0.94, 0.342), vec2(-0.342, 0.94)), 24.0, vec2(-0.027, 0.014), flow_offsets, flow_blend);
		crosswind = sample_wave(crosswind_normals, mat2(vec2(0.423, 0.906), vec2(-0.906, 0.423)), 11.0, vec2(0.023, -0.058), flow_offsets, flow_blend);
		ripples = sample_wave(ripple_normals, mat2(vec2(0.669, -0.743), vec2(0.743, 0.669)), 5.3, vec2(-0.082, -0.029), flow_offsets, flow_blend);
		wave_slope = swell * 0.58 + crosswind * 0.35 + ripples * 0.23;
	}

	vec2 footprint_x = dFdx(surface_xz);
	vec2 footprint_y = dFdy(surface_xz);
	// Advect short waves downwind without rotating the texture when gusts change. Current
	// and waterfall impact remain dominant in fast reaches.
	float river_turbulence = clamp(max(rapid_weight, impact_weight), 0.0, 1.0);
	float wind_response = water_surface_river ? mix(0.62, 0.20, river_turbulence) : 1.0;
	float wind_chop = smoothstep(0.65, 17.0, weather_water_wind.z) * wind_response;
	vec2 weather_wave_slope = vec2(0.0);
	if (wind_chop > 0.0) {
		const float chop_frequency = 0.30;
		vec2 uv = surface_xz * chop_frequency - weather_water_wind_phase;
		vec2 chop = textureGrad(crosswind_normals, uv, footprint_x * chop_frequency, footprint_y * chop_frequency).xy * 2.0 - 1.0;
		vec2 direction = weather_water_wind.xy / max(length(weather_water_wind.xy), 0.0001);
		weather_wave_slope = (chop * 0.21 + direction * dot(chop, direction) * 0.39) * wind_chop;
		wave_slope = wave_slope * (1.0 + 0.08 * wind_chop) + weather_wave_slope;
	}
	vec2 surface_normal = wave_slope;

	// A finer sample only contributes where the eye can resolve capillary waves.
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
	} else if (water_surface_river && weather_rain_intensity > 0.0 && pixel_span < 0.13 && length(VERTEX) < 23.0) {
		// The coastal impact field only covers a single elevation. Short-lived
		// river ripples use authored coordinates so they stay put through rebases.
		vec2 p = surface_xz * 2.65;
		vec2 cell = floor(p);
		vec3 random = fract(sin(vec3(dot(cell, vec2(127.1, 311.7)),
				dot(cell, vec2(269.5, 183.3)), dot(cell, vec2(159.3, 257.9)))) * 43758.5453);
		float phase = TIME * (1.12 + random.z * 0.49) + random.x;
		float life = fract(phase);
		// Change the hit location and radius between pulses in each cell.
		vec3 event = fract(random.yzx + floor(phase) * vec3(0.618034, 0.414214, 0.732051));
		float occurrence = step(1.0 - 0.58 * weather_rain_intensity, event.z);
		vec2 offset = fract(p) - mix(vec2(0.27), vec2(0.73), event.xy);
		float distance_to_drop = length(offset);
		float crest = distance_to_drop - (0.018 + life * mix(0.14, 0.29, event.x));
		float width = 0.025 + pixel_span * 0.90;
		float ring = 1.0 - smoothstep(0.0, width, abs(crest));
		float fade = smoothstep(0.0, 0.08, life) * (1.0 - smoothstep(0.17, 0.81, life));
		fade *= (1.0 - smoothstep(0.045, 0.13, pixel_span)) * (1.0 - smoothstep(12.0, 23.0, length(VERTEX)));
		float strength = occurrence * weather_rain_intensity * fade * ring;
		surface_normal += offset / max(distance_to_drop, 0.001) * (0.13 * strength * clamp(crest / width, -1.0, 1.0));
		rain_crest = strength * 0.14;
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
	vec2 river_footprint_x = dFdx(river_course);
	vec2 river_footprint_y = dFdy(river_course);
	if (capillary_weight > 0.0) {
		// Explicit gradients keep anisotropic mip selection well defined inside this branch.
		if (water_surface_river) {
			vec2 frequency = vec2(0.89, 0.74);
			vec2 uv = (river_course - vec2(0.0, TIME * water_river_flow_speed * 1.72)) * frequency + vec2(0.43, 0.71);
			vec2 capillary = textureGrad(ripple_normals, uv, river_footprint_x * frequency, river_footprint_y * frequency).xy;
			surface_normal += course_basis * (capillary * 2.0 - 1.0) * (0.24 * capillary_weight);
		} else {
			mat2 rotation = mat2(vec2(0.966, -0.259), vec2(0.259, 0.966));
			vec2 uv = rotation * surface_xz / 0.93 + vec2(0.43, 0.71) + TIME * vec2(0.137, -0.043);
			vec2 capillary = textureGrad(ripple_normals, uv, rotation * footprint_x / 0.93, rotation * footprint_y / 0.93).xy;
			surface_normal += transpose(rotation) * (capillary * 2.0 - 1.0) * (0.30 * capillary_weight);
		}
	}

	)CRIMSON_WATER"
		R"CRIMSON_WATER(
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
		ALPHA = water_surface_river ? 1.0 - smoothstep(0.0, 1.0, river_backing_fade) : 1.0;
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
)CRIMSON_WATER"
		R"CRIMSON_WATER(
		float shifted_depth = textureLod(scene_depth, refraction_uv, 0.0).r;
		vec3 shifted_bed = shifted_depth > 0.0 ? view_position(refraction_uv, shifted_depth, INV_PROJECTION_MATRIX) : VERTEX;
		// A refracted sample has to land on an opaque surface below the water plane.
		float shift_fade = water_surface_river ? 0.26 : 0.48;
		float safe_offset = smoothstep(0.012, shift_fade, dot(VERTEX - shifted_bed, up)) *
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
		float water_opacity = 1.0;
		if (water_profile_enabled) {
			// Depth tint and transmission follow the bed reached by the accepted refraction sample.
			if (depth > 0.0 || safe_offset > 0.0) {
				optical_path = clamp(distance(VERTEX, refracted_bed), 0.0, optical_far);
				if (water_surface_river) {
					// At a shallow shore, limit the grazing camera path by the
					// shorter path of light refracted through the submerged bed.
					float bed_depth = max(dot(VERTEX - refracted_bed, up), 0.0);
					float eye_height = clamp(dot(viewer, up), 0.0, 1.0);
					float inside_cosine = sqrt(1.0 - (1.0 - eye_height * eye_height) / (1.333 * 1.333));
					float shallow_path = min(optical_path, bed_depth / inside_cosine);
					optical_path = mix(shallow_path, optical_path, smoothstep(0.18, 0.78, bed_depth));
				}
			}
			float clear_fraction = clamp((optical_far - optical_path) / (optical_far - water_optics_fog.x), 0.0, 1.0);
			float transmitted = pow(clear_fraction, water_optics_fog.z);
			float optical_depth = clamp(optical_path / optical_far, 0.0, 1.0);
			water_opacity = 1.0 - transmitted;
			// The river takes its depth color from the profile and weather multiplier.
			vec3 absorption = water_surface_river ? vec3(0.0) : vec3(0.36, 0.12, 0.0);
			transmission = transmitted * (vec3(1.0) - absorption * (1.0 - clear_fraction));
			water_tint = mix(water_shallow_color, water_deep_color, optical_depth) * weather_water_tint.rgb;
			distant_blend = smoothstep(57.0, 117.0, length(VERTEX));
			fresnel *= depth_gains.x;
			if (water_surface_river) {
				fresnel *= smoothstep(0.006, 0.085, depth_y);
			} else {
				fresnel = mix(fresnel, 1.0, distant_blend);
			}
		} else {
			transmission = exp(-vec3(0.49, 0.22, 0.145) * min(distance(VERTEX, refracted_bed), 48.0));
			water_tint = mix(vec3(0.063, 0.218, 0.174), vec3(0.013, 0.086, 0.093), smoothstep(0.35, 7.0, depth_y));
		}

		// Each crest moves the shallow foam front. The smaller crosswind pattern breaks it into patches.
		float crest = clamp(swell.x * 0.56 + crosswind.y * 0.38, -0.65, 0.65);
		float shore_depth = depth_y - crest * (water_surface_river ? 0.065 : 0.16);
		float shore_span = water_surface_river ? 0.13 : 0.48;
		float shore = smoothstep(0.008, 0.042, depth_y) * (1.0 - smoothstep(shore_span * 0.25, shore_span, shore_depth));
		float lace = smoothstep(-0.12, 0.34, crosswind.y + ripples.x * 0.66 + crest * 0.38);
		float foam = 0.39 * shore * lace;
		float impact_foam = 0.0;
		if (water_surface_river) {
			// Islands, banks and protruding stones all generate a shallow
			// contact contour in scene depth. Break it with the existing
			// advected normals in river space so it reads as flowing lace.
			vec2 current_ripples = transpose(course_basis) * ripples;
			vec2 current_crosswind = transpose(course_basis) * crosswind;
			float strands = smoothstep(0.036, 0.25, current_ripples.x * 0.59 + current_crosswind.y * 0.41);
			float flow = smoothstep(0.40, 2.90, water_river_flow_speed);
			float resolved = 1.0 - smoothstep(0.10, 0.32, pixel_span);
			foam = 0.17 * flow * resolved * shore * strands;
			float supported = smoothstep(0.021, 0.19, depth_y);
			float rapid_foam = 0.0;
			if (water_river_foam_mask_enabled && rapid_weight > 0.005) {
				float impact_runout = impact_strength * (1.0 - smoothstep(3.6, 15.0, river_impact_flow.x));
				float runout_attenuation = cascade_pool ? 0.88 : 0.59;
				rapid_foam = 0.66 * rapid_weight * supported * river_whitewater(fast_course, fast_dx, fast_dy) *
						(1.0 - runout_attenuation * impact_runout);
			}
			if (impact_strength > 0.0 && river_impact_flow.x < 9.1 && length(VERTEX) < 110.0) {
				float near_strike = 1.0 - smoothstep(1.8, 9.1, river_impact_flow.x);
				float bank = min(river_bank_coordinate, 1.0 - river_bank_coordinate);
				float aerated = cascade_pool ? cascade_pool_aeration(pool_course, pool_dx, pool_dy, bank) :
						river_impact_whitewater(fast_course, fast_dx, fast_dy, river_impact_flow.x, bank);
				impact_foam = aerated * impact_strength * supported * (1.0 - smoothstep(57.0, 110.0, length(VERTEX)));
				impact_foam += (1.0 - impact_foam) * (0.16 * impact_ripple * impact_weight * supported);
				rapid_foam = max(rapid_foam * (1.0 - 0.77 * near_strike), impact_foam);
			}
			foam += (1.0 - foam) * rapid_foam;
		}

		// Water tint and foam are shaded by the same lights and shadows as the shore.
		// Rain on the river disturbs the reflected light without painting bright rings onto it.
		float rain_scatter = rain_crest * (water_surface_river ? 0.18 : 1.0);
		vec3 impact_scatter = vec3(0.065, 0.088, 0.094) * (rain_scatter + wake_crest * 0.85) * (1.0 - foam);
		vec3 impact_tint = cascade_pool ? vec3(0.77, 0.78, 0.72) : vec3(0.65, 0.71, 0.67);
		vec3 foam_tint = mix(vec3(0.53, 0.66, 0.62), impact_tint, smoothstep(0.035, 0.42, impact_foam));
		vec3 surface_color = mix(water_tint * (vec3(1.0) - transmission) * (1.0 - fresnel), foam_tint, foam) + impact_scatter;
		ALBEDO = water_profile_enabled ? water_from_linear(surface_color) : surface_color * weather_water_tint.rgb;
		// Broaden specular highlights only where unresolved normals would flicker.
		vec2 dx = dFdx(surface_normal);
		vec2 dy = dFdy(surface_normal);
		float rain_roughness = weather_rain_intensity * (water_surface_river ? 0.012 : 0.025);
		float base_roughness = mix(water_surface_river ? 0.082 + impact_weight * 0.075 : 0.115, 0.31, foam) +
				rain_crest * 0.05 + wake_crest * 0.035 + wind_chop * 0.085 + rain_roughness;
		float specular_variance = min(0.014, 0.32 * (dot(dx, dx) + dot(dy, dy)) + wind_chop * wind_chop * 0.0045);
		ROUGHNESS = sqrt(base_roughness * base_roughness + specular_variance);
		bool profile_highlights = water_profile_enabled && (water_surface_river || dot(water_solar_direction, water_solar_direction) > 0.0);
		SPECULAR = profile_highlights ? 0.0 : sqrt(normal_incidence / 0.16);

		float view_elevation = dot(viewer, up);
		float grazing = 1.0 - smoothstep(0.045, 0.45, view_elevation);
		float staged_blend = 0.0;
#if CURRENT_RENDERER == RENDERER_FORWARD_PLUS
		// Match the render pose that actually produced these images, including camera interpolation.
		// Other views can draw the same terrain with different camera or viewport settings.
		if (water_profile_enabled && !water_surface_river && water_staged_ssr_enabled &&
				all(equal(textureSize(water_ssr_raw, 0), ivec2(ceil(VIEWPORT_SIZE * 0.5)))) &&
				all(equal(textureSize(water_ssr_camera, 0), ivec2(3, 1)))) {
			vec4 capture_eye = texelFetch(water_ssr_camera, ivec2(0, 0), 0);
			vec4 capture_right = texelFetch(water_ssr_camera, ivec2(1, 0), 0);
			vec4 capture_backward = texelFetch(water_ssr_camera, ivec2(2, 0), 0);
			float eye_error = distance(INV_VIEW_MATRIX[3].xyz, capture_eye.xyz);
			float direction_match = min(dot(INV_VIEW_MATRIX[0].xyz, capture_right.xyz), dot(INV_VIEW_MATRIX[2].xyz, capture_backward.xyz));
			float projection_error = distance(abs(vec2(PROJECTION_MATRIX[0][0], PROJECTION_MATRIX[1][1])), vec2(capture_eye.w, capture_right.w));
			staged_blend = water_staged_ssr_strength * step(0.5, capture_backward.w) *
					(1.0 - smoothstep(0.012, 0.025, eye_error)) *
					smoothstep(0.99999, 0.9999975, direction_match) *
					(1.0 - smoothstep(0.0005, 0.001, projection_error));
		}
#endif
		// Broad waves guide shallow screen-space rays. Fine ripples still affect the lighting normal.
		vec2 broad_slope = (swell * 0.58 + crosswind * 0.14 + weather_wave_slope * 0.43) * depth_gains.z;
		vec2 reflection_slope = mix(surface_normal, broad_slope, grazing);
		if (water_profile_enabled) {
			// A reflected bank follows the main swell without jumping with capillary detail.
			reflection_slope = (water_surface_river ? 0.44 * swell + 0.20 * crosswind + 0.075 * ripples + 0.32 * weather_wave_slope :
					0.34 * swell + 0.43 * weather_wave_slope) * depth_gains.z;
		}
		float impact_warp = cascade_pool ? 0.21 : 0.76;
		reflection_slope = mix(reflection_slope, impact_slope * depth_gains.z, impact_weight * impact_warp);
		reflection_slope *= reflection_normal_strength;
		vec3 trace_normal = normalize(view_normal_matrix * vec3(reflection_slope.x, 1.0, reflection_slope.y));
		vec3 reflection = reflect(-viewer, trace_normal);
		vec4 screen_reflection = vec4(0.0);
		float ray_elevation = dot(reflection, up);
		float full_trace_elevation = water_surface_river ? 0.065 : 0.10;
		float reflection_weight = smoothstep(0.002, full_trace_elevation, ray_elevation) *
				smoothstep(0.015, full_trace_elevation, view_elevation);
		float trace_facing = water_profile_enabled ? max(view_elevation, 0.0) : facing;
		vec3 footprint_origin_offset = vec3(0.0);
		vec3 footprint_ray_offset = vec3(0.0);
		if (water_profile_enabled && !water_surface_river && staged_blend < 1.0) {
			// Evaluate the reflected footprint before the per-fragment visibility tests.
			footprint_origin_offset = (dFdy(VERTEX) + dFdx(VERTEX) * 0.54) * 3.75;
			footprint_ray_offset = (dFdy(reflection) + dFdx(reflection) * 0.54) * 3.75;
		}
		vec4 staged_color = vec4(0.0);
		if (staged_blend > 0.0) {
			// The flat-plane pass owns coverage. Animated surface normals only steer this lookup.
			vec3 plane_normal = normalize(vec3(surface_normal.x, 1.0, surface_normal.y));
			// Map east and north from the water plane into the top-left-origin texture.
			vec2 reflection_warp = vec2(plane_normal.x, -plane_normal.z) * 0.05;
			vec2 reflection_uv = clamp(SCREEN_UV + reflection_warp, vec2(0.0), vec2(1.0));
			vec4 raw_reflection = texture(water_ssr_raw, reflection_uv);
			vec4 filtered_reflection = texture(water_ssr_filtered, reflection_uv);
			float filter_weight = clamp(0.30 + wind_chop * 0.42 + weather_rain_intensity * 0.10, 0.0, 1.0);
			staged_color = mix(raw_reflection, filtered_reflection, filter_weight);
			staged_color.a = clamp(staged_color.a * 1.30, 0.0, 1.0) * (1.0 - distant_blend);
		}
		if (staged_blend < 1.0 && trace_facing < 0.78 && reflection_weight > 0.0 && distant_blend < 1.0) {
			screen_reflection = trace_bank_reflection(VERTEX, reflection, up, ROUGHNESS, grazing, PROJECTION_MATRIX, INV_PROJECTION_MATRIX);
			if (water_profile_enabled && !water_surface_river && grazing > 0.20) {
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
		if (staged_blend >= 1.0) {
			screen_reflection = staged_color;
		} else if (staged_blend > 0.0) {
			// A missing reflection carries no color. Blend coverage and covered radiance together.
			float coverage = mix(screen_reflection.a, staged_color.a, staged_blend);
			vec3 radiance = mix(screen_reflection.rgb * screen_reflection.a, staged_color.rgb * staged_color.a, staged_blend);
			screen_reflection = vec4(radiance / max(coverage, 0.00001), coverage);
		}
		float transmitted_weight = (water_profile_enabled && !water_surface_river ? 1.0 : 1.0 - fresnel) * (1.0 - foam);
		if (water_profile_enabled) {
			// River reflections replace the same fraction of transmitted and body light.
			float reflected_weight = fresnel * (water_surface_river ? 1.0 : water_opacity) * (1.0 - foam);
			float reflectivity = water_optics_surface.x;
			REFLECTION_OVERRIDE = vec4(water_to_linear(screen_reflection.rgb), screen_reflection.a);
			vec3 reflection_tint = water_reflection_tint * weather_water_tint.rgb;
			vec3 reflection_gain = water_surface_river ? vec3(reflectivity) : mix(reflection_tint, vec3(1.0), reflectivity);
			REFLECTION_WEIGHT = vec4(reflection_gain * reflected_weight, 1.0);
			// Standing water tints reflected radiance above: it must darken with the sky.
			vec3 reflection_color = water_surface_river ? reflection_tint * ((1.0 - reflectivity) * reflected_weight) : vec3(0.0);
			vec3 solar = vec3(0.0);
			if (dot(water_solar_direction, water_solar_direction) > 0.0 && any(greaterThan(water_solar_radiance, vec3(0.0))) &&
					max(water_optics_sun.y, water_optics_sun.w) > 0.0) {
				vec3 sun = normalize(mat3(VIEW_MATRIX) * water_solar_direction);
				float above_horizon = step(0.0001, dot(up, sun));
				float direct_alignment = clamp(dot(reflect(-viewer, optical_normal), sun), 0.0, 1.0);
				float broad = filtered_water_glint(direct_alignment, water_optics_sun.x, specular_variance * 0.18) * water_optics_sun.y;
				// Small surface facets also reflect toward the real sun. Fade the sharp lobe when those facets are unresolved.
				vec3 sparkle_normal = normalize(view_normal_matrix * vec3(surface_normal.x + ripples.x * 0.10, 1.0, surface_normal.y + ripples.y * 0.10));
				float sparkle_alignment = clamp(dot(reflect(-viewer, sparkle_normal), sun), 0.0, 1.0);
				float sparkle = filtered_water_glint(sparkle_alignment, water_optics_sun.z, specular_variance * 0.42) * water_optics_sun.w;
				solar = water_solar_radiance * (broad + sparkle * (1.0 - impact_weight * 0.53)) *
						(above_horizon * depth_gains.w * water_opacity * (1.0 - foam));
			}
			vec3 transmitted_color = water_to_linear(behind) * transmission * transmitted_weight;
			EMISSION = water_from_linear((transmitted_color + reflection_color + solar) * EXPOSURE);
		} else {
			screen_reflection.a *= (1.0 - foam);
			RADIANCE = screen_reflection;
			// Screen color is already lit. Add only its transmitted portion at render exposure.
			EMISSION = behind * transmission * transmitted_weight * EXPOSURE;
		}
		// Mesh banks may end before the terrain fully intersects the surface.
		float bank_edge = min(river_bank_coordinate, 1.0 - river_bank_coordinate);
		ALPHA = water_surface_river ? smoothstep(0.0, 0.061, bank_edge) * smoothstep(0.0, 0.10, depth_y) *
				(1.0 - smoothstep(0.0, 1.0, river_backing_fade)) : 1.0;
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

struct WaterSurfaceResources {
	Ref<Shader> shader;
	Ref<ImageTexture> swell_normals;
	Ref<ImageTexture> crosswind_normals;
	Ref<ImageTexture> ripple_normals;
	Ref<WaterProfile> standing_profile;
};

WaterSurfaceResources water_surface_resources;

const Ref<WaterProfile> &get_default_standing_water_profile() {
	Ref<WaterProfile> &profile = water_surface_resources.standing_profile;
	if (profile.is_null()) {
		profile.instantiate();
		// Match the unassigned terrain palette with the Fresnel response of clear water (IOR 1.333).
		profile->set_shallow_color(Color(0.063, 0.218, 0.174).linear_to_srgb());
		profile->set_deep_color(Color(0.013, 0.086, 0.093).linear_to_srgb());
		profile->set_reflectivity(1.0);
		profile->set_fresnel_f0(0.0204);
		profile->set_optical_fog_far(8.0);
		profile->set_optical_fog_exponent(1.65);
		profile->set_reflection_depth_weight(0.0);
	}
	return profile;
}
} // namespace

Ref<ShaderMaterial> make_crimson_water_surface_material() {
	if (water_surface_resources.shader.is_null()) {
		water_surface_resources.shader.instantiate();
		water_surface_resources.shader->set_code(WATER_SHADER);
		water_surface_resources.swell_normals = make_wave_normals(256, Vector2i(6, 10), 127);
		water_surface_resources.crosswind_normals = make_wave_normals(256, Vector2i(9, 7), 293);
		water_surface_resources.ripple_normals = make_wave_normals(512, Vector2i(11, 13), 467);
	}
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_name("Crimson Water");
	material->set_shader(water_surface_resources.shader);
	material->set_shader_parameter(SNAME("swell_normals"), water_surface_resources.swell_normals);
	material->set_shader_parameter(SNAME("crosswind_normals"), water_surface_resources.crosswind_normals);
	material->set_shader_parameter(SNAME("ripple_normals"), water_surface_resources.ripple_normals);
	return material;
}

void configure_crimson_water_surface_profile(const Ref<ShaderMaterial> &p_material, const Ref<WaterProfile> &p_profile) {
	ERR_FAIL_COND(p_material.is_null());
	p_material->set_shader_parameter(SNAME("water_profile_enabled"), p_profile.is_valid());
	if (p_profile.is_null()) {
		return;
	}

	p_material->set_shader_parameter(SNAME("water_shallow_color"), water_rgb(p_profile->get_shallow_color().srgb_to_linear()));
	p_material->set_shader_parameter(SNAME("water_deep_color"), water_rgb(p_profile->get_deep_color().srgb_to_linear()));
	p_material->set_shader_parameter(SNAME("water_reflection_tint"), water_rgb(p_profile->get_reflection_tint().srgb_to_linear()));
	p_material->set_shader_parameter(SNAME("water_optics_fog"), Vector3(p_profile->get_optical_fog_near(),
			p_profile->get_optical_fog_far(), p_profile->get_optical_fog_exponent()));
	p_material->set_shader_parameter(SNAME("water_optics_surface"), Vector4(p_profile->get_reflectivity(), p_profile->get_fresnel_f0(),
			p_profile->get_refraction_displacement(), p_profile->get_reflection_normal_strength()));
	p_material->set_shader_parameter(SNAME("water_optics_depth"), Vector4(p_profile->get_reflection_depth_weight(), p_profile->get_refraction_depth_weight(),
			p_profile->get_normal_depth_weight(), p_profile->get_specular_depth_weight()));
	p_material->set_shader_parameter(SNAME("water_optics_sun"), Vector4(p_profile->get_sun_specular_power(), p_profile->get_sun_specular_magnitude(),
			p_profile->get_sparkle_power(), p_profile->get_sparkle_magnitude()));
}

void release_crimson_water_surface_material_resources() {
	water_surface_resources = WaterSurfaceResources();
}

void Terrain::set_water_enabled(bool p_enabled) {
	if (water_enabled == p_enabled) {
		return;
	}
	water_enabled = p_enabled;
	_refresh_water_surface();
	_refresh_ground_material();
	emit_signal(SNAME("water_settings_changed"));
}

void Terrain::set_water_level(real_t p_level) {
	ERR_FAIL_COND(!Math::is_finite(p_level));
	if (water_level == p_level) {
		return;
	}
	water_level = p_level;
	_refresh_water_surface();
	_refresh_ground_material();
	emit_signal(SNAME("water_settings_changed"));
}

void Terrain::set_water_scene_reflections(bool p_enabled) {
	if (water_scene_reflections == p_enabled) {
		return;
	}
	water_scene_reflections = p_enabled;
	_refresh_water_surface();
}

void Terrain::set_water_flow_map(const Ref<Texture2D> &p_texture) {
	if (water_flow_map == p_texture) {
		return;
	}
	water_flow_map = p_texture;
	_update_water_flow_uniforms();
}

void Terrain::set_water_flow_speed(real_t p_speed) {
	ERR_FAIL_COND(!Math::is_finite(p_speed) || p_speed < 0.0);
	if (water_flow_speed == p_speed) {
		return;
	}
	water_flow_speed = p_speed;
	_update_water_flow_uniforms();
}

void Terrain::_update_water_flow_uniforms() {
	if (!water_surface) {
		return;
	}
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	material->set_shader_parameter(SNAME("water_flow_map"), water_flow_map);
	material->set_shader_parameter(SNAME("water_flow_speed"), water_flow_speed);
	material->set_shader_parameter(SNAME("water_flow_enabled"), water_flow_map.is_valid() && water_flow_speed > 0.0);
}

void Terrain::_update_water_profile_uniforms() {
	if (!water_surface) {
		return;
	}
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	configure_crimson_water_surface_profile(material, water_profile.is_valid() ? water_profile : get_default_standing_water_profile());

	material->set_shader_parameter(SNAME("water_solar_direction"), water_solar_direction);
	material->set_shader_parameter(SNAME("water_solar_radiance"), water_rgb(water_solar_radiance));
}

void Terrain::set_water_origin_cell(Vector2i p_origin) {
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

void Terrain::set_water_reflection_sky(const Color &p_top, const Color &p_horizon, const Color &p_lower) {
	// A world can publish its sky before the terrain creates or shows its probe.
	const float sky_step = MAX(water_reflection_color_delta(p_top, water_reflection_sky_top),
			MAX(water_reflection_color_delta(p_horizon, water_reflection_sky_horizon),
					water_reflection_color_delta(p_lower, water_reflection_sky_lower)));
	if (sky_step > WATER_REFLECTION_COLOR_THRESHOLD) {
		// A weather preset or clock scrub can change the whole sky between frames.
		// Refresh on the next update while letting gradual changes use the regular cadence.
		water_reflection_next_update = 0;
	}
	water_reflection_sky_top = p_top;
	water_reflection_sky_horizon = p_horizon;
	water_reflection_sky_lower = p_lower;
}

void Terrain::set_water_reflection_key(const Vector3 &p_direction, const Color &p_radiance) {
	ERR_FAIL_COND(!p_direction.is_finite() || !Math::is_finite(p_radiance.r) || !Math::is_finite(p_radiance.g) || !Math::is_finite(p_radiance.b));
	water_reflection_key_direction = p_direction.normalized();
	water_reflection_key_radiance = p_radiance;
}

void Terrain::configure_water_surface_weather(const Ref<ShaderMaterial> &p_material) const {
	p_material->set_shader_parameter(SNAME("water_solar_direction"), water_solar_direction);
	p_material->set_shader_parameter(SNAME("water_solar_radiance"), water_rgb(water_solar_radiance));
	p_material->set_shader_parameter(SNAME("weather_water_tint"), water_weather_tint);
	p_material->set_shader_parameter(SNAME("weather_rain_intensity"), water_weather_rain);
}

void Terrain::set_water_solar_light(const Vector3 &p_direction, const Color &p_radiance) {
	ERR_FAIL_COND(!p_direction.is_finite() || !Math::is_finite(p_radiance.r) || !Math::is_finite(p_radiance.g) || !Math::is_finite(p_radiance.b));
	const Vector3 direction = p_direction.normalized();
	if (water_solar_direction == direction && water_solar_radiance == p_radiance) {
		return;
	}
	water_solar_direction = direction;
	water_solar_radiance = p_radiance;
	if (water_surface) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("water_solar_direction"), direction);
		material->set_shader_parameter(SNAME("water_solar_radiance"), water_rgb(p_radiance));
	}
	emit_signal(SNAME("water_surface_weather_changed"), SNAME("water_solar_direction"), direction);
	emit_signal(SNAME("water_surface_weather_changed"), SNAME("water_solar_radiance"), water_rgb(p_radiance));
}

void Terrain::set_water_weather_tint(const Color &p_tint) {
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
	emit_signal(SNAME("water_surface_weather_changed"), SNAME("weather_water_tint"), tint);
}

void Terrain::set_water_weather_rain(real_t p_intensity) {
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
	emit_signal(SNAME("water_surface_weather_changed"), SNAME("weather_rain_intensity"), intensity);
}

void Terrain::set_water_weather_wind(const Vector3 &p_velocity) {
	ERR_FAIL_COND(!p_velocity.is_finite());
	if (water_weather_wind == p_velocity) {
		return;
	}
	water_weather_wind = p_velocity;
	emit_signal(SNAME("water_surface_weather_wind_changed"), p_velocity);
}

void Terrain::_advance_water_wind(double p_delta) {
	if (water_weather_wind.is_zero_approx() && water_render_wind.is_zero_approx()) {
		return;
	}

	Vector3 target;
	if (!water_weather_wind.is_zero_approx()) {
		const Basis basis = get_global_basis();
		const Vector3 up = basis.get_column(2).cross(basis.get_column(0)).normalized();
		if (!up.is_zero_approx() && !Math::is_zero_approx(basis.determinant())) {
			const Vector3 planar = (water_weather_wind - up * up.dot(water_weather_wind)).limit_length(48.0);
			const Vector3 local = basis.inverse().xform(planar);
			target = Vector3(local.x, local.z, planar.length());
		}
	}

	// Wind is sampled by the weather rig at a lower rate than this surface renders.
	const real_t response = 1.0 - Math::exp(-p_delta * 3.2);
	water_render_wind = water_render_wind.lerp(target, response);
	if (water_render_wind.is_equal_approx(target)) {
		water_render_wind = target;
	}
	// 0.30 cycles per meter in the shader. The waves propagate at 0.083 of the air speed.
	water_wind_phase = (water_wind_phase + Vector2(water_render_wind.x, water_render_wind.y) * (p_delta * 0.025)).posmod(1.0);
	const Ref<ShaderMaterial> material = water_surface->get_material_override();
	material->set_shader_parameter(SNAME("weather_water_wind"), water_render_wind);
	material->set_shader_parameter(SNAME("weather_water_wind_phase"), water_wind_phase);
}

void Terrain::_set_water_view_processing() {
	const bool active = is_inside_tree() && water_surface && water_enabled && has_terrain() &&
			DisplayServer::get_singleton()->get_name() != "headless";
	set_process_internal(active || (Engine::get_singleton()->is_editor_hint() && show_terrain_overview));
	if (!active) {
		_hide_water_rain();
		_hide_water_wake();
		_set_water_wet_view(false);
	}
}

void Terrain::_hide_water_rain() {
	if (water_rain_field_visible) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("rain_field_span"), 0.0);
		material->set_shader_parameter(SNAME("rain_ripple_field"), Variant());
		water_rain_field_visible = false;
	}
	water_rain_field.stop();
}

void Terrain::_update_water_rain(const Vector3 &p_eye, const Vector2 &p_extent) {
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

void Terrain::_hide_water_wake() {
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

void Terrain::_update_water_wake(const Vector3 &p_eye, const Vector2 &p_extent) {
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

Transform3D Terrain::_get_water_transform() const {
	const Vector2 authored_origin = Vector2(water_origin_cell) * real_t(cell_size);
	return get_global_transform() * Transform3D(Basis(), Vector3(-authored_origin.x, water_level, -authored_origin.y));
}

bool Terrain::is_point_in_water(const Vector3 &p_world_position) {
	if (!is_inside_tree() || !water_enabled || !has_terrain() || !p_world_position.is_finite()) {
		return false;
	}
	const Transform3D world_from_water = _get_water_transform();
	if (!world_from_water.is_finite() || Math::is_zero_approx(world_from_water.basis.determinant())) {
		return false;
	}
	const Vector2 extent = Vector2(cell_count) * real_t(cell_size);
	const Vector3 water_point = world_from_water.affine_inverse().xform(p_world_position);
	return water_point.is_finite() && _is_wet_near_point(water_point, extent);
}

bool Terrain::_is_wet_near_point(const Vector3 &p_point, const Vector2 &p_extent) {
	const Vector2 position(p_point.x, p_point.z);
	if (p_point.y >= 0.0 || !Rect2(Vector2(), p_extent).has_point(position)) {
		return false;
	}

	// Editing already owns the detailed surface. Runtime can classify the water
	// column with the compact bake without bringing the full sculpt data into play.
	const bool detailed = _has_height_data();
	int fine_segments = height_segments_per_cell;
	int segments = fine_segments;
	bool landscape_diagonal = landscape_quad_diagonal;
	if (!detailed) {
		const String path = get_distant_heightfield_path();
		if (water_ground_heightfield_path != path) {
			water_ground_heightfield_path = path;
			water_ground_heightfield = ResourceLoader::exists(path, "Image") ? ResourceLoader::load(path, "Image") : Ref<Resource>();
		}
		if (water_ground_heightfield.is_null() || water_ground_heightfield->get_format() != Image::FORMAT_RF) {
			return true;
		}
		fine_segments = water_ground_heightfield->get_meta(SNAME("terrain_height_segments_per_cell"), SEGMENTS_PER_CELL);
		segments = CrimsonTerrainMeshGeometry::coarse_quad_count(fine_segments);
		landscape_diagonal = water_ground_heightfield->get_meta(SNAME("terrain_landscape_quad_diagonal"), false);
		if (!is_supported_height_resolution(fine_segments) || water_ground_heightfield->get_size() != cell_count * segments + Vector2i(1, 1)) {
			return true;
		}
	}

	const Size2i sample_count = cell_count * segments + Vector2i(1, 1);
	const Vector2 sample = position * (real_t(fine_segments) / cell_size);
	Vector2i northwest = sample.floor();
	if (!detailed) {
		northwest.x = CrimsonTerrainMeshGeometry::find_coarse_quad(sample.x, fine_segments, segments);
		northwest.y = CrimsonTerrainMeshGeometry::find_coarse_quad(sample.y, fine_segments, segments);
	}
	northwest = northwest.clamp(Vector2i(), sample_count - Vector2i(2, 2));
	const auto map_axis = [&](int p_index) { return CrimsonTerrainMeshGeometry::map_coarse_sample(p_index, fine_segments, segments); };
	const Vector2 origin(map_axis(northwest.x), map_axis(northwest.y));
	const Vector2 end(map_axis(northwest.x + 1), map_axis(northwest.y + 1));
	const Vector2 weight = (sample - origin) / (end - origin);
	const auto height = [&](int p_x, int p_z) -> real_t {
		const Vector2i texel = northwest + Vector2i(p_x, p_z);
		return detailed ? heights[texel.y * sample_count.x + texel.x] : water_ground_heightfield->get_pixelv(texel).r;
	};
	const real_t ne = height(1, 0);
	const real_t sw = height(0, 1);
	// Interpolate the same two triangles used by a baked terrain quad.
	real_t ground;
	if (landscape_diagonal) {
		const real_t nw = height(0, 0);
		const real_t se = height(1, 1);
		ground = weight.y <= weight.x ? nw + (ne - nw) * weight.x + (se - ne) * weight.y :
				nw + (se - sw) * weight.x + (sw - nw) * weight.y;
	} else {
		ground = weight.x + weight.y <= 1.0 ? height(0, 0) * (1.0 - weight.x - weight.y) + ne * weight.x + sw * weight.y :
				height(1, 1) * (weight.x + weight.y - 1.0) + ne * (1.0 - weight.y) + sw * (1.0 - weight.x);
	}
	return ground < water_level && p_point.y + water_level + 0.01 >= ground;
}

void Terrain::_set_water_wet_view(bool p_enabled) {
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

void Terrain::_update_water_immersion(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent) {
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

void Terrain::_update_staged_water_reflections(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent) {
	if (water_has_wet_view || p_camera->get_projection() != Camera3D::PROJECTION_PERSPECTIVE ||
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
	double strength = 0.0;
	if (ready) {
		const Ref<Texture2D> raw = water_screen_reflections.get_raw_texture();
		const Ref<Texture2D> filtered = water_screen_reflections.get_filtered_texture();
		const Ref<Texture2D> camera = water_screen_reflections.get_camera_texture();
		const bool capture_changed = water_ssr_raw != raw || water_ssr_filtered != filtered || water_ssr_camera != camera;
		if (capture_changed) {
			material->set_shader_parameter(SNAME("water_ssr_raw"), raw);
			material->set_shader_parameter(SNAME("water_ssr_filtered"), filtered);
			material->set_shader_parameter(SNAME("water_ssr_camera"), camera);
			water_ssr_raw = raw;
			water_ssr_filtered = filtered;
			water_ssr_camera = camera;
		}
		constexpr double capture_fade_duration = 0.12;
		strength = capture_changed ? 0.0 : MIN(1.0, water_ssr_strength + get_process_delta_time() / capture_fade_duration);
	}
	if (water_ssr_strength != strength) {
		material->set_shader_parameter(SNAME("water_staged_ssr_strength"), strength);
		water_ssr_strength = strength;
	}
	if (water_ssr_enabled != ready) {
		material->set_shader_parameter(SNAME("water_staged_ssr_enabled"), ready);
		water_ssr_enabled = ready;
	}
}

void Terrain::_stop_staged_water_reflections() {
	if (water_surface && (water_ssr_enabled || water_ssr_raw.is_valid() || water_ssr_filtered.is_valid() || water_ssr_camera.is_valid())) {
		const Ref<ShaderMaterial> material = water_surface->get_material_override();
		material->set_shader_parameter(SNAME("water_staged_ssr_enabled"), false);
		material->set_shader_parameter(SNAME("water_staged_ssr_strength"), 0.0);
		material->set_shader_parameter(SNAME("water_ssr_raw"), Ref<Texture2D>());
		material->set_shader_parameter(SNAME("water_ssr_filtered"), Ref<Texture2D>());
		material->set_shader_parameter(SNAME("water_ssr_camera"), Ref<Texture2D>());
		water_ssr_enabled = false;
		water_ssr_strength = 0.0;
		water_ssr_raw.unref();
		water_ssr_filtered.unref();
		water_ssr_camera.unref();
	}
	water_screen_reflections.stop();
}

void Terrain::_update_water_view() {
	if (!water_surface || !water_enabled || !has_terrain()) {
		return;
	}
	_advance_water_wind(get_process_delta_time());
	Camera3D *camera = get_water_camera();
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
	const Transform3D world_from_water = _get_water_transform();
	_update_water_immersion(camera, world_from_water, extent);
	_update_staged_water_reflections(camera, world_from_water, extent);
}

void Terrain::_stop_water_reflection_updates() {
	if (water_reflection_probe) {
		water_reflection_probe->hide();
	}
	if (water_surface && water_surface->get_layer_mask() == WATER_REFLECTION_LAYER) {
		water_surface->set_layer_mask(1);
	}
	if (is_inside_tree()) {
		SceneTree *tree = get_tree();
		const Callable update = callable_mp(this, &Terrain::_update_water_reflection_probe);
		if (tree->is_connected(SNAME("process_frame"), update)) {
			tree->disconnect(SNAME("process_frame"), update);
		}
	}
	water_reflection_next_update = 0;
}

Camera3D *Terrain::get_water_camera() const {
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

Vector2 Terrain::_get_water_reflection_anchor(const Vector2 &p_extent) {
	if (water_reflection_anchor_valid) {
		return water_reflection_anchor;
	}

	// Use a stable point over the actual water coverage. A cubemap follows the
	// lake while the screen-space reflection follows the camera.
	const Vector2i sample_count = (cell_count * 16).min(Vector2i(64, 64));
	const Vector2 stride = p_extent / Vector2(sample_count);
	LocalVector<Vector2> wet_samples;
	Vector2 wet_sum;
	for (int z = 0; z < sample_count.y; z++) {
		for (int x = 0; x < sample_count.x; x++) {
			const Vector2 point = Vector2(x + 0.5, z + 0.5) * stride;
			if (_is_wet_near_point(Vector3(point.x, -0.02, point.y), p_extent)) {
				wet_samples.push_back(point);
				wet_sum += point;
			}
		}
	}
	water_reflection_anchor = wet_samples.is_empty() ? p_extent * 0.5 : wet_sum / real_t(wet_samples.size());
	if (!wet_samples.is_empty() && !_is_wet_near_point(Vector3(water_reflection_anchor.x, -0.02, water_reflection_anchor.y), p_extent)) {
		// The centroid can land on a dry island or between disconnected pools.
		const Vector2 centroid = water_reflection_anchor;
		real_t nearest_distance = Math::INF;
		for (const Vector2 &point : wet_samples) {
			const real_t distance = centroid.distance_squared_to(point);
			if (distance < nearest_distance) {
				water_reflection_anchor = point;
				nearest_distance = distance;
			}
		}
	}
	water_reflection_anchor_valid = true;
	return water_reflection_anchor;
}

void Terrain::_update_water_reflection_probe() {
	const Camera3D *camera = get_water_camera();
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
	const uint32_t cull_mask = camera->get_cull_mask() & ~(WATER_REFLECTION_LAYER | RIVER_REFLECTION_LAYER);
	const Vector2 capture_xz = _get_water_reflection_anchor(extent) - origin;
	const Vector3 capture_position(capture_xz.x, water_level + WATER_REFLECTION_CAPTURE_HEIGHT, capture_xz.y);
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
		water_reflection_probe->set_position(capture_position);
		water_surface->set_layer_mask(WATER_REFLECTION_LAYER);
		add_child(water_reflection_probe, false, INTERNAL_MODE_BACK);
	}
	const Ref<Environment> environment = get_world_3d()->get_environment();
	const Color ambient = environment.is_valid() ? environment->get_ambient_light_color() : Color();
	const float ambient_energy = environment.is_valid() ? environment->get_ambient_light_energy() : 0.0f;
	const float fog_density = environment.is_valid() ? environment->get_fog_density() : 0.0f;
	const uint64_t now = OS::get_singleton()->get_ticks_msec();
	const bool anchor_changed = !capture_position.is_equal_approx(water_reflection_probe->get_position());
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
	if (now < water_reflection_next_update || (!anchor_changed && !range_changed && !light_changed && cull_mask == water_reflection_probe->get_cull_mask() && water_reflection_probe->is_visible())) {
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
	if (anchor_changed) {
		water_reflection_probe->set_position(capture_position);
		water_reflection_probe->reset_physics_interpolation();
	}
	water_reflection_probe->show();
	// Requeue the cached probe after a significant lighting or capture setup change.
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

void Terrain::_refresh_water_surface() {
	water_reflection_anchor_valid = false;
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
		const Ref<ShaderMaterial> material = make_crimson_water_surface_material();
		material->set_shader_parameter(SNAME("weather_water_tint"), water_weather_tint);
		material->set_shader_parameter(SNAME("weather_rain_intensity"), water_weather_rain);
		material->set_shader_parameter(SNAME("weather_water_wind"), water_render_wind);
		material->set_shader_parameter(SNAME("weather_water_wind_phase"), water_wind_phase);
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
		const Callable update = callable_mp(this, &Terrain::_update_water_reflection_probe);
		if (!tree->is_connected(SNAME("process_frame"), update)) {
			tree->connect(SNAME("process_frame"), update);
		}
	} else {
		_stop_water_reflection_updates();
	}
}
