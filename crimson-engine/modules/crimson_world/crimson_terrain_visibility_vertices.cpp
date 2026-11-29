#include "crimson_terrain.h"

#include "crimson_terrain_visibility.h"

#include "core/io/image.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"

#include <cstring>

namespace CrimsonTerrainVisibility {

Dictionary sanitize_vertices(const Dictionary &p_blocks, Vector2i p_sample_size) {
	Dictionary result;
	const Rect2i block_grid(Vector2i(), (p_sample_size + Vector2i(VERTEX_BLOCK_SIZE - 1, VERTEX_BLOCK_SIZE - 1)) / VERTEX_BLOCK_SIZE);
	for (const KeyValue<Variant, Variant> &entry : p_blocks) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_BYTE_ARRAY || !block_grid.has_point(entry.key)) {
			continue;
		}
		const PackedByteArray data = entry.value;
		if (data.size() == VERTEX_BLOCK_VALUES) {
			result[entry.key] = data;
		}
	}
	return result;
}

uint8_t sample_vertex(const Dictionary &p_vertices, Vector2i p_sample) {
	if (p_sample.x < 0 || p_sample.y < 0) {
		return 0;
	}
	const Variant *block = p_vertices.getptr(p_sample / VERTEX_BLOCK_SIZE);
	if (!block) {
		return 0;
	}
	const PackedByteArray values = *block;
	const Vector2i local = p_sample % VERTEX_BLOCK_SIZE;
	return values[local.y * VERTEX_BLOCK_SIZE + local.x];
}

PackedByteArray read_vertices(const Dictionary &p_vertices, const Rect2i &p_samples) {
	PackedByteArray data;
	ERR_FAIL_COND_V(!p_samples.has_area() || p_samples.position.x < 0 || p_samples.position.y < 0, data);
	ERR_FAIL_COND_V(data.resize_initialized(int64_t(p_samples.size.x) * p_samples.size.y) != OK, data);
	if (p_vertices.is_empty()) {
		return data;
	}
	const Vector2i first = p_samples.position / VERTEX_BLOCK_SIZE;
	const Vector2i last = (p_samples.get_end() - Vector2i(1, 1)) / VERTEX_BLOCK_SIZE;
	uint8_t *output = data.ptrw();
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i block(x, z);
			const Variant *entry = p_vertices.getptr(block);
			if (!entry) {
				continue;
			}
			const PackedByteArray values = *entry;
			const Vector2i origin = block * VERTEX_BLOCK_SIZE;
			const Rect2i clip = Rect2i(origin, Vector2i(VERTEX_BLOCK_SIZE, VERTEX_BLOCK_SIZE)).intersection(p_samples);
			const Vector2i input = clip.position - origin;
			const Vector2i dest = clip.position - p_samples.position;
			for (int row = 0; row < clip.size.y; ++row) {
				std::memcpy(output + (dest.y + row) * p_samples.size.x + dest.x,
						values.ptr() + (input.y + row) * VERTEX_BLOCK_SIZE + input.x, clip.size.x);
			}
		}
	}
	return data;
}

void write_vertices(Dictionary &r_vertices, const Rect2i &p_samples, const PackedByteArray &p_values) {
	ERR_FAIL_COND(!p_samples.has_area() || p_samples.position.x < 0 || p_samples.position.y < 0 || p_values.size() != p_samples.get_area());
	const Vector2i first = p_samples.position / VERTEX_BLOCK_SIZE;
	const Vector2i last = (p_samples.get_end() - Vector2i(1, 1)) / VERTEX_BLOCK_SIZE;
	const uint8_t *source = p_values.ptr();
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i block(x, z);
			const Vector2i origin = block * VERTEX_BLOCK_SIZE;
			const Rect2i clip = Rect2i(origin, Vector2i(VERTEX_BLOCK_SIZE, VERTEX_BLOCK_SIZE)).intersection(p_samples);
			const Vector2i input = clip.position - p_samples.position;
			const Vector2i dest = clip.position - origin;
			PackedByteArray values = r_vertices.get(block, PackedByteArray());
			if (values.is_empty()) {
				ERR_CONTINUE(values.resize_initialized(VERTEX_BLOCK_VALUES) != OK);
			}
			uint8_t *output = values.ptrw();
			for (int row = 0; row < clip.size.y; ++row) {
				std::memcpy(output + (dest.y + row) * VERTEX_BLOCK_SIZE + dest.x,
						source + (input.y + row) * p_samples.size.x + input.x, clip.size.x);
			}
			if (values.count(0) == VERTEX_BLOCK_VALUES) {
				r_vertices.erase(block);
			} else {
				r_vertices[block] = values;
			}
		}
	}
}

bool configure_material(const Ref<ShaderMaterial> &p_material, const Dictionary &p_vertices, const Rect2i &p_cells, int p_segments, int p_cell_size) {
	if (p_material.is_null()) {
		return false;
	}
	const auto clear = [&]() {
		if (bool(p_material->get_shader_parameter(SNAME("terrain_visibility_enabled")))) {
			p_material->set_shader_parameter(SNAME("terrain_visibility_enabled"), false);
			p_material->set_shader_parameter(SNAME("terrain_visibility_mask"), Variant());
		}
		return false;
	};
	if (p_vertices.is_empty() || !p_cells.has_area() || p_segments < 1 || p_cell_size < 1) {
		return clear();
	}
	const Rect2i samples(p_cells.position * p_segments, p_cells.size * p_segments + Vector2i(1, 1));
	const Vector2i first = samples.position / VERTEX_BLOCK_SIZE;
	const Vector2i last = (samples.get_end() - Vector2i(1, 1)) / VERTEX_BLOCK_SIZE;
	Rect2i active;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i block(x, z);
			if (!p_vertices.has(block)) {
				continue;
			}
			const Vector2i extent(VERTEX_BLOCK_SIZE, VERTEX_BLOCK_SIZE);
			const Rect2i covered = Rect2i(block * VERTEX_BLOCK_SIZE, extent).grow(1).intersection(samples);
			active = active.has_area() ? active.merge(covered) : covered;
		}
	}
	if (!active.has_area() || active.size.x > 16384 || active.size.y > 16384) {
		return clear();
	}
	const PackedByteArray pixels = read_vertices(p_vertices, active);
	if (pixels.is_empty() || pixels.count(0) == pixels.size()) {
		return clear();
	}
	const Ref<Image> image = Image::create_from_data(active.size.x, active.size.y, false, Image::FORMAT_L8, pixels);
	const real_t sample_scale = real_t(p_segments) / p_cell_size;
	const real_t scale_x = sample_scale / active.size.x;
	const real_t scale_y = sample_scale / active.size.y;
	p_material->set_shader_parameter(SNAME("terrain_visibility_mask"), ImageTexture::create_from_image(image));
	p_material->set_shader_parameter(SNAME("terrain_visibility_uv"), Vector4(scale_x, scale_y,
			(real_t(0.5) - active.position.x) / active.size.x, (real_t(0.5) - active.position.y) / active.size.y));
	p_material->set_shader_parameter(SNAME("terrain_visibility_enabled"), true);
	return true;
}

} // namespace CrimsonTerrainVisibility
