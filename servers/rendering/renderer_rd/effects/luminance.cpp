/**************************************************************************/
/*  luminance.cpp                                                         */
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

#include "luminance.h"

#include "core/math/math_funcs.h"

#include "servers/rendering/renderer_rd/framebuffer_cache_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

Luminance::Luminance(bool p_prefer_raster_effects) {
	prefer_raster_effects = p_prefer_raster_effects;

	if (prefer_raster_effects) {
		Vector<String> luminance_reduce_modes;
		luminance_reduce_modes.push_back("\n#define FIRST_PASS\n"); // LUMINANCE_REDUCE_FRAGMENT_FIRST
		luminance_reduce_modes.push_back("\n"); // LUMINANCE_REDUCE_FRAGMENT
		luminance_reduce_modes.push_back("\n#define FINAL_PASS\n"); // LUMINANCE_REDUCE_FRAGMENT_FINAL

		luminance_reduce_raster.shader.initialize(luminance_reduce_modes);
		luminance_reduce_raster.shader_version = luminance_reduce_raster.shader.version_create();

		for (int i = 0; i < LUMINANCE_REDUCE_FRAGMENT_MAX; i++) {
			luminance_reduce_raster.pipelines[i].setup(luminance_reduce_raster.shader.version_get_shader(luminance_reduce_raster.shader_version, i), RD::RENDER_PRIMITIVE_TRIANGLES, RD::PipelineRasterizationState(), RD::PipelineMultisampleState(), RD::PipelineDepthStencilState(), RD::PipelineColorBlendState::create_disabled(), 0);
		}
	} else {
		// Initialize luminance_reduce
		Vector<String> luminance_reduce_modes;
		luminance_reduce_modes.push_back("\n#define READ_TEXTURE\n");
		luminance_reduce_modes.push_back("\n");
		luminance_reduce_modes.push_back("\n#define WRITE_LUMINANCE\n");
		luminance_reduce_modes.push_back("\n#define READ_TEXTURE\n#define WRITE_LUMINANCE\n");
		luminance_reduce_modes.push_back("\n#define WRITE_LUMINANCE\n#define ADAPT_EXPOSURE_EV\n");
		luminance_reduce_modes.push_back("\n#define READ_TEXTURE\n#define WRITE_LUMINANCE\n#define ADAPT_EXPOSURE_EV\n");

		luminance_reduce.shader.initialize(luminance_reduce_modes);
		luminance_reduce.shader_version = luminance_reduce.shader.version_create();

		for (int i = 0; i < LUMINANCE_REDUCE_MAX; i++) {
			luminance_reduce.pipelines[i] = RD::get_singleton()->compute_pipeline_create(luminance_reduce.shader.version_get_shader(luminance_reduce.shader_version, i));
		}

		for (int i = 0; i < LUMINANCE_REDUCE_FRAGMENT_MAX; i++) {
			luminance_reduce_raster.pipelines[i].clear();
		}
	}
}

Luminance::~Luminance() {
	if (histogram.version.is_valid()) {
		histogram.shader.version_free(histogram.version);
	}
	if (prefer_raster_effects) {
		luminance_reduce_raster.shader.version_free(luminance_reduce_raster.shader_version);
	} else {
		luminance_reduce.shader.version_free(luminance_reduce.shader_version);
	}
}

void Luminance::LuminanceBuffers::set_prefer_raster_effects(bool p_prefer_raster_effects) {
	prefer_raster_effects = p_prefer_raster_effects;
}

void Luminance::LuminanceBuffers::configure(RenderSceneBuffersRD *p_render_buffers) {
	Size2i internal_size = p_render_buffers->get_internal_size();
	int w = internal_size.x;
	int h = internal_size.y;

	while (true) {
		w = prefer_raster_effects ? MAX(w / 8, 1) : MAX(Math::division_round_up(w, 8), 1);
		h = prefer_raster_effects ? MAX(h / 8, 1) : MAX(Math::division_round_up(h, 8), 1);

		RD::TextureFormat tf;
		tf.format = RD::DATA_FORMAT_R32_SFLOAT;
		tf.width = w;
		tf.height = h;

		bool final = w == 1 && h == 1;

		if (prefer_raster_effects) {
			tf.usage_bits = RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT;
		} else {
			tf.usage_bits = RD::TEXTURE_USAGE_STORAGE_BIT;
		}

		if (final) {
			tf.usage_bits |= RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
		}

		RID texture = RD::get_singleton()->texture_create(tf, RD::TextureView());
		reduce.push_back(texture);

		if (final) {
			if (current.is_null()) {
				current = RD::get_singleton()->texture_create(tf, RD::TextureView());
				RD::get_singleton()->texture_clear(current, Color(0.0, 0.0, 0.0), 0u, 1u, 0u, 1u);
			}
			break;
		}
	}
}

void Luminance::LuminanceBuffers::free_data() {
	for (int i = 0; i < reduce.size(); i++) {
		RD::get_singleton()->free_rid(reduce[i]);
	}
	reduce.clear();
}


Luminance::LuminanceBuffers::~LuminanceBuffers() {
	free_data();
	if (histogram_scratch.is_valid()) {
		RD::get_singleton()->free_rid(histogram_scratch);
	}
	// This 1x1 exposure history survives resizes of the viewport's reduction chain.
	if (current.is_valid()) {
		RD::get_singleton()->free_rid(current);
	}
}

Ref<Luminance::LuminanceBuffers> Luminance::get_luminance_buffers(Ref<RenderSceneBuffersRD> p_render_buffers) {
	if (p_render_buffers->has_custom_data(RB_LUMINANCE_BUFFERS)) {
		return p_render_buffers->get_custom_data(RB_LUMINANCE_BUFFERS);
	}

	Ref<LuminanceBuffers> buffers;
	buffers.instantiate();
	buffers->set_prefer_raster_effects(prefer_raster_effects);
	buffers->configure(p_render_buffers.ptr());

	p_render_buffers->set_custom_data(RB_LUMINANCE_BUFFERS, buffers);

	return buffers;
}

RID Luminance::get_current_luminance_buffer(Ref<RenderSceneBuffersRD> p_render_buffers) {
	if (p_render_buffers->has_custom_data(RB_LUMINANCE_BUFFERS)) {
		Ref<LuminanceBuffers> buffers = p_render_buffers->get_custom_data(RB_LUMINANCE_BUFFERS);
		return buffers->current;
	}

	return RID();
}

bool Luminance::luminance_histogram(RID p_source_texture, const Size2i p_source_size, Ref<LuminanceBuffers> p_luminance_buffers,
		float p_min_ev, float p_max_ev, float p_bias_ev, RID p_curve, float p_delta,
		float p_bright_speed, float p_dark_speed, bool p_set, RID p_local_compensation) {
	ERR_FAIL_COND_V(prefer_raster_effects, false);
	ERR_FAIL_COND_V(p_source_size.x <= 0 || p_source_size.y <= 0, false);
	RD *rd = RD::get_singleton();
	UniformSetCacheRD *uniform_cache = UniformSetCacheRD::get_singleton();
	ERR_FAIL_NULL_V(uniform_cache, false);
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	ERR_FAIL_NULL_V(material_storage, false);

	if (histogram.version.is_null()) {
		Vector<String> modes;
		modes.push_back("\n#define HISTOGRAM_BUILD\n");
		modes.push_back(String());
		modes.push_back("\n#define HISTOGRAM_LOCAL_EXPOSURE\n");
		histogram.shader.initialize(modes);
		histogram.version = histogram.shader.version_create();
		for (int i = 0; i < HISTOGRAM_MODE_COUNT; i++) {
			histogram.pipelines[i] = rd->compute_pipeline_create(histogram.shader.version_get_shader(histogram.version, i));
		}
	}
	const HistogramMode merge_mode = p_local_compensation.is_valid() ? HISTOGRAM_MERGE_LOCAL_EXPOSURE : HISTOGRAM_MERGE;
	if (histogram.pipelines[HISTOGRAM_BUILD].is_null() || histogram.pipelines[merge_mode].is_null()) {
		return false;
	}

	constexpr uint32_t sample_limit = 262144;
	constexpr uint32_t bins = 64;
	constexpr uint32_t tile_extent = 16;
	const uint32_t width = uint32_t(p_source_size.x);
	const uint32_t height = uint32_t(p_source_size.y);
	uint32_t stride = MAX(1u, uint32_t(Math::ceil(Math::sqrt(double(width) * height / sample_limit))));
	while (uint64_t(Math::division_round_up(width, stride)) * Math::division_round_up(height, stride) > sample_limit) {
		stride++;
	}
	const uint32_t tiles_x = Math::division_round_up(width, stride * tile_extent);
	const uint32_t tiles_y = Math::division_round_up(height, stride * tile_extent);
	const uint32_t tile_count = tiles_x * tiles_y;
	const uint32_t required_bytes = tile_count * bins * uint32_t(sizeof(uint32_t));
	if (p_luminance_buffers->histogram_capacity < required_bytes) {
		const RID new_scratch = rd->storage_buffer_create(required_bytes);
		if (new_scratch.is_null()) {
			return false;
		}
		if (p_luminance_buffers->histogram_scratch.is_valid()) {
			rd->free_rid(p_luminance_buffers->histogram_scratch);
		}
		p_luminance_buffers->histogram_scratch = new_scratch;
		p_luminance_buffers->histogram_capacity = required_bytes;
	}

	const float minimum = Math::pow(2.0f, p_min_ev);
	const float maximum = Math::pow(2.0f, MAX(p_min_ev, p_max_ev));
	const HistogramPushConstant params = {
		{ p_source_size.x, p_source_size.y }, stride, tile_count, minimum, maximum, p_bias_ev, p_delta,
		p_bright_speed, p_dark_speed, uint32_t(p_set || p_min_ev >= p_max_ev), 0u,
	};
	static_assert(sizeof(HistogramPushConstant) == 48);
	const int final_index = p_luminance_buffers->reduce.size() - 1;
	const RID scratch = p_luminance_buffers->histogram_scratch;
	const RID destination = p_luminance_buffers->reduce[final_index];
	const RID sampler = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RID build_shader = histogram.shader.version_get_shader(histogram.version, HISTOGRAM_BUILD);
	const RID merge_shader = histogram.shader.version_get_shader(histogram.version, merge_mode);

	const RD::Uniform source(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, p_source_texture }));
	const RD::Uniform partial_bins(RD::UNIFORM_TYPE_STORAGE_BUFFER, 0, scratch);
	const RD::Uniform output(RD::UNIFORM_TYPE_IMAGE, 0, destination);
	const RD::Uniform history(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, p_luminance_buffers->current }));
	TextureStorage *texture_storage = TextureStorage::get_singleton();
	RID curve_texture = p_curve.is_valid() && texture_storage->owns_texture(p_curve) ? texture_storage->texture_get_rd_texture(p_curve) : RID();
	if (curve_texture.is_null()) {
		curve_texture = texture_storage->texture_rd_get_default(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
	}
	const RID linear_sampler = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RD::Uniform curve(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ linear_sampler, curve_texture }));
	RD::ComputeListID list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, histogram.pipelines[HISTOGRAM_BUILD]);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(build_shader, 0, source), 0);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(build_shader, 1, partial_bins), 1);
	rd->compute_list_set_push_constant(list, &params, sizeof(params));
	rd->compute_list_dispatch(list, tiles_x, tiles_y, 1);
	rd->compute_list_add_barrier(list);
	rd->compute_list_bind_compute_pipeline(list, histogram.pipelines[merge_mode]);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(merge_shader, 0, partial_bins), 0);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(merge_shader, 1, output), 1);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(merge_shader, 2, history), 2);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(merge_shader, 3, curve), 3);
	if (p_local_compensation.is_valid()) {
		const RD::Uniform local_compensation(RD::UNIFORM_TYPE_IMAGE, 0, p_local_compensation);
		rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(merge_shader, 4, local_compensation), 4);
	}
	rd->compute_list_set_push_constant(list, &params, sizeof(params));
	rd->compute_list_dispatch(list, 1u, 1u, 1u);
	rd->compute_list_end();
	SWAP(p_luminance_buffers->current, p_luminance_buffers->reduce.write[final_index]);
	return true;
}

void Luminance::luminance_reduction(RID p_source_texture, const Size2i p_source_size, Ref<LuminanceBuffers> p_luminance_buffers,
		float p_min_luminance, float p_max_luminance, float p_adjust, bool p_set, bool p_use_ev_adaptation,
		float p_bright_scene_ev_step, float p_dark_scene_ev_step) {
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	ERR_FAIL_NULL(uniform_set_cache);
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	ERR_FAIL_NULL(material_storage);

	// setup our uniforms
	RID default_sampler = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

	if (prefer_raster_effects) {
		LuminanceReduceRasterPushConstant push_constant;
		memset(&push_constant, 0, sizeof(LuminanceReduceRasterPushConstant));

		push_constant.max_luminance = p_max_luminance;
		push_constant.min_luminance = p_min_luminance;
		push_constant.exposure_adjust = p_adjust;

		for (int i = 0; i < p_luminance_buffers->reduce.size(); i++) {
			push_constant.source_size[0] = i == 0 ? p_source_size.x : push_constant.dest_size[0];
			push_constant.source_size[1] = i == 0 ? p_source_size.y : push_constant.dest_size[1];
			push_constant.dest_size[0] = MAX(push_constant.source_size[0] / 8, 1);
			push_constant.dest_size[1] = MAX(push_constant.source_size[1] / 8, 1);

			bool final = !p_set && (push_constant.dest_size[0] == 1) && (push_constant.dest_size[1] == 1);
			LuminanceReduceRasterMode mode = final ? LUMINANCE_REDUCE_FRAGMENT_FINAL : (i == 0 ? LUMINANCE_REDUCE_FRAGMENT_FIRST : LUMINANCE_REDUCE_FRAGMENT);
			RID shader = luminance_reduce_raster.shader.version_get_shader(luminance_reduce_raster.shader_version, mode);

			RID framebuffer = FramebufferCacheRD::get_singleton()->get_cache(p_luminance_buffers->reduce[i]);

			RD::Uniform u_source_texture(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ default_sampler, i == 0 ? p_source_texture : p_luminance_buffers->reduce[i - 1] }));

			RD::DrawListID draw_list = RD::get_singleton()->draw_list_begin(framebuffer);
			RD::get_singleton()->draw_list_bind_render_pipeline(draw_list, luminance_reduce_raster.pipelines[mode].get_render_pipeline(RD::INVALID_ID, RD::get_singleton()->framebuffer_get_format(framebuffer)));
			RD::get_singleton()->draw_list_bind_uniform_set(draw_list, uniform_set_cache->get_cache(shader, 0, u_source_texture), 0);
			if (final) {
				RD::Uniform u_current_texture(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ default_sampler, p_luminance_buffers->current }));
				RD::get_singleton()->draw_list_bind_uniform_set(draw_list, uniform_set_cache->get_cache(shader, 1, u_current_texture), 1);
			}

			RD::get_singleton()->draw_list_set_push_constant(draw_list, &push_constant, sizeof(LuminanceReduceRasterPushConstant));

			RD::get_singleton()->draw_list_draw(draw_list, false, 1u, 3u);
			RD::get_singleton()->draw_list_end();
		}
	} else {
		LuminanceReducePushConstant push_constant;
		memset(&push_constant, 0, sizeof(LuminanceReducePushConstant));

		push_constant.source_size[0] = p_source_size.x;
		push_constant.source_size[1] = p_source_size.y;
		push_constant.max_luminance = p_max_luminance;
		push_constant.min_luminance = p_min_luminance;
		push_constant.exposure_adjust = p_adjust;
		push_constant.set_immediate = p_set;
		push_constant.source_pixel_count = uint32_t(p_source_size.x) * uint32_t(p_source_size.y);
		if (p_use_ev_adaptation) {
			constexpr float min_positive_luminance = 0.000001f;
			push_constant.min_luminance = Math::is_finite(p_min_luminance) ? MAX(p_min_luminance, min_positive_luminance) : min_positive_luminance;
			push_constant.max_luminance = Math::is_finite(p_max_luminance) ? MAX(p_max_luminance, push_constant.min_luminance) : push_constant.min_luminance;
			push_constant.bright_scene_ev_step = p_bright_scene_ev_step;
			push_constant.dark_scene_ev_step = p_dark_scene_ev_step;
		}

		RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();

		for (int i = 0; i < p_luminance_buffers->reduce.size(); i++) {
			const bool first = i == 0;
			const bool last = i == p_luminance_buffers->reduce.size() - 1;
			LuminanceReduceMode mode = first ? LUMINANCE_REDUCE_READ : LUMINANCE_REDUCE;
			if (last) {
				if (p_use_ev_adaptation) {
					mode = first ? LUMINANCE_REDUCE_READ_WRITE_EV : LUMINANCE_REDUCE_WRITE_EV;
				} else {
					mode = first ? LUMINANCE_REDUCE_READ_WRITE : LUMINANCE_REDUCE_WRITE;
				}
			}

			if (!first) {
				RD::get_singleton()->compute_list_add_barrier(compute_list);
			}
			RID shader = luminance_reduce.shader.version_get_shader(luminance_reduce.shader_version, mode);
			RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, luminance_reduce.pipelines[mode]);

			if (first) {
				RD::Uniform u_source_texture(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ default_sampler, p_source_texture }));
				RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set_cache->get_cache(shader, 0, u_source_texture), 0);
			} else {
				RD::Uniform u_source_texture(RD::UNIFORM_TYPE_IMAGE, 0, p_luminance_buffers->reduce[i - 1]);
				RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set_cache->get_cache(shader, 0, u_source_texture), 0);
			}

			if (last) {
				RD::Uniform u_current_texture(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ default_sampler, p_luminance_buffers->current }));
				RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set_cache->get_cache(shader, 2, u_current_texture), 2);
			}

			RD::Uniform u_reduce_texture(RD::UNIFORM_TYPE_IMAGE, 0, p_luminance_buffers->reduce[i]);
			RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set_cache->get_cache(shader, 1, u_reduce_texture), 1);

			RD::get_singleton()->compute_list_set_push_constant(compute_list, &push_constant, sizeof(LuminanceReducePushConstant));

			RD::get_singleton()->compute_list_dispatch_threads(compute_list, push_constant.source_size[0], push_constant.source_size[1], 1);

			push_constant.source_size[0] = Math::division_round_up(push_constant.source_size[0], 8);
			push_constant.source_size[1] = Math::division_round_up(push_constant.source_size[1], 8);
		}

		RD::get_singleton()->compute_list_end();
	}

	SWAP(p_luminance_buffers->current, p_luminance_buffers->reduce.write[p_luminance_buffers->reduce.size() - 1]);
}
