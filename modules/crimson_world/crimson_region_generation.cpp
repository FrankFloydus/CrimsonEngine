/**************************************************************************/
/*  crimson_region_generation.cpp                                       */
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
#include "crimson_region_conditions.h"
#include "crimson_region_field.h"
#include "crimson_region_noise.h"
#include "crimson_region_scanline.h"

#include "core/io/image.h"
#include "core/templates/hashfuncs.h"
#include "core/variant/typed_array.h"

namespace {
using CrimsonRegionNoise::noise;
using CrimsonRegionScanline::Axis;

struct Area {
	PackedVector2Array polygon;
	int left, right, top, bottom;
};

using CrimsonRegionField::HeightField;
using CrimsonRegionField::TerrainSample;
using CrimsonRegionFalloff::Mode;

// One scanline window per active rule, local to this generation pass.
// A gap or a long row discards cached samples without affecting the result.
struct EdgeRow {
	double z = Math::INF;
	double start = 0;
	int count = 0;
	uint8_t values[2048];
};

struct TextureRule {
	mutable Vector<EdgeRow> edge_rows;
	int layer;
	int parent;
	double height_min, height_max;
	double slope_min, slope_max;
	double height_falloff, slope_falloff;
	Mode height_mode, slope_mode;
	double edge_softness;
	double grade_min, grade_max;
	float density;
	double frequency;
	uint32_t seed;
	Ref<CrimsonRegionConditionPlan> conditions;
	bool explicit_distribution = false;

	static double slope(const TerrainSample &p_sample) {
		return Math::rad_to_deg(Math::atan(Math::sqrt(p_sample.grade_squared)));
	}

	// Use distance to the nearer active limit, so overlapping ramps never
	// amplify each other and even a zero-length interval has a finite peak.
	double slope_factor(const TerrainSample &p_sample) const {
		if (!slope_falloff) {
			return p_sample.grade_squared >= grade_min && p_sample.grade_squared <= grade_max;
		}
		const double angle = slope(p_sample);
		return CrimsonRegionFalloff::ramp(MIN(slope_min > 0 ? angle - slope_min : Math::INF, slope_max < 90 ? slope_max - angle : Math::INF), slope_falloff, slope_mode);
	}

	double height_factor(double p_height) const {
		if (!height_falloff) {
			return p_height >= height_min && p_height <= height_max;
		}
		return CrimsonRegionFalloff::ramp(MIN(height_min > -1000000 ? p_height - height_min : Math::INF, height_max < 1000000 ? height_max - p_height : Math::INF), height_falloff, height_mode);
	}

	double selected(int p_term, const TerrainSample &p_sample, double p_x, double p_z) const {
		if (p_term == -1) {
			return slope_factor(p_sample);
		}
		if (p_term == -3) {
			return height_factor(p_sample.height);
		}
		return conditions.is_valid() ? conditions->selected(p_term, Vector2(p_x, p_z), p_sample.height, conditions->needs_slope() ? slope(p_sample) : 0.0) : 1.0;
	}

	// Filter the rule's own coverage before allocating its share. Neighbours
	// cannot borrow weight from another parent or another geographic region.
	int filtered_take(int p_available, const TerrainSample &p_sample, double p_x, double p_z, bool p_base,
			const HeightField &p_field, double p_origin_x, double p_origin_z) const {
		if (!p_available || !edge_softness || !density) {
			return take(p_available, p_sample, p_x, p_z, p_base);
		}
		double ceiling = 1.0;
		if (height_mode == Mode::INSIDE && height_falloff) {
			ceiling *= height_factor(p_sample.height);
		}
		if (slope_mode == Mode::INSIDE && slope_falloff) {
			ceiling *= slope_factor(p_sample);
		}
		if (conditions.is_valid() && conditions->has_inside_falloff()) {
			ceiling *= conditions->sample(Vector2(p_x, p_z), p_sample.height, conditions->needs_slope() ? slope(p_sample) : 0.0, -1.0);
		}
		if (ceiling <= 0.0) {
			return 0;
		}

		// Triangular weights on a world-aligned lattice. Each axis sums to
		// nine. Adjacent partitions and preview resolutions share the taps.
		const double step = edge_softness / 3.0;
		const double x = p_x / step;
		const double z = p_z / step;
		if (!(Math::abs(x) < 4e15 && Math::abs(z) < 4e15)) {
			return take(p_available, p_sample, p_x, p_z, p_base);
		}
		const double ix = Math::floor(x);
		const double iz = Math::floor(z);
		if (edge_rows.is_empty()) {
			edge_rows.resize(8);
		}
		EdgeRow *rows = edge_rows.ptrw();
		const bool need_slope = slope_min > 0 || slope_max < 90 || (conditions.is_valid() && conditions->needs_slope());
		double sum = 0;
		for (int j = -2; j <= 3; ++j) {
			EdgeRow &row = rows[uint64_t(int64_t(iz) + j) & 7];
			double offset = ix - 2 - row.start;
			if (row.z != iz + j || offset < 0 || offset > row.count || offset + 6 > 2048) {
				row.z = iz + j;
				row.start = ix - 2;
				row.count = 0;
				offset = 0;
			}
			const int end = int(offset) + 6;
			if (row.count < end) {
				const double wz = row.z * step;
				const double gz = CLAMP(p_field.padding + (wz - p_origin_z) * p_field.samples_per_metre_z, 0.0, double(p_field.depth - 1));
				for (; row.count < end; ++row.count) {
					const double wx = (row.start + row.count) * step;
					const double gx = CLAMP(p_field.padding + (wx - p_origin_x) * p_field.samples_per_metre_x, 0.0, double(p_field.width - 1));
					row.values[row.count] = take(255, p_field.at(gx, gz, need_slope), wx, wz, p_base);
				}
			}
			const uint8_t *v = row.values + int(offset);
			const int left = v[0] + 2 * v[1] + 3 * v[2] + 2 * v[3] + v[4];
			const int right = v[1] + 2 * v[2] + 3 * v[3] + 2 * v[4] + v[5];
			sum += Math::lerp(double(left), double(right), x - ix) * (3.0 - Math::abs(j - (z - iz)));
		}
		return int(p_available * MIN(ceiling, sum / (81 * 255)) + 0.5);
	}

	int take(int p_available, const TerrainSample &p_sample, double p_x, double p_z, bool p_base) const {
		if (!p_available || density == 0) {
			return 0;
		}
		const double limits = height_factor(p_sample.height) * slope_factor(p_sample);
		if (limits <= 0.0) {
			return 0;
		}
		if (conditions.is_valid()) {
			const double factor = conditions->sample(Vector2(p_x, p_z), p_sample.height, conditions->needs_slope() ? slope(p_sample) : 0.0, -1.0);
			if (factor <= 0.0) {
				return 0;
			}
			if (explicit_distribution) {
				return int(p_available * factor * (p_base ? 1.0 : density) * limits + 0.5);
			}
			p_available = int(p_available * factor + 0.5);
		}
		if (p_base || density == 1) {
			return int(p_available * limits + 0.5);
		}
		// Clustering changes the patch size in metres. A second octave breaks
		// up long boundaries. Remap the bell-shaped noise towards uniform
		// ranks before comparing with the requested density.
		const double x = p_x * frequency;
		const double z = p_z * frequency;
		const float pattern = 0.80f * noise(x, z, seed) + 0.20f * noise(x * 3.71, z * 3.71, seed ^ 0xb5297a4dU);
		const float rank = Math::smoothstep(0.085f, 0.915f, pattern);
		const float softness = MIN(0.12f, MIN(density, 1.0f - density));
		const float factor = 1.0f - Math::smoothstep(density - softness, density + softness, rank);
		return limits == 1.0 ? int(p_available * factor + 0.5f) : int(p_available * factor * limits + 0.5);
	}
};

struct GenerationRegion {
	Vector<Area> areas;
	Vector<TextureRule> rules;
	double falloff;
	int priority, order;
	bool needs_slope = false;
	int inspected_rule = -1;
	int inspected_term = -1;

	bool operator<(const GenerationRegion &p_other) const {
		return priority != p_other.priority ? priority > p_other.priority : order > p_other.order;
	}
};

struct Output {
	PackedByteArray data;
	uint8_t *pixels = nullptr;
};

// Allocated only for the requested rule. Keep provenance here before
// contributions to an identical material path are merged into one channel.
struct Diagnostic {
	enum Channel { SELECTED, COMBINED, RESULT, AVAILABLE, COUNT };
	Output channels[COUNT];

	bool allocate(int p_pixels) {
		for (Output &channel : channels) {
			if (channel.data.resize_initialized(p_pixels) != OK) {
				return false;
			}
			channel.pixels = channel.data.ptrw();
		}
		return true;
	}

	Dictionary images(Vector2i p_resolution) const {
		const char *names[] = { "selected", "combined", "result", "available" };
		Dictionary result;
		for (int i = 0; i < COUNT; ++i) {
			result[names[i]] = Image::create_from_data(p_resolution.x, p_resolution.y, false, Image::FORMAT_R8, channels[i].data);
		}
		// The combined channel already contains the amount transferred
		// before descendants. Share the immutable image at full resolution.
		result["transferred"] = result["combined"];
		return result;
	}

	void transfer(int p_index, int p_available, int p_amount) {
		channels[AVAILABLE].pixels[p_index] = p_available;
		channels[COMBINED].pixels[p_index] = p_amount;
	}
};

bool read_polygon(const Variant &p_input, PackedVector2Array &r_polygon) {
	if (p_input.get_type() == Variant::PACKED_VECTOR2_ARRAY) {
		r_polygon = p_input;
	} else if (p_input.get_type() == Variant::ARRAY) {
		const Array points = p_input;
		for (const Variant &point : points) {
			if (point.get_type() == Variant::VECTOR2) {
				r_polygon.push_back(point);
			} else if (point.get_type() == Variant::ARRAY) {
				const Array pair = point;
				if (pair.size() != 2 || !pair[0].is_num() || !pair[1].is_num()) {
					return false;
				}
				r_polygon.push_back(Vector2(pair[0], pair[1]));
			} else {
				return false;
			}
		}
	}
	return r_polygon.size() >= 3;
}

double read_number(const Dictionary &p_row, const StringName &p_key, double p_default) {
	const Variant value = p_row.get(p_key, p_default);
	return value.is_num() ? double(value) : Math::NaN;
}

double grade_squared(double p_degrees) {
	if (p_degrees >= 90.0) {
		return Math::INF;
	}
	const double grade = Math::tan(Math::deg_to_rad(MAX(0.0, p_degrees)));
	return grade * grade;
}

bool parse_rule(const Dictionary &p_row, GenerationRegion &r_region, uint32_t p_seed, PackedStringArray &r_paths) {
	const Variant material = p_row.get("material", Variant());
	if (material.get_type() != Variant::STRING || String(material).strip_edges().is_empty()) {
		return false;
	}
	const double parent = read_number(p_row, "parent", -1);
	const double density = read_number(p_row, "density", 100);
	const double clustering = read_number(p_row, "clustering", 0);
	const double slope_min = read_number(p_row, "slope_min", 0);
	const double slope_max = read_number(p_row, "slope_max", 90);
	TextureRule rule;
	rule.slope_min = slope_min;
	rule.slope_max = slope_max;
	rule.slope_falloff = read_number(p_row, "slope_falloff", 0);
	rule.height_falloff = read_number(p_row, "height_falloff", 0);
	rule.edge_softness = read_number(p_row, "edge_softness", 0);
	if (!CrimsonRegionFalloff::parse_mode(p_row.get("height_falloff_mode", "centered"), rule.height_mode) ||
			!CrimsonRegionFalloff::parse_mode(p_row.get("slope_falloff_mode", "centered"), rule.slope_mode) ||
			!(rule.edge_softness >= 0.0 && rule.edge_softness <= 10.0)) {
		return false;
	}
	rule.height_min = read_number(p_row, "height_min", -3.5e38);
	rule.height_max = read_number(p_row, "height_max", 3.5e38);
	if (!(parent >= -1 && parent < r_region.rules.size() && parent == Math::floor(parent)) ||
			(parent >= 0 && r_region.rules[int(parent)].parent != -1) ||
			!(density >= 0 && density <= 100 && clustering >= 0 && clustering <= 100) ||
			!(slope_min >= 0 && slope_min <= slope_max && slope_max <= 90) ||
			!Math::is_finite(rule.slope_falloff) || rule.slope_falloff < 0 ||
			!Math::is_finite(rule.height_falloff) || rule.height_falloff < 0 ||
			!Math::is_finite(rule.height_min) || !Math::is_finite(rule.height_max) || rule.height_min > rule.height_max) {
		return false;
	}
	const String path = material;
	rule.layer = r_paths.find(path);
	if (rule.layer < 0) {
		rule.layer = r_paths.size();
		r_paths.push_back(path);
	}
	rule.parent = int(parent);
	rule.density = float(density / 100.0);
	rule.frequency = 1.0 / (1.5 + 0.00305 * clustering * clustering);
	rule.seed = hash_fmix32(p_seed ^ path.hash() ^ uint32_t(r_region.rules.size()) * 0x27d4eb2dU);
	// Compare squared gradients with precomputed thresholds, avoiding
	// trigonometry per pixel. Include both ends even at 45 degrees.
	rule.grade_min = grade_squared(slope_min - 1e-6);
	rule.grade_max = grade_squared(slope_max + 1e-6);
	if (slope_min == 0 && slope_max == 90) {
		rule.slope_falloff = 0;
	}
	r_region.needs_slope |= slope_min > 0 || slope_max < 90;
	r_region.rules.push_back(rule);
	return true;
}

String parse_region(const Array &p_rows, const Dictionary &p_row, int p_order, const Axis &p_x, const Axis &p_z, Vector<GenerationRegion> &r_regions, PackedStringArray &r_paths) {
	if (!bool(p_row.get("enabled", true)) || !bool(p_row.get("terrain_enabled", true))) {
		return String();
	}
	const Variant textures = p_row.get("textures", Array());
	const Variant areas = p_row.get("areas", Array());
	if (textures.get_type() != Variant::ARRAY || areas.get_type() != Variant::ARRAY) {
		return "Expected arrays of textures and additional areas.";
	}
	const Array rules = textures;
	if (rules.is_empty()) {
		return String();
	}
	GenerationRegion region;
	region.order = p_order;
	region.inspected_rule = p_row.get("_inspect_texture", -1);
	region.inspected_term = p_row.get("_inspect_term", -1);
	if (region.inspected_rule < -1 || region.inspected_rule >= rules.size()) {
		return "Invalid diagnostic texture index.";
	}
	const double priority = read_number(p_row, "priority", 0);
	const double seed = read_number(p_row, "seed", 0);
	region.falloff = read_number(p_row, "falloff", 0);
	if (!Math::is_finite(region.falloff) || region.falloff < 0 || region.falloff > 1e30 ||
			!(priority >= INT32_MIN && priority <= INT32_MAX && priority == Math::floor(priority)) ||
			!(seed >= INT32_MIN && seed <= UINT32_MAX && seed == Math::floor(seed))) {
		return "Invalid priority, seed or falloff.";
	}
	region.priority = int(priority);
	const Array extra = areas;
	for (int i = -1; i < extra.size(); ++i) {
		Area area;
		if (!read_polygon(i < 0 ? p_row.get("points", Variant()) : extra[i], area.polygon)) {
			return "Each area needs at least three X/Z points.";
		}
		Rect2 bounds(area.polygon[0], Vector2());
		for (const Vector2 &point : area.polygon) {
			if (!point.is_finite()) {
				return "Invalid area coordinates.";
			}
			bounds.expand_to(point);
		}
		if (!bounds.has_area() || !bounds.is_finite()) {
			return "An area has zero or invalid dimensions.";
		}
		area.left = p_x.first(bounds.position.x - region.falloff);
		area.right = p_x.last(bounds.get_end().x + region.falloff);
		area.top = p_z.first(bounds.position.y - region.falloff);
		area.bottom = p_z.last(bounds.get_end().y + region.falloff);
		if (area.left <= area.right && area.top <= area.bottom) {
			region.areas.push_back(area);
		}
	}
	const String id = p_row.get("id", String());
	const uint32_t region_seed = hash_fmix32(uint32_t(int64_t(seed)) ^ id.hash());
	bool active = false;
	for (int i = 0; i < rules.size(); ++i) {
		if (rules[i].get_type() != Variant::DICTIONARY || !parse_rule(rules[i], region, region_seed, r_paths)) {
			return vformat("Texture %d has an invalid material, range or parent.", i + 1);
		}
		const Dictionary row = rules[i];
		if (row.has("conditions") || row.has("influences") || row.has("distribution")) {
			const Dictionary plan = CrimsonRegionConditionPlan::prepare(p_rows, p_order, i, false, Rect2(), Dictionary(), Dictionary());
			if (!bool(plan["ok"])) {
				return vformat("Texture %d: %s", i + 1, plan["error"]);
			}
			TextureRule &rule = region.rules.write[i];
			rule.conditions = plan["plan"];
			rule.explicit_distribution = row.has("distribution");
			region.needs_slope |= rule.conditions->needs_slope();
		}
		active |= region.rules[i].parent == -1 && region.rules[i].density > 0;
	}
	if ((active && !region.areas.is_empty()) || region.inspected_rule >= 0) {
		r_regions.push_back(region);
	}
	return String();
}

bool write_sample(const GenerationRegion &p_region, const HeightField &p_field, double p_origin_x, double p_origin_z, const TerrainSample &p_sample, double p_x, double p_z, int p_budget, int p_index, int p_pixels, int *r_amounts, Output *r_outputs, Diagnostic &r_diagnostic) {
	const TextureRule *rules = p_region.rules.ptr();
	const int count = p_region.rules.size();
	// Later matching parents take precedence. An eligible first parent
	// catches the remainder, so density zero still switches it off.
	for (int i = count - 1; i >= 0; --i) {
		if (rules[i].parent < 0) {
			r_amounts[i] = rules[i].filtered_take(p_budget, p_sample, p_x, p_z, i == 0, p_field, p_origin_x, p_origin_z);
			if (i == p_region.inspected_rule) {
				r_diagnostic.transfer(p_index, p_budget, r_amounts[i]);
			}
			p_budget -= r_amounts[i];
		}
	}
	// A child consumes only its parent's actual contribution. Siblings
	// cannot spill into a different surface, even after byte quantization.
	for (int i = count - 1; i >= 0; --i) {
		const int parent = rules[i].parent;
		if (parent >= 0) {
			r_amounts[i] = rules[i].filtered_take(r_amounts[parent], p_sample, p_x, p_z, false, p_field, p_origin_x, p_origin_z);
			if (i == p_region.inspected_rule) {
				r_diagnostic.transfer(p_index, r_amounts[parent], r_amounts[i]);
			}
			r_amounts[parent] -= r_amounts[i];
		}
	}
	if (p_region.inspected_rule >= 0) {
		r_diagnostic.channels[Diagnostic::RESULT].pixels[p_index] = r_amounts[p_region.inspected_rule];
	}
	for (int i = 0; i < count; ++i) {
		if (r_amounts[i] == 0) {
			continue;
		}
		Output &output = r_outputs[rules[i].layer];
		if (!output.pixels) {
			if (output.data.resize_initialized(p_pixels) != OK) {
				return false;
			}
			output.pixels = output.data.ptrw();
		}
		output.pixels[p_index] += r_amounts[i];
	}
	return true;
}

bool generate(const Vector<GenerationRegion> &p_regions, const Axis &p_x, const Axis &p_z, const HeightField &p_field, Output *r_outputs, Diagnostic &r_diagnostic) {
	if (p_regions.is_empty()) {
		return true;
	}
	int max_points = 0;
	int max_rules = 0;
	for (const GenerationRegion &region : p_regions) {
		max_rules = MAX(max_rules, region.rules.size());
		if (region.inspected_rule >= 0) {
			if (!r_diagnostic.allocate(p_x.count * p_z.count)) {
				return false;
			}
			// A continuous getter is meaningful outside the region too, and
			// even under a higher-priority region that consumes all coverage.
			const TextureRule &rule = region.rules[region.inspected_rule];
			const Vector2i size(p_x.count, p_z.count);
			uint8_t *selected = r_diagnostic.channels[Diagnostic::SELECTED].pixels;
			for (int z = 0; z < size.y; ++z) {
				for (int x = 0; x < size.x; ++x) {
					const TerrainSample sample = p_field.evaluate(x, z, size, region.needs_slope);
					selected[z * size.x + x] = uint8_t(255 * rule.selected(region.inspected_term, sample, p_x.position(x), p_z.position(z)) + 0.5);
				}
			}
		}
		for (const Area &area : region.areas) {
			max_points = MAX(max_points, area.polygon.size());
		}
	}
	// Only the nonempty R8 output channels need full-sized storage.
	Vector<double> distances;
	Vector<double> crossings;
	Vector<int> amounts;
	Vector<uint8_t> remainder;
	if (distances.resize(p_x.count) != OK || remainder.resize(p_x.count) != OK ||
			crossings.resize(max_points) != OK || amounts.resize(max_rules) != OK) {
		return false;
	}
	double *distance = distances.ptrw();
	double *intersections = crossings.ptrw();
	int *shares = amounts.ptrw();
	uint8_t *remaining = remainder.ptrw();
	const Vector2i resolution(p_x.count, p_z.count);
	for (int z = 0; z < p_z.count; ++z) {
		std::fill(remaining, remaining + p_x.count, 255);
		int uncovered = p_x.count;
		const double world_z = p_z.position(z);
		for (const GenerationRegion &region : p_regions) {
			int left = p_x.count;
			int right = -1;
			for (const Area &area : region.areas) {
				if (z >= area.top && z <= area.bottom) {
					left = MIN(left, area.left);
					right = MAX(right, area.right);
				}
			}
			if (left > right) {
				continue;
			}
			// A region's areas form a union, including their outer fades.
			// Overlapping contours must never count the same shoulder twice.
			std::fill(distance + left, distance + right + 1, -1.0);
			for (const Area &area : region.areas) {
				if (z >= area.top && z <= area.bottom) {
					CrimsonRegionScanline::rasterize_row(area.polygon, region.falloff, p_x, world_z, area.left, area.right, distance, intersections);
				}
			}
			for (int x = left; x <= right; ++x) {
				if (!remaining[x] || distance[x] < 0) {
					continue;
				}
				const int coverage = CrimsonRegionScanline::contribution(remaining[x], distance[x], region.falloff);
				if (!coverage) {
					continue;
				}
				const TerrainSample sample = p_field.evaluate(x, z, resolution, region.needs_slope);
				if (!write_sample(region, p_field, p_x.start, p_z.start, sample, p_x.position(x), world_z, coverage, z * p_x.count + x, p_x.count * p_z.count, shares, r_outputs, r_diagnostic)) {
					return false;
				}
				remaining[x] -= coverage;
				uncovered -= remaining[x] == 0;
			}
			if (!uncovered) {
				break;
			}
		}
	}
	return true;
}

Dictionary failure(const String &p_error) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_error;
	result["weights"] = TypedArray<Image>();
	result["paths"] = PackedStringArray();
	result["uv"] = Vector4();
	return result;
}
} // namespace

Dictionary generate_crimson_region_textures(const Array &p_regions, const Rect2 &p_bounds, const PackedFloat32Array &p_heights, Vector2i p_size, Vector2i p_resolution, int p_padding) {
	if (!p_bounds.is_finite() || !p_bounds.has_area() ||
			MAX(p_bounds.position.abs().x, p_bounds.position.abs().y) > 1e18 || MAX(p_bounds.size.x, p_bounds.size.y) > 1e18) {
		return failure("Expected positive, finite terrain bounds in metres.");
	}
	if (p_size.x < 2 || p_size.y < 2 || int64_t(p_size.x) * p_size.y > INT32_MAX) {
		return failure("Expected a height grid including both endpoints.");
	}
	if (p_padding == -1) {
		p_padding = int64_t(p_size.x + 2) * (p_size.y + 2) == p_heights.size() ? 1 : 0;
	}
	if (p_padding < 0 || p_padding > Image::MAX_WIDTH || p_heights.size() > INT32_MAX ||
			int64_t(p_size.x + 2 * p_padding) * (p_size.y + 2 * p_padding) != p_heights.size()) {
		return failure("Heights must match the source grid and its border.");
	}
	if (p_resolution.x < 2 || p_resolution.y < 2 || p_resolution.x > Image::MAX_WIDTH || p_resolution.y > Image::MAX_HEIGHT ||
			int64_t(p_resolution.x) * p_resolution.y > Image::MAX_PIXELS) {
		return failure("Invalid output texture resolution.");
	}
	for (float h : p_heights) {
		if (!Math::is_finite(h)) {
			return failure("Heights must be finite.");
		}
	}
	const Axis x(p_bounds.position.x, p_bounds.size.x, p_resolution.x);
	const Axis z(p_bounds.position.y, p_bounds.size.y, p_resolution.y);
	Vector<GenerationRegion> regions;
	PackedStringArray paths;
	for (int i = 0; i < p_regions.size(); ++i) {
		if (p_regions[i].get_type() != Variant::DICTIONARY) {
			return failure(vformat("Expected a dictionary for region %d.", i + 1));
		}
		const String error = parse_region(p_regions, p_regions[i], i, x, z, regions, paths);
		if (!error.is_empty()) {
			return failure(vformat("Region %d: %s", i + 1, error));
		}
	}
	regions.sort();
	const HeightField field{ p_heights.ptr(), p_size.x + 2 * p_padding, p_size.y + 2 * p_padding, p_padding,
		double(p_size.x - 1) / p_bounds.size.x, double(p_size.y - 1) / p_bounds.size.y };
	Vector<Output> outputs;
	Diagnostic diagnostic;
	if (outputs.resize(paths.size()) != OK || !generate(regions, x, z, field, outputs.ptrw(), diagnostic)) {
		return failure("Could not allocate generated texture weights.");
	}
	TypedArray<Image> weights;
	PackedStringArray used;
	for (int i = 0; i < paths.size(); ++i) {
		if (outputs[i].pixels) {
			weights.push_back(Image::create_from_data(p_resolution.x, p_resolution.y, false, Image::FORMAT_R8, outputs[i].data));
			used.push_back(paths[i]);
		}
	}
	Dictionary result;
	if (diagnostic.channels[Diagnostic::SELECTED].pixels) {
		result["diagnostic"] = diagnostic.images(p_resolution);
	}
	result["ok"] = true;
	result["error"] = String();
	result["weights"] = weights;
	result["paths"] = used;
	result["uv"] = Vector4(1.0 / (x.count * x.pitch), 1.0 / (z.count * z.pitch), 0.5 / x.count, 0.5 / z.count);
	return result;
}
#endif
