#include "snow_composite.h"

#include "servers/rendering/renderer_rd/renderer_compositor_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

namespace RendererRD {

SnowComposite::SnowComposite() {
	const Vector<ShaderRD::VariantDefine> modes = {
		{ 0, "", false },
		{ 0, "#define USE_MULTIVIEW\n", false },
		{ 0, "#define PREPARE_INPUTS\n", false },
		{ 0, "#define PREPARE_INPUTS\n#define USE_MULTIVIEW\n", false },
	};
	shader.initialize(modes);
	shader.enable_group_on_demand(0);
	const bool multiview = RendererCompositorRD::get_singleton()->is_xr_enabled();
	shader.set_variant_enabled(1, multiview);
	shader.set_variant_enabled(3, multiview);
	shader_version = shader.version_create();
}

ShaderRD::GroupPreparation SnowComposite::prepare_shaders() {
	return shader.version_prepare_group(shader_version, 0);
}

bool SnowComposite::_prepare_pipelines() {
	if (pipelines_prepared) {
		return true;
	}

	// A signed RGB delta preserves the opaque color and alpha already stored in each MSAA sample.
	RD::PipelineColorBlendState::Attachment attachment;
	attachment.enable_blend = true;
	attachment.src_color_blend_factor = RD::BLEND_FACTOR_ONE;
	attachment.dst_color_blend_factor = RD::BLEND_FACTOR_ONE;
	attachment.src_alpha_blend_factor = RD::BLEND_FACTOR_ZERO;
	attachment.dst_alpha_blend_factor = RD::BLEND_FACTOR_ONE;
	attachment.write_a = false;
	RD::PipelineColorBlendState blend_state;
	blend_state.attachments.push_back(attachment);

	for (int mode = 0; mode < 4; mode++) {
		if (shader.is_variant_enabled(mode)) {
			const RID shader_rid = shader.version_get_shader(shader_version, mode);
			ERR_FAIL_COND_V(shader_rid.is_null(), false);
			pipelines[mode].setup(shader_rid, RD::RENDER_PRIMITIVE_TRIANGLES, RD::PipelineRasterizationState(), RD::PipelineMultisampleState(), RD::PipelineDepthStencilState(), mode < 2 ? blend_state : RD::PipelineColorBlendState::create_disabled(2));
		}
	}
	pipelines_prepared = true;
	return true;
}

SnowComposite::~SnowComposite() {
	shader.version_free(shader_version);
}

void SnowComposite::render(RID p_framebuffer, RID p_prepare_framebuffer, RID p_depth, RID p_scene_color, RID p_linear_depth, RID p_opaque_color, RID p_snow_diffuse, RID p_snow_specular, const Size2i &p_size, const Rect2i &p_region, const Projection *p_projections, uint32_t p_view_count, const Color &p_dark_color) {
	ERR_FAIL_COND(p_view_count < 1 || p_view_count > 2);
	ERR_FAIL_COND(p_size.width <= 0 || p_size.height <= 0);
	if (!_prepare_pipelines()) {
		return;
	}

	UniformSetCacheRD *uniform_sets = UniformSetCacheRD::get_singleton();
	MaterialStorage *materials = MaterialStorage::get_singleton();
	ERR_FAIL_NULL(uniform_sets);
	ERR_FAIL_NULL(materials);

	RD *rd = RD::get_singleton();
	const int mode = p_view_count > 1 ? 1 : 0;
	const RID shader_rid = shader.version_get_shader(shader_version, mode);
	ERR_FAIL_COND(shader_rid.is_null());
	const RID pipeline = pipelines[mode].get_render_pipeline(RD::INVALID_ID, rd->framebuffer_get_format(p_framebuffer));
	const RID prepare_shader = shader.version_get_shader(shader_version, mode + 2);
	const RID prepare_pipeline = pipelines[mode + 2].get_render_pipeline(RD::INVALID_ID, rd->framebuffer_get_format(p_prepare_framebuffer));
	ERR_FAIL_COND(pipeline.is_null() || prepare_pipeline.is_null());

	PushConstant params = {};
	for (uint32_t view = 0; view < p_view_count; view++) {
		Projection depth_correction;
		depth_correction.set_depth_correction();
		const Projection inverse = (depth_correction * p_projections[view]).inverse();
		params.inverse_depth[view][0] = inverse[2].z;
		params.inverse_depth[view][1] = inverse[3].z;
		params.inverse_depth[view][2] = inverse[2].w;
		params.inverse_depth[view][3] = inverse[3].w;
	}
	params.inverse_size[0] = 1.0f / p_size.width;
	params.inverse_size[1] = 1.0f / p_size.height;
	const Rect2i screen(Point2i(), p_size);
	const Rect2i region = p_region.has_area() ? screen.intersection(p_region) : screen;
	if (!region.has_area()) {
		return;
	}
	const Point2i end = region.get_end();
	params.sample_bounds[0] = (region.position.x + 0.5f) * params.inverse_size[0];
	params.sample_bounds[1] = (region.position.y + 0.5f) * params.inverse_size[1];
	params.sample_bounds[2] = (end.x - 0.5f) * params.inverse_size[0];
	params.sample_bounds[3] = (end.y - 0.5f) * params.inverse_size[1];
	params.dark_color[0] = p_dark_color.r;
	params.dark_color[1] = p_dark_color.g;
	params.dark_color[2] = p_dark_color.b;

	const RID point = materials->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RID linear = materials->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RD::Uniform hardware_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ point, p_depth }));
	const RD::Uniform input_color(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ point, p_scene_color }));
	const RID prepare_uniforms = uniform_sets->get_cache(prepare_shader, 0, hardware_depth, input_color);
	const RD::Uniform depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ linear, p_linear_depth }));
	const RD::Uniform scene(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ linear, p_opaque_color }));
	const RD::Uniform coverage(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ linear, p_snow_diffuse }));
	const RD::Uniform specular(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 3, Vector<RID>({ linear, p_snow_specular }));
	const RID uniforms = uniform_sets->get_cache(shader_rid, 0, depth, scene, coverage, specular);
	ERR_FAIL_COND(uniforms.is_null() || prepare_uniforms.is_null());

	rd->draw_command_begin_label("Snow Composite");
	// Filter linear camera depth just as the source effect does. Copy opaque color
	// at the same time so the composite can read it while writing the main buffer.
	const RD::DrawListID prepare_list = rd->draw_list_begin(p_prepare_framebuffer, RD::DRAW_DEFAULT_ALL, {}, 1.0f, 0, region);
	rd->draw_list_bind_render_pipeline(prepare_list, prepare_pipeline);
	rd->draw_list_bind_uniform_set(prepare_list, prepare_uniforms, 0);
	rd->draw_list_set_push_constant(prepare_list, &params, sizeof(params));
	rd->draw_list_draw(prepare_list, false, 1, 3);
	rd->draw_list_end();

	const RD::DrawListID draw_list = rd->draw_list_begin(p_framebuffer, RD::DRAW_DEFAULT_ALL, {}, 1.0f, 0, region);
	rd->draw_list_bind_render_pipeline(draw_list, pipeline);
	rd->draw_list_bind_uniform_set(draw_list, uniforms, 0);
	rd->draw_list_set_push_constant(draw_list, &params, sizeof(params));
	rd->draw_list_draw(draw_list, false, 1, 3);
	rd->draw_list_end();
	rd->draw_command_end_label();
}

} // namespace RendererRD
