#include "crimson_mountain_generator.h"
#include "crimson_snow_drift.h"

#include "crimson_terrain.h"
#include "core/config/engine.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "core/math/random_pcg.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/time.h"
#include "core/templates/hash_map.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/packed_scene.h"
#include "scene/resources/surface_tool.h"
#include "servers/rendering/rendering_server.h"

#ifndef PHYSICS_3D_DISABLED
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/3d/convex_polygon_shape_3d.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

namespace {

// Landform profiles and height-field stages adapted from Mountains + Plants,
// mountain-terrain.js. Match its signed value noise so its seeds keep their shape.
constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 2.0 * PI;
constexpr int MIN_RESOLUTION = 16;
constexpr int MAX_RESOLUTION = 384;
constexpr int DEFAULT_BOULDER_COUNT = 4;
constexpr int DEFAULT_SCATTER_COUNT = 5;
constexpr int FORMATION_SURFACE_VERSION = 2;
constexpr double STOCK_ROCK_TEXEL_DENSITY = 600.0;

enum Shape { SPIRE, TWIN, RIDGE, MASSIF, HORN, ALPINE_RANGE, CIRQUE, GLACIAL_VALLEY, MESA, ROCK, BOULDER, FLAT_BOULDER, BOULDER_CLUMP };

struct PeakSeed {
	double x, z, elevation, width, depth, angle, tip, falloff;
};

struct Settings {
	double ruggedness = 0.70;
	double sharpness = 0.60;
	double ridges = 0.44;
	double erosion = 0.24;
	double detail_scale = 1.0;
	double spread = 1.0;
	double lean = 0.0;
	double erosion_scale = 1.0;
	double terraces = 0.12;
	double rock_softness = 0.32;
	double erosion_duration = 0.42;
	double deposition = 0.36;
	double deposit_angle = 20.0;
	double base_level = 0.08;
	double cliff_faces = 0.50;
	double rock_ledges = 0.50;
	int peak_count = 1;
	double facet_strength = 0.50;
	double facet_tilt = 1.0;
	double taper = 0.0;
	double lean_x = 0.0;
	double lean_z = 0.0;
	double base_cut = 0.30;
	double top_flatness = 0.0;
	double top_width = 0.70;
	double top_roughness = 0.0;
};

struct Preset {
	const char *key;
	const char *label;
	Shape shape;
	Vector3 size;
	const PeakSeed *peaks;
	int peak_count;
	Settings defaults;
	int resolution = 128;

	bool is_rock() const { return shape == ROCK || shape == BOULDER || shape == FLAT_BOULDER || shape == BOULDER_CLUMP; }
};

Settings rock_defaults(double p_ruggedness, double p_softness, double p_detail_scale) {
	Settings settings;
	settings.ruggedness = p_ruggedness;
	settings.rock_softness = p_softness;
	settings.detail_scale = p_detail_scale;
	return settings;
}

Settings flat_boulder_defaults() {
	Settings settings = rock_defaults(0.52, 0.28, 1.0);
	settings.base_cut = 0.50;
	settings.top_flatness = 1.0;
	settings.top_width = 0.82;
	return settings;
}

template <typename T>
T clamp(T p_value, T p_low, T p_high) {
	return std::clamp(p_value, p_low, p_high);
}

double mix(double p_a, double p_b, double p_factor) {
	return p_a + (p_b - p_a) * p_factor;
}

double square(double p_value) {
	return p_value * p_value;
}

double smoothstep(double p_low, double p_high, double p_value) {
	const double t = clamp((p_value - p_low) / (p_high - p_low), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

double hash(int p_x, int p_z, uint32_t p_seed) {
	uint32_t n = uint32_t(p_x) * 0x1b873593U ^ uint32_t(p_z) * 0x85ebca77U ^ p_seed;
	n = (n ^ (n >> 16)) * 0x7feb352dU;
	n = (n ^ (n >> 15)) * 0x846ca68bU;
	return double(n ^ (n >> 16)) / 2147483648.0 - 1.0;
}

double noise(double p_x, double p_z, uint32_t p_seed) {
	const int x = int(std::floor(p_x));
	const int z = int(std::floor(p_z));
	const double u = smoothstep(0.0, 1.0, p_x - x);
	const double v = smoothstep(0.0, 1.0, p_z - z);
	return mix(mix(hash(x, z, p_seed), hash(x + 1, z, p_seed), u),
			mix(hash(x, z + 1, p_seed), hash(x + 1, z + 1, p_seed), u), v);
}

constexpr PeakSeed SPIRE_PEAKS[] = {
	{ -0.1, -0.08, 1, 0.84, 0.68, -0.32, 0.49, 1.7 },
	{ 0.29, 0.1, 0.55, 0.63, 0.49, 0.74, 0.23, 1.6 },
	{ -0.44, -0.24, 0.46, 0.6, 0.52, 0.18, 0.17, 1.75 },
	{ 0.11, -0.37, 0.38, 0.63, 0.48, 0.44, 0.09, 1.5 },
	{ -0.23, 0.32, 0.32, 0.61, 0.49, -0.79, 0.1, 1.55 },
};

constexpr PeakSeed TWIN_PEAKS[] = {
	{ -0.37, -0.02, 1, 0.74, 0.72, -0.18, 0.38, 1.44 },
	{ 0.34, -0.16, 0.86, 0.72, 0.63, 0.35, 0.46, 1.43 },
	{ 0, 0.12, 0.47, 0.81, 0.48, -0.3, 0, 1.25 },
	{ -0.54, -0.27, 0.45, 0.49, 0.48, 0.22, 0.16, 1.4 },
	{ 0.56, 0.16, 0.38, 0.51, 0.5, -0.57, 0.2, 1.4 },
};

constexpr PeakSeed RIDGE_PEAKS[] = {
	{ -0.64, 0.1, 0.48, 0.57, 0.58, -0.15, 0.23, 1.63 },
	{ -0.35, -0.09, 0.78, 0.72, 0.57, -0.2, 0.27, 1.3 },
	{ -0.07, -0.19, 1, 0.72, 0.62, -0.4, 0.39, 1.3 },
	{ 0.24, -0.09, 0.69, 0.71, 0.57, 0.37, 0.22, 1.29 },
	{ 0.53, 0.16, 0.58, 0.63, 0.58, 0.3, 0.24, 1.34 },
	{ 0.03, 0.28, 0.39, 0.73, 0.54, -0.61, 0.09, 1.45 },
};

constexpr PeakSeed MASSIF_PEAKS[] = {
	{ -0.17, -0.12, 1, 0.9, 0.8, -0.15, 0.07, 1.16 },
	{ 0.24, -0.16, 0.88, 0.75, 0.71, 0.2, 0.02, 1.1 },
	{ -0.31, 0.22, 0.7, 0.69, 0.72, -0.83, 0.12, 1.35 },
	{ 0.31, 0.29, 0.64, 0.69, 0.76, 0.35, 0.14, 1.42 },
	{ -0.43, -0.37, 0.55, 0.64, 0.64, 0.35, 0.1, 1.4 },
};

constexpr PeakSeed HORN_PEAKS[] = {
	{ 0.1, -0.175, 1, 0.92, 0.87, -0.48, 0.25, 1.22 },
};

constexpr PeakSeed ALPINE_RANGE_PEAKS[] = {
	{ -0.62, -0.19, 0.99, 0.38, 0.69, -0.33, 0.39, 1.29 },
	{ -0.31, -0.24, 0.72, 0.37, 0.6, 0.31, 0.29, 1.18 },
	{ -0.07, -0.25, 0.89, 0.36, 0.63, -0.25, 0.38, 1.22 },
	{ 0.25, -0.19, 0.78, 0.44, 0.66, 0.26, 0.31, 1.21 },
	{ 0.6, -0.11, 1, 0.32, 0.63, -0.36, 0.47, 1.35 },
	{ -0.43, 0.23, 0.42, 0.29, 0.38, -0.23, 0.16, 1.25 },
	{ 0.36, 0.34, 0.47, 0.34, 0.43, 0.37, 0.18, 1.2 },
};

constexpr PeakSeed CIRQUE_PEAKS[] = {
	{ -0.31, -0.35, 1, 0.66, 0.72, 0.52, 0.03, 1.22 },
	{ 0.19, -0.43, 0.93, 0.74, 0.74, -0.38, 0.1, 1.19 },
	{ 0.54, -0.12, 0.72, 0.56, 0.72, -0.16, 0.08, 1.15 },
	{ -0.55, 0.07, 0.63, 0.49, 0.69, 0.42, 0.08, 1.18 },
	{ -0.48, 0.39, 0.27, 0.47, 0.52, 0.31, 0.04, 1.09 },
	{ 0.44, 0.35, 0.25, 0.47, 0.57, -0.34, 0.04, 1.12 },
};

constexpr PeakSeed GLACIAL_VALLEY_PEAKS[] = {
	{ -0.43, -0.35, 1, 0.49, 0.67, -0.35, 0.38, 1.23 },
	{ 0.4, -0.26, 0.94, 0.51, 0.62, 0.48, 0.34, 1.2 },
	{ -0.57, 0.18, 0.76, 0.45, 0.64, -0.41, 0.24, 1.24 },
	{ 0.51, 0.3, 0.87, 0.46, 0.62, 0.29, 0.36, 1.33 },
	{ -0.02, -0.58, 0.58, 0.59, 0.44, 0.57, 0.13, 1.2 },
};

constexpr PeakSeed MESA_PEAKS[] = {
	{ -0.07, -0.12, 1, 0.73, 0.64, -0.31, 0, 1.12 },
	{ 0.44, 0.14, 0.56, 0.46, 0.5, -0.12, 0, 1.18 },
	{ -0.5, 0.32, 0.29, 0.45, 0.48, 0.34, 0, 1.15 },
};

const Preset PRESETS[] = {
	{ "spire", "Spire", SPIRE, Vector3(42, 30.24, 37),
			SPIRE_PEAKS, 5, { 0.75, 0.76, 0.44, 0.24, 1, 1, 0, 1, 0.12, 0.32, 0.42, 0.36, 20, 0.08, 0.91, 0.74, 1 } },
	{ "twin", "Twin Peaks", TWIN, Vector3(46, 27.3, 37),
			TWIN_PEAKS, 5, { 0.68, 0.66, 0.44, 0.24, 1, 1, 0, 1, 0.12, 0.32, 0.42, 0.36, 20, 0.08, 0.96, 0.77, 2 } },
	{ "ridge", "Ridgeline", RIDGE, Vector3(49, 22.8, 34),
			RIDGE_PEAKS, 6, { 0.74, 0.57, 0.62, 0.24, 1, 1, 0, 1, 0.12, 0.32, 0.42, 0.36, 20, 0.08, 0.5, 0.5, 5 } },
	{ "massif", "Massif", MASSIF, Vector3(45, 25, 44),
			MASSIF_PEAKS, 5, { 0.62, 0.28, 0.44, 0.24, 1, 1, 0, 1, 0.12, 0.32, 0.42, 0.36, 20, 0.08, 0.5, 0.5, 2 } },
	{ "horn", "Alpine Horn", HORN, Vector3(73, 28.35, 56),
			HORN_PEAKS, 1, { 0.7, 0.76, 0.8, 0.54, 1, 1, 0.19, 1.35, 0.21, 0.32, 0.42, 0.36, 20, 0.08, 0.86, 0.7, 1 } },
	{ "alpineRange", "Alpine Range", ALPINE_RANGE, Vector3(105, 35, 53),
			ALPINE_RANGE_PEAKS, 7, { 0.71, 0.79, 0.68, 0.53, 1.16, 1, 0, 1.54, 0.08, 0.23, 0.42, 0.36, 20, 0.08, 0.91, 0.59, 5 } },
	{ "cirque", "Glacial Cirque", CIRQUE, Vector3(56, 23.28, 51),
			CIRQUE_PEAKS, 6, { 0.72, 0.37, 0.59, 0.43, 1.13, 1, 0, 1.65, 0.32, 0.32, 0.42, 0.36, 20, 0.08, 0.5, 0.5, 4 } },
	{ "glacialValley", "Glacial Valley", GLACIAL_VALLEY, Vector3(118, 42, 87),
			GLACIAL_VALLEY_PEAKS, 5, { 0.7, 0.65, 0.56, 0.4, 1.12, 1, 0, 1.58, 0.07, 0.28, 0.42, 0.36, 20, 0.08, 0.89, 0.62, 4 } },
	{ "mesa", "Mesa", MESA, Vector3(49, 17.1, 42),
			MESA_PEAKS, 3, { 0.53, 0.16, 0.37, 0.26, 1.12, 1, 0, 1.28, 0.72, 0.32, 0.42, 0.36, 20, 0.08, 0.5, 0.73, 1 } },
	{ "rock", "Rock", ROCK, Vector3(0.85, 0.42, 0.60),
			nullptr, 0, rock_defaults(0.66, 0.20, 1.15), 24 },
	{ "boulder", "Boulder", BOULDER, Vector3(4.5, 3.3, 3.6),
			nullptr, 0, rock_defaults(0.52, 0.43, 1.0), 32 },
	{ "flatBoulder", "Flat Boulder", FLAT_BOULDER, Vector3(4.8, 0.75, 3.7),
			nullptr, 0, flat_boulder_defaults(), 32 },
	{ "boulderClump", "Boulder Clump", BOULDER_CLUMP, Vector3(11.0, 3.4, 8.0),
			nullptr, 0, rock_defaults(0.59, 0.33, 1.05), 24 },
};

struct Point {
	double x, z;
};

struct Fracture {
	Point center;
	std::array<Point, 6> planes;
	int wall_count;
	double height, cap, tilt, seam, shear, apron, rake;
};

struct Ledge {
	Point center;
	double level, width, depth, cos_dip, sin_dip, grade, breadth;
};

struct Bedrock {
	std::vector<Fracture> fractures;
	std::vector<Ledge> ledges;
};

Fracture make_fracture(Point p_center, double p_width, double p_depth, double p_phase,
		double p_height, double p_cap, int p_walls, double p_tilt, int p_index, uint32_t p_seed) {
	Fracture fracture = {};
	fracture.center = p_center;
	fracture.wall_count = p_walls;
	for (int wall = 0; wall < p_walls; ++wall) {
		const double angle = p_phase + wall * TAU / p_walls + 0.39 * hash(p_index, wall + 180, p_seed);
		const double dip = 0.87 + 0.25 * hash(p_index, wall + 220, p_seed);
		fracture.planes[wall] = { std::cos(angle) * dip / p_width, std::sin(angle) * dip / p_depth };
	}
	fracture.height = p_height;
	fracture.cap = p_cap;
	fracture.tilt = p_tilt;
	fracture.seam = std::cos(p_phase + 0.61);
	fracture.shear = std::sin(p_phase + 0.61);
	fracture.apron = 0.19 + 0.15 * hash(p_index, 175, p_seed);
	fracture.rake = 0.16 * hash(p_index, 157, p_seed);
	return fracture;
}

Bedrock make_bedrock(Shape p_shape, int p_index, uint32_t p_seed, bool p_major, const Settings &p_settings) {
	Bedrock bedrock;
	const double heading = 0.37 * hash(p_index, 71, p_seed);
	const int hand = p_index % 2 ? 1 : -1;
	const bool pyramidal = p_shape == HORN;
	const bool spire = p_shape == SPIRE;
	const bool tableland = p_shape == MESA;
	const double cap = 0.13 + 0.13 * (1.0 - p_settings.sharpness) + 0.032 * hash(p_index, 81, p_seed);
	if (p_settings.cliff_faces > 0.0) {
		bedrock.fractures.push_back(make_fracture({ (spire ? -0.12 : -0.068) * hand, -0.065 },
				pyramidal ? 0.98 : 0.99, pyramidal ? 1.04 : 0.94, heading + (pyramidal ? 0.46 : 0.22),
				p_major && !tableland ? 0.978 : 1.0,
				tableland ? 0.41 : cap * (spire ? 0.70 : (pyramidal ? 0.75 : 1.0 + 0.22 * hand)),
				pyramidal ? 4 : 6, 0.115, p_index * 5, p_seed));

		if (p_major && !tableland) {
			struct Shoulder {
				Point center;
				double height, width, depth, cap;
			};
			const Shoulder shoulders[] = {
				{ { hand * (spire ? 0.54 : 0.47), 0.05 }, spire ? 0.61 : 0.65, 0.87, 0.62, 0.16 },
				{ { -hand * 0.28, 0.39 }, pyramidal ? 0.76 : 0.60, 0.79, 0.90, 0.13 },
				{ { -hand * (spire ? 0.31 : 0.27), -0.15 }, spire ? 0.79 : 0.83, 0.51, 0.63, 0.11 },
			};
			for (int i = 0; i < 3; ++i) {
				const Shoulder &shoulder = shoulders[i];
				const Point center = { shoulder.center.x + 0.04 * hash(p_index, 91 + i, p_seed),
					shoulder.center.z + 0.045 * hash(p_index, 95 + i, p_seed) };
				bedrock.fractures.push_back(make_fracture(center, shoulder.width, shoulder.depth,
						heading + (i + 1) * 0.70, shoulder.height + 0.045 * hash(p_index, 61 + i, p_seed),
						shoulder.cap, i == 1 ? 4 : 5, i ? 0.19 : 0.27, p_index * 5 + i + 1, p_seed));
			}
			bedrock.fractures.push_back(make_fracture({
					-hand * (spire ? 0.13 : 0.18) + 0.025 * hash(p_index, 126, p_seed),
					-0.15 + 0.045 * hash(p_index, 129, p_seed) },
					spire ? 0.29 : 0.33, 0.42, heading - 0.55, 1.041 + 0.019 * hash(p_index, 134, p_seed),
					0.041, 4, 0.22, p_index * 5 + 4, p_seed));
		}
	}

	if (p_settings.rock_ledges > 0.0) {
		struct Face {
			Point center;
			double level, width, depth, angle;
		};
		const Face faces[] = {
			{ { hand * 0.34, 0.40 }, 0.61, 0.79, 0.41, 0.28 },
			{ { -hand * 0.49, 0.14 }, 0.48, 0.65, 0.43, -0.93 },
			{ { hand * 0.16, -0.47 }, 0.72, 0.68, 0.44, 0.78 },
		};
		for (int i = 0; i < 3; ++i) {
			const Face &face = faces[i];
			const double dip = face.angle + 0.37 * hash(p_index, 66 + i, p_seed);
			bedrock.ledges.push_back({ { face.center.x + 0.10 * hash(p_index, 50 + i, p_seed),
											 face.center.z + 0.08 * hash(p_index, 56 + i, p_seed) },
				face.level + 0.069 * hash(p_index, 103 + i, p_seed), face.width, face.depth,
				std::cos(dip), std::sin(dip), 0.14 * hash(p_index, 110 + i, p_seed),
				(p_major ? 0.177 : 0.192) + 0.044 * hash(p_index, 118 + i, p_seed) });
		}
	}
	return bedrock;
}

double crag_elevation(double p_x, double p_z, const Bedrock &p_bedrock, const Settings &p_settings) {
	double elevation = 0.0;
	const double round = 0.027 + 0.114 * p_settings.rock_softness;
	const double wall_slope = 1.39 + 0.41 * p_settings.sharpness;
	const double apron_slope = 0.47 + 0.18 * p_settings.sharpness;
	for (const Fracture &block : p_bedrock.fractures) {
		const double dx = p_x - block.center.x;
		const double dz = p_z - block.center.z;
		const double along = dx * block.seam + dz * block.shear;
		const double across = -dx * block.shear + dz * block.seam;
		double edge = 0.0;
		for (int i = 0; i < block.wall_count; ++i) {
			const Point &plane = block.planes[i];
			const double distance = plane.x * dx + plane.z * dz;
			const double corner = std::max(0.0, round - std::abs(distance - edge)) / round;
			edge = std::max(edge, distance) + 0.25 * round * square(corner);
		}
		const double roof = block.height + block.tilt * along + block.rake * across -
				(0.15 + 0.12 * p_settings.sharpness) * std::abs(across);
		const double reach = std::max(0.0, edge - block.cap);
		const double knee = block.apron + 0.055 * block.height + 0.095 * clamp(across, -0.7, 0.7);
		const double run = std::max(0.0, reach - knee);
		const double wall = block.height + 0.02 + block.rake * 0.35 * along - std::min(reach, knee) * wall_slope -
				run * (apron_slope + run * 0.40);
		const double level = std::max(0.0, std::min(roof, wall));
		const double seam = std::max(0.0, 0.065 - std::abs(level - elevation)) / 0.065;
		elevation = std::max(elevation, level) + 0.01625 * square(seam);
	}
	return elevation;
}

double apply_rock_ledges(double p_level, double p_x, double p_z, const Bedrock &p_bedrock, double p_amount) {
	double profile = p_level;
	const double strength = std::pow(p_amount, 0.65) * 0.97;
	for (const Ledge &ledge : p_bedrock.ledges) {
		const double dx = p_x - ledge.center.x;
		const double dz = p_z - ledge.center.z;
		const double along = ledge.cos_dip * dx + ledge.sin_dip * dz;
		const double across = -ledge.sin_dip * dx + ledge.cos_dip * dz;
		const double region = std::hypot(along / ledge.width, across / ledge.depth);
		if (region >= 1.0) {
			continue;
		}
		const double relative = profile - (ledge.level + ledge.grade * along + 0.085 * across + 0.13 * square(along));
		const double weight = (1.0 - smoothstep(0.35, 1.0, region)) *
				(1.0 - smoothstep(0.31, 1.0, std::abs(relative) / ledge.breadth));
		profile -= relative * weight * strength;
	}
	return profile;
}

struct Spur {
	Point center;
	double start_height, end_height, dx, dz, length, dip;
};

struct HornValley {
	Point center;
	double dx, dz, length, depth, bend;
};

struct HornNotch {
	double position, turn, width;
};

struct HornProfile {
	double bend, rake, shoulder;
	std::array<Spur, 12> spurs;
	std::array<HornValley, 3> valleys;
	std::array<HornNotch, 3> notches;
};

HornProfile make_horn(int p_index, uint32_t p_seed) {
	struct Station {
		double x, z, height;
	};
	const Station starts[][4] = {
		{ { 0.005, -0.11, 0.895 }, { 0.44, -0.25, 0.69 }, { 0.69, -0.05, 0.51 }, { 1.22, 0.22, 0.11 } },
		{ { -0.04, 0.24, 0.75 }, { -0.37, 0.22, 0.59 }, { -0.66, 0.44, 0.50 }, { -1.29, 0.77, 0.07 } },
		{ { 0.06, 0.36, 0.70 }, { 0.18, 0.75, 0.47 }, { 0.04, 1.00, 0.38 }, { 0.13, 1.50, 0.045 } },
		{ { -0.025, -0.06, 0.88 }, { -0.37, -0.35, 0.63 }, { -0.71, -0.42, 0.31 }, { -0.90, -0.56, 0.055 } },
	};
	HornProfile form = {};
	form.bend = 0.11 + 0.06 * hash(p_index, 920, p_seed);
	form.rake = 0.12 + 0.07 * hash(p_index, 921, p_seed);
	form.shoulder = 0.49 + 0.065 * hash(p_index, 922, p_seed);
	const double notch_positions[] = { -0.24, 0.245, 0.61 };
	for (int i = 0; i < 3; ++i) {
		form.notches[i] = { notch_positions[i] + 0.055 * hash(p_index, 930 + i, p_seed),
			-0.48 + 0.23 * hash(p_index, 940 + i, p_seed),
			0.065 + 0.018 * hash(p_index, 950 + i, p_seed) };
	}
	for (int joint = 0; joint < 4; ++joint) {
		const double drift = 0.095 * hash(p_index, 1206 + joint, p_seed);
		const double height = 0.09 * hash(p_index, 1277 + joint, p_seed);
		Station shifted[4];
		for (int i = 0; i < 4; ++i) {
			const Station &start = starts[joint][i];
			shifted[i] = { start.x + drift * i, start.z - 0.75 * drift * i,
				start.height + (i == 1 || i == 2 ? height : 0.0) };
		}
		for (int i = 0; i < 3; ++i) {
			const Station &start = shifted[i];
			const Station &end = shifted[i + 1];
			const double dx = end.x - start.x;
			const double dz = end.z - start.z;
			const double distance = std::hypot(dx, dz);
			form.spurs[joint * 3 + i] = { { start.x, start.z }, start.height, end.height,
				dx / distance, dz / distance, distance, 0.95 + std::fmod(0.21 * joint, 0.47) };
		}
	}
	const double cuts[][6] = {
		{ 0.19, -0.01, 0.52, 1.02, 0.10, 0.16 },
		{ -0.14, 0.25, -0.35, 1.31, -0.11, 0.14 },
		{ -0.08, -0.20, -0.78, -0.12, -0.12, 0.13 },
	};
	for (int i = 0; i < 3; ++i) {
		const auto &cut = cuts[i];
		const double dx = cut[2] - cut[0];
		const double dz = cut[3] - cut[1];
		const double distance = std::hypot(dx, dz);
		form.valleys[i] = { { cut[0], cut[1] }, dx / distance, dz / distance, distance,
			cut[5], cut[4] + 0.075 * hash(p_index, 1394 + i, p_seed) };
	}
	return form;
}

double horn_elevation(double p_across, double p_along, const HornProfile &p_horn,
		const Settings &p_settings, double p_wear) {
	const double axis = p_along * (p_horn.bend + 0.20 * p_along) + 0.036 * std::sin(5.4 * p_along);
	const double section = p_across - axis;
	const double forward = std::max(0.0, p_along);
	const double backward = std::max(0.0, -p_along);
	const double round = 0.008 + 0.13 * square(1.0 - p_settings.sharpness) + 0.025 * p_settings.rock_softness;
	const double fore_run = std::hypot(forward, round) - round;
	const double back_run = std::hypot(backward, round) - round;
	const double shoulder = std::max(0.0, 1.0 - std::abs(forward - p_horn.shoulder) / 0.295);
	const double notch = std::max(0.0, 1.0 - std::abs(forward - p_horn.shoulder + 0.15) / 0.11);
	const double crest = 1.0 - 0.49 * (fore_run + square(fore_run)) - 0.86 * back_run - 0.78 * square(back_run) +
			p_settings.ridges * (0.125 * shoulder - 0.040 * notch);
	const double edge = std::hypot(section, round) - round;
	const double scarp_width = 0.12 + 0.042 * shoulder + 0.036 * std::cos(6.3 * p_along + 0.8);
	const double scarp_offset = 0.089 + 0.083 * shoulder + 0.049 * std::sin(5.0 * p_along);
	const double precipice = clamp(edge - scarp_offset, 0.0, scarp_width);
	const double apron = 0.46 * edge + 0.22 * square(edge);
	const double face = edge * (0.53 + forward * 0.17) + 0.35 * square(edge);
	const double rock_face = apron + precipice * (0.82 + 2.32 * p_settings.cliff_faces + 0.67 * p_settings.sharpness);
	const double wall = 1.0 - smoothstep(-0.055, 0.045, section);
	const double main = crest - mix(face, rock_face, wall);
	double spur = 0.0;
	for (const Spur &segment : p_horn.spurs) {
		const double ax = p_across - segment.center.x;
		const double az = p_along - segment.center.z;
		const double along = segment.dx * ax + segment.dz * az;
		const double cross = -segment.dz * ax + segment.dx * az;
		const double beyond = std::max({ -along, along - segment.length, 0.0 });
		const double lateral = std::hypot(cross, beyond * 1.45, round * 1.4) - round * 1.4;
		const double grade = segment.dip + (cross > 0.0 ? 0.34 : -0.10);
		const double roof = mix(segment.start_height, segment.end_height, clamp(along / segment.length, 0.0, 1.0));
		spur = std::max(spur, roof - lateral * grade * (0.84 + 0.28 * p_settings.ridges) - 0.62 * square(lateral));
	}
	const double meeting = std::max(0.0, 1.0 - std::abs(main - spur) / 0.13);
	double level = std::max(main, spur) + 0.0325 * square(meeting);
	if (level <= 0.0) {
		return 0.0;
	}
	const double outer = smoothstep(0.04, 0.17, edge) * (1.0 - smoothstep(0.74, 1.08, edge));
	const double shoulder_mask = smoothstep(0.16, 0.50, level);
	const double bench = 0.025 + 0.045 * p_settings.rock_ledges;
	for (const HornNotch &notch_profile : p_horn.notches) {
		const double trace = notch_profile.position + notch_profile.turn * edge + 0.17 * square(edge) + p_horn.rake * edge;
		const double width = notch_profile.width + 0.09 * edge;
		const double channel = 1.0 - smoothstep(0.0, width, std::abs(p_along - trace));
		const double spur_weight = std::max(0.0, 1.0 - std::abs(p_along - trace - width * 1.1) / (width * 1.75));
		const double depth = (0.023 + 0.065 * p_wear + 0.039 * p_settings.ridges) * mix(0.46, 1.3, wall);
		level += outer * shoulder_mask * (spur_weight * bench * p_settings.ruggedness - channel * depth);
	}
	for (const HornValley &valley : p_horn.valleys) {
		const double ax = p_across - valley.center.x;
		const double az = p_along - valley.center.z;
		const double progress = (valley.dx * ax + valley.dz * az) / valley.length;
		if (progress <= 0.03 || progress >= 1.0) {
			continue;
		}
		const double lateral = -valley.dz * ax + valley.dx * az - valley.bend * 4.0 * progress * (1.0 - progress);
		const double throat = 1.0 - smoothstep(0.008, 0.05 + 0.14 * progress, std::abs(lateral));
		const double breadth = smoothstep(0.04, 0.29, progress) * (1.0 - smoothstep(0.78, 1.0, progress));
		level -= throat * breadth * valley.depth * (0.60 + 0.65 * p_wear) * smoothstep(0.14, 0.34, level);
	}
	return std::max(0.0, level);
}

struct Peak {
	Point center;
	double elevation, width, depth, cos_heading, sin_heading, phase, tip, falloff, round;
	Bedrock bedrock;
	HornProfile horn;
	bool major;
};

std::vector<Peak> make_peaks(const Preset &p_preset, uint32_t p_seed, const Settings &p_settings) {
	const int original_count = p_preset.defaults.peak_count;
	const int count = p_settings.peak_count;
	std::vector<int> order(p_preset.peak_count);
	std::iota(order.begin(), order.end(), 0);
	std::stable_sort(order.begin(), order.end(), [&p_preset](int a, int b) {
		return p_preset.peaks[a].elevation > p_preset.peaks[b].elevation;
	});
	order.resize(original_count);

	struct Candidate {
		PeakSeed profile;
		bool major;
		int index;
	};
	std::vector<Candidate> candidates;
	std::vector<Point> summits;
	for (int i = 0; i < p_preset.peak_count; ++i) {
		const auto position = std::find(order.begin(), order.end(), i);
		const bool major = position != order.end();
		if (major && position - order.begin() >= count) {
			continue;
		}
		PeakSeed profile = p_preset.peaks[i];
		if (major && count == 1 && original_count > 1) {
			profile.x *= 0.36;
			profile.z *= 0.36;
		}
		candidates.push_back({ profile, major, i });
		if (major) {
			summits.push_back({ profile.x, profile.z });
		}
	}
	const double rotation = PI * hash(87, 42, p_seed);
	for (int i = original_count; i < count; ++i) {
		Point best = {};
		double best_score = -std::numeric_limits<double>::infinity();
		for (int candidate = 0; candidate < 42; ++candidate) {
			const double radius = 0.22 + 0.22 * (1.0 + hash(candidate, i + 100, p_seed));
			const double angle = rotation + 2.3999632297 * candidate;
			Point center = { radius * std::cos(angle), radius * std::sin(angle) * (p_preset.shape == RIDGE ? 0.66 : 1.0) };
			double minimum = std::numeric_limits<double>::infinity();
			for (const Point &summit : summits) {
				minimum = std::min(minimum, std::hypot(center.x - summit.x, center.z - summit.z));
			}
			const double bowl = p_preset.shape == CIRQUE && center.z > -0.22 ? (1.0 - std::abs(center.x)) * 0.17 : 0.0;
			const double score = minimum - radius * 0.21 - bowl;
			if (score > best_score) {
				best = center;
				best_score = score;
			}
		}
		const int index = i + 17;
		const double elevation = 0.76 + hash(index, 44, p_seed) * 0.16;
		const double width = 0.71 + hash(index, 45, p_seed) * 0.12;
		const double depth = 0.69 + hash(index, 46, p_seed) * 0.13;
		const double angle = std::atan2(best.z, best.x) + hash(index, 47, p_seed) * 0.58;
		candidates.push_back({ { best.x, best.z, elevation, width, depth, angle, 0.26, 1.38 }, true, index });
		summits.push_back(best);
	}
	const double packing = std::min(1.0, std::sqrt((original_count + 2.0) / (count + 2.0)));
	const double sharpening = p_settings.sharpness - p_preset.defaults.sharpness;
	const double jitter = count == original_count ? 1.0 : 0.58;
	std::vector<Peak> peaks;
	for (const Candidate &candidate : candidates) {
		const PeakSeed &seed = candidate.profile;
		const int index = candidate.index;
		const bool major = candidate.major;
		const double heading = seed.angle + hash(index, 31, p_seed) * 0.40;
		const double spread = p_settings.spread / (1.0 + std::max(0.0, p_settings.spread - 1.0) * 0.84 * std::hypot(seed.x, seed.z));
		Peak peak = {};
		peak.center = { seed.x * spread + hash(index, 21, p_seed) * 0.067 * jitter,
			seed.z * spread + hash(index, 22, p_seed) * 0.075 * jitter };
		peak.elevation = seed.elevation * (1.0 + hash(index, 23, p_seed) * 0.11);
		peak.width = seed.width * (1.0 + hash(index, 24, p_seed) * 0.16) * (major ? packing : 1.0);
		peak.depth = seed.depth * (1.0 + hash(index, 25, p_seed) * 0.16) * (major ? packing : 1.0);
		peak.cos_heading = std::cos(heading);
		peak.sin_heading = std::sin(heading);
		peak.phase = hash(index, 26, p_seed) * PI;
		peak.tip = clamp(seed.tip + sharpening * (major ? 0.87 : 0.33) - 0.12 * (p_settings.rock_softness - 0.32), 0.0, 0.88);
		peak.falloff = clamp(seed.falloff + sharpening * 1.08, 0.65, 2.65);
		peak.round = std::max(0.0, -sharpening) * 0.31 + 0.14 * std::pow(p_settings.rock_softness, 1.7);
		peak.major = major;
		peak.bedrock = make_bedrock(p_preset.shape, index, p_seed, major, p_settings);
		if (p_preset.shape == HORN && major) {
			peak.horn = make_horn(index, p_seed);
		}
		peaks.push_back(std::move(peak));
	}
	return peaks;
}


double valley_floor(double p_boundary, double p_base_level) {
	return p_base_level * 0.44 * smoothstep(0.11, 0.59, p_boundary);
}

struct RubbleBand {
	double rate;
	double amplitude;
	uint32_t seed;
};

struct RangeLink {
	const Peak *left, *right;
	Point saddle;
	double direction, width;
};

class Landscape {
	const Preset &preset;
	const Settings &settings;
	uint32_t seed;
	std::vector<Peak> peaks;
	std::vector<RangeLink> range_links;
	std::array<RubbleBand, 3> rubble_bands;
	const double heading, cos_heading, sin_heading, strata, cos_strata, sin_strata, phase;
	const double bend, ridge_weight, gully_count, gully_frequency, frequency, number_of_layers, crown_width, wear, solid_wear;

	double shape_range(double p_height, double p_x, double p_z) const {
		double height = p_height;
		double incision = 0.0;
		for (const RangeLink &link : range_links) {
			const Peak &left = *link.left;
			const Peak &right = *link.right;
			const double progress = clamp((p_x - left.center.x) / std::max(0.001, right.center.x - left.center.x), 0.0, 1.0);
			const double side = p_z - mix(left.center.z, right.center.z, progress);
			const double crest = 4.0 * progress * (1.0 - progress);
			const double flank = std::max(0.0, 1.0 - std::abs(side) / (side < 0.0 ? 0.40 : 0.65));
			height = std::max(height, mix(left.elevation, right.elevation, progress) *
					(0.32 + settings.ridges * 0.29) * crest * flank);
			const double descent = p_z - link.saddle.z;
			const double center = link.saddle.x + link.direction * descent + 0.04 * square(descent);
			const double half_width = link.width * (0.58 + 1.13 * clamp(descent, 0.0, 0.95));
			const double floor = 1.0 - smoothstep(0.12, 1.12, std::abs(p_x - center) / half_width);
			const double opening = smoothstep(-0.17, 0.25, descent) * (1.0 - smoothstep(0.54, 1.03, descent));
			incision = std::max(incision, floor * opening);
		}
		return height * (1.0 - incision * (0.22 + 0.29 * wear));
	}

	double shape_valley(double p_height, double p_x, double p_z) const {
		const double downstream = smoothstep(-0.55, 0.77, p_z);
		const double meander = 0.09 * hash(13, 21, seed);
		const double center = -0.060 + 0.15 * downstream + meander * std::sin(downstream * PI * 1.5);
		const double half_width = mix(0.19, 0.35, downstream) * (0.94 + 0.18 * wear);
		const double side = std::abs((p_x - center) / half_width);
		const double floor = mix(0.36, 0.067, std::pow(downstream, 0.65));
		const double section = floor + (0.43 + 0.07 * downstream) * smoothstep(0.36, 1.19, side);
		const double strength = smoothstep(-0.66, -0.27, p_z) * (1.0 - smoothstep(0.90, 1.25, side));
		return p_height - std::max(0.0, p_height - section) * strength;
	}

public:
	Landscape(const Preset &p_preset, uint32_t p_seed, const Settings &p_settings, int p_segments) :
			preset(p_preset),
			settings(p_settings),
			seed(p_seed),
			peaks(make_peaks(p_preset, p_seed, p_settings)),
			heading(hash(11, 20, seed) * 0.32),
			cos_heading(std::cos(heading)),
			sin_heading(std::sin(heading)),
			strata(hash(12, 20, seed) * PI),
			cos_strata(std::cos(strata)),
			sin_strata(std::sin(strata)),
			phase(hash(18, 21, seed) * PI),
			bend(0.037 + 0.089 * settings.ruggedness),
			ridge_weight((0.16 + settings.ridges * (2.20 + 1.20 * settings.ruggedness)) * (1.12 - 0.41 * settings.rock_softness)),
			gully_count(std::round(clamp(5.0 / std::sqrt(settings.erosion_scale), 3.0, 8.0))),
			gully_frequency(1.0 / settings.erosion_scale),
			frequency(1.0 / settings.detail_scale),
			number_of_layers((4.8 + 1.2 * hash(7, 19, seed)) * frequency),
			crown_width(clamp(0.33 - (settings.sharpness - preset.defaults.sharpness) * 0.16, 0.21, 0.52)),
			wear(settings.erosion * mix(0.39, 1.49, settings.erosion_duration)),
			solid_wear(wear * (1.0 - 0.54 * settings.cliff_faces)) {
		if (preset.shape == ALPINE_RANGE) {
			std::vector<const Peak *> summits;
			for (const Peak &peak : peaks) {
				if (peak.major) {
					summits.push_back(&peak);
				}
			}
			std::stable_sort(summits.begin(), summits.end(), [](const Peak *p_left, const Peak *p_right) {
				return p_left->center.x < p_right->center.x;
			});
			for (int i = 1; i < int(summits.size()); ++i) {
				const Peak *left = summits[i - 1];
				const Peak *right = summits[i];
				const double fraction = 0.46 + 0.09 * hash(i - 1, 1679, seed);
				range_links.push_back({ left, right, { mix(left->center.x, right->center.x, fraction),
					mix(left->center.z, right->center.z, fraction) },
					0.24 * hash(i - 1, 1699, seed), clamp((right->center.x - left->center.x) * 0.26, 0.023, 0.090) });
			}
		}

		const double rates[] = { 22.0, 44.0, 89.0 };
		const double amplitudes[] = { 0.018, 0.009, 0.004 };
		for (int octave = 0; octave < 3; ++octave) {
			const double rate = rates[octave] * frequency;
			rubble_bands[octave] = { rate, amplitudes[octave] * (1.0 - smoothstep(0.60, 1.08, rate / (p_segments * 0.5))),
				seed + 35U + uint32_t(octave) };
		}
	}

	double footprint(double p_x, double p_z) const {
		if (preset.shape == HORN) {
			const double support = std::max({ 0.90 * p_x - 0.34 * p_z, -0.91 * p_x - 0.31 * p_z,
				-0.39 * p_x + 0.94 * p_z, 0.27 * p_x + 0.84 * p_z, -0.13 * p_x - 1.12 * p_z, 0.79 * p_x + 0.60 * p_z });
			const double edge = 0.75 - support + 0.039 * noise(p_x * 4.1, p_z * 4.1, seed + 1508) +
					0.032 * noise(p_x * 8.5, p_z * 8.5, seed + 1631);
			return std::min(edge, 0.965 - std::max(std::abs(p_x), std::abs(p_z)));
		}
		const double angle = std::atan2(p_z, p_x);
		return 0.90 + 0.043 * std::cos(3.0 * angle + phase) + 0.033 * std::sin(5.0 * angle - phase) +
				0.021 * std::cos(8.0 * angle + 2.0 * phase) - std::hypot(p_x, p_z);
	}

	double elevation(double p_x, double p_z, double p_boundary) const {
		const double rotated_x = cos_heading * p_x - sin_heading * p_z;
		const double rotated_z = sin_heading * p_x + cos_heading * p_z;
		const double warp_x = bend * (noise(p_x * 3.9, p_z * 3.9, seed + 532) + 0.33 * noise(p_x * 8.6, p_z * 8.6, seed + 481));
		const double warp_z = bend * (noise(p_x * 3.9, p_z * 3.9, seed + 678) + 0.33 * noise(p_x * 8.6, p_z * 8.6, seed + 194));
		const double u = rotated_x + warp_x;
		const double v = rotated_z + warp_z;
		const bool horn = preset.shape == HORN;
		const bool tableland = preset.shape == MESA;
		double height = 0.0;
		for (const Peak &peak : peaks) {
			double dx = u - peak.center.x;
			const double dz = v - peak.center.z;
			if (settings.lean != 0.0) {
				const double leverage = 1.0 - smoothstep(0.08, 0.92, std::hypot(dx / peak.width, dz / peak.depth));
				dx -= settings.lean * 0.255 * leverage * (0.52 + peak.elevation * 0.48);
			}
			const double px = (peak.cos_heading * dx + peak.sin_heading * dz) / peak.width;
			const double pz = (-peak.sin_heading * dx + peak.cos_heading * dz) / peak.depth;
			double radius = std::hypot(px, pz);
			if (horn) {
				const double triangular = 1.40 * std::max({ px, -0.5 * px + 0.866 * pz, -0.5 * px - 0.866 * pz });
				radius = mix(radius, triangular, 0.76);
			} else if (tableland) {
				radius = mix(radius, std::max(std::abs(px), std::abs(pz)), 0.75);
			}
			if (radius > (settings.cliff_faces > 0.0 ? 1.82 : 1.58)) {
				continue;
			}

			const double angle = std::atan2(pz, px);
			const double ribs = 0.11 * std::cos(3.0 * angle + peak.phase + radius * 1.31) +
					0.07 * std::sin(5.0 * angle - peak.phase - radius * 1.65) +
					0.06 * (0.5 - std::abs(std::sin(4.0 * angle + 1.4 * radius + peak.phase)));
			double distance = radius * (1.0 + ribs * ridge_weight);
			if (peak.round > 0.0) {
				distance = (std::hypot(distance, peak.round) - peak.round) / (std::hypot(1.0, peak.round) - peak.round);
			}
			const double local_warp_x = (peak.cos_heading * warp_x + peak.sin_heading * warp_z) / peak.width;
			const double local_warp_z = (-peak.sin_heading * warp_x + peak.cos_heading * warp_z) / peak.depth;
			const bool horn_peak = horn && peak.major;
			double level;
			if (horn_peak) {
				level = peak.elevation * horn_elevation(px - 0.73 * local_warp_x, pz - 0.73 * local_warp_z, peak.horn, settings, wear);
			} else if (tableland) {
				const double shelf = 0.46 - settings.sharpness * 0.25;
				const double rim = 1.0 - smoothstep(shelf, shelf + 0.13, distance);
				const double talus = std::pow(clamp((1.10 - distance) / 0.84, 0.0, 1.0), 1.36);
				level = peak.elevation * (0.72 * rim * (1.0 - 0.13 * settings.sharpness * distance / shelf) + 0.28 * talus);
			} else {
				const double flank = std::pow(std::max(0.0, 1.0 - distance), peak.falloff);
				const double crown_radius = std::min(1.0, distance / crown_width);
				const double crown = std::pow(1.0 - std::pow(crown_radius, 1.35), 1.19);
				const double shoulder = smoothstep(0.24, 0.81, distance) * (1.0 - smoothstep(0.81, 1.20, distance)) * 0.050;
				level = peak.elevation * (flank * (1.0 - peak.tip) + crown * peak.tip + shoulder);
			}
			if (!horn_peak && (settings.cliff_faces > 0.0 || settings.rock_ledges > 0.0)) {
				const double distortion = 1.0 + 0.61 * ribs * settings.ridges;
				const double rock_x = (px - 0.77 * local_warp_x) * distortion;
				const double rock_z = (pz - 0.77 * local_warp_z) * distortion;
				if (settings.cliff_faces > 0.0) {
					const double slab_height = crag_elevation(rock_x, rock_z, peak.bedrock, settings);
					const double above_apron = tableland ? 1.0 : mix(0.64, 1.0, smoothstep(0.04, 0.59, slab_height));
					const double weight = settings.cliff_faces * (peak.major ? 1.0 : 0.76) *
							(1.0 - 0.12 * settings.rock_softness) * above_apron;
					level = mix(level, peak.elevation * slab_height, weight);
				}
				if (settings.rock_ledges > 0.0) {
					level = peak.elevation * apply_rock_ledges(level / peak.elevation, rock_x, rock_z, peak.bedrock, settings.rock_ledges);
				}
			}
			if (wear > 0.0 && !horn_peak) {
				const double drainage = gully_count * angle + peak.phase + radius * 3.6 * gully_frequency +
						0.83 * std::sin(2.0 * angle + peak.phase) + 0.52 * std::sin(3.0 * angle - 1.4 * radius);
				const double channel = (1.0 + std::cos(drainage)) * 0.5;
				const double slope = smoothstep(0.10, 0.36, radius) * (1.0 - smoothstep(0.64, 1.13, radius));
				level *= 1.0 - square(square(channel)) * slope * solid_wear * (tableland ? 0.09 : 0.28);
			}
			const double overlap = std::max(0.062 - std::abs(height - level), 0.0) / 0.062;
			height = std::max(height, level) + square(overlap) * 0.0155;
		}

		if (!range_links.empty()) {
			height = shape_range(height, u, v);
		}
		if (preset.shape == GLACIAL_VALLEY && settings.peak_count >= 2) {
			height = shape_valley(height, u, v);
		}
		if (preset.shape == CIRQUE) {
			const double width = mix(0.34, 0.52, smoothstep(-0.23, 0.61, v));
			const double side = std::abs(u + 0.075 * v) / width;
			const double floor = 0.08 + 0.15 * (1.0 - smoothstep(-0.29, 0.69, v)) + 0.10 * square(side);
			const double mask = 0.94 * smoothstep(-0.55, -0.18, v) * (1.0 - smoothstep(0.41, 0.99, side));
			height -= std::max(0.0, height - floor) * mask;
		}

		const double base = horn ? 0.13 + 0.032 * noise((u + 0.32 * v) * 5.3, v * 4.6, seed + 1533) : 0.085;
		const double bulk = base * std::pow(std::min(1.0, p_boundary / 0.67), 1.24);
		const double along = u * cos_strata - v * sin_strata;
		const double across = u * sin_strata + v * cos_strata;
		const double strata_warp = noise(u * 6.7 * frequency, v * 6.7 * frequency, seed + 211);
		const double tilt = (tableland ? 0.085 : 0.28) * along + 0.07 * across;
		const double strata_phase = (height + tilt + strata_warp * 0.060) * number_of_layers;
		const double stratum = strata_phase - std::floor(strata_phase);
		const double shelf = (smoothstep(0.26, 0.80, stratum) - stratum) / number_of_layers;
		const double ledge = settings.terraces * shelf * smoothstep(0.05, 0.25, height) * (1.0 - 0.39 * settings.rock_softness);
		const double channel = 1.0 - std::abs(noise((u + 0.34 * v) * 12.0 * gully_frequency, v * 7.0 * gully_frequency, seed + 882));
		const double cut = wear * std::pow(channel, 3.6) * (0.020 + 0.084 * height) * smoothstep(0.03, 0.19, height);
		double rubble = 0.0;
		for (const RubbleBand &band : rubble_bands) {
			if (band.amplitude > 0.0) {
				rubble += band.amplitude * noise(u * band.rate, v * band.rate, band.seed);
			}
		}
		const double rock = height + bulk + settings.ruggedness * rubble * (1.0 - 0.48 * settings.cliff_faces) + ledge - cut;
		const double floor = valley_floor(p_boundary, settings.base_level);
		const double blend = std::max(0.048 - std::abs(rock - floor), 0.0) / 0.048;
		const double surface = std::max(rock, floor) + 0.012 * square(blend);
		if (!horn) {
			return surface * smoothstep(0.0, 0.21, p_boundary);
		}

		const double apron = p_boundary * (1.59 + 0.37 * p_boundary);
		const double join = std::max(0.0, 1.0 - std::abs(surface - apron) / 0.14);
		const double capped = std::min(surface, apron);
		return (capped - std::min(0.035, capped * 0.40) * square(join)) * smoothstep(0.0, 0.14, p_boundary);
	}
};

struct JointPanel {
	double panel, joint, lip, slip;
};

JointPanel joint_panel(double p_strike, double p_dip, uint32_t p_seed) {
	const int a = int(std::floor(p_strike));
	const int b = int(std::floor(p_dip));
	double nearest = std::numeric_limits<double>::infinity();
	double next = nearest;
	int site_a = 0;
	int site_b = 0;
	double site_x = 0.0;
	double site_z = 0.0;
	for (int z = b - 1; z <= b + 1; ++z) {
		for (int x = a - 1; x <= a + 1; ++x) {
			const double dx = p_strike - (x + 0.50 + 0.39 * hash(x, z, p_seed + 177));
			const double dz = p_dip - (z + 0.50 + 0.39 * hash(x, z, p_seed + 863));
			const double distance = square(dx) + square(dz);
			if (distance < nearest) {
				next = nearest;
				nearest = distance;
				site_a = x;
				site_b = z;
				site_x = dx;
				site_z = dz;
			} else if (distance < next) {
				next = distance;
			}
		}
	}
	const double edge = next - nearest;
	const double lip = smoothstep(0.020, 0.43, edge);
	const double slip = hash(site_a, site_b, p_seed + 146);
	return { lip * (0.46 + 0.48 * slip + 0.88 * site_x + 0.54 * site_z), 1.0 - smoothstep(0.0, 0.14, edge), lip, slip };
}

struct TerrainGrid {
	int segments;
	Vector3 size;
	std::vector<float> height, outline;

	TerrainGrid(int p_segments, const Vector3 &p_size) :
			segments(p_segments),
			size(p_size),
			height((segments + 1) * (segments + 1)),
			outline(height.size()) {}
};

void expose_bedrock(TerrainGrid &r_grid, const Settings &p_settings, Shape p_shape, uint32_t p_seed) {
	if (p_settings.cliff_faces == 0.0 && p_settings.rock_ledges == 0.0 && p_settings.ruggedness == 0.0) {
		return;
	}
	const std::vector<float> source = r_grid.height;
	const int segments = r_grid.segments;
	const int side = segments + 1;
	const double normalizer = 2.0 / segments;
	const double relief = r_grid.size.y;
	const double dx = 2.0 * r_grid.size.x / segments;
	const double dz = 2.0 * r_grid.size.z / segments;
	const double frequency = 1.0 / std::sqrt(p_settings.detail_scale);
	const double strike_rate = (4.45 + 0.82 * hash(2, 61, p_seed)) * frequency;
	const double dip_rate = (6.94 + 0.98 * hash(4, 61, p_seed)) * frequency;
	const double layer_rate = (6.7 + 1.15 * hash(21, 38, p_seed)) * frequency;
	const double fine_detail = 1.0 - smoothstep(0.14, 0.40, dip_rate * 2.0 / segments);
	const double strike_angle = PI * hash(8, 54, p_seed);
	const double cos_angle = std::cos(strike_angle);
	const double sin_angle = std::sin(strike_angle);
	const bool tableland = p_shape == MESA;
	const bool horn = p_shape == HORN;
	const double sediment_dip = tableland ? 0.065 : 0.29 + 0.09 * hash(12, 80, p_seed);
	const double fracture_strength = (0.25 + 0.75 * p_settings.ruggedness) * (1.0 - 0.70 * p_settings.rock_softness) * fine_detail;
	for (int z = 1; z < segments; ++z) {
		const double nz = z * normalizer - 1.0;
		for (int x = 1; x < segments; ++x) {
			const int i = z * side + x;
			const double rim = r_grid.outline[i];
			const double altitude = source[i] / relief;
			if (rim < 0.081 || altitude < 0.065) {
				continue;
			}
			const double gx = (double(source[i + 1]) - source[i - 1]) / dx;
			const double gz = (double(source[i + side]) - source[i - side]) / dz;
			const double grade = std::hypot(gx, gz);
			const double exposure = (horn ? smoothstep(0.76, 2.20, grade) : smoothstep(0.34, 1.27, grade)) *
					smoothstep(0.064, 0.24, altitude);
			const double talus = smoothstep(0.15, 0.51, grade) * (1.0 - smoothstep(0.72, 1.26, grade)) *
					smoothstep(0.065, 0.22, altitude) * (1.0 - smoothstep(0.39, 0.70, altitude));
			if (exposure < 0.001 && talus < 0.001) {
				continue;
			}

			const double nx = x * normalizer - 1.0;
			const double strike = cos_angle * nx - sin_angle * nz;
			const double dip = sin_angle * nx + cos_angle * nz;
			const double bending = noise(strike * 3.1, dip * 2.8, p_seed + 453);
			const double waviness = noise(strike * 8.1, dip * 6.2, p_seed + 467);
			double joint_relief = 0.0;
			double bedding = 0.0;
			if (exposure >= 0.001 && (p_settings.cliff_faces > 0.0 || p_settings.rock_ledges > 0.0)) {
				const JointPanel joint = joint_panel((strike + 0.37 * altitude + 0.038 * bending) * strike_rate,
						(dip - 0.24 * altitude + 0.06 * waviness) * dip_rate, p_seed + 941);
				joint_relief = p_settings.cliff_faces * (joint.panel * 0.095 - joint.joint * 0.021);
				const double plane = altitude + sediment_dip * dip + 0.081 * strike + (tableland ? 0.034 : 0.077) * bending +
						joint.lip * joint.slip * (tableland ? 0.024 : 0.041);
				const double phase = plane * layer_rate;
				const double layer = phase - std::floor(phase);
				const double slab = smoothstep(0.22, 0.66, layer) * (1.0 - smoothstep(0.71, 0.98, layer));
				const double continuity = smoothstep(-0.47, 0.41, bending + 0.52 * waviness + 0.22 * joint.slip);
				bedding = p_settings.rock_ledges * (slab - 0.25) * (0.061 + 0.042 * continuity) *
						(tableland ? 0.78 + 0.22 * joint.lip : 0.39 + 0.61 * joint.lip);
			}
			const double debris = talus * (noise((strike + 0.36 * dip) * 20.0 * frequency, (dip - altitude * 0.31) * 12.0 * frequency, p_seed + 417) +
					0.30 * waviness) * (0.010 + 0.018 * p_settings.erosion * p_settings.deposition) * p_settings.ruggedness * fine_detail;
			const double rim_blend = smoothstep(0.081, 0.27, rim);
			r_grid.height[i] = std::max(0.0, source[i] + relief * rim_blend * (fracture_strength * exposure * (joint_relief + bedding) + debris));
		}
	}
}

double sample_grid(const std::vector<float> &p_grid, int p_cells, double p_x, double p_z) {
	const int i = std::min(p_cells - 1, int(std::floor(p_x)));
	const int j = std::min(p_cells - 1, int(std::floor(p_z)));
	const int stride = p_cells + 1;
	const int offset = i + j * stride;
	return mix(mix(p_grid[offset], p_grid[offset + 1], p_x - i),
			mix(p_grid[offset + stride], p_grid[offset + stride + 1], p_x - i), p_z - j);
}

std::vector<float> smooth_grid(const std::vector<float> &p_grid, int p_cells) {
	const int side = p_cells + 1;
	std::vector<float> horizontal(p_grid.size());
	std::vector<float> result(p_grid.size());
	for (int z = 0; z < side; ++z) {
		const int row = z * side;
		for (int x = 0; x < side; ++x) {
			horizontal[row + x] = (p_grid[row + std::max(0, x - 2)] + 4.0 * p_grid[row + std::max(0, x - 1)] + 6.0 * p_grid[row + x] +
					4.0 * p_grid[row + std::min(p_cells, x + 1)] + p_grid[row + std::min(p_cells, x + 2)]) / 16.0;
		}
	}
	for (int z = 0; z < side; ++z) {
		const int a = std::max(0, z - 2) * side;
		const int b = std::max(0, z - 1) * side;
		const int c = z * side;
		const int d = std::min(p_cells, z + 1) * side;
		const int e = std::min(p_cells, z + 2) * side;
		for (int x = 0; x < side; ++x) {
			result[c + x] = (horizontal[a + x] + 4.0 * horizontal[b + x] + 6.0 * horizontal[c + x] +
					4.0 * horizontal[d + x] + horizontal[e + x]) / 16.0;
		}
	}
	return result;
}

struct Spline {
	std::array<int, 4> indices;
	std::array<double, 4> weights;
};

Spline spline_weights(double p_value, int p_cells) {
	const int whole = int(std::floor(p_value));
	const double t = p_value - whole;
	const double t2 = square(t);
	const double t3 = t2 * t;
	const double complement = 1.0 - t;
	return { { std::max(0, whole - 1), whole, std::min(p_cells, whole + 1), std::min(p_cells, whole + 2) },
		{ complement * square(complement) / 6.0, (4.0 - 6.0 * t2 + 3.0 * t3) / 6.0,
			(1.0 + 3.0 * t + 3.0 * t2 - 3.0 * t3) / 6.0, t3 / 6.0 } };
}

// Routing on a separate smoothed grid keeps the approximate runoff widths independent of tessellation.
void carve_drainage(TerrainGrid &r_grid, const Settings &p_settings, uint32_t p_seed) {
	const int cells = int(std::round(clamp(80.0 / std::sqrt(p_settings.erosion_scale), 46.0, 114.0)));
	const int side = cells + 1;
	const int count = side * side;
	const int segments = r_grid.segments;
	const double relief = r_grid.size.y;
	std::vector<float> elevations(count);
	std::vector<float> runoff(count);
	std::vector<float> sediment(count);
	std::vector<float> modification(count);
	const double dx = double(r_grid.size.x) / cells;
	const double dz = double(r_grid.size.z) / cells;
	const double diagonal = 1.0 / std::hypot(dx, dz);
	const int offset[] = { -side - 1, -side, -side + 1, -1, 1, side - 1, side, side + 1 };
	const double inverse_distance[] = { diagonal, 1.0 / dz, diagonal, 1.0 / dx, 1.0 / dx, diagonal, 1.0 / dz, diagonal };
	for (int z = 0; z < side; ++z) {
		for (int x = 0; x < side; ++x) {
			const int index = z * side + x;
			elevations[index] = sample_grid(r_grid.height, segments, double(x) / cells * segments, double(z) / cells * segments);
			runoff[index] = 1.0 + 0.27 * noise(double(x) / cells * 7.0, double(z) / cells * 7.0, p_seed + 1457);
		}
	}
	const std::vector<float> guide = smooth_grid(elevations, cells);
	std::vector<int> elevated;
	for (int z = 1; z < cells; ++z) {
		for (int x = 1; x < cells; ++x) {
			const int i = z * side + x;
			if (guide[i] >= relief * 0.007) {
				elevated.push_back(i);
			}
		}
	}
	std::stable_sort(elevated.begin(), elevated.end(), [&](int p_a, int p_b) {
		return guide[p_a] > guide[p_b];
	});
	const double amplitude = p_settings.erosion * relief * mix(0.39, 1.57, p_settings.erosion_duration);
	const double exponent = mix(2.85, 1.55, p_settings.rock_softness);
	const double settling_grade = std::tan(p_settings.deposit_angle * PI / 180.0);
	for (int i : elevated) {
		double weights[8];
		double sum_weight = 0.0;
		double slope_sum = 0.0;
		for (int direction = 0; direction < 8; ++direction) {
			const double slope = std::max(0.0, (double(guide[i]) - guide[i + offset[direction]]) * inverse_distance[direction]);
			const double weight = std::pow(slope, exponent);
			weights[direction] = weight;
			sum_weight += weight;
			slope_sum += slope * weight;
		}
		const double altitude = elevations[i] / relief;
		const double grade = sum_weight > 0.0 ? slope_sum / sum_weight : 0.0;
		const double catchment = smoothstep(0.00028, 0.011, (runoff[i] - 1.0) / (cells * cells));
		const double downcut = amplitude * 0.26 * catchment * smoothstep(0.095, 0.80, grade) * smoothstep(0.025, 0.28, altitude);
		const double low_velocity = 1.0 - smoothstep(settling_grade * 0.25, settling_grade * 1.75, grade);
		const double apron = 1.0 - smoothstep(0.30, 0.62, altitude);
		const double suspended = sediment[i] + downcut;
		const double deposit = std::min(amplitude * 0.105, suspended * p_settings.deposition * 0.82 * apron * low_velocity);
		modification[i] = deposit - downcut;
		if (sum_weight > 0.0) {
			for (int direction = 0; direction < 8; ++direction) {
				const int receiver = i + offset[direction];
				const double fraction = weights[direction] / sum_weight;
				runoff[receiver] = runoff[receiver] + runoff[i] * fraction;
				sediment[receiver] = sediment[receiver] + (suspended - deposit) * fraction;
			}
		}
	}

	std::vector<Spline> spline(segments + 1);
	for (int i = 0; i <= segments; ++i) {
		spline[i] = spline_weights(double(i) / segments * cells, cells);
	}
	for (int z = 0; z <= segments; ++z) {
		const Spline &vertical = spline[z];
		for (int x = 0; x <= segments; ++x) {
			const int index = z * (segments + 1) + x;
			const double boundary = r_grid.outline[index];
			if (boundary <= 0.025) {
				continue;
			}
			const Spline &horizontal = spline[x];
			double adjustment = 0.0;
			for (int row = 0; row < 4; ++row) {
				const int start = vertical.indices[row] * side;
				double along_row = 0.0;
				for (int column = 0; column < 4; ++column) {
					along_row += modification[start + horizontal.indices[column]] * horizontal.weights[column];
				}
				adjustment += along_row * vertical.weights[row];
			}
			const double floor = relief * valley_floor(boundary, p_settings.base_level);
			r_grid.height[index] = std::max(floor, r_grid.height[index] + adjustment * smoothstep(0.025, 0.17, boundary));
		}
	}
}

TerrainGrid build_grid(const Preset &p_preset, const Settings &p_settings, const Vector3 &p_size, int p_segments, uint32_t p_seed) {
	const Landscape landscape(p_preset, p_seed, p_settings, p_segments);
	TerrainGrid grid(p_segments, p_size);
	const int side = p_segments + 1;
	const double clearance = p_preset.shape == HORN ? 0.00002 : 0.0;
	for (int z = 0; z < side; ++z) {
		const double nz = 2.0 * z / p_segments - 1.0;
		for (int x = 0; x < side; ++x) {
			const double nx = 2.0 * x / p_segments - 1.0;
			const int index = z * side + x;
			const double boundary = landscape.footprint(nx, nz);
			grid.outline[index] = boundary;
			if (boundary > 0.0) {
				grid.height[index] = std::max(clearance, landscape.elevation(nx, nz, boundary) * p_size.y);
			}
		}
	}
	expose_bedrock(grid, p_settings, p_preset.shape, p_seed);
	const std::vector<float> smoothed = smooth_grid(grid.height, p_segments);
	const double relaxation = 0.14 + 0.65 * p_settings.rock_softness;
	for (int i = 0; i < int(grid.height.size()); ++i) {
		grid.height[i] = mix(grid.height[i], smoothed[i], relaxation * smoothstep(0.016, 0.12, grid.outline[i]));
	}
	if (p_settings.erosion > 0.0) {
		carve_drainage(grid, p_settings, p_seed);
	}
	return grid;
}

class MountainSurface {
	const TerrainGrid &grid;
	const int side;
	PackedVector3Array positions, normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;
	std::vector<Vector3> normal_field;
	std::vector<int> grid_vertices;
	HashMap<uint64_t, int> intersections;

	int add_vertex(double p_u, double p_v, double p_height, const Vector3 &p_normal) {
		const int index = positions.size();
		positions.push_back(Vector3((p_u - 0.5) * grid.size.x, p_height, (p_v - 0.5) * grid.size.z));
		normals.push_back(p_normal);
		uvs.push_back(Vector2(p_u, 1.0 - p_v));
		return index;
	}

	int grid_vertex(int p_sample) {
		int &index = grid_vertices[p_sample];
		if (index == -1) {
			index = add_vertex(double(p_sample % side) / grid.segments, double(p_sample / side) / grid.segments,
					grid.height[p_sample], normal_field[p_sample]);
		}
		return index;
	}

	int cut_vertex(int p_a, int p_b) {
		const uint64_t key = uint64_t(std::min(p_a, p_b)) * grid.height.size() + uint64_t(std::max(p_a, p_b));
		if (const int *found = intersections.getptr(key)) {
			return *found;
		}
		const double t = double(grid.outline[p_a]) / (double(grid.outline[p_a]) - grid.outline[p_b]);
		const double u = mix(p_a % side, p_b % side, t) / grid.segments;
		const double v = mix(p_a / side, p_b / side, t) / grid.segments;
		const int index = add_vertex(u, v, 0.0, Vector3(0, 1, 0));
		intersections.insert(key, index);
		return index;
	}

	void add_triangle(int p_a, int p_b, int p_c) {
		// Renderer front faces use clockwise winding.
		indices.push_back(p_a);
		indices.push_back(p_c);
		indices.push_back(p_b);
	}

	void clip_triangle(int p_a, int p_b, int p_c) {
		const int count = int(grid.outline[p_a] > 0.0) + int(grid.outline[p_b] > 0.0) + int(grid.outline[p_c] > 0.0);
		if (count == 0) {
			return;
		}
		if (count == 3) {
			const int a = grid_vertex(p_a);
			const int b = grid_vertex(p_b);
			const int c = grid_vertex(p_c);
			add_triangle(a, b, c);
			return;
		}
		int polygon[4];
		int polygon_size = 0;
		int previous = p_c;
		for (int sample : { p_a, p_b, p_c }) {
			const bool was_inside = grid.outline[previous] > 0.0;
			const bool is_inside = grid.outline[sample] > 0.0;
			if (was_inside != is_inside) {
				polygon[polygon_size++] = cut_vertex(previous, sample);
			}
			if (is_inside) {
				polygon[polygon_size++] = grid_vertex(sample);
			}
			previous = sample;
		}
		for (int i = 2; i < polygon_size; ++i) {
			add_triangle(polygon[0], polygon[i - 1], polygon[i]);
		}
	}

	void build_normals() {
		const int segments = grid.segments;
		const double step_x = double(grid.size.x) / segments;
		const double step_z = double(grid.size.z) / segments;
		const std::vector<float> &height = grid.height;
		for (int z = 0; z < side; ++z) {
			for (int x = 0; x < side; ++x) {
				const int i = z * side + x;
				const int left = x > 0 ? -1 : 0;
				const int right = x < segments ? 1 : 0;
				const int previous = z > 0 ? -side : 0;
				const int next = z < segments ? side : 0;
				const double gx = (10.0 * (double(height[i + right]) - height[i + left]) +
						3.0 * (double(height[i + previous + right]) - height[i + previous + left] +
								double(height[i + next + right]) - height[i + next + left])) / (16.0 * (right - left) * step_x);
				const double gz = (10.0 * (double(height[i + next]) - height[i + previous]) +
						3.0 * (double(height[i + next + right]) - height[i + previous + right] +
								double(height[i + next + left]) - height[i + previous + left])) / (16.0 * (next - previous) * step_z / side);
				const double length = std::hypot(gx, 1.0, gz);
				normal_field[i] = Vector3(-gx / length, 1.0 / length, -gz / length);
			}
		}
	}

	void finish_surface() {
		Vector3 minimum = positions[0];
		Vector3 maximum = positions[0];
		for (const Vector3 &position : positions) {
			minimum = minimum.min(position);
			maximum = maximum.max(position);
		}
		const Vector3 scale = grid.size / (maximum - minimum);
		Vector3 center = (minimum + maximum) * 0.5;
		center.y = minimum.y;

		Vector3 *vertices = positions.ptrw();
		Vector3 *vertex_normals = normals.ptrw();
		for (int i = 0; i < positions.size(); ++i) {
			vertices[i] = (vertices[i] - center) * scale;
			vertex_normals[i] = (vertex_normals[i] / scale).normalized();
		}
	}

public:
	explicit MountainSurface(const TerrainGrid &p_grid) :
			grid(p_grid),
			side(p_grid.segments + 1),
			normal_field(grid.height.size()),
			grid_vertices(grid.height.size(), -1) {}

	Ref<ArrayMesh> build() {
		build_normals();
		for (int z = 0; z < grid.segments; ++z) {
			for (int x = 0; x < grid.segments; ++x) {
				const int a = z * side + x;
				const int b = a + 1;
				const int c = a + side;
				const int d = c + 1;
				const double bc = std::abs(double(grid.height[b]) - grid.height[c]);
				const double ad = std::abs(double(grid.height[a]) - grid.height[d]);
				if (bc < ad || (bc == ad && (x + z) % 2 == 0)) {
					clip_triangle(a, c, b);
					clip_triangle(b, c, d);
				} else {
					clip_triangle(a, c, d);
					clip_triangle(a, d, b);
				}
			}
		}
		finish_surface();
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = positions;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_INDEX] = indices;
		Ref<ArrayMesh> mesh;
		mesh.instantiate();
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		return mesh;
	}
};

enum class ScalarFamily { MOUNTAIN, ROCK, SHARED };

enum class ScalarGroup { SHAPE, ROCK_PROFILE, TOP_SURFACE, EROSION };

struct ScalarControl {
	const char *key;
	double Settings::*member;
	double minimum, maximum;
	ScalarFamily family = ScalarFamily::MOUNTAIN;
	ScalarGroup group = ScalarGroup::SHAPE;

	bool applies_to(bool p_is_rock) const {
		return family == ScalarFamily::SHARED || family == (p_is_rock ? ScalarFamily::ROCK : ScalarFamily::MOUNTAIN);
	}
};

constexpr ScalarControl SCALARS[] = {
	{ "ruggedness", &Settings::ruggedness, 0.0, 1.0, ScalarFamily::SHARED },
	{ "sharpness", &Settings::sharpness, 0.0, 1.0 },
	{ "ridges", &Settings::ridges, 0.0, 1.0 },
	{ "erosion", &Settings::erosion, 0.0, 1.0, ScalarFamily::MOUNTAIN, ScalarGroup::EROSION },
	{ "detail_scale", &Settings::detail_scale, 0.5, 3.0, ScalarFamily::SHARED },
	{ "spread", &Settings::spread, 0.45, 1.5 },
	{ "lean", &Settings::lean, -1.0, 1.0 },
	{ "erosion_scale", &Settings::erosion_scale, 0.5, 3.0, ScalarFamily::MOUNTAIN, ScalarGroup::EROSION },
	{ "terraces", &Settings::terraces, 0.0, 1.0 },
	{ "rock_softness", &Settings::rock_softness, 0.0, 1.0, ScalarFamily::SHARED },
	{ "erosion_duration", &Settings::erosion_duration, 0.0, 1.0, ScalarFamily::MOUNTAIN, ScalarGroup::EROSION },
	{ "deposition", &Settings::deposition, 0.0, 1.0, ScalarFamily::MOUNTAIN, ScalarGroup::EROSION },
	{ "deposit_angle", &Settings::deposit_angle, 5.0, 50.0, ScalarFamily::MOUNTAIN, ScalarGroup::EROSION },
	{ "base_level", &Settings::base_level, 0.0, 1.0 },
	{ "cliff_faces", &Settings::cliff_faces, 0.0, 1.0 },
	{ "rock_ledges", &Settings::rock_ledges, 0.0, 1.0 },
	{ "facet_strength", &Settings::facet_strength, 0.0, 1.0, ScalarFamily::ROCK, ScalarGroup::ROCK_PROFILE },
	{ "facet_tilt", &Settings::facet_tilt, 0.0, 2.0, ScalarFamily::ROCK, ScalarGroup::ROCK_PROFILE },
	{ "taper", &Settings::taper, -1.0, 1.0, ScalarFamily::ROCK, ScalarGroup::ROCK_PROFILE },
	{ "lean_x", &Settings::lean_x, -1.0, 1.0, ScalarFamily::ROCK, ScalarGroup::ROCK_PROFILE },
	{ "lean_z", &Settings::lean_z, -1.0, 1.0, ScalarFamily::ROCK, ScalarGroup::ROCK_PROFILE },
	{ "base_cut", &Settings::base_cut, 0.0, 1.0, ScalarFamily::ROCK, ScalarGroup::ROCK_PROFILE },
	{ "top_flatness", &Settings::top_flatness, 0.0, 1.0, ScalarFamily::ROCK, ScalarGroup::TOP_SURFACE },
	{ "top_width", &Settings::top_width, 0.0, 1.0, ScalarFamily::ROCK, ScalarGroup::TOP_SURFACE },
	{ "top_roughness", &Settings::top_roughness, 0.0, 1.0, ScalarFamily::ROCK, ScalarGroup::TOP_SURFACE },
};

struct ClumpLayout {
	double boulder_spread = 1.0;
	double boulder_min_scale = 0.45;
	double boulder_max_scale = 0.80;
	double scatter_min_size = 0.26;
	double scatter_max_size = 0.76;
	double scatter_min_distance = 4.6;
	double scatter_max_distance = 6.5;
	double scatter_arc = 360.0;
	double scatter_direction = 0.0;
	double scatter_regularity = 0.4;
};

struct LayoutControl {
	const char *key;
	double ClumpLayout::*member;
	double minimum, maximum;
};

constexpr LayoutControl LAYOUT_CONTROLS[] = {
	{ "boulder_spread", &ClumpLayout::boulder_spread, 0.25, 2.0 },
	{ "boulder_min_scale", &ClumpLayout::boulder_min_scale, 0.15, 1.0 },
	{ "boulder_max_scale", &ClumpLayout::boulder_max_scale, 0.15, 1.0 },
	{ "scatter_min_size", &ClumpLayout::scatter_min_size, 0.05, 20000.0 },
	{ "scatter_max_size", &ClumpLayout::scatter_max_size, 0.05, 20000.0 },
	{ "scatter_min_distance", &ClumpLayout::scatter_min_distance, 0.0, 20000.0 },
	{ "scatter_max_distance", &ClumpLayout::scatter_max_distance, 0.0, 20000.0 },
	{ "scatter_arc", &ClumpLayout::scatter_arc, 5.0, 360.0 },
	{ "scatter_direction", &ClumpLayout::scatter_direction, -180.0, 180.0 },
	{ "scatter_regularity", &ClumpLayout::scatter_regularity, 0.0, 1.0 },
};

double read_real(const Dictionary &p_options, const char *p_key, double p_default, double p_minimum, double p_maximum) {
	const Variant value = p_options.get(p_key, p_default);
	if (value.get_type() == Variant::INT || value.get_type() == Variant::FLOAT) {
		const double number = value;
		if (std::isfinite(number)) {
			return clamp(number, p_minimum, p_maximum);
		}
	}
	return p_default;
}

struct RockProfile {
	std::array<Vector3, 9> planes;
	double base_depth;
	double yaw;
};

RockProfile make_rock_profile(const Settings &p_settings, uint32_t p_seed) {
	RandomPCG random(p_seed);
	RockProfile profile;
	profile.base_depth = random.random(0.63, 0.76) - (p_settings.base_cut - 0.30) * 0.56;
	profile.yaw = random.random(0.0, TAU);
	for (int i = 0; i < 6; ++i) {
		const double angle = TAU * i / 6.0 + random.random(-0.27, 0.27);
		const Vector3 direction(std::cos(angle), random.random(-0.32, 0.32) * p_settings.facet_tilt, std::sin(angle));
		profile.planes[i] = direction.normalized() / random.random(0.79, 1.06);
	}
	for (int i = 0; i < 3; ++i) {
		const double angle = TAU * (i + 0.5) / 3.0 + random.random(-0.35, 0.35);
		const Vector3 direction(std::cos(angle), random.random(0.9, 1.9), std::sin(angle));
		profile.planes[i + 6] = direction.normalized() / random.random(0.73, 1.01);
	}
	return profile;
}

Vector3 sample_rock(const Vector3 &p_direction, const RockProfile &p_profile, const Settings &p_settings, uint32_t p_seed) {
	// Intersect the ray with broad, tilted faces, then round and weather the profile.
	double inverse_radius = 0.85;
	const double face_cut = mix(0.60, 1.40, p_settings.facet_strength);
	for (const Vector3 &plane : p_profile.planes) {
		inverse_radius = MAX(inverse_radius, double(p_direction.dot(plane)) * face_cut);
	}
	const double frequency = p_settings.detail_scale * 2.0;
	const double coarse = noise((p_direction.x + p_direction.y * 0.64) * frequency,
			(p_direction.z - p_direction.y * 0.38) * frequency, p_seed);
	const double fine = noise((p_direction.x - p_direction.y * 0.57) * frequency * 2.7,
			(p_direction.z + p_direction.y * 0.79) * frequency * 2.7, p_seed ^ 0xa1a7d78bU);
	const double weathering = p_settings.ruggedness * (coarse * 0.19 + fine * 0.06);
	const double radius = mix(1.0 / inverse_radius, 1.0, p_settings.rock_softness * 0.78) + weathering;
	// Clip radial rays against a level base and an optional weathered top plane.
	inverse_radius = MAX(1.0 / radius, -p_direction.y / p_profile.base_depth);
	if (p_settings.top_flatness > 0.0 && p_direction.y > 0.0) {
		const double top_height = mix(0.92, 0.29, p_settings.top_width) + p_settings.top_roughness * (coarse * 0.09 + fine * 0.04);
		const double clipped = MAX(inverse_radius, p_direction.y / top_height);
		inverse_radius = mix(inverse_radius, clipped, p_settings.top_flatness);
	}
	Vector3 position = p_direction / inverse_radius;
	const real_t taper = 1.0 - clamp(double(position.y), -1.0, 1.0) * p_settings.taper * 0.48;
	position.x *= taper;
	position.z *= taper;
	return position;
}

struct RockFace {
	Vector3i outward;
	Vector3i across;
	Vector3i down;
};

// Across and down wind clockwise from outside the rock, as required by Godot.
constexpr RockFace ROCK_FACES[] = {
	{ { 1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
	{ { -1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } },
	{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
	{ { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
	{ { 0, 0, 1 }, { -1, 0, 0 }, { 0, 1, 0 } },
	{ { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } },
};

AABB rock_bounds(const Vector3 *p_vertices, int p_count) {
	AABB bounds(p_vertices[0], Vector3());
	for (int i = 1; i < p_count; ++i) {
		bounds.expand_to(p_vertices[i]);
	}
	return bounds;
}

Vector3 rock_base_center(const AABB &p_bounds) {
	Vector3 origin = p_bounds.get_center();
	origin.y = p_bounds.position.y;
	return origin;
}

int rock_divisions(int p_resolution) {
	return p_resolution / 2 - 4;
}

int scatter_divisions(int p_rock_divisions) {
	return clamp(p_rock_divisions / 2, 4, 8);
}

int rock_vertex_count(int p_divisions) {
	const int stride = p_divisions + 1;
	return 6 * stride * stride;
}

struct RockSurface {
	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedVector2Array uvs;
	PackedInt32Array indices;

	void append(const Vector3 &p_center, const Vector3 &p_size, int p_divisions, const Settings &p_settings, uint32_t p_seed) {
		const RockProfile profile = make_rock_profile(p_settings, p_seed);
		const Basis rotation(Vector3(0, 1, 0), profile.yaw);
		const Vector3 lean = Vector3(p_settings.lean_x, 0.0, p_settings.lean_z) * 0.50;
		const int stride = p_divisions + 1;
		const int face_vertices = stride * stride;
		const int vertex_count = rock_vertex_count(p_divisions);
		const int vertex_offset = vertices.size();
		vertices.resize(vertex_offset + vertex_count);
		normals.resize(vertex_offset + vertex_count);
		uvs.resize(vertex_offset + vertex_count);
		Vector3 *positions = vertices.ptrw() + vertex_offset;
		Vector3 *directions = normals.ptrw() + vertex_offset;
		Vector2 *texcoords = uvs.ptrw() + vertex_offset;
		std::vector<int> normal_indices(vertex_count);
		HashMap<Vector3i, int> welded;
		// Cube faces have separate UV charts. Weld their shared normals by lattice position.
		for (int face = 0; face < 6; ++face) {
			const RockFace &axes = ROCK_FACES[face];
			for (int row = 0; row < stride; ++row) {
				for (int column = 0; column < stride; ++column) {
					const int index = face * face_vertices + row * stride + column;
					const Vector3i point = axes.outward * p_divisions + axes.across * (2 * column - p_divisions) + axes.down * (2 * row - p_divisions);
					const int *match = welded.getptr(point);
					if (match) {
						normal_indices[index] = *match;
						positions[index] = positions[*match];
					} else {
						welded.insert(point, index);
						normal_indices[index] = index;
						const Vector3 position = rotation.xform(sample_rock(Vector3(point).normalized(), profile, p_settings, p_seed));
						positions[index] = position + lean * position.y;
					}
					directions[index] = Vector3();
					texcoords[index] = Vector2((face % 3 + real_t(column) / p_divisions) / 3,
							(face / 3 + real_t(row) / p_divisions) / 2);
				}
			}
		}

		const AABB bounds = rock_bounds(positions, vertex_count);
		const Vector3 origin = rock_base_center(bounds);
		const Vector3 scale = p_size / bounds.size;
		for (int i = 0; i < vertex_count; ++i) {
			positions[i] = (positions[i] - origin) * scale;
		}

		const int index_offset = indices.size();
		indices.resize(index_offset + 36 * p_divisions * p_divisions);
		int32_t *triangles = indices.ptrw() + index_offset;
		auto add_triangle = [&](int p_a, int p_b, int p_c) {
			*triangles++ = vertex_offset + p_a;
			*triangles++ = vertex_offset + p_b;
			*triangles++ = vertex_offset + p_c;
			const Vector3 normal = (positions[p_c] - positions[p_a]).cross(positions[p_b] - positions[p_a]);
			directions[normal_indices[p_a]] += normal;
			directions[normal_indices[p_b]] += normal;
			directions[normal_indices[p_c]] += normal;
		};
		for (int face = 0; face < 6; ++face) {
			for (int row = 0; row < p_divisions; ++row) {
				for (int column = 0; column < p_divisions; ++column) {
					const int a = face * face_vertices + row * stride + column;
					add_triangle(a, a + 1, a + stride);
					add_triangle(a + 1, a + stride + 1, a + stride);
				}
			}
		}
		for (int i = 0; i < vertex_count; ++i) {
			directions[i] = directions[normal_indices[i]];
			positions[i] += p_center;
		}
	}

	void fit_to_size(const Vector3 &p_size) {
		const AABB bounds = rock_bounds(vertices.ptr(), vertices.size());
		const Vector3 origin = rock_base_center(bounds);
		const Vector3 scale = p_size / bounds.size;
		Vector3 *positions = vertices.ptrw();
		Vector3 *directions = normals.ptrw();
		for (int i = 0; i < vertices.size(); ++i) {
			positions[i] = (positions[i] - origin) * scale;
			directions[i] /= scale;
		}
	}

	Ref<ArrayMesh> build() {
		Vector3 *directions = normals.ptrw();
		for (int i = 0; i < normals.size(); ++i) {
			directions[i].normalize();
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = vertices;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_INDEX] = indices;
		Ref<SurfaceTool> surface;
		surface.instantiate();
		surface->create_from_arrays(arrays);
		surface->generate_tangents();
		return surface->commit();
	}
};

void append_metric_scatter(RockSurface &r_surface, const ClumpLayout &p_layout, int p_count, int p_divisions, const Settings &p_settings, uint32_t p_seed) {
	RandomPCG random(p_seed ^ 0xef0fac37U);
	const auto [min_size, max_size] = std::minmax(p_layout.scatter_min_size, p_layout.scatter_max_size);
	const auto [min_distance, max_distance] = std::minmax(p_layout.scatter_min_distance, p_layout.scatter_max_distance);
	const double arc = p_layout.scatter_arc * PI / 180.0;
	const double direction = p_layout.scatter_direction * PI / 180.0;
	for (int i = 0; i < p_count; ++i) {
		const double fraction = mix(random.randd(), (i + 0.5) / p_count, p_layout.scatter_regularity);
		const double angle = direction + (fraction - 0.5) * arc;
		const double distance = random.random(min_distance, max_distance);
		const real_t width = random.random(min_size, max_size);
		const real_t height = width * random.random(0.30, 0.64);
		const real_t depth = width * random.random(0.60, 1.04);
		const Vector3 center(std::cos(angle) * distance, 0.0, std::sin(angle) * distance);
		r_surface.append(center, Vector3(width, height, depth), p_divisions, p_settings, random.rand());
	}
}

Ref<ArrayMesh> build_rocks(const Preset &p_preset, const Settings &p_settings, const Vector3 &p_size, int p_resolution, uint32_t p_seed, const Dictionary &p_options) {
	RockSurface surface;
	const int divisions = rock_divisions(p_resolution);
	if (p_preset.shape != BOULDER_CLUMP) {
		surface.append(Vector3(), Vector3(1, 1, 1), divisions, p_settings, p_seed);
		surface.fit_to_size(p_size);
		return surface.build();
	}

	const int boulders = int(std::round(read_real(p_options, "boulder_count", DEFAULT_BOULDER_COUNT, 1, MountainGenerator::MAX_BOULDER_COUNT)));
	const int scatter = int(std::round(read_real(p_options, "scatter_count", DEFAULT_SCATTER_COUNT, 0, MountainGenerator::MAX_SCATTER_COUNT)));
	ClumpLayout layout;
	bool has_layout_options = false;
	for (const LayoutControl &control : LAYOUT_CONTROLS) {
		if (p_options.has(control.key)) {
			double &value = layout.*(control.member);
			value = read_real(p_options, control.key, value, control.minimum, control.maximum);
			has_layout_options = true;
		}
	}
	const double min_height = has_layout_options ? MIN(layout.boulder_min_scale, layout.boulder_max_scale) : 0.38;
	const double max_height = has_layout_options ? MAX(layout.boulder_min_scale, layout.boulder_max_scale) : 0.77;
	RandomPCG random(p_seed);
	surface.append(Vector3(), Vector3(0.45, 1.0, 0.42), divisions, p_settings, random.rand());
	const double bearing = random.random(0.0, TAU);
	for (int i = 1; i < boulders; ++i) {
		const double angle = bearing + (i - 1 + random.random(-0.26, 0.26)) * TAU / (boulders - 1);
		const double radius = random.random(0.17, 0.29) * layout.boulder_spread;
		const Vector3 center(std::cos(angle) * radius, 0.0, std::sin(angle) * radius);
		const real_t width = random.random(0.24, 0.38);
		const real_t height = random.random(min_height, max_height);
		const real_t depth = random.random(0.21, 0.35);
		const real_t footprint_scale = has_layout_options ? height / 0.62 : 1.0;
		surface.append(center, Vector3(width * footprint_scale, height, depth * footprint_scale), divisions, p_settings, random.rand());
	}
	const int scatter_detail = scatter_divisions(divisions);
	if (has_layout_options) {
		// Metric scatter must be added after fitting the core so authored sizes and distances stay exact.
		surface.fit_to_size(p_size);
		append_metric_scatter(surface, layout, scatter, scatter_detail, p_settings, p_seed);
		return surface.build();
	}

	// Old generation settings fit the full clump, including scatter, to the requested dimensions.
	for (int i = 0; i < scatter; ++i) {
		const double angle = bearing + (i + random.random(-0.42, 0.42)) * TAU / scatter;
		const double radius = random.random(0.43, 0.68);
		const real_t width = random.random(0.036, 0.092);
		const real_t height = width * random.random(1.3, 2.3);
		const real_t depth = width * random.random(0.65, 1.1);
		const Vector3 center(std::cos(angle) * radius, 0.0, std::sin(angle) * radius);
		surface.append(center, Vector3(width, height, depth), scatter_detail, p_settings, random.rand());
	}
	surface.fit_to_size(p_size);
	return surface.build();
}

const Preset *find_preset(const String &p_key) {
	for (const Preset &choice : PRESETS) {
		if (p_key == choice.key) {
			return &choice;
		}
	}
	return nullptr;
}

Dictionary preset_options(const Preset &p_preset) {
	Dictionary options;
	options["size"] = p_preset.size;
	options["resolution"] = p_preset.resolution;
	options["seed"] = 1;
	if (p_preset.shape == BOULDER_CLUMP) {
		options["boulder_count"] = DEFAULT_BOULDER_COUNT;
		options["scatter_count"] = DEFAULT_SCATTER_COUNT;
		const ClumpLayout layout;
		for (const LayoutControl &control : LAYOUT_CONTROLS) {
			options[control.key] = layout.*(control.member);
		}
	} else if (!p_preset.is_rock()) {
		options["peak_count"] = p_preset.defaults.peak_count;
	}
	for (const ScalarControl &control : SCALARS) {
		if (control.applies_to(p_preset.is_rock())) {
			options[control.key] = p_preset.defaults.*(control.member);
		}
	}
	return options;
}

constexpr real_t MIN_FORMATION_SIZE = 0.05;
constexpr real_t MAX_FORMATION_SIZE = 20000.0;

Vector3 read_size(const Variant &p_size, const Preset &p_preset) {
	Vector3 size = p_preset.size;
	if (p_size.get_type() == Variant::VECTOR3) {
		const Vector3 requested = p_size;
		for (int axis = 0; axis < 3; ++axis) {
			if (std::isfinite(requested[axis]) && requested[axis] > 0.0) {
				size[axis] = clamp(requested[axis], MIN_FORMATION_SIZE, MAX_FORMATION_SIZE);
			}
		}
	}
	return size;
}

constexpr const char *FORMATION_DIMENSION_KEYS[] = { "width", "height", "depth" };

} // namespace

void MountainGenerator::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_presets"), &MountainGenerator::get_presets);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("generate", "options"), &MountainGenerator::generate, DEFVAL(Dictionary()));
}

Dictionary MountainGenerator::get_presets() {
	Dictionary presets;
	for (const Preset &preset : PRESETS) {
		Dictionary options = preset_options(preset);
		options["label"] = String(preset.label);
		if (preset.is_rock()) {
			options["is_rock"] = true;
		}
		presets[preset.key] = options;
	}
	return presets;
}

Ref<ArrayMesh> MountainGenerator::generate(const Dictionary &p_options) {
	const Preset *preset = find_preset(p_options.get("preset", "spire"));
	if (!preset) {
		preset = &PRESETS[0];
	}
	const Vector3 size = read_size(p_options.get("size", preset->size), *preset);
	const bool is_rock = preset->is_rock();
	const int resolution = int(std::round(read_real(p_options, "resolution", preset->resolution, MIN_RESOLUTION, is_rock ? ROCK_MAX_RESOLUTION : MAX_RESOLUTION)));
	const Variant seed_option = p_options.get("seed", 1);
	const uint32_t seed = seed_option.get_type() == Variant::INT ? uint32_t(int64_t(seed_option)) : 1U;
	Settings settings = preset->defaults;
	for (const ScalarControl &control : SCALARS) {
		if (control.applies_to(is_rock)) {
			double &setting = settings.*(control.member);
			setting = read_real(p_options, control.key, setting, control.minimum, control.maximum);
		}
	}
	if (is_rock) {
		Ref<ArrayMesh> mesh = build_rocks(*preset, settings, size, resolution, seed, p_options);
		mesh->set_name(String(preset->label));
		return mesh;
	}
	settings.peak_count = int(std::round(read_real(p_options, "peak_count", settings.peak_count, 1.0, 9.0)));
	const TerrainGrid grid = build_grid(*preset, settings, size, resolution, seed);
	MountainSurface surface(grid);
	Ref<ArrayMesh> mesh = surface.build();
	mesh->set_name(String(preset->label));
	return mesh;
}

Ref<WeatherMaterial3D> MountainGenerator::load_default_material() {
	const String path = "res://world/materials/mountains/jointed_bedrock_and_packed_snow.tres";
	Ref<WeatherMaterial3D> material;
	if (ResourceLoader::exists(path, "WeatherMaterial3D")) {
		material = ResourceLoader::load(path, "WeatherMaterial3D");
	}
	if (material.is_null()) {
		material.instantiate();
		material->set_name(TTRC("Jointed Bedrock"));
		material->set_albedo(Color(0.44, 0.41, 0.36));
		material->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
		material->set_uv1_scale(Vector3(1, 1, 1) / 10.4);
		material->set_roughness(0.85f);
	}
	return material;
}

Vector3 MountainGenerator::get_default_uv_scale(const Ref<WeatherMaterial3D> &p_material, const Dictionary &p_options, const AABB &p_bounds) {
	ERR_FAIL_COND_V(p_material.is_null(), Vector3(1, 1, 1));
	const Preset *preset = find_preset(p_options.get("preset", "spire"));
	if (!preset || !preset->is_rock() || !p_material->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)) {
		return p_material->get_uv1_scale();
	}

	// Match the surface density of rock props while retaining the original bedrock maps.
	constexpr real_t texels_per_metre = 1200.0;
	constexpr real_t min_rock_span_texels = 1024.0;
	const Ref<Texture2D> albedo = p_material->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
	const real_t texture_span = albedo.is_valid() ? MAX(1, MIN(albedo->get_width(), albedo->get_height())) : 1536;
	real_t density = texels_per_metre;
	if (preset->shape != BOULDER_CLUMP) {
		// A tiny standalone rock can still fill the frame in a close-up.
		const Vector3 size = p_bounds.size;
		density = MAX(density, min_rock_span_texels / MAX(MIN_FORMATION_SIZE, MAX(size.x, size.z)));
	}
	return Vector3(1, 1, 1) * (density / texture_span);
}

namespace {

double texture_texel_span(const Ref<Texture2D> &p_texture) {
	return p_texture.is_valid() ? Math::sqrt(double(MAX(1, p_texture->get_width())) * MAX(1, p_texture->get_height())) : 1536.0;
}

double material_texel_span(const BaseMaterial3D &p_material) {
	const Ref<Texture2D> albedo = p_material.get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
	return texture_texel_span(albedo.is_valid() ? albedo : p_material.get_texture(BaseMaterial3D::TEXTURE_NORMAL));
}

double mesh_uv_density(const Mesh &p_mesh, const Basis &p_world_basis, const Vector3 &p_uv_scale, double p_texture_span) {
	double surface_area = 0.0;
	double uv_area = 0.0;
	for (int surface = 0; surface < p_mesh.get_surface_count(); ++surface) {
		if (p_mesh.surface_get_primitive_type(surface) != Mesh::PRIMITIVE_TRIANGLES) {
			continue;
		}
		const Array arrays = p_mesh.surface_get_arrays(surface);
		const PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
		const PackedVector2Array uv = arrays[Mesh::ARRAY_TEX_UV];
		const PackedInt32Array indices = arrays[Mesh::ARRAY_INDEX];
		if (uv.size() != vertices.size()) {
			continue;
		}
		const int count = indices.is_empty() ? vertices.size() : indices.size();
		for (int i = 0; i + 2 < count; i += 3) {
			const int a = indices.is_empty() ? i : indices[i];
			const int b = indices.is_empty() ? i + 1 : indices[i + 1];
			const int c = indices.is_empty() ? i + 2 : indices[i + 2];
			const Vector3 ab = p_world_basis.xform(vertices[b] - vertices[a]);
			const Vector3 ac = p_world_basis.xform(vertices[c] - vertices[a]);
			surface_area += ab.cross(ac).length();
			uv_area += Math::abs((uv[b] - uv[a]).cross(uv[c] - uv[a]));
		}
	}
	if (surface_area <= CMP_EPSILON) {
		return 0.0;
	}
	return Math::sqrt(uv_area * Math::abs(double(p_uv_scale.x) * p_uv_scale.y) / surface_area) * p_texture_span;
}

Vector3 scale_for_density(double p_density, double p_texture_span, const Vector3 &p_source_scale, const Mesh &p_mesh, const Basis &p_world_basis, bool p_triplanar, bool p_local_projection) {
	if (p_density <= 0.0) {
		return p_source_scale;
	}
	if (p_triplanar) {
		const real_t repeat = p_density / p_texture_span;
		const Vector3 orientation = Vector3(p_source_scale.x < 0.0f ? -1.0f : 1.0f, p_source_scale.y < 0.0f ? -1.0f : 1.0f, p_source_scale.z < 0.0f ? -1.0f : 1.0f);
		return orientation * repeat * (p_local_projection ? p_world_basis.get_scale().abs() : Vector3(1, 1, 1));
	}
	const double source_density = mesh_uv_density(p_mesh, p_world_basis, p_source_scale, p_texture_span);
	return source_density > CMP_EPSILON ? p_source_scale * (p_density / source_density) : p_source_scale;
}

} // namespace

void RockFormation::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_preset", "preset"), &RockFormation::set_preset);
	ClassDB::bind_method(D_METHOD("get_preset"), &RockFormation::get_preset);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &RockFormation::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &RockFormation::get_seed);
	ClassDB::bind_method(D_METHOD("set_size", "size"), &RockFormation::set_size);
	ClassDB::bind_method(D_METHOD("get_size"), &RockFormation::get_size);
	ClassDB::bind_method(D_METHOD("set_formation_settings", "settings"), &RockFormation::set_formation_settings);
	ClassDB::bind_method(D_METHOD("get_formation_settings"), &RockFormation::get_formation_settings);
	ClassDB::bind_method(D_METHOD("refresh_mesh"), &RockFormation::refresh_mesh);
	ClassDB::bind_method(D_METHOD("_set_preset_overrides", "overrides"), &RockFormation::_set_preset_overrides);
	ClassDB::bind_method(D_METHOD("_get_preset_overrides"), &RockFormation::_get_preset_overrides);
	ClassDB::bind_method(D_METHOD("set_formation_material", "material"), &RockFormation::set_formation_material);
	ClassDB::bind_method(D_METHOD("get_formation_material"), &RockFormation::get_formation_material);
	ClassDB::bind_method(D_METHOD("get_effective_material"), &RockFormation::get_effective_material);
	ClassDB::bind_method(D_METHOD("get_formation_renderer_override"), &RockFormation::get_formation_renderer_override);
	ClassDB::bind_method(D_METHOD("set_texture_density", "density"), &RockFormation::set_texture_density);
	ClassDB::bind_method(D_METHOD("get_texture_density"), &RockFormation::get_texture_density);
	ClassDB::bind_method(D_METHOD("set_uv_rotation", "degrees"), &RockFormation::set_uv_rotation);
	ClassDB::bind_method(D_METHOD("get_uv_rotation"), &RockFormation::get_uv_rotation);
	ClassDB::bind_method(D_METHOD("set_uv_offset", "offset"), &RockFormation::set_uv_offset);
	ClassDB::bind_method(D_METHOD("get_uv_offset"), &RockFormation::get_uv_offset);
	ClassDB::bind_method(D_METHOD("set_snow_enabled", "enabled"), &RockFormation::set_snow_enabled);
	ClassDB::bind_method(D_METHOD("is_snow_enabled"), &RockFormation::is_snow_enabled);
	ClassDB::bind_method(D_METHOD("set_snow_profile", "profile"), &RockFormation::set_snow_profile);
	ClassDB::bind_method(D_METHOD("get_snow_profile"), &RockFormation::get_snow_profile);

	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "formation_preset", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_preset", "get_preset");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "formation_seed", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_seed", "get_seed");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "formation_overrides", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_preset_overrides", "_get_preset_overrides");
	ADD_GROUP("Surface", "");
	// The Inspector exposes the active source. Authored overrides use inherited storage.
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "formation_material", PROPERTY_HINT_RESOURCE_TYPE, "BaseMaterial3D,ShaderMaterial", PROPERTY_USAGE_EDITOR), "set_formation_material", "get_formation_material");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "texture_density", PROPERTY_HINT_RANGE, "0,8192,1,or_greater,suffix:tex/m"), "set_texture_density", "get_texture_density");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "uv_rotation", PROPERTY_HINT_RANGE, "-360,360,0.1,degrees"), "set_uv_rotation", "get_uv_rotation");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "uv_offset"), "set_uv_offset", "get_uv_offset");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "snow_enabled"), "set_snow_enabled", "is_snow_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "snow_profile", PROPERTY_HINT_RESOURCE_TYPE, "SnowProjection"), "set_snow_profile", "get_snow_profile");
	_bind_formation_collision();
}

void RockFormation::set_preset(const StringName &p_preset) {
	ERR_FAIL_COND_MSG(!find_preset(p_preset), "Unknown rock formation preset.");
	if (preset_key != p_preset) {
		preset_key = p_preset;
		notify_property_list_changed();
		_queue_mesh_update();
	}
}

StringName RockFormation::get_preset() const {
	return preset_key;
}

void RockFormation::set_seed(int64_t p_seed) {
	const int64_t next_seed = clamp<int64_t>(p_seed, 1, INT32_MAX);
	if (seed != next_seed) {
		seed = next_seed;
		_queue_mesh_update();
	}
}

int64_t RockFormation::get_seed() const {
	return seed;
}

void RockFormation::set_size(const Vector3 &p_size) {
	Dictionary settings = get_formation_settings();
	settings["size"] = p_size;
	set_formation_settings(settings);
}

Vector3 RockFormation::get_size() const {
	const Preset &preset = *find_preset(preset_key);
	const Dictionary overrides = preset_overrides.get(preset_key, Dictionary());
	return read_size(overrides.get("size", preset.size), preset);
}

void RockFormation::set_formation_settings(const Dictionary &p_settings) {
	const StringName next_preset_key = p_settings.get("preset", preset_key);
	const Preset *preset = find_preset(next_preset_key);
	ERR_FAIL_NULL_MSG(preset, "Unknown rock formation preset.");

	const Variant seed_value = p_settings.get("seed", seed);
	const int64_t next_seed = seed_value.get_type() == Variant::INT ? clamp<int64_t>(seed_value, 1, INT32_MAX) : seed;
	Dictionary overrides;
	auto store_override = [&](const char *p_key, const Variant &p_value, const Variant &p_default) {
		if (p_value != p_default) {
			overrides[p_key] = p_value;
		}
	};
	auto store_integer = [&](const char *p_key, int p_default, int p_min, int p_max) {
		const int value = int(std::round(read_real(p_settings, p_key, p_default, p_min, p_max)));
		store_override(p_key, value, p_default);
	};
	store_override("size", read_size(p_settings.get("size", preset->size), *preset), preset->size);
	store_integer("resolution", preset->resolution, MIN_RESOLUTION, preset->is_rock() ? MountainGenerator::ROCK_MAX_RESOLUTION : MAX_RESOLUTION);
	if (preset->shape == BOULDER_CLUMP) {
		store_integer("boulder_count", DEFAULT_BOULDER_COUNT, 1, MountainGenerator::MAX_BOULDER_COUNT);
		store_integer("scatter_count", DEFAULT_SCATTER_COUNT, 0, MountainGenerator::MAX_SCATTER_COUNT);
		const ClumpLayout layout;
		for (const LayoutControl &control : LAYOUT_CONTROLS) {
			const double default_value = layout.*(control.member);
			store_override(control.key, read_real(p_settings, control.key, default_value, control.minimum, control.maximum), default_value);
		}
	} else if (!preset->is_rock()) {
		store_integer("peak_count", preset->defaults.peak_count, 1, 9);
	}
	for (const ScalarControl &control : SCALARS) {
		if (control.applies_to(preset->is_rock())) {
			const double default_value = preset->defaults.*(control.member);
			store_override(control.key, read_real(p_settings, control.key, default_value, control.minimum, control.maximum), default_value);
		}
	}

	const Vector3 previous_size = get_size();
	const Dictionary previous_overrides = preset_overrides.get(next_preset_key, Dictionary());
	const bool preset_changed = next_preset_key != preset_key;
	if (!preset_changed && next_seed == seed && overrides == previous_overrides) {
		return;
	}
	preset_key = next_preset_key;
	seed = next_seed;
	if (overrides.is_empty()) {
		preset_overrides.erase(preset_key);
	} else {
		preset_overrides[preset_key] = overrides;
	}
	if (preset_changed) {
		notify_property_list_changed();
	} else if (is_inside_tree() && Engine::get_singleton()->is_editor_hint()) {
		const Vector3 next_size = get_size();
		if (next_size != previous_size) {
			_preview_dimensions(next_size);
		}
	}
	_queue_mesh_update();
}

Dictionary RockFormation::get_formation_settings() const {
	Dictionary settings = preset_options(*find_preset(preset_key));
	settings.merge(preset_overrides.get(preset_key, Dictionary()), true);
	settings["preset"] = String(preset_key);
	settings["seed"] = seed;
	return settings;
}

void RockFormation::_set_preset_overrides(const Dictionary &p_overrides) {
	if (preset_overrides != p_overrides) {
		preset_overrides = p_overrides.duplicate(true);
		_queue_mesh_update();
	}
}

Dictionary RockFormation::_get_preset_overrides() const {
	// PackedScene and node duplication must not share mutable authoring state.
	return preset_overrides.duplicate(true);
}

void RockFormation::set_formation_material(const Ref<Material> &p_material) {
	// Undo can restore the default resource returned by the Inspector getter.
	set_material_override(p_material == stock_surface ? Ref<Material>() : p_material);
}

Ref<Material> RockFormation::get_formation_material() const {
	const Ref<Material> override_material = get_material_override();
	const Ref<Mesh> current_mesh = get_mesh();
	if (override_material.is_valid() || current_mesh.is_null() || current_mesh->get_surface_count() == 0) {
		return override_material;
	}
	const Ref<Material> surface_override = get_surface_override_material(0);
	if (surface_override.is_valid()) {
		return surface_override;
	}
	return stock_surface.is_valid() ? Ref<Material>(stock_surface) : current_mesh->surface_get_material(0);
}

Ref<Material> RockFormation::get_effective_material() const {
	return effective_material.is_valid() ? effective_material : get_formation_material();
}

Ref<Material> RockFormation::get_formation_renderer_override() const {
	return effective_material.is_valid() ? effective_material : get_material_override();
}

void RockFormation::set_texture_density(double p_density) {
	ERR_FAIL_COND(!Math::is_finite(p_density));
	texture_density = CLAMP(p_density, 0.0, 1000000.0);
	_refresh_surface_material();
}

double RockFormation::get_texture_density() const {
	return texture_density;
}

void RockFormation::set_uv_rotation(float p_rotation) {
	ERR_FAIL_COND(!Math::is_finite(p_rotation));
	uv_rotation = Math::fmod(p_rotation, 360.0f);
	_refresh_surface_material();
}

float RockFormation::get_uv_rotation() const {
	return uv_rotation;
}

void RockFormation::set_uv_offset(const Vector3 &p_offset) {
	ERR_FAIL_COND(!p_offset.is_finite());
	uv_offset = p_offset;
	_refresh_surface_material();
}

Vector3 RockFormation::get_uv_offset() const {
	return uv_offset;
}

void RockFormation::set_snow_enabled(bool p_enabled) {
	snow_enabled = p_enabled;
	_refresh_surface_material();
}

bool RockFormation::is_snow_enabled() const {
	return snow_enabled;
}

void RockFormation::set_snow_profile(const Ref<SnowProjection> &p_profile) {
	snow_profile = p_profile;
	_refresh_surface_material();
}

Ref<SnowProjection> RockFormation::get_snow_profile() const {
	return snow_profile;
}

void RockFormation::_update_material_override() {
	_sync_stock_surface();
	const Ref<Material> material = get_formation_material();
	if (observed_material != material) {
		const Callable changed = callable_mp(this, &RockFormation::_formation_material_changed);
		if (observed_material.is_valid()) {
			observed_material->disconnect_changed(changed);
		}
		observed_material = material;
		if (observed_material.is_valid()) {
			observed_material->connect_changed(changed);
		}
		notify_property_list_changed();
	}
	_refresh_surface_material();
}

void RockFormation::_formation_material_changed() {
	if (stock_surface.is_valid() && observed_material == stock_surface) {
		// Store edits to the node's copy through the same property as an assigned material.
		const Ref<Material> edited = stock_surface;
		stock_surface.unref();
		set_material_override(edited);
		notify_property_list_changed();
		return;
	}
	_refresh_surface_material();
}

void RockFormation::_refresh_surface_material() {
	const Ref<Mesh> current_mesh = get_mesh();
	const bool has_uv_edits = texture_density > 0.0 || !uv_offset.is_zero_approx();
	const bool has_snow_edits = !snow_enabled || snow_profile.is_valid();
	Ref<Material> resolved;
	if (is_inside_tree() && current_mesh.is_valid() && current_mesh->get_surface_count() > 0) {
		const Basis world_basis = get_global_basis();
		material_basis_scale = world_basis.get_scale();
		const Ref<Material> source = get_formation_material();
		const Ref<WeatherMaterial3D> weather = source;
		const Ref<BaseMaterial3D> standard = source;
		if (standard.is_valid() && (has_uv_edits || (weather.is_valid() && (has_snow_edits || !Math::is_zero_approx(uv_rotation))))) {
			Ref<BaseMaterial3D> copy = standard->duplicate();
			copy->set_uv1_scale(scale_for_density(texture_density, material_texel_span(*standard.ptr()), standard->get_uv1_scale(), *current_mesh.ptr(), world_basis, standard->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR), !standard->get_flag(BaseMaterial3D::FLAG_UV1_USE_WORLD_TRIPLANAR)));
			copy->set_uv1_offset(standard->get_uv1_offset() + uv_offset);
			const Ref<WeatherMaterial3D> weather_copy = copy;
			if (weather_copy.is_valid()) {
				weather_copy->set_uv1_rotation(weather->get_uv1_rotation() + Math::deg_to_rad(uv_rotation));
				if (!snow_enabled) {
					weather_copy->set_authored_snow_projection(Ref<Resource>());
				} else if (snow_profile.is_valid()) {
					weather_copy->set_authored_snow_projection(snow_profile);
				}
			}
			resolved = copy;
		}
	}
	if (resolved.is_valid()) {
		RenderingServer::get_singleton()->instance_geometry_set_material_override(get_instance(), resolved->get_rid());
	} else {
		GeometryInstance3D::_update_material_override();
	}
	effective_material = resolved;
}

Ref<WeatherMaterial3D> RockFormation::_make_stock_surface(const AABB &p_bounds) {
	if (stock_material.is_null()) {
		stock_material = MountainGenerator::load_default_material();
	}
	Ref<WeatherMaterial3D> material = stock_material->duplicate();
	material->set_next_pass(Ref<Material>());
	if (find_preset(preset_key)->is_rock() && stock_material->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)) {
		material->set_uv1_scale(Vector3(1, 1, 1) * (STOCK_ROCK_TEXEL_DENSITY / material_texel_span(*stock_material.ptr())));
	}
	Ref<SnowProjection> stock_snow = stock_material->get_authored_snow_projection();
	if (stock_snow.is_valid()) {
		const float fade_limit = p_bounds.size.y * 0.28f;
		if (stock_snow->get_base_fade_metres() > fade_limit) {
			stock_snow = stock_snow->duplicate();
			stock_snow->set_base_fade_metres(fade_limit);
			material->set_authored_snow_projection(stock_snow);
		}
	}
	return material;
}

void RockFormation::_sync_stock_surface() {
	const Ref<Mesh> current_mesh = get_mesh();
	if (current_mesh.is_null() || current_mesh->get_surface_count() == 0 || (stock_surface.is_null() && get_material_override().is_valid())) {
		return;
	}
	const Ref<WeatherMaterial3D> baked = current_mesh->surface_get_material(0);
	if (baked.is_null()) {
		return;
	}
	const Ref<SnowProjection> baked_snow = baked->get_authored_snow_projection();
	if (stock_surface.is_null()) {
		stock_surface = baked->duplicate();
		if (baked_snow.is_valid()) {
			stock_surface->set_authored_snow_projection(baked_snow->duplicate());
		}
		return;
	}

	// Keep the Inspector resource stable across resize and regeneration, including for Undo.
	// Suppress the edit signal while updating the two generated values.
	const bool signals_blocked = stock_surface->is_blocking_signals();
	stock_surface->set_block_signals(true);
	if (stock_surface->get_uv1_scale() != baked->get_uv1_scale()) {
		stock_surface->set_uv1_scale(baked->get_uv1_scale());
	}
	const Ref<SnowProjection> stock_snow = stock_surface->get_authored_snow_projection();
	if (stock_snow.is_valid() && baked_snow.is_valid() && stock_snow->get_base_fade_metres() != baked_snow->get_base_fade_metres()) {
		stock_snow->set_base_fade_metres(baked_snow->get_base_fade_metres());
	}
	stock_surface->set_block_signals(signals_blocked);
}

void RockFormation::_preview_dimensions(const Vector3 &p_size) {
	if (resize_source_mesh.is_null()) {
		resize_source_mesh = get_mesh();
	}
	if (resize_source_mesh.is_null() || resize_source_mesh->get_surface_count() != 1) {
		return;
	}
	const Dictionary baked = resize_source_mesh->get_meta(SNAME("mountain_generation_settings"), Dictionary());
	if (!baked.has("size") || StringName(baked.get("preset", StringName())) != preset_key) {
		return;
	}
	const Vector3 baked_size = baked["size"];
	if (p_size == baked_size) {
		set_mesh(resize_source_mesh);
		_update_material_override();
		return;
	}

	const Vector3 scale = p_size / baked_size;
	Array arrays = resize_source_mesh->surface_get_arrays(0);
	PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
	PackedVector3Array normals = arrays[Mesh::ARRAY_NORMAL];
	PackedFloat32Array tangents = arrays[Mesh::ARRAY_TANGENT];
	const int count = vertices.size();
	Vector3 *vertex = vertices.ptrw();
	for (int i = 0; i < count; ++i) {
		vertex[i] *= scale;
	}
	if (normals.size() == count) {
		Vector3 *normal = normals.ptrw();
		for (int i = 0; i < count; ++i) {
			normal[i] = (normal[i] / scale).normalized();
		}
		arrays[Mesh::ARRAY_NORMAL] = normals;
	}
	if (tangents.size() == count * 4) {
		float *tangent = tangents.ptrw();
		for (int i = 0; i < count; ++i) {
			const Vector3 resized = (Vector3(tangent[0], tangent[1], tangent[2]) * scale).normalized();
			tangent[0] = resized.x;
			tangent[1] = resized.y;
			tangent[2] = resized.z;
			tangent += 4;
		}
		arrays[Mesh::ARRAY_TANGENT] = tangents;
	}
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	Ref<ArrayMesh> preview;
	preview.instantiate();
	preview->add_surface_from_arrays(resize_source_mesh->surface_get_primitive_type(0), arrays);
	preview->surface_set_material(0, _make_stock_surface(preview->get_aabb()));
	set_mesh(preview);
	_update_material_override();
}

void RockFormation::_queue_mesh_update() {
	if (is_inside_tree()) {
		rebuild_at = Time::get_singleton()->get_ticks_msec() + 140;
		set_process_internal(true);
	}
}

void RockFormation::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
		case NOTIFICATION_EDITOR_PRE_SAVE:
			refresh_mesh();
			break;
		case NOTIFICATION_INTERNAL_PROCESS:
			if (Time::get_singleton()->get_ticks_msec() >= rebuild_at) {
				refresh_mesh();
			}
			break;
		case NOTIFICATION_EXIT_TREE:
			set_process_internal(false);
			break;
		case NOTIFICATION_TRANSFORM_CHANGED:
			if (texture_density > 0.0 && !get_global_basis().get_scale().is_equal_approx(material_basis_scale)) {
				_refresh_surface_material();
			}
			break;
	}
}

void RockFormation::refresh_mesh() {
	set_process_internal(false);
	resize_source_mesh.unref();
	const Dictionary settings = get_formation_settings();
	const StringName metadata_key = SNAME("mountain_generation_settings");
	const StringName surface_version_key = SNAME("formation_surface_version");
	const Ref<ArrayMesh> current_mesh = get_mesh();
	const bool matches_recipe = current_mesh.is_valid() && current_mesh->get_meta(metadata_key, Dictionary()) == settings;
	if (matches_recipe && int(current_mesh->get_meta(surface_version_key, 0)) == FORMATION_SURFACE_VERSION) {
		_update_material_override();
		_refresh_formation_collision(settings);
		return;
	}
	// Older cached geometry only needs a fresh stock material.
	Ref<ArrayMesh> generated = matches_recipe ? Ref<ArrayMesh>(current_mesh->duplicate()) : MountainGenerator::generate(settings);
	ERR_FAIL_COND(generated.is_null() || generated->get_surface_count() == 0);
	generated->surface_set_material(0, _make_stock_surface(generated->get_aabb()));
	generated->set_meta(metadata_key, settings);
	generated->set_meta(surface_version_key, FORMATION_SURFACE_VERSION);
	set_mesh(generated);
	_update_material_override();
	_refresh_formation_collision(settings);
}

bool RockFormation::_set(const StringName &p_name, const Variant &p_value) {
	if (p_name == SNAME("preset")) {
		const String value = p_value;
		for (const Preset &preset : PRESETS) {
			if (value == preset.label || value == preset.key) {
				set_preset(StringName(preset.key));
				return true;
			}
		}
		return false;
	}
	if (p_name == SNAME("seed")) {
		set_seed(p_value);
		return true;
	}
	for (int axis = 0; axis < 3; ++axis) {
		if (p_name == FORMATION_DIMENSION_KEYS[axis]) {
			Vector3 size = get_size();
			size[axis] = p_value;
			set_size(size);
			return true;
		}
	}
	Dictionary settings = get_formation_settings();
	if (settings.has(p_name)) {
		settings[p_name] = p_value;
		set_formation_settings(settings);
		return true;
	}
	return false;
}

bool RockFormation::_get(const StringName &p_name, Variant &r_value) const {
	if (p_name == SNAME("preset")) {
		r_value = String(find_preset(preset_key)->label);
		return true;
	}
	for (int axis = 0; axis < 3; ++axis) {
		if (p_name == FORMATION_DIMENSION_KEYS[axis]) {
			r_value = get_size()[axis];
			return true;
		}
	}
	const Dictionary settings = get_formation_settings();
	if (settings.has(p_name)) {
		r_value = settings[p_name];
		return true;
	}
	return false;
}

void RockFormation::_get_property_list(List<PropertyInfo> *p_list) const {
	const Preset &preset = *find_preset(preset_key);
	const bool is_rock = preset.is_rock();
	auto group = [&](const String &p_name) {
		p_list->push_back(PropertyInfo(Variant::NIL, p_name, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_GROUP));
	};
	auto range = [&](Variant::Type p_type, const char *p_name, const String &p_range) {
		p_list->push_back(PropertyInfo(p_type, p_name, PROPERTY_HINT_RANGE, p_range, PROPERTY_USAGE_EDITOR));
	};
	Vector<String> labels;
	for (const Preset &choice : PRESETS) {
		labels.push_back(String(choice.label));
	}
	group(TTRC("Formation"));
	p_list->push_back(PropertyInfo(Variant::STRING, "preset", PROPERTY_HINT_ENUM, String(",").join(labels), PROPERTY_USAGE_EDITOR));
	range(Variant::INT, "seed", "1,2147483647,1,exp");

	group(TTRC("Dimensions"));
	for (const char *key : FORMATION_DIMENSION_KEYS) {
		range(Variant::FLOAT, key, "0.05,20000,0.01,exp,suffix:m");
	}
	range(Variant::INT, "resolution", vformat("%d,%d,1", MIN_RESOLUTION, is_rock ? MountainGenerator::ROCK_MAX_RESOLUTION : MAX_RESOLUTION));

	group(TTRC("Shape"));
	if (!is_rock) {
		range(Variant::INT, "peak_count", "1,9,1");
	}
	auto add_scalar_group = [&](ScalarGroup p_group) {
		for (const ScalarControl &control : SCALARS) {
			if (control.group == p_group && control.applies_to(is_rock)) {
				range(Variant::FLOAT, control.key, vformat("%s,%s,0.01", String::num(control.minimum), String::num(control.maximum)));
			}
		}
	};
	add_scalar_group(ScalarGroup::SHAPE);
	if (is_rock) {
		group(TTRC("Rock Profile"));
		add_scalar_group(ScalarGroup::ROCK_PROFILE);
		group(TTRC("Top Surface"));
		add_scalar_group(ScalarGroup::TOP_SURFACE);
	} else {
		group(TTRC("Erosion"));
		add_scalar_group(ScalarGroup::EROSION);
	}
	if (preset.shape == BOULDER_CLUMP) {
		group(TTRC("Boulders"));
		range(Variant::INT, "boulder_count", vformat("1,%d,1", MountainGenerator::MAX_BOULDER_COUNT));
		for (const LayoutControl &control : LAYOUT_CONTROLS) {
			if (String(control.key).begins_with("boulder_")) {
				range(Variant::FLOAT, control.key, vformat("%s,%s,0.01", String::num(control.minimum), String::num(control.maximum)));
			}
		}
		group(TTRC("Scatter"));
		range(Variant::INT, "scatter_count", vformat("0,%d,1", MountainGenerator::MAX_SCATTER_COUNT));
		for (const LayoutControl &control : LAYOUT_CONTROLS) {
			const String key = control.key;
			if (key.begins_with("scatter_")) {
				const String unit = (key.contains("distance") || key.contains("size")) ? ",suffix:m" : String();
				range(Variant::FLOAT, control.key, vformat("%s,%s,0.01%s", String::num(control.minimum), String::num(control.maximum), unit));
			}
		}
	}
}

void RockFormation::_validate_property(PropertyInfo &p_property) const {
	const StringName &name = p_property.name;
	if (name == SNAME("mesh") || name == SNAME("material_override")) {
		// Keep the baked mesh and inherited material storage, with dedicated Inspector controls.
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
		return;
	}
	const Ref<Material> source = get_formation_material();
	if (source.is_valid() && !Object::cast_to<WeatherMaterial3D>(source.ptr())) {
		if (name == SNAME("uv_rotation") || name == SNAME("snow_enabled") || name == SNAME("snow_profile") ||
				(!Object::cast_to<BaseMaterial3D>(source.ptr()) && (name == SNAME("texture_density") || name == SNAME("uv_offset")))) {
			p_property.usage &= ~PROPERTY_USAGE_EDITOR;
		}
	}
}

bool RockFormation::_property_can_revert(const StringName &p_name) const {
	Variant value;
	return _property_get_revert(p_name, value);
}

bool RockFormation::_property_get_revert(const StringName &p_name, Variant &r_value) const {
	if (p_name == SNAME("formation_material")) {
		r_value = stock_surface.is_valid() ? Variant(stock_surface) : Variant();
		return true;
	}
	const Preset &preset = *find_preset(preset_key);
	if (p_name == SNAME("preset")) {
		r_value = String(find_preset("boulder")->label);
		return true;
	}
	for (int axis = 0; axis < 3; ++axis) {
		if (p_name == FORMATION_DIMENSION_KEYS[axis]) {
			r_value = preset.size[axis];
			return true;
		}
	}
	const Dictionary defaults = preset_options(preset);
	if (defaults.has(p_name)) {
		r_value = defaults[p_name];
		return true;
	}
	return false;
}

#ifndef PHYSICS_3D_DISABLED

namespace {

Ref<ConvexPolygonShape3D> make_rock_collision(const Vector3 *p_vertices, int p_vertex_count) {
	const AABB bounds = rock_bounds(p_vertices, p_vertex_count);
	const Vector3 extent = bounds.size.maxf(CMP_EPSILON);
	PackedVector3Array points;
	// Take extreme points in a fixed set of directions. Normalize the directions
	// by the piece's extent so this also captures the edges of thin slabs.
	for (int x = -1; x <= 1; ++x) {
		for (int y = -1; y <= 1; ++y) {
			for (int z = -1; z <= 1; ++z) {
				const Vector3 direction(x / extent.x, y / extent.y, z / extent.z);
				if (direction == Vector3()) {
					continue;
				}
				int best = 0;
				real_t best_projection = p_vertices[0].dot(direction);
				for (int i = 1; i < p_vertex_count; ++i) {
					const real_t projection = p_vertices[i].dot(direction);
					if (projection > best_projection) {
						best = i;
						best_projection = projection;
					}
				}
				if (!points.has(p_vertices[best])) {
					points.push_back(p_vertices[best]);
				}
			}
		}
	}
	Ref<ConvexPolygonShape3D> shape;
	shape.instantiate();
	shape->set_points(points);
	return shape;
}

Ref<ConcavePolygonShape3D> make_mountain_collision(const PackedVector3Array &p_vertices, const PackedInt32Array &p_indices) {
	if (p_vertices.is_empty() || p_indices.size() < 3) {
		return Ref<ConcavePolygonShape3D>();
	}

	constexpr int target_index_count = 1536 * 3;
	std::vector<unsigned int> simplified_indices;
	const unsigned int *indices = reinterpret_cast<const unsigned int *>(p_indices.ptr());
	size_t index_count = p_indices.size();
	if (index_count > target_index_count && SurfaceTool::simplify_func) {
		std::vector<float> single_precision_positions;
		const float *positions;
		if constexpr (sizeof(real_t) == sizeof(float)) {
			positions = reinterpret_cast<const float *>(p_vertices.ptr());
		} else {
			single_precision_positions.resize(p_vertices.size() * 3);
			for (int i = 0; i < p_vertices.size(); ++i) {
				const Vector3 &vertex = p_vertices[i];
				single_precision_positions[i * 3] = vertex.x;
				single_precision_positions[i * 3 + 1] = vertex.y;
				single_precision_positions[i * 3 + 2] = vertex.z;
			}
			positions = single_precision_positions.data();
		}
		simplified_indices.resize(index_count);
		// Simplify the actual generated terrain so the collider follows its relief.
		// Keep the cut-out perimeter, with a tolerance relative to the mesh extent.
		const size_t simplified_count = SurfaceTool::simplify_func(simplified_indices.data(), indices, index_count,
				positions, p_vertices.size(), sizeof(float) * 3, target_index_count, 0.008f,
				SurfaceTool::SIMPLIFY_LOCK_BORDER | SurfaceTool::SIMPLIFY_PRESERVE_FOLDS, nullptr);
		if (simplified_count > 0) {
			indices = simplified_indices.data();
			index_count = simplified_count;
		}
	}

	PackedVector3Array faces;
	faces.resize(index_count);
	Vector3 *face_vertices = faces.ptrw();
	const Vector3 *vertices = p_vertices.ptr();
	for (size_t i = 0; i < index_count; ++i) {
		face_vertices[i] = vertices[indices[i]];
	}
	Ref<ConcavePolygonShape3D> shape;
	shape.instantiate();
	shape->set_faces(faces);
	return shape;
}

TypedArray<Shape3D> make_formation_collision_shapes(const Ref<Mesh> &p_mesh, const Dictionary &p_settings) {
	TypedArray<Shape3D> shapes;
	if (p_mesh.is_null() || p_mesh->get_surface_count() == 0) {
		return shapes;
	}
	const Array arrays = p_mesh->surface_get_arrays(0);
	const PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
	if (vertices.is_empty()) {
		return shapes;
	}
	const Preset *preset = find_preset(p_settings["preset"]);
	if (preset && preset->is_rock()) {
		if (preset->shape != BOULDER_CLUMP) {
			shapes.push_back(make_rock_collision(vertices.ptr(), vertices.size()));
			return shapes;
		}

		const int boulders = p_settings["boulder_count"];
		const int scatter = p_settings["scatter_count"];
		const int divisions = rock_divisions(p_settings["resolution"]);
		const int boulder_vertices = rock_vertex_count(divisions);
		const int scatter_vertices = rock_vertex_count(scatter_divisions(divisions));
		if (vertices.size() == boulders * boulder_vertices + scatter * scatter_vertices) {
			// The generator emits contiguous shells. A hull per shell keeps the
			// gaps in the clump open and leaves each piece inexpensive to test.
			const Vector3 *piece = vertices.ptr();
			for (int i = 0; i < boulders; ++i, piece += boulder_vertices) {
				shapes.push_back(make_rock_collision(piece, boulder_vertices));
			}
			for (int i = 0; i < scatter; ++i, piece += scatter_vertices) {
				shapes.push_back(make_rock_collision(piece, scatter_vertices));
			}
			return shapes;
		}
	}

	const Ref<ConcavePolygonShape3D> shape = make_mountain_collision(vertices, arrays[Mesh::ARRAY_INDEX]);
	if (shape.is_valid()) {
		shapes.push_back(shape);
	}
	return shapes;
}

} // namespace

void RockFormation::set_generate_collision(bool p_enabled) {
	if (generate_collision != p_enabled) {
		generate_collision = p_enabled;
		if (is_inside_tree()) {
			// Defer physics body changes until the scene is outside collision callbacks.
			callable_mp(this, &RockFormation::refresh_mesh).call_deferred();
		}
	}
}

bool RockFormation::get_generate_collision() const {
	return generate_collision;
}

void RockFormation::_set_collision_shapes(const TypedArray<Shape3D> &p_shapes) {
	collision_shapes = p_shapes.duplicate();
}

TypedArray<Shape3D> RockFormation::_get_collision_shapes() const {
	return generate_collision ? TypedArray<Shape3D>(collision_shapes.duplicate()) : TypedArray<Shape3D>();
}

void RockFormation::_set_collision_settings(const Dictionary &p_settings) {
	collision_settings = p_settings.duplicate(true);
}

Dictionary RockFormation::_get_collision_settings() const {
	return generate_collision ? collision_settings.duplicate(true) : Dictionary();
}

#endif // PHYSICS_3D_DISABLED

void RockFormation::_bind_formation_collision() {
#ifndef PHYSICS_3D_DISABLED
	ClassDB::bind_method(D_METHOD("set_generate_collision", "enabled"), &RockFormation::set_generate_collision);
	ClassDB::bind_method(D_METHOD("get_generate_collision"), &RockFormation::get_generate_collision);
	ClassDB::bind_method(D_METHOD("_set_collision_shapes", "shapes"), &RockFormation::_set_collision_shapes);
	ClassDB::bind_method(D_METHOD("_get_collision_shapes"), &RockFormation::_get_collision_shapes);
	ClassDB::bind_method(D_METHOD("_set_collision_settings", "settings"), &RockFormation::_set_collision_settings);
	ClassDB::bind_method(D_METHOD("_get_collision_settings"), &RockFormation::_get_collision_settings);

	ADD_GROUP("Collision", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "generate_collision"), "set_generate_collision", "get_generate_collision");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "formation_collision_shapes", PROPERTY_HINT_ARRAY_TYPE, "Shape3D", PROPERTY_USAGE_STORAGE), "_set_collision_shapes", "_get_collision_shapes");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "formation_collision_settings", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_collision_settings", "_get_collision_settings");
#endif
}

void RockFormation::_refresh_formation_collision(const Dictionary &p_settings) {
#ifndef PHYSICS_3D_DISABLED
	StaticBody3D *collision_body = ObjectDB::get_instance<StaticBody3D>(collision_body_id);
	if (!generate_collision) {
		if (collision_body) {
			memdelete(collision_body);
		}
		collision_body_id = ObjectID();
		return;
	}

	if (collision_settings != p_settings || collision_shapes.is_empty()) {
		collision_shapes = make_formation_collision_shapes(get_mesh(), p_settings);
		collision_settings = p_settings.duplicate(true);
	} else if (collision_body) {
		return;
	}
	if (!is_inside_tree()) {
		return;
	}

	const bool new_body = collision_body == nullptr;
	if (new_body) {
		if (collision_shapes.is_empty()) {
			return;
		}
		collision_body = memnew(StaticBody3D);
		collision_body->set_name(SNAME("FormationCollision"));
		collision_body->set_ray_pickable(false);
		collision_shape_owner = collision_body->create_shape_owner(collision_body);
		collision_body_id = collision_body->get_instance_id();
	} else {
		collision_body->shape_owner_clear_shapes(collision_shape_owner);
	}
	for (int i = 0; i < collision_shapes.size(); ++i) {
		const Ref<Shape3D> shape = collision_shapes[i];
		if (shape.is_valid()) {
			collision_body->shape_owner_add_shape(collision_shape_owner, shape);
		}
	}
	if (new_body) {
		add_child(collision_body, false, Node::INTERNAL_MODE_BACK);
	}
#endif
}

namespace {

constexpr int CLIFF_MESH_VERSION = 5;
constexpr int CLIFF_SCATTER_VERSION = 1;
constexpr int CLIFF_MAX_SEGMENTS = 320;
constexpr int CLIFF_MAX_ROCKS = 144;
constexpr real_t CLIFF_SKIPPED_ROCK = real_t(1e20);
constexpr real_t CLIFF_INNER_PROBE = 2.0;
constexpr real_t CLIFF_OUTER_PROBE = 8.0;
constexpr real_t CLIFF_UNLIMITED_SECTION = 200.0;

struct CliffControl {
	const char *name;
	const char *hint;
	double minimum;
	double maximum;
	double defaults[3];
	bool integer = false;

	Variant value(double p_value) const {
		const double bounded = CLAMP(p_value, minimum, maximum);
		return integer ? Variant(int(bounded)) : Variant(bounded);
	}
};

constexpr CliffControl CLIFF_CONTROLS[] = {
	{ "height", "0.1,25,0.05,suffix:m", 0.1, 25, { 3.8, 2.6, 1.1 } },
	{ "ledge_depth", "0.1,12,0.05,suffix:m", 0.1, 12, { 0.85, 0.46, 0.9 } },
	{ "layer_count", "1,8,1", 1, 8, { 4, 3, 2 }, true },
	{ "breakup", "0,1,0.01", 0, 1, { 0.43, 0.72, 0.69 } },
	{ "apron_width", "0,35,0.1,suffix:m", 0, 35, { 4.5, 2.8, 6.2 } },
	{ "rock_density", "0,4,0.05,suffix:rocks/m", 0, 4, { 1.35, 1.05, 2.8 } },
	{ "downhill_side", "Auto,Right,Left", 0, 2, { 0, 0, 0 }, true },
};

const CliffControl *find_cliff_control(const StringName &p_name) {
	for (const CliffControl &control : CLIFF_CONTROLS) {
		if (p_name == control.name) {
			return &control;
		}
	}
	return nullptr;
}

real_t cliff_toe_run(int p_preset, real_t p_depth, real_t p_apron) {
	switch (p_preset) {
		case CliffScree::LOOSE_SCREE_SLOPE:
			return p_depth + p_apron * 0.38;
		case CliffScree::BROKEN_ROAD_CUT:
			return p_depth * 1.65;
		default:
			return p_depth;
	}
}

real_t cliff_section_extent(int p_preset, real_t p_depth, real_t p_apron) {
	return MAX(p_depth * real_t(1.4), cliff_toe_run(p_preset, p_depth, p_apron) + p_apron);
}

struct CliffStation {
	Vector3 point;
	Vector2 grades;
	Vector2 outer_grades;
	Vector3 downhill;
	real_t distance;
	Vector2 width_limits = Vector2(CLIFF_UNLIMITED_SECTION, CLIFF_UNLIMITED_SECTION);
};

real_t horizontal_length(const Vector3 &p_vector) {
	return Vector2(p_vector.x, p_vector.z).length();
}

Vector<CliffStation> make_cliff_stations(const PackedVector3Array &p_points, const PackedVector2Array &p_grades,
		const PackedVector2Array &p_outer_grades, int p_side, real_t p_extent) {
	Vector<CliffStation> stations;
	if (p_points.size() < 2) {
		return stations;
	}
	real_t cumulative[CliffScree::MAX_STROKE_POINTS] = {};
	Vector2 grades_integral;
	const bool measured = p_grades.size() == p_points.size();
	const bool measured_far = p_outer_grades.size() == p_points.size();
	for (int i = 1; i < p_points.size(); ++i) {
		const real_t length = horizontal_length(p_points[i] - p_points[i - 1]);
		cumulative[i] = cumulative[i - 1] + length;
		if (measured) {
			grades_integral += (p_grades[i] + p_grades[i - 1]) * (length * 0.5);
		}
	}
	const real_t length = cumulative[p_points.size() - 1];
	if (!Math::is_finite(length) || length < 0.05) {
		return stations;
	}
	const bool left = p_side == 2 || (p_side == 0 && grades_integral.y < grades_integral.x);
	const int segments = int(CLAMP(Math::ceil(length / 0.36), 1.0, double(CLIFF_MAX_SEGMENTS)));
	const int tangent_window = CLAMP(int(p_extent * real_t(0.4) / (length / segments)), 1, 16);
	stations.resize(segments + 1);
	CliffStation *samples = stations.ptrw();
	int segment = 1;
	for (int i = 0; i <= segments; ++i) {
		const real_t s = length * real_t(i) / segments;
		while (segment < p_points.size() - 1 && cumulative[segment] <= s) {
			++segment;
		}
		const real_t span = cumulative[segment] - cumulative[segment - 1];
		const real_t t = span > CMP_EPSILON ? CLAMP((s - cumulative[segment - 1]) / span, 0.0, 1.0) : 1.0;
		const Vector3 point = p_points[segment - 1].lerp(p_points[segment], t);
		Vector2 slope = measured ? p_grades[segment - 1].lerp(p_grades[segment], t) : Vector2();
		Vector2 outer_slope = measured_far ? p_outer_grades[segment - 1].lerp(p_outer_grades[segment], t) : slope;
		if (left) {
			SWAP(slope.x, slope.y);
			SWAP(outer_slope.x, outer_slope.y);
		}
		samples[i] = { point, slope, outer_slope, Vector3(), s };
	}
	for (int i = 0; i <= segments; ++i) {
		Vector3 tangent = samples[MIN(i + tangent_window, segments)].point - samples[MAX(i - tangent_window, 0)].point;
		tangent.y = 0.0;
		if (tangent.is_zero_approx()) {
			tangent = i > 0 ? Vector3::UP.cross(samples[i - 1].downhill) * (left ? -1.0 : 1.0) : Vector3(0, 0, -1);
		}
		samples[i].downhill = tangent.normalized().cross(Vector3::UP) * (left ? -1.0 : 1.0);
	}
	// Cap the inside of a bend below its radius of curvature so neighboring cross
	// sections cannot fold through one another as the apron widens.
	for (int i = 0; i <= segments; ++i) {
		const CliffStation &before = samples[MAX(i - 1, 0)];
		const CliffStation &after = samples[MIN(i + 1, segments)];
		const Vector3 forward = Vector3::UP.cross(samples[i].downhill) * (left ? -1.0 : 1.0);
		const real_t curvature = (after.downhill - before.downhill).dot(forward) / (after.distance - before.distance);
		if (Math::abs(curvature) * p_extent > real_t(0.65)) {
			const real_t limit = real_t(0.65) / Math::abs(curvature);
			samples[i].width_limits[curvature < 0.0 ? 0 : 1] = limit;
		}
	}
	return stations;
}

Vector3 cliff_offset(const CliffStation &p_station, real_t p_run, real_t p_lift, real_t p_extent) {
	const int side = p_run < 0.0 ? 1 : 0;
	p_run *= MIN(real_t(1.0), p_station.width_limits[side] / p_extent);
	const real_t distance = Math::abs(p_run);
	const real_t near_height = p_station.grades[side] * CLIFF_INNER_PROBE;
	const real_t far_height = p_station.outer_grades[side] * CLIFF_OUTER_PROBE;
	const real_t outside_grade = (far_height - near_height) / (CLIFF_OUTER_PROBE - CLIFF_INNER_PROBE);
	const real_t terrain = distance <= CLIFF_INNER_PROBE ? p_station.grades[side] * distance :
			near_height + outside_grade * (MIN(distance, CLIFF_OUTER_PROBE) - CLIFF_INNER_PROBE) +
					CLAMP(outside_grade, -3.0, 3.0) * MAX(real_t(0.0), distance - CLIFF_OUTER_PROBE);
	return p_station.point + p_station.downhill * p_run + Vector3(0, terrain + p_lift, 0);
}

bool cliff_section_faces_left(const CliffStation &p_first, const CliffStation &p_second) {
	return (p_second.point - p_first.point).cross(Vector3::UP).dot(p_first.downhill + p_second.downhill) < 0.0;
}

struct CliffSectionPoint {
	Vector3 position;
	Color color;
	Vector2 uv;

	void extend_uv(const CliffSectionPoint &p_begin) {
		uv = p_begin.uv + Vector2(0, p_begin.position.distance_to(position));
	}
};

struct CliffSurface {
	PackedVector3Array positions;
	PackedVector3Array normals;
	PackedFloat32Array tangents;
	PackedVector2Array uvs;
	PackedColorArray colors;
	PackedInt32Array indices;

	void append_vertex(const CliffSectionPoint &p_point, const Vector3 &p_normal, const Vector3 &p_tangent, float p_sign, const Vector2 &p_uv) {
		positions.push_back(p_point.position);
		normals.push_back(p_normal);
		uvs.push_back(p_uv);
		colors.push_back(p_point.color);
		tangents.push_back(p_tangent.x);
		tangents.push_back(p_tangent.y);
		tangents.push_back(p_tangent.z);
		tangents.push_back(p_sign);
	}

	void append_quad(const CliffSectionPoint &p_a, const CliffSectionPoint &p_b, const CliffSectionPoint &p_c, const CliffSectionPoint &p_d,
			bool p_uphill_left, bool p_other_diagonal = false) {
		const Vector3 along = (p_b.position - p_a.position + p_c.position - p_d.position) * 0.5;
		const Vector3 across = (p_d.position - p_a.position + p_c.position - p_b.position) * 0.5;
		Vector3 normal = across.cross(along);
		if (normal.length_squared() < CMP_EPSILON2) {
			return;
		}
		normal.normalize();
		if (p_uphill_left) {
			normal = -normal;
		}
		const real_t across_v = (p_d.uv.y - p_a.uv.y + p_c.uv.y - p_b.uv.y) * 0.5;
		const real_t along_v = (p_b.uv.y - p_a.uv.y + p_c.uv.y - p_d.uv.y) * 0.5;
		const Vector3 tangent = (along - across * (along_v / MAX(across_v, real_t(CMP_EPSILON)))).slide(normal).normalized();
		const float sign = normal.cross(tangent).dot(across) < 0.0 ? -1.0f : 1.0f;
		const int offset = positions.size();
		const CliffSectionPoint corner[4] = { p_a, p_b, p_c, p_d };
		for (int i = 0; i < 4; ++i) {
			append_vertex(corner[i], normal, tangent, sign, corner[i].uv);
		}
		const int32_t winding_a[6] = { 0, 1, 2, 0, 2, 3 };
		const int32_t winding_b[6] = { 0, 1, 3, 1, 2, 3 };
		const int32_t *winding = p_other_diagonal ? winding_b : winding_a;
		for (int i = 0; i < 6; i += 3) {
			indices.push_back(offset + winding[i]);
			indices.push_back(offset + winding[i + (p_uphill_left ? 2 : 1)]);
			indices.push_back(offset + winding[i + (p_uphill_left ? 1 : 2)]);
		}
	}

	void append_cap_triangle(const CliffSectionPoint &p_a, const CliffSectionPoint &p_b, const CliffSectionPoint &p_c, const Vector3 &p_outward,
			const Vector3 &p_uv_origin, const Vector3 &p_uv_side) {
		const Vector3 along = p_b.position - p_a.position;
		const Vector3 toward = p_c.position - p_a.position;
		Vector3 normal = toward.cross(along);
		if (normal.length_squared() < CMP_EPSILON2) {
			return;
		}
		normal.normalize();
		const bool reverse = normal.dot(p_outward) < 0.0;
		if (reverse) {
			normal = -normal;
		}
		const Vector3 tangent = p_uv_side.slide(normal).normalized();
		const float sign = normal.cross(tangent).dot(Vector3::UP) < 0.0 ? -1.0f : 1.0f;
		const auto cap_uv = [&](const Vector3 &p_position) {
			const Vector3 relative = p_position - p_uv_origin;
			return Vector2(relative.dot(p_uv_side), relative.y);
		};
		const int offset = positions.size();
		append_vertex(p_a, normal, tangent, sign, cap_uv(p_a.position));
		append_vertex(p_b, normal, tangent, sign, cap_uv(p_b.position));
		append_vertex(p_c, normal, tangent, sign, cap_uv(p_c.position));
		indices.push_back(offset);
		indices.push_back(offset + (reverse ? 2 : 1));
		indices.push_back(offset + (reverse ? 1 : 2));
	}

	static void align_tangent(float *r_tangent, int p_index, const Vector3 &p_normal) {
		const int base = p_index * 4;
		const Vector3 previous(r_tangent[base], r_tangent[base + 1], r_tangent[base + 2]);
		const Vector3 on_surface = previous.slide(p_normal).normalized();
		r_tangent[base] = on_surface.x;
		r_tangent[base + 1] = on_surface.y;
		r_tangent[base + 2] = on_surface.z;
	}

	void smooth_relief_normals() {
		HashMap<Vector3, Vector3> shared_normals;
		const Vector3 *vertices = positions.ptr();
		const Vector3 *original = normals.ptr();
		for (int index = 0; index < positions.size(); ++index) {
			shared_normals[vertices[index]] += original[index];
		}
		Vector3 *normal = normals.ptrw();
		float *tangent = tangents.ptrw();
		for (int index = 0; index < positions.size(); ++index) {
			const Vector3 &sum = shared_normals[vertices[index]];
			if (!sum.is_zero_approx()) {
				normal[index] = sum.normalized();
				align_tangent(tangent, index, normal[index]);
			}
		}
	}

	void match_join_normals(const CliffSurface &p_face) {
		HashMap<Vector3, Vector3> join;
		const Vector3 *apron_vertices = positions.ptr();
		for (int i = 0; i < positions.size(); ++i) {
			if (colors[i].a == 1.0f) {
				join.insert(apron_vertices[i], Vector3());
			}
		}
		const Vector3 *face_vertices = p_face.positions.ptr();
		const Vector3 *face_normals = p_face.normals.ptr();
		for (int i = 0; i < p_face.positions.size(); ++i) {
			if (Vector3 *sum = join.getptr(face_vertices[i])) {
				*sum += face_normals[i];
			}
		}
		Vector3 *normal = normals.ptrw();
		float *tangent = tangents.ptrw();
		for (int i = 0; i < positions.size(); ++i) {
			const Vector3 *sum = join.getptr(apron_vertices[i]);
			if (sum && !sum->is_zero_approx()) {
				normal[i] = sum->normalized();
				align_tangent(tangent, i, normal[i]);
			}
		}
	}

	void append_to(ArrayMesh &r_mesh, const String &p_name) const {
		if (indices.is_empty()) {
			return;
		}
		Array arrays;
		arrays.resize(Mesh::ARRAY_MAX);
		arrays[Mesh::ARRAY_VERTEX] = positions;
		arrays[Mesh::ARRAY_NORMAL] = normals;
		arrays[Mesh::ARRAY_TANGENT] = tangents;
		arrays[Mesh::ARRAY_TEX_UV] = uvs;
		arrays[Mesh::ARRAY_COLOR] = colors;
		arrays[Mesh::ARRAY_INDEX] = indices;
		const int surface = r_mesh.get_surface_count();
		r_mesh.add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
		r_mesh.surface_set_name(surface, p_name);
	}
};

real_t cliff_relief(real_t p_along, real_t p_elevation, uint32_t p_seed, bool p_collision_proxy) {
	const real_t warp = noise(p_along * 0.56, p_elevation * 0.62, p_seed + 297);
	const real_t u = p_along + p_elevation * 0.46 + warp * 0.33;
	const real_t v = p_elevation - p_along * 0.19 + warp * 0.24;
	const real_t swell = noise(u * 0.88, v * 0.74, p_seed + 731);
	const real_t erosion = noise(u * 1.63 - v * 0.38, v * 1.19, p_seed + 681);
	// Keep the broad volume in the proxy and omit the small surface ripples.
	const real_t chips = p_collision_proxy ? 0.0 : noise(u * 2.51 + v * 0.46, v * 2.14, p_seed + 819);
	return swell * 0.68 + erosion * 0.24 + chips * 0.08;
}

real_t cliff_end_taper(real_t p_distance, real_t p_total_length, real_t p_height) {
	const real_t edge = MIN(p_distance, p_total_length - p_distance);
	return Math::smoothstep(real_t(0), MIN(p_height * real_t(1.25), p_total_length * real_t(0.27)), edge);
}

real_t cliff_apron_run(real_t p_width, real_t p_taper, real_t p_distance, uint32_t p_seed) {
	const real_t s = Math::fmod(p_distance, real_t(131072.0));
	return p_width * ((0.34 + 0.25 * (0.5 + 0.5 * noise(s * 0.35, 0.36, p_seed + 211))) * p_taper + 0.05);
}

bool cliff_apron_supports_rock(const CliffSurface &p_apron, int p_face, const Vector3 &p_hit) {
	const int a = p_apron.indices[p_face * 3];
	const int b = p_apron.indices[p_face * 3 + 1];
	const int c = p_apron.indices[p_face * 3 + 2];
	const Vector3 &origin = p_apron.positions[a];
	const Vector3 across = p_apron.positions[b] - origin;
	const Vector3 along = p_apron.positions[c] - origin;
	const Vector3 normal = across.cross(along);
	const real_t area_squared = normal.length_squared();
	if (area_squared < CMP_EPSILON2) {
		return false;
	}
	const Vector3 relative = p_hit - origin;
	const real_t u = relative.cross(along).dot(normal) / area_squared;
	const real_t v = across.cross(relative).dot(normal) / area_squared;
	return p_apron.colors[a].a * (1.0 - u - v) + p_apron.colors[b].a * u + p_apron.colors[c].a * v >= 0.35;
}

Ref<ArrayMesh> build_cliff_mesh(const Vector<CliffStation> &p_stations, const Dictionary &p_recipe, bool p_collision_proxy = false,
		Node3D *p_source = nullptr, const Transform3D &p_local_to_world = Transform3D(),
		const PackedVector3Array &p_saved_seats = PackedVector3Array(), PackedVector3Array *r_sampled_seats = nullptr,
		const CliffScree *p_formation = nullptr, bool p_legacy_seats = false) {
	const int preset = p_recipe["preset"];
	const uint32_t seed = uint32_t(int64_t(p_recipe["seed"]));
	const real_t height = p_recipe["height"];
	const real_t depth = p_recipe["ledge_depth"];
	const int layers = p_recipe["layer_count"];
	const real_t breakup = p_recipe["breakup"];
	const real_t apron_width = p_recipe["apron_width"];
	const real_t density = p_recipe["rock_density"];
	const bool scree_only = preset == CliffScree::LOOSE_SCREE_SLOPE;
	const bool road_cut = preset == CliffScree::BROKEN_ROAD_CUT;
	const real_t toe = cliff_toe_run(preset, depth, apron_width);
	const real_t extent = cliff_section_extent(preset, depth, apron_width);
	const real_t total_length = p_stations[p_stations.size() - 1].distance;
	const int apron_rows = !scree_only && apron_width > 0.0 ? (p_collision_proxy ? 3 : 7) : 0;
	const int crown_steps = p_collision_proxy || scree_only ? 1 : 5;
	const int face_steps = p_collision_proxy ? CLAMP(layers + 3, 4, 10) :
			(scree_only ? CLAMP(layers * 3, 6, 24) : CLAMP(MAX(layers * 4, int(Math::ceil(height / 0.20))), 16, 64));
	const int face_rows = 1 + crown_steps + face_steps;
	const int stride = face_rows + apron_rows;
	const real_t back_run = -depth * (scree_only ? 0.65 : 1.4);
	const real_t plinth_depth = MIN(real_t(1.0), height * real_t(0.11) + real_t(0.24));
	const real_t mass_size = CLAMP(height * real_t(0.37) + depth * real_t(0.36), real_t(0.76), real_t(5.0));
	const real_t relief_scale = MIN(real_t(3.1), height * real_t(0.24) + depth * real_t(0.40)) * (0.36 + 0.64 * breakup);
	const real_t bedding_scale = MIN(depth * real_t(0.23), height * real_t(0.16)) / layers;
	const Color buried_rock(0.69, 0.65, 0.58);
	Vector<CliffSectionPoint> section;
	section.resize(p_stations.size() * stride);
	CliffSectionPoint *profile = section.ptrw();
	for (int i = 0; i < p_stations.size(); ++i) {
		const CliffStation &station = p_stations[i];
		const real_t s = Math::fmod(station.distance, real_t(131072.0));
		const real_t taper = cliff_end_taper(station.distance, total_length, height);
		const real_t along = s / mass_size;
		const real_t wave = noise(along * 0.39, 2.1, seed);
		const real_t spur = noise(along * (road_cut ? 0.92 : 0.68), 4.3, seed + 27);
		const real_t roughness = breakup * (wave * 0.35 + spur * (road_cut ? 0.15 : 0.21));
		const real_t crest = scree_only ? height * (0.31 + 0.51 * wave + 0.28 * spur) : height * (1.0 + roughness);
		const real_t crest_lift = crest * taper - 0.13 * (1.0 - taper);
		const real_t undulation = depth * breakup * (noise(along * 0.51, 0.5, seed + 19) * 0.32 + spur * 0.13);
		const real_t apron_run = cliff_apron_run(apron_width, taper, station.distance, seed);
		// Keep the join above the measured terrain wherever the face has emerged.
		// A separately buried toe wall closes the shape below this line.
		const real_t toe_lift = (scree_only ? -0.11 : CLAMP(height * 0.098, 0.19, 0.56)) * taper - 0.17 * (1.0 - taper);
		auto append = [&](int p_row, real_t p_run, real_t p_lift, const Color &p_tint) {
			profile[i * stride + p_row] = { cliff_offset(station, p_run, p_lift, extent), p_tint };
		};
		append(0, back_run, -0.14, Color(0.86, 0.84, 0.78));
		for (int band = 1; band <= crown_steps; ++band) {
			const real_t t = real_t(band) / crown_steps;
			const real_t lift = mix(-0.14, crest_lift, Math::sin(t * real_t(Math::PI * 0.5)));
			append(band, mix(back_run, undulation * taper, t), lift, Color(0.93, 0.91, 0.86));
		}
		for (int band = 0; band < face_steps; ++band) {
			const real_t drop = real_t(band + 1) / face_steps;
			// Roll the exposed face through the crown before dropping into the wall.
			const real_t descent = scree_only ? drop : drop * (0.14 + 0.86 * smoothstep(0.0, 0.29, drop));
			const real_t elevation = (1.0 - descent) * height / mass_size;
			const real_t envelope = band + 1 == face_steps ? 0.0 : Math::sin(descent * real_t(Math::PI)) * taper;
			const real_t relief = scree_only ? 0.0 : cliff_relief(along, elevation, seed, p_collision_proxy);
			const real_t dip = noise(along * 0.53, elevation * 0.91, seed + 403);
			const real_t layer_phase = descent * layers + dip * 0.56 + spur * 0.30;
			const real_t layer_presence = smoothstep(-0.65, 0.54, noise(along * 0.43 + elevation * 0.41, elevation * 0.71, seed + 653));
			const real_t bedding = scree_only || p_collision_proxy ? 0.0 : Math::cos(layer_phase * real_t(Math::TAU)) * bedding_scale * layer_presence;
			const real_t run_progress = scree_only ? drop : drop * (0.55 + 0.45 * drop * drop);
			const real_t run = toe * run_progress + undulation * (1.0 - drop) * taper;
			const real_t lift = mix(crest_lift, toe_lift, descent) + envelope * breakup * dip * MIN(height * real_t(0.043), real_t(0.16));
			const real_t tint = 0.89 + 0.08 * noise(along * 0.85, elevation * 0.7, seed + 77) + relief * 0.04;
			const int row = 1 + crown_steps + band;
			append(row, run, lift, Color(tint, tint * 0.975, tint * 0.92));
			// Apply relief sideways so the terrain grade does not amplify small folds.
			profile[i * stride + row].position += station.downhill * envelope * (relief_scale * relief + bedding) *
					MIN(real_t(1.0), station.width_limits.x / extent);
		}
		for (int band = 0; band < apron_rows; ++band) {
			const real_t t = real_t(band + 1) / apron_rows;
			const real_t rubble = noise(s * 1.19, t * 5.1, seed + 173);
			const real_t contact = mix(toe_lift, -0.23, t);
			const real_t lift = contact + Math::sin(t * real_t(Math::PI)) * 0.19 * (0.32 + 0.68 * rubble * breakup) * taper;
			const real_t run = toe + apron_run * t;
			const real_t coverage = 1.0 - smoothstep(0.19, 0.99, t + rubble * 0.13 * t * (1.0 - t));
			// Finish fading before the skirt enters the terrain, where the depth test clips it.
			const real_t opacity = p_collision_proxy ? 1.0 : coverage * taper * smoothstep(0.03, 0.24, lift);
			append(face_rows + band, run, lift, Color(0.84 + 0.08 * rubble, 0.80 + 0.08 * rubble, 0.73 + 0.08 * rubble, opacity));
		}
	}

	// Parameterize every cross section once. Adjacent strips and the apron
	// share the same metre coordinates even as the face height varies.
	const int toe_row = face_rows - 1;
	for (int i = 0; i < p_stations.size(); ++i) {
		CliffSectionPoint *cross_section = &profile[i * stride];
		const real_t u = p_stations[i].distance;
		cross_section[toe_row].uv = Vector2(u, 0);
		for (int row = toe_row - 1; row >= 0; --row) {
			const CliffSectionPoint &next = cross_section[row + 1];
			cross_section[row].uv = Vector2(u, next.uv.y - next.position.distance_to(cross_section[row].position));
		}
		for (int row = toe_row + 1; row < stride; ++row) {
			cross_section[row].extend_uv(cross_section[row - 1]);
		}
	}

	CliffSurface cliff;
	CliffSurface apron;
	auto buried = [&](const CliffStation &p_station, real_t p_run) {
		return CliffSectionPoint{ cliff_offset(p_station, p_run, -plinth_depth, extent), buried_rock };
	};
	for (int i = 0; i + 1 < p_stations.size(); ++i) {
		const CliffStation &first = p_stations[i];
		const CliffStation &second = p_stations[i + 1];
		const bool left = cliff_section_faces_left(first, second);
		const CliffSectionPoint *section_a = &profile[i * stride];
		const CliffSectionPoint *section_b = &profile[(i + 1) * stride];
		for (int band = 0; band + 1 < stride; ++band) {
			const CliffSectionPoint &a = section_a[band];
			const CliffSectionPoint &b = section_b[band];
			const CliffSectionPoint &c = section_b[band + 1];
			const CliffSectionPoint &d = section_a[band + 1];
			CliffSurface &surface = band < face_rows - 1 ? cliff : apron;
			surface.append_quad(a, b, c, d, left, ((i + band) & 1) != 0);
		}
	}
	if (!p_collision_proxy) {
		cliff.smooth_relief_normals();
		if (!apron.indices.is_empty()) {
			apron.smooth_relief_normals();
			apron.match_join_normals(cliff);
		}
		for (int i = 0; i + 1 < p_stations.size(); ++i) {
			const CliffStation &first = p_stations[i];
			const CliffStation &second = p_stations[i + 1];
			const bool left = cliff_section_faces_left(first, second);
			const CliffSectionPoint *section_a = &profile[i * stride];
			const CliffSectionPoint *section_b = &profile[(i + 1) * stride];
			CliffSectionPoint front_a = buried(first, toe);
			CliffSectionPoint front_b = buried(second, toe);
			front_a.extend_uv(section_a[toe_row]);
			front_b.extend_uv(section_b[toe_row]);
			CliffSectionPoint rear_a = buried(first, back_run);
			CliffSectionPoint rear_b = buried(second, back_run);
			rear_a.extend_uv(front_a);
			rear_b.extend_uv(front_b);
			CliffSectionPoint back_a = section_a[0];
			CliffSectionPoint back_b = section_b[0];
			back_a.extend_uv(rear_a);
			back_b.extend_uv(rear_b);
			cliff.append_quad(section_a[toe_row], section_b[toe_row], front_b, front_a, left);
			cliff.append_quad(front_a, front_b, rear_b, rear_a, left);
			cliff.append_quad(rear_a, rear_b, back_b, back_a, left);
		}
		const int end = p_stations.size() - 1;
		for (const int station_index : { 0, end }) {
			const CliffStation &station = p_stations[station_index];
			const CliffStation &neighbor = p_stations[station_index == 0 ? 1 : end - 1];
			const Vector3 outward = (station.point - neighbor.point).normalized();
			const CliffSectionPoint *boundary = &profile[station_index * stride];
			const CliffSectionPoint front = buried(station, toe);
			const CliffSectionPoint rear = buried(station, back_run);
			const CliffSectionPoint center{ (front.position + rear.position) * 0.5 + Vector3(0, plinth_depth * 0.23, 0), buried_rock };
			const auto append_cap = [&](const CliffSectionPoint &p_a, const CliffSectionPoint &p_b) {
				cliff.append_cap_triangle(p_a, p_b, center, outward, station.point, station.downhill);
			};
			for (int band = 0; band + 1 < face_rows; ++band) {
				append_cap(boundary[band], boundary[band + 1]);
			}
			append_cap(boundary[toe_row], front);
			append_cap(front, rear);
			append_cap(rear, boundary[0]);
		}
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->set_name(CliffScree::preset_label(preset));
	cliff.append_to(*mesh.ptr(), scree_only ? TTR("Exposed Slope") : TTR("Cliff Face"));
	if (!apron.indices.is_empty()) {
		mesh->set_meta(SNAME("cliff_apron_surface"), mesh->get_surface_count());
		apron.append_to(*mesh.ptr(), TTR("Scree Apron"));
	}

	const int count = !p_collision_proxy && apron_width > 0.0 ? int(CLAMP(Math::round(total_length * density), 0.0, double(CLIFF_MAX_ROCKS))) : 0;
	if (r_sampled_seats) {
		r_sampled_seats->resize(count);
	}
	if (count > 0) {
		const bool replay_seats = !p_source && p_saved_seats.size() == count;
		const Ref<TriangleMesh> generated_support = replay_seats ? Ref<TriangleMesh>() : mesh->generate_triangle_mesh();
		const Transform3D to_local = p_local_to_world.affine_inverse();
		const Basis to_world_normal = to_local.basis.transposed();
		const real_t generated_top = p_local_to_world.xform(mesh->get_aabb()).get_end().y + 0.05;
		real_t source_top = -Math::INF;
		if (const MeshInstance3D *source_mesh = Object::cast_to<MeshInstance3D>(p_source)) {
			source_top = source_mesh->get_global_transform().xform(source_mesh->get_aabb()).get_end().y + 0.05;
		}
		const int cliff_faces = cliff.indices.size() / 3;
		const Vector3 skipped(0, CLIFF_SKIPPED_ROCK, 0);
		const real_t world_up_scale = p_local_to_world.basis.get_column(1).length();
		const Ref<World3D> world = p_source && p_formation ? p_source->get_world_3d() : Ref<World3D>();
		const Node *preview_parent = p_formation && !p_formation->get_owner() ? Object::cast_to<CliffScree>(p_formation->get_parent()) : nullptr;
		auto seat_on_surface = [&](const Vector3 &p_estimate, const Vector3 &p_fallback, real_t p_run, real_t p_max_height, real_t p_rock_height) -> Vector3 {
			const Vector3 estimate = p_local_to_world.xform(p_estimate);
			const real_t search = CLAMP(real_t(2.0) + p_run * real_t(0.55), real_t(2.0), real_t(16.0)) * world_up_scale;
			const Vector3 end = estimate - Vector3(0, search, 0);
			Vector3 contact;
			Vector3 normal;
			bool found = false;
			if (p_source) {
				const Vector3 origin(estimate.x, MAX(estimate.y + search, source_top), estimate.z);
				found = CliffScree::intersect_draw_surface(p_source, origin, end, contact, &normal);
				if (!found || contact.y - estimate.y > search) {
					return skipped;
				}
			}
			if (generated_support.is_valid() && generated_top > end.y) {
				const Vector3 origin = to_local.xform(Vector3(estimate.x, generated_top, estimate.z));
				Vector3 hit;
				Vector3 unused_normal;
				int32_t face = -1;
				if (generated_support->intersect_segment(origin, to_local.xform(end), hit, unused_normal, nullptr, &face) &&
						(face < cliff_faces || cliff_apron_supports_rock(apron, face - cliff_faces, hit))) {
					const Vector3 generated = p_local_to_world.xform(hit);
					if (!found || generated.y > contact.y) {
						if (!scree_only && face < cliff_faces) {
							return skipped;
						}
						contact = generated;
						normal = to_world_normal.xform(generated_support->get_triangles()[face].normal).normalized();
						found = true;
					}
				}
			}
			if (!found) {
				return p_local_to_world.xform(p_fallback).y <= p_max_height ? p_fallback : skipped;
			}
			if (world.is_valid()) {
				// Nearby meshes can cover the picked Landscape or a piece of the picked mountain.
				// Check their actual triangles before a rock is placed under an exposed face.
				const Vector3 probe_base = contact + Vector3(0, 0.002, 0);
				const Vector3 probe_top(estimate.x, MAX(estimate.y + search, contact.y + real_t(0.05)), estimate.z);
				const Vector<ObjectID> candidates = RenderingServer::get_singleton()->instances_cull_ray(probe_base, probe_top, world->get_scenario());
				for (const ObjectID &id : candidates) {
					MeshInstance3D *neighbor = ObjectDB::get_instance<MeshInstance3D>(id);
					if (!neighbor || !neighbor->get_owner() || neighbor == p_source || neighbor == p_formation || neighbor == preview_parent ||
							p_formation->is_ancestor_of(neighbor)) {
						continue;
					}
					const real_t top = neighbor->get_global_transform().xform(neighbor->get_aabb()).get_end().y + 0.05;
					Vector3 hit;
					Vector3 hit_normal;
					if (top > contact.y + 0.002 && CliffScree::intersect_draw_surface(neighbor, Vector3(estimate.x, top, estimate.z),
								contact + Vector3(0, 0.002, 0), hit, &hit_normal)) {
						contact = hit;
						normal = hit_normal;
					}
				}
			}
			// A higher face blocks the placement, even if there is a lower surface underneath it.
			if (contact.y > p_max_height || normal.y < 0.50) {
				return skipped;
			}
			// RockSurface's origin is the bottom centre. Settle that base into the contact by a small amount.
			contact.y -= MIN(real_t(0.025), p_rock_height * world_up_scale * real_t(0.08));
			return to_local.xform(contact);
		};
		RandomPCG random(seed ^ 0xa518bf69U);
		RockSurface rocks;
		Settings rock_settings = find_preset("rock")->defaults;
		rock_settings.facet_strength = 0.81;
		const int group_size = scree_only ? 4 : 3;
		const int groups = (count + group_size - 1) / group_size;
		real_t cluster_center = 0.0;
		real_t cluster_run = 0.0;
		for (int rock = 0; rock < count; ++rock) {
			if (rock % group_size == 0) {
				cluster_center = (rock / group_size + random.random(0.13f, 0.87f)) / groups;
				cluster_run = random.random(0.06f, 0.95f);
			}
			const real_t along = CLAMP(cluster_center + random.random(-0.4f, 0.4f) / groups, 0.0, 1.0) * (p_stations.size() - 1);
			const int index = MIN(int(along), p_stations.size() - 2);
			const real_t t = along - index;
			const CliffStation &a = p_stations[index];
			const CliffStation &b = p_stations[index + 1];
			const CliffStation station = { a.point.lerp(b.point, t), a.grades.lerp(b.grades, t), a.outer_grades.lerp(b.outer_grades, t),
				a.downhill.lerp(b.downhill, t).normalized(), a.distance + (b.distance - a.distance) * t, a.width_limits.lerp(b.width_limits, t) };
			const real_t distance = CLAMP(cluster_run + random.random(-0.23f, 0.23f), 0.04, 0.96);
			const real_t taper = cliff_end_taper(station.distance, total_length, height);
			const real_t inner_run = scree_only ? toe * real_t(0.52) : toe;
			const real_t span = scree_only ? toe - inner_run : cliff_apron_run(apron_width, taper, station.distance, seed);
			const real_t run = inner_run + distance * span;
			const real_t near_toe = 1.0 - distance;
			const real_t size = MIN(1.65, (scree_only ? 0.36 : 0.21) + height * 0.37) * (0.21 + 0.79 * near_toe * near_toe) *
					random.random(0.53f, 1.24f);
			const real_t stone_height = size * random.random(0.38f, 0.79f);
			const real_t seat = near_toe * near_toe * MIN(height * 0.10, real_t(0.36)) - stone_height * 0.22;
			const uint32_t rock_seed = random.rand();
			const Vector3 rock_size(size, stone_height, size * random.random(0.67f, 1.30f));
			const Vector3 ground = cliff_offset(station, run, 0.0, extent);
			const Vector3 inner_ground = cliff_offset(station, inner_run, 0.0, extent);
			const real_t upper_grade = MIN(p_local_to_world.xform(inner_ground).y, p_local_to_world.xform(station.point).y);
			const real_t local_rise = CLAMP(real_t(0.30) + size * real_t(0.65), real_t(0.40), real_t(1.10));
			const real_t rise = local_rise * world_up_scale;
			Vector3 center;
			if (replay_seats) {
				center = p_saved_seats[rock];
				if (p_legacy_seats && center.y != CLIFF_SKIPPED_ROCK) {
					// Preserve an old seat only if its contact is still in the apron. A detached
					// asset has no source mesh to sample when migrating its saved placements.
					const real_t scale = MIN(real_t(1.0), station.width_limits[0] / extent);
					const real_t old_offset = (center - station.point).dot(station.downhill);
					if (scale <= CMP_EPSILON || old_offset < inner_run * scale || old_offset > (inner_run + span) * scale) {
						center = skipped;
					} else {
						const Vector3 old_grade = cliff_offset(station, old_offset / scale, 0.0, extent);
						const real_t old_grade_height = p_local_to_world.xform(old_grade).y;
						const real_t old_height = p_local_to_world.xform(center).y;
						if (old_height > MIN(old_grade_height, upper_grade) + rise || old_height < old_grade_height - rise) {
							center = skipped;
						}
					}
				}
			} else {
				const real_t contact_limit = MIN(p_local_to_world.xform(ground).y, upper_grade) + rise;
				center = seat_on_surface(ground, cliff_offset(station, run, seat, extent), run, contact_limit, stone_height);
			}
			if (r_sampled_seats) {
				r_sampled_seats->set(rock, center);
			}
			if (center.y != CLIFF_SKIPPED_ROCK) {
				rocks.append(center, rock_size, size > 0.42 ? 3 : 2, rock_settings, rock_seed);
			}
		}
		if (!rocks.indices.is_empty()) {
			const Ref<ArrayMesh> fragments = rocks.build();
			const int surface = mesh->get_surface_count();
			mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, fragments->surface_get_arrays(0));
			mesh->surface_set_name(surface, TTR("Scree Rocks"));
		}
	}
	return mesh;
}

} // namespace

String CliffScree::preset_label(int p_preset) {
	switch (p_preset) {
		case BROKEN_ROAD_CUT:
			return TTR("Broken Road Cut");
		case LOOSE_SCREE_SLOPE:
			return TTR("Loose Scree Slope");
		default:
			return TTR("Layered Cliff");
	}
}

bool CliffScree::intersect_draw_surface(Node3D *p_surface, const Vector3 &p_origin, const Vector3 &p_end, Vector3 &r_hit, Vector3 *r_normal) {
	if (!p_surface || !p_surface->is_visible_in_tree() || p_surface->is_queued_for_deletion() ||
			!p_origin.is_finite() || !p_end.is_finite() || (p_end - p_origin).is_zero_approx()) {
		return false;
	}
	const Transform3D to_world = p_surface->get_global_transform();
	if (!to_world.is_finite() || Math::is_zero_approx(to_world.basis.determinant())) {
		return false;
	}
	const Vector3 ray = p_end - p_origin;
	if (const Terrain *terrain = Object::cast_to<Terrain>(p_surface)) {
		if (!terrain->raycast_height_editor(p_origin, ray.normalized(), r_hit, false) || p_origin.distance_squared_to(r_hit) > ray.length_squared()) {
			return false;
		}
		if (r_normal) {
			const Transform3D to_local = to_world.affine_inverse();
			const Vector3 local = to_local.xform(r_hit);
			Vector3 position;
			Vector3 normal;
			if (!terrain->sample_foliage_surface(Vector2(local.x, local.z), position, normal)) {
				return false;
			}
			*r_normal = to_local.basis.transposed().xform(normal).normalized();
		}
		return true;
	}

	const MeshInstance3D *instance = Object::cast_to<MeshInstance3D>(p_surface);
	const Ref<Mesh> mesh = instance ? instance->get_mesh() : Ref<Mesh>();
	if (mesh.is_null()) {
		return false;
	}
	const Transform3D to_local = to_world.affine_inverse();
	Vector3 start = to_local.xform(p_origin);
	const Vector3 end = to_local.xform(p_end);
	if (!mesh->get_aabb().grow(0.001).intersects_segment(start, end)) {
		return false;
	}
	const Ref<TriangleMesh> triangles = mesh->generate_triangle_mesh();
	if (triangles.is_null()) {
		return false;
	}
	const Vector3 direction = (end - start).normalized();
	Vector3 local_hit;
	Vector3 local_normal;
	int32_t surface_index = -1;
	int32_t face_index = -1;
	while (direction.dot(end - start) > 0.0 && triangles->intersect_segment(start, end, local_hit, local_normal, &surface_index, &face_index)) {
		const Ref<Material> material = instance->get_active_material(surface_index);
		const Ref<BaseMaterial3D> standard = material;
		const bool back_face = triangles->get_triangles()[face_index].normal.dot(direction) > 0.0;
		const bool culled = standard.is_valid() ? (back_face ? standard->get_cull_mode() == BaseMaterial3D::CULL_BACK : standard->get_cull_mode() == BaseMaterial3D::CULL_FRONT) :
				(back_face && material.is_null());
		if (!culled) {
			r_hit = to_world.xform(local_hit);
			if (r_normal) {
				*r_normal = to_local.basis.transposed().xform(local_normal).normalized();
			}
			return true;
		}
		// Advance past a culled triangle while still testing any exposed face behind it.
		const Vector3 after = local_hit + direction * 0.001;
		if (direction.dot(after - start) <= 0.0) {
			break;
		}
		start = after;
	}
	return false;
}

void CliffScree::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_preset", "preset"), &CliffScree::set_preset);
	ClassDB::bind_method(D_METHOD("get_preset"), &CliffScree::get_preset);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &CliffScree::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &CliffScree::get_seed);
	ClassDB::bind_method(D_METHOD("set_stroke", "points", "grades", "outer_grades"), &CliffScree::set_stroke, DEFVAL(PackedVector2Array()), DEFVAL(PackedVector2Array()));
	ClassDB::bind_method(D_METHOD("get_points"), &CliffScree::get_points);
	ClassDB::bind_method(D_METHOD("get_grades"), &CliffScree::get_grades);
	ClassDB::bind_method(D_METHOD("get_outer_grades"), &CliffScree::get_outer_grades);
	ClassDB::bind_method(D_METHOD("set_stroke_support", "support", "contacts"), &CliffScree::set_stroke_support, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("_set_stroke_support_path", "support"), &CliffScree::_set_stroke_support_path);
	ClassDB::bind_method(D_METHOD("get_stroke_support"), &CliffScree::get_stroke_support);
	ClassDB::bind_method(D_METHOD("_set_stroke_contacts", "contacts"), &CliffScree::_set_stroke_contacts);
	ClassDB::bind_method(D_METHOD("get_stroke_contacts"), &CliffScree::get_stroke_contacts);
	ClassDB::bind_method(D_METHOD("_set_points", "points"), &CliffScree::_set_points);
	ClassDB::bind_method(D_METHOD("_set_grades", "grades"), &CliffScree::_set_grades);
	ClassDB::bind_method(D_METHOD("_set_outer_grades", "grades"), &CliffScree::_set_outer_grades);
	ClassDB::bind_method(D_METHOD("_set_shape_overrides", "overrides"), &CliffScree::_set_shape_overrides);
	ClassDB::bind_method(D_METHOD("_get_shape_overrides"), &CliffScree::_get_shape_overrides);
	ClassDB::bind_method(D_METHOD("set_cliff_material", "material"), &CliffScree::set_cliff_material);
	ClassDB::bind_method(D_METHOD("get_cliff_material"), &CliffScree::get_cliff_material);
	ClassDB::bind_method(D_METHOD("get_effective_cliff_material", "surface"), &CliffScree::get_effective_cliff_material);
	ClassDB::bind_method(D_METHOD("has_cliff_surface_overrides"), &CliffScree::has_cliff_surface_overrides);
	ClassDB::bind_method(D_METHOD("refresh_mesh"), &CliffScree::refresh_mesh);
	ClassDB::bind_method(D_METHOD("save_cliff_scene", "path"), &CliffScree::save_cliff_scene);
	ClassDB::bind_static_method("CliffScree", D_METHOD("preset_label", "preset"), &CliffScree::preset_label);

	BIND_CONSTANT(LAYERED_CLIFF);
	BIND_CONSTANT(BROKEN_ROAD_CUT);
	BIND_CONSTANT(LOOSE_SCREE_SLOPE);

	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR3_ARRAY, "stroke_points", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_points", "get_points");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR2_ARRAY, "stroke_grades", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_grades", "get_grades");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_VECTOR2_ARRAY, "stroke_outer_grades", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_outer_grades", "get_outer_grades");
	ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "stroke_support", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_stroke_support_path", "get_stroke_support");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "stroke_contacts", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_stroke_contacts", "get_stroke_contacts");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "cliff_shape_overrides", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_shape_overrides", "_get_shape_overrides");
	ADD_GROUP("Generation", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "preset", PROPERTY_HINT_ENUM, "Layered Cliff,Broken Road Cut,Loose Scree Slope"), "set_preset", "get_preset");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed", PROPERTY_HINT_RANGE, "0,2147483647,1,or_greater,hide_slider"), "set_seed", "get_seed");
	ADD_GROUP("Surface", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cliff_material", PROPERTY_HINT_RESOURCE_TYPE, "BaseMaterial3D,ShaderMaterial", PROPERTY_USAGE_EDITOR), "set_cliff_material", "get_cliff_material");
	_bind_cliff_collision();
}

void CliffScree::set_preset(int p_preset) {
	ERR_FAIL_COND(p_preset < LAYERED_CLIFF || p_preset > LOOSE_SCREE_SLOPE);
	if (preset != p_preset) {
		preset = p_preset;
		_queue_rebuild();
		notify_property_list_changed();
	}
}

int CliffScree::get_preset() const {
	return preset;
}

void CliffScree::set_seed(int64_t p_seed) {
	if (seed != p_seed) {
		seed = p_seed;
		_queue_rebuild();
	}
}

int64_t CliffScree::get_seed() const {
	return seed;
}

void CliffScree::_set_points(const PackedVector3Array &p_points) {
	ERR_FAIL_COND(p_points.size() > MAX_STROKE_POINTS);
	for (const Vector3 &point : p_points) {
		ERR_FAIL_COND(!point.is_finite() || point.length_squared() > 1e16);
	}
	points = p_points;
	_queue_rebuild();
}

void CliffScree::_set_grades(const PackedVector2Array &p_grades) {
	ERR_FAIL_COND(p_grades.size() > MAX_STROKE_POINTS);
	for (const Vector2 &grade : p_grades) {
		ERR_FAIL_COND(!grade.is_finite() || Math::abs(grade.x) > 64.0 || Math::abs(grade.y) > 64.0);
	}
	grades = p_grades;
	_queue_rebuild();
}

void CliffScree::_set_outer_grades(const PackedVector2Array &p_grades) {
	ERR_FAIL_COND(p_grades.size() > MAX_STROKE_POINTS);
	for (const Vector2 &grade : p_grades) {
		ERR_FAIL_COND(!grade.is_finite() || Math::abs(grade.x) > 64.0 || Math::abs(grade.y) > 64.0);
	}
	outer_grades = p_grades;
	_queue_rebuild();
}

void CliffScree::set_stroke(const PackedVector3Array &p_points, const PackedVector2Array &p_grades, const PackedVector2Array &p_outer_grades) {
	ERR_FAIL_COND(p_points.size() > MAX_STROKE_POINTS ||
			(!p_grades.is_empty() && p_grades.size() != p_points.size()) ||
			(!p_outer_grades.is_empty() && p_outer_grades.size() != p_points.size()));
	for (const Vector3 &point : p_points) {
		ERR_FAIL_COND(!point.is_finite() || point.length_squared() > 1e16);
	}
	for (const Vector2 &grade : p_grades) {
		ERR_FAIL_COND(!grade.is_finite() || Math::abs(grade.x) > 64.0 || Math::abs(grade.y) > 64.0);
	}
	for (const Vector2 &grade : p_outer_grades) {
		ERR_FAIL_COND(!grade.is_finite() || Math::abs(grade.x) > 64.0 || Math::abs(grade.y) > 64.0);
	}
	points = p_points;
	grades = p_grades;
	outer_grades = p_outer_grades;
	if (is_inside_tree()) {
		_queue_rebuild();
	} else {
		refresh_mesh();
	}
}

PackedVector3Array CliffScree::get_points() const {
	return points;
}

PackedVector2Array CliffScree::get_grades() const {
	return grades;
}

PackedVector2Array CliffScree::get_outer_grades() const {
	return outer_grades;
}

void CliffScree::set_stroke_support(const NodePath &p_support, const Dictionary &p_contacts) {
	ERR_FAIL_COND(p_support.is_absolute() || p_support.get_subname_count() != 0);
	_set_stroke_support_path(p_support);
	_set_stroke_contacts(p_contacts);
}

void CliffScree::_set_stroke_support_path(const NodePath &p_support) {
	ERR_FAIL_COND(p_support.is_absolute() || p_support.get_subname_count() != 0);
	stroke_support = p_support;
	stroke_support_dirty = true;
	_queue_rebuild();
}

NodePath CliffScree::get_stroke_support() const {
	return stroke_support;
}

void CliffScree::_set_stroke_contacts(const Dictionary &p_contacts) {
	const PackedVector3Array positions = p_contacts.get("positions", PackedVector3Array());
	ERR_FAIL_COND(positions.size() > CLIFF_MAX_ROCKS);
	for (const Vector3 &position : positions) {
		ERR_FAIL_COND(!position.is_finite());
	}
	stroke_contacts = p_contacts.duplicate(true);
	stroke_support_dirty = true;
	_queue_rebuild();
}

Dictionary CliffScree::get_stroke_contacts() const {
	return stroke_contacts.duplicate(true);
}

void CliffScree::set_cliff_material(const Ref<Material> &p_material) {
	if (p_material.is_valid()) {
		set_material_override(p_material);
	} else {
		const Ref<WeatherMaterial3D> stock = MountainGenerator::load_default_material();
		Ref<WeatherMaterial3D> rock = stock->duplicate();
		rock->set_local_to_scene(true);
		rock->set_name(TTR("Cliff Bedrock"));
		rock->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		rock->set_authored_snow_projection(Ref<SnowProjection>());
		if (rock->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)) {
			rock->set_uv1_scale(Vector3(1, 1, 1) * (STOCK_ROCK_TEXEL_DENSITY / material_texel_span(*rock.ptr())));
		}
		set_material_override(rock);
	}
	notify_property_list_changed();
}

Ref<Material> CliffScree::get_cliff_material() const {
	return get_material_override();
}

Ref<Material> CliffScree::get_effective_cliff_material(int p_surface) const {
	const Ref<Mesh> current_mesh = get_mesh();
	if (cliff_apron_material.is_valid() && current_mesh.is_valid() &&
			p_surface == int(current_mesh->get_meta(SNAME("cliff_apron_surface"), -1))) {
		return cliff_apron_material;
	}
	return cliff_face_material.is_valid() ? cliff_face_material : get_cliff_material();
}

bool CliffScree::has_cliff_surface_overrides() const {
	const Ref<Mesh> current_mesh = get_mesh();
	return current_mesh.is_valid() && (cliff_face_material.is_valid() ||
			(cliff_apron_material.is_valid() && int(current_mesh->get_meta(SNAME("cliff_apron_surface"), -1)) >= 0));
}

void CliffScree::_update_material_override() {
	const Ref<Material> source = get_cliff_material();
	const Ref<Material> previous_source = observed_cliff_material;
	if (observed_cliff_material != source) {
		const Callable changed = callable_mp(this, &CliffScree::_refresh_cliff_materials);
		if (observed_cliff_material.is_valid()) {
			observed_cliff_material->disconnect_changed(changed);
		}
		observed_cliff_material = source;
		if (observed_cliff_material.is_valid()) {
			observed_cliff_material->connect_changed(changed);
		}
	}
	_refresh_cliff_materials();
}

void CliffScree::_refresh_cliff_materials() {
	const Ref<Material> source = get_cliff_material();
	const Ref<WeatherMaterial3D> weather = source;
	const Ref<BaseMaterial3D> standard = source;
	Ref<Material> next_face;
	Ref<Material> next_apron;
	if (weather.is_valid()) {
		const Ref<SnowProjection> projection = weather->get_authored_snow_projection();
		Ref<SnowProjection> rendering_projection;
		if (projection.is_valid()) {
			const Ref<WeatherMaterial3D> stock = MountainGenerator::load_default_material();
			const Ref<SnowProjection> stock_snow = stock->get_authored_snow_projection();
			if (stock_snow.is_valid() && (projection->get_albedo_texture().is_null() ||
					projection->get_normal_texture().is_null() || projection->get_detail_normal_texture().is_null())) {
				rendering_projection = projection->duplicate();
				if (projection->get_albedo_texture().is_null()) {
					rendering_projection->set_albedo_texture(stock_snow->get_albedo_texture());
				}
				if (projection->get_normal_texture().is_null()) {
					rendering_projection->set_normal_texture(stock_snow->get_normal_texture());
				}
				if (projection->get_detail_normal_texture().is_null()) {
					rendering_projection->set_detail_normal_texture(stock_snow->get_detail_normal_texture());
				}
			}
			Ref<WeatherMaterial3D> face = weather->duplicate();
			if (rendering_projection.is_valid()) {
				face->set_authored_snow_projection(rendering_projection);
			}
			face->set_meta(SNAME("_crimson_cliff_snow"), true);
			next_face = face;
		}
	}
	if (standard.is_valid() && (standard->get_transparency() == BaseMaterial3D::TRANSPARENCY_DISABLED ||
			standard->get_transparency() == BaseMaterial3D::TRANSPARENCY_ALPHA_HASH)) {
		const Ref<BaseMaterial3D> face = next_face.is_valid() ? next_face : source;
		Ref<BaseMaterial3D> apron = face->duplicate();
		apron->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
		if (standard->get_transparency() == BaseMaterial3D::TRANSPARENCY_DISABLED) {
			apron->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA_HASH);
		}
		next_apron = apron;
	}
	// Keep the previous variants alive through the renderer override update.
	SWAP(cliff_face_material, next_face);
	SWAP(cliff_apron_material, next_apron);
	_apply_cliff_materials();
}

void CliffScree::_apply_cliff_materials() {
	const Ref<Mesh> current_mesh = get_mesh();
	if (current_mesh.is_null()) {
		GeometryInstance3D::_update_material_override();
		return;
	}
	const bool use_surface_materials = has_cliff_surface_overrides();
	RenderingServer *server = RenderingServer::get_singleton();
	if (use_surface_materials) {
		// Keep the Inspector resource authoritative. Generated variants are specific to the apron and cliff.
		server->instance_geometry_set_material_override(get_instance(), RID());
	} else {
		GeometryInstance3D::_update_material_override();
	}
	for (int surface = 0; surface < current_mesh->get_surface_count(); ++surface) {
		const Ref<Material> material = use_surface_materials ? get_effective_cliff_material(surface) : get_surface_override_material(surface);
		server->instance_set_surface_override_material(get_instance(), surface, material.is_valid() ? material->get_rid() : RID());
	}
}

CliffScree::~CliffScree() {
	if (cliff_face_material.is_valid() || cliff_apron_material.is_valid()) {
		// Detach the rendering instance before its per-surface material variants are released.
		set_base(RID());
	}
}

void CliffScree::_queue_rebuild() {
	if (is_inside_tree()) {
		set_process_internal(true);
	}
}

void CliffScree::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE:
			if (!stroke_support.is_empty() && Engine::get_singleton()->is_editor_hint()) {
				// Linked draws can sample nearby meshes only after the scene is in the editor.
				_queue_rebuild();
				break;
			}
			[[fallthrough]];
		case NOTIFICATION_INTERNAL_PROCESS:
			refresh_mesh();
			break;
		case NOTIFICATION_READY:
			if (!stroke_support.is_empty() && stroke_contacts.is_empty()) {
				stroke_support_dirty = true;
				_queue_rebuild();
			}
			break;
		case NOTIFICATION_EDITOR_PRE_SAVE:
			cliff_collision_tree_locked = true;
			refresh_mesh();
			_refresh_cliff_collision(true);
			cliff_collision_tree_locked = false;
			set_process_internal(true);
			break;
		case NOTIFICATION_EXIT_TREE:
			set_process_internal(false);
			break;
	}
}

void CliffScree::refresh_mesh() {
	set_process_internal(false);
	if (get_cliff_material().is_null()) {
		set_cliff_material(Ref<Material>());
	}
	const StringName recipe_key = SNAME("cliff_recipe");
	const StringName version_key = SNAME("cliff_mesh_version");
	const StringName scatter_version_key = SNAME("cliff_scatter_version");
	Dictionary recipe;
	recipe["preset"] = preset;
	recipe["seed"] = seed;
	recipe["points"] = points;
	recipe["grades"] = grades;
	recipe["outer_grades"] = outer_grades;
	for (const CliffControl &control : CLIFF_CONTROLS) {
		recipe[control.name] = shape_overrides.get(control.name, control.value(control.defaults[preset]));
	}
	const Ref<Mesh> existing = get_mesh();
	if (!stroke_support_dirty && existing.is_valid() && int(existing->get_meta(version_key, 0)) == CLIFF_MESH_VERSION &&
			int(existing->get_meta(scatter_version_key, 0)) == CLIFF_SCATTER_VERSION &&
			existing->get_meta(recipe_key, Dictionary()) == recipe) {
		_apply_cliff_materials();
		_refresh_cliff_collision();
		return;
	}
	stroke_support_dirty = false;
	const real_t extent = cliff_section_extent(preset, recipe["ledge_depth"], recipe["apron_width"]);
	const Vector<CliffStation> stations = make_cliff_stations(points, grades, outer_grades, recipe["downhill_side"], extent);
	if (stations.size() < 2) {
		stroke_contacts.clear();
		_set_mesh(Ref<Mesh>(), false);
		_refresh_cliff_collision();
		return;
	}
	Node3D *source = nullptr;
	Transform3D placement;
	// Saved contacts are authoritative for the same recipe. On scene entry, the
	// neighboring mesh instances used for support may not be in the renderer yet.
	const bool matches_recipe = stroke_contacts.has("positions") && stroke_contacts.get("recipe", Dictionary()) == recipe;
	const int contact_version = stroke_contacts.get("scatter_version", 0);
	const bool has_saved_contacts = matches_recipe && contact_version == CLIFF_SCATTER_VERSION;
	if (!has_saved_contacts && is_inside_tree() && !stroke_support.is_empty() && Engine::get_singleton()->is_editor_hint()) {
		Node3D *candidate = Object::cast_to<Node3D>(get_node_or_null(stroke_support));
		if (candidate && candidate != this && !is_ancestor_of(candidate) && candidate->is_visible_in_tree() &&
				(Object::cast_to<MeshInstance3D>(candidate) || Object::cast_to<Terrain>(candidate))) {
			const Transform3D global = get_global_transform();
			if (global.is_finite() && !Math::is_zero_approx(global.basis.determinant())) {
				source = candidate;
				placement = global;
			}
		}
	}
	// A standalone scene has no source to sample again. Filter older contacts
	// against the new apron without moving the surviving stones off their seats.
	const bool filter_old_contacts = !source && matches_recipe && contact_version == 0;
	const PackedVector3Array saved = has_saved_contacts || filter_old_contacts ? PackedVector3Array(stroke_contacts["positions"]) : PackedVector3Array();
	PackedVector3Array sampled;
	Ref<ArrayMesh> generated = build_cliff_mesh(stations, recipe, false, source, placement, saved, source || filter_old_contacts ? &sampled : nullptr, this, filter_old_contacts);
	if (source || filter_old_contacts) {
		stroke_contacts["recipe"] = recipe;
		stroke_contacts["positions"] = sampled;
		stroke_contacts["scatter_version"] = CLIFF_SCATTER_VERSION;
	}
	if (generated->get_surface_count() > 0) {
		generated->set_meta(recipe_key, recipe);
		generated->set_meta(version_key, CLIFF_MESH_VERSION);
		generated->set_meta(scatter_version_key, CLIFF_SCATTER_VERSION);
		_set_mesh(generated, false);
	} else {
		_set_mesh(Ref<Mesh>(), false);
	}
	_apply_cliff_materials();
	_refresh_cliff_collision();
}

void CliffScree::_set_shape_overrides(const Dictionary &p_overrides) {
	shape_overrides.clear();
	for (const CliffControl &control : CLIFF_CONTROLS) {
		if (p_overrides.has(control.name)) {
			const double value = p_overrides[control.name];
			if (Math::is_finite(value)) {
				shape_overrides[control.name] = control.value(value);
			}
		}
	}
	_queue_rebuild();
}

Dictionary CliffScree::_get_shape_overrides() const {
	return shape_overrides.duplicate();
}

bool CliffScree::_set(const StringName &p_name, const Variant &p_value) {
	const CliffControl *control = find_cliff_control(p_name);
	if (!control) {
		return false;
	}
	const double number = p_value;
	if (!Math::is_finite(number)) {
		return false;
	}
	const Variant value = control->value(number);
	if (value == control->value(control->defaults[preset])) {
		shape_overrides.erase(control->name);
	} else {
		shape_overrides[control->name] = value;
	}
	_queue_rebuild();
	return true;
}

bool CliffScree::_get(const StringName &p_name, Variant &r_value) const {
	const CliffControl *control = find_cliff_control(p_name);
	if (!control) {
		return false;
	}
	r_value = shape_overrides.get(control->name, control->value(control->defaults[preset]));
	return true;
}

void CliffScree::_get_property_list(List<PropertyInfo> *p_list) const {
	if (Object::cast_to<SnowDrift>(this)) {
		return;
	}
	for (const CliffControl &control : CLIFF_CONTROLS) {
		const StringName name(control.name);
		if (name == SNAME("height")) {
			p_list->push_back(PropertyInfo(Variant::NIL, TTR("Shape"), PROPERTY_HINT_NONE, "", PROPERTY_USAGE_GROUP));
		} else if (name == SNAME("apron_width")) {
			p_list->push_back(PropertyInfo(Variant::NIL, TTR("Scree"), PROPERTY_HINT_NONE, "", PROPERTY_USAGE_GROUP));
		}
		p_list->push_back(PropertyInfo(control.integer ? Variant::INT : Variant::FLOAT, name,
				name == SNAME("downhill_side") ? PROPERTY_HINT_ENUM : PROPERTY_HINT_RANGE, control.hint, PROPERTY_USAGE_EDITOR));
	}
}

void CliffScree::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == SNAME("mesh") || p_property.name == SNAME("material_override") ||
			String(p_property.name).begins_with("surface_material_override/")) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

bool CliffScree::_property_can_revert(const StringName &p_name) const {
	return find_cliff_control(p_name) != nullptr;
}

bool CliffScree::_property_get_revert(const StringName &p_name, Variant &r_value) const {
	const CliffControl *control = find_cliff_control(p_name);
	if (!control) {
		return false;
	}
	r_value = control->value(control->defaults[preset]);
	return true;
}

Error CliffScree::save_cliff_scene(const String &p_path) {
	if ((!p_path.begins_with("res://") && !p_path.begins_with("user://")) || p_path.simplify_path() != p_path || p_path.get_extension().to_lower() != "tscn") {
		return ERR_INVALID_PARAMETER;
	}
	refresh_mesh();
	if (get_mesh().is_null()) {
		return ERR_UNCONFIGURED;
	}
	_refresh_cliff_collision(true);
	CliffScree *asset = Object::cast_to<CliffScree>(duplicate(0));
	ERR_FAIL_NULL_V(asset, ERR_CANT_CREATE);
	asset->set_scene_file_path(String());
	asset->set_position(Vector3());
	// The reusable scene stores the sampled contacts in its own coordinate space.
	asset->stroke_support = NodePath();
	// Center strokes authored through scripts as well as those drawn from the viewport.
	if (!points[0].is_zero_approx()) {
		PackedVector3Array local_points = points;
		Vector3 *translated = local_points.ptrw();
		for (int i = 0; i < local_points.size(); ++i) {
			translated[i] -= points[0];
		}
		Dictionary contact_recipe = asset->stroke_contacts.get("recipe", Dictionary());
		if (!contact_recipe.is_empty() && contact_recipe == get_mesh()->get_meta(SNAME("cliff_recipe"), Dictionary())) {
			PackedVector3Array contacts = asset->stroke_contacts["positions"];
			Vector3 *positions = contacts.ptrw();
			for (int i = 0; i < contacts.size(); ++i) {
				if (positions[i].y != CLIFF_SKIPPED_ROCK) {
					positions[i] -= points[0];
				}
			}
			contact_recipe["points"] = local_points;
			asset->stroke_contacts["recipe"] = contact_recipe;
			asset->stroke_contacts["positions"] = contacts;
		}
		asset->set_stroke(local_points, grades, outer_grades);
	}
	asset->_refresh_cliff_collision(true);
	while (asset->get_child_count() > 0) {
		memdelete(asset->get_child(0));
	}
	Ref<PackedScene> scene;
	scene.instantiate();
	const Error packed = scene->pack(asset);
	memdelete(asset);
	return packed == OK ? ResourceSaver::save(scene, p_path) : packed;
}

#ifndef PHYSICS_3D_DISABLED

namespace {

Ref<ConcavePolygonShape3D> make_cliff_collision(const Dictionary &p_recipe) {
	const int preset = p_recipe["preset"];
	const real_t extent = cliff_section_extent(preset, p_recipe["ledge_depth"], p_recipe["apron_width"]);
	const Vector<CliffStation> stations = make_cliff_stations(p_recipe["points"], p_recipe["grades"],
			p_recipe["outer_grades"], p_recipe["downhill_side"], extent);
	if (stations.size() < 2) {
		return Ref<ConcavePolygonShape3D>();
	}

	// Retain the authored contour and exposed profile without tessellating its small
	// facets or creating separate colliders for decorative scree stones.
	constexpr int max_collision_segments = 36;
	const real_t length = stations[stations.size() - 1].distance;
	const int requested_segments = int(CLAMP(Math::ceil(length / real_t(1.5)), real_t(1), real_t(max_collision_segments)));
	const int segments = MIN(stations.size() - 1, requested_segments);
	Vector<CliffStation> coarse_stations;
	coarse_stations.resize(segments + 1);
	CliffStation *coarse = coarse_stations.ptrw();
	for (int i = 0; i <= segments; ++i) {
		coarse[i] = stations[(i * (stations.size() - 1) + segments / 2) / segments];
	}
	const Ref<ArrayMesh> proxy = build_cliff_mesh(coarse_stations, p_recipe, true);
	if (proxy.is_null()) {
		return Ref<ConcavePolygonShape3D>();
	}

	PackedVector3Array faces;
	for (int surface = 0; surface < proxy->get_surface_count(); ++surface) {
		const Array arrays = proxy->surface_get_arrays(surface);
		const PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
		const PackedInt32Array indices = arrays[Mesh::ARRAY_INDEX];
		const int start = faces.size();
		faces.resize(start + indices.size());
		Vector3 *triangle_vertices = faces.ptrw() + start;
		const Vector3 *indexed_vertices = vertices.ptr();
		for (int index = 0; index < indices.size(); ++index) {
			triangle_vertices[index] = indexed_vertices[indices[index]];
		}
	}
	if (faces.is_empty()) {
		return Ref<ConcavePolygonShape3D>();
	}
	Ref<ConcavePolygonShape3D> shape;
	shape.instantiate();
	shape->set_faces(faces);
	return shape;
}

} // namespace

void CliffScree::set_generate_collision(bool p_enabled) {
	if (generate_collision == p_enabled) {
		return;
	}
	generate_collision = p_enabled;
	if (is_inside_tree()) {
		// Physics callbacks can toggle this property. Update the body outside their step.
		callable_mp(this, &CliffScree::refresh_mesh).call_deferred();
	}
}

bool CliffScree::get_generate_collision() const {
	return generate_collision;
}

void CliffScree::_set_cliff_collision_shape(const Ref<Shape3D> &p_shape) {
	const Ref<ConcavePolygonShape3D> proxy = p_shape;
	cliff_collision_shape = proxy;
}

Ref<Shape3D> CliffScree::_get_cliff_collision_shape() const {
	return generate_collision ? cliff_collision_shape : Ref<Shape3D>();
}

void CliffScree::_set_cliff_collision_recipe(const Dictionary &p_recipe) {
	cliff_collision_recipe = p_recipe.duplicate(true);
}

Dictionary CliffScree::_get_cliff_collision_recipe() const {
	return generate_collision ? cliff_collision_recipe.duplicate(true) : Dictionary();
}

#endif // PHYSICS_3D_DISABLED

void CliffScree::_bind_cliff_collision() {
#ifndef PHYSICS_3D_DISABLED
	ClassDB::bind_method(D_METHOD("set_generate_collision", "enabled"), &CliffScree::set_generate_collision);
	ClassDB::bind_method(D_METHOD("get_generate_collision"), &CliffScree::get_generate_collision);
	ClassDB::bind_method(D_METHOD("_set_cliff_collision_shape", "shape"), &CliffScree::_set_cliff_collision_shape);
	ClassDB::bind_method(D_METHOD("_get_cliff_collision_shape"), &CliffScree::_get_cliff_collision_shape);
	ClassDB::bind_method(D_METHOD("_set_cliff_collision_recipe", "recipe"), &CliffScree::_set_cliff_collision_recipe);
	ClassDB::bind_method(D_METHOD("_get_cliff_collision_recipe"), &CliffScree::_get_cliff_collision_recipe);

	ADD_GROUP("Collision", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "generate_collision"), "set_generate_collision", "get_generate_collision");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cliff_collision_shape", PROPERTY_HINT_RESOURCE_TYPE, "ConcavePolygonShape3D", PROPERTY_USAGE_STORAGE), "_set_cliff_collision_shape", "_get_cliff_collision_shape");
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "cliff_collision_recipe", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_cliff_collision_recipe", "_get_cliff_collision_recipe");
#endif
}

void CliffScree::_refresh_cliff_collision(bool p_immediate) {
#ifndef PHYSICS_3D_DISABLED
	// Editor scene save can bake resources while child add/remove is blocked.
	if (cliff_collision_tree_locked && !p_immediate) {
		return;
	}
	const Ref<Mesh> render_mesh = get_mesh();
	StaticBody3D *body = ObjectDB::get_instance<StaticBody3D>(collision_body_id);
	if (!generate_collision || render_mesh.is_null()) {
		pending_collision_mesh_id = ObjectID();
		collision_rebuild_at = 0;
		if (body && !cliff_collision_tree_locked) {
			memdelete(body);
			collision_body_id = ObjectID();
		}
		if (render_mesh.is_null()) {
			cliff_collision_shape.unref();
			cliff_collision_recipe.clear();
		}
		return;
	}

	const int mesh_version = render_mesh->get_meta(SNAME("cliff_mesh_version"), 0);
	const Dictionary recipe = render_mesh->get_meta(SNAME("cliff_recipe"), Dictionary());
	const bool baked = cliff_collision_shape.is_valid() && cliff_collision_recipe.get("recipe", Dictionary()) == recipe &&
			int(cliff_collision_recipe.get("mesh_version", 0)) == mesh_version;
	if (!baked) {
		if (!p_immediate && is_inside_tree() && Engine::get_singleton()->is_editor_hint()) {
			const ObjectID mesh_id = render_mesh->get_instance_id();
			const uint64_t now = Time::get_singleton()->get_ticks_msec();
			if (pending_collision_mesh_id != mesh_id) {
				pending_collision_mesh_id = mesh_id;
				collision_rebuild_at = now + 160;
			}
			if (now < collision_rebuild_at) {
				set_process_internal(true);
				return;
			}
		}
		cliff_collision_shape = make_cliff_collision(recipe);
		cliff_collision_recipe["recipe"] = recipe;
		cliff_collision_recipe["mesh_version"] = mesh_version;
	}
	pending_collision_mesh_id = ObjectID();
	collision_rebuild_at = 0;
	if (!is_inside_tree() || cliff_collision_tree_locked) {
		return;
	}
	if (cliff_collision_shape.is_null()) {
		if (body) {
			memdelete(body);
			collision_body_id = ObjectID();
		}
		return;
	}
	if (!body) {
		body = memnew(StaticBody3D);
		body->set_name(SNAME("CliffCollision"));
		body->set_ray_pickable(false);
		collision_body_id = body->get_instance_id();
		collision_shape_owner = body->create_shape_owner(body);
		body->shape_owner_add_shape(collision_shape_owner, cliff_collision_shape);
		add_child(body, false, Node::INTERNAL_MODE_BACK);
	} else if (body->shape_owner_get_shape_count(collision_shape_owner) != 1 ||
			body->shape_owner_get_shape(collision_shape_owner, 0) != cliff_collision_shape) {
		body->shape_owner_clear_shapes(collision_shape_owner);
		body->shape_owner_add_shape(collision_shape_owner, cliff_collision_shape);
	}
#endif
}
