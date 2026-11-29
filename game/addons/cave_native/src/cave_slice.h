#pragma once

#include "cave_pick.h"

namespace cave {

// Vertex payload on generated shell surfaces. Extra vertices interpolate all of it.
struct SliceVertex {
	Vector3 position;
	Vector3 normal;
	Color color;
	Vector2 uv;
};

struct SliceInput {
	std::vector<Vector3> vertices;
	std::vector<Vector3> normals;
	std::vector<Color> colors;
	std::vector<Vector2> uvs;
	std::vector<int32_t> indices;
};

struct SliceOutput {
	std::vector<SliceVertex> extra_vertices;
	std::vector<int32_t> indices;
};

bool slice_surface(const SliceInput &input, const LocalClip &clip, SliceOutput &output,
		const std::atomic_bool &cancel);

} // namespace cave
