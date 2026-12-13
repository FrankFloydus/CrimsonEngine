/**************************************************************************/
/*  crimson_terrain_profile_textures.cpp                                  */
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
/**************************************************************************/

#include "crimson_terrain_profile_textures.h"

#include "core/os/mutex.h"

namespace {
constexpr int PROFILE_SIDE = 1024;

struct LayerMaps {
	Ref<Texture2D> albedo;
	Ref<Texture2D> normal;
	Ref<Texture2D> roughness;
	Ref<Texture2D> ao;
	int roughness_channel = 0;
	int ao_channel = 0;
	bool height_alpha = false;

	explicit LayerMaps(const Ref<BaseMaterial3D> &p_material) {
		albedo = p_material->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
		height_alpha = bool(p_material->get_meta(SNAME("crimson_terrain_height_alpha"), false));
		if (p_material->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING)) {
			normal = p_material->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
		}
		ao = p_material->get_texture(BaseMaterial3D::TEXTURE_ORM);
		if (ao.is_valid()) {
			roughness = ao;
			roughness_channel = BaseMaterial3D::TEXTURE_CHANNEL_GREEN;
		} else {
			roughness = p_material->get_texture(BaseMaterial3D::TEXTURE_ROUGHNESS);
			roughness_channel = p_material->get_roughness_texture_channel();
			if (p_material->get_feature(BaseMaterial3D::FEATURE_AMBIENT_OCCLUSION)) {
				ao = p_material->get_texture(BaseMaterial3D::TEXTURE_AMBIENT_OCCLUSION);
				ao_channel = p_material->get_ao_texture_channel();
			}
		}
	}

	bool has_surface() const {
		return normal.is_valid() || roughness.is_valid() || ao.is_valid();
	}
};

// Weak entries let the last terrain release its GPU arrays. Compare complete
// ordered keys so a palette reorder or a channel edit cannot reuse wrong data.
struct CachedArrays {
	Vector<uint64_t> key;
	ObjectID albedo;
	ObjectID surface;
};

Mutex cache_mutex;
Vector<CachedArrays> array_cache;

CrimsonProfileTextures find_cached(const Vector<uint64_t> &p_key) {
	for (int i = array_cache.size() - 1; i >= 0; --i) {
		const CachedArrays &entry = array_cache[i];
		if (!ObjectDB::get_instance(entry.albedo) || !ObjectDB::get_instance(entry.surface)) {
			array_cache.remove_at(i);
		} else if (p_key == entry.key) {
			return { ObjectDB::get_instance<Texture2DArray>(entry.albedo), ObjectDB::get_instance<Texture2DArray>(entry.surface) };
		}
	}
	return {};
}

void identify_map(const Ref<Texture2D> &p_map, Vector<uint64_t> &r_key, int &r_side) {
	r_key.push_back(p_map.is_valid() ? uint64_t(p_map->get_instance_id()) : 0);
#ifdef TOOLS_ENABLED
	r_key.push_back(p_map.is_valid() ? p_map->get_edited_version() : 0);
#endif
	if (p_map.is_valid() && (p_map->get_width() > 4 || p_map->get_height() > 4)) {
		r_side = PROFILE_SIDE;
	}
}

Ref<Image> read_map(const Ref<Texture2D> &p_texture, int p_side) {
	if (p_texture.is_null()) {
		return {};
	}
	const Ref<Image> source = p_texture->get_image();
	if (source.is_null() || source->is_empty()) {
		return {};
	}
	// The dummy renderer returns its stored image. Do not edit that copy.
	Ref<Image> image = source->duplicate();
	if (image->is_compressed() && image->decompress() != OK) {
		return {};
	}
	if (image->get_width() != p_side || image->get_height() != p_side || image->get_format() != Image::FORMAT_RGBA8) {
		image->clear_mipmaps();
		image->convert(Image::FORMAT_RGBA8);
		image->resize(p_side, p_side, Image::INTERPOLATE_BILINEAR);
		if (image->get_width() != p_side || image->get_height() != p_side || image->get_format() != Image::FORMAT_RGBA8) {
			return {};
		}
	}
	return image;
}

Ref<Image> solid_layer(int p_side, const Color &p_color) {
	Ref<Image> image = Image::create_empty(p_side, p_side, false, Image::FORMAT_RGBA8);
	image->fill(p_color);
	if (p_side > 1) {
		image->generate_mipmaps();
	}
	return image;
}

_FORCE_INLINE_ uint8_t sample_channel(const uint8_t *p_pixel, int p_channel) {
	return p_channel == BaseMaterial3D::TEXTURE_CHANNEL_GRAYSCALE ? (p_pixel[0] + p_pixel[1] + p_pixel[2] + 1) / 3 : p_pixel[p_channel];
}

// Only the transient profile array uses this channel. A texture without an
// authored height map gets a relative detail signal centered on its own mean.
// Compute it once, before mip generation, never on a slider or in a stroke.
void pack_relative_height(const Ref<Image> &p_color) {
	p_color->clear_mipmaps();
	const int count = p_color->get_width() * p_color->get_height();
	uint8_t *pixels = p_color->ptrw();
	int64_t sum = 0;
	int64_t squared = 0;
	for (int i = 0; i < count; ++i) {
		uint8_t *pixel = pixels + i * 4;
		const int luma = (54 * pixel[0] + 183 * pixel[1] + 19 * pixel[2] + 128) >> 8;
		pixel[3] = luma;
		sum += luma;
		squared += luma * luma;
	}
	const double mean = double(sum) / count;
	// Avoid magnifying compression noise in nearly uniform textures.
	const double deviation = Math::sqrt(MAX(36.0, double(squared) / count - mean * mean));
	uint8_t height[256];
	for (int i = 0; i < 256; ++i) {
		height[i] = uint8_t(CLAMP(128.0 + (i - mean) * (54.0 / deviation), 0.0, 255.0));
	}
	for (int i = 3; i < count * 4; i += 4) {
		pixels[i] = height[pixels[i]];
	}
}

Ref<Image> pack_surface(const LayerMaps &p_layer, int p_side) {
	const Ref<Image> normal = read_map(p_layer.normal, p_side);
	const Ref<Image> roughness = read_map(p_layer.roughness, p_side);
	const Ref<Image> ao = p_layer.ao == p_layer.roughness ? roughness : read_map(p_layer.ao, p_side);
	const uint8_t *n = normal.is_valid() ? normal->ptr() : nullptr;
	const uint8_t *r = roughness.is_valid() ? roughness->ptr() : nullptr;
	const uint8_t *a = ao.is_valid() ? ao->ptr() : nullptr;

	Ref<Image> result = Image::create_empty(p_side, p_side, false, Image::FORMAT_RGBA8);
	uint8_t *out = result->ptrw();
	for (int i = 0; i < p_side * p_side * 4; i += 4) {
		out[i] = n ? n[i] : 128;
		out[i + 1] = n ? n[i + 1] : 128;
		out[i + 2] = r ? sample_channel(r + i, p_layer.roughness_channel) : 255;
		out[i + 3] = a ? sample_channel(a + i, p_layer.ao_channel) : 255;
	}
	result->generate_mipmaps();
	return result;
}
} // namespace

CrimsonProfileTextures crimson_profile_textures(const Vector<Ref<BaseMaterial3D>> &p_materials) {
	if (p_materials.is_empty()) {
		return {};
	}

	Vector<LayerMaps> layers;
	Vector<uint64_t> key;
	bool has_surface = false;
	int side = 4;
	for (const Ref<BaseMaterial3D> &material : p_materials) {
		const LayerMaps layer(material);
		identify_map(layer.albedo, key, side);
		identify_map(layer.normal, key, side);
		identify_map(layer.roughness, key, side);
		identify_map(layer.ao, key, side);
		key.push_back(layer.roughness_channel);
		key.push_back(layer.ao_channel);
		key.push_back(layer.height_alpha);
		has_surface |= layer.has_surface();
		layers.push_back(layer);
	}
	key.push_back(side);
	{
		MutexLock lock(cache_mutex);
		const CrimsonProfileTextures cached = find_cached(key);
		if (cached.albedo.is_valid() && cached.surface.is_valid()) {
			return cached;
		}
	}

	// Never hold the cache lock while waiting for the rendering server.
	Vector<Ref<Image>> colors;
	Vector<Ref<Image>> surfaces;
	Ref<Image> white;
	Ref<Image> neutral;
	for (const LayerMaps &layer : layers) {
		Ref<Image> color = read_map(layer.albedo, side);
		if (color.is_null()) {
			if (white.is_null()) {
				white = solid_layer(side, Color(1, 1, 1, 0.5));
			}
			color = white;
		} else {
			if (!layer.height_alpha) {
				pack_relative_height(color);
			}
			if (!color->has_mipmaps() && side > 1) {
				color->generate_mipmaps();
			}
		}
		colors.push_back(color);

		if (layer.has_surface()) {
			surfaces.push_back(pack_surface(layer, side));
		} else {
			if (neutral.is_null()) {
				neutral = has_surface ? solid_layer(side, Color(0.5, 0.5, 1, 1)) : solid_layer(1, Color(1, 1, 1));
			}
			surfaces.push_back(neutral);
		}
	}

	CrimsonProfileTextures packed;
	packed.albedo.instantiate();
	packed.surface.instantiate();
	ERR_FAIL_COND_V(packed.albedo->create_from_images(colors) != OK, CrimsonProfileTextures());
	ERR_FAIL_COND_V(packed.surface->create_from_images(surfaces) != OK, CrimsonProfileTextures());

	MutexLock lock(cache_mutex);
	const CrimsonProfileTextures cached = find_cached(key);
	if (cached.albedo.is_valid() && cached.surface.is_valid()) {
		return cached;
	}
	array_cache.push_back({ key, packed.albedo->get_instance_id(), packed.surface->get_instance_id() });
	return packed;
}
