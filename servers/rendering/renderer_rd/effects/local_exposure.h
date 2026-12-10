#pragma once

#include "servers/rendering/renderer_rd/shaders/effects/local_exposure_prepare.glsl.gen.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"

namespace RendererRD {

struct LocalExposureData {
	RID log_luminance;
	RID global_compensation;
	float highlight_contrast = 0.8f;
	float shadow_contrast = 0.8f;
	float middle_gray_bias = 0.0f;
	uint32_t uv_scale_half = 0;
};

class LocalExposure {
	enum Mode {
		REDUCE,
		BLUR,
		MODE_COUNT,
	};

	struct PushConstant {
		int32_t source_size[2];
		int32_t reduced_size[2];
		float gaussian_sigma;
		uint32_t blur_axis;
	};

	LocalExposurePrepareShaderRD shader;
	RID shader_version;
	RID pipelines[MODE_COUNT];

public:
	bool prepare(const Ref<RenderSceneBuffersRD> &p_buffers, RID p_scene_color, const Size2i &p_size, LocalExposureData &r_data);
	~LocalExposure();
};

} // namespace RendererRD
