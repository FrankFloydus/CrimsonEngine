#pragma once

#include "core/math/rect2i.h"
#include "core/variant/variant.h"

class Image;
class ShaderMaterial;

namespace CrimsonTerrainVisibility {
// Keep holes at the same world locations when the editable height grid changes.
constexpr int SEGMENTS = 64;
constexpr int MASK_BYTES = SEGMENTS * SEGMENTS / 8;
constexpr int VERTEX_BLOCK_SIZE = 64;
constexpr int VERTEX_BLOCK_VALUES = VERTEX_BLOCK_SIZE * VERTEX_BLOCK_SIZE;
constexpr uint8_t HOLE_THRESHOLD = 170;
constexpr int VERTEX_FORMAT_VERSION = 1;

bool is_region_hidden(const PackedByteArray &p_mask, const Rect2i &p_local_quads);
Dictionary sanitize_vertices(const Dictionary &p_blocks, Vector2i p_sample_size);
PackedByteArray read_vertices(const Dictionary &p_vertices, const Rect2i &p_samples);
void write_vertices(Dictionary &r_vertices, const Rect2i &p_samples, const PackedByteArray &p_values);
uint8_t sample_vertex(const Dictionary &p_vertices, Vector2i p_sample);
bool configure_material(const Ref<ShaderMaterial> &p_material, const Dictionary &p_vertices, const Rect2i &p_cells, int p_segments, int p_cell_size);
} // namespace CrimsonTerrainVisibility
