#include "cave_surface.h"

#include <godot_cpp/classes/concave_polygon_shape3d.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace cave {
namespace {

constexpr double MIN_EDGE_SPACING = 0.00036;
constexpr double CUTAWAY_THRESHOLD = 0.11;
constexpr int EDGE_DIRECTIONS = 7;

// Corner numbering is x + 2y + 4z. All cells use the same body diagonal.
constexpr std::array<std::array<int, 4>, 6> TETRAHEDRA = {{
    {0, 1, 3, 7}, {0, 5, 1, 7}, {0, 3, 2, 7}, {0, 2, 6, 7}, {0, 4, 5, 7}, {0, 6, 4, 7},
}};
constexpr std::array<std::array<int, 2>, 6> TETRA_EDGES = {{
    {0, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 3},
}};

// Edges are listed with clockwise winding as viewed from the positive field.
constexpr std::array<std::array<int, 6>, 16> TRIANGLE_EDGES = {{
    {-1},
    {0, 1, 2, -1}, {0, 4, 3, -1}, {1, 2, 4, 1, 4, 3},
    {1, 3, 5, -1}, {0, 3, 5, 0, 5, 2}, {0, 4, 5, 0, 5, 1}, {2, 4, 5, -1},
    {2, 5, 4, -1}, {0, 1, 5, 0, 5, 4}, {0, 2, 5, 0, 5, 3}, {1, 5, 3, -1},
    {1, 3, 4, 1, 4, 2}, {0, 3, 4, -1}, {0, 2, 1, -1},
    {-1},
}};

struct Edge {
    int lower;
    int upper;
};

struct CubeCase {
    std::array<Edge, 36> edges{};
    int edge_count = 0;
};

constexpr auto build_cases() {
    std::array<CubeCase, 256> cases{};
    for (int mask = 1; mask < 255; ++mask) {
        CubeCase &cube = cases[mask];
        for (const auto &tetra : TETRAHEDRA) {
            int tetra_mask = 0;
            for (int corner = 0; corner < 4; ++corner) {
                tetra_mask |= ((mask >> tetra[corner]) & 1) << corner;
            }
            for (int edge_index : TRIANGLE_EDGES[tetra_mask]) {
                if (edge_index < 0) {
                    break;
                }
                const auto &edge = TETRA_EDGES[edge_index];
                const int a = tetra[edge[0]];
                const int b = tetra[edge[1]];
                cube.edges[cube.edge_count++] = {std::min(a, b), std::max(a, b)};
            }
        }
    }
    return cases;
}

constexpr auto CUBE_CASES = build_cases();

double crossing_margin(float step) {
    return std::min(MIN_EDGE_SPACING / step, 0.01);
}

Vector3 crossing_position(const DensityField &field, const Vector3i &from, const Vector3i &to, double fraction) {
    return field.origin + Vector3(from).lerp(Vector3(to), static_cast<godot::real_t>(fraction)) * field.step;
}

bool valid_grid(const DensityField &volume) {
    const Vector3i dims = volume.dimensions;
    return dims.x >= 2 && dims.y >= 2 && dims.z >= 2 && volume.origin.is_finite() &&
            std::isfinite(volume.step) && volume.step > 0.0f &&
            volume.values.size() <= std::numeric_limits<int>::max() &&
            size_t(dims.x) <= volume.values.size() / size_t(dims.y) / size_t(dims.z) &&
            size_t(dims.x) * dims.y * dims.z == volume.values.size() &&
            (volume.exposure.empty() || volume.exposure.size() == size_t(dims.x) * dims.z);
}

class Extractor {
public:
    Extractor(const DensityField &source, Surface &target, bool p_record_edges) :
            volume(source), mesh(target),
            width(volume.dimensions.x), height(volume.dimensions.y), depth(volume.dimensions.z),
            plane(width * height), margin(crossing_margin(volume.step)), record_edges(p_record_edges),
            corner_offsets{0, 1, width, width + 1, plane, plane + 1, plane + width, plane + width + 1},
            edge_planes{std::vector<int32_t>(size_t(plane) * EDGE_DIRECTIONS, -1),
                        std::vector<int32_t>(size_t(plane) * EDGE_DIRECTIONS, -1)} {}

    bool extract(const std::atomic_bool *cancelled) {
        for (int z = 0; z < depth - 1; ++z) {
            const int lower_plane = z * plane;
            for (int y = 0; y < height - 1; ++y) {
                if ((y & 31) == 0 && cancelled && cancelled->load(std::memory_order_relaxed)) {
                    return false;
                }
                const int row = lower_plane + y * width;
                for (int x = 0; x < width - 1; ++x) {
                    const int node = row + x;
                    unsigned int inside = 0;
                    for (unsigned int corner = 0; corner < corner_offsets.size(); ++corner) {
                        inside |= unsigned(volume.values[node + corner_offsets[corner]] > 0.0f) << corner;
                    }
                    if (inside != 0 && inside != 255) {
                        add_cell(inside, node, lower_plane, x, y, z);
                    }
                }
            }

            // Edges start on the active z layer or the next one. Keep the shared layer for the next slab.
            edge_planes[0].swap(edge_planes[1]);
            std::fill(edge_planes[1].begin(), edge_planes[1].end(), -1);
        }
        return true;
    }

private:
    const DensityField &volume;
    Surface &mesh;
    const int width;
    const int height;
    const int depth;
    const int plane;
    const double margin;
    const bool record_edges;
    const std::array<int, 8> corner_offsets;
    std::array<std::vector<int32_t>, 2> edge_planes;

    void add_cell(unsigned int mask, int node, int lower_plane, int x, int y, int z) {
        const auto &cube = CUBE_CASES[mask];
        for (int edge = 0; edge < cube.edge_count; edge += 3) {
            const int32_t a = edge_vertex(cube.edges[edge], node, lower_plane, x, y, z);
            const int32_t b = edge_vertex(cube.edges[edge + 1], node, lower_plane, x, y, z);
            const int32_t c = edge_vertex(cube.edges[edge + 2], node, lower_plane, x, y, z);
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(c);
            const double normal_y = double(mesh.normals[a].y) + mesh.normals[b].y + mesh.normals[c].y;
            if (normal_y > CUTAWAY_THRESHOLD) {
                mesh.cutaway.push_back(a);
                mesh.cutaway.push_back(b);
                mesh.cutaway.push_back(c);
            }
        }
    }

    int32_t edge_vertex(const Edge &edge, int node, int lower_plane, int x, int y, int z) {
        const int lower = node + corner_offsets[edge.lower];
        const int upper = node + corner_offsets[edge.upper];
        const int layer = edge.lower >> 2;
        const int anchor = lower - lower_plane - layer * plane;
        // All used edges between bit-coded corners increase along a nonempty subset of the axes.
        const int direction = (edge.lower ^ edge.upper) - 1;
        int32_t &index = edge_planes[layer][size_t(anchor) * EDGE_DIRECTIONS + direction];
        if (index >= 0) {
            return index;
        }

        const godot::Vector3i a(x + (edge.lower & 1), y + ((edge.lower >> 1) & 1), z + layer);
        const godot::Vector3i b(x + (edge.upper & 1), y + ((edge.upper >> 1) & 1), z + (edge.upper >> 2));
        const double fa = volume.values[lower];
        const double fb = volume.values[upper];
        // Keep near-node crossings far enough apart for thin triangles to survive collision meshing.
        const double fraction = std::clamp(fa / (fa - fb), margin, 1.0 - margin);
        auto direction_to_air = gradient(lower, a).lerp(gradient(upper, b), static_cast<godot::real_t>(fraction));
        if (direction_to_air.is_zero_approx()) {
            direction_to_air = godot::Vector3(b - a) * (fb > fa ? 1 : -1);
        }
        const Vector3 position = crossing_position(volume, a, b, fraction);
        index = static_cast<int32_t>(mesh.vertices.size());
        mesh.vertices.push_back(position);
        mesh.normals.push_back(direction_to_air.normalized());
        mesh.colors.emplace_back(floor_exposure(position), 1.0f, 1.0f, 1.0f);
        if (record_edges) {
            mesh.extraction_edges.push_back({lower, upper});
        }
        return index;
    }

    godot::Vector3 gradient(int node, const godot::Vector3i &position) const {
        return {
            derivative(node, position.x, width, 1),
            derivative(node, position.y, height, width),
            derivative(node, position.z, depth, plane),
        };
    }

    float derivative(int node, int coordinate, int extent, int stride) const {
        const auto &field = volume.values;
        if (coordinate == 0) {
            return field[node + stride] - field[node];
        }
        if (coordinate == extent - 1) {
            return field[node] - field[node - stride];
        }
        return (field[node + stride] - field[node - stride]) * 0.5f;
    }

    float floor_exposure(const godot::Vector3 &point) const {
        if (volume.exposure.empty()) {
            return 0.0f;
        }
        const double grid_x = (point.x - volume.origin.x) / volume.step;
        const double grid_z = (point.z - volume.origin.z) / volume.step;
        const int x = std::clamp(int(std::floor(grid_x)), 0, width - 2);
        const int z = std::clamp(int(std::floor(grid_z)), 0, depth - 2);
        const double offset_x = std::clamp(grid_x - x, 0.0, 1.0);
        const double offset_z = std::clamp(grid_z - z, 0.0, 1.0);
        const size_t top_row = size_t(z) * width + x;
        const size_t bottom_row = top_row + width;
        const auto &exposure = volume.exposure;
        const double top = exposure[top_row] + (exposure[top_row + 1] - exposure[top_row]) * offset_x;
        const double bottom = exposure[bottom_row] + (exposure[bottom_row + 1] - exposure[bottom_row]) * offset_x;
        return static_cast<float>(top + (bottom - top) * offset_z);
    }
};

} // namespace

Surface extract_surface(const DensityField &volume, const std::atomic_bool *cancel, bool record_edges) {
    if (!valid_grid(volume)) {
        return {};
    }

    Surface result;
    Extractor extractor(volume, result, record_edges);
    if (!extractor.extract(cancel)) {
        return {};
    }
    return result;
}

Surface extract_changed_patch(const Surface &installed, const DensityField &comparison, const std::atomic_bool *cancel) {
    const auto cancelled = [cancel](size_t index) {
        return (index & 1023) == 0 && cancel && cancel->load(std::memory_order_relaxed);
    };
    if (installed.extraction_edges.size() != installed.vertices.size() || installed.indices.empty() ||
            !valid_grid(comparison) || cancelled(0)) {
        return {};
    }

    const int width = comparison.dimensions.x;
    const int height = comparison.dimensions.y;
    const auto coordinates = [=](int index) {
        return Vector3i(index % width, index / width % height, index / (width * height));
    };
    const double margin = crossing_margin(comparison.step);
    const float tolerance = comparison.step * 1e-5f;
    const float tolerance_squared = tolerance * tolerance;
    std::vector<uint8_t> changed(installed.vertices.size());
    for (size_t i = 0; i < installed.vertices.size(); ++i) {
        if (cancelled(i)) {
            return {};
        }
        const auto [lower, upper] = installed.extraction_edges[i];
        if (lower < 0 || upper <= lower || static_cast<size_t>(upper) >= comparison.values.size()) {
            return {};
        }
        const double a = comparison.values[lower];
        const double b = comparison.values[upper];
        if ((a > 0.0) == (b > 0.0)) {
            changed[i] = 1;
            continue;
        }
        const double fraction = std::clamp(a / (a - b), margin, 1.0 - margin);
        const Vector3 alternate = crossing_position(comparison, coordinates(lower), coordinates(upper), fraction);
        changed[i] = installed.vertices[i].distance_squared_to(alternate) > tolerance_squared;
    }

    Surface patch;
    std::vector<int32_t> remapped(installed.vertices.size(), -1);
    const bool has_normals = installed.normals.size() == installed.vertices.size();
    const auto append_faces = [&](const std::vector<int32_t> &from, std::vector<int32_t> &out) {
        for (size_t i = 0; i + 2 < from.size(); i += 3) {
            if (cancelled(i)) {
                return false;
            }
            const int32_t a = from[i];
            const int32_t b = from[i + 1];
            const int32_t c = from[i + 2];
            if (!changed[a] && !changed[b] && !changed[c]) {
                continue;
            }
            for (int32_t old : {a, b, c}) {
                int32_t &index = remapped[old];
                if (index < 0) {
                    index = static_cast<int32_t>(patch.vertices.size());
                    patch.vertices.push_back(installed.vertices[old]);
                    if (has_normals) {
                        patch.normals.push_back(installed.normals[old]);
                    }
                }
                out.push_back(index);
            }
        }
        return true;
    };
    if (!append_faces(installed.indices, patch.indices) || !append_faces(installed.cutaway, patch.cutaway)) {
        return {};
    }
    return patch;
}

godot::Ref<godot::ConcavePolygonShape3D> make_collision_shape(const Surface &surface,
        const std::vector<std::vector<int32_t>> &material_groups) {
    size_t corner_count = surface.indices.size();
    if (!material_groups.empty()) {
        corner_count = 0;
        for (const auto &group : material_groups) {
            corner_count += group.size();
        }
    }
    godot::PackedVector3Array faces;
    if (corner_count == 0 || faces.resize(corner_count) != 0) {
        return {};
    }
    Vector3 *corner = faces.ptrw();
    const auto append_faces = [&](const std::vector<int32_t> &indices) {
        for (int32_t index : indices) {
            // Match the position weld used by Mesh::create_trimesh_shape.
            *corner++ = surface.vertices[index].snappedf(0.0001f);
        }
    };
    if (material_groups.empty()) {
        append_faces(surface.indices);
    } else {
        for (const auto &group : material_groups) {
            append_faces(group);
        }
    }
    godot::Ref<godot::ConcavePolygonShape3D> shape;
    shape.instantiate();
    shape->set_faces(faces);
    return shape;
}

} // namespace cave
