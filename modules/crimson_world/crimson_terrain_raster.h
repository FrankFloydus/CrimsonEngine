#pragma once

#ifdef TOOLS_ENABLED

#include "core/math/rect2i.h"
#include "core/math/vector2i.h"
#include "core/variant/variant.h"

namespace CrimsonTerrainRaster {

enum Kind { HEIGHTMAP, WEIGHTMAP };
enum Transform { ORIGINAL, EXPAND, RESAMPLE, SUBREGION, RESAMPLE_PACKED_HEIGHT };

struct Samples {
	Vector2i size;
	PackedFloat32Array values;
};

// Height values use local metres, and layer weights use [0, 1]. Z Scale is
// the source Landscape actor's Unreal scale, with 100 as the usual value.
Error load(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, Samples &r_samples, String &r_message, Vector2i p_raw_size = Vector2i());
Error save(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, const Samples &p_samples, String &r_message);
Error load_tiled(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, Samples &r_samples, String &r_message);
Error save_tiled(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, const Samples &p_samples, int p_tile_quads, const Vector<Vector2i> &p_cells, bool p_overwrite, String &r_message);

Error transform(const Samples &p_source, Vector2i p_size, Transform p_transform, Vector2i p_offset, float p_empty_value, const PackedFloat32Array &p_original, PackedFloat32Array &r_output, Rect2i p_source_bounds = Rect2i());
Error transform_import(const Samples &p_source, Vector2i p_size, Transform p_transform, Vector2i p_offset, Kind p_kind, real_t p_z_scale, const PackedFloat32Array &p_original, PackedFloat32Array &r_output);

float height_from_sample(uint16_t p_value, real_t p_z_scale);

} // namespace CrimsonTerrainRaster

#endif // TOOLS_ENABLED
