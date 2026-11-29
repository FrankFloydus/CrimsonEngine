#include "crimson_terrain_render_lod.h"

#include "crimson_terrain.h"
#include "crimson_terrain_mesh_geometry.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

namespace CrimsonTerrainRenderLOD {
namespace {

constexpr int CHANNELS = 4;
constexpr int ZERO_HEIGHT = 32768;
constexpr int MAX_HEIGHT = 65535;
constexpr double SAMPLES_PER_METRE = 128.0;

bool is_section_size(int p_quads) {
	return p_quads >= 7 && p_quads <= 255 && (p_quads & (p_quads + 1)) == 0;
}

int decode_height(const uint8_t *p_texel) {
	return (int(p_texel[0]) << 8) | int(p_texel[1]);
}

void encode_height(uint8_t *r_texel, int p_packed_height) {
	r_texel[0] = uint8_t(p_packed_height >> 8);
	r_texel[1] = uint8_t(p_packed_height & 255);
}

int interpolate_channel(int p_nw, int p_ne, int p_sw, int p_se, float p_x, float p_z) {
	const float north = Math::lerp(float(p_nw), float(p_ne), p_x);
	const float south = Math::lerp(float(p_sw), float(p_se), p_x);
	return int(Math::floor(Math::lerp(north, south, p_z) + 0.5f));
}

} // namespace

SectionLayout get_section_layout(int p_component_quads) {
	if (is_section_size(p_component_quads)) {
		return { p_component_quads, 1 };
	}
	if (p_component_quads % 2 == 0 && is_section_size(p_component_quads / 2)) {
		return { p_component_quads / 2, 2 };
	}
	return {};
}

Ref<Image> create_heightmap(SectionLayout p_layout, const PackedVector3Array &p_vertices, const PackedVector3Array &p_normals) {
	ERR_FAIL_COND_V(!p_layout.is_valid(), Ref<Image>());
	const int cell_side = p_layout.quads * p_layout.sections + 1;
	const int texture_side = p_layout.texture_side();
	ERR_FAIL_COND_V(p_vertices.size() != cell_side * cell_side || p_normals.size() != p_vertices.size(), Ref<Image>());
	PackedByteArray data;
	ERR_FAIL_COND_V(data.resize(Image::get_image_data_size(texture_side, texture_side, Image::FORMAT_RGBA8, true)) != OK, Ref<Image>());
	uint8_t *pixels = data.ptrw();
	const Vector3 *vertices = p_vertices.ptr();
	const Vector3 *normals = p_normals.ptr();
	const int base_section_side = p_layout.quads + 1;
	for (int z = 0; z < texture_side; ++z) {
		const int source_z = z - z / base_section_side;
		for (int x = 0; x < texture_side; ++x) {
			const int source_x = x - x / base_section_side;
			const int sample = source_z * cell_side + source_x;
			const double packed_height = double(vertices[sample].y) * SAMPLES_PER_METRE + ZERO_HEIGHT;
			if (packed_height < -0.5 || packed_height >= MAX_HEIGHT + 0.5) {
				// Existing float-authored terrain can lie outside the Landscape height range.
				return Ref<Image>();
			}
			uint8_t *out = pixels + (z * texture_side + x) * CHANNELS;
			encode_height(out, int(CLAMP(Math::floor(packed_height + 0.5), 0.0, double(MAX_HEIGHT))));
			out[2] = uint8_t(Math::floor(CLAMP(normals[sample].x + 1.0f, 0.0f, 2.0f) * 127.5f + 0.5f));
			out[3] = uint8_t(Math::floor(CLAMP(normals[sample].z + 1.0f, 0.0f, 2.0f) * 127.5f + 0.5f));
		}
	}

	const int levels = Image::get_image_required_mipmaps(texture_side, texture_side, Image::FORMAT_RGBA8);
	for (int level = 1; level <= levels; ++level) {
		const int previous_side = texture_side >> (level - 1);
		const int next_side = texture_side >> level;
		const int previous_section_side = base_section_side >> (level - 1);
		const int next_section_side = base_section_side >> level;
		const uint8_t *before = pixels + Image::get_image_mipmap_offset(texture_side, texture_side, Image::FORMAT_RGBA8, level - 1);
		uint8_t *next = pixels + Image::get_image_mipmap_offset(texture_side, texture_side, Image::FORMAT_RGBA8, level);
		if (next_section_side < 2) {
			// Image needs a complete mip chain. Grid rendering stops at one quad per section.
			for (int z = 0; z < next_side; ++z) {
				for (int x = 0; x < next_side; ++x) {
					const uint8_t *source = before + (2 * z * previous_side + 2 * x) * CHANNELS;
					for (int channel = 0; channel < CHANNELS; ++channel) {
						*next++ = source[channel];
					}
				}
			}
			continue;
		}
		// Resample inside each section and preserve the identical endpoints on shared edges.
		const float reference_scale = float(previous_section_side - 1) / float(next_section_side - 1);
		for (int z = 0; z < next_side; ++z) {
			const int section_z = z / next_section_side;
			const float source_z = (z % next_section_side) * reference_scale;
			const int z0 = MIN(int(source_z), previous_section_side - 1);
			const int z1 = MIN(z0 + 1, previous_section_side - 1);
			const int first_row = (section_z * previous_section_side + z0) * previous_side;
			const int second_row = (section_z * previous_section_side + z1) * previous_side;
			for (int x = 0; x < next_side; ++x) {
				const int section_x = x / next_section_side;
				const float source_x = (x % next_section_side) * reference_scale;
				const int x0 = MIN(int(source_x), previous_section_side - 1);
				const int x1 = MIN(x0 + 1, previous_section_side - 1);
				const int section_column = section_x * previous_section_side;
				const uint8_t *nw = before + (first_row + section_column + x0) * CHANNELS;
				const uint8_t *ne = before + (first_row + section_column + x1) * CHANNELS;
				const uint8_t *sw = before + (second_row + section_column + x0) * CHANNELS;
				const uint8_t *se = before + (second_row + section_column + x1) * CHANNELS;
				const float fx = source_x - x0;
				const float fz = source_z - z0;
				encode_height(next, interpolate_channel(decode_height(nw), decode_height(ne), decode_height(sw), decode_height(se), fx, fz));
				for (int channel = 2; channel < CHANNELS; ++channel) {
					next[channel] = uint8_t(interpolate_channel(nw[channel], ne[channel], sw[channel], se[channel], fx, fz));
				}
				next += CHANNELS;
			}
		}
	}
	return Image::create_from_data(texture_side, texture_side, true, Image::FORMAT_RGBA8, data);
}

namespace {

const StringName &neighbor_parameter(int p_direction) {
	static const StringName parameters[] = { SNAME("terrain_lod_west"), SNAME("terrain_lod_east"), SNAME("terrain_lod_north"), SNAME("terrain_lod_south") };
	return parameters[p_direction];
}

void set_neighbor_bounds(const Ref<ShaderMaterial> &p_material, int p_direction, Vector2i p_offset, Vector2 p_height_bounds) {
	p_material->set_shader_parameter(neighbor_parameter(p_direction), Vector4(p_offset.x, p_height_bounds.x, p_offset.y, p_height_bounds.y));
}

} // namespace

bool is_compatible_heightmap(const Ref<Image> &p_heightmap, SectionLayout p_layout) {
	return p_layout.is_valid() && p_heightmap.is_valid() && p_heightmap->get_format() == Image::FORMAT_RGBA8 &&
			p_heightmap->has_mipmaps() && p_heightmap->get_size() == Vector2i(p_layout.texture_side(), p_layout.texture_side());
}

void bind_material(const Ref<ShaderMaterial> &p_material, SectionLayout p_layout, int p_cell_size, const Ref<Texture2D> &p_heightmap,
		Vector2 p_center, const Vector4 (&p_neighbors)[4], Vector2 p_uv_offset) {
	int max_lod = 0;
	for (int side = p_layout.quads + 1; side > 2; side >>= 1) {
		++max_lod;
	}
	for (int i = 0; i < 4; ++i) {
		p_material->set_shader_parameter(neighbor_parameter(i), p_neighbors[i]);
	}
	p_material->set_shader_parameter(SNAME("terrain_lod_center"), p_center);
	p_material->set_shader_parameter(SNAME("terrain_lod_heightmap"), p_heightmap);
	p_material->set_shader_parameter(SNAME("terrain_section_layout"), Vector4(p_layout.quads, p_layout.sections, max_lod, p_cell_size));
	p_material->set_shader_parameter(SNAME("terrain_lod_uv_offset"), p_uv_offset);
}

} // namespace CrimsonTerrainRenderLOD

void CrimsonTerrain::configure_visual_lod(const Ref<ShaderMaterial> &p_material, const Ref<Mesh> &p_mesh, Vector2i p_cell) const {
	ERR_FAIL_COND(p_material.is_null());
	const CrimsonTerrainRenderLOD::SectionLayout layout = CrimsonTerrainRenderLOD::get_section_layout(height_segments_per_cell);
	Ref<Image> heightmap;
	const bool whole_landscape = !Object::cast_to<StreamingWorld>(get_parent()) && (!Engine::get_singleton()->is_editor_hint() || !show_terrain_overview);
	// Visibility currently removes authored indices. Only intact grids can collapse into a lower LOD without changing those holes.
	if (whole_landscape && height_visibility.is_empty() && p_mesh.is_valid() && layout.is_valid() &&
			int64_t(p_mesh->get_meta(SNAME("terrain_visual_lod_version"), 0)) == CrimsonTerrainRenderLOD::DATA_VERSION) {
		heightmap = p_mesh->get_meta(SNAME("terrain_visual_lod_heightmap"), Variant());
	}
	if (!CrimsonTerrainRenderLOD::is_compatible_heightmap(heightmap, layout) || !_has_height_data()) {
		p_material->set_shader_parameter(SNAME("terrain_section_layout"), Vector4());
		p_material->set_shader_parameter(SNAME("terrain_lod_heightmap"), Variant());
		return;
	}

	Ref<ImageTexture> texture = p_material->get_shader_parameter(SNAME("terrain_lod_heightmap"));
	if (texture.is_valid() && texture->get_size() == heightmap->get_size()) {
		texture->update(heightmap);
	} else {
		texture = ImageTexture::create_from_image(heightmap);
	}
	const AABB center = get_region_bounds(Rect2i(p_cell, Vector2i(1, 1)));
	const auto bounds_y = [](const AABB &p_bounds) { return Vector2(p_bounds.position.y, p_bounds.get_end().y); };
	Vector4 neighbors[4];
	for (int i = 0; i < 4; ++i) {
		const Vector2i cell = p_cell + CrimsonTerrainRenderLOD::CARDINAL_OFFSETS[i];
		Vector2 edge_y = bounds_y(center);
		Vector2i offset;
		if (has_terrain_component(cell)) {
			edge_y = bounds_y(get_region_bounds(Rect2i(cell, Vector2i(1, 1))));
			offset = CrimsonTerrainRenderLOD::CARDINAL_OFFSETS[i] * cell_size;
		}
		neighbors[i] = Vector4(offset.x, edge_y.x, offset.y, edge_y.y);
	}
	CrimsonTerrainRenderLOD::bind_material(p_material, layout, cell_size, texture, bounds_y(center), neighbors);
}

void CrimsonTerrain::_refresh_preview_visual_lod_neighbors(Vector2i p_cell, const Ref<ShaderMaterial> &p_material) const {
	const Vector4 layout = p_material->get_shader_parameter(SNAME("terrain_section_layout"));
	if (layout.x == 0.0f) {
		return;
	}
	const Vector2 height_bounds = p_material->get_shader_parameter(SNAME("terrain_lod_center"));
	for (int direction = 0; direction < 4; ++direction) {
		MeshInstance3D *const *neighbor = preview_cells.getptr(p_cell + CrimsonTerrainRenderLOD::CARDINAL_OFFSETS[direction]);
		if (!neighbor) {
			continue;
		}
		const Ref<ShaderMaterial> material = (*neighbor)->get_material_override();
		if (material.is_valid()) {
			const int opposite = direction ^ 1;
			CrimsonTerrainRenderLOD::set_neighbor_bounds(material, opposite, CrimsonTerrainRenderLOD::CARDINAL_OFFSETS[opposite] * cell_size, height_bounds);
#ifdef TOOLS_ENABLED
			_sync_landscape_visualization_geometry(*neighbor);
#endif
		}
	}
}

void CrimsonTerrain::_write_streaming_visual_lod(const Ref<Image> &p_image) const {
	using namespace CrimsonTerrainRenderLOD;
	const SectionLayout layout = get_section_layout(height_segments_per_cell);
	if (!Object::cast_to<StreamingWorld>(get_parent()) || !landscape_quad_diagonal || !height_visibility.is_empty() || !layout.is_valid()) {
		return;
	}
	const int component_count = cell_count.x * cell_count.y;
	const int side = height_segments_per_cell + 1;
	const int texels = layout.texture_side();
	const int64_t mip_bytes = Image::get_image_data_size(texels, texels, Image::FORMAT_RGBA8, true);
	if (component_count > MAX_STREAMED_COMPONENTS || int64_t(component_count) * side * side > 4 * 1024 * 1024 ||
			mip_bytes * component_count > MAX_STREAMED_MIP_BYTES) {
		return;
	}
	TypedArray<Image> heightmaps;
	TypedArray<Image> slope_masks;
	TypedArray<Image> fine_paint;
	PackedVector2Array bounds;
	PackedVector3Array vertices;
	PackedVector3Array normals;
	if (heightmaps.resize(component_count) != OK || slope_masks.resize(component_count) != OK || fine_paint.resize(component_count) != OK ||
			bounds.resize(component_count) != OK || vertices.resize(side * side) != OK || normals.resize(side * side) != OK) {
		return;
	}
	const int width = _sample_width();
	const int depth = _sample_depth();
	const float *height = heights.ptr();
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const HashSet<Vector2i> *inactive = inactive_terrain_components.is_empty() ? nullptr : &inactive_terrain_components;
	int64_t payload_bytes = 0;
	for (int cell_z = 0; cell_z < cell_count.y; ++cell_z) {
		for (int cell_x = 0; cell_x < cell_count.x; ++cell_x) {
			const Vector2i cell(cell_x, cell_z);
			if (!has_terrain_component(cell)) {
				continue;
			}
			const int slot = cell_z * cell_count.x + cell_x;
			const Vector2i start = cell * height_segments_per_cell;
			Vector3 *vertex = vertices.ptrw();
			Vector3 *normal = normals.ptrw();
			Vector2 range(height[start.y * width + start.x], height[start.y * width + start.x]);
			for (int z = start.y; z < start.y + side; ++z) {
				for (int x = start.x; x < start.x + side; ++x) {
					const float sample = height[z * width + x];
					range.x = MIN(range.x, sample);
					range.y = MAX(range.y, sample);
					*vertex++ = Vector3(0, sample, 0);
					*normal++ = CrimsonTerrainMeshGeometry::sample_normal(height, width, depth, x, z, 1, step, landscape_quad_diagonal, inactive, height_segments_per_cell);
				}
			}
			const Ref<Image> heightmap = create_heightmap(layout, vertices, normals);
			if (heightmap.is_null()) {
				return;
			}
			const Ref<Image> slope = _make_auto_slope_mask(cell);
			Ref<Image> paint = _make_fine_paint_mask(cell);
			if (paint.is_null() && has_paint_at_cell(cell)) {
				// The shared visual mesh does not carry per-cell legacy vertex colors.
				// Sample them into the same UV-space texture for both sides of the streaming handoff.
				const int paint_side = side + 2;
				PackedByteArray bytes;
				ERR_FAIL_COND(bytes.resize(paint_side * paint_side * 3) != OK);
				uint8_t *pixel = bytes.ptrw();
				const real_t scale = real_t(SEGMENTS_PER_CELL) / height_segments_per_cell;
				const Vector2i last_sample = cell_count * height_segments_per_cell;
				for (int z = -1; z <= side; ++z) {
					for (int x = -1; x <= side; ++x) {
						const Vector2i sample = (start + Vector2i(x, z)).clamp(Vector2i(), last_sample);
						const Color color = _get_coarse_paint_color(Vector2(sample) * scale);
						for (int channel = 0; channel < 3; ++channel) {
							*pixel++ = uint8_t(Math::round(CLAMP(color[channel] * (1.0f - color.a), 0.0f, 1.0f) * 255.0f));
						}
					}
				}
				paint = Image::create_from_data(paint_side, paint_side, false, Image::FORMAT_RGB8, bytes);
			}
			payload_bytes += mip_bytes;
			payload_bytes += slope.is_valid() ? slope->get_data_size() : 0;
			payload_bytes += paint.is_valid() ? paint->get_data_size() : 0;
			if (payload_bytes > MAX_STREAMED_MIP_BYTES) {
				return;
			}
			heightmaps[slot] = heightmap;
			slope_masks[slot] = slope;
			fine_paint[slot] = paint;
			bounds.set(slot, range);
		}
	}
	p_image->set_meta(SNAME("terrain_fractional_stream_mips"), heightmaps);
	p_image->set_meta(SNAME("terrain_fractional_stream_bounds"), bounds);
	p_image->set_meta(SNAME("terrain_fractional_stream_slope"), slope_masks);
	p_image->set_meta(SNAME("terrain_fractional_stream_paint"), fine_paint);
	p_image->set_meta(SNAME("terrain_fractional_stream_version"), STREAMING_DATA_VERSION);
}

void CrimsonTerrain::_refresh_visual_lod_visibility() const {
	if (Object::cast_to<StreamingWorld>(get_parent())) {
		return;
	}
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		const Ref<ShaderMaterial> material = entry.value->get_material_override();
		if (material.is_valid()) {
			configure_visual_lod(material, entry.value->get_mesh(), entry.key);
#ifdef TOOLS_ENABLED
			_sync_landscape_visualization_geometry(entry.value);
#endif
		}
	}
	for (const KeyValue<Vector2i, ObjectID> &entry : standalone_component_instances) {
		const Node3D *tile = ObjectDB::get_instance<Node3D>(entry.value);
		MeshInstance3D *surface = tile ? Object::cast_to<MeshInstance3D>(tile->get_node_or_null(NodePath("Terrain"))) : nullptr;
		if (surface && surface->get_surface_override_material_count() > 0) {
			const Ref<ShaderMaterial> material = surface->get_surface_override_material(0);
			if (material.is_valid()) {
				configure_visual_lod(material, surface->get_mesh(), entry.key);
			}
		}
	}
}
