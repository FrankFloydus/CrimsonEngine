#pragma once

#include <godot_cpp/variant/basis.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/vector3i.hpp>
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace cave {
using godot::Color;
using godot::Transform3D;
using godot::Vector2;
using godot::Vector3;
using godot::Vector3i;

inline constexpr int TUNNEL = 0, STAIRS = 1, CHAMBER = 2, SCENE = 3;
inline constexpr int CARVE = 0, ADD_ROCK = 1;
inline constexpr int ELLIPSOID = 0, PILLAR = 1, BOULDER = 2, DOORWAY = 3;
inline constexpr int WORKSHOP_SPHERE = 4, WORKSHOP_BOX = 5, WORKSHOP_CYLINDER = 6;
inline constexpr int ARCH = 0, SQUARE = 1, ROUND = 2;
inline constexpr float PREVIEW_STEP = 0.19f;
inline constexpr float MIN_BOULDER_SIDE_SCALE = 0.25f;
inline constexpr float MAX_BOULDER_SIDE_SCALE = 3.0f;

struct Box {
	Transform3D transform;
	Vector3 size;
};

struct Module {
	std::vector<Transform3D> sockets;
	std::vector<Vector2> socket_profiles;
	std::vector<Box> clearances;
	std::vector<Box> contacts;
	std::vector<Vector3> walk_route;
};

struct Passage {
	std::string id;
	std::vector<std::string> ids;
	int mode = TUNNEL;
	float width_scale = 1.f;
	float ceiling_scale = 1.f;
	float stair_width = 1.65f;
	std::vector<Vector3> path;
	std::vector<Vector2> profiles;
	Module module;
};

struct RockEdit {
	int operation = CARVE;
	int shape = ELLIPSOID;
	Vector3 position;
	Vector3 size = Vector3(2, 2, 2);
	float blend = 0.4f;
	float yaw = 0.f;
	godot::Basis local_from_cave;
	bool use_orientation = false;
	Vector2 lean;
	float waist = 0.68f;
	std::vector<Vector2> profile;
	int doorway_form = ARCH;
	float arch_rise = 0.f;
	int resolution = 24;
	float roughness = 1.f;
	int material_slot = -1;
	Vector3 boulder_positive = Vector3(1, 1, 1);
	Vector3 boulder_negative = Vector3(1, 1, 1);
	uint64_t editor_owner = 0;
	// Height fraction, X scale, Z scale. The centres are in local half-extents.
	std::vector<Vector3> workshop_sections;
	std::vector<Vector2> workshop_centers;
};

struct SectionEdit {
	std::string passage_id;
	Vector3 position;
	float left_wall_offset = 0.0f;
	float right_wall_offset = 0.0f;
	float floor_offset = 0.0f;
	float ceiling_offset = 0.0f;
	float length = 3.0f;
	float fade = 1.5f;
	uint64_t editor_owner = 0;
};

struct BuildInput {
	std::vector<Passage> passages;
	std::vector<RockEdit> rock_edits;
	std::vector<SectionEdit> section_edits;
	int64_t seed = 4187;
	int64_t max_samples = 8000000;
	float step = PREVIEW_STEP;
	const std::atomic_bool *cancel = nullptr;
	// Workshop paths supply full width and height in metres in Passage::profiles.
	bool workshop = false;
	bool cancelled() const { return cancel && cancel->load(std::memory_order_relaxed); }
};

struct DensityField {
	Vector3i dimensions;
	Vector3 origin;
	float step = PREVIEW_STEP;
	std::vector<float> values, exposure;
	std::string error;
};

struct Surface {
	std::vector<Vector3> vertices, normals;
	std::vector<Color> colors;
	std::vector<int32_t> indices, cutaway;
	// The two density indices behind each vertex, only retained for editor comparisons.
	std::vector<std::array<int32_t, 2>> extraction_edges;
};

} // namespace cave
