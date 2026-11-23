/**************************************************************************/
/*  crimson_stellar_maps.cpp                                             */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */

#include "crimson_stellar_maps.h"

#include "core/io/image.h"
#include "core/io/marshalls.h"
#include "core/math/math_funcs.h"
#include "core/math/vector3.h"

namespace {

struct CubeFace {
	Vector3 normal;
	Vector3 right;
	Vector3 down;

	Vector3 ray(float p_s, float p_t) const {
		return (normal + right * p_s + down * p_t).normalized();
	}
};

// Match Godot's cubemap face order and the direction of increasing image pixels.
const CubeFace CUBE_FACES[] = {
	{ Vector3(1, 0, 0), Vector3(0, 0, -1), Vector3(0, -1, 0) },
	{ Vector3(-1, 0, 0), Vector3(0, 0, 1), Vector3(0, -1, 0) },
	{ Vector3(0, 1, 0), Vector3(1, 0, 0), Vector3(0, 0, 1) },
	{ Vector3(0, -1, 0), Vector3(1, 0, 0), Vector3(0, 0, -1) },
	{ Vector3(0, 0, 1), Vector3(1, 0, 0), Vector3(0, -1, 0) },
	{ Vector3(0, 0, -1), Vector3(-1, 0, 0), Vector3(0, -1, 0) },
};

float lattice_value(int p_x, int p_y, int p_z) {
	uint32_t hash = uint32_t(p_x) * 0x9e3779b1U ^ uint32_t(p_y) * 0x85ebca77U ^ uint32_t(p_z) * 0xc2b2ae3dU;
	hash ^= hash >> 16;
	hash *= 0x7feb352dU;
	hash ^= hash >> 15;
	hash *= 0x846ca68bU;
	hash ^= hash >> 16;
	return float(hash >> 8) * (1.0f / 16777216.0f);
}

float direction_noise(const Vector3 &p_point) {
	const int x = int(Math::floor(p_point.x));
	const int y = int(Math::floor(p_point.y));
	const int z = int(Math::floor(p_point.z));
	const Vector3 local = p_point - Vector3(x, y, z);
	const Vector3 weight = local * local * (Vector3(3, 3, 3) - local * 2.0f);
	const float left_bottom = Math::lerp(lattice_value(x, y, z), lattice_value(x + 1, y, z), float(weight.x));
	const float right_bottom = Math::lerp(lattice_value(x, y + 1, z), lattice_value(x + 1, y + 1, z), float(weight.x));
	const float left_top = Math::lerp(lattice_value(x, y, z + 1), lattice_value(x + 1, y, z + 1), float(weight.x));
	const float right_top = Math::lerp(lattice_value(x, y + 1, z + 1), lattice_value(x + 1, y + 1, z + 1), float(weight.x));
	return Math::lerp(Math::lerp(left_bottom, right_bottom, float(weight.y)),
			Math::lerp(left_top, right_top, float(weight.y)), float(weight.z));
}

float band_profile(float p_distance, float p_width) {
	const float radius = p_distance / p_width;
	return Math::exp(-0.5f * radius * radius);
}

Color galaxy_radiance(const Vector3 &p_direction, const Vector3 &p_pole, const Vector3 &p_bright_arc) {
	const float latitude = p_direction.dot(p_pole);
	if (Math::abs(latitude) >= 0.30f) {
		return Color(0.0f, 0.0f, 0.0f);
	}

	const float coarse = direction_noise(p_direction * 4.0f + Vector3(9.3f, -7.8f, 16.5f));
	const float clouds = direction_noise(p_direction * 14.0f + Vector3(-17.7f, 15.2f, 5.6f));
	const float filaments = direction_noise(p_direction * 31.0f + Vector3(22.5f, 12.9f, -25.8f));
	const float grain = direction_noise(p_direction * 67.0f + Vector3(5.1f, 32.4f, 7.7f));
	const float warp = (coarse - 0.5f) * 0.12f + (clouds - 0.5f) * 0.032f;
	const float distance = latitude - warp;
	const float along_band = 0.5f + 0.5f * float(p_direction.dot(p_bright_arc));
	const float exposure = 0.37f + 0.63f * along_band * along_band;
	const float outer_fade = 1.0f - Math::smoothstep(0.21f, 0.30f, float(Math::abs(latitude)));
	const float cloud_mix = 0.52f * coarse + 0.33f * clouds + 0.15f * filaments;
	const float structure = Math::smoothstep(0.23f, 0.76f, cloud_mix);

	// A wider diffuse envelope underlies the brighter, irregular inner ribbon.
	const float broad = band_profile(distance, 0.10f) * (0.0015f + 0.0075f * structure);
	const float ridge = band_profile(distance - 0.023f, 0.045f + 0.018f * coarse);
	const float clumps = 0.015f * ridge * structure * structure;
	const float faint_points = 0.0032f * ridge * Math::smoothstep(0.73f, 0.98f, grain);

	// Break up the dust instead of drawing a continuous dark line across the field.
	const float main_lane = band_profile(distance + 0.006f - (filaments - 0.5f) * 0.038f, 0.013f + 0.013f * clouds);
	const float fork_lane = band_profile(distance - 0.037f + (clouds - 0.5f) * 0.043f, 0.014f);
	const float dust = Math::smoothstep(0.29f, 0.70f, clouds * 0.55f + filaments * 0.45f);
	const float absorption = 1.0f - 0.78f * dust * MAX(main_lane, fork_lane * 0.66f);
	const float intensity = exposure * outer_fade * absorption;

	const Color cool_haze(0.47f, 0.61f, 1.0f);
	const Color warm_clumps(0.95f, 0.82f, 0.73f);
	const Color point_haze(0.65f, 0.76f, 1.0f);
	Color radiance = (cool_haze * broad + warm_clumps * clumps + point_haze * faint_points) * intensity;
	const float peak = MAX(radiance.r, MAX(radiance.g, radiance.b));
	if (peak > 0.020f) {
		radiance *= 0.020f / peak;
	}
	return radiance;
}

uint32_t noise_hash(uint32_t p_x, uint32_t p_y, uint32_t p_seed) {
	uint32_t value = p_x * 0x8da6b343u ^ p_y * 0xd8163841u ^ p_seed * 0xcb1ab31fu;
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	value *= 0x846ca68bu;
	return value ^ (value >> 16);
}

float noise_value(uint32_t p_x, uint32_t p_y, uint32_t p_seed) {
	return float(noise_hash(p_x, p_y, p_seed) >> 8) / 16777215.0f;
}

float quantize_to_rgb8(float p_value) {
	return Math::round(CLAMP(p_value, 0.0f, 1.0f) * 255.0f) / 255.0f;
}

Ref<Cubemap> make_star_map() {
	constexpr int catalog_size = 512;
	constexpr int size = 1024;
	constexpr int candidates_per_face = 660;
	constexpr int search_radius = 5;
	constexpr float step = 2.0f / size;
	constexpr float old_texel_area = 4.0f / (catalog_size * catalog_size);
	PackedByteArray pixels[6];
	uint32_t *data[6];
	for (int face = 0; face < 6; ++face) {
		ERR_FAIL_COND_V(pixels[face].resize(size * size * sizeof(uint32_t)) != OK, Ref<Cubemap>());
		pixels[face].fill(0);
		data[face] = reinterpret_cast<uint32_t *>(pixels[face].ptrw());
	}
	struct StarSample {
		uint32_t *pixel;
		float weight;
	};
	StarSample samples[6 * (search_radius * 2 + 1) * (search_radius * 2 + 1)];
	for (int face = 0; face < 6; ++face) {
		const uint32_t seed = 409 + 79 * face;
		for (int star = 0; star < candidates_per_face; ++star) {
			const float s = 2.0f * noise_value(star, 0, seed) - 1.0f;
			const float t = 2.0f * noise_value(star, 1, seed) - 1.0f;
			const float solid_angle_scale = Math::pow(1.0f + s * s + t * t, -1.5f);
			if (noise_value(star, 2, seed) > solid_angle_scale) {
				continue;
			}
			const float strength = 0.03f + 0.97f * Math::pow(noise_value(star, 3, seed), 7.0f);
			const float spectral_color = noise_value(star, 4, seed);
			const Color radiance(quantize_to_rgb8(strength * (1.0f - spectral_color * 0.24f)),
					quantize_to_rgb8(strength * 0.88f), quantize_to_rgb8(strength * (0.76f + spectral_color * 0.24f)));
			const Vector3 direction = CUBE_FACES[face].ray(s, t);
			const float solid_angle = old_texel_area * solid_angle_scale;
			const float variance = solid_angle / Math::TAU;
			int sample_count = 0;
			float total_weight = 0.0f;
			// Splat in angular space, including any neighboring face reached by this star.
			for (int target = 0; target < 6; ++target) {
				const CubeFace &projection = CUBE_FACES[target];
				const float forward = direction.dot(projection.normal);
				if (forward < 0.5f) {
					continue;
				}
				const int center_x = Math::floor((direction.dot(projection.right) / forward + 1.0f) / step);
				const int center_y = Math::floor((direction.dot(projection.down) / forward + 1.0f) / step);
				for (int y = MAX(0, center_y - search_radius); y <= MIN(size - 1, center_y + search_radius); ++y) {
					const float texel_t = (float(y) + 0.5f) * step - 1.0f;
					for (int x = MAX(0, center_x - search_radius); x <= MIN(size - 1, center_x + search_radius); ++x) {
						const float texel_s = (float(x) + 0.5f) * step - 1.0f;
						const float distance_squared = direction.distance_squared_to(projection.ray(texel_s, texel_t));
						if (distance_squared > variance * 9.0f) {
							continue;
						}
						const float weight = Math::exp(-distance_squared / (2.0f * variance));
						const float pixel_angle = step * step * Math::pow(1.0f + texel_s * texel_s + texel_t * texel_t, -1.5f);
						total_weight += weight * pixel_angle;
						samples[sample_count++] = { &data[target][y * size + x], weight };
					}
				}
			}
			if (sample_count == 0) {
				continue;
			}
			const Color flux = radiance * (solid_angle / total_weight);
			for (int i = 0; i < sample_count; ++i) {
				const StarSample &sample = samples[i];
				const Color previous = Color::from_rgbe9995(*sample.pixel);
				*sample.pixel = (previous + flux * sample.weight).to_rgbe9995();
			}
		}
	}
	Vector<Ref<Image>> faces;
	for (int face = 0; face < 6; ++face) {
		Ref<Image> image = Image::create_from_data(size, size, false, Image::FORMAT_RGBE9995, pixels[face]);
		ERR_FAIL_COND_V(image.is_null() || image->generate_mipmaps() != OK, Ref<Cubemap>());
		faces.push_back(image);
	}
	Ref<Cubemap> stars;
	stars.instantiate();
	ERR_FAIL_COND_V(stars->create_from_images(faces) != OK, Ref<Cubemap>());
	return stars;
}

Ref<Cubemap> make_galaxy_map() {
	constexpr int face_size = 128;
	constexpr float uv_step = 2.0f / face_size;
	const Vector3 pole = Vector3(0.61f, 0.25f, 0.75f).normalized();
	const Vector3 arc_anchor(-0.74f, 0.16f, 0.66f);
	const Vector3 bright_arc = (arc_anchor - pole * pole.dot(arc_anchor)).normalized();
	Vector<Ref<Image>> faces;
	for (const CubeFace &face : CUBE_FACES) {
		PackedByteArray pixels;
		ERR_FAIL_COND_V(pixels.resize(face_size * face_size * sizeof(uint32_t)) != OK, Ref<Cubemap>());
		uint8_t *write = pixels.ptrw();
		for (int y = 0; y < face_size; ++y) {
			const float v = (y + 0.5f) * uv_step - 1.0f;
			for (int x = 0; x < face_size; ++x) {
				const float u = (x + 0.5f) * uv_step - 1.0f;
				const Vector3 direction = face.ray(u, v);
				const Color radiance = galaxy_radiance(direction, pole, bright_arc);
				encode_uint32(radiance.to_rgbe9995(), write);
				write += sizeof(uint32_t);
			}
		}
		Ref<Image> image = Image::create_from_data(face_size, face_size, false, Image::FORMAT_RGBE9995, pixels);
		ERR_FAIL_COND_V(image.is_null() || image->generate_mipmaps() != OK, Ref<Cubemap>());
		faces.push_back(image);
	}

	Ref<Cubemap> result;
	result.instantiate();
	ERR_FAIL_COND_V(result->create_from_images(faces) != OK, Ref<Cubemap>());
	return result;
}

Ref<Cubemap> get_sky_map(ObjectID &r_cache, Ref<Cubemap> (*p_make_map)()) {
	Ref<Cubemap> map = ObjectDB::get_ref<Cubemap>(r_cache);
	if (map.is_null()) {
		map = p_make_map();
		if (map.is_valid()) {
			r_cache = map->get_instance_id();
		}
	}
	return map;
}

} // namespace

CrimsonStellarMaps get_crimson_stellar_maps() {
	// Native sky previews can coexist. Share the atlases until the last sky releases them.
	static ObjectID stars;
	static ObjectID galaxy;
	return { get_sky_map(stars, make_star_map), get_sky_map(galaxy, make_galaxy_map) };
}
