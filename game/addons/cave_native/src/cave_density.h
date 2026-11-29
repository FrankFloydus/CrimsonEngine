#pragma once

#include "cave_data.h"

namespace cave {
struct SectionFrame {
	// X points right, Y up, and -Z points forward along the sampled passage.
	// Distances are in metres from the unedited profile's floor reference.
	Transform3D transform;
	float left = 0.0f;
	float right = 0.0f;
	float ceiling = 0.0f;
	float floor = 0.0f;
};

bool section_frame(const BuildInput &input, const std::string &passage_id, const Vector3 &position, SectionFrame &frame);
// Cave-local floor offsets in sampled path order. Empty when no station is affected.
std::vector<float> section_floor_offsets(const BuildInput &input, const Passage &passage);
DensityField sample_density(const BuildInput &input);
DensityField sample_density_on_grid(const BuildInput &input, const Vector3 &origin, const Vector3i &dimensions);
int material_at(const BuildInput &input, const Vector3 &center);
std::vector<int> surface_materials(const BuildInput &input, const Surface &surface, const std::vector<int32_t> &indices);
} // namespace cave
