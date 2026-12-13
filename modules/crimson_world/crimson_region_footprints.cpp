/**************************************************************************/
/*  crimson_region_footprints.cpp                                       */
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

#include "crimson_region_generation.h"

#ifdef TOOLS_ENABLED
#include "core/io/image.h"
#include "core/variant/typed_array.h"
#include "modules/noise/fastnoise_lite.h"

namespace {
constexpr int TILE = 32;
constexpr int MAX_STAMPS = 32768;
constexpr int MAX_CHANNELS = 256;

// All disks from the same rule share the profile. The highest opacity
// wins inside a run so overlapping trees do not stack past their opacity.
// Consecutive runs still composite in placement/region priority order.
struct Footprint {
	Vector2 center;
	Vector2i first;
	Vector2i last;
	float inverse_square = 0;
	float opacity = 0;
	float falloff = 0;
	float amplitude = 0;
	int channel = 0;
	Ref<FastNoiseLite> noise;

	bool matches(const Footprint &p_other) const {
		return channel == p_other.channel && opacity == p_other.opacity && falloff == p_other.falloff &&
				amplitude == p_other.amplitude && noise == p_other.noise;
	}
};

struct Candidate {
	int index;
	float minimum;
};

struct Bin {
	Vector<Candidate> items;
	float upper = 0;
};

Dictionary fail_footprint(const String &p_reason) {
	Dictionary out;
	out["ok"] = false;
	out["error"] = p_reason;
	return out;
}

float cubic(float p_t) {
	const float t = CLAMP(p_t, 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}
} // namespace

Dictionary paint_crimson_region_footprints(const Array &p_stamps, const Rect2 &p_bounds, Vector2i p_size, const Array &p_images, int p_channels) {
	if (p_size.x < 2 || p_size.y < 2 || p_size.x > 4097 || p_size.y > 4097 ||
			!p_bounds.is_finite() || !p_bounds.has_area() || p_channels < p_images.size() ||
			p_channels < 1 || p_channels > MAX_CHANNELS || p_stamps.size() > MAX_STAMPS ||
			int64_t(p_size.x) * p_size.y * p_channels > 384 * 1024 * 1024) {
		return fail_footprint("Ground textures exceed the partition's mask or placement capacity.");
	}
	const Vector2i end = p_size - Vector2i(1, 1);
	const Vector2 pitch = p_bounds.size / Vector2(end);
	Vector<Footprint> disks;
	disks.resize(p_stamps.size());
	Footprint *stamps = disks.ptrw();
	for (int i = 0; i < p_stamps.size(); ++i) {
		if (p_stamps[i].get_type() != Variant::DICTIONARY) {
			return fail_footprint("Invalid ground stamp.");
		}
		const Dictionary input = p_stamps[i];
		Footprint &disk = stamps[i];
		disk.channel = input.get(SNAME("index"), -1);
		disk.center = input.get(SNAME("center"), Vector2());
		disk.first = input.get(SNAME("first"), Vector2i());
		disk.last = input.get(SNAME("last"), end);
		disk.opacity = input.get(SNAME("opacity"), 1.0);
		disk.falloff = input.get(SNAME("falloff"), 1.0);
		disk.amplitude = input.get(SNAME("amplitude"), 0.0);
		disk.noise = input.get(SNAME("noise"), Variant());
		const int inset = bool(input.get(SNAME("shared_border"), false)) ? 0 : 1;
		const float radius = input.get(SNAME("radius"), 0.0);
		if (disk.channel < 0 || disk.channel >= p_channels || !disk.center.is_finite() || !Math::is_finite(radius) || radius <= 0 ||
				!(disk.opacity >= 0 && disk.opacity <= 1) || !(disk.falloff >= 0 && disk.falloff <= 1) ||
				!(disk.amplitude >= 0 && disk.amplitude < 1) || (disk.amplitude > 0 && disk.noise.is_null()) ||
				disk.first.x < inset || disk.first.y < inset || disk.last.x > end.x - inset || disk.last.y > end.y - inset ||
				disk.first.x > disk.last.x || disk.first.y > disk.last.y) {
			return fail_footprint("Invalid ground stamp bounds or profile.");
		}
		disk.inverse_square = 1.0f / (radius * radius);
	}
	Vector<PackedByteArray> buffers;
	buffers.resize(p_channels);
	uint8_t *channels[MAX_CHANNELS];
	for (int i = 0; i < p_channels; ++i) {
		if (i < p_images.size()) {
			const Ref<Image> image = p_images[i];
			if (image.is_null() || image->get_size() != p_size || image->get_format() != Image::FORMAT_R8 || image->has_mipmaps()) {
				return fail_footprint("Invalid ground source mask.");
			}
			buffers.write[i] = image->get_data();
		} else if (buffers.write[i].resize_initialized(p_size.x * p_size.y) != OK) {
			return fail_footprint("Could not allocate ground masks.");
		}
		channels[i] = buffers.write[i].ptrw();
	}
	const int stride = (p_size.x + TILE - 1) / TILE;
	Vector<Bin> bins;
	bins.resize(stride * ((p_size.y + TILE - 1) / TILE));
	Bin *tiles = bins.ptrw();
	Vector<int> active;
	bool changed = false;
	// Bound actual tile work, not the area of every enclosing rectangle
	// multiplied by all channels, including completely occluded footprints.
	int64_t bins_left = 32000000;
	int64_t samples_left = 768LL * 1024 * 1024;
	for (int start = 0; start < disks.size();) {
		const Footprint &profile = stamps[start];
		const float largest = 1.f + profile.amplitude;
		const float core = 1.f - profile.falloff;
		const float smallest_core = core * (1.f - profile.amplitude);
		int stop = start;
		while (stop < disks.size() && profile.matches(stamps[stop])) {
			const Footprint &disk = stamps[stop];
			for (int y = disk.first.y / TILE; y <= disk.last.y / TILE; ++y) {
				for (int x = disk.first.x / TILE; x <= disk.last.x / TILE; ++x) {
					if (--bins_left < 0) {
						return fail_footprint("Too many overlapping ground stamps. Reduce object density or split the partition.");
					}
					const int index = x + y * stride;
					Bin &bin = tiles[index];
					const Vector2 lo = Vector2(x * TILE, y * TILE) * pitch;
					const Vector2 hi = Vector2((x + 1) * TILE - 1, (y + 1) * TILE - 1) * pitch;
					const float near_sq = disk.center.distance_squared_to(disk.center.clamp(lo, hi)) * disk.inverse_square;
					if (near_sq >= largest * largest || (!bin.items.is_empty() && near_sq >= bin.upper)) {
						continue;
					}
					const float far_sq = (disk.center - lo).abs().max((disk.center - hi).abs()).length_squared() * disk.inverse_square;
					if (bin.items.is_empty()) {
						active.push_back(index);
						bin.upper = far_sq;
					} else {
						bin.upper = MIN(bin.upper, far_sq);
					}
					bin.items.push_back({ stop, near_sq });
				}
			}
			++stop;
		}
		for (int index : active) {
			Bin &bin = tiles[index];
			const int x0 = (index % stride) * TILE;
			const int y0 = (index / stride) * TILE;
			const int x1 = MIN(x0 + TILE, p_size.x);
			const int y1 = MIN(y0 + TILE, p_size.y);
			float nearest[TILE * TILE];
			for (float &d : nearest) {
				d = largest * largest;
			}
			for (const Candidate &item : bin.items) {
				if (item.minimum > bin.upper) {
					continue;
				}
				const Footprint &disk = stamps[item.index];
				const int left = MAX(x0, disk.first.x);
				const int right = MIN(x1, disk.last.x + 1);
				const int top = MAX(y0, disk.first.y);
				const int bottom = MIN(y1, disk.last.y + 1);
				samples_left -= (right - left) * (bottom - top);
				if (samples_left < 0) {
					return fail_footprint("Too many overlapping ground profiles. Reduce the number of rules in this partition.");
				}
				for (int y = top; y < bottom; ++y) {
					const float dy = y * pitch.y - disk.center.y;
					float *row = nearest + (y - y0) * TILE;
					for (int x = left; x < right; ++x) {
						const float dx = x * pitch.x - disk.center.x;
						const float d = (dx * dx + dy * dy) * disk.inverse_square;
						row[x - x0] = MIN(row[x - x0], d);
					}
				}
			}
			bin.items.clear();
			const FastNoiseLite *noise = profile.noise.ptr();
			for (int y = y0; y < y1; ++y) {
				for (int x = x0; x < x1; ++x) {
					const float d2 = nearest[(y - y0) * TILE + x - x0];
					if (d2 >= largest * largest) {
						continue;
					}
					float alpha = profile.opacity;
					if (d2 >= smallest_core * smallest_core) {
						float outer = 1.f;
						if (noise) {
							const float n = noise->get_noise_2d(p_bounds.position.x + x * pitch.x, p_bounds.position.y + y * pitch.y);
							outer += profile.amplitude * CLAMP(n * 1.65f, -1.f, 1.f);
						}
						if (d2 >= outer * outer) {
							continue;
						}
						if (profile.falloff > 0) {
							alpha *= cubic((1.f - Math::sqrt(d2) / outer) / profile.falloff);
						}
					}
					const int amount = int(alpha * 255.f + 0.5f);
					if (amount == 0) {
						continue;
					}
					const int pixel = y * p_size.x + x;
					int residual = 127;
					for (int i = 0; i < p_channels; ++i) {
						const int numerator = channels[i][pixel] * (255 - amount) + residual;
						channels[i][pixel] = uint8_t(numerator / 255);
						residual = numerator % 255;
					}
					channels[profile.channel][pixel] += amount;
					changed = true;
				}
			}
		}
		active.clear();
		start = stop;
	}
	Dictionary out;
	out["ok"] = true;
	if (changed) {
		TypedArray<Image> images;
		for (int i = 0; i < p_channels; ++i) {
			images.push_back(Image::create_from_data(p_size.x, p_size.y, false, Image::FORMAT_R8, buffers[i]));
		}
		out["weights"] = images;
	}
	return out;
}
#endif
