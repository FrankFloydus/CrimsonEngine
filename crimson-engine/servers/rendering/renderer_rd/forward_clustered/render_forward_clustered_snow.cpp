#include "render_forward_clustered.h"

#include "core/templates/hash_set.h"
#include "servers/rendering/renderer_rd/effects/snow_composite.h"
#include "servers/rendering/renderer_rd/framebuffer_cache_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/light_storage.h"
#include "servers/rendering/rendering_server_default.h"

using namespace RendererSceneRenderImplementation;

bool RenderForwardClustered::_prepare_snow_shaders(SceneShaderForwardClustered::ShaderGroup p_group, uint32_t p_color_pass_flags, bool p_using_motion_pass) {
	thread_local HashSet<RID> versions;
	versions.clear();
	if (snow_composite == nullptr) {
		snow_composite = memnew(RendererRD::SnowComposite);
	}
	const ShaderRD::GroupPreparation composite = snow_composite->prepare_shaders();
	bool ready = composite == ShaderRD::GroupPreparation::READY;
	bool compiling = composite == ShaderRD::GroupPreparation::COMPILING;

	const SceneShaderForwardClustered::ShaderData *debug_shader = nullptr;
#ifdef DEBUG_ENABLED
	switch (get_debug_draw_mode()) {
		case RSE::VIEWPORT_DEBUG_DRAW_LIGHTING:
			debug_shader = scene_shader.default_material_shader_ptr;
			break;
		case RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW:
			debug_shader = scene_shader.overdraw_material_shader_ptr;
			break;
		case RSE::VIEWPORT_DEBUG_DRAW_PSSM_SPLITS:
			debug_shader = scene_shader.debug_shadow_splits_material_shader_ptr;
			break;
		default:
			break;
	}
#endif

	// Dry surfaces also use the snow framebuffer and write zero coverage where they occlude snow.
	for (RenderListType list : { RENDER_LIST_OPAQUE, RENDER_LIST_MOTION }) {
		const uint32_t pass_flags = list == RENDER_LIST_OPAQUE && p_using_motion_pass ? p_color_pass_flags & ~uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS) : p_color_pass_flags;
		for (const GeometryInstanceSurfaceDataCache *surface : render_list[list].elements) {
			if (surface->owner->instance_count == 0 || !surface->surface || (surface->color_pass_inclusion_mask && !(pass_flags & surface->color_pass_inclusion_mask))) {
				continue;
			}
			const RID version = (debug_shader ? debug_shader : surface->shader)->version;
			if (versions.has(version)) {
				continue;
			}
			versions.insert(version);
			const ShaderRD::GroupPreparation preparation = scene_shader.shader.version_prepare_group(version, p_group);
			ready &= preparation == ShaderRD::GroupPreparation::READY;
			compiling |= preparation == ShaderRD::GroupPreparation::COMPILING;
		}
	}

	if (compiling) {
		RenderingServerDefault::redraw_request();
	}
	return ready;
}

void RenderForwardClustered::_process_crimson_snow(const Ref<RenderSceneBuffersRD> &p_render_buffers, const RenderDataRD *p_render_data, RID p_color_framebuffer) {
	const uint32_t view_count = p_render_buffers->get_view_count();
	const Size2i size = p_render_buffers->get_internal_size();
	const RID depth = p_render_buffers->get_depth_texture();
	const RID snow_diffuse = p_render_buffers->get_texture(RB_SCOPE_CRIMSON_SNOW, RB_TEX_SNOW_DIFFUSE);
	const RID snow_specular = p_render_buffers->get_texture(RB_SCOPE_CRIMSON_SNOW, RB_TEX_SNOW_SPECULAR);

	const RID scene_color = p_render_buffers->get_internal_texture();
	const uint32_t usage = RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT;
	const RID opaque_color = p_render_buffers->create_texture(RB_SCOPE_CRIMSON_SNOW, SNAME("opaque_color"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, usage);
	const RID linear_depth = p_render_buffers->create_texture(RB_SCOPE_CRIMSON_SNOW, SNAME("linear_depth"), RD::DATA_FORMAT_R32G32_SFLOAT, usage);
	const RID prepare_framebuffer = FramebufferCacheRD::get_singleton()->get_cache_multiview(view_count, opaque_color, linear_depth);

	if (snow_composite == nullptr) {
		snow_composite = memnew(RendererRD::SnowComposite);
	}
	Color dark_color(0.0f, 0.0f, 0.08f);
	RendererRD::LightStorage *light_storage = RendererRD::LightStorage::get_singleton();
	for (uint64_t index = 0; index < p_render_data->lights->size(); index++) {
		const RID light = light_storage->light_instance_get_base_light((*p_render_data->lights)[index]);
		if (light.is_valid() && light_storage->light_get_type(light) == RSE::LIGHT_DIRECTIONAL && light_storage->light_directional_get_sky_mode(light) != RSE::LIGHT_DIRECTIONAL_SKY_MODE_SKY_ONLY) {
			// The stock effect takes the sun's diffuse color before multiplying by its intensity.
			dark_color = light_storage->light_get_color(light).srgb_to_linear();
			break;
		}
	}
	const RenderSceneDataRD *scene = p_render_data->scene_data;
	snow_composite->render(p_color_framebuffer, prepare_framebuffer, depth, scene_color, linear_depth, opaque_color, snow_diffuse, snow_specular, size, p_render_data->render_region, view_count > 1 ? scene->view_projection : &scene->cam_projection, view_count, dark_color);
}
