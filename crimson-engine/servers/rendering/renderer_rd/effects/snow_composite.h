#pragma once

#include "core/math/projection.h"
#include "servers/rendering/renderer_rd/pipeline_cache_rd.h"
#include "servers/rendering/renderer_rd/shaders/effects/snow_composite.glsl.gen.h"

namespace RendererRD {

class SnowComposite {
	SnowCompositeShaderRD shader;
	RID shader_version;
	PipelineCacheRD pipelines[4];
	bool pipelines_prepared = false;

	bool _prepare_pipelines();

	struct PushConstant {
		float inverse_depth[2][4];
		float sample_bounds[4];
		float dark_color[4];
		float inverse_size[2];
	};

public:
	SnowComposite();
	~SnowComposite();

	ShaderRD::GroupPreparation prepare_shaders();
	void render(RID p_framebuffer, RID p_prepare_framebuffer, RID p_depth, RID p_scene_color, RID p_linear_depth, RID p_opaque_color, RID p_snow_diffuse, RID p_snow_specular, const Size2i &p_size, const Rect2i &p_region, const Projection *p_projections, uint32_t p_view_count, const Color &p_dark_color);
};

} // namespace RendererRD
