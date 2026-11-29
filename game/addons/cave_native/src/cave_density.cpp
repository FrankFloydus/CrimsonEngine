#include "cave_density.h"

#include "FastNoiseLite.h"
#include <godot_cpp/variant/basis.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>

namespace cave {
namespace {

using godot::Basis;
using Noise = fastnoiselite::FastNoiseLite;

constexpr float PI = 3.14159265358979323846f;
constexpr float TAU = 2.0f * PI;
constexpr float WALK_HALF_WIDTH = 0.73f;
constexpr float WALK_HEIGHT = 2.20f;
constexpr float SOCKET_TRANSITION = 1.65f;
constexpr float MIN_PLANE_STEP_SQUARED = 1e-12f;
const Vector3 UP(0, 1, 0);
constexpr const char *FIELD_LIMIT_MESSAGE =
        "The cave bounds are too large for this test. Bring points closer or narrow the passages.";

float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

float smoothstep(float low, float high, float value) {
    const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float square(float value) {
    return value * value;
}

float soft_min(float a, float b, float blend) {
    const float transition = std::max(blend - std::abs(a - b), 0.0f);
    return std::min(a, b) - transition * transition / (4.0f * blend);
}

float intersection_distance(float a, float b) {
    const float outer_a = std::max(a, 0.0f);
    const float outer_b = std::max(b, 0.0f);
    return std::sqrt(outer_a * outer_a + outer_b * outer_b) + std::min(std::max(a, b), 0.0f);
}

Vector2 ground_plane(const Vector3 &point) {
    return Vector2(point.x, point.z);
}

float min_component(const Vector3 &v) {
    return std::min({v.x, v.y, v.z});
}

Vector3 rotated_extent(const Basis &basis, const Vector3 &extent) {
    return basis.get_column(0).abs() * extent.x +
            basis.get_column(1).abs() * extent.y +
            basis.get_column(2).abs() * extent.z;
}

struct Bounds {
    Vector3 low;
    Vector3 high;

    explicit Bounds(const Vector3 &point) : low(point), high(point) {}
    Bounds(const Vector3 &center, const Vector3 &extent) : low(center - extent), high(center + extent) {}

    void include(const Vector3 &point) {
        low = low.min(point);
        high = high.max(point);
    }

    void merge(const Bounds &other) {
        low = low.min(other.low);
        high = high.max(other.high);
    }

    bool contains_column(const Vector2 &point) const {
        return point.x >= low.x && point.x <= high.x && point.y >= low.z && point.y <= high.z;
    }

    bool contains_height(float y) const {
        return y >= low.y && y <= high.y;
    }

    bool contains(const Vector3 &point) const {
        return contains_column(ground_plane(point)) && contains_height(point.y);
    }
};

// Godot's RandomPCG/PCG32 sampling, kept local to the worker.
class Random {
    uint64_t state = 0;
    static constexpr uint64_t increment = (1442695040888963407ULL << 1) | 1;
public:
    explicit Random(uint64_t seed) {
        next();
        state += seed;
        next();
    }

    uint32_t next() {
        const uint64_t previous = state;
        state = previous * 6364136223846793005ULL + increment;
        const uint32_t shifted = static_cast<uint32_t>(((previous >> 18) ^ previous) >> 27);
        const uint32_t rotate = static_cast<uint32_t>(previous >> 59);
        return (shifted >> rotate) | (shifted << ((0u - rotate) & 31));
    }

    float unit() {
        uint32_t exponent = next();
        if (exponent == 0) {
            return 0.0f;
        }
        int leading_zeros = 0;
        while ((exponent & 0x80000000u) == 0) {
            ++leading_zeros;
            exponent <<= 1;
        }
        return std::ldexp(static_cast<float>(next() | 0x80000001u), -32 - leading_zeros);
    }

    float range(float low, float high) {
        return low + (high - low) * unit();
    }
};

Noise make_noise(int32_t seed, bool fractal) {
    Noise noise(seed);
    noise.SetNoiseType(Noise::NoiseType_OpenSimplex2S);
    noise.SetFrequency(1.0f);
    noise.SetFractalType(fractal ? Noise::FractalType_FBm : Noise::FractalType_None);
    noise.SetFractalOctaves(2);
    noise.SetFractalLacunarity(2.0f);
    noise.SetFractalGain(0.5f);
    return noise;
}

uint32_t murmur(uint32_t value, uint32_t hash) {
    value *= 0xcc9e2d51u;
    value = (value << 15) | (value >> 17);
    value *= 0x1b873593u;
    hash ^= value;
    hash = (hash << 13) | (hash >> 19);
    return hash * 5u + 0xe6546b64u;
}

uint32_t cell_hash(int x, int z) {
    // Match hash(Vector2i) used for the authored GDScript floor.
    uint32_t hash = murmur(static_cast<uint32_t>(x), 0x07f07c65u);
    hash = murmur(static_cast<uint32_t>(z), hash);
    hash ^= hash >> 16;
    hash *= 0x85ebca6bu;
    hash ^= hash >> 13;
    hash *= 0xc2b2ae35u;
    hash ^= hash >> 16;
    return hash;
}

class FloorSampler {
    struct Patch {
        Vector2 center;
        Vector2 axis;
        Vector2 inverse_axes;
        float extent_squared = 0;
        float lane_height = 0;
        float shoulder_height = 0;
    };

    uint64_t seed;
    const Noise &noise;
    std::unordered_map<uint64_t, Patch> patches;

    const Patch &patch_at(int x, int z) {
        const uint64_t key = (uint64_t(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(z);
        const auto [entry, inserted] = patches.try_emplace(key);
        Patch &patch = entry->second;
        if (!inserted) {
            return patch;
        }

        Random random(seed ^ cell_hash(x, z) ^ 0x0673f1569d2e71b7ULL);
        const float shift_x = random.range(0.04f, 0.96f);
        const float shift_z = random.range(0.04f, 0.96f);
        patch.center = (Vector2(x, z) + Vector2(shift_x, shift_z)) * 1.32f;
        const float cluster = noise.GetNoise(patch.center.x * 0.37f - 15.3f, patch.center.y * 0.34f + 40.1f);
        const float frequency = smoothstep(-0.54f, 0.49f, cluster);
        if (random.unit() > lerp(0.13f, 0.85f, frequency)) {
            return patch;
        }

        const float angle = random.unit() * TAU;
        patch.axis = Vector2(std::cos(angle), std::sin(angle));
        const float major = random.range(0.55f, 0.99f);
        const float minor = major * random.range(0.68f, 0.97f);
        patch.inverse_axes = Vector2(1.0f / square(major), 1.0f / square(minor));
        patch.extent_squared = square(major);
        patch.shoulder_height = random.range(0.14f, 0.31f);
        if (random.unit() < 0.57f) {
            patch.lane_height = std::min(random.range(0.052f, 0.13f), minor * 0.18f);
        }
        return patch;
    }

public:
    FloorSampler(uint64_t p_seed, const Noise &p_noise) : seed(p_seed), noise(p_noise) {}

    Vector2 sample(const Vector2 &point, float distance) {
        const float shoulder = smoothstep(0.75f, 1.80f, std::abs(distance));
        const float broad = noise.GetNoise(point.x * 0.43f - 32.4f, point.y * 0.49f + 18.6f);
        const float ledge = noise.GetNoise(point.x * 0.49f + point.y * 0.22f + 56.1f,
                point.y * 0.62f - point.x * 0.18f - 7.3f);
        const float grain = noise.GetNoise(point.x * 1.24f + 11.7f, point.y * 1.35f + 28.2f);
        const float plate = smoothstep(-0.11f, 0.48f, broad * 0.58f + ledge * 0.42f);
        const float height = 0.034f * broad + 0.054f * plate + 0.014f * grain +
                shoulder * (0.056f + 0.034f * plate);
        float exposure = std::max(0.83f * plate, shoulder * 0.22f);
        float relief = 0.0f;
        const int cell_x = static_cast<int>(std::floor(point.x / 1.32f));
        const int cell_z = static_cast<int>(std::floor(point.y / 1.32f));
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const Patch &patch = patch_at(cell_x + dx, cell_z + dz);
                const float patch_height = lerp(patch.lane_height, patch.shoulder_height, shoulder);
                if (patch_height <= 0.0f) {
                    continue;
                }
                const Vector2 delta = point - patch.center;
                if (delta.length_squared() >= patch.extent_squared) {
                    continue;
                }
                const float radius_squared = square(delta.dot(patch.axis)) * patch.inverse_axes.x +
                        square(delta.cross(patch.axis)) * patch.inverse_axes.y;
                if (radius_squared >= 1.0f) {
                    continue;
                }
                const float profile = (1.0f - smoothstep(0.10f, 1.0f, radius_squared)) * (1.0f - 0.14f * radius_squared);
                relief = std::max(relief, profile * patch_height);
                const float visibility = lerp(std::min(patch.lane_height / 0.055f, 1.0f), 1.0f, shoulder);
                exposure = std::max(exposure, smoothstep(0.20f, 0.73f, profile) * visibility);
            }
        }
        return Vector2(height + relief, exposure);
    }
};


bool workshop_shape(int shape) {
    return shape >= WORKSHOP_SPHERE && shape <= WORKSHOP_CYLINDER;
}

struct WorkshopProfile {
    Vector2 scale{1.0f, 1.0f};
    Vector2 center;
};

WorkshopProfile workshop_control(const RockEdit &edit, size_t index) {
    const Vector3 &point = edit.workshop_sections[index];
    const Vector2 center = index < edit.workshop_centers.size() ? edit.workshop_centers[index] : Vector2();
    return {Vector2(std::max(point.y, 0.001f), std::max(point.z, 0.001f)), center};
}

WorkshopProfile workshop_profile(const RockEdit &edit, float station) {
    const auto &sections = edit.workshop_sections;
    if (sections.empty()) {
        return {};
    }
    const auto after = std::upper_bound(sections.begin(), sections.end(), station,
            [](float height, const Vector3 &point) { return height < point.x; });
    const size_t index = static_cast<size_t>(after - sections.begin());
    if (index == 0 || after == sections.end()) {
        return workshop_control(edit, index == 0 ? 0 : index - 1);
    }
    const float span = after->x - (after - 1)->x;
    const float amount = span > 0.0f ? (station - (after - 1)->x) / span : 1.0f;
    const WorkshopProfile first = workshop_control(edit, index - 1);
    const WorkshopProfile last = workshop_control(edit, index);
    return {first.scale.lerp(last.scale, amount), first.center.lerp(last.center, amount)};
}

class SculptVolume {
    const RockEdit &edit;
    Vector3 radius;
    Basis local_from_cave;
    Vector3 local_lean;
    float distance_scale;
    float crown_height = 0.0f;
    Vector3 boulder_positive;
    Vector3 boulder_negative;
    bool moulded_boulder = false;

    void set_workshop_bounds(const Basis &rotation) {
        Vector2 minimum_scale(1.0f, 1.0f);
        Vector2 maximum_scale = minimum_scale;
        Vector2 offset;
        for (size_t i = 0; i < edit.workshop_sections.size(); ++i) {
            const WorkshopProfile control = workshop_control(edit, i);
            minimum_scale = minimum_scale.min(control.scale);
            maximum_scale = maximum_scale.max(control.scale);
            offset = offset.max(control.center.abs());
        }
        const Vector3 max_radius(radius.x * maximum_scale.x, radius.y, radius.z * maximum_scale.y);
        const float min_horizontal = std::min(radius.x * minimum_scale.x, radius.z * minimum_scale.y);
        const float horizontal_padding = edit.shape == WORKSHOP_BOX ? 1.0f :
                1.0f + edit.blend / std::min(min_horizontal, radius.y);
        const float vertical_padding = edit.shape == WORKSHOP_SPHERE ? radius.y * horizontal_padding :
                radius.y + edit.blend;
        const float box_padding = edit.shape == WORKSHOP_BOX ? edit.blend : 0.0f;
        const Vector3 extent(max_radius.x * horizontal_padding + radius.x * offset.x + box_padding,
                vertical_padding, max_radius.z * horizontal_padding + radius.z * offset.y + box_padding);
        bounds = Bounds(edit.position, rotated_extent(rotation, extent));
    }

    float workshop_distance(const Vector3 &local) const {
        const float normalized_height = local.y / radius.y;
        const WorkshopProfile profile = workshop_profile(edit, normalized_height * 0.5f + 0.5f);
        const Vector2 horizontal_radius = Vector2(radius.x, radius.z) * profile.scale;
        const Vector2 horizontal = Vector2(local.x, local.z) - Vector2(radius.x, radius.z) * profile.center;
        if (edit.shape == WORKSHOP_BOX) {
            const Vector3 edge(std::abs(horizontal.x) - horizontal_radius.x, std::abs(local.y) - radius.y,
                    std::abs(horizontal.y) - horizontal_radius.y);
            return edge.max(Vector3()).length() + std::min(std::max({edge.x, edge.y, edge.z}), 0.0f);
        }
        const Vector2 normalized = horizontal / horizontal_radius;
        const float radial_scale = std::min(horizontal_radius.x, horizontal_radius.y);
        if (edit.shape == WORKSHOP_SPHERE) {
            return (Vector3(normalized.x, normalized_height, normalized.y).length() - 1.0f) *
                    std::min(radial_scale, radius.y);
        }
        const float radial = (normalized.length() - 1.0f) * radial_scale;
        return intersection_distance(radial, std::abs(local.y) - radius.y);
    }

    float pillar_radius(float height) const {
        if (edit.profile.empty()) {
            return lerp(edit.waist, 1.0f, smoothstep(0.22f, 0.94f, std::abs(height)));
        }
        const float station = height * 0.5f + 0.5f;
        const auto it = std::upper_bound(edit.profile.begin(), edit.profile.end(), station,
                [](float value, const Vector2 &control) { return value < control.x; });
        if (it == edit.profile.begin()) {
            return it->y;
        }
        if (it == edit.profile.end()) {
            return edit.profile.back().y;
        }
        const Vector2 previous = *(it - 1);
        const float span = it->x - previous.x;
        return span > 0.0f ? lerp(previous.y, it->y, (station - previous.x) / span) : it->y;
    }

    Vector3 boulder_extent(float band) const {
        const float widest = std::max(1.0f, 0.94f + 0.06f * edit.roughness);
        return radius * (widest + band / distance_scale);
    }

    Bounds moulded_boulder_bounds(float band) const {
        const Vector3 extent = boulder_extent(band);
        const Vector3 low = -extent * boulder_negative;
        const Vector3 high = extent * boulder_positive;
        const Basis rotation = local_from_cave.transposed();
        return Bounds(edit.position + rotation.xform((low + high) * 0.5f),
                rotated_extent(rotation, (high - low) * 0.5f));
    }

public:
    Bounds bounds;

    explicit SculptVolume(const RockEdit &p_edit) :
            edit(p_edit), radius(p_edit.size * 0.5f), distance_scale(min_component(radius)),
            bounds(p_edit.position) {
        Vector3 extent = radius * (1.0f + edit.blend / distance_scale);
        if (edit.shape == ELLIPSOID && !edit.use_orientation) {
            bounds = Bounds(edit.position, extent);
            return;
        }

        const Basis rotation = edit.use_orientation ? edit.local_from_cave.transposed() : Basis(UP, edit.yaw);
        local_from_cave = rotation.transposed();
        if (workshop_shape(edit.shape)) {
            set_workshop_bounds(rotation);
            return;
        }
        Vector3 lean_extent;
        if (edit.shape == PILLAR) {
            const Vector3 displacement(edit.lean.x, 0.0f, edit.lean.y);
            // Native brush handles use local lean. Legacy graph brushes retain cave-space lean.
            local_lean = edit.use_orientation ? displacement : local_from_cave.xform(displacement);
            lean_extent = (edit.use_orientation ? rotation.xform(displacement) : displacement).abs() * 0.5f;
            distance_scale = std::min(radius.x, radius.z);
            float widest = std::max(1.0f, edit.waist);
            for (const Vector2 &control : edit.profile) {
                widest = std::max(widest, control.y);
            }
            const float radial_extent = widest + edit.blend / distance_scale;
            extent = Vector3(radius.x * radial_extent, radius.y + edit.blend, radius.z * radial_extent);
        } else if (edit.shape == BOULDER) {
            const Vector3 unit(1, 1, 1);
            boulder_positive = edit.boulder_positive.is_finite()
                    ? edit.boulder_positive.clampf(MIN_BOULDER_SIDE_SCALE, MAX_BOULDER_SIDE_SCALE) : unit;
            boulder_negative = edit.boulder_negative.is_finite()
                    ? edit.boulder_negative.clampf(MIN_BOULDER_SIDE_SCALE, MAX_BOULDER_SIDE_SCALE) : unit;
            moulded_boulder = boulder_positive != unit || boulder_negative != unit;
            if (moulded_boulder) {
                bounds = moulded_boulder_bounds(edit.blend);
                return;
            }
            extent = boulder_extent(edit.blend);
        } else if (edit.shape == DOORWAY) {
            const float default_rise = std::min(radius.x, radius.y);
            crown_height = edit.arch_rise > 0.0f ? std::min(edit.arch_rise, 2.0f * radius.y) : default_rise;
            if (edit.doorway_form == SQUARE) {
                extent = radius + Vector3(edit.blend, edit.blend, edit.blend);
            } else if (edit.doorway_form == ROUND) {
                distance_scale = std::min(radius.x, radius.y);
                const float radial_extent = 1.0f + edit.blend / distance_scale;
                extent = Vector3(radius.x * radial_extent, radius.y * radial_extent, radius.z + edit.blend);
            } else {
                distance_scale = std::min(radius.x, crown_height);
                const float radial_growth = edit.blend / distance_scale;
                extent = Vector3(radius.x * (1.0f + radial_growth),
                        radius.y + std::max(edit.blend, crown_height * radial_growth), radius.z + edit.blend);
            }
        }
        bounds = Bounds(edit.position, rotated_extent(rotation, extent) + lean_extent);
    }

    Bounds material_bounds(float tolerance) const {
        if (moulded_boulder) {
            return moulded_boulder_bounds(edit.blend + tolerance);
        }
        const Vector3 padding(tolerance, tolerance, tolerance);
        Bounds result = bounds;
        result.low -= padding;
        result.high += padding;
        return result;
    }

    float distance(const Vector3 &point) const {
        const Vector3 offset = point - edit.position;
        if (edit.shape == ELLIPSOID) {
            const Vector3 local = edit.use_orientation ? local_from_cave.xform(offset) : offset;
            return ((local / radius).length() - 1.0f) * distance_scale;
        }
        const Vector3 local = local_from_cave.xform(offset);
        if (workshop_shape(edit.shape)) {
            return workshop_distance(local);
        }
        if (edit.shape == PILLAR) {
            const float height = std::clamp(local.y / radius.y, -1.0f, 1.0f);
            const Vector3 shifted = local - local_lean * (height * 0.5f);
            const Vector2 horizontal(shifted.x / radius.x, shifted.z / radius.z);
            const float angle = horizontal.angle();
            const float waves = 0.035f * std::sin(3.0f * angle + 2.2f * height) +
                    0.025f * std::cos(5.0f * angle - 1.45f * height);
            const float ribs = std::max(0.2f, 1.0f + edit.roughness * (waves - 0.06f));
            const float radial = (horizontal.length() - pillar_radius(height) * ribs) * distance_scale;
            return intersection_distance(radial, std::abs(local.y) - radius.y);
        }
        if (edit.shape == BOULDER) {
            Vector3 boulder_local = local;
            if (moulded_boulder) {
                boulder_local.x /= local.x >= 0.0f ? boulder_positive.x : boulder_negative.x;
                boulder_local.y /= local.y >= 0.0f ? boulder_positive.y : boulder_negative.y;
                boulder_local.z /= local.z >= 0.0f ? boulder_positive.z : boulder_negative.z;
            }
            Vector3 normalized = boulder_local / radius;
            if (normalized.y < 0.0f) {
                normalized.y *= 0.84f;
            }
            const Vector3 direction = normalized.normalized();
            const float grain = 0.04f * std::sin(direction.dot(Vector3(4.2f, 2.9f, 3.1f))) +
                    0.02f * std::cos(direction.dot(Vector3(-2.0f, 5.3f, 2.1f)));
            const float surface = 0.94f + edit.roughness * grain;
            const Vector3 magnitude = normalized.abs();
            const float face = std::max({magnitude.x, magnitude.y, magnitude.z});
            const float rounded = lerp(normalized.length(), face, 0.28f);
            return intersection_distance((rounded - surface) * distance_scale, -boulder_local.y - radius.y);
        }

        if (edit.doorway_form == SQUARE) {
            const Vector3 edge = local.abs() - radius;
            return edge.max(Vector3()).length() + std::min(std::max({edge.x, edge.y, edge.z}), 0.0f);
        }

        const float top = edit.doorway_form == ROUND ? local.y / radius.y :
                std::max(local.y - (radius.y - crown_height), 0.0f) / crown_height;
        const float crown = (Vector2(local.x / radius.x, top).length() - 1.0f) * distance_scale;
        const float outline = edit.doorway_form == ROUND ? crown : intersection_distance(crown, -local.y - radius.y);
        return intersection_distance(outline, std::abs(local.z) - radius.z);
    }

    float apply(float air, const Vector3 &point) const {
        const float rock = distance(point);
        if (edit.operation == ADD_ROCK) {
            return edit.blend > 0.0f ? soft_min(air, rock, edit.blend) : std::min(air, rock);
        }
        return edit.blend > 0.0f ? -soft_min(-air, rock, edit.blend) : std::max(air, -rock);
    }
};

struct MaterialVolume {
    SculptVolume sculpt;
    float tolerance;
    Bounds bounds;
    int slot;

    MaterialVolume(const RockEdit &edit, float step) :
            sculpt(edit), tolerance(std::max(step * 2.0f, edit.blend)),
            bounds(sculpt.material_bounds(tolerance)), slot(edit.material_slot) {}

    bool wins(const Vector3 &center, float &nearest) const {
        if (!bounds.contains(center)) {
            return false;
        }
        const float distance = std::abs(sculpt.distance(center));
        if (!(distance <= tolerance && distance < nearest)) {
            return false;
        }
        nearest = distance;
        return true;
    }
};

struct Section {
    float offset;
    float floor;
    float progress;
    float cap;
};

bool supports_section_edit(const Passage &passage) {
    return passage.mode == TUNNEL || passage.mode == CHAMBER;
}

struct PathProjection {
    size_t segment;
    float fraction;
    Vector3 point;
    Vector3 forward;
};

std::optional<PathProjection> project_to_path(const std::vector<Vector3> &path, const Vector3 &position) {
    std::optional<PathProjection> projection;
    float nearest = std::numeric_limits<float>::infinity();
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const Vector3 delta = path[i + 1] - path[i];
        const Vector2 flat = ground_plane(delta);
        if (flat.length_squared() <= MIN_PLANE_STEP_SQUARED) {
            continue;
        }
        const float fraction = std::clamp((position - path[i]).dot(delta) / delta.length_squared(), 0.0f, 1.0f);
        const Vector3 point = path[i] + delta * fraction;
        const float distance = point.distance_squared_to(position);
        if (distance < nearest) {
            nearest = distance;
            projection = PathProjection{i, fraction, point, Vector3(delta.x, 0.0f, delta.z).normalized()};
        }
    }
    return projection;
}

struct SectionOffsets {
    float left = 0.0f, right = 0.0f, floor = 0.0f, ceiling = 0.0f;
};

struct Corridor {
    struct Segment {
        Vector2 start;
        Vector2 delta;
        float inverse_square;
        float inverse_length;
    };
    struct Modifier {
        SectionOffsets offsets;
        float begin, end, fade;
    };

    const Passage &source;
    size_t index;
    bool workshop;
    std::vector<Segment> segments;
    Bounds bounds;
    Vector2 start_socket;
    Vector2 end_socket;
    Vector2 start_direction;
    Vector2 end_direction;
    Vector2 maximum_profile = Vector2(1, 1);
    float length = 0.0f;
    std::vector<float> stations;
    std::vector<Modifier> modifiers;
    std::optional<Bounds> modified_bounds;

    Corridor(const Passage &passage, size_t p_index, bool p_workshop = false) :
            source(passage), index(p_index), workshop(p_workshop), bounds(passage.path.front()) {
        if (workshop && source.profiles.size() != source.path.size()) {
            maximum_profile = Vector2(4.0f, 3.2f);
        } else {
            for (const Vector2 &profile : source.profiles) {
                maximum_profile = maximum_profile.max(profile);
            }
        }
        for (const Vector3 &point : source.path) {
            bounds.include(point);
        }
        const float margin = horizontal_margin();
        bounds.low -= Vector3(margin, 0, margin);
        bounds.high += Vector3(margin, 0, margin);
        segments.reserve(source.path.size() - 1);
        for (size_t i = 0; i + 1 < source.path.size(); ++i) {
            const Vector2 start = ground_plane(source.path[i]);
            const Vector2 delta = ground_plane(source.path[i + 1]) - start;
            const float squared = delta.length_squared();
            const float inverse = squared > MIN_PLANE_STEP_SQUARED ? 1.0f / squared : 0.0f;
            const float inverse_length = std::sqrt(inverse);
            segments.push_back({start, delta, inverse, inverse_length});
            if (inverse > 0.0f) {
                end_direction = delta.normalized();
                if (start_direction == Vector2()) {
                    start_direction = end_direction;
                }
            }
            length += delta.length();
        }
    }

    bool stairs() const { return source.mode == STAIRS; }

    float horizontal_margin() const {
        if (workshop) {
            return maximum_profile.x * 0.5f * source.width_scale + 1.6f;
        }
        return std::max({4.9f, 3.8f * source.width_scale * maximum_profile.x + 1.5f,
                source.stair_width * 0.5f + 2.3f});
    }

    float vertical_margin() const {
        if (workshop) {
            return std::max(4.5f, maximum_profile.y * source.ceiling_scale + 0.8f);
        }
        return 4.95f * source.ceiling_scale * maximum_profile.y + 0.65f;
    }

    void prepare_section_edits(const std::vector<SectionEdit> &edits, float step) {
        if (!supports_section_edit(source) || source.id.empty()) {
            return;
        }
        SectionOffsets expansion;
        for (const SectionEdit &edit : edits) {
            if (edit.passage_id != source.id || !edit.position.is_finite() || !std::isfinite(edit.length) ||
                    !std::isfinite(edit.fade) || !std::isfinite(edit.left_wall_offset) ||
                    !std::isfinite(edit.right_wall_offset) || !std::isfinite(edit.floor_offset) ||
                    !std::isfinite(edit.ceiling_offset) || (edit.left_wall_offset == 0.0f &&
                    edit.right_wall_offset == 0.0f && edit.floor_offset == 0.0f && edit.ceiling_offset == 0.0f)) {
                continue;
            }
            const auto projection = project_to_path(source.path, edit.position);
            if (!projection) {
                continue;
            }
            if (stations.empty()) {
                stations.reserve(source.path.size());
                stations.push_back(0.0f);
                for (size_t i = 1; i < source.path.size(); ++i) {
                    stations.push_back(stations.back() + source.path[i].distance_to(source.path[i - 1]));
                }
            }
            const size_t i = projection->segment;
            const float center = lerp(stations[i], stations[i + 1], projection->fraction);
            const float half_span = std::max(edit.length, 0.0f) * 0.5f;
            // Keep the transition continuous at the current voxel resolution.
            const float fade = std::max(edit.fade, step);
            const SectionOffsets offsets{edit.left_wall_offset, edit.right_wall_offset, edit.floor_offset, edit.ceiling_offset};
            modifiers.push_back({offsets, center - half_span, center + half_span, fade});

            const auto first = std::lower_bound(stations.begin(), stations.end(), center - half_span - fade);
            const auto last = std::lower_bound(stations.begin(), stations.end(), center + half_span + fade);
            const size_t start_index = first == stations.begin() ? 0 : static_cast<size_t>(first - stations.begin() - 1);
            const size_t end_index = std::min(static_cast<size_t>(last - stations.begin()), stations.size() - 1);
            if (!modified_bounds) {
                modified_bounds.emplace(source.path[start_index]);
            }
            for (size_t index = start_index; index <= end_index; ++index) {
                modified_bounds->include(source.path[index]);
            }
            expansion.left += std::max(offsets.left, 0.0f);
            expansion.right += std::max(offsets.right, 0.0f);
            expansion.floor += std::max(-offsets.floor, 0.0f);
            expansion.ceiling += std::max({offsets.ceiling, offsets.floor, 0.0f});
        }
        if (modified_bounds) {
            const float margin = horizontal_margin() + std::max(expansion.left, expansion.right);
            modified_bounds->low -= Vector3(margin, 1.30f + expansion.floor, margin);
            modified_bounds->high += Vector3(margin, vertical_margin() + expansion.ceiling, margin);
            bounds.merge(*modified_bounds);
        }
    }

    SectionOffsets section_offsets(float progress) const {
        SectionOffsets result;
        if (modifiers.empty()) {
            return result;
        }
        const size_t last = stations.size() - 1;
        const float along = std::clamp(progress, 0.0f, 1.0f) * static_cast<float>(last);
        const size_t first = static_cast<size_t>(along);
        const float station = lerp(stations[first], stations[std::min(first + 1, last)], along - first);
        for (const Modifier &modifier : modifiers) {
            const float distance = std::max({modifier.begin - station, station - modifier.end, 0.0f});
            if (distance >= modifier.fade) {
                continue;
            }
            const float weight = 1.0f - smoothstep(0.0f, modifier.fade, distance);
            result.left += modifier.offsets.left * weight;
            result.right += modifier.offsets.right * weight;
            result.floor += modifier.offsets.floor * weight;
            result.ceiling += modifier.offsets.ceiling * weight;
        }
        return result;
    }

    Vector2 point_profile(float progress) const {
        if (source.profiles.size() != source.path.size() || stairs()) {
            return workshop ? Vector2(4.0f, 3.2f) : Vector2(1, 1);
        }
        const size_t last = source.profiles.size() - 1;
        const float along = std::clamp(progress, 0.0f, 1.0f) * static_cast<float>(last);
        const size_t first = static_cast<size_t>(along);
        return source.profiles[first].lerp(source.profiles[std::min(first + 1, last)], along - first);
    }

    Section section(const Vector2 &point) const {
        float nearest = std::numeric_limits<float>::infinity();
        size_t index_near = 0;
        float progress_near = 0.0f;
        Vector2 offset_near;
        for (size_t i = 0; i < segments.size(); ++i) {
            const Segment &segment = segments[i];
            if (segment.inverse_square == 0.0f) {
                continue;
            }
            const Vector2 from_point = point - segment.start;
            const float fraction = std::clamp(from_point.dot(segment.delta) * segment.inverse_square, 0.0f, 1.0f);
            const Vector2 off = from_point - segment.delta * fraction;
            const float distance = off.length_squared();
            if (distance < nearest) {
                nearest = distance;
                index_near = i;
                progress_near = fraction;
                offset_near = off;
            }
        }

        const Segment &nearest_segment = segments[index_near];
        const float perpendicular = nearest_segment.delta.cross(offset_near) * nearest_segment.inverse_length;
        const float along = static_cast<float>(index_near) + progress_near;
        float cap = 8.0f;
        if (along < 4.0f) {
            const float extra = start_socket == Vector2() ? 0.38f : 0.08f;
            cap = (point - ground_plane(source.path.front())).dot(start_direction) + extra;
        }
        if (along > static_cast<float>(segments.size()) - 4.0f) {
            const float extra = end_socket == Vector2() ? 0.74f : 0.08f;
            const float end_cap = (ground_plane(source.path.back()) - point).dot(end_direction) + extra;
            cap = workshop || start_socket != Vector2() || end_socket != Vector2() ? std::min(cap, end_cap) : end_cap;
        }
        const float floor = lerp(source.path[index_near].y, source.path[index_near + 1].y, progress_near);
        return {perpendicular, floor, along / static_cast<float>(segments.size()), cap};
    }
};

using SocketProfiles = std::unordered_map<std::string, Vector2>;

size_t profiled_socket_count(const Passage &passage) {
    return std::min({passage.module.sockets.size(), passage.module.socket_profiles.size(), passage.ids.size()});
}

SocketProfiles collect_socket_profiles(const std::vector<Passage> &passages) {
    SocketProfiles profiles;
    for (const Passage &passage : passages) {
        if (passage.mode == SCENE) {
            for (size_t i = 0; i < profiled_socket_count(passage); ++i) {
                profiles[passage.ids[i]] = passage.module.socket_profiles[i];
            }
        }
    }
    return profiles;
}

void assign_socket_profiles(Corridor &corridor, const SocketProfiles &profiles) {
    if (corridor.source.ids.empty()) {
        return;
    }
    const auto first = profiles.find(corridor.source.ids.front());
    const auto last = profiles.find(corridor.source.ids.back());
    if (first != profiles.end()) {
        corridor.start_socket = first->second;
    }
    if (last != profiles.end()) {
        corridor.end_socket = last->second;
    }
}

float socket_fit_weight(float distance) {
    return 1.0f - smoothstep(0.0f, SOCKET_TRANSITION, distance);
}

float fit_section_floor(float offset, float progress, const Corridor &corridor) {
    if (offset == 0.0f) {
        return offset;
    }
    if (corridor.start_socket != Vector2()) {
        offset *= 1.0f - socket_fit_weight(progress * corridor.length);
    }
    if (corridor.end_socket != Vector2()) {
        offset *= 1.0f - socket_fit_weight((1.0f - progress) * corridor.length);
    }
    return offset;
}

struct Aperture {
    float left;
    float right;
    float ceiling;
    float lean;
    float floor_offset = 0.0f;
};

Aperture profile_at(float progress, const Corridor &corridor) {
    const Vector2 factor = corridor.point_profile(progress);
    const float width = corridor.source.width_scale * factor.x;
    const float ceiling = corridor.source.ceiling_scale * factor.y;
    Aperture profile;
    if (corridor.workshop) {
        const float half_width = std::max(width * 0.5f, 0.12f);
        profile = {half_width, half_width, std::max(0.12f, ceiling), 0.0f};
    } else if (corridor.stairs()) {
        const float half = std::max(1.34f * width, corridor.source.stair_width * 0.5f + 0.60f);
        profile = {half, half + 0.12f, std::max(2.85f, 3.22f * ceiling), 0.12f};
    } else if (corridor.source.mode == CHAMBER) {
        const float belly = std::sin(progress * PI);
        profile = {(1.80f + 1.46f * belly) * width, (1.72f + 1.24f * belly) * width,
                (2.99f + 1.27f * belly) * ceiling, 0.16f * belly};
    } else if (corridor.index == 0) {
        const float pinch = std::exp(-square((progress - 0.179f) / 0.045f));
        const float first_chamber = std::exp(-square((progress - 0.40f) / 0.15f));
        const float upper_chamber = std::exp(-square((progress - 0.72f) / 0.13f));
        const float base_width = 1.86f + 0.95f * first_chamber + 0.46f * upper_chamber - 0.34f * pinch;
        const float left = base_width + 0.34f * std::sin(TAU * (4.5f * progress + 0.17f));
        const float right = base_width + 0.37f * std::sin(TAU * (3.7f * progress + 0.91f));
        const float roof = 3.18f + 1.13f * first_chamber + 0.66f * upper_chamber - 0.64f * pinch +
                0.22f * std::sin(TAU * (5.8f * progress + 0.03f));
        profile = {left * width, right * width, roof * ceiling,
                0.29f * std::sin(TAU * (3.68f * progress + 0.2f))};
    } else {
        const float chamber = smoothstep(0.52f, 0.95f, progress);
        const float base_width = 1.37f + 0.55f * chamber;
        const float branch = static_cast<float>(corridor.index);
        const float variation = std::sin(TAU * (2.08f * progress + branch * 0.27f));
        const float side_shift = 0.32f * std::sin(TAU * (1.31f * progress + branch * 0.32f));
        profile = {(base_width + 0.24f * variation) * width, (base_width - 0.22f * variation) * width,
                (2.76f + 0.79f * chamber + 0.23f * variation) * ceiling, side_shift};
    }

    if (!corridor.modifiers.empty()) {
        const SectionOffsets offsets = corridor.section_offsets(progress);
        if (offsets.left != 0.0f) {
            profile.left = std::max(0.12f, profile.left + offsets.left);
        }
        if (offsets.right != 0.0f) {
            profile.right = std::max(0.12f, profile.right + offsets.right);
        }
        if (offsets.ceiling != 0.0f) {
            profile.ceiling = std::max(0.12f, profile.ceiling + offsets.ceiling);
        }
        profile.floor_offset = fit_section_floor(offsets.floor, progress, corridor);
    }
    const auto fit_socket = [&](const Vector2 &socket, float distance) {
        if (socket == Vector2()) {
            return;
        }
        const float weight = socket_fit_weight(distance);
        profile.left = lerp(profile.left, socket.x * 0.5f, weight);
        profile.right = lerp(profile.right, socket.x * 0.5f, weight);
        profile.ceiling = lerp(profile.ceiling, socket.y, weight);
        profile.lean = lerp(profile.lean, 0.0f, weight);
    };
    fit_socket(corridor.start_socket, progress * corridor.length);
    fit_socket(corridor.end_socket, (1.0f - progress) * corridor.length);
    return profile;
}

struct RockMass {
    Vector3 center;
    Basis local_from_cave;
    Vector3 radius;
    float scale;
    float blend;
    Bounds bounds;

    RockMass(const Vector3 &c, const Basis &axes, const Vector3 &half_size, float p_blend) :
            center(c), local_from_cave(axes.transposed()), radius(half_size), scale(min_component(radius)),
            blend(p_blend), bounds(center, rotated_extent(axes, radius) + Vector3(1, 1, 1) * (blend * 1.6f)) {}

    float distance_to_rock(const Vector3 &point) const {
        return ((local_from_cave.xform(point - center) / radius).length() - 1.0f) * scale;
    }
};

struct ModuleBox {
    Transform3D local_from_cave;
    Vector3 half_size;
    float scale;
    Bounds bounds;

    ModuleBox(const Transform3D &placement, const Vector3 &size) :
            local_from_cave(placement.affine_inverse()), half_size(size * 0.5f),
            scale(std::min({placement.basis.get_column(0).length(), placement.basis.get_column(1).length(),
                    placement.basis.get_column(2).length()})),
            bounds(placement.origin, rotated_extent(placement.basis, half_size) + Vector3(1, 1, 1) * 0.48f) {}

    float interior_distance(const Vector3 &point) const {
        const Vector3 edge = local_from_cave.xform(point).abs() - half_size;
        const float inside = std::min(std::max({edge.x, edge.y, edge.z}), 0.0f);
        return -(edge.max(Vector3()).length() + inside) * scale;
    }
};

struct SocketFloor {
    Vector3 anchor;
    Vector3 outward;
    Vector3 across;
    float half_width;
    Bounds bounds;

    SocketFloor(const Transform3D &socket, float width) :
            anchor(socket.origin), outward(-socket.basis.get_column(2)), half_width(width * 0.5f + 0.12f),
            bounds(anchor) {
        outward.y = 0;
        outward.normalize();
        across = outward.cross(UP);
        bounds = Bounds(anchor, across.abs() * half_width + outward.abs() * SOCKET_TRANSITION);
    }

    float limit_air(const Vector3 &point, float air) const {
        const Vector3 offset = point - anchor;
        const float depth = offset.dot(outward);
        if (offset.y <= -0.64f || depth < -0.14f || depth >= SOCKET_TRANSITION ||
                std::abs(offset.dot(across)) > half_width) {
            return air;
        }
        const float fade = smoothstep(0.46f, SOCKET_TRANSITION, depth);
        const float fitted = std::min(air, offset.y - 0.006f + 0.30f * fade);
        return lerp(air, fitted, smoothstep(-0.64f, -0.29f, offset.y));
    }
};

size_t fold_station(const Corridor &corridor, float progress) {
    const size_t last = corridor.source.path.size() - 1;
    return std::clamp(static_cast<size_t>(std::lround(progress * last)), size_t(1), last - 1);
}

Basis fold_basis(const Corridor &corridor, size_t index) {
    const auto &path = corridor.source.path;
    Vector3 along = path[index + 1] - path[index - 1];
    along.y = 0.0f;
    if (along.length_squared() <= MIN_PLANE_STEP_SQUARED) {
        Vector2 tangent = corridor.segments[index].delta;
        if (tangent.length_squared() <= MIN_PLANE_STEP_SQUARED) {
            tangent = corridor.start_direction != Vector2() ? corridor.start_direction : Vector2(0, -1);
        }
        along = Vector3(tangent.x, 0.0f, tangent.y);
    }
    along.normalize();
    return Basis(along, UP, along.cross(UP));
}

void wall_fold(std::vector<RockMass> &rocks, const Corridor &corridor, float progress, float side,
        float height, const Vector3 &radius, float blend, Random &random) {
    const size_t index = fold_station(corridor, progress);
    const Basis axes = fold_basis(corridor, index);
    const Aperture profile = profile_at(progress, corridor);
    const float wall_width = side < 0.0f ? profile.left : profile.right;
    height *= corridor.point_profile(progress).y;
    const float crest = std::clamp(height / profile.ceiling, 0.0f, 0.93f);
    const float lateral = wall_width * std::sqrt(1.0f - crest * crest);
    const float side_offset = side * (lateral + random.range(0.02f, 0.34f));
    const float height_offset = height + random.range(-0.13f, 0.15f);
    const Vector3 side_axis = axes.get_column(2);
    const Vector3 center = corridor.source.path[index] + side_axis * side_offset + UP * height_offset;
    const Basis pitched = axes.rotated(side_axis, 0.36f * side + random.range(-0.14f, 0.14f));
    const Vector3 extent = radius * random.range(0.86f, 1.13f);
    rocks.emplace_back(center, pitched, extent, blend);
}

void place_folds(std::vector<RockMass> &rocks, const std::vector<Corridor> &corridors, uint64_t seed) {
    if (corridors.empty() || corridors.front().source.path.size() < 3) {
        return;
    }
    Random random(seed ^ 0x726f636bULL);
    const Corridor &main = corridors.front();
    wall_fold(rocks, main, 0.055f, -1, 0.79f, Vector3(1.30f, 1.16f, 0.95f), 0.43f, random);
    wall_fold(rocks, main, 0.102f, 1, 1.66f, Vector3(1.08f, 1.40f, 0.90f), 0.52f, random);
    wall_fold(rocks, main, 0.150f, -1, 1.64f, Vector3(1.22f, 1.09f, 0.92f), 0.48f, random);
    wall_fold(rocks, main, 0.255f, -1, 2.03f, Vector3(1.28f, 1.51f, 0.93f), 0.51f, random);
    wall_fold(rocks, main, 0.380f, 1, 2.24f, Vector3(1.55f, 1.43f, 1.03f), 0.57f, random);
    wall_fold(rocks, main, 0.490f, -1, 0.81f, Vector3(1.47f, 1.32f, 0.98f), 0.57f, random);
    wall_fold(rocks, main, 0.610f, 1, 2.02f, Vector3(1.52f, 1.42f, 1.28f), 0.57f, random);
    wall_fold(rocks, main, 0.725f, -1, 1.91f, Vector3(1.65f, 1.72f, 1.16f), 0.58f, random);
    wall_fold(rocks, main, 0.865f, 1, 0.63f, Vector3(1.11f, 1.09f, 0.90f), 0.47f, random);
    for (size_t i = 1; i < corridors.size(); ++i) {
        const Corridor &path = corridors[i];
        if (path.stairs() || path.source.path.size() < 3) {
            continue;
        }
        const float side = path.index % 2 == 1 ? -1.0f : 1.0f;
        wall_fold(rocks, path, 0.33f, side, 1.32f, Vector3(1.18f, 1.18f, 0.84f), 0.48f, random);
        wall_fold(rocks, path, 0.57f, -side, 1.97f, Vector3(1.44f, 1.38f, 0.92f), 0.53f, random);
        wall_fold(rocks, path, 0.84f, side, 0.66f, Vector3(1.04f, 0.91f, 0.88f), 0.52f, random);
    }

    const size_t index = fold_station(main, 0.191f);
    const Basis axes = fold_basis(main, index);
    const Vector3 side_axis = axes.get_column(2);
    const float height = 2.83f * main.point_profile(0.191f).y;
    const Vector3 crown = main.source.path[index] + UP * height + side_axis * 0.32f;
    rocks.emplace_back(crown, axes.rotated(side_axis, 0.19f), Vector3(1.24f, 0.65f, 1.46f), 0.47f);
}

template <typename Function>
void parallel_slices(int count, size_t values, Function work) {
    if (count <= 0) {
        return;
    }
    const unsigned processors = std::max(1u, std::thread::hardware_concurrency());
    const int workers = values >= 150000 ? std::min({count, 8, static_cast<int>(processors)}) : 1;
    std::vector<std::thread> threads;
    threads.reserve(workers - 1);
    for (int worker = 1; worker < workers; ++worker) {
        threads.emplace_back(work, count * worker / workers, count * (worker + 1) / workers);
    }
    work(0, count / workers);
    for (auto &thread : threads) {
        thread.join();
    }
}


struct SampleGrid {
    Vector3 origin;
    Vector3i dimensions;
};

class DensitySampler {
    struct Column {
        float offset, floor, width, ceiling, lean, cap, stair_half_width, landing;
        float floor_offset;
    };
    struct ColumnCache {
        std::vector<Column> passages;
        std::vector<const ModuleBox *> clearances, contacts;
        std::vector<const SocketFloor *> sockets;
        std::vector<const RockMass *> rocks;
        std::vector<const SculptVolume *> edits;
    };

    const BuildInput &input;
    Noise stone;
    Noise floor_noise;
    std::vector<Corridor> corridors;
    std::vector<RockMass> rocks;
    std::vector<SculptVolume> edits;
    std::vector<ModuleBox> module_clearances, module_contacts;
    std::vector<SocketFloor> socket_floors;
    Bounds bounds;
    float horizontal_margin = 4.9f;
    float vertical_margin = 5.35f;

    void prepare_passages() {
        SocketProfiles socket_profiles;
        for (const Passage &passage : input.passages) {
            if (passage.mode != SCENE) {
                continue;
            }
            const Module &module = passage.module;
            const size_t count = profiled_socket_count(passage);
            for (size_t i = 0; i < count; ++i) {
                const Transform3D &socket = module.sockets[i];
                const Vector2 profile = module.socket_profiles[i];
                socket_profiles[passage.ids[i]] = profile;
                socket_floors.emplace_back(socket, profile.x);
                const Vector3 outward = socket_floors.back().outward;
                const Vector3 axis_z = -outward;
                const Basis seam_axes(UP.cross(axis_z), UP, axis_z);
                const float inset = 0.34f;
                const Vector3 center = socket.origin + outward * ((SOCKET_TRANSITION - inset) * 0.5f) +
                        UP * ((profile.y - 0.035f) * 0.5f);
                module_clearances.emplace_back(Transform3D(seam_axes, center),
                        Vector3(profile.x, profile.y + 0.035f, SOCKET_TRANSITION + inset));
            }
            for (const Box &box : module.clearances) {
                module_clearances.emplace_back(box.transform, box.size);
            }
            for (const Box &box : module.contacts) {
                module_contacts.emplace_back(box.transform, box.size);
            }
        }
        for (const ModuleBox &box : module_clearances) {
            bounds.merge(box.bounds);
        }
        for (const ModuleBox &box : module_contacts) {
            bounds.merge(box.bounds);
        }

        corridors.reserve(input.passages.size());
        for (size_t i = 0; i < input.passages.size(); ++i) {
            const Passage &passage = input.passages[i];
            if (passage.mode == SCENE || passage.path.size() < 2) {
                continue;
            }
            Corridor &corridor = corridors.emplace_back(passage, i, input.workshop);
            assign_socket_profiles(corridor, socket_profiles);
            if (!input.section_edits.empty()) {
                corridor.prepare_section_edits(input.section_edits, input.step);
            }
            horizontal_margin = std::max(horizontal_margin, corridor.horizontal_margin());
            vertical_margin = std::max(vertical_margin, corridor.vertical_margin());
            for (const Vector3 &point : passage.path) {
                bounds.include(point);
            }
        }
    }

    bool prepare_field(DensityField &field, const SampleGrid *grid) {
        bounds.low -= Vector3(horizontal_margin, 1.30f, horizontal_margin);
        bounds.high += Vector3(horizontal_margin, vertical_margin, horizontal_margin);
        if (input.max_samples < 8 || !std::isfinite(input.step) || input.step <= 0.0f) {
            field.error = FIELD_LIMIT_MESSAGE;
            return false;
        }
        for (const Corridor &corridor : corridors) {
            if (corridor.modified_bounds) {
                bounds.merge(*corridor.modified_bounds);
            }
        }
        edits.reserve(input.rock_edits.size());
        for (const RockEdit &edit : input.rock_edits) {
            const SculptVolume &volume = edits.emplace_back(edit);
            const Vector3 padding(2 * field.step, 2 * field.step, 2 * field.step);
            bounds.include(volume.bounds.low - padding);
            bounds.include(volume.bounds.high + padding);
        }

        field.origin = grid ? grid->origin : (bounds.low / field.step).floor() * field.step;
        const Vector3 extent = grid ? Vector3(grid->dimensions) :
                ((bounds.high - field.origin) / field.step).ceil() + Vector3(1, 1, 1);
        const double count = static_cast<double>(extent.x) * extent.y * extent.z;
        if (!field.origin.is_finite() || !std::isfinite(count) || count > input.max_samples || min_component(extent) < 2 ||
                count >= std::numeric_limits<int32_t>::max()) {
            field.error = FIELD_LIMIT_MESSAGE;
            return false;
        }
        field.dimensions = Vector3i(static_cast<int>(extent.x), static_cast<int>(extent.y), static_cast<int>(extent.z));
        field.values.assign(static_cast<size_t>(count), -1.0f);
        field.exposure.resize(static_cast<size_t>(field.dimensions.x) * field.dimensions.z);
        return true;
    }

    template <typename T>
    static void within_column(const std::vector<T> &all, std::vector<const T *> &out, const Vector2 &point) {
        out.clear();
        for (const T &entry : all) {
            if (entry.bounds.contains_column(point)) {
                out.push_back(&entry);
            }
        }
    }

    float landing_roughness(const Vector2 &point) const {
        float roughness = 1.0f;
        for (const Corridor &passage : corridors) {
            if (!passage.stairs()) {
                continue;
            }
            const float a = point.distance_to(ground_plane(passage.source.path.front()));
            const float b = point.distance_to(ground_plane(passage.source.path.back()));
            roughness = std::min(roughness, smoothstep(0.52f, 1.21f, std::min(a, b)));
        }
        for (const SocketFloor &socket : socket_floors) {
            const float distance = point.distance_to(ground_plane(socket.anchor));
            roughness = std::min(roughness, smoothstep(0.63f, SOCKET_TRANSITION, distance));
        }
        return roughness;
    }

    static float fit_module(const Vector3 &point, float air, const ColumnCache &column, const Noise &stone) {
        float required_air = -2.0f;
        for (const ModuleBox *box : column.clearances) {
            if (box->bounds.contains_height(point.y)) {
                required_air = std::max(required_air, box->interior_distance(point));
            }
        }
        if (required_air > -0.36f) {
            const Vector3 noise_position = point * 1.20f;
            const float erosion = 0.10f + 0.10f * stone.GetNoise(noise_position.x, noise_position.y, noise_position.z);
            air = -soft_min(-air, -required_air - erosion, 0.26f);
        }
        for (const ModuleBox *box : column.contacts) {
            if (box->bounds.contains_height(point.y)) {
                const float rock = box->interior_distance(point);
                if (rock > -0.32f) {
                    air = soft_min(air, -rock, 0.23f);
                }
            }
        }
        return std::max(air, required_air);
    }

    void sample_column(DensityField &field, int x, int z, FloorSampler &floor, ColumnCache &column) const {
        const Vector3i size = field.dimensions;
        const Vector2 world(field.origin.x + field.step * x, field.origin.z + field.step * z);
        column.passages.clear();
        float nearest = std::numeric_limits<float>::infinity();

        for (const Corridor &corridor : corridors) {
            if (!corridor.bounds.contains_column(world)) {
                continue;
            }
            const Section section = corridor.section(world);
            const Aperture aperture = profile_at(section.progress, corridor);
            const float width = section.offset < 0.0f ? aperture.left : aperture.right;
            if (std::abs(section.offset) > width + 1.4f || section.cap < -1.15f) {
                continue;
            }
            const float half = corridor.stairs() ? corridor.source.stair_width * 0.5f : 0.0f;
            const float landing = std::min(section.progress, 1.0f - section.progress) * corridor.length;
            column.passages.push_back({section.offset, section.floor, width, aperture.ceiling,
                    aperture.lean, section.cap, half, landing, aperture.floor_offset});
            nearest = std::min(nearest, std::abs(section.offset));
        }

        within_column(module_clearances, column.clearances, world);
        within_column(edits, column.edits, world);
        const bool existing_air = !column.passages.empty() || !column.clearances.empty();
        if (!existing_air && column.edits.empty()) {
            return;
        }
        within_column(module_contacts, column.contacts, world);
        within_column(socket_floors, column.sockets, world);
        within_column(rocks, column.rocks, world);
        const Vector2 floor_patch = column.passages.empty() ? Vector2() : floor.sample(world, nearest);
        const float landing = landing_roughness(world);
        const float floor_relief = floor_patch.x * landing;
        const float union_blend = lerp(0.025f, 0.45f, landing);
        field.exposure[x + size.x * z] = floor_patch.y;
        const float warp = stone.GetNoise(world.x * 0.72f, world.y * 0.72f) * (0.51f * 0.58f);
        const size_t base = x + static_cast<size_t>(size.x) * size.y * z;

        for (int y = 0; y < size.y; ++y) {
            const Vector3 point(world.x, field.origin.y + field.step * y, world.y);
            float air = existing_air ? -2.0f : -1.0f;
            float core = -2.0f;
            float relief = 0.0f;
            bool have_relief = false;
            for (const Column &section : column.passages) {
                const float lateral = std::abs(section.offset);
                float height = point.y - section.floor;
                float stair_cut = 0.0f;
                float protected_width = WALK_HALF_WIDTH;
                if (section.stair_half_width > 0.0f) {
                    const float width = section.stair_half_width;
                    const float flank = 1.0f - smoothstep(width - 0.07f, width + 0.09f, lateral);
                    stair_cut = 0.33f * flank * smoothstep(0.01f, 0.38f, section.landing);
                    protected_width = std::max(WALK_HALF_WIDTH, width - 0.07f);
                } else {
                    height -= floor_relief;
                }
                const float lateral_arch = (section.offset - section.lean *
                        std::clamp(height / section.ceiling, 0.0f, 1.0f)) / section.width;
                const float vertical_arch = std::max(height, 0.0f) / section.ceiling;
                float wall = (1.0f - std::sqrt(square(lateral_arch) + square(vertical_arch))) * section.width;
                if (std::abs(wall) < 1.0f && height > -0.6f) {
                    if (!have_relief) {
                        const Vector3 swell_position = point * 0.89f;
                        const Vector3 erosion_position = point * Vector3(2.0f, 2.65f, 1.87f) + Vector3(7.3f, 3.5f, 1.6f);
                        const float swell = stone.GetNoise(swell_position.x, swell_position.y, swell_position.z);
                        const float erosion = stone.GetNoise(erosion_position.x, erosion_position.y, erosion_position.z);
                        relief = 0.76f * swell + 0.16f * erosion;
                        have_relief = true;
                    }
                    wall += relief * (1.0f - smoothstep(0.57f, 1.0f, std::abs(wall)));
                }
                const float shoulder = std::min(lateral / section.width, 1.15f);
                const float edge_lift = 0.18f * shoulder * shoulder * shoulder;
                const float floor_height = height - section.floor_offset;
                const float wall_and_floor = soft_min(wall, floor_height - edge_lift + stair_cut, 0.34f);
                const float cap = section.cap + warp;
                const float volume = soft_min(wall_and_floor, cap, 0.60f);
                air = -soft_min(-air, -volume, union_blend);
                const float core_width = input.workshop ? std::min(protected_width, section.width * 0.66f) : protected_width;
                const float core_height = input.workshop ? std::min(WALK_HEIGHT, section.ceiling * 0.70f) : WALK_HEIGHT;
                const float protected_air = std::min({core_width - lateral, floor_height + stair_cut, core_height - floor_height});
                core = std::max(core, std::min(protected_air, cap));
            }

            for (const RockMass *mass : column.rocks) {
                if (mass->bounds.contains_height(point.y)) {
                    air = soft_min(air, mass->distance_to_rock(point), mass->blend);
                }
            }
            const auto apply_edits = [&] {
                for (const SculptVolume *edit : column.edits) {
                    if (edit->bounds.contains_height(point.y)) {
                        air = edit->apply(air, point);
                    }
                }
            };
            if (!input.workshop) {
                apply_edits();
            }
            if (!column.clearances.empty() || !column.contacts.empty()) {
                air = fit_module(point, air, column, stone);
            }
            air = std::max(core, air);
            for (const SocketFloor *socket : column.sockets) {
                air = socket->limit_air(point, air);
            }
            if (input.workshop) {
                // The workshop stack is authoritative even where it crosses the walk corridor.
                apply_edits();
            }
            field.values[base + static_cast<size_t>(size.x) * y] = air;
        }
    }

    static void smooth_boundary(const BuildInput &input, const std::vector<float> &source,
            std::vector<float> &out, const Vector3i &size) {
        const int row = size.x;
        const int slice = size.x * size.y;
        std::copy(source.begin(), source.end(), out.begin());
        parallel_slices(size.z - 2, source.size(), [&](int first, int last) {
            for (int z = first + 1; z <= last && !input.cancelled(); ++z) {
                for (int y = 1; y < size.y - 1; ++y) {
                    const int base = z * slice + y * row;
                    for (int x = 1; x < size.x - 1; ++x) {
                        const int i = base + x;
                        if (std::abs(source[i]) <= 0.43f) {
                            out[i] = (4.0f * source[i] + source[i - 1] + source[i + 1] +
                                    source[i - row] + source[i + row] + source[i - slice] + source[i + slice]) * 0.1f;
                        }
                    }
                }
            }
        });
    }

    static void keep_connected(const BuildInput &input, DensityField &field, const Vector3i &start, bool air) {
        const Vector3i size = field.dimensions;
        if (start.x < 0 || start.y < 0 || start.z < 0 || start.x >= size.x || start.y >= size.y || start.z >= size.z) {
            return;
        }
        const int row = size.x;
        const int slice = size.x * size.y;
        const int initial = start.x + start.y * row + start.z * slice;
        if ((field.values[initial] > 0.0f) != air) {
            return;
        }
        std::vector<uint8_t> visited(field.values.size());
        std::vector<int> queue;
        if (!air) {
            queue.reserve(field.values.size());
        }
        queue.push_back(initial);
        visited[initial] = 1;
        const auto add = [&](int index) {
            if (!visited[index] && (field.values[index] > 0.0f) == air) {
                visited[index] = 1;
                queue.push_back(index);
            }
        };
        for (size_t head = 0; head < queue.size(); ++head) {
            if ((head & 4095) == 0 && input.cancelled()) {
                return;
            }
            const int index = queue[head];
            const int x = index % row;
            const int layer = index / row;
            const int y = layer % size.y;
            const int z = layer / size.y;
            if (x > 0) add(index - 1);
            if (x + 1 < row) add(index + 1);
            if (y > 0) add(index - row);
            if (y + 1 < size.y) add(index + row);
            if (z > 0) add(index - slice);
            if (z + 1 < size.z) add(index + slice);
        }
        for (size_t i = 0; i < field.values.size(); ++i) {
            if ((i & 16383) == 0 && input.cancelled()) {
                return;
            }
            if (!visited[i] && (field.values[i] > 0.0f) == air) {
                field.values[i] = air ? -field.values[i] : std::max(-field.values[i], 0.001f);
            }
        }
    }

public:
    explicit DensitySampler(const BuildInput &p_input) :
            input(p_input), stone(make_noise(static_cast<int32_t>(input.seed), true)),
            floor_noise(make_noise(static_cast<int32_t>((input.seed ^ 0x464c4f52) & 0x7fffffff), false)),
            bounds(input.passages.front().path.front()) {
        if (input.workshop) {
            horizontal_margin = 1.6f;
            vertical_margin = 4.5f;
        }
        prepare_passages();
    }

    DensityField sample(const SampleGrid *grid = nullptr) {
        DensityField field;
        field.step = input.step;
        if (input.cancelled() || !prepare_field(field, grid)) {
            return field;
        }
        place_folds(rocks, corridors, static_cast<uint64_t>(input.seed));
        const int columns = field.dimensions.x;
        parallel_slices(field.dimensions.z, field.values.size(), [&](int first, int last) {
            FloorSampler floor(static_cast<uint64_t>(input.seed), floor_noise);
            ColumnCache column;
            column.passages.reserve(corridors.size());
            for (int z = first; z < last; ++z) {
                for (int x = 0; x < columns; ++x) {
                    if ((x & 31) == 0 && input.cancelled()) {
                        return;
                    }
                    sample_column(field, x, z, floor, column);
                }
            }
        });
        if (input.cancelled()) {
            return {};
        }

        std::vector<float> smoothed(field.values.size());
        smooth_boundary(input, field.values, smoothed, field.dimensions);
        smooth_boundary(input, smoothed, field.values, field.dimensions);
        if (input.cancelled()) {
            return {};
        }

        // Workshop users can deliberately create isolated islands or disconnected voids.
        if (!input.workshop) {
            const Corridor &entry = corridors.front();
            const auto &path = entry.source.path;
            const size_t start_index = std::min(size_t(6), path.size() - 2);
            Vector3 start_point = path[start_index] + UP;
            if (!entry.modifiers.empty()) {
                const float progress = static_cast<float>(start_index) / static_cast<float>(path.size() - 1);
                start_point.y += profile_at(progress, entry).floor_offset;
            }
            const Vector3 start = ((start_point - field.origin) / field.step).round();
            keep_connected(input, field, Vector3i(static_cast<int>(start.x), static_cast<int>(start.y),
                    static_cast<int>(start.z)), true);
            keep_connected(input, field, Vector3i(), false);
        }
        if (input.cancelled()) {
            return {};
        }
        return field;
    }
};

} // namespace

bool section_frame(const BuildInput &input, const std::string &passage_id, const Vector3 &position, SectionFrame &frame) {
    if (passage_id.empty() || !position.is_finite()) {
        return false;
    }
    const auto &passages = input.passages;
    const auto selected = std::find_if(passages.begin(), passages.end(), [&](const Passage &passage) {
        return passage.id == passage_id;
    });
    if (selected == passages.end() || !supports_section_edit(*selected)) {
        return false;
    }
    const auto projection = project_to_path(selected->path, position);
    if (!projection) {
        return false;
    }
    Corridor corridor(*selected, static_cast<size_t>(selected - passages.begin()), input.workshop);
    assign_socket_profiles(corridor, collect_socket_profiles(passages));
    const float progress = (static_cast<float>(projection->segment) + projection->fraction) /
            static_cast<float>(corridor.segments.size());
    const Aperture aperture = profile_at(progress, corridor);
    const Vector3 forward = projection->forward;
    frame = {Transform3D(Basis(forward.cross(UP), UP, -forward), projection->point),
            aperture.left, aperture.right, aperture.ceiling, 0.0f};
    return true;
}

std::vector<float> section_floor_offsets(const BuildInput &input, const Passage &passage) {
    if (input.section_edits.empty() || passage.id.empty() || passage.path.size() < 2 ||
            !supports_section_edit(passage) || input.cancelled()) {
        return {};
    }
    const bool affects_floor = std::any_of(input.section_edits.begin(), input.section_edits.end(), [&](const SectionEdit &edit) {
        return edit.passage_id == passage.id && edit.floor_offset != 0.0f && std::isfinite(edit.floor_offset);
    });
    if (!affects_floor) {
        return {};
    }

    Corridor corridor(passage, 0, input.workshop);
    corridor.prepare_section_edits(input.section_edits, input.step);
    if (corridor.modifiers.empty()) {
        return {};
    }
    assign_socket_profiles(corridor, collect_socket_profiles(input.passages));
    const size_t sample_count = passage.path.size();
    std::vector<float> offsets;
    offsets.reserve(sample_count);
    bool any_offset = false;
    for (size_t i = 0; i < sample_count; ++i) {
        const float progress = static_cast<float>(i) / static_cast<float>(sample_count - 1);
        const float offset = fit_section_floor(corridor.section_offsets(progress).floor, progress, corridor);
        offsets.push_back(offset);
        any_offset |= offset != 0.0f;
    }
    if (!any_offset) {
        offsets.clear();
    }
    return offsets;
}

DensityField sample_density(const BuildInput &input) {
    if (input.passages.empty() || input.passages.front().mode == SCENE || input.passages.front().path.size() < 2) {
        DensityField result;
        result.error = "The cave density needs a sampled procedural entry passage.";
        return result;
    }
    return DensitySampler(input).sample();
}

DensityField sample_density_on_grid(const BuildInput &input, const Vector3 &origin, const Vector3i &dimensions) {
    if (input.passages.empty() || input.passages.front().mode == SCENE || input.passages.front().path.size() < 2) {
        DensityField result;
        result.error = "The cave density needs a sampled procedural entry passage.";
        return result;
    }
    const SampleGrid grid{origin, dimensions};
    return DensitySampler(input).sample(&grid);
}

int material_at(const BuildInput &input, const Vector3 &center) {
    int selected = -1;
    float nearest = std::numeric_limits<float>::infinity();
    for (auto edit = input.rock_edits.rbegin(); edit != input.rock_edits.rend(); ++edit) {
        if (edit->material_slot < 0) {
            continue;
        }
        const MaterialVolume volume(*edit, input.step);
        if (volume.wins(center, nearest)) {
            selected = volume.slot;
        }
    }
    return selected;
}

std::vector<int> surface_materials(const BuildInput &input, const Surface &surface, const std::vector<int32_t> &indices) {
    if (input.cancelled() || indices.size() < 3) {
        return {};
    }

    std::vector<MaterialVolume> volumes;
    Bounds material_bounds{Vector3()};
    // Newest first preserves authoring order when two signed distances tie.
    for (auto edit = input.rock_edits.rbegin(); edit != input.rock_edits.rend(); ++edit) {
        if (input.cancelled()) {
            return {};
        }
        if (edit->material_slot >= 0) {
            const bool first = volumes.empty();
            const MaterialVolume &volume = volumes.emplace_back(*edit, input.step);
            if (first) {
                material_bounds = volume.bounds;
            } else {
                material_bounds.merge(volume.bounds);
            }
        }
    }

    std::vector<int> slots(indices.size() / 3, -1);
    if (volumes.empty()) {
        return slots;
    }
    for (size_t triangle = 0; triangle < slots.size(); ++triangle) {
        if ((triangle & 1023) == 0 && input.cancelled()) {
            return {};
        }
        const size_t first = triangle * 3;
        const Vector3 center = (surface.vertices[indices[first]] + surface.vertices[indices[first + 1]] +
                surface.vertices[indices[first + 2]]) / 3.0f;
        if (!material_bounds.contains(center)) {
            continue;
        }
        float nearest = std::numeric_limits<float>::infinity();
        for (const MaterialVolume &volume : volumes) {
            if (volume.wins(center, nearest)) {
                slots[triangle] = volume.slot;
            }
        }
    }
    if (input.cancelled()) {
        return {};
    }
    return slots;
}

} // namespace cave
