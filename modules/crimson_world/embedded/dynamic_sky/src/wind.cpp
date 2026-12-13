#include "wind.hpp"

#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <cmath>
#include <cstdint>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double DIRECTION_TARGET_SECONDS = 12.0;
constexpr int64_t DIRECTION_SEED = 98317;

double random_target(int64_t segment, int64_t seed) {
	uint32_t state = uint32_t(segment) + uint32_t(seed);
	state = state * 1664525u + 1013904223u;
	state ^= state >> 13;
	state = state * 1664525u + 1013904223u;
	state ^= state >> 16;
	return double(state) / 4294967295.0 * 2.0 - 1.0;
}

} // namespace

void SkyWindNative::_bind_methods() {
	ClassDB::bind_static_method("SkyWindNative", D_METHOD("phase_speed", "settings"), &SkyWindNative::phase_speed);
	ClassDB::bind_static_method("SkyWindNative", D_METHOD("sample_wind", "settings", "base_wind", "gustiness", "position", "phase", "rig", "direction_elapsed_seconds"),
			&SkyWindNative::sample_wind, DEFVAL(-1.0));
	ClassDB::bind_static_method("SkyWindNative", D_METHOD("sample_wind_and_gust", "settings", "base_wind", "gustiness", "position", "phase", "rig", "direction_elapsed_seconds"),
			&SkyWindNative::sample_wind_and_gust, DEFVAL(-1.0));
}

double SkyWindNative::phase_speed(const Ref<Resource> &settings) {
	return 1.0 / Math::max(double(settings->get("gust_period_seconds")), 0.1);
}

Vector3 SkyWindNative::sample_wind(const Ref<Resource> &settings, Vector2 base_wind, double gustiness,
		Vector3 position, double phase, Node3D *rig, double direction_elapsed_seconds) {
	const Vector4 sample = sample_wind_and_gust(settings, base_wind, gustiness, position, phase, rig, direction_elapsed_seconds);
	return Vector3(sample.x, sample.y, sample.z);
}

Vector4 SkyWindNative::sample_wind_and_gust(const Ref<Resource> &settings, Vector2 base_wind, double gustiness,
		Vector3 position, double phase, Node3D *rig, double direction_elapsed_seconds) {
	const double speed = base_wind.length();
	if (speed <= 0.00001) {
		return Vector4(0.0, 0.0, 0.0, 1.0);
	}
	Vector2 direction = resolve_direction(settings, base_wind / speed, rig);
	if (bool(settings->get("enable_direction_variation")) && double(settings->get("maximum_direction_variation")) > 0.0 &&
			double(settings->get("direction_variation_speed")) > 0.0) {
		const double elapsed = direction_elapsed_seconds >= 0.0 ? direction_elapsed_seconds : phase / phase_speed(settings);
		direction = direction.rotated(direction_variation_angle(settings, elapsed));
	}
	const double variation = Math::clamp(gustiness, 0.0, 1.0);
	if (!bool(settings->get("gusts_enabled")) || variation == 0.0) {
		const Vector2 steady_wind = direction * speed;
		return Vector4(steady_wind.x, 0.0, steady_wind.y, 1.0);
	}
	const Vector2 point(position.x, position.z);
	const double wavelength = settings->get("gust_wavelength_meters");
	const double front = point.dot(direction) / Math::max(wavelength, 4.0);
	const Vector2 lateral = direction.orthogonal();
	const double eddy = point.dot(lateral) * Math::TAU / Math::max(wavelength * 0.73, 4.0);
	const double coordinate = phase - front + std::sin(eddy * 0.47) * 0.15;
	const int64_t segment = int64_t(std::floor(coordinate));
	const double progress = coordinate - double(segment);
	const int64_t seed = settings->get("gust_seed");
	const double gust = Math::lerp(random_target(segment, seed), random_target(segment + 1, seed), progress);
	const double multiplier = Math::max(1.0 + variation * double(settings->get("gust_intensity")) * gust, 0.0);
	const double sideways = variation * double(settings->get("lateral_variation")) *
			Math::lerp(random_target(segment + 271, seed), random_target(segment + 272, seed), progress);
	const Vector2 velocity = (direction * multiplier + lateral * sideways) * speed;
	return Vector4(velocity.x, 0.0, velocity.y, multiplier);
}

double SkyWindNative::direction_variation_angle(const Ref<Resource> &settings, double elapsed_seconds) {
	const double time = Math::max(elapsed_seconds, 0.0) * double(settings->get("direction_variation_speed")) / DIRECTION_TARGET_SECONDS;
	const int64_t segment = int64_t(std::floor(time));
	const double first = segment == 0 ? 0.0 : random_target(segment, DIRECTION_SEED);
	const double last = random_target(segment + 1, DIRECTION_SEED);
	return Math::deg_to_rad(double(settings->get("maximum_direction_variation"))) *
			Math::lerp(first, last, Math::smoothstep(0.0, 1.0, time - double(segment)));
}

Vector2 SkyWindNative::resolve_direction(const Ref<Resource> &settings, Vector2 weather_direction, Node3D *rig) {
	const int64_t source_mode = settings->get("direction_source");
	if (source_mode == 1) {
		const double angle = Math::deg_to_rad(double(settings->get("direction_degrees")));
		return Vector2(std::sin(angle), -std::cos(angle));
	}
	if (source_mode == 2 && rig && rig->is_inside_tree()) {
		auto *source = Object::cast_to<Node3D>(rig->get_node_or_null(settings->get("direction_node")));
		if (source && source->is_inside_tree() && source->get_world_3d() == rig->get_world_3d()) {
			const Vector3 forward = -source->get_global_basis().get_column(2);
			const Vector2 horizontal(forward.x, forward.z);
			if (!horizontal.is_zero_approx()) {
				return horizontal.normalized();
			}
		}
	}
	return weather_direction;
}

} // namespace dynamic_sky
