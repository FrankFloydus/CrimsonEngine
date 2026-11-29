#include "crimson_terrain.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain_ground_material.h"
#include "crimson_terrain_mesh_geometry.h"
#include "crimson_terrain_visibility.h"

#include "core/io/image.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/shader.h"

#include <iterator>

namespace {
constexpr int USAGE_PALETTE_SIZE = 16;
constexpr int USAGE_TEXELS_PER_COMPONENT = USAGE_PALETTE_SIZE + 1;
constexpr uint8_t LAYER_DENSITY_COLORS[][3] = {
	{ 0, 0, 0 },
	{ 57, 166, 77 },
	{ 62, 180, 194 },
	{ 71, 115, 221 },
	{ 237, 211, 71 },
	{ 241, 159, 58 },
	{ 232, 85, 59 },
	{ 207, 71, 134 },
	{ 243, 228, 244 },
};
}

void CrimsonTerrain::set_landscape_visualization_mode(LandscapeVisualizationMode p_mode) {
	if (landscape_visualization_mode == p_mode) {
		return;
	}
	landscape_visualization_mode = p_mode;
	_refresh_landscape_visualization();
}

void CrimsonTerrain::set_landscape_debug_layer(int p_channel, const StringName &p_layer) {
	ERR_FAIL_INDEX(p_channel, 3);
	if (landscape_debug_layers[p_channel] == p_layer) {
		return;
	}
	if (!p_layer.is_empty()) {
		for (StringName &key : landscape_debug_layers) {
			if (key == p_layer) {
				key = StringName();
			}
		}
	}
	landscape_debug_layers[p_channel] = p_layer;
	if (landscape_visualization_mode == LandscapeVisualizationMode::LAYER_DEBUG) {
		_refresh_landscape_visualization();
	}
}

StringName CrimsonTerrain::get_landscape_debug_layer(int p_channel) const {
	ERR_FAIL_INDEX_V(p_channel, 3, StringName());
	return landscape_debug_layers[p_channel];
}

void CrimsonTerrain::set_landscape_contribution_target(const StringName &p_layer, bool p_visibility) {
	const int64_t edit_layer = height_edit_layers.get_selected_layer();
	if (p_layer == landscape_contribution_target && p_visibility == landscape_contribution_visibility && edit_layer == landscape_contribution_layer) {
		return;
	}
	landscape_contribution_target = p_layer;
	landscape_contribution_layer = edit_layer;
	landscape_contribution_visibility = p_visibility;
	if (landscape_visualization_mode == LandscapeVisualizationMode::LAYER_CONTRIBUTION) {
		_refresh_landscape_visualization();
	}
}

void CrimsonTerrain::_refresh_landscape_visualization(const Rect2i &p_components) {
	const bool partial = p_components.has_area();
	const Vector2i component_size(1, 1);
	for (const KeyValue<Vector2i, MeshInstance3D *> &cell : preview_cells) {
		if (!partial || p_components.has_point(cell.key)) {
			_apply_landscape_visualization(cell.value, Rect2i(cell.key, component_size), height_segments_per_cell);
		}
	}
	const Vector2i patch_size(OVERVIEW_PATCH_CELLS, OVERVIEW_PATCH_CELLS);
	const int overview_samples = CrimsonTerrainMeshGeometry::coarse_quad_count(height_segments_per_cell);
	for (const KeyValue<Vector2i, MeshInstance3D *> &patch : overview_patches) {
		const Vector2i start = patch.key * OVERVIEW_PATCH_CELLS;
		const Rect2i area(start, (start + patch_size).min(cell_count) - start);
		if (!partial || p_components.intersects(area)) {
			_apply_landscape_visualization(patch.value, area, overview_samples);
		}
	}
}

void CrimsonTerrain::_refresh_landscape_contribution_height(int64_t p_layer, const Rect2i &p_height_samples) {
	if (landscape_visualization_mode != LandscapeVisualizationMode::LAYER_CONTRIBUTION ||
			!landscape_contribution_target.is_empty() || landscape_contribution_visibility ||
			p_layer != height_edit_layers.get_selected_layer()) {
		return;
	}
	if (!p_height_samples.has_area()) {
		_refresh_landscape_visualization();
		return;
	}
	const Vector2i border(1, 1);
	const Vector2i limit = cell_count - border;
	const Vector2i first = ((p_height_samples.position - border).max(Vector2i()) / height_segments_per_cell).min(limit);
	const Vector2i last = ((p_height_samples.get_end() - border) / height_segments_per_cell).min(limit);
	_refresh_landscape_visualization(Rect2i(first, last - first + border));
}

Ref<Image> CrimsonTerrain::_make_landscape_visualization_image(const Rect2i &p_area, int p_samples) const {
	const bool density = landscape_visualization_mode == LandscapeVisualizationMode::LAYER_DENSITY;
	const Vector2i size = density ? p_area.size : p_area.size * p_samples + Vector2i(1, 1);
	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize(size.x * size.y * 3) != OK, Ref<Image>());
	uint8_t *pixel = pixels.ptrw();
	if (density) {
		const PackedStringArray targets = get_paint_target_keys();
		for (int y = 0; y < size.y; ++y) {
			for (int x = 0; x < size.x; ++x) {
				const Vector2i cell = p_area.position + Vector2i(x, y);
				int count = int(has_height_visibility_at_cell(cell));
				for (const String &target : targets) {
					count += int(_paint_component_has_target(StringName(target), cell, true));
				}
				const uint8_t *color = LAYER_DENSITY_COLORS[MIN(count, int(std::size(LAYER_DENSITY_COLORS)) - 1)];
				for (int channel = 0; channel < 3; ++channel) {
					*pixel++ = color[channel];
				}
			}
		}
	} else {
		bool reads_base = false;
		for (const StringName &target : landscape_debug_layers) {
			reads_base |= target == SNAME("base");
		}
		PackedByteArray has_base;
		if (reads_base) {
			ERR_FAIL_COND_V(has_base.resize(p_area.get_area()) != OK, Ref<Image>());
			uint8_t *allocated = has_base.ptrw();
			for (int y = 0; y < p_area.size.y; ++y) {
				for (int x = 0; x < p_area.size.x; ++x) {
					*allocated++ = _paint_component_has_target(SNAME("base"), p_area.position + Vector2i(x, y), true);
				}
			}
		}
		for (int y = 0; y < size.y; ++y) {
			for (int x = 0; x < size.x; ++x) {
				const Vector2 at = Vector2(p_area.position) + Vector2(x, y) / p_samples;
				for (const StringName &target : landscape_debug_layers) {
					bool allocated = !target.is_empty();
					if (target == SNAME("base")) {
						const Vector2i cell = (Vector2i(x, y) / p_samples).min(p_area.size - Vector2i(1, 1));
						allocated = has_base[cell.y * p_area.size.x + cell.x] != 0;
					}
					const real_t weight = allocated ? _sample_paint_target(target, at) : 0.0f;
					*pixel++ = uint8_t(Math::round(CLAMP(weight, 0.0f, 1.0f) * 255.0f));
				}
			}
		}
	}
	return Image::create_from_data(size.x, size.y, false, Image::FORMAT_RGB8, pixels);
}

Ref<Image> CrimsonTerrain::_make_landscape_layer_usage_image(const Rect2i &p_area) const {
	const Vector2i size(p_area.size.x * USAGE_TEXELS_PER_COMPONENT, p_area.size.y);
	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize_initialized(size.x * size.y * 3) != OK, Ref<Image>());
	uint8_t *data = pixels.ptrw();
	const PackedStringArray targets = get_paint_target_keys();
	PackedByteArray colors;
	for (const String &target : targets) {
		const Vector<uint8_t> hash = target.sha1_buffer();
		for (int channel = 0; channel < 3; ++channel) {
			colors.push_back(hash[channel]);
		}
	}
	for (int y = 0; y < p_area.size.y; ++y) {
		for (int x = 0; x < p_area.size.x; ++x) {
			const Vector2i cell = p_area.position + Vector2i(x, y);
			uint8_t *const row = data + (y * size.x + x * USAGE_TEXELS_PER_COMPONENT) * 3;
			int count = 0;
			const auto push_color = [&](uint8_t p_red, uint8_t p_green, uint8_t p_blue) {
				if (count < USAGE_PALETTE_SIZE) {
					uint8_t *stripe = row + (count + 1) * 3;
					stripe[0] = p_red;
					stripe[1] = p_green;
					stripe[2] = p_blue;
				}
				count++;
			};
			for (int i = 0; i < targets.size(); ++i) {
				if (_paint_component_has_target(StringName(targets[i]), cell, true)) {
					push_color(colors[i * 3], colors[i * 3 + 1], colors[i * 3 + 2]);
				}
			}
			if (has_height_visibility_at_cell(cell)) {
				push_color(255, 255, 255);
			}
			row[0] = MIN(count, 255);
		}
	}
	return Image::create_from_data(size.x, size.y, false, Image::FORMAT_RGB8, pixels);
}

Ref<Image> CrimsonTerrain::_make_landscape_contribution_image(const Rect2i &p_area, int p_samples) const {
	const Vector2i size = p_area.size * p_samples + Vector2i(1, 1);
	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize_initialized(size.x * size.y) != OK, Ref<Image>());
	const int64_t layer = height_edit_layers.get_selected_layer();
	if (layer == 0) {
		return Image::create_from_data(size.x, size.y, false, Image::FORMAT_R8, pixels);
	}
	const Vector2i first = p_area.position * height_segments_per_cell;
	const int height_width = p_area.size.x * height_segments_per_cell + 1;
	const bool paint = !landscape_contribution_target.is_empty() && !landscape_contribution_visibility;
	const Dictionary authored_visibility = landscape_contribution_visibility ? Dictionary(visibility_edit_vertices.get(layer, Dictionary())) : Dictionary();
	const Dictionary script_visibility = landscape_contribution_visibility ? Dictionary(visibility_script_deltas.get(layer, Dictionary())) : Dictionary();
	const bool reads_base = paint && landscape_contribution_target == SNAME("base");
	PackedByteArray has_base;
	if (reads_base) {
		ERR_FAIL_COND_V(has_base.resize(p_area.get_area()) != OK, Ref<Image>());
		uint8_t *allocated = has_base.ptrw();
		for (int y = 0; y < p_area.size.y; ++y) {
			for (int x = 0; x < p_area.size.x; ++x) {
				*allocated++ = _paint_component_has_target(SNAME("base"), p_area.position + Vector2i(x, y));
			}
		}
	}
	uint8_t *pixel = pixels.ptrw();
	for (int y = 0; y < size.y; ++y) {
		const int source_y = Math::round(real_t(y) * height_segments_per_cell / p_samples);
		PackedFloat32Array row;
		if (!paint && !landscape_contribution_visibility) {
			row = height_edit_layers.read_layer(layer, Rect2i(first + Vector2i(0, source_y), Vector2i(height_width, 1)));
		}
		for (int x = 0; x < size.x; ++x) {
			const int source_x = Math::round(real_t(x) * height_segments_per_cell / p_samples);
			if (landscape_contribution_visibility) {
				using namespace CrimsonTerrainVisibility;
				const Vector2i at = first + Vector2i(source_x, source_y);
				int64_t mask = sample_vertex(authored_visibility, at);
				if (layer == paint_edit_layer_base) {
					mask += sample_vertex(visibility_base_vertices, at);
				}
				const Variant *script = script_visibility.getptr(at / VERTEX_BLOCK_SIZE);
				if (script) {
					const Vector2i local = at % VERTEX_BLOCK_SIZE;
					mask += PackedInt32Array(*script)[local.y * VERTEX_BLOCK_SIZE + local.x];
				}
				*pixel++ = CLAMP(mask, int64_t(0), int64_t(255));
			} else if (paint) {
				bool allocated = true;
				if (reads_base) {
					const Vector2i cell = (Vector2i(x, y) / p_samples).min(p_area.size - Vector2i(1, 1));
					allocated = has_base[cell.y * p_area.size.x + cell.x] != 0;
				}
				const Vector2 at = Vector2(p_area.position) + Vector2(x, y) / p_samples;
				const real_t weight = allocated ? _sample_active_paint_edit_layer(landscape_contribution_target, at) : 0.0f;
				*pixel++ = uint8_t(Math::round(CLAMP(weight, 0.0f, 1.0f) * 255.0f));
			} else {
				const float delta = row.is_empty() ? 0.0f : row[source_x];
				const float encoded = CLAMP(Math::abs(Math::round(delta * 128.0f)) * (2.0f / 65535.0f), 0.0f, 1.0f);
				*pixel++ = uint8_t(Math::pow(encoded, 0.25f) * 255.0f);
			}
		}
	}
	return Image::create_from_data(size.x, size.y, false, Image::FORMAT_R8, pixels);
}

void CrimsonTerrain::_apply_landscape_visualization(MeshInstance3D *p_node, const Rect2i &p_area, int p_samples) {
	const StringName diagnostic_meta = SNAME("_crimson_landscape_diagnostic_overlay");
	const StringName previous_meta = SNAME("_crimson_landscape_diagnostic_previous_overlay");
	const bool had_overlay = p_node->has_meta(diagnostic_meta);
	if (landscape_visualization_mode == LandscapeVisualizationMode::SURFACE || p_node->get_mesh().is_null()) {
		if (had_overlay) {
			const Ref<Material> previous = p_node->has_meta(previous_meta) ? Ref<Material>(p_node->get_meta(previous_meta)) : Ref<Material>();
			p_node->set_material_overlay(previous);
			p_node->remove_meta(diagnostic_meta);
			p_node->remove_meta(previous_meta);
		}
		return;
	}
	const bool wireframe = landscape_visualization_mode == LandscapeVisualizationMode::WIREFRAME;
	Ref<Shader> &shader = wireframe ? landscape_wire_visualization_shader : landscape_color_visualization_shader;
	if (shader.is_null()) {
		shader = create_crimson_terrain_visualization_shader(wireframe);
	}
	Ref<ShaderMaterial> overlay;
	if (had_overlay) {
		overlay = p_node->get_material_overlay();
	}
	if (overlay.is_null()) {
		p_node->set_meta(previous_meta, p_node->get_material_overlay());
		p_node->set_meta(diagnostic_meta, true);
		overlay.instantiate();
	}
	if (overlay->get_shader() != shader) {
		overlay->set_shader(shader);
	}
	const bool lod = landscape_visualization_mode == LandscapeVisualizationMode::LOD;
	const bool usage = landscape_visualization_mode == LandscapeVisualizationMode::LAYER_USAGE;
	const bool contribution = landscape_visualization_mode == LandscapeVisualizationMode::LAYER_CONTRIBUTION;
	if (!wireframe && !lod) {
		Ref<Image> image;
		if (usage) {
			image = _make_landscape_layer_usage_image(p_area);
		} else if (contribution) {
			image = _make_landscape_contribution_image(p_area, p_samples);
		} else {
			image = _make_landscape_visualization_image(p_area, p_samples);
		}
		ERR_FAIL_COND(image.is_null());
		const bool density = landscape_visualization_mode == LandscapeVisualizationMode::LAYER_DENSITY;
		const Vector2 size = Vector2(image->get_size());
		const Vector2 scale = usage || density
				? Vector2(1.0, 1.0) / Vector2(p_area.size * cell_size)
				: Vector2(1.0, 1.0) / size * (real_t(p_samples) / cell_size);
		Vector2 offset = -Vector2(p_area.position * cell_size) * scale;
		if (!usage && !density) {
			offset += Vector2(0.5, 0.5) / size;
		}
		Ref<ImageTexture> texture = overlay->get_shader_parameter(SNAME("landscape_diagnostic_map"));
		if (texture.is_valid() && texture->get_size() == image->get_size() && texture->get_format() == image->get_format()) {
			texture->update(image);
		} else {
			texture = ImageTexture::create_from_image(image);
			overlay->set_shader_parameter(SNAME("landscape_diagnostic_map"), texture);
		}
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_uv"), Vector4(scale.x, scale.y, offset.x, offset.y));
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_density"), density);
	}
	if (!wireframe) {
		const float coarse_lod = Math::round(Math::log2(float(height_segments_per_cell + 1) / (p_samples + 1)));
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_lod"), lod);
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_base_lod"), coarse_lod);
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_usage"), usage);
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_usage_area"), Vector4(p_area.position.x, p_area.position.y, p_area.size.x, p_area.size.y));
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_component_vertices"), height_segments_per_cell + 1);
		overlay->set_shader_parameter(SNAME("landscape_diagnostic_contribution"), contribution);
	}
	p_node->set_material_overlay(overlay);
	_sync_landscape_visualization_geometry(p_node);
}

void CrimsonTerrain::_sync_landscape_visualization_geometry(MeshInstance3D *p_node) const {
	if (!p_node->has_meta(SNAME("_crimson_landscape_diagnostic_overlay"))) {
		return;
	}
	const Ref<ShaderMaterial> overlay = p_node->get_material_overlay();
	const Ref<ShaderMaterial> surface = p_node->get_active_material(0);
	if (overlay.is_null() || surface.is_null()) {
		return;
	}
	const StringName parameters[] = {
		SNAME("terrain_lod_heightmap"), SNAME("terrain_section_layout"), SNAME("terrain_lod_center"),
		SNAME("terrain_lod_west"), SNAME("terrain_lod_east"), SNAME("terrain_lod_north"), SNAME("terrain_lod_south"),
		SNAME("terrain_lod_uv_offset"), SNAME("terrain_visibility_enabled"), SNAME("terrain_visibility_mask"),
		SNAME("terrain_visibility_uv"),
	};
	for (const StringName &parameter : parameters) {
		overlay->set_shader_parameter(parameter, surface->get_shader_parameter(parameter));
	}
}

#endif
