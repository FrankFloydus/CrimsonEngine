#include "snow_tracks.hpp"

#include <algorithm>
#include <cmath>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr double impact_extent = 1.44;
constexpr int restoration_step = 5;
constexpr int restoration_snap = 3;

double grain_hash(Vector2i point) {
	return double(UtilityFunctions::hash(point) & 65535) / 65535.0;
}

double grain_noise(Vector2 point) {
	const Vector2i cell(point.floor());
	Vector2 fraction = point - Vector2(cell);
	fraction = fraction * fraction * (Vector2(3, 3) - fraction * 2.0);
	const double lower = Math::lerp(grain_hash(cell), grain_hash(cell + Vector2i(1, 0)), double(fraction.x));
	const double upper = Math::lerp(grain_hash(cell + Vector2i(0, 1)), grain_hash(cell + Vector2i(1, 1)), double(fraction.x));
	return Math::lerp(lower, upper, double(fraction.y));
}
} // namespace

void SkySnowTrackFieldNative::_bind_methods() {
	ClassDB::bind_static_method("SkySnowTrackFieldNative", D_METHOD("sample_count", "extent_meters", "target_spacing"), &SkySnowTrackFieldNative::sample_count);
	ClassDB::bind_method(D_METHOD("initialize", "extent_meters", "target_spacing"), &SkySnowTrackFieldNative::initialize);
	ClassDB::bind_method(D_METHOD("contains", "point"), &SkySnowTrackFieldNative::contains);
	ClassDB::bind_method(D_METHOD("stamp", "from", "to", "diameter", "pressure"), &SkySnowTrackFieldNative::stamp);
	ClassDB::bind_method(D_METHOD("restore_step"), &SkySnowTrackFieldNative::restore_step);
	ClassDB::bind_method(D_METHOD("clear"), &SkySnowTrackFieldNative::clear);
	ClassDB::bind_method(D_METHOD("has_marks"), &SkySnowTrackFieldNative::has_marks);
	ClassDB::bind_method(D_METHOD("get_size"), &SkySnowTrackFieldNative::get_size);
	ClassDB::bind_method(D_METHOD("get_extent"), &SkySnowTrackFieldNative::get_extent);
	ClassDB::bind_method(D_METHOD("get_pixels"), &SkySnowTrackFieldNative::get_pixels);
	ClassDB::bind_method(D_METHOD("get_image"), &SkySnowTrackFieldNative::get_image);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2I, "size", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_size");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "extent", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_extent");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_BYTE_ARRAY, "pixels", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_pixels");
}

void SkySnowTrackFieldNative::initialize(Vector2 extent_meters, double target_spacing) {
	if (!extent_meters.is_finite() || extent_meters.x <= 0.0 || extent_meters.y <= 0.0) {
		return;
	}
	extent = extent_meters;
	size = sample_count(extent, target_spacing);
	spacing = extent / Vector2(size);
	const int samples = size.x * size.y;
	pixels.resize(samples * 2);
	pixels.fill(0);
	strengths.assign(samples, 0.0f);
	occupied.clear();
}

Vector2i SkySnowTrackFieldNative::sample_count(Vector2 extent, double target_spacing) {
	if (!extent.is_finite()) {
		return Vector2i(4, 4);
	}
	const double spacing = Math::max(0.001, target_spacing);
	return Vector2i(Math::clamp(std::ceil(extent.x / spacing), 4.0, 512.0), Math::clamp(std::ceil(extent.y / spacing), 4.0, 512.0));
}

bool SkySnowTrackFieldNative::contains(Vector2 point) const {
	return Rect2(Vector2(), extent).has_point(point);
}

bool SkySnowTrackFieldNative::stamp(Vector2 from, Vector2 to, double diameter, double pressure) {
	if (!contains(from) || !contains(to) || !std::isfinite(diameter) || diameter <= 0.0 || !std::isfinite(pressure) || pressure <= 0.0) {
		return false;
	}
	pressure = Math::clamp(pressure, 0.0, 1.0);
	const double radius = diameter * 0.5;
	const Vector2 margin = Vector2(1, 1) * (radius * impact_extent * 1.10);
	const Vector2i lower = Vector2i(((from.min(to) - margin) / spacing).floor()).max(Vector2i());
	const Vector2i upper = Vector2i(((from.max(to) + margin) / spacing).ceil()).min(size);
	const Vector2 segment = to - from;
	const double inverse_length_squared = 1.0 / Math::max(double(segment.length_squared()), 0.000001);
	uint8_t *data = pixels.ptrw();
	bool changed = false;
	for (int y = lower.y; y < upper.y; ++y) {
		for (int x = lower.x; x < upper.x; ++x) {
			const Vector2 point = Vector2(x + 0.5, y + 0.5) * spacing;
			const double along = Math::clamp((point - from).dot(segment) * inverse_length_squared, 0.0, 1.0);
			double distance = point.distance_to(from + segment * along) / radius;
			if (distance >= impact_extent * 1.10) {
				continue;
			}
			const double uneven = grain_noise(point * 9.0);
			const double granular = grain_noise(point * 27.0 + Vector2(16, 8));
			distance /= 0.91 + 0.12 * uneven + 0.07 * granular;
			if (distance >= impact_extent) {
				continue;
			}
			const double strength = pressure * (1.0 - distance / impact_extent);
			const int index = y * size.x + x;
			// The strongest nearby imprint owns depression and rim together.
			if (strength <= strengths[index] + 0.00001) {
				continue;
			}
			const double bowl = std::pow(Math::max(1.0 - distance * distance, 0.0), 1.65) * pressure * Math::lerp(0.88, 1.0, granular);
			const double rim = Math::smoothstep(0.76, 1.04, distance) * (1.0 - Math::smoothstep(1.04, impact_extent, distance)) *
					pressure * Math::lerp(0.26, 0.85, uneven * 0.63 + granular * 0.37);
			const uint8_t depth_sample = std::lround(bowl * 255.0);
			const uint8_t rim_sample = std::lround(rim * 255.0);
			if (depth_sample == 0 && rim_sample == 0) {
				continue;
			}
			const int offset = index * 2;
			if (data[offset] == 0 && data[offset + 1] == 0) {
				occupied.push_back(index);
			}
			strengths[index] = strength;
			changed |= data[offset] != depth_sample || data[offset + 1] != rim_sample;
			data[offset] = depth_sample;
			data[offset + 1] = rim_sample;
		}
	}
	return changed;
}

void SkySnowTrackFieldNative::restore_step() {
	uint8_t *data = pixels.ptrw();
	size_t remaining = 0;
	for (int index : occupied) {
		const int offset = index * 2;
		const int previous_peak = Math::max(data[offset], data[offset + 1]);
		for (int channel = 0; channel < 2; ++channel) {
			const int result = data[offset + channel] - restoration_step;
			data[offset + channel] = result > restoration_snap ? result : 0;
		}
		const int peak = Math::max(data[offset], data[offset + 1]);
		if (peak > 0) {
			strengths[index] *= float(peak) / previous_peak;
			occupied[remaining++] = index;
		} else {
			strengths[index] = 0.0f;
		}
	}
	occupied.resize(remaining);
}

void SkySnowTrackFieldNative::clear() {
	pixels.fill(0);
	occupied.clear();
	std::fill(strengths.begin(), strengths.end(), 0.0f);
}

Ref<Image> SkySnowTrackFieldNative::get_image() const {
	return pixels.is_empty() ? Ref<Image>() : Image::create_from_data(size.x, size.y, false, Image::FORMAT_RG8, pixels);
}

} // namespace dynamic_sky
