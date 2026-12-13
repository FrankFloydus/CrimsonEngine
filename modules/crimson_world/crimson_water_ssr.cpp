/**************************************************************************/
/*  crimson_water_ssr.cpp                                                 */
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

#include "crimson_water_ssr.h"

#ifdef RD_ENABLED
#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/os/mutex.h"
#include "scene/3d/camera_3d.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/texture_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/render_data_rd.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_server.h"

#include "crimson_water_ssr.glsl.gen.h"

namespace {

constexpr int WORKGROUP_SIZE = 8;

enum ReflectionPass {
	TRACE,
	BLUR,
};

enum ReflectionImage {
	RAW,
	HORIZONTAL,
	FILTERED,
	CAMERA_STAMP,
	IMAGE_COUNT,
};

struct TraceConstants {
	float projection[16];
	float inverse_projection[16];
	float water_from_view[16];
	float extent_near_far[4];
	float eye_projection_x[4];
	float right_projection_y[4];
	float backward_valid[4];
};
static_assert(sizeof(TraceConstants) == 256);

// The render-thread cleanup retains this shader until its version is released.
class WaterSSRShader : public RefCounted {
public:
	CrimsonWaterSsrShaderRD shader;
	RID version;
};

// Texture wrappers can outlive both a resize and the capture helper.
class WaterSSRImages : public RefCounted {
	static void _release(RID p_raw, RID p_horizontal, RID p_filtered, RID p_camera) {
		if (RD *rd = RD::get_singleton()) {
			for (const RID &image : { p_raw, p_horizontal, p_filtered, p_camera }) {
				if (image.is_valid()) {
					rd->free_rid(image);
				}
			}
		}
	}

public:
	Size2i size;
	RID images[IMAGE_COUNT];

	~WaterSSRImages() {
		if (RenderingServer *rs = RenderingServer::get_singleton()) {
			if (rs->is_on_render_thread()) {
				_release(images[RAW], images[HORIZONTAL], images[FILTERED], images[CAMERA_STAMP]);
			} else {
				rs->call_on_render_thread(callable_mp_static(&_release).bind(images[RAW], images[HORIZONTAL], images[FILTERED], images[CAMERA_STAMP]));
			}
		}
	}
};

struct WaterSSRTextures {
	Ref<Texture2D> raw;
	Ref<Texture2D> filtered;
	Ref<Texture2D> camera;
};

class WaterSSRRenderState : public RefCounted {
	struct Request {
		Transform3D water_from_world;
		Vector2 extent;
		RID target;
		uint64_t generation = 0;
		uint64_t frame = 0;
	};

	mutable Mutex mutex;
	Request request;
	uint64_t completed_generation = 0;
	uint64_t completed_frame = 0;
	bool ready = false;
	WaterSSRTextures published_textures;

	// Render-thread resources.
	Ref<RefCounted> shader_owner;
	RID shaders[2];
	RID pipelines[2];
	RID trace_constants;
	RID depth_sampler;
	RID linear_sampler;
	Ref<WaterSSRImages> image_owner;
	WaterSSRTextures capture_textures;
	bool initialization_attempted = false;

	static void _release(const Ref<RefCounted> &p_owner, RID p_constants, RID p_depth_sampler, RID p_linear_sampler) {
		if (RD *rd = RD::get_singleton()) {
			WaterSSRShader *owner = static_cast<WaterSSRShader *>(p_owner.ptr());
			if (owner->version.is_valid()) {
				owner->shader.version_free(owner->version);
			}
			for (const RID &rid : { p_constants, p_depth_sampler, p_linear_sampler }) {
				if (rid.is_valid()) {
					rd->free_rid(rid);
				}
			}
		}
	}

	void _initialize(RD &p_rd) {
		initialization_attempted = true;
		Ref<WaterSSRShader> owner = memnew(WaterSSRShader);
		shader_owner = owner;
		owner->shader.initialize(Vector<String>{ "#define MODE_TRACE\n", "#define MODE_BLUR\n" });
		owner->version = owner->shader.version_create();
		for (int pass = TRACE; pass <= BLUR; ++pass) {
			shaders[pass] = owner->shader.version_get_shader(owner->version, pass);
			ERR_FAIL_COND(shaders[pass].is_null());
			pipelines[pass] = p_rd.compute_pipeline_create(shaders[pass]);
		}
		trace_constants = p_rd.uniform_buffer_create(sizeof(TraceConstants));
		RD::SamplerState sampler;
		depth_sampler = p_rd.sampler_create(sampler);
		sampler.mag_filter = RD::SAMPLER_FILTER_LINEAR;
		sampler.min_filter = RD::SAMPLER_FILTER_LINEAR;
		linear_sampler = p_rd.sampler_create(sampler);
	}

	bool _ensure_images(RD &p_rd, const Size2i &p_size) {
		if (image_owner.is_valid() && image_owner->size == p_size) {
			return true;
		}
		RD::TextureFormat format;
		format.format = RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
		format.width = p_size.x;
		format.height = p_size.y;
		format.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT;
		if (!p_rd.texture_is_format_supported_for_usage(format.format, format.usage_bits)) {
			return false;
		}
		Ref<WaterSSRImages> replacement = memnew(WaterSSRImages);
		replacement->size = p_size;
		for (int index = RAW; index <= FILTERED; ++index) {
			replacement->images[index] = p_rd.texture_create(format, RD::TextureView());
			if (replacement->images[index].is_null()) {
				return false;
			}
		}
		format.format = RD::DATA_FORMAT_R32G32B32A32_SFLOAT;
		format.width = 3;
		format.height = 1;
		format.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
		if (!p_rd.texture_is_format_supported_for_usage(format.format, format.usage_bits)) {
			return false;
		}
		replacement->images[CAMERA_STAMP] = p_rd.texture_create(format, RD::TextureView());
		if (replacement->images[CAMERA_STAMP].is_null()) {
			return false;
		}

		// A material can still be drawing with the old descriptors. Each size gets fresh wrappers
		// with their own backing images, retained until the material switches its parameters.
		const auto wrap = [&replacement](ReflectionImage p_image) {
			Ref<Texture2DRD> texture;
			texture.instantiate();
			texture->set_meta(SNAME("_crimson_water_ssr_images"), replacement);
			texture->set_texture_rd_rid(replacement->images[p_image]);
			return texture;
		};
		capture_textures = { wrap(RAW), wrap(FILTERED), wrap(CAMERA_STAMP) };
		image_owner = replacement;
		return true;
	}

	void _dispatch(RD &p_rd, ReflectionPass p_pass, RID p_set, const Vector2i *p_direction = nullptr) const {
		const RD::ComputeListID list = p_rd.compute_list_begin();
		p_rd.compute_list_bind_compute_pipeline(list, pipelines[p_pass]);
		p_rd.compute_list_bind_uniform_set(list, p_set, 0);
		if (p_direction) {
			const int32_t direction[2] = { p_direction->x, p_direction->y };
			p_rd.compute_list_set_push_constant(list, direction, sizeof(direction));
		}
		p_rd.compute_list_dispatch(list, Math::division_round_up(image_owner->size.x, WORKGROUP_SIZE), Math::division_round_up(image_owner->size.y, WORKGROUP_SIZE), 1);
		// Separate lists declare image write-to-read dependencies to the RD render graph.
		p_rd.compute_list_end();
	}

	bool _capture(RD &p_rd, UniformSetCacheRD &p_sets, RenderSceneBuffersRD &p_buffers, const RenderSceneDataRD &p_scene, const Request &p_request) {
		if (p_scene.get_view_count() != 1 || p_scene.cam_orthogonal || !p_buffers.has_internal_texture()) {
			return false;
		}
		const RID depth = p_buffers.get_depth_texture(0);
		const RID color = p_buffers.get_internal_texture(0);
		const Size2i size = p_buffers.get_internal_size();
		if (depth.is_null() || color.is_null() || size.x <= 0 || size.y <= 0) {
			return false;
		}
		if (!initialization_attempted) {
			_initialize(p_rd);
		}
		const Size2i half_size((size.x + 1) / 2, (size.y + 1) / 2);
		if (pipelines[TRACE].is_null() || pipelines[BLUR].is_null() ||
				trace_constants.is_null() || depth_sampler.is_null() || linear_sampler.is_null() ||
				!_ensure_images(p_rd, half_size)) {
			return false;
		}

		const Projection projection = p_scene.get_cam_projection();
		const Transform3D camera = p_scene.get_cam_transform();
		const Transform3D water_from_view = p_request.water_from_world * camera;
		TraceConstants constants;
		RendererRD::MaterialStorage::store_camera(projection, constants.projection);
		RendererRD::MaterialStorage::store_camera(projection.inverse(), constants.inverse_projection);
		RendererRD::MaterialStorage::store_transform(water_from_view, constants.water_from_view);
		constants.extent_near_far[0] = p_request.extent.x;
		constants.extent_near_far[1] = p_request.extent.y;
		constants.extent_near_far[2] = p_scene.z_near;
		constants.extent_near_far[3] = p_scene.z_far;
		// Stamp the image with the same render pose and projection used by the trace.
		const Vector3 camera_right = camera.basis.get_column(0);
		const Vector3 camera_backward = camera.basis.get_column(2);
		for (int axis = 0; axis < 3; ++axis) {
			constants.eye_projection_x[axis] = camera.origin[axis];
			constants.right_projection_y[axis] = camera_right[axis];
			constants.backward_valid[axis] = camera_backward[axis];
		}
		constants.eye_projection_x[3] = Math::abs(projection.columns[0].x);
		constants.right_projection_y[3] = Math::abs(projection.columns[1].y);
		constants.backward_valid[3] = 1.0f;
		if (p_rd.buffer_update(trace_constants, 0, sizeof(constants), &constants) != OK) {
			return false;
		}

		const RID *images = image_owner->images;
		const RD::Uniform scene_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>{ depth_sampler, depth });
		const RD::Uniform scene_color(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>{ linear_sampler, color });
		const RD::Uniform trace_output(RD::UNIFORM_TYPE_IMAGE, 2, images[RAW]);
		const RD::Uniform trace_ubo(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 3, trace_constants);
		const RD::Uniform camera_stamp(RD::UNIFORM_TYPE_IMAGE, 4, images[CAMERA_STAMP]);
		const RID trace_set = p_sets.get_cache(shaders[TRACE], 0, scene_depth, scene_color, trace_output, trace_ubo, camera_stamp);
		const RD::Uniform raw_input(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>{ linear_sampler, images[RAW] });
		const RD::Uniform horizontal_output(RD::UNIFORM_TYPE_IMAGE, 2, images[HORIZONTAL]);
		const RID horizontal_set = p_sets.get_cache(shaders[BLUR], 0, raw_input, horizontal_output);
		const RD::Uniform horizontal_input(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>{ linear_sampler, images[HORIZONTAL] });
		const RD::Uniform filtered_output(RD::UNIFORM_TYPE_IMAGE, 2, images[FILTERED]);
		const RID vertical_set = p_sets.get_cache(shaders[BLUR], 0, horizontal_input, filtered_output);
		if (trace_set.is_null() || horizontal_set.is_null() || vertical_set.is_null()) {
			return false;
		}

		const Vector2i horizontal_direction(1, 0);
		const Vector2i vertical_direction(0, 1);
		_dispatch(p_rd, TRACE, trace_set);
		_dispatch(p_rd, BLUR, horizontal_set, &horizontal_direction);
		_dispatch(p_rd, BLUR, vertical_set, &vertical_direction);
		return true;
	}

	void _render(const RenderDataRD &p_data) {
		RD *rd = RD::get_singleton();
		UniformSetCacheRD *sets = UniformSetCacheRD::get_singleton();
		const Ref<RenderSceneBuffersRD> &buffers = p_data.render_buffers;
		const RenderSceneDataRD *scene = p_data.scene_data;
		if (!rd || !sets || buffers.is_null() || !scene || p_data.reflection_probe.is_valid()) {
			return;
		}
		Request current;
		{
			MutexLock lock(mutex);
			if (request.target.is_null() || request.target != buffers->get_render_target()) {
				return;
			}
			current = request;
		}
		const bool captured = _capture(*rd, *sets, *buffers.ptr(), *scene, current);
		WaterSSRTextures retired;
		{
			MutexLock lock(mutex);
			if (request.generation == current.generation) {
				completed_generation = current.generation;
				completed_frame = current.frame;
				ready = captured;
				if (captured && published_textures.raw != capture_textures.raw) {
					// Drop retired references after releasing the parameter lock.
					retired = std::move(published_textures);
					published_textures = capture_textures;
				}
			}
		}
	}

public:
	void set_parameters(RID p_target, const Transform3D &p_water_from_world, const Vector2 &p_extent, uint64_t p_frame) {
		MutexLock lock(mutex);
		request.target = p_target;
		request.water_from_world = p_water_from_world;
		request.extent = p_extent;
		request.frame = p_frame;
	}

	void stop() {
		MutexLock lock(mutex);
		request.target = RID();
		++request.generation;
		ready = false;
	}

	WaterSSRTextures get_textures(uint64_t p_frame, uint64_t &r_frame) const {
		MutexLock lock(mutex);
		if (ready && completed_generation == request.generation && p_frame - completed_frame <= 2) {
			r_frame = completed_frame;
			return published_textures;
		}
		return {};
	}

	static void draw(int p_callback_type, const RenderData *p_render_data, const Ref<RefCounted> &p_state) {
		if (p_callback_type == CompositorEffect::EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT) {
			if (const RenderDataRD *data = Object::cast_to<RenderDataRD>(p_render_data)) {
				static_cast<WaterSSRRenderState *>(p_state.ptr())->_render(*data);
			}
		}
	}

	~WaterSSRRenderState() {
		if (RenderingServer *rs = RenderingServer::get_singleton(); rs && shader_owner.is_valid()) {
			rs->call_on_render_thread(callable_mp_static(&_release).bind(shader_owner, trace_constants, depth_sampler, linear_sampler));
		}
	}
};

} // namespace
#endif // RD_ENABLED

void CrimsonWaterSSR::update(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent) {
#ifdef RD_ENABLED
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!p_camera || !p_camera->is_inside_tree() || !rs || rs->get_current_rendering_method() != "forward_plus" ||
			!p_world_from_water.is_finite() || p_world_from_water.basis.determinant() == 0.0 || !p_extent.is_finite() ||
			p_extent.x <= 0.0 || p_extent.y <= 0.0 || p_camera->get_projection() == Camera3D::PROJECTION_ORTHOGONAL) {
		stop();
		return;
	}
	Viewport *viewport = p_camera->get_viewport();
	const Ref<World3D> world = p_camera->get_world_3d();
	if (!viewport || viewport->get_camera_3d() != p_camera || world.is_null()) {
		stop();
		return;
	}
	const RID next_viewport = viewport->get_viewport_rid();
	const RID next_target = next_viewport == viewport_rid ? render_target : rs->viewport_get_render_target(next_viewport);
	if (next_target.is_null()) {
		stop();
		return;
	}

	const Ref<Compositor> current = p_camera->get_compositor();
	const bool attached = camera_id == p_camera->get_instance_id() && active_compositor.is_valid() && current == active_compositor;
	const Ref<Compositor> authored = attached ? authored_camera_compositor : current;
	if (!attached && authored.is_valid() && (authored->has_meta(SNAME("_crimson_water_ssr")) || authored->has_meta(SNAME("_crimson_water_immersion")))) {
		stop();
		return;
	}
	const Ref<Compositor> source = authored.is_valid() ? authored : world->get_compositor();
	const TypedArray<CompositorEffect> effects = source.is_valid() ? source->get_compositor_effects() : TypedArray<CompositorEffect>();
	const bool reattach = !attached || world_id != world->get_instance_id() || next_viewport != viewport_rid || source != source_compositor || effects != source_effects;
	if (reattach) {
		stop();
		if (capture_effect.is_null()) {
			render_state = memnew(WaterSSRRenderState);
			capture_effect.instantiate();
			capture_effect->set_access_resolved_color(true);
			capture_effect->set_access_resolved_depth(true);
			rs->compositor_effect_set_callback(capture_effect->get_rid(), RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT,
					callable_mp_static(&WaterSSRRenderState::draw).bind(render_state));
		}
		camera_id = p_camera->get_instance_id();
		world_id = world->get_instance_id();
		viewport_rid = next_viewport;
		render_target = next_target;
		authored_camera_compositor = authored;
		source_compositor = source;
		source_effects = effects;
		TypedArray<CompositorEffect> with_capture = effects.duplicate();
		with_capture.push_back(capture_effect);
		active_compositor.instantiate();
		active_compositor->set_meta(SNAME("_crimson_water_ssr"), true);
		active_compositor->set_compositor_effects(with_capture);
	}
	auto *state = static_cast<WaterSSRRenderState *>(render_state.ptr());
	const uint64_t frame = Engine::get_singleton()->get_frames_drawn();
	state->set_parameters(render_target, p_world_from_water.affine_inverse(), p_extent, frame);
	// Latch all outputs together so material bindings cannot mix capture generations.
	const WaterSSRTextures textures = state->get_textures(frame, texture_frame);
	raw_texture = textures.raw;
	filtered_texture = textures.filtered;
	camera_texture = textures.camera;
	if (reattach) {
		capture_effect->set_enabled(true);
		p_camera->set_compositor(active_compositor);
	}
#endif
}

void CrimsonWaterSSR::stop() {
#ifdef RD_ENABLED
	if (capture_effect.is_valid() && capture_effect->get_enabled()) {
		capture_effect->set_enabled(false);
		static_cast<WaterSSRRenderState *>(render_state.ptr())->stop();
	}
	if (active_compositor.is_valid()) {
		Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
		if (camera && camera->get_compositor() == active_compositor) {
			camera->set_compositor(authored_camera_compositor);
		}
	}
	camera_id = ObjectID();
	world_id = ObjectID();
	viewport_rid = RID();
	render_target = RID();
	active_compositor.unref();
	source_compositor.unref();
	authored_camera_compositor.unref();
	source_effects.clear();
	raw_texture.unref();
	filtered_texture.unref();
	camera_texture.unref();
#endif
}

Ref<Texture2D> CrimsonWaterSSR::get_raw_texture() const {
	return is_ready() ? raw_texture : Ref<Texture2D>();
}

Ref<Texture2D> CrimsonWaterSSR::get_filtered_texture() const {
	return is_ready() ? filtered_texture : Ref<Texture2D>();
}

Ref<Texture2D> CrimsonWaterSSR::get_camera_texture() const {
	return is_ready() ? camera_texture : Ref<Texture2D>();
}

bool CrimsonWaterSSR::is_ready() const {
#ifdef RD_ENABLED
	if (raw_texture.is_valid() && filtered_texture.is_valid() && camera_texture.is_valid() && active_compositor.is_valid()) {
		const Camera3D *camera = ObjectDB::get_instance<Camera3D>(camera_id);
		const Viewport *viewport = camera && camera->is_inside_tree() ? camera->get_viewport() : nullptr;
		return viewport && camera->get_compositor() == active_compositor && viewport->get_camera_3d() == camera &&
				Engine::get_singleton()->get_frames_drawn() - texture_frame <= 2;
	}
#endif
	return false;
}

CrimsonWaterSSR::~CrimsonWaterSSR() {
	stop();
}
