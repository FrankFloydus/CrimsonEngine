#pragma once

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

// Terrain edit caches read the registered components in the requested region.
// Edge values supply an unavailable component in packed height/weight units.
class CrimsonTerrainRegionSource {
public:
	using BorderValues = HashMap<Vector3i, uint16_t>;
	enum class ComponentSource { EDITOR_RESIDENCY, AUTHORED_COMPONENTS };

private:
	struct EdgeOwners {
		Vector2i adjacent[4] = { Vector2i(-1, -1), Vector2i(-1, -1), Vector2i(-1, -1), Vector2i(-1, -1) };
		Vector2i diagonals[4] = { Vector2i(-1, -1), Vector2i(-1, -1), Vector2i(-1, -1), Vector2i(-1, -1) };
		bool cached_edge[4] = {};
		bool secondary = false;
	};

	const CrimsonTerrain &terrain;
	const ComponentSource component_source;
	Rect2i component_range;
	Rect2i resident_extent;
	Rect2i external_corner_extent;
	Rect2i requested;
	HashMap<Vector2i, EdgeOwners> missing_components;
	Vector<Vector2i> absent_cells;

	bool has_source_component(Vector2i p_cell) const {
		return component_source == ComponentSource::AUTHORED_COMPONENTS ? terrain.has_terrain_component(p_cell) : terrain.is_editor_terrain_component_loaded(p_cell);
	}

	bool contains_resident_cell(Vector2i p_cell) const {
		return component_range.has_point(p_cell) && has_source_component(p_cell);
	}

	bool has_first_pass_values(Vector2i p_cell) const {
		const EdgeOwners *partial = missing_components.getptr(p_cell);
		return contains_resident_cell(p_cell) || (partial && !partial->secondary);
	}

	void assign_source_neighbors(bool p_secondary) {
		const Vector2i directions[] = { Vector2i(-1, 0), Vector2i(1, 0), Vector2i(0, -1), Vector2i(0, 1) };
		const Vector2i diagonals[] = { Vector2i(-1, -1), Vector2i(1, -1), Vector2i(-1, 1), Vector2i(1, 1) };
		const auto has_donor = [&](Vector2i p_cell) {
			return p_secondary ? has_first_pass_values(p_cell) : contains_resident_cell(p_cell);
		};
		const Vector2i end = component_range.get_end();
		for (int z = component_range.position.y; z < end.y; ++z) {
			for (int x = component_range.position.x; x < end.x; ++x) {
				const Vector2i cell(x, z);
				if (has_first_pass_values(cell)) {
					continue;
				}
				EdgeOwners owners;
				owners.secondary = p_secondary;
				bool available = false;
				for (int side = 0; side < 4; ++side) {
					Vector2i neighbor = cell + directions[side];
					// The scan can reuse a shared edge already filled by the west or north cell.
					if ((side == 0 || side == 2) && has_first_pass_values(neighbor)) {
						owners.adjacent[side] = neighbor;
						owners.cached_edge[side] = true;
						available = true;
					} else {
						for (; component_range.has_point(neighbor); neighbor += directions[side]) {
							if (has_donor(neighbor)) {
								owners.adjacent[side] = neighbor;
								available = true;
								break;
							}
						}
					}
					const Vector2i diagonal = cell + diagonals[side];
					const bool available_corner = p_secondary ? has_first_pass_values(diagonal) : has_source_component(diagonal);
					if (available_corner) {
						owners.diagonals[side] = diagonal;
						available = true;
						if (!component_range.has_point(diagonal)) {
							const Vector2i vertex = (cell + Vector2i(side & 1, side / 2)) * terrain.get_height_segments_per_cell();
							const Rect2i sample_rect(vertex, Vector2i(1, 1));
							external_corner_extent = external_corner_extent.has_area() ? external_corner_extent.merge(sample_rect) : sample_rect;
						}
					}
				}
				if (available) {
					missing_components.insert(cell, owners);
				}
			}
		}
	}

	int cell_order(Vector2i p_cell) const {
		const Vector2i offset = p_cell - component_range.position;
		return offset.y * component_range.size.x + offset.x;
	}

	int write_order(Vector2i p_cell, const EdgeOwners *p_owners) const {
		return cell_order(p_cell) + ((p_owners && p_owners->secondary) ? component_range.get_area() : 0);
	}

	Vector2i find_cached_writer(Vector2i p_position, int p_density, int p_before_order) const {
		const Vector2i initial = p_position / p_density;
		const int neighbors_x = p_position.x % p_density == 0 ? 2 : 1;
		const int neighbors_z = p_position.y % p_density == 0 ? 2 : 1;
		Vector2i selected(-1, -1);
		int selected_order = -1;
		for (int z = 0; z < neighbors_z; ++z) {
			for (int x = 0; x < neighbors_x; ++x) {
				const Vector2i at = initial - Vector2i(x, z);
				if (!component_range.has_point(at)) {
					continue;
				}
				const EdgeOwners *owners = missing_components.getptr(at);
				const int order = write_order(at, owners);
				if (order > selected_order && order < p_before_order && (owners || contains_resident_cell(at))) {
					selected = at;
					selected_order = order;
				}
			}
		}
		return selected;
	}

public:
	CrimsonTerrainRegionSource(const CrimsonTerrain &p_terrain, const Rect2i &p_request, ComponentSource p_component_source = ComponentSource::EDITOR_RESIDENCY) :
			terrain(p_terrain), component_source(p_component_source), requested(p_request) {
		if (!p_request.has_area()) {
			return;
		}

		const int quads = terrain.get_height_segments_per_cell();
		const Vector2i first = (p_request.position - Vector2i(1, 1)).max(Vector2i()) / quads;
		const Vector2i end = ((p_request.get_end() - Vector2i(1, 1)) / quads + Vector2i(1, 1)).min(terrain.get_cell_count());
		component_range = Rect2i(first, (end - first).max(Vector2i()));
		const Vector2i side(quads + 1, quads + 1);
		for (int z = first.y; z < end.y; ++z) {
			for (int x = first.x; x < end.x; ++x) {
				const Vector2i cell(x, z);
				if (contains_resident_cell(cell)) {
					const Rect2i extent(cell * quads, side);
					resident_extent = resident_extent.has_area() ? resident_extent.merge(extent) : extent;
				} else if (component_source == ComponentSource::AUTHORED_COMPONENTS) {
					absent_cells.push_back(cell);
				}
			}
		}
		if (resident_extent.has_area()) {
			assign_source_neighbors(false);
			assign_source_neighbors(true);
		}
	}

	Rect2i get_resident_height_extent() const { return resident_extent; }
	const Vector<Vector2i> &get_absent_cells() const { return absent_cells; }
	bool is_source_sample(Vector2i p_sample, int p_density) const {
		const Vector2i cell = p_sample / p_density;
		const int x_count = p_sample.x % p_density == 0 ? 2 : 1;
		const int z_count = p_sample.y % p_density == 0 ? 2 : 1;
		for (int z = 0; z < z_count; ++z) {
			for (int x = 0; x < x_count; ++x) {
				if (has_source_component(cell - Vector2i(x, z))) {
					return true;
				}
			}
		}
		return false;
	}

	Rect2i get_source_height_read_extent() const {
		return external_corner_extent.has_area() ? resident_extent.merge(external_corner_extent) : resident_extent;
	}

	template <typename ReadSample>
	bool sample(Vector2i p_position, int p_density, const ReadSample &p_read, BorderValues &r_borders, real_t &r_value) const {
		const Vector2i writer = find_cached_writer(p_position, p_density, component_range.get_area() * 2);
		if (writer.x < 0) {
			return false;
		}
		if (const EdgeOwners *generated = missing_components.getptr(writer)) {
			r_value = sample_missing_cell(writer, p_position, p_density, *generated, p_read, r_borders);
		} else {
			r_value = p_read(p_position);
		}
		return true;
	}

	template <typename ReadSample>
	bool generated_sample(Vector2i p_position, int p_density, const ReadSample &p_read, BorderValues &r_borders, real_t &r_value) const {
		const Vector2i writer = find_cached_writer(p_position, p_density, component_range.get_area() * 2);
		if (writer.x < 0) {
			r_value = 0;
			return true;
		}
		const EdgeOwners *generated = missing_components.getptr(writer);
		if (!generated) {
			return false;
		}
		r_value = sample_missing_cell(writer, p_position, p_density, *generated, p_read, r_borders);
		return true;
	}

	Error fill_missing_heights(const PackedFloat32Array &p_height, Vector2i p_size, PackedFloat32Array &r_height) const {
		r_height = p_height;
		if (absent_cells.is_empty()) {
			return OK;
		}
		constexpr float bias = 32768.0f;
		constexpr float units_per_metre = 128.0f;
		const int density = terrain.get_height_segments_per_cell();
		const float *input = p_height.ptr();
		const auto read_packed = [&](Vector2i p_sample) -> real_t {
			return Math::round(CLAMP(input[p_sample.y * p_size.x + p_sample.x] * units_per_metre + bias, 0.0f, 65535.0f));
		};
		float *output = r_height.ptrw();
		ERR_FAIL_NULL_V(output, ERR_OUT_OF_MEMORY);
		BorderValues cache;
		for (const Vector2i &cell : absent_cells) {
			const Rect2i extent = requested.intersection(Rect2i(cell * density, Vector2i(density + 1, density + 1)));
			const Vector2i end = extent.get_end();
			for (int y = extent.position.y; y < end.y; ++y) {
				for (int x = extent.position.x; x < end.x; ++x) {
					real_t packed = 0;
					if (generated_sample(Vector2i(x, y), density, read_packed, cache, packed)) {
						output[y * p_size.x + x] = (packed - bias) / units_per_metre;
					}
				}
			}
		}
		return OK;
	}

private:
	template <typename ReadSample>
	real_t sample_missing_cell(Vector2i cell, Vector2i p_position, int p_density, const EdgeOwners &owners,
			const ReadSample &p_read, BorderValues &r_borders) const {
		const bool border = p_position.x % p_density == 0 || p_position.y % p_density == 0;
		const Vector3i key(p_position.x, p_position.y, cell_order(cell));
		if (border) {
			if (const uint16_t *cached = r_borders.getptr(key)) {
				return *cached;
			}
		}
		const auto read_cached = [&](Vector2i p_at) -> real_t {
			const Vector2i writer = find_cached_writer(p_at, p_density, write_order(cell, &owners));
			if (writer.x < 0) {
				return 0.0;
			}
			if (const EdgeOwners *generated = missing_components.getptr(writer)) {
				return sample_missing_cell(writer, p_at, p_density, *generated, p_read, r_borders);
			}
			return p_read(p_at);
		};
		const Vector2i minimum = cell * p_density;
		const Vector2i maximum = minimum + Vector2i(p_density, p_density);
		const Vector2i corners[] = { minimum, Vector2i(maximum.x, minimum.y), Vector2i(minimum.x, maximum.y), maximum };
		Vector2i border_samples[4];
		real_t sides[4] = {};
		int distances[4] = { INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX };
		for (int side = 0; side < 4; ++side) {
			const Vector2i owner = owners.adjacent[side];
			if (owner.x < 0) {
				continue;
			}
			const int axis = side / 2;
			const int edge = (owner[axis] + int((side & 1) == 0)) * p_density;
			border_samples[side] = p_position;
			border_samples[side][axis] = edge;
			distances[side] = Math::abs(p_position[axis] - edge) + int(owners.secondary && axis == 0 && !owners.cached_edge[side]);
			sides[side] = owners.secondary || owners.cached_edge[side] ? read_cached(border_samples[side]) : p_read(border_samples[side]);
		}

		bool has_corner[4] = {};
		real_t corner_values[4] = {};
		bool any_corner = false;
		for (int corner = 0; corner < 4; ++corner) {
			const int horizontal = corner & 1;
			const int vertical = 2 + corner / 2;
			Vector2i donor = corners[corner];
			Vector2i donor_cell = owners.diagonals[corner];
			bool cached_corner = owners.secondary;
			if (donor_cell.x < 0 && !owners.secondary) {
				const int height_density = terrain.get_height_segments_per_cell();
				const Vector2i height_corner = (donor * height_density) / p_density;
				const bool west = owners.cached_edge[0] && (corner & 1) == 0;
				const bool north = owners.cached_edge[2] && corner < 2;
				if (requested.has_point(height_corner) && (west || north)) {
					donor_cell = owners.adjacent[west ? 0 : 2];
					cached_corner = true;
				} else if (distances[horizontal] != INT32_MAX) {
					donor_cell = owners.adjacent[horizontal];
					donor.x = border_samples[horizontal].x;
					cached_corner = owners.cached_edge[horizontal];
				} else if (distances[vertical] != INT32_MAX) {
					donor_cell = owners.adjacent[vertical];
					donor.y = border_samples[vertical].y;
					cached_corner = owners.cached_edge[vertical];
				}
			}
			if (donor_cell.x < 0) {
				continue;
			}
			has_corner[corner] = true;
			corner_values[corner] = cached_corner ? read_cached(donor) : p_read(donor);
			any_corner = true;
		}

		if (any_corner) {
			const Vector2 within = Vector2(p_position - minimum) / p_density;
			for (int pass = 0; pass < 2; ++pass) {
				const bool available[] = { has_corner[0], has_corner[1], has_corner[2], has_corner[3] };
				for (int corner = 0; corner < 4; ++corner) {
					if (!available[corner]) {
						continue;
					}
					const int neighbors[] = { corner ^ 1, corner ^ 2 };
					for (const int neighbor : neighbors) {
						if (!has_corner[neighbor]) {
							corner_values[neighbor] = corner_values[corner];
							has_corner[neighbor] = true;
						}
					}
				}
			}
			const int corner_begin[] = { 0, 1, 0, 2 };
			const int corner_end[] = { 2, 3, 1, 3 };
			for (int side = 0; side < 4; ++side) {
				if (distances[side] == INT32_MAX) {
					const int axis = side / 2;
					distances[side] = Math::abs(p_position[axis] - ((side & 1) == 0 ? minimum[axis] : maximum[axis]));
					sides[side] = Math::floor(Math::lerp(corner_values[corner_begin[side]], corner_values[corner_end[side]], within[1 - axis]));
				}
			}
		}

		real_t axis_values[2] = {};
		int closest[2] = { INT32_MAX, INT32_MAX };
		for (int axis = 0; axis < 2; ++axis) {
			const int a = axis * 2;
			const int b = a + 1;
			closest[axis] = MIN(distances[a], distances[b]);
			if (distances[a] == INT32_MAX || distances[b] == INT32_MAX) {
				axis_values[axis] = distances[a] < distances[b] ? sides[a] : sides[b];
			} else {
				const real_t sum = real_t(distances[a] + distances[b]);
				axis_values[axis] = sum > 0.0 ? (sides[a] * distances[b] + sides[b] * distances[a]) / sum : sides[a];
			}
		}
		real_t value = 0.0;
		if (closest[0] != INT32_MAX && closest[1] != INT32_MAX) {
			const real_t distance_sum = real_t(closest[0] + closest[1]);
			if (distance_sum > 0.0) {
				value = Math::floor((axis_values[0] * closest[1] + axis_values[1] * closest[0]) / distance_sum);
			} else {
				value = Math::floor(axis_values[0]);
				for (int corner = 0; corner < 4; ++corner) {
					if (has_corner[corner] && distances[corner & 1] == 0 && distances[2 + corner / 2] == 0) {
						value = corner_values[corner];
						break;
					}
				}
			}
		} else if (closest[0] != INT32_MAX || closest[1] != INT32_MAX) {
			value = Math::floor(closest[0] < closest[1] ? axis_values[0] : axis_values[1]);
		}
		if (border) {
			r_borders.insert(key, uint16_t(value));
		}
		return value;
	}
};

#endif // TOOLS_ENABLED
