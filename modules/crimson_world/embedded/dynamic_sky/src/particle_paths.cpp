#include "particle_paths.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr int DUST_PATH_COUNT = 512;
constexpr double DUST_PATHS_PER_SECOND = 1000.0;
constexpr double DUST_MAX_LIFETIME = 2.0;
constexpr double DUST_MAX_SPEED_SCALE = 2.0;
constexpr double DUST_CEILING_DISTANCE = 80.0;

Vector3 spawn_position(RandomNumberGenerator &random, Vector3 origin, Vector3 forward, double radius,
		double height, double radius_distribution, double forward_bias, bool use_rain_defaults, bool sample_narrow_first) {
	const Vector2 horizontal(forward.x, forward.z);
	const double horizontal_length = horizontal.length();
	Vector2 direction = horizontal_length >= 0.02 ? horizontal.normalized() :
			(use_rain_defaults ? Vector2(1, 0) : Vector2(0, -1));
	double wide;
	double narrow;
	if (sample_narrow_first) {
		narrow = random.randf_range(-0.2, 0.2);
		wide = random.randf_range(-0.5, 0.5);
	} else {
		wide = random.randf_range(-0.5, 0.5);
		narrow = random.randf_range(-0.2, 0.2);
	}
	const double random_bias = random.randf();
	const double bias = std::pow(use_rain_defaults ? Math::max(random_bias, 0.000001) : random_bias, forward_bias * horizontal_length);
	const double angle = Math::lerp(Math::lerp(narrow, wide, bias), wide, std::pow(std::abs(forward.y), 3.0));
	direction = direction.rotated(angle * Math::TAU);
	const double radial_weight = std::pow(random.randf(), radius_distribution);
	const double distance = radius * Math::lerp(0.1, 1.0, radial_weight) * std::sqrt(random.randf());
	const double altitude = height * (random.randf() - 0.25);
	return origin + Vector3(direction.x * distance, altitude, direction.y * distance);
}

Vector3 specific_velocity(RandomNumberGenerator &random, Vector3 general, double randomness, Vector2 speed_range) {
	const Vector3 scaled = general * random.randf_range(speed_range.x, speed_range.y);
	const double vertical = random.randf_range(-1.0, 1.0);
	const double angle = random.randf() * Math::TAU;
	const double horizontal = std::sqrt(Math::max(1.0 - vertical * vertical, 0.0));
	const Vector3 direction(std::cos(angle) * horizontal, vertical, std::sin(angle) * horizontal);
	return scaled.lerp(direction * scaled.length(), randomness);
}

Color pixel(Vector3 value, double alpha) {
	return Color(value.x, value.y, value.z, alpha);
}

} // namespace

SkyParticlePathBuffer::SkyParticlePathBuffer() {
	random.instantiate();
	query.instantiate();
}

void SkyParticlePathBuffer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_texture"), &SkyParticlePathBuffer::get_texture);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture", PROPERTY_HINT_RESOURCE_TYPE, "ImageTexture", PROPERTY_USAGE_NONE), "", "get_texture");
}

Ref<ImageTexture> SkyParticlePathBuffer::get_texture() const {
	return texture;
}

void SkyParticlePathBuffer::allocate(int count, int rows) {
	image = Image::create_empty(count, rows, false, Image::FORMAT_RGBAF);
	texture = ImageTexture::create_from_image(image);
	random->randomize();
	next_path = 0;
	request_budget = 0.0;
}

void SkyParticlePathBuffer::clear_paths() {
	if (image.is_valid()) {
		image->fill(Color(0, 0, 0, 0));
		texture->update(image);
	}
	next_path = 0;
	request_budget = 0.0;
}

void SkyRainContactCache::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "settings"), &SkyRainContactCache::configure);
	ClassDB::bind_method(D_METHOD("clear"), &SkyRainContactCache::clear);
	ClassDB::bind_method(D_METHOD("update", "delta", "world", "view", "wind"), &SkyRainContactCache::update);
}

void SkyRainContactCache::configure(const Ref<Resource> &next_settings) {
	if (next_settings.is_null()) {
		return;
	}
	const int count = Math::clamp(int(next_settings->get("splash_cached_paths")), 64, 16384);
	const uint32_t mask = next_settings->get("splash_collision_mask");
	const double next_wind_scale = next_settings->get("wind_velocity_scale");
	const double next_randomness = next_settings->get("velocity_randomization");
	const bool changed = query->get_collision_mask() != mask || wind_velocity_scale != next_wind_scale ||
			velocity_randomization != next_randomness;
	const bool same_resource = settings == next_settings;
	settings = next_settings;
	wind_velocity_scale = next_wind_scale;
	velocity_randomization = next_randomness;
	query->set_collision_mask(mask);
	if (same_resource && image.is_valid() && image->get_width() == count) {
		if (changed) {
			clear();
		}
		return;
	}
	allocate(count, 2);
	have_previous_view = false;
}

void SkyRainContactCache::clear() {
	clear_paths();
	have_previous_view = false;
}

void SkyRainContactCache::update(double delta, const Ref<World3D> &world, const Transform3D &view, Vector2 wind) {
	if (settings.is_null() || world.is_null() || delta <= 0.0) {
		return;
	}
	auto *space = world->get_direct_space_state();
	if (!space) {
		return;
	}
	const Vector3 forward = -view.basis.get_column(2).normalized();
	const Vector3 translation = view.origin - previous_position;
	Vector3 velocity;
	Vector3 angular_motion;
	if (have_previous_view) {
		if (translation.length_squared() > 16.0 || forward.dot(previous_forward) < 0.70) {
			clear();
		} else {
			const double elapsed = Math::max(delta, 0.000001);
			velocity = translation / elapsed;
			angular_motion = (forward - previous_forward) / elapsed;
		}
	}
	have_previous_view = true;
	previous_position = view.origin;
	previous_forward = forward;
	const double replacement = Math::min(1.0 + Math::min(double(velocity.length()), 20.0) / 5.55 +
			Math::min(angular_motion.length() / 3.0, 3.0), 3.0);
	const int count = image->get_width();
	request_budget += Math::max(double(settings->get("splash_paths_per_second")), 1.0) * replacement * delta;
	const double whole_requests = std::floor(request_budget);
	request_budget -= whole_requests;
	const int requested = int(Math::min(whole_requests, double(count)));
	if (requested == 0) {
		return;
	}
	const double wind_strength = Math::clamp((wind.length() - 4.0) / 7.7047, 0.0, 1.0);
	const double strong_wind = std::pow(Math::clamp((wind_strength - 0.2) / 0.8, 0.0, 1.0), 2.5);
	const Vector2 horizontal = wind.normalized() * (9.0 * strong_wind) * wind_velocity_scale;
	const Vector3 general(horizontal.x, -7.5, horizontal.y);
	const double randomness = Math::lerp(0.01, Math::lerp(0.01, 0.228, wind_strength), velocity_randomization);
	const Ref<Resource> near_layer = settings->get("near_layer");
	const Vector2 fall_speeds = near_layer.is_valid() ? Vector2(near_layer->get("fall_speed_range")) : Vector2(4.875, 9.0);
	const Vector3 lead = (velocity * Vector3(0.2, 0.4, 0.2)).clamp(Vector3(-50, -50, -50), Vector3(50, 50, 50));
	const Vector3 origin = view.origin + forward * Math::max(double(settings->get("fall_volume_forward_offset")), 0.0) +
			lead - general * Vector3(0.3, 0.0, 0.3);
	const double upstream = Math::max(double(settings->get("splash_ceiling_check")), 0.0);
	const double lifetime = Math::max(double(settings->get("fall_volume_lifetime")), 0.05);
	const double facing_normal = Math::clamp(double(settings->get("splash_minimum_facing_normal")), 0.0, 1.0);
	const Vector3 incoming = -general.normalized();
	const double radius = Math::max(double(settings->get("fall_volume_radius")), 0.1);
	const double height = Math::max(double(settings->get("fall_volume_height")), 0.1);
	const double distribution = Math::max(double(settings->get("fall_volume_radial_distribution")), 0.1);
	const double forward_bias = Math::max(double(settings->get("fall_volume_forward_bias")), 0.0);
	for (int index = 0; index < requested; ++index) {
		const Vector3 start = spawn_position(*random.ptr(), origin, forward, radius, height, distribution, forward_bias, true, false);
		Vector3 path_velocity = specific_velocity(*random.ptr(), general, randomness, fall_speeds / 7.5);
		path_velocity.y = Math::min(path_velocity.y, real_t(-0.1));
		const Vector3 from = start - path_velocity.normalized() * upstream;
		query->set_from(from);
		query->set_to(start + path_velocity * lifetime);
		const Dictionary hit = space->intersect_ray(query);
		const Vector3 position = hit.get(StringName("position"), Vector3());
		const Vector3 normal = hit.get(StringName("normal"), Vector3());
		const bool valid = !hit.is_empty() && from.distance_to(position) > upstream && normal.dot(incoming) > facing_normal;
		image->set_pixel(next_path, 0, pixel(position, valid ? 1.0 : 0.0));
		image->set_pixel(next_path, 1, pixel(normal, 0.0));
		next_path = (next_path + 1) % count;
	}
	texture->update(image);
}

void SkySnowPathCache::_bind_methods() {
	ClassDB::bind_method(D_METHOD("initialize", "settings"), &SkySnowPathCache::initialize);
	ClassDB::bind_method(D_METHOD("update", "delta", "world", "origin", "forward", "general_velocity", "randomness",
			"collision_enabled", "motion_multiplier", "contact_enabled"), &SkySnowPathCache::update, DEFVAL(1.0), DEFVAL(true));
}

void SkySnowPathCache::initialize(const Ref<Resource> &next_settings) {
	if (next_settings.is_null()) {
		return;
	}
	settings = next_settings;
	const int count = Math::max(int(settings->get("cached_path_count")), 1);
	allocate(count, 3);
	pending.clear();
}

void SkySnowPathCache::update(double delta, const Ref<World3D> &world, Vector3 origin, Vector3 forward, Vector3 general_velocity,
		double randomness, bool collision_enabled, double motion_multiplier, bool contact_enabled) {
	if (settings.is_null() || delta <= 0.0) {
		return;
	}
	// Source asynchronous queries publish the preceding batch before filling the queue again.
	if (!pending.empty()) {
		for (const Path &path : pending) {
			image->set_pixel(path.index, 0, pixel(path.start, path.lifetime));
			image->set_pixel(path.index, 1, pixel(path.end, path.valid ? 1.0 : 0.0));
			image->set_pixel(path.index, 2, pixel(path.normal, path.contact ? 1.0 : 0.0));
		}
		texture->update(image);
		pending.clear();
	}
	request_budget += double(settings->get("cached_paths_per_second")) * Math::clamp(motion_multiplier, 1.0, 3.0) * delta;
	const int count = image->get_width();
	const int requested = int(Math::clamp(std::floor(request_budget), 0.0, double(count)));
	request_budget -= requested;
	PhysicsDirectSpaceState3D *space = collision_enabled && world.is_valid() ? world->get_direct_space_state() : nullptr;
	query->set_collision_mask(settings->get("collision_mask"));
	const double radius = settings->get("spawn_radius_meters");
	const double height = settings->get("spawn_height_meters");
	const double distribution = settings->get("spawn_distribution");
	const double forward_bias = settings->get("forward_bias");
	const double ceiling = settings->get("ceiling_check_meters");
	const double lifetime = settings->get("maximum_lifetime_seconds");
	const double variation = Math::clamp(randomness, 0.0, 1.0);
	for (int index = 0; index < requested; ++index) {
		const Vector3 start = spawn_position(*random.ptr(), origin, forward, radius, height, distribution, forward_bias, false, false);
		const Vector3 velocity = specific_velocity(*random.ptr(), general_velocity, variation, Vector2(0.65, 1.2));
		const double speed = Math::max(double(velocity.length()), 0.000001);
		const Vector3 from = start - velocity / speed * ceiling;
		const Vector3 to = start + velocity * lifetime;
		Dictionary hit;
		if (space) {
			query->set_from(from);
			query->set_to(to);
			hit = space->intersect_ray(query);
		}
		const Vector3 end = hit.get(StringName("position"), to);
		const bool valid = hit.is_empty() || from.distance_to(end) > ceiling;
		bool contact = contact_enabled && valid && !hit.is_empty();
		if (contact && ceiling > 0.02) {
			// Wind can carry flakes under an eave. Deposit on exposed surfaces only.
			query->set_from(end + Vector3(0.0, 0.02, 0.0));
			query->set_to(end + Vector3(0.0, ceiling, 0.0));
			contact = space->intersect_ray(query).is_empty();
		}
		pending.push_back({ next_path, start, end, hit.get(StringName("normal"), Vector3()), start.distance_to(end) / speed, valid, contact });
		next_path = (next_path + 1) % count;
	}
}

SkyDustPathCache::SkyDustPathCache() {
	allocate(DUST_PATH_COUNT, 2);
}

void SkyDustPathCache::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_path_count"), &SkyDustPathCache::get_path_count);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "path_count", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_path_count");
	ClassDB::bind_method(D_METHOD("reset"), &SkyDustPathCache::reset);
	ClassDB::bind_method(D_METHOD("update", "delta", "space", "origin", "forward", "general_velocity", "randomness",
			"collision_mask", "excluded"), &SkyDustPathCache::update);
}

int SkyDustPathCache::get_path_count() const {
	return path_count;
}

void SkyDustPathCache::reset() {
	path_count = 0;
	clear_paths();
}

void SkyDustPathCache::update(double delta, PhysicsDirectSpaceState3D *space, Vector3 origin, Vector3 forward,
		Vector3 general_velocity, double randomness, uint32_t collision_mask, const TypedArray<RID> &excluded) {
	if (delta <= 0.0) {
		return;
	}
	request_budget += DUST_PATHS_PER_SECOND * delta;
	const int requested = int(Math::min(std::floor(request_budget), double(DUST_PATH_COUNT)));
	request_budget = Math::min(request_budget - requested, 1.0);
	if (requested == 0) {
		return;
	}
	query->set_collision_mask(collision_mask);
	query->set_exclude(excluded);
	for (int index = 0; index < requested; ++index) {
		const Vector3 start = spawn_position(*random.ptr(), origin, forward, 20.0, 6.0, 1.0, 0.9, false, true);
		const Vector3 velocity = specific_velocity(*random.ptr(), general_velocity, randomness, Vector2(0.8, 1.4));
		double lifetime = DUST_MAX_LIFETIME * DUST_MAX_SPEED_SCALE;
		Vector3 end = start + velocity * lifetime;
		bool valid = true;
		if (collision_mask != 0 && space && velocity.length_squared() > 0.000001) {
			query->set_from(start - velocity.normalized() * DUST_CEILING_DISTANCE);
			query->set_to(end);
			const Dictionary hit = space->intersect_ray(query);
			if (!hit.is_empty()) {
				end = hit[StringName("position")];
				valid = (end - start).dot(velocity) > 0.0;
				lifetime = start.distance_to(end) / velocity.length();
			}
		}
		image->set_pixel(next_path, 0, pixel(start, lifetime));
		image->set_pixel(next_path, 1, pixel(end, valid ? 1.0 : 0.0));
		next_path = (next_path + 1) % DUST_PATH_COUNT;
	}
	path_count = Math::min(path_count + requested, DUST_PATH_COUNT);
	texture->update(image);
}

void register_particle_path_types() {
	ClassDB::register_abstract_class<SkyParticlePathBuffer>();
	ClassDB::register_class<SkyRainContactCache>();
	ClassDB::register_class<SkySnowPathCache>();
	ClassDB::register_class<SkyDustPathCache>();
}

} // namespace dynamic_sky
