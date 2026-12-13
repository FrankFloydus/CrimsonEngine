/**************************************************************************/
/*  crimson_water_immersion.cpp                                           */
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

#include "crimson_water_immersion.h"

#include "core/object/object.h"
#include "scene/3d/camera_3d.h"

#ifdef RD_ENABLED
#include "core/object/callable_mp.h"
#include "core/os/mutex.h"
#include "scene/resources/3d/world_3d.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_server.h"
#include "servers/rendering/rendering_server_globals.h"
#include "servers/rendering/storage/camera_attributes_storage.h"

namespace {

constexpr const char *IMMERSION_SHADER = R"GLSL(
#version 450

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba16f, set = 0, binding = 0) uniform image2D scene_color;
layout(set = 0, binding = 1) uniform sampler2D scene_depth;

layout(push_constant, std430) uniform Params {
	mat4 inverse_projection;
	vec4 water_from_view_x;
	vec4 water_from_view_y;
	vec4 water_from_view_z;
	vec2 extent;
	uint haze_rg;
	uint haze_b_and_projection;
} params;

vec3 unproject(vec2 ndc, float depth) {
	vec4 view = params.inverse_projection * vec4(ndc, depth, 1.0);
	return view.xyz / view.w;
}

vec3 to_water(vec3 view, float homogeneous) {
	vec4 point = vec4(view, homogeneous);
	return vec3(dot(params.water_from_view_x, point), dot(params.water_from_view_y, point), dot(params.water_from_view_z, point));
}

// The near point is already inside the slab. Only the first exit can shorten the ray.
float side_exit(float position, float direction, float extent) {
	if (abs(direction) < 1e-7) {
		return 1e8;
	}
	float side = direction > 0.0 ? extent : 0.0;
	return (side - position) / direction;
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(scene_color);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	vec2 ndc = (vec2(pixel) + 0.5) / vec2(size) * 2.0 - 1.0;
	vec3 near_view = unproject(ndc, 1.0);
	vec3 near_water = to_water(near_view, 1.0);
	if (near_water.y >= 0.0 || any(lessThan(near_water.xz, vec2(0.0))) || any(greaterThanEqual(near_water.xz, params.extent))) {
		return;
	}

	bool orthogonal = (params.haze_b_and_projection >> 16u) != 0u;
	vec3 eye_view = orthogonal ? vec3(near_view.xy, 0.0) : vec3(0.0);
	vec3 eye_water = to_water(eye_view, 1.0);
	vec3 direction_view = normalize(near_view - eye_view);
	vec3 direction_water = to_water(direction_view, 0.0);

	// The volume has an open bottom. Scale world-space optical distance in metres.
	float start = 0.0;
	float finish = 80.0;
	if (direction_water.y > 1e-7) {
		finish = min(finish, -eye_water.y / direction_water.y);
	} else if (eye_water.y > 0.0) {
		start = -eye_water.y / direction_water.y;
	}
	if (eye_water.x < 0.0 || eye_water.x > params.extent.x) {
		start = max(start, (clamp(eye_water.x, 0.0, params.extent.x) - eye_water.x) / direction_water.x);
	}
	if (eye_water.z < 0.0 || eye_water.z > params.extent.y) {
		start = max(start, (clamp(eye_water.z, 0.0, params.extent.y) - eye_water.z) / direction_water.z);
	}
	finish = min(finish, side_exit(eye_water.x, direction_water.x, params.extent.x));
	finish = min(finish, side_exit(eye_water.z, direction_water.z, params.extent.y));

	float depth = texelFetch(scene_depth, pixel, 0).r;
	if (depth > 0.0) {
		vec3 hit_view = unproject(ndc, depth);
		finish = min(finish, dot(hit_view - eye_view, direction_view));
	}
	float path = finish - start;
	if (path <= 0.0) {
		return;
	}

	vec3 haze = vec3(unpackHalf2x16(params.haze_rg), unpackHalf2x16(params.haze_b_and_projection).x);
	// Use the same extinction coefficients as the air-side terrain water material.
	vec3 transmission = exp(-vec3(0.49, 0.22, 0.145) * path);
	vec4 color = imageLoad(scene_color, pixel);
	imageStore(scene_color, pixel, vec4(mix(haze, color.rgb, transmission), color.a));
}
)GLSL";

struct ImmersionPushConstants {
	float inverse_projection[16];
	float water_from_view[3][4];
	float extent[2];
	uint32_t haze_rg;
	uint32_t haze_b_and_projection;
};
static_assert(sizeof(ImmersionPushConstants) == 128);

class ImmersionRenderState : public RefCounted {
	Mutex parameters_mutex;
	Transform3D water_from_world;
	Vector2 extent;
	Color haze;

	// Accessed by the render thread, with the effect's bound reference keeping this object alive.
	RID shader;
	RID pipeline;
	RID depth_sampler;
	bool initialization_attempted = false;

	static void _free_render_resources(RID p_shader, RID p_depth_sampler) {
		if (RD *rd = RD::get_singleton()) {
			if (p_shader.is_valid()) {
				// This also frees the dependent pipeline and cached uniform sets.
				rd->free_rid(p_shader);
			}
			if (p_depth_sampler.is_valid()) {
				rd->free_rid(p_depth_sampler);
			}
		}
	}

	void _initialize(RenderingDevice &p_rd) {
		initialization_attempted = true;
		RD::ShaderStageSPIRVData stage;
		stage.shader_stage = RD::SHADER_STAGE_COMPUTE;
		String error;
		stage.spirv = p_rd.shader_compile_spirv_from_source(stage.shader_stage, IMMERSION_SHADER, RD::SHADER_LANGUAGE_GLSL, &error);
		ERR_FAIL_COND_MSG(stage.spirv.is_empty(), vformat("Could not compile terrain water immersion shader: %s", error));
		Vector<RD::ShaderStageSPIRVData> stages;
		stages.push_back(stage);
		shader = p_rd.shader_create_from_spirv(stages, "Crimson Water Immersion");
		ERR_FAIL_COND(shader.is_null());
		pipeline = p_rd.compute_pipeline_create(shader);
		RD::SamplerState sampler;
		sampler.mag_filter = RD::SAMPLER_FILTER_NEAREST;
		sampler.min_filter = RD::SAMPLER_FILTER_NEAREST;
		depth_sampler = p_rd.sampler_create(sampler);
	}

	void _render(const RenderData &p_render_data) {
		RD *rd = RD::get_singleton();
		const Ref<RenderSceneBuffersRD> buffers = p_render_data.get_render_scene_buffers();
		const RenderSceneData *scene = p_render_data.get_render_scene_data();
		if (!rd || buffers.is_null() || !scene || !buffers->has_internal_texture() || buffers->get_base_data_format() != RD::DATA_FORMAT_R16G16B16A16_SFLOAT) {
			return;
		}
		if (!initialization_attempted) {
			_initialize(*rd);
		}
		if (pipeline.is_null() || depth_sampler.is_null()) {
			return;
		}
		Transform3D water_from_camera;
		Vector2 water_extent;
		Color water_haze;
		{
			MutexLock lock(parameters_mutex);
			water_from_camera = water_from_world * scene->get_cam_transform();
			water_extent = extent;
			water_haze = haze;
		}
		const RID attributes = p_render_data.get_camera_attributes();
		const float exposure = attributes.is_valid() ? RSG::camera_attributes->camera_attributes_get_exposure_normalization_factor(attributes) : 1.0f;
		const auto pack_channel = [exposure](float p_color) -> uint32_t {
			return Math::make_half_float(CLAMP(p_color * exposure, 0.0f, 65504.0f));
		};
		const Size2i buffer_size = buffers->get_internal_size();
		const uint32_t view_count = scene->get_view_count();
		for (uint32_t view = 0; view < view_count; ++view) {
			const RID color = buffers->get_internal_texture(view);
			const RID depth = buffers->get_depth_texture(view);
			if (color.is_null() || depth.is_null()) {
				continue;
			}
			const Projection projection = view_count == 1 ? scene->get_cam_projection() : scene->get_view_projection(view);
			const Vector3 eye = water_from_camera.xform(scene->get_view_eye_offset(view));
			ImmersionPushConstants constants = {};
			RendererRD::MaterialStorage::store_camera(projection.inverse(), constants.inverse_projection);
			for (int axis = 0; axis < 3; ++axis) {
				for (int i = 0; i < 3; ++i) {
					constants.water_from_view[axis][i] = water_from_camera.basis.rows[axis][i];
				}
				constants.water_from_view[axis][3] = eye[axis];
			}
			constants.extent[0] = water_extent.x;
			constants.extent[1] = water_extent.y;
			constants.haze_rg = pack_channel(water_haze.r) | (pack_channel(water_haze.g) << 16);
			constants.haze_b_and_projection = pack_channel(water_haze.b) | (uint32_t(projection.is_orthogonal()) << 16);

			const RD::Uniform color_uniform(RD::UNIFORM_TYPE_IMAGE, 0, color);
			const RD::Uniform depth_uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>{ depth_sampler, depth });
			const RID set = UniformSetCacheRD::get_singleton()->get_cache(shader, 0, color_uniform, depth_uniform);
			ERR_FAIL_COND(set.is_null());
			const RD::ComputeListID list = rd->compute_list_begin();
			rd->compute_list_bind_compute_pipeline(list, pipeline);
			rd->compute_list_bind_uniform_set(list, set, 0);
			rd->compute_list_set_push_constant(list, &constants, sizeof(constants));
			rd->compute_list_dispatch(list, Math::division_round_up(buffer_size.x, 8), Math::division_round_up(buffer_size.y, 8), 1);
			rd->compute_list_end();
		}
	}

public:
	void set_parameters(const Transform3D &p_water_from_world, const Vector2 &p_extent, const Color &p_haze) {
		MutexLock lock(parameters_mutex);
		water_from_world = p_water_from_world;
		extent = p_extent;
		haze = p_haze;
	}

	static void draw(int p_callback_type, const RenderData *p_render_data, const Ref<RefCounted> &p_state) {
		if (p_callback_type == CompositorEffect::EFFECT_CALLBACK_TYPE_POST_TRANSPARENT && p_render_data) {
			static_cast<ImmersionRenderState *>(p_state.ptr())->_render(*p_render_data);
		}
	}

	~ImmersionRenderState() {
		if (RenderingServer *rs = RenderingServer::get_singleton(); rs && (shader.is_valid() || depth_sampler.is_valid())) {
			if (rs->is_on_render_thread()) {
				_free_render_resources(shader, depth_sampler);
			} else {
				rs->call_on_render_thread(callable_mp_static(&_free_render_resources).bind(shader, depth_sampler));
			}
		}
	}
};
} // namespace
#endif

void CrimsonWaterImmersion::update(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent, const Color &p_haze) {
#ifdef RD_ENABLED
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!p_camera || !p_camera->is_inside_tree() || !rs || rs->get_current_rendering_method() != "forward_plus" ||
			!p_world_from_water.is_finite() || p_world_from_water.basis.determinant() == 0.0 || !p_extent.is_finite() || p_extent.x <= 0.0 || p_extent.y <= 0.0) {
		stop();
		return;
	}
	if (immersion_effect.is_null()) {
		render_state = memnew(ImmersionRenderState);
		immersion_effect.instantiate();
		immersion_effect->set_access_resolved_color(true);
		immersion_effect->set_access_resolved_depth(true);
		rs->compositor_effect_set_callback(immersion_effect->get_rid(), RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_TRANSPARENT,
				callable_mp_static(&ImmersionRenderState::draw).bind(render_state));
	}
	static_cast<ImmersionRenderState *>(render_state.ptr())->set_parameters(p_world_from_water.affine_inverse(), p_extent, p_haze);

	const bool attached = camera_id == p_camera->get_instance_id() && p_camera->get_compositor() == active_compositor;
	const Ref<Compositor> camera_compositor = attached ? authored_camera_compositor : p_camera->get_compositor();
	// Overlapping terrain water planes must not keep wrapping each other's effects.
	if (!attached && camera_compositor.is_valid() && camera_compositor->has_meta(SNAME("_crimson_water_immersion"))) {
		stop();
		return;
	}
	const Ref<Compositor> source = camera_compositor.is_valid() ? camera_compositor : p_camera->get_world_3d()->get_compositor();
	if (attached && source == source_compositor) {
		return;
	}
	stop();
	camera_id = p_camera->get_instance_id();
	authored_camera_compositor = camera_compositor;
	source_compositor = source;
	TypedArray<CompositorEffect> effects;
	if (source.is_valid()) {
		effects = source->get_compositor_effects();
	}
	effects.push_back(immersion_effect);
	active_compositor.instantiate();
	active_compositor->set_meta(SNAME("_crimson_water_immersion"), true);
	active_compositor->set_compositor_effects(effects);
	immersion_effect->set_enabled(true);
	p_camera->set_compositor(active_compositor);
#endif
}

void CrimsonWaterImmersion::stop() {
	if (immersion_effect.is_valid() && immersion_effect->get_enabled()) {
		immersion_effect->set_enabled(false);
	}
	if (active_compositor.is_valid()) {
		Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
		if (camera && camera->get_compositor() == active_compositor) {
			camera->set_compositor(authored_camera_compositor);
		}
	}
	camera_id = ObjectID();
	active_compositor.unref();
	source_compositor.unref();
	authored_camera_compositor.unref();
}

CrimsonWaterImmersion::~CrimsonWaterImmersion() {
	stop();
}
