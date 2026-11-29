#pragma once

#include "core/io/image.h"
#include "core/math/vector2i.h"

class ShaderMaterial;
class Texture2D;

namespace CrimsonTerrainRenderLOD {

inline constexpr int DATA_VERSION = 1;
inline constexpr int STREAMING_DATA_VERSION = 1;
// The terrain collection is loaded whole. Restrict the added artifact to 64 MiB and 1024 render instances.
inline constexpr int64_t MAX_STREAMED_MIP_BYTES = 64 * 1024 * 1024;
inline constexpr int MAX_STREAMED_COMPONENTS = 1024;
inline const Vector2i CARDINAL_OFFSETS[] = { Vector2i(-1, 0), Vector2i(1, 0), Vector2i(0, -1), Vector2i(0, 1) };

struct SectionLayout {
	int quads = 0;
	int sections = 0;

	bool is_valid() const { return quads > 0; }
	int texture_side() const { return sections * (quads + 1); }
};

SectionLayout get_section_layout(int p_component_quads);
Ref<Image> create_heightmap(SectionLayout p_layout, const PackedVector3Array &p_vertices, const PackedVector3Array &p_normals);
bool is_compatible_heightmap(const Ref<Image> &p_heightmap, SectionLayout p_layout);
void bind_material(const Ref<ShaderMaterial> &p_material, SectionLayout p_layout, int p_cell_size, const Ref<Texture2D> &p_heightmap,
		Vector2 p_center, const Vector4 (&p_neighbors)[4], Vector2 p_uv_offset = Vector2());

} // namespace CrimsonTerrainRenderLOD
