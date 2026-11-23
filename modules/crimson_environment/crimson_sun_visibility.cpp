/**************************************************************************/
/*  crimson_sun_visibility.cpp                                            */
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

#include "crimson_sun_visibility.h"

#include "core/os/mutex.h"
#include "servers/rendering/rendering_server.h"

#ifdef GLES3_ENABLED
#include "core/templates/hash_map.h"
#include "drivers/gles3/rasterizer_scene_gles3.h"

namespace {

struct CompatibilitySunRequest {
	const CrimsonSunVisibility *owner = nullptr;
	Vector3 direction;
	Vector3 generation_direction;
	real_t radius = 0.0;
	uint64_t generation = 0;
	float visible_fraction = -1.0f;
};

Mutex compatibility_requests_mutex;
HashMap<RID, CompatibilitySunRequest> compatibility_requests;
uint64_t compatibility_generation = 0;

} // namespace
#endif

#ifdef RD_ENABLED
#include "core/io/marshalls.h"
#include "core/math/projection.h"
#include "core/object/callable_mp.h"
#include "servers/rendering/renderer_rd/renderer_scene_render_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/renderer_scene_render.h"
namespace {

constexpr const char *SUN_VISIBILITY_SHADER = R"GLSL(
layout(local_size_x = 8, local_size_y = 8) in;

#ifdef MULTISAMPLED_DEPTH
layout(set = 0, binding = 0) uniform sampler2DMS scene_depth;
#else
layout(set = 0, binding = 0) uniform sampler2D scene_depth;
#endif

layout(std430, set = 0, binding = 1) restrict writeonly buffer VisibilityResult {
	uvec2 counts[];
} result;
layout(push_constant, std430) uniform Disc {
	vec4 center;
	vec4 right;
	vec4 up;
	uvec4 output_info;
} disc;

shared uvec2 coverage[64];

uvec2 sample_disc(ivec2 tap) {
	vec2 offset = (vec2(tap) + 0.5) / 8.0 - 1.0;
	vec4 clip = disc.center + disc.right * offset.x + disc.up * offset.y;
	uvec2 counts = uvec2(0);
	if (clip.w > 0.0) {
		vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
		if (all(greaterThanEqual(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)))) {
#ifdef MULTISAMPLED_DEPTH
			ivec2 pixel = ivec2(uv * vec2(textureSize(scene_depth)));
			int sample_count = textureSamples(scene_depth);
			for (int sample_index = 0; sample_index < sample_count; ++sample_index) {
				counts.x += uint(texelFetch(scene_depth, pixel, sample_index).r == 0.0);
			}
			counts.y = uint(sample_count);
#else
			ivec2 pixel = ivec2(uv * vec2(textureSize(scene_depth, 0)));
			counts = uvec2(uint(texelFetch(scene_depth, pixel, 0).r == 0.0), 1);
#endif
		}
	}
	return counts;
}

void main() {
	ivec2 tap = ivec2(gl_LocalInvocationID.xy) * 2;
	uvec2 counts = sample_disc(tap) + sample_disc(tap + ivec2(1, 0)) +
			sample_disc(tap + ivec2(0, 1)) + sample_disc(tap + ivec2(1, 1));
	uint index = gl_LocalInvocationIndex;
	coverage[index] = counts;
	barrier();
	for (uint stride = 32; stride > 0; stride /= 2) {
		if (index < stride) {
			coverage[index] += coverage[index + stride];
		}
		barrier();
	}
	if (index == 0) {
		result.counts[disc.output_info.x] = coverage[0];
	}
}
)GLSL";

struct ProjectedDisc {
	float center[4];
	float right[4];
	float up[4];
	uint32_t output_info[4];
};

static_assert(sizeof(ProjectedDisc) == 64);

bool disc_can_enter_view(const Vector4 &p_center, const Vector4 &p_right, const Vector4 &p_up) {
	if (p_center.w + Math::abs(p_right.w) + Math::abs(p_up.w) <= 0.0) {
		return false;
	}
	// If the disc crosses the camera plane, let the shader reject individual samples.
	if (p_center.w - Math::abs(p_right.w) - Math::abs(p_up.w) <= 0.0) {
		return true;
	}
	Vector2 lower(1.0, 1.0);
	Vector2 upper(-1.0, -1.0);
	for (int x : { -1, 1 }) {
		for (int y : { -1, 1 }) {
			const Vector4 corner = p_center + p_right * x + p_up * y;
			const Vector2 ndc = Vector2(corner.x, corner.y) / corner.w;
			lower = lower.min(ndc);
			upper = upper.max(ndc);
		}
	}
	return lower.x < 1.0 && lower.y < 1.0 && upper.x > -1.0 && upper.y > -1.0;
}

class SunVisibilityRenderState : public RefCounted {
	static constexpr real_t SCRUB_DOT = 0.996194698; // Cosine of 5 degrees.
	static constexpr uint32_t RESULT_BYTES = 2 * sizeof(uint32_t);

	struct Request {
		RID target;
		Vector3 direction;
		real_t radius = 0.0;
		uint64_t generation = 0;
	};

	struct Pipeline {
		RID shader;
		RID pipeline;
		bool attempted = false;
	};

	mutable Mutex mutex;
	Request requested;
	Vector3 sampled_direction;
	Vector3 pending_direction;
	float visible_fraction = -1.0f;
	uint64_t pending_generation = 0;
	bool pending = false;

	// These objects are created and used on the render thread.
	Pipeline programs[2];
	RID sampler;
	RID result_buffer;

	static void _free_render_resources(RID p_shader, RID p_msaa_shader, RID p_sampler, RID p_buffer) {
		if (RD *rd = RD::get_singleton()) {
			for (RID resource : { p_shader, p_msaa_shader, p_sampler, p_buffer }) {
				if (resource.is_valid()) {
					rd->free_rid(resource);
				}
			}
		}
	}

	void _initialize(RD &p_rd, Pipeline &r_program, bool p_msaa) {
		r_program.attempted = true;
		const String source = String("#version 450\n") + (p_msaa ? "#define MULTISAMPLED_DEPTH\n" : "") + SUN_VISIBILITY_SHADER;
		RD::ShaderStageSPIRVData stage;
		stage.shader_stage = RD::SHADER_STAGE_COMPUTE;
		String error;
		stage.spirv = p_rd.shader_compile_spirv_from_source(stage.shader_stage, source, RD::SHADER_LANGUAGE_GLSL, &error);
		ERR_FAIL_COND_MSG(stage.spirv.is_empty(), vformat("Could not compile Crimson sun visibility shader: %s", error));
		Vector<RD::ShaderStageSPIRVData> stages;
		stages.push_back(stage);
		r_program.shader = p_rd.shader_create_from_spirv(stages, "Crimson Sun Visibility");
		ERR_FAIL_COND(r_program.shader.is_null());
		r_program.pipeline = p_rd.compute_pipeline_create(r_program.shader);
		if (sampler.is_null()) {
			RD::SamplerState state;
			state.mag_filter = RD::SAMPLER_FILTER_NEAREST;
			state.min_filter = RD::SAMPLER_FILTER_NEAREST;
			sampler = p_rd.sampler_create(state);
		}
		if (result_buffer.is_null()) {
			result_buffer = p_rd.storage_buffer_create(RESULT_BYTES * RendererSceneRender::MAX_RENDER_VIEWS);
		}
	}

	static void _receive_result(const PackedByteArray &p_bytes, uint64_t p_generation, const Ref<RefCounted> &p_state) {
		SunVisibilityRenderState *state = static_cast<SunVisibilityRenderState *>(p_state.ptr());
		uint32_t clear = 0;
		uint32_t total = 0;
		for (int offset = 0; offset + int(RESULT_BYTES) <= p_bytes.size(); offset += RESULT_BYTES) {
			clear += decode_uint32(p_bytes.ptr() + offset);
			total += decode_uint32(p_bytes.ptr() + offset + sizeof(uint32_t));
		}
		MutexLock lock(state->mutex);
		state->pending = false;
		if (p_generation == state->requested.generation && total > 0) {
			state->visible_fraction = CLAMP(float(clear) / float(total), 0.0f, 1.0f);
			state->sampled_direction = state->pending_direction;
		}
	}

	void _render(const RenderData &p_render_data, const Ref<RefCounted> &p_state) {
		RD *rd = RD::get_singleton();
		const Ref<RenderSceneBuffersRD> buffers = p_render_data.get_render_scene_buffers();
		const RenderSceneDataRD *scene = Object::cast_to<RenderSceneDataRD>(p_render_data.get_render_scene_data());
		if (!rd || buffers.is_null() || !scene || buffers->get_render_target().is_null()) {
			return;
		}

		Request request;
		{
			MutexLock lock(mutex);
			if (pending || requested.target != buffers->get_render_target()) {
				return;
			}
			request = requested;
		}

		const Vector3 center = scene->get_cam_transform().basis.xform_inv(request.direction);
		const real_t radius = Math::tan(request.radius);
		const Vector3 right(radius, 0, 0);
		const Vector3 up(0, radius, 0);
		const uint32_t view_count = MIN(scene->get_view_count(), uint32_t(RendererSceneRender::MAX_RENDER_VIEWS));
		Projection sky_projection = scene->get_cam_projection();
		const RID environment = p_render_data.get_environment();
		if (view_count == 1 && environment.is_valid()) {
			const float custom_fov = RendererSceneRenderRD::get_singleton()->environment_get_sky_custom_fov(environment);
			if (custom_fov != 0.0f) {
				const Projection &camera = scene->cam_projection;
				sky_projection.set_perspective(custom_fov, camera.get_aspect(), camera.get_z_near(), camera.get_z_far());
				Projection correction;
				correction.set_depth_correction(scene->flip_y, true);
				correction.add_jitter_offset(scene->taa_jitter);
				sky_projection = correction * sky_projection;
			}
		}
		const bool msaa = buffers->get_msaa_3d() != RSE::VIEWPORT_MSAA_DISABLED;
		struct View {
			ProjectedDisc disc = {};
			RID depth;
			RID uniforms;
		};
		View views[RendererSceneRender::MAX_RENDER_VIEWS];
		uint32_t sampled_views = 0;
		for (uint32_t view = 0; view < view_count; ++view) {
			const Projection projection = view_count == 1 ? sky_projection : scene->get_view_projection(view);
			if (projection.is_orthogonal()) {
				continue;
			}
			const Vector4 clip_center = projection.xform(Vector4(center.x, center.y, center.z, 0));
			const Vector4 clip_right = projection.xform(Vector4(right.x, right.y, right.z, 0));
			const Vector4 clip_up = projection.xform(Vector4(up.x, up.y, up.z, 0));
			if (!disc_can_enter_view(clip_center, clip_right, clip_up)) {
				continue;
			}
			const RID depth = msaa ? buffers->get_depth_msaa(view) : buffers->get_depth_texture(view);
			if (depth.is_null()) {
				continue;
			}
			View &entry = views[sampled_views];
			entry.depth = depth;
			for (int i = 0; i < 4; ++i) {
				entry.disc.center[i] = clip_center[i];
				entry.disc.right[i] = clip_right[i];
				entry.disc.up[i] = clip_up[i];
			}
			entry.disc.output_info[0] = sampled_views++;
		}
		if (sampled_views == 0) {
			return;
		}

		Pipeline &program = programs[msaa ? 1 : 0];
		if (!program.attempted) {
			_initialize(*rd, program, msaa);
		}
		if (program.pipeline.is_null() || sampler.is_null() || result_buffer.is_null()) {
			return;
		}
		const RD::Uniform result_uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 1, result_buffer);
		for (uint32_t view = 0; view < sampled_views; ++view) {
			const RD::Uniform depth_uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>{ sampler, views[view].depth });
			views[view].uniforms = UniformSetCacheRD::get_singleton()->get_cache(program.shader, 0, depth_uniform, result_uniform);
			if (views[view].uniforms.is_null()) {
				return;
			}
		}

		{
			MutexLock lock(mutex);
			if (request.generation != requested.generation) {
				return;
			}
			pending = true;
			pending_direction = request.direction;
			pending_generation = request.generation;
		}
		const RD::ComputeListID list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, program.pipeline);
		for (uint32_t view = 0; view < sampled_views; ++view) {
			rd->compute_list_bind_uniform_set(list, views[view].uniforms, 0);
			rd->compute_list_set_push_constant(list, &views[view].disc, sizeof(ProjectedDisc));
			rd->compute_list_dispatch(list, 1, 1, 1);
		}
		rd->compute_list_end();
		const Callable callback = callable_mp_static(&_receive_result).bind(request.generation, p_state);
		if (rd->buffer_get_data_async(result_buffer, callback, 0, RESULT_BYTES * sampled_views) != OK) {
			MutexLock lock(mutex);
			pending = false;
		}
	}

public:
	void set_request(RID p_target, const Vector3 &p_direction, real_t p_radius) {
		MutexLock lock(mutex);
		const bool moved_since_request = requested.target.is_valid() && requested.direction.dot(p_direction) < SCRUB_DOT;
		const bool moved_since_result = visible_fraction >= 0.0f && sampled_direction.dot(p_direction) < SCRUB_DOT;
		const bool moved_during_readback = pending && pending_generation == requested.generation && pending_direction.dot(p_direction) < SCRUB_DOT;
		if (requested.target != p_target || moved_since_request || moved_since_result || moved_during_readback) {
			++requested.generation;
			visible_fraction = -1.0f;
		}
		requested.target = p_target;
		requested.direction = p_direction;
		requested.radius = p_radius;
	}

	void reset() {
		MutexLock lock(mutex);
		++requested.generation;
		requested.target = RID();
		visible_fraction = -1.0f;
		// An in-flight readback still owns the buffer until the callback arrives.
	}

	float get_visible_fraction() const {
		MutexLock lock(mutex);
		return visible_fraction;
	}

	static void sample(int p_type, const RenderData *p_render_data, const Ref<RefCounted> &p_state) {
		if (p_type == CompositorEffect::EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT && p_render_data) {
			static_cast<SunVisibilityRenderState *>(p_state.ptr())->_render(*p_render_data, p_state);
		}
	}

	~SunVisibilityRenderState() {
		if (RenderingServer *rs = RenderingServer::get_singleton(); rs && (programs[0].shader.is_valid() || programs[1].shader.is_valid() || sampler.is_valid() || result_buffer.is_valid())) {
			if (rs->is_on_render_thread()) {
				_free_render_resources(programs[0].shader, programs[1].shader, sampler, result_buffer);
			} else {
				rs->call_on_render_thread(callable_mp_static(&_free_render_resources).bind(programs[0].shader, programs[1].shader, sampler, result_buffer));
			}
		}
	}
};

} // namespace
#endif

bool CrimsonSunVisibility::is_supported() {
	RenderingServer *rs = RenderingServer::get_singleton();
	if (rs && rs->get_rendering_device()) {
		return true;
	}
#ifdef GLES3_ENABLED
	return RasterizerSceneGLES3::supports_crimson_sun_visibility();
#else
	return false;
#endif
}

bool CrimsonSunVisibility::get_compatibility_request(RID p_target, Vector3 &r_direction, real_t &r_half_angle, uint64_t &r_generation) {
#ifdef GLES3_ENABLED
	MutexLock lock(compatibility_requests_mutex);
	if (const CompatibilitySunRequest *request = compatibility_requests.getptr(p_target)) {
		r_direction = request->direction;
		r_half_angle = request->radius;
		r_generation = request->generation;
		return true;
	}
#endif
	return false;
}

void CrimsonSunVisibility::submit_compatibility_result(RID p_target, uint64_t p_generation, uint32_t p_visible, uint32_t p_total) {
#ifdef GLES3_ENABLED
	if (p_total == 0) {
		return;
	}
	MutexLock lock(compatibility_requests_mutex);
	CompatibilitySunRequest *request = compatibility_requests.getptr(p_target);
	if (request && request->generation == p_generation) {
		request->visible_fraction = CLAMP(float(p_visible) / float(p_total), 0.0f, 1.0f);
	}
#endif
}

void CrimsonSunVisibility::update(const Ref<World3D> &p_world, RID p_viewport_render_target, const Vector3 &p_direction, real_t p_angular_radius, bool p_active) {
	if (!p_active || p_world.is_null() || p_viewport_render_target.is_null() ||
			!p_direction.is_finite() || p_direction.is_zero_approx() || !Math::is_finite(p_angular_radius) || p_angular_radius <= 0.0 || p_angular_radius >= Math::PI * 0.5) {
		stop();
		return;
	}

#ifdef GLES3_ENABLED
	if (RasterizerSceneGLES3::supports_crimson_sun_visibility()) {
		if (compatibility_target != p_viewport_render_target) {
			stop();
			compatibility_target = p_viewport_render_target;
		}
		const Vector3 direction = p_direction.normalized();
		MutexLock lock(compatibility_requests_mutex);
		CompatibilitySunRequest &request = compatibility_requests[compatibility_target];
		constexpr real_t scrub_dot = 0.996194698; // Cosine of 5 degrees.
		if (request.owner != this || request.generation_direction.dot(direction) < scrub_dot) {
			request.owner = this;
			request.generation_direction = direction;
			request.generation = ++compatibility_generation;
			request.visible_fraction = -1.0f;
		}
		request.direction = direction;
		request.radius = p_angular_radius;
		return;
	}
	if (compatibility_target.is_valid()) {
		stop();
	}
#endif

#ifdef RD_ENABLED
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs || !RD::get_singleton()) {
		stop();
		return;
	}

	if (effect.is_null()) {
		render_state = memnew(SunVisibilityRenderState);
		effect.instantiate();
		rs->compositor_effect_set_callback(effect->get_rid(), RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT,
				callable_mp_static(&SunVisibilityRenderState::sample).bind(render_state));
	}

	if (world != p_world || p_world->get_compositor() != active_compositor) {
		stop();
		world = p_world;
		authored_compositor = world->get_compositor();
		TypedArray<CompositorEffect> effects;
		if (authored_compositor.is_valid()) {
			effects = authored_compositor->get_compositor_effects();
		}
		effects.push_back(effect);
		active_compositor.instantiate();
		active_compositor->set_compositor_effects(effects);
		world->set_compositor(active_compositor);
	}

	static_cast<SunVisibilityRenderState *>(render_state.ptr())->set_request(p_viewport_render_target, p_direction.normalized(), p_angular_radius);
	if (!effect->get_enabled()) {
		effect->set_enabled(true);
	}
#endif
}

void CrimsonSunVisibility::stop() {
#ifdef GLES3_ENABLED
	if (compatibility_target.is_valid()) {
		MutexLock lock(compatibility_requests_mutex);
		const CompatibilitySunRequest *request = compatibility_requests.getptr(compatibility_target);
		if (request && request->owner == this) {
			compatibility_requests.erase(compatibility_target);
		}
		compatibility_target = RID();
	}
#endif
#ifdef RD_ENABLED
	if (world.is_null()) {
		return;
	}
	effect->set_enabled(false);
	static_cast<SunVisibilityRenderState *>(render_state.ptr())->reset();
	if (world->get_compositor() == active_compositor) {
		world->set_compositor(authored_compositor);
	}
	world.unref();
	authored_compositor.unref();
	active_compositor.unref();
#endif
}

bool CrimsonSunVisibility::can_sample(const Ref<Compositor> &p_camera_override) const {
#ifdef GLES3_ENABLED
	if (compatibility_target.is_valid()) {
		MutexLock lock(compatibility_requests_mutex);
		const CompatibilitySunRequest *request = compatibility_requests.getptr(compatibility_target);
		return request && request->owner == this;
	}
#endif
	if (world.is_null() || effect.is_null() || !effect->get_enabled()) {
		return false;
	}
	if (p_camera_override.is_valid()) {
		return p_camera_override->get_compositor_effects().has(effect);
	}
	return world->get_compositor() == active_compositor;
}

float CrimsonSunVisibility::get_visible_fraction() const {
#ifdef GLES3_ENABLED
	if (compatibility_target.is_valid()) {
		MutexLock lock(compatibility_requests_mutex);
		const CompatibilitySunRequest *request = compatibility_requests.getptr(compatibility_target);
		return request && request->owner == this ? request->visible_fraction : -1.0f;
	}
#endif
#ifdef RD_ENABLED
	if (render_state.is_valid()) {
		return static_cast<const SunVisibilityRenderState *>(render_state.ptr())->get_visible_fraction();
	}
#endif
	return -1.0f;
}

CrimsonSunVisibility::~CrimsonSunVisibility() {
	stop();
}
