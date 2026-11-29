#include "crimson_mountain_generator.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/templates/hash_map.h"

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

enum Shape { SPIRE, TWIN, RIDGE, MASSIF, HORN, ALPINE_RANGE, CIRQUE, GLACIAL_VALLEY, MESA };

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
};

struct Preset {
	const char *key;
	const char *label;
	Shape shape;
	Vector3 size;
	const PeakSeed *peaks;
	int peak_count;
	Settings defaults;
};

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

struct ScalarControl {
	const char *key;
	double Settings::*member;
	double minimum, maximum;
};

constexpr ScalarControl SCALARS[] = {
	{ "ruggedness", &Settings::ruggedness, 0.0, 1.0 },
	{ "sharpness", &Settings::sharpness, 0.0, 1.0 },
	{ "ridges", &Settings::ridges, 0.0, 1.0 },
	{ "erosion", &Settings::erosion, 0.0, 1.0 },
	{ "detail_scale", &Settings::detail_scale, 0.5, 3.0 },
	{ "spread", &Settings::spread, 0.45, 1.5 },
	{ "lean", &Settings::lean, -1.0, 1.0 },
	{ "erosion_scale", &Settings::erosion_scale, 0.5, 3.0 },
	{ "terraces", &Settings::terraces, 0.0, 1.0 },
	{ "rock_softness", &Settings::rock_softness, 0.0, 1.0 },
	{ "erosion_duration", &Settings::erosion_duration, 0.0, 1.0 },
	{ "deposition", &Settings::deposition, 0.0, 1.0 },
	{ "deposit_angle", &Settings::deposit_angle, 5.0, 50.0 },
	{ "base_level", &Settings::base_level, 0.0, 1.0 },
	{ "cliff_faces", &Settings::cliff_faces, 0.0, 1.0 },
	{ "rock_ledges", &Settings::rock_ledges, 0.0, 1.0 },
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

} // namespace

void CrimsonMountainGenerator::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_presets"), &CrimsonMountainGenerator::get_presets);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("generate", "options"), &CrimsonMountainGenerator::generate, DEFVAL(Dictionary()));
}

Dictionary CrimsonMountainGenerator::get_presets() {
	Dictionary presets;
	for (const Preset &preset : PRESETS) {
		Dictionary info;
		info["label"] = String(preset.label);
		info["size"] = preset.size;
		info["resolution"] = 128;
		info["seed"] = 1;
		info["peak_count"] = preset.defaults.peak_count;
		for (const ScalarControl &control : SCALARS) {
			info[control.key] = preset.defaults.*(control.member);
		}
		presets[preset.key] = info;
	}
	return presets;
}

Ref<ArrayMesh> CrimsonMountainGenerator::generate(const Dictionary &p_options) {
	const String preset_name = p_options.get("preset", "spire");
	const Preset *preset = &PRESETS[0];
	for (const Preset &choice : PRESETS) {
		if (preset_name == choice.key) {
			preset = &choice;
			break;
		}
	}
	const Variant size_option = p_options.get("size", preset->size);
	Vector3 size = preset->size;
	if (size_option.get_type() == Variant::VECTOR3) {
		const Vector3 requested = size_option;
		for (int axis = 0; axis < 3; ++axis) {
			if (std::isfinite(requested[axis]) && requested[axis] > 0.0) {
				size[axis] = clamp(requested[axis], real_t(0.05), real_t(20000.0));
			}
		}
	}
	const int resolution = int(std::round(read_real(p_options, "resolution", 128.0, MIN_RESOLUTION, MAX_RESOLUTION)));
	const Variant seed_option = p_options.get("seed", 1);
	const uint32_t seed = seed_option.get_type() == Variant::INT ? uint32_t(int64_t(seed_option)) : 1U;
	Settings settings = preset->defaults;
	settings.peak_count = int(std::round(read_real(p_options, "peak_count", settings.peak_count, 1.0, 9.0)));
	for (const ScalarControl &control : SCALARS) {
		double &setting = settings.*(control.member);
		setting = read_real(p_options, control.key, setting, control.minimum, control.maximum);
	}
	const TerrainGrid grid = build_grid(*preset, settings, size, resolution, seed);
	MountainSurface surface(grid);
	Ref<ArrayMesh> mesh = surface.build();
	mesh->set_name(String(preset->label));
	return mesh;
}
