#pragma once

#ifdef TOOLS_ENABLED

#include "crimson_terrain_raster.h"

class CrimsonTerrain;
class Image;

namespace CrimsonTerrainMapIO {

bool is_height_map(const Variant &p_target);
bool is_visibility_map(const Variant &p_target);
Vector2i terrain_map_size(const CrimsonTerrain &p_terrain);
Error read_terrain_weight_map(const CrimsonTerrain &p_terrain, const StringName &p_target, bool p_raw, CrimsonTerrainRaster::Samples &r_samples);
Error read_terrain_visibility_map(const CrimsonTerrain &p_terrain, bool p_raw, CrimsonTerrainRaster::Samples &r_samples);
Ref<Image> pack_weight_image(Vector2i p_size, const PackedFloat32Array &p_values);
Error build_terrain_visibility_import(const CrimsonTerrain &p_terrain, const Ref<Image> &p_image, Dictionary &r_vertices, Dictionary &r_legacy);
Vector<Vector2i> terrain_transfer_components(const CrimsonTerrain &p_terrain, bool p_loaded_only);
Error crop_to_terrain_components(const CrimsonTerrainRaster::Samples &p_source, const Vector<Vector2i> &p_components, int p_quads, CrimsonTerrainRaster::Samples &r_crop);
PackedFloat32Array keep_unloaded_terrain_samples(const CrimsonTerrainRaster::Samples &p_previous, const PackedFloat32Array &p_imported, const Vector<Vector2i> &p_components, int p_quads);

} // namespace CrimsonTerrainMapIO

#endif // TOOLS_ENABLED
