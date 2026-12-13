#pragma once

#include "scene/resources/mesh.h"

class CrimsonPlantVariationGenerator {
public:
	struct CactusDeformation {
		Vector2 base_width;
		Vector2 crown_width_change;
		Vector2 crown_lean;
		Vector2 crown_height_gradient;
		real_t height_change;
		real_t inverse_height;
	};

	static CactusDeformation make_cactus_deformation(uint64_t p_seed, const AABB &p_bounds, bool p_columnar);

	// Effective scene material overrides may identify card surfaces whose mesh has no material.
	static Ref<ArrayMesh> generate(const Ref<Mesh> &p_source, uint64_t p_seed, float p_card_fraction, float p_height_scale, float p_spread,
			int &r_source_foliage_triangles, int &r_output_foliage_triangles, const Vector<Ref<Material>> &p_material_overrides, bool p_vary_canopy,
			const CactusDeformation *p_cactus = nullptr, const Transform3D &p_mesh_to_plant = Transform3D());
	static Ref<ArrayMesh> generate_cave_vines(const Dictionary &p_options, const Ref<Material> &p_root_material = {}, const Ref<Material> &p_leaf_material = {});
	static Ref<Material> create_cave_vine_root_material();
	static Ref<Material> create_cave_vine_leaf_material();
	static void clear_cave_bark_cache();
};
