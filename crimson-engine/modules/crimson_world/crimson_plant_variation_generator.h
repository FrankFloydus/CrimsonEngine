#pragma once

#include "scene/resources/mesh.h"

class CrimsonPlantVariationGenerator {
public:
	// Effective scene material overrides may identify card surfaces whose mesh has no material.
	static Ref<ArrayMesh> generate(const Ref<Mesh> &p_source, uint64_t p_seed, float p_card_fraction, float p_height_scale, float p_spread,
			int &r_source_foliage_triangles, int &r_output_foliage_triangles, const Vector<Ref<Material>> &p_material_overrides = {});
};
