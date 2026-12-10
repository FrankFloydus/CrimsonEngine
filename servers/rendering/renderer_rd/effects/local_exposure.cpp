#include "local_exposure.h"

#include "core/math/math_funcs.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

LocalExposure::~LocalExposure() {
	if (shader_version.is_valid()) {
		shader.version_free(shader_version);
	}
}

bool LocalExposure::prepare(const Ref<RenderSceneBuffersRD> &p_buffers, RID p_scene_color, const Size2i &p_size, LocalExposureData &r_data) {
	RD *rd = RD::get_singleton();
	constexpr uint32_t usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	if (p_size.x <= 0 || p_size.y <= 0 || !p_scene_color.is_valid() || !rd->texture_is_format_supported_for_usage(RD::DATA_FORMAT_R16_SFLOAT, usage)) {
		return false;
	}
	if (shader_version.is_null()) {
		Vector<String> modes;
		modes.push_back("\n#define REDUCE_BLOCK\n");
		modes.push_back(String());
		shader.initialize(modes);
		shader_version = shader.version_create();
		for (int i = 0; i < MODE_COUNT; ++i) {
			pipelines[i] = rd->compute_pipeline_create(shader.version_get_shader(shader_version, i));
		}
	}
	if (pipelines[REDUCE].is_null() || pipelines[BLUR].is_null()) {
		return false;
	}

	constexpr int block_side = 32;
	const Size2i reduced_size(Math::division_round_up(p_size.x, block_side), Math::division_round_up(p_size.y, block_side));
	const RD::TextureFormat previous_size = p_buffers->has_texture(SNAME("local_exposure"), SNAME("broad")) ? p_buffers->get_texture_format(SNAME("local_exposure"), SNAME("broad")) : RD::TextureFormat();
	if (previous_size.width != uint32_t(reduced_size.x) || previous_size.height != uint32_t(reduced_size.y)) {
		p_buffers->clear_context(SNAME("local_exposure"));
	}
	const RID broad = p_buffers->create_texture(SNAME("local_exposure"), SNAME("broad"), RD::DATA_FORMAT_R16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, reduced_size, 1);
	const RID intermediate = p_buffers->create_texture(SNAME("local_exposure"), SNAME("intermediate"), RD::DATA_FORMAT_R16_SFLOAT, usage, RD::TEXTURE_SAMPLES_1, reduced_size, 1);
	if (broad.is_null() || intermediate.is_null()) {
		return false;
	}

	const float sigma = MAX(0.01f, 0.0433f * float(p_size.x) / float(block_side));
	PushConstant params = { { p_size.x, p_size.y }, { reduced_size.x, reduced_size.y }, sigma, 0u };
	UniformSetCacheRD *uniform_cache = UniformSetCacheRD::get_singleton();
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	ERR_FAIL_NULL_V(uniform_cache, false);
	ERR_FAIL_NULL_V(material_storage, false);
	const RID bilinear = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RID reduce_shader = shader.version_get_shader(shader_version, REDUCE);
	const RID blur_shader = shader.version_get_shader(shader_version, BLUR);
	const RD::Uniform input(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ bilinear, p_scene_color }));
	const RD::Uniform broad_out(RD::UNIFORM_TYPE_IMAGE, 0, broad);
	const RD::Uniform horizontal_in(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ bilinear, broad }));
	const RD::Uniform horizontal_out(RD::UNIFORM_TYPE_IMAGE, 0, intermediate);
	const RD::Uniform vertical_in(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ bilinear, intermediate }));

	RD::ComputeListID list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, pipelines[REDUCE]);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(reduce_shader, 0, input), 0);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(reduce_shader, 1, broad_out), 1);
	rd->compute_list_set_push_constant(list, &params, sizeof(params));
	rd->compute_list_dispatch(list, reduced_size.x, reduced_size.y, 1);
	rd->compute_list_add_barrier(list);
	rd->compute_list_bind_compute_pipeline(list, pipelines[BLUR]);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(blur_shader, 0, horizontal_in), 0);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(blur_shader, 1, horizontal_out), 1);
	rd->compute_list_set_push_constant(list, &params, sizeof(params));
	rd->compute_list_dispatch_threads(list, reduced_size.x, reduced_size.y, 1);
	rd->compute_list_add_barrier(list);
	params.blur_axis = 1u;
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(blur_shader, 0, vertical_in), 0);
	rd->compute_list_bind_uniform_set(list, uniform_cache->get_cache(blur_shader, 1, broad_out), 1);
	rd->compute_list_set_push_constant(list, &params, sizeof(params));
	rd->compute_list_dispatch_threads(list, reduced_size.x, reduced_size.y, 1);
	rd->compute_list_end();

	const float scale_x = float(p_size.x) / float(reduced_size.x * block_side);
	const float scale_y = float(p_size.y) / float(reduced_size.y * block_side);
	r_data.uv_scale_half = uint32_t(Math::make_half_float(scale_x)) | (uint32_t(Math::make_half_float(scale_y)) << 16);
	r_data.log_luminance = broad;
	return true;
}
