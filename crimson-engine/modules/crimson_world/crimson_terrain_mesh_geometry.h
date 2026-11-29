#pragma once

#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/templates/hash_set.h"

namespace CrimsonTerrainMeshGeometry {

inline int coarse_quad_count(int p_fine_segments) {
	return p_fine_segments >= 8 ? 8 : 4;
}

// Each LOD uses a subset of authored vertices, even when the source has an
// odd quad count. Rounding in shared grid space keeps component edges exact.
inline int map_coarse_sample(int p_coarse_sample, int p_fine_segments, int p_coarse_segments) {
	return (p_coarse_sample * p_fine_segments + p_coarse_segments / 2) / p_coarse_segments;
}

inline int find_coarse_quad(real_t p_fine_sample, int p_fine_segments, int p_coarse_segments) {
	int quad = int(Math::floor(p_fine_sample * p_coarse_segments / p_fine_segments));
	if (map_coarse_sample(quad, p_fine_segments, p_coarse_segments) > p_fine_sample) {
		return quad - 1;
	}
	return quad + int(map_coarse_sample(quad + 1, p_fine_segments, p_coarse_segments) <= p_fine_sample);
}

inline Vector3 normal_from_height_deltas(real_t p_x, real_t p_z, real_t p_spacing) {
	if (p_x == 0 && p_z == 0) {
		return Vector3(0, 1, 0);
	}
	return Vector3(-p_x, p_spacing, -p_z).normalized();
}

template <typename Sample, typename Coordinate>
Vector3 coarse_sample_normal(Vector2i p_at, Vector2i p_grid_size, real_t p_step, const Sample &p_sample, const Coordinate &p_coordinate,
		bool p_landscape_diagonal, const HashSet<Vector2i> *p_inactive_components, int p_coarse_segments) {
	if (!p_landscape_diagonal && !p_inactive_components) {
		const Vector2i low = (p_at - Vector2i(1, 1)).max(Vector2i());
		const Vector2i high = (p_at + Vector2i(1, 1)).min(p_grid_size - Vector2i(1, 1));
		const real_t dx = (p_sample(high.x, p_at.y) - p_sample(low.x, p_at.y)) / (p_step * (p_coordinate(high.x) - p_coordinate(low.x)));
		const real_t dz = (p_sample(p_at.x, high.y) - p_sample(p_at.x, low.y)) / (p_step * (p_coordinate(high.y) - p_coordinate(low.y)));
		return normal_from_height_deltas(dx, dz, 1.0);
	}
	Vector3 sum;
	for (int z = -1; z <= 0; ++z) {
		const int row = p_at.y + z;
		if (row < 0 || row + 1 >= p_grid_size.y) {
			continue;
		}
		for (int x = -1; x <= 0; ++x) {
			const int column = p_at.x + x;
			if (column < 0 || column + 1 >= p_grid_size.x ||
					(p_inactive_components && p_inactive_components->has(Vector2i(column, row) / p_coarse_segments))) {
				continue;
			}
			const real_t width = (p_coordinate(column + 1) - p_coordinate(column)) * p_step;
			const real_t depth = (p_coordinate(row + 1) - p_coordinate(row)) * p_step;
			const real_t nw = p_sample(column, row);
			const real_t ne = p_sample(column + 1, row);
			const real_t sw = p_sample(column, row + 1);
			const real_t se = p_sample(column + 1, row + 1);
			if (p_landscape_diagonal ? x <= z : (x == 0 || z == 0)) {
				const real_t z_delta = p_landscape_diagonal ? se - ne : sw - nw;
				sum += normal_from_height_deltas((ne - nw) / width, z_delta / depth, 1.0);
			}
			if (p_landscape_diagonal ? z <= x : (x == -1 || z == -1)) {
				const real_t z_delta = p_landscape_diagonal ? sw - nw : se - ne;
				sum += normal_from_height_deltas((se - sw) / width, z_delta / depth, 1.0);
			}
		}
	}
	return sum == Vector3() ? Vector3(0, 1, 0) : sum.normalized();
}

// Each corner receives the unit normals of the triangles meeting at that corner.
// Sample the shared global grid so two adjacent components agree at the border.
inline Vector3 sample_normal(const float *p_heights, int p_width, int p_depth, int p_x, int p_z,
		int p_stride, real_t p_spacing, bool p_landscape_diagonal,
		const HashSet<Vector2i> *p_inactive_components = nullptr, int p_component_segments = 0) {
	if (!p_landscape_diagonal && !p_inactive_components) {
		const int left = MAX(0, p_x - p_stride);
		const int right = MIN(p_width - 1, p_x + p_stride);
		const int front = MAX(0, p_z - p_stride);
		const int back = MIN(p_depth - 1, p_z + p_stride);
		const real_t x_delta = (p_heights[p_z * p_width + right] - p_heights[p_z * p_width + left]) * p_stride / (right - left);
		const real_t z_delta = (p_heights[back * p_width + p_x] - p_heights[front * p_width + p_x]) * p_stride / (back - front);
		return normal_from_height_deltas(x_delta, z_delta, p_spacing);
	}

	Vector3 sum;
	for (int z = -1; z <= 0; ++z) {
		const int row = p_z + z * p_stride;
		if (row < 0 || row + p_stride >= p_depth) {
			continue;
		}
		for (int x = -1; x <= 0; ++x) {
			const int column = p_x + x * p_stride;
			if (column < 0 || column + p_stride >= p_width) {
				continue;
			}
			if (p_inactive_components && p_inactive_components->has(Vector2i(column, row) / p_component_segments)) {
				continue;
			}
			const float *first = p_heights + row * p_width + column;
			const float *second = first + p_stride * p_width;
			if (p_landscape_diagonal ? x <= z : (x == 0 || z == 0)) {
				const real_t z_delta = p_landscape_diagonal ? second[p_stride] - first[p_stride] : second[0] - first[0];
				sum += normal_from_height_deltas(first[p_stride] - first[0], z_delta, p_spacing);
			}
			if (p_landscape_diagonal ? z <= x : (x == -1 || z == -1)) {
				const real_t z_delta = p_landscape_diagonal ? second[0] - first[0] : second[p_stride] - first[p_stride];
				sum += normal_from_height_deltas(second[p_stride] - second[0], z_delta, p_spacing);
			}
		}
	}
	return sum == Vector3() ? Vector3(0, 1, 0) : sum.normalized();
}

inline void quad_slopes(const float *p_heights, int p_width, bool p_landscape_diagonal, Vector2 &r_first, Vector2 &r_second) {
	const real_t nw = p_heights[0];
	const real_t ne = p_heights[1];
	const real_t sw = p_heights[p_width];
	const real_t se = p_heights[p_width + 1];
	r_first = Vector2(ne - nw, p_landscape_diagonal ? se - ne : sw - nw);
	r_second = Vector2(se - sw, p_landscape_diagonal ? sw - nw : se - ne);
}

inline void write_quad(int32_t *&r_indices, int p_nw, int p_ne, int p_sw, int p_se, bool p_landscape_diagonal) {
	*r_indices++ = p_nw;
	*r_indices++ = p_ne;
	*r_indices++ = p_landscape_diagonal ? p_se : p_sw;
	*r_indices++ = p_landscape_diagonal ? p_nw : p_ne;
	*r_indices++ = p_se;
	*r_indices++ = p_sw;
}

} // namespace CrimsonTerrainMeshGeometry
