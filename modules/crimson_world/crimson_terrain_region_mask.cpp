/**************************************************************************/
/*  crimson_terrain_region_mask.cpp                                       */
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

#include "crimson_terrain_region_mask.h"

#include "crimson_region_scanline.h"

namespace {
using CrimsonRegionScanline::Axis;

struct Region {
	Ref<TerrainAutoMaterial> profile;
	PackedVector2Array polygon;
	Rect2 bounds;
	double falloff = 0;
	int priority = 0;
	int order = 0;

	// Front to back. Later entries sit on top at equal priority.
	bool operator<(const Region &p_other) const {
		return priority != p_other.priority ? priority > p_other.priority : order > p_other.order;
	}
};

Vector<Region> collect_regions(const Array &p_regions, const Rect2 &p_bounds) {
	Vector<Region> regions;
	for (int i = 0; i < p_regions.size(); ++i) {
		if (p_regions[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		const Dictionary entry = p_regions[i];
		Region region;
		region.profile = entry.get("profile", Variant());
		const Variant points = entry.get("polygon", Variant());
		if (region.profile.is_null() || points.get_type() != Variant::PACKED_VECTOR2_ARRAY) {
			continue;
		}
		region.polygon = points;
		region.order = i;
		region.priority = entry.get("priority", 0);
		region.falloff = entry.get("falloff", 0.0);
		if (region.polygon.size() < 3 || !Math::is_finite(region.falloff) || region.falloff < 0.0) {
			continue;
		}
		Rect2 bounds(region.polygon[0], Vector2());
		bool valid = true;
		for (const Vector2 &point : region.polygon) {
			if (!point.is_finite()) {
				valid = false;
				break;
			}
			bounds.expand_to(point);
		}
		region.bounds = bounds.grow(region.falloff);
		if (valid && bounds.has_area() && region.bounds.intersects(p_bounds, true)) {
			regions.push_back(region);
		}
	}
	regions.sort();
	return regions;
}
} // namespace

Vector<Ref<Image>> rasterize_crimson_region_weights(const Array &p_regions, const Rect2 &p_bounds, Vector<Ref<TerrainAutoMaterial>> &r_profiles, Vector4 &r_uv) {
	r_profiles.clear();
	r_uv = Vector4();
	if (!p_bounds.is_finite() || !p_bounds.has_area()) {
		return {};
	}
	const Vector<Region> regions = collect_regions(p_regions, p_bounds);
	if (regions.is_empty()) {
		return {};
	}

	// Adjacent partitions include both endpoints. They evaluate the same
	// world-space samples at the join, even with negative world coordinates.
	const Axis x_axis(p_bounds.position.x, p_bounds.size.x);
	const Axis z_axis(p_bounds.position.y, p_bounds.size.y);
	const int width = x_axis.count;
	const int height = z_axis.count;
	r_uv = Vector4(1.0 / (width * x_axis.pitch), 1.0 / (height * z_axis.pitch), 0.5 / width, 0.5 / height);

	Vector<Vector<uint8_t>> channels;
	Vector<double> distances;
	distances.resize(width);
	double *distance = distances.ptrw();
	Vector<double> crossings;
	Vector<uint8_t> remainder;
	remainder.resize(width * height);
	remainder.fill(255);
	uint8_t *remaining = remainder.ptrw();
	int uncovered = width * height;
	for (const Region &region : regions) {
		if (!uncovered) {
			break;
		}
		const int left = x_axis.first(region.bounds.position.x);
		const int right = x_axis.last(region.bounds.get_end().x);
		const int top = z_axis.first(region.bounds.position.y);
		const int bottom = z_axis.last(region.bounds.get_end().y);
		if (left > right || top > bottom) {
			continue;
		}
		crossings.resize(region.polygon.size());
		const int layer = r_profiles.find(region.profile);
		uint8_t *output = layer >= 0 ? channels.write[layer].ptrw() : nullptr;
		for (int z = top; z <= bottom; ++z) {
			std::fill(distance + left, distance + right + 1, -1.0);
			CrimsonRegionScanline::rasterize_row(region.polygon, region.falloff, x_axis, z_axis.position(z), left, right, distance, crossings.ptrw());
			for (int x = left; x <= right; ++x) {
				const int index = z * width + x;
				if (!remaining[index] || distance[x] < 0.0) {
					continue;
				}
				const int contribution = CrimsonRegionScanline::contribution(remaining[index], distance[x], region.falloff);
				if (contribution == 0) {
					continue;
				}
				if (!output) {
					// Bounds tests alone would retain profiles for empty
					// concavities and fully occluded regions.
					r_profiles.push_back(region.profile);
					channels.push_back(Vector<uint8_t>());
					Vector<uint8_t> &channel = channels.write[channels.size() - 1];
					channel.resize_initialized(width * height);
					output = channel.ptrw();
				}
				output[index] += contribution;
				remaining[index] -= contribution;
				uncovered -= remaining[index] == 0;
			}
		}
	}
	Vector<Ref<Image>> images;
	for (const Vector<uint8_t> &channel : channels) {
		images.push_back(Image::create_from_data(width, height, false, Image::FORMAT_R8, channel));
	}
	return images;
}

CrimsonRegionMask build_crimson_region_mask(const Array &p_regions, const Rect2 &p_bounds) {
	CrimsonRegionMask mask;
	Vector<Ref<Image>> images = rasterize_crimson_region_weights(p_regions, p_bounds, mask.profiles, mask.uv);
	if (!images.is_empty()) {
		mask.weights.instantiate();
		const Error error = mask.weights->create_from_images(images);
		ERR_FAIL_COND_V(error != OK, CrimsonRegionMask());
	}
	return mask;
}
