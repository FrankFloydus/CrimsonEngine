/**************************************************************************/
/*  crimson_cloud_textures.cpp                                            */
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
/* "Software"), to deal in the Software without restriction, including   */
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
/**************************************************************************/

#include "crimson_cloud_textures.h"

#include "crimson_sky.h"

namespace {
constexpr int CLOUD_TEXTURE_SIZE = 256;

bool same_source(const CrimsonCloudTextureSource &p_a, const CrimsonCloudTextureSource &p_b) {
	if (p_a.enabled != p_b.enabled) {
		return false;
	}
	if (!p_a.enabled) {
		return true;
	}
	if (p_a.texture != p_b.texture || p_a.rgba != p_b.rgba) {
		return false;
	}
	// The revision belongs to the WeatherCloudLayer, even when layers share a texture.
	return p_a.texture.is_valid() ? p_a.texture_owner == p_b.texture_owner && p_a.revision == p_b.revision : p_a.pattern == p_b.pattern;
}

float noise_value(uint32_t p_x, uint32_t p_y, uint32_t p_seed) {
	uint32_t value = p_x * 0x8da6b343u ^ p_y * 0xd8163841u ^ p_seed * 0xcb1ab31fu;
	value ^= value >> 16;
	value *= 0x7feb352du;
	value ^= value >> 15;
	value *= 0x846ca68bu;
	value ^= value >> 16;
	return float(value >> 8) / 16777215.0f;
}

float periodic_noise(float p_u, float p_v, int p_width, int p_height, uint32_t p_seed) {
	const float x = p_u * p_width;
	const float y = p_v * p_height;
	const int ix = int(Math::floor(x));
	const int iy = int(Math::floor(y));
	const float dx = x - ix;
	const float dy = y - iy;
	const float x_blend = dx * dx * (3.0f - 2.0f * dx);
	const float y_blend = dy * dy * (3.0f - 2.0f * dy);
	const int x0 = Math::posmod(ix, p_width);
	const int y0 = Math::posmod(iy, p_height);
	const int x1 = (x0 + 1) % p_width;
	const int y1 = (y0 + 1) % p_height;
	return Math::lerp(
			Math::lerp(noise_value(x0, y0, p_seed), noise_value(x1, y0, p_seed), x_blend),
			Math::lerp(noise_value(x0, y1, p_seed), noise_value(x1, y1, p_seed), x_blend), y_blend);
}

float pattern_density(int p_pattern, float p_u, float p_v) {
	switch (p_pattern) {
		case 1: { // High wisps.
			const float bend = (periodic_noise(p_u, p_v, 4, 4, 109) - 0.5f) * 0.16f;
			const float wisps = periodic_noise(p_u, p_v + bend, 3, 23, 131) * 0.61f +
					periodic_noise(p_u, p_v + bend, 7, 43, 167) * 0.28f +
					periodic_noise(p_u, p_v, 13, 71, 173) * 0.11f;
			return Math::smoothstep(0.35f, 0.83f, wisps);
		}
		case 2: { // Broken cumulus.
			const float billows = periodic_noise(p_u, p_v, 6, 7, 193) * 0.67f +
					periodic_noise(p_u, p_v, 17, 19, 227) * 0.25f +
					periodic_noise(p_u, p_v, 37, 41, 239) * 0.08f;
			return Math::smoothstep(0.39f, 0.73f, billows);
		}
		case 3: { // Dense storm.
			const float storm = periodic_noise(p_u, p_v, 4, 5, 293) * 0.48f +
					periodic_noise(p_u, p_v, 11, 14, 307) * 0.36f +
					periodic_noise(p_u, p_v, 28, 31, 311) * 0.16f;
			return 0.25f + 0.75f * Math::smoothstep(0.12f, 0.78f, storm);
		}
		case 4: { // Horizon bands.
			const float bend = (periodic_noise(p_u, p_v, 3, 4, 389) - 0.5f) * 0.07f;
			const float bands = periodic_noise(p_u, p_v + bend, 2, 26, 397) * 0.76f +
					periodic_noise(p_u, p_v + bend, 11, 47, 409) * 0.24f;
			return Math::smoothstep(0.30f, 0.80f, bands);
		}
		case 5: { // Fine grain.
			const float grain = periodic_noise(p_u, p_v, 21, 24, 457) * 0.42f +
					periodic_noise(p_u, p_v, 44, 47, 479) * 0.36f +
					periodic_noise(p_u, p_v, 91, 97, 487) * 0.22f;
			return Math::smoothstep(0.23f, 0.79f, grain);
		}
		default: { // Legacy default cloud density.
			const float density = periodic_noise(p_u, p_v, 3, 3, 41) * 0.36f +
					periodic_noise(p_u, p_v, 7, 7, 52) * 0.31f +
					periodic_noise(p_u, p_v, 15, 15, 63) * 0.18f +
					periodic_noise(p_u, p_v, 31, 31, 74) * 0.10f +
					periodic_noise(p_u, p_v, 63, 63, 85) * 0.05f;
			return (density - 0.15f) * 1.43f;
		}
	}
}

Ref<Image> make_pattern_image(int p_pattern) {
	PackedByteArray pixels;
	ERR_FAIL_COND_V(pixels.resize(CLOUD_TEXTURE_SIZE * CLOUD_TEXTURE_SIZE * 4) != OK, Ref<Image>());
	uint8_t *data = pixels.ptrw();
	for (int y = 0; y < CLOUD_TEXTURE_SIZE; ++y) {
		const float v = float(y) / CLOUD_TEXTURE_SIZE;
		for (int x = 0; x < CLOUD_TEXTURE_SIZE; ++x) {
			const float u = float(x) / CLOUD_TEXTURE_SIZE;
			const uint8_t density = uint8_t(CLAMP(pattern_density(p_pattern, u, v), 0.0f, 1.0f) * 255.0f + 0.5f);
			*data++ = density;
			*data++ = density;
			*data++ = density;
			*data++ = 255;
		}
	}
	Ref<Image> image = Image::create_from_data(CLOUD_TEXTURE_SIZE, CLOUD_TEXTURE_SIZE, false, Image::FORMAT_RGBA8, pixels);
	if (image.is_null() || image->generate_mipmaps() != OK) {
		return {};
	}
	return image;
}

Ref<Image> make_authored_image(const Ref<Texture2D> &p_texture, bool p_rgba) {
	const Ref<Image> original = p_texture->get_image();
	if (original.is_null() || original->is_empty()) {
		return {};
	}
	Ref<Image> image = original->duplicate();
	if (image.is_null() || (image->is_compressed() && image->decompress() != OK) || image->is_compressed()) {
		return {};
	}
	image->clear_mipmaps();
	image->convert(Image::FORMAT_RGBA8);
	if (image->get_format() != Image::FORMAT_RGBA8) {
		return {};
	}
	// The array sampler stores linear RGB. Density textures preserve their raw red and alpha.
	if (p_rgba) {
		image->srgb_to_linear();
	}
	image->resize(CLOUD_TEXTURE_SIZE, CLOUD_TEXTURE_SIZE, Image::INTERPOLATE_BILINEAR);
	if (image->generate_mipmaps() != OK) {
		return {};
	}
	return image;
}
} // namespace

int CrimsonCloudTextures::_find_source(const Vector<CachedSource> &p_cache, const CrimsonCloudTextureSource &p_source) {
	for (int i = 0; i < p_cache.size(); ++i) {
		if (same_source(p_cache[i].source, p_source)) {
			return i;
		}
	}
	return -1;
}

Ref<Image> CrimsonCloudTextures::_get_image(const CrimsonCloudTextureSource &p_source) {
	if (p_source.texture.is_valid()) {
		return make_authored_image(p_source.texture, p_source.rgba);
	}
	if (p_source.rgba || p_source.pattern < 0 || p_source.pattern >= BUILTIN_PATTERN_COUNT) {
		return {};
	}
	Ref<Image> &image = builtin_images[p_source.pattern];
	if (image.is_null()) {
		image = make_pattern_image(p_source.pattern);
	}
	return image;
}

Ref<Texture2DArray> CrimsonCloudTextures::update(const CrimsonSkyState &p_state, PackedVector4Array &r_slices) {
	static_assert(MAX_LAYERS == CrimsonSkyState::MAX_CLOUD_LAYERS);
	const int layer_count = CLAMP(p_state.cloud_layer_count, 0, MAX_LAYERS);
	const CrimsonCloudTextureSource absent;
	const auto source_at = [&](int p_index) -> const CrimsonCloudTextureSource & {
		if (p_index / 2 >= layer_count) {
			return absent;
		}
		const CrimsonSkyState::CloudLayer &layer = p_state.cloud_layers[p_index / 2];
		return p_index % 2 == 0 ? layer.from_texture : layer.to_texture;
	};

	if (initialized) {
		bool identical = true;
		for (int i = 0; i < ENDPOINT_COUNT && identical; ++i) {
			identical = same_source(source_at(i), previous_endpoints[i]);
		}
		if (identical) {
			r_slices = slices;
			return atlas;
		}
	}

	Vector<CachedSource> next_sources;
	int endpoint_sources[ENDPOINT_COUNT];
	bool has_new_source = false;
	for (int i = 0; i < ENDPOINT_COUNT; ++i) {
		const CrimsonCloudTextureSource &source = source_at(i);
		int next_index = -1;
		if (source.enabled) {
			next_index = _find_source(next_sources, source);
			if (next_index < 0) {
				const int previous_index = _find_source(cached_sources, source);
				next_index = next_sources.size();
				if (previous_index >= 0) {
					next_sources.push_back(cached_sources[previous_index]);
				} else {
					next_sources.push_back({ source, _get_image(source), -1 });
					has_new_source = true;
				}
			}
		}
		endpoint_sources[i] = next_index;
	}

	if (has_new_source || next_sources.size() != cached_sources.size()) {
		Vector<Ref<Image>> images;
		for (int i = 0; i < next_sources.size(); ++i) {
			CachedSource &entry = next_sources.write[i];
			entry.slice = -1;
			if (entry.image.is_valid()) {
				entry.slice = images.size();
				images.push_back(entry.image);
			}
		}

		// Replace the resource so a changed texture invalidates the sky's material and radiance.
		atlas.unref();
		if (!images.is_empty()) {
			atlas.instantiate();
			if (atlas->create_from_images(images) != OK) {
				atlas.unref();
			}
		}
	}

	ERR_FAIL_COND_V(slices.resize(MAX_LAYERS) != OK, Ref<Texture2DArray>());
	for (int layer = 0; layer < MAX_LAYERS; ++layer) {
		Vector4 layer_slices(-1, -1, 0, 0);
		for (int endpoint = 0; endpoint < 2; ++endpoint) {
			const int index = layer * 2 + endpoint;
			previous_endpoints[index] = source_at(index);
			const int source_index = endpoint_sources[index];
			if (atlas.is_valid() && source_index >= 0) {
				const CachedSource &source = next_sources[source_index];
				layer_slices[endpoint] = source.slice;
				layer_slices[endpoint + 2] = source.slice >= 0 && source.source.rgba ? 1.0f : 0.0f;
			}
		}
		slices.set(layer, layer_slices);
	}
	cached_sources = std::move(next_sources);
	initialized = true;
	r_slices = slices;
	return atlas;
}

void CrimsonCloudTextures::clear() {
	initialized = false;
	atlas.unref();
	slices.clear();
	cached_sources.clear();
	for (CrimsonCloudTextureSource &source : previous_endpoints) {
		source = {};
	}
	for (Ref<Image> &image : builtin_images) {
		image.unref();
	}
}
