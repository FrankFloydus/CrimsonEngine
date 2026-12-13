#include "crimson_terrain.h"
#include "crimson_landscape_brush_settings.h"

#include "core/object/class_db.h"
#include "core/templates/hashfuncs.h"

#ifdef TOOLS_ENABLED
#include "thirdparty/kissfft/tools/kiss_fftnd.h"

#include <cmath>
#include <cstdlib>
#include <memory>
#endif

namespace {
constexpr int MAX_SIMULATION_SAMPLES = 2 * 1024 * 1024;
constexpr int MAX_SIMULATION_ITERATIONS = 64;
constexpr Vector2i NEIGHBORS[] = {
	Vector2i(-1, 0), Vector2i(1, 0), Vector2i(0, -1), Vector2i(0, 1),
	Vector2i(-1, -1), Vector2i(1, -1), Vector2i(-1, 1), Vector2i(1, 1),
};

real_t noise_corner(int p_x, int p_z, uint32_t p_seed) {
	const uint32_t hash = hash_fmix32(uint32_t(p_x) * 0x45d9f3bU ^ uint32_t(p_z) * 0xc2b2ae35U ^ p_seed);
	return real_t(hash & 0xffffffU) * (real_t(2.0) / 16777215.0) - real_t(1.0);
}

real_t continuous_noise(Vector2 p_position, uint32_t p_seed) {
	const Vector2 base = p_position.floor();
	const Vector2 fraction = p_position - base;
	const Vector2 fade = fraction * fraction * fraction * (fraction * (fraction * 6.0 - Vector2(15, 15)) + Vector2(10, 10));
	const Vector2i cell(base);
	const real_t top = Math::lerp(noise_corner(cell.x, cell.y, p_seed), noise_corner(cell.x + 1, cell.y, p_seed), fade.x);
	const real_t bottom = Math::lerp(noise_corner(cell.x, cell.y + 1, p_seed), noise_corner(cell.x + 1, cell.y + 1, p_seed), fade.x);
	return Math::lerp(top, bottom, fade.y);
}

real_t fractal_noise(Vector2 p_sample, real_t p_wavelength_in_samples, int p_octaves, uint32_t p_seed) {
	real_t wavelength = MAX(real_t(2.0), p_wavelength_in_samples);
	real_t amplitude = 1.0;
	real_t result = 0.0;
	real_t total = 0.0;
	for (int i = 0; i < p_octaves && wavelength >= 2.0; ++i) {
		result += continuous_noise(p_sample / wavelength, p_seed + uint32_t(i) * 0x9e3779b9U) * amplitude;
		total += amplitude;
		amplitude *= 0.5;
		wavelength *= 0.5;
	}
	return result / total;
}

void add_transfer(float *r_amounts, int p_source, const int *p_destinations, const real_t *p_weights, real_t p_total_weight, real_t p_amount) {
	r_amounts[p_source] -= p_amount;
	const real_t amount_per_weight = p_amount / p_total_weight;
	for (int n = 0; n < 8; ++n) {
		if (p_weights[n] > 0.0) {
			r_amounts[p_destinations[n]] += p_weights[n] * amount_per_weight;
		}
	}
}

#ifdef TOOLS_ENABLED
bool smooth_landscape_detail(const Rect2i &p_region, const float *p_source, int p_source_stride, real_t p_detail_scale, Vector<float> &r_filtered) {
	const int width = p_region.size.x;
	const int depth = p_region.size.y;
	const int64_t area = int64_t(width) * depth;
	if (area < 2) {
		return false;
	}
	constexpr int64_t max_samples = INT32_MAX / sizeof(kiss_fft_cpx);
	ERR_FAIL_COND_V(area > max_samples, false);

	// Match Landscape's float transform and normalize once after the inverse.
	// Changing the transform's precision can change a quantized height by one unit.
	const int dimensions[] = { depth, width };
	using Plan = std::unique_ptr<kiss_fftnd_state, decltype(&std::free)>;
	const Plan forward(kiss_fftnd_alloc(dimensions, 2, 0, nullptr, nullptr), &std::free);
	const Plan inverse(kiss_fftnd_alloc(dimensions, 2, 1, nullptr, nullptr), &std::free);
	ERR_FAIL_COND_V(!forward || !inverse, false);

	Vector<kiss_fft_cpx> source;
	Vector<kiss_fft_cpx> frequencies;
	ERR_FAIL_COND_V(source.resize(area) != OK || frequencies.resize(area) != OK || r_filtered.resize(area) != OK, false);
	kiss_fft_cpx *input = source.ptrw();
	kiss_fft_cpx *spectrum = frequencies.ptrw();
	for (int z = 0; z < depth; ++z) {
		for (int x = 0; x < width; ++x) {
			input[z * width + x] = { p_source[z * p_source_stride + x], 0.0f };
		}
	}
	kiss_fftnd(forward.get(), input, spectrum);

	const float frequency_radius = MIN(width, depth) * (1.0f - CLAMP(float(p_detail_scale), 0.0f, 0.99f));
	const float radius_squared = frequency_radius * frequency_radius;
	for (int z = 0; z < depth; ++z) {
		const int64_t frequency_z = z < depth / 2 ? z : z - depth;
		for (int x = 0; x < width; ++x) {
			const int64_t frequency_x = x < width / 2 ? x : x - width;
			const float distance_squared = frequency_x * frequency_x + frequency_z * frequency_z;
			const float gain = 1.0f / (1.0f + distance_squared / radius_squared);
			kiss_fft_cpx &frequency = spectrum[z * width + x];
			frequency.r *= gain;
			frequency.i *= gain;
		}
	}
	kiss_fftnd(inverse.get(), spectrum, input);

	const float normalization = float(area);
	float *filtered = r_filtered.ptrw();
	for (int64_t index = 0; index < area; ++index) {
		filtered[index] = input[index].r / normalization;
	}
	return true;
}
#endif
} // namespace

struct Terrain::AdvancedSculptBrush {
	const Terrain *terrain = nullptr;
	Rect2i region;
	Transform3D world_from_local;
	Vector2 center;
	real_t step = 1.0;
	real_t radius = 1.0;
	real_t falloff = 1.0;
	bool single_sample = false;

	real_t weight(Vector2i p_sample) const {
		if (!terrain->_is_height_sculpt_sample_allowed(p_sample)) {
			return 0.0;
		}
		const Vector2 offset = single_sample ? Vector2() : Vector2(p_sample) - center;
		return terrain->_sculpt_brush_sample_weight(offset, p_sample, radius, falloff);
	}

	Error copy_brush_samples(int p_width, const float *p_terrain, Vector<float> &r_heights, Vector<float> &r_weights) const {
		const int area = region.get_area();
		if (r_heights.resize(area) != OK || r_weights.resize(area) != OK) {
			return ERR_OUT_OF_MEMORY;
		}
		float *brush_heights = r_heights.ptrw();
		float *weights = r_weights.ptrw();
		for (int z = 0; z < region.size.y; ++z) {
			const float *row = p_terrain + (region.position.y + z) * p_width + region.position.x;
			for (int x = 0; x < region.size.x; ++x) {
				*brush_heights++ = row[x];
				*weights++ = weight(region.position + Vector2i(x, z));
			}
		}
		return OK;
	}
};

void Terrain::_bind_advanced_sculpt_methods() {
	ClassDB::bind_method(D_METHOD("set_paint_layer_hardness", "hardness"), &Terrain::set_paint_layer_hardness);
	ClassDB::bind_method(D_METHOD("get_paint_layer_hardness"), &Terrain::get_paint_layer_hardness);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "paint_layer_hardness", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_paint_layer_hardness", "get_paint_layer_hardness");
	ADD_SIGNAL(MethodInfo("paint_layer_hardness_changed"));
	ClassDB::bind_method(D_METHOD("clay_height_brush", "global_hit", "radius", "signed_amount", "falloff"), &Terrain::clay_height_brush);
	ClassDB::bind_method(D_METHOD("smooth_height_brush_advanced", "global_hit", "radius", "strength", "falloff", "filter_radius", "preserve_detail"), &Terrain::smooth_height_brush_advanced);
	ClassDB::bind_method(D_METHOD("flatten_height_brush_advanced", "global_hit", "radius", "amount", "global_height", "falloff", "mode", "terrace_interval", "terrace_smoothness", "world_normal", "world_reference", "blend_strength"), &Terrain::flatten_height_brush_advanced, DEFVAL(Vector3(0, 1, 0)), DEFVAL(Vector2(Math::INF, Math::INF)), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("noise_height_brush", "global_hit", "radius", "amplitude", "falloff", "wavelength", "octaves", "seed", "direction"), &Terrain::noise_height_brush, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("erode_height_brush", "global_hit", "radius", "strength", "falloff", "talus_degrees", "iterations", "surface_thickness"), &Terrain::erode_height_brush, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("hydro_erode_height_brush", "global_hit", "radius", "strength", "falloff", "rainfall", "sediment_capacity", "iterations", "evaporation", "rain_wavelength", "rain_direction"), &Terrain::hydro_erode_height_brush, DEFVAL(0.35), DEFVAL(0.0), DEFVAL(0));
}

bool Terrain::_prepare_advanced_sculpt_brush(Vector3 p_hit, real_t p_radius, real_t p_falloff, AdvancedSculptBrush &r_brush) const {
	if (!_has_height_data() || !p_hit.is_finite() || !Math::is_finite(p_radius) || p_radius <= 0.0 || !Math::is_finite(p_falloff)) {
		return false;
	}
	r_brush.terrain = this;
	r_brush.world_from_local = is_inside_tree() ? get_global_transform() : get_transform();
	if (!r_brush.world_from_local.is_finite() || r_brush.world_from_local.basis.determinant() == 0.0) {
		return false;
	}
	const Vector3 local_hit = r_brush.world_from_local.affine_inverse().xform(p_hit);
	// Derive spacing from the active heightfield so these tools share the same grid as the bake.
	r_brush.step = real_t(cell_size) * cell_count.x / (_sample_width() - 1);
	r_brush.center = Vector2(local_hit.x, local_hit.z) / r_brush.step;
	r_brush.radius = p_radius / r_brush.step;
	r_brush.falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));
	if (!r_brush.center.is_finite() || !Math::is_finite(r_brush.radius) || r_brush.radius <= 0.0) {
		return false;
	}
	r_brush.region = _get_brush_samples(r_brush.center, r_brush.radius, r_brush.single_sample);
	return r_brush.region.has_area();
}

void Terrain::set_paint_layer_hardness(const Vector4 &p_hardness) {
	ERR_FAIL_COND(!p_hardness.is_finite());
	const Vector4 hardness = p_hardness.clamp(Vector4(), Vector4(1, 1, 1, 1));
	if (paint_layer_hardness != hardness) {
		paint_layer_hardness = hardness;
		emit_signal(SNAME("paint_layer_hardness_changed"));
	}
}

void Terrain::_apply_advanced_sculpt_samples(const Rect2i &p_region, const Vector<float> &p_samples, bool p_apply_region_mask) {
	DEV_ASSERT(p_region.get_area() == p_samples.size());
	const int width = _sample_width();
	const float *source = p_samples.ptr();
	const float *previous = heights.ptr();
	float *destination = nullptr;
	Vector2i first = p_region.get_end();
	Vector2i last = p_region.position - Vector2i(1, 1);
	for (int z = 0; z < p_region.size.y; ++z) {
		const int terrain_row = (z + p_region.position.y) * width + p_region.position.x;
		for (int x = 0; x < p_region.size.x; ++x) {
			const int index = terrain_row + x;
			const float value = *source++;
			const Vector2i sample = p_region.position + Vector2i(x, z);
			if (!Math::is_finite(value) || value == previous[index] ||
					!(p_apply_region_mask ? _is_height_sculpt_sample_allowed(sample) : _has_component_at_sample(sample))) {
				continue;
			}
			if (!destination) {
				_capture_height_patch(p_region);
				destination = heights.ptrw();
				previous = destination;
			}
			destination[index] = value;
			first = first.min(sample);
			last = last.max(sample);
		}
	}
	if (destination) {
		_update_changed_samples(first, last);
	}
}

void Terrain::clay_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_signed_amount, real_t p_falloff) {
	AdvancedSculptBrush brush;
	if (!Math::is_finite(p_signed_amount) || p_signed_amount == 0.0 || !_prepare_advanced_sculpt_brush(p_global_hit, p_radius, p_falloff, brush)) {
		return;
	}
	const int width = _sample_width();
	const int depth = _sample_depth();
	const float *source = heights.ptr();
	const Vector2i end = brush.region.get_end();
	Vector2 weighted_offset;
	Vector3 weighted_normal;
	double weighted_height = 0.0;
	double total = 0.0;
	for (int z = brush.region.position.y; z < end.y; ++z) {
		const int above = MAX(z - 1, 0);
		const int below = MIN(z + 1, depth - 1);
		for (int x = brush.region.position.x; x < end.x; ++x) {
			const real_t weight = brush.weight(Vector2i(x, z));
			if (weight <= 0.0) {
				continue;
			}
			const int left = MAX(x - 1, 0);
			const int right = MIN(x + 1, width - 1);
			const real_t dx = (real_t(source[z * width + right]) - source[z * width + left]) / ((right - left) * brush.step);
			const real_t dz = (real_t(source[below * width + x]) - source[above * width + x]) / ((below - above) * brush.step);
			weighted_normal += Vector3(-dx, 1, -dz).normalized() * weight;
			weighted_offset += (Vector2(x, z) - brush.center) * weight;
			weighted_height += double(source[z * width + x]) * weight;
			total += weight;
		}
	}
	if (total <= CMP_EPSILON) {
		return;
	}
	Vector3 normal = weighted_normal.normalized();
	if (normal.y <= CMP_EPSILON) {
		normal = Vector3(0, 1, 0);
	}
	const Vector2 centroid = (brush.center + weighted_offset / real_t(total)) * brush.step;
	const Basis local_from_world = brush.world_from_local.basis.inverse();
	const Vector3 world_normal = local_from_world.transposed().xform(normal).normalized();
	const Vector3 point = Vector3(centroid.x, real_t(weighted_height / total), centroid.y) + local_from_world.xform(world_normal * p_signed_amount);
	Vector<float> values;
	ERR_FAIL_COND(values.resize(brush.region.get_area()) != OK);
	float *result = values.ptrw();
	for (int z = brush.region.position.y; z < end.y; ++z) {
		for (int x = brush.region.position.x; x < end.x; ++x) {
			const real_t original = source[z * width + x];
			const real_t weight = brush.weight(Vector2i(x, z));
			const real_t clay = point.y - (normal.x * (x * brush.step - point.x) + normal.z * (z * brush.step - point.z)) / normal.y;
			const real_t target = p_signed_amount > 0.0 ? MAX(original, clay) : MIN(original, clay);
			*result++ = Math::lerp(original, target, weight);
		}
	}
	_apply_advanced_sculpt_samples(brush.region, values);
}

void Terrain::smooth_height_brush_advanced(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_filter_radius, real_t p_preserve_detail) {
	AdvancedSculptBrush brush;
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_filter_radius) || p_filter_radius <= 0.0 ||
			!Math::is_finite(p_preserve_detail) || !_prepare_advanced_sculpt_brush(p_global_hit, p_radius, p_falloff, brush)) {
		return;
	}
	const int width = _sample_width();
	const int depth = _sample_depth();
	const int filter_radius = int(CLAMP(Math::round(p_filter_radius / brush.step), real_t(1.0), real_t(MAX(width, depth))));
	const Rect2i filter_region = brush.region.grow(filter_radius).intersection(Rect2i(0, 0, width, depth));
	const int sum_width = filter_region.size.x + 1;
	Vector<double> sums;
	Vector<float> filtered;
	ERR_FAIL_COND(sums.resize(int64_t(sum_width) * (filter_region.size.y + 1)) != OK || filtered.resize(brush.region.get_area()) != OK);

	// A summed area table filters any kernel width in constant time per sample. The
	// halo comes from the original heightfield and can span neighboring streamed cells.
	double *prefix = sums.ptrw();
	for (int x = 0; x < sum_width; ++x) {
		prefix[x] = 0.0;
	}
	const float *source = heights.ptr();
	for (int z = 0; z < filter_region.size.y; ++z) {
		const float *row = source + (z + filter_region.position.y) * width + filter_region.position.x;
		const int start = (z + 1) * sum_width;
		double running_sum = 0.0;
		prefix[start] = 0.0;
		for (int x = 1; x < sum_width; ++x) {
			running_sum += row[x - 1];
			prefix[start + x] = prefix[start - sum_width + x] + running_sum;
		}
	}

	const real_t strength = MIN(p_strength, real_t(1.0));
	const real_t detail = CLAMP(p_preserve_detail, real_t(0.0), real_t(1.0));
	const real_t detail_height = brush.step * Math::lerp(real_t(4.0), real_t(0.25), detail);
	float *result = filtered.ptrw();
	const Vector2i end = brush.region.get_end();
	for (int z = brush.region.position.y; z < end.y; ++z) {
		const int top = MAX(0, z - filter_radius) - filter_region.position.y;
		const int bottom = MIN(depth, z + filter_radius + 1) - filter_region.position.y;
		for (int x = brush.region.position.x; x < end.x; ++x) {
			const real_t original = source[z * width + x];
			const real_t weight = brush.weight(Vector2i(x, z)) * strength;
			if (weight <= 0.0) {
				*result++ = original;
				continue;
			}
			const int left = MAX(0, x - filter_radius) - filter_region.position.x;
			const int right = MIN(width, x + filter_radius + 1) - filter_region.position.x;
			const double total = prefix[bottom * sum_width + right] - prefix[top * sum_width + right] -
					prefix[bottom * sum_width + left] + prefix[top * sum_width + left];
			const real_t average = total / ((right - left) * (bottom - top));
			const real_t change = average - original;
			const real_t relative_change = change / detail_height;
			const real_t retained = Math::lerp(real_t(1.0), real_t(1.0) / (real_t(1.0) + relative_change * relative_change), detail);
			*result++ = original + change * weight * retained;
		}
	}
	_apply_advanced_sculpt_samples(brush.region, filtered);
}

void Terrain::flatten_height_brush_advanced(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height, real_t p_falloff, int p_mode, real_t p_terrace_interval, real_t p_terrace_smoothness, Vector3 p_world_normal, Vector2 p_world_reference, bool p_blend_strength) {
	AdvancedSculptBrush brush;
	if (!Math::is_finite(p_amount) || p_amount <= 0.0 || !Math::is_finite(p_global_height) || !p_world_normal.is_finite() ||
			!Math::is_finite(p_terrace_interval) || !Math::is_finite(p_terrace_smoothness) || p_mode < 0 || p_mode > 4 ||
			!_prepare_advanced_sculpt_brush(p_global_hit, p_radius, p_falloff, brush)) {
		return;
	}
	real_t coverage = 1.0;
#ifdef TOOLS_ENABLED
	if (p_blend_strength && sculpt_brush_shape == SCULPT_BRUSH_CIRCLE) {
		const real_t support_radius = get_editor_circular_sculpt_support_radius(p_radius) / brush.step;
		if (support_radius > brush.radius) {
			// Use the circular sculpt footprint and area scaling. A tiny radius
			// must not move a single terrain vertex by the full target difference.
			const real_t radius_ratio = brush.radius / support_radius;
			coverage = radius_ratio * radius_ratio;
			const real_t min_falloff = real_t(1.0) - Math::smoothstep(real_t(0.0), real_t(3.0), brush.radius);
			brush.falloff = MAX(brush.falloff, min_falloff);
			brush.radius = support_radius;
			brush.region = _get_brush_samples(brush.center, brush.radius, brush.single_sample);
		}
	}
#endif
	const Vector2 reference = p_world_reference.is_finite() ? p_world_reference : Vector2(p_global_hit.x, p_global_hit.z);
	const Vector3 plane_origin = brush.world_from_local.affine_inverse().xform(Vector3(reference.x, p_global_height, reference.y));
	Vector3 normal = brush.world_from_local.basis.transposed().xform(p_world_normal).normalized();
	if (Math::abs(normal.y) <= CMP_EPSILON) {
		normal = Vector3(0, 1, 0);
	}
	const real_t vertical_scale = brush.world_from_local.basis.get_column(1).length();
	const real_t interval = MAX(real_t(0.001), p_terrace_interval / vertical_scale);
	const real_t world_interval = interval * vertical_scale;
	const real_t local_y_in_world_y = brush.world_from_local.basis.rows[1].y;
	const real_t terrace_smoothness = CLAMP(p_terrace_smoothness, real_t(0.0), real_t(1.0));
	const real_t amount = p_blend_strength ? p_amount * coverage : p_amount / vertical_scale;
	Vector<float> values;
	ERR_FAIL_COND(values.resize(brush.region.get_area()) != OK);
	float *result = values.ptrw();
	const float *source = heights.ptr();
	const int width = _sample_width();
	const Vector2i end = brush.region.get_end();
	for (int z = brush.region.position.y; z < end.y; ++z) {
		for (int x = brush.region.position.x; x < end.x; ++x) {
			const real_t original = source[z * width + x];
			const real_t brush_amount = brush.weight(Vector2i(x, z)) * amount;
			if (brush_amount <= 0.0) {
				*result++ = original;
				continue;
			}
			real_t target = plane_origin.y - (normal.x * (x * brush.step - plane_origin.x) + normal.z * (z * brush.step - plane_origin.z)) / normal.y;
			switch (p_mode) {
				case 1: // Raise only.
					target = MAX(original, target);
					break;
				case 2: // Lower only.
					target = MIN(original, target);
					break;
				case 3: { // Relative terraces with optional eased transitions.
					const real_t level = (original - target) / interval;
					const real_t whole = Math::floor(level);
					const real_t fraction = level - whole;
					const real_t half_transition = terrace_smoothness * 0.5;
					const real_t phase = half_transition > 0.0 ? Math::smoothstep(real_t(0.5) - half_transition, real_t(0.5) + half_transition, fraction) : real_t(fraction >= 0.5);
					target += interval * (whole + phase);
				} break;
				case 4: { // Quantize the chosen flatten height to the world interval.
					if (Math::abs(local_y_in_world_y) > CMP_EPSILON) {
						const real_t world_target = brush.world_from_local.xform(Vector3(x * brush.step, target, z * brush.step)).y;
						target += (Math::round(world_target / world_interval) * world_interval - world_target) / local_y_in_world_y;
					}
				} break;
			}
			// Editor strength is a fraction of the remaining error, scaled by the
			// brush footprint. Existing scripted calls can still specify metres.
			*result++ = p_blend_strength ? Math::lerp(original, target, MIN(brush_amount, real_t(1.0))) : Math::move_toward(original, target, brush_amount);
		}
	}
	_apply_advanced_sculpt_samples(brush.region, values);
}

#ifdef TOOLS_ENABLED
namespace {
constexpr real_t FLATTEN_HEIGHT_UNITS_PER_METRE = 128.0;
constexpr real_t FLATTEN_HEIGHT_ZERO = 32768.0;
constexpr real_t FLATTEN_HEIGHT_MAXIMUM = 65535.0;
constexpr float LANDSCAPE_CENTIMETRES_PER_METRE = 100.0f;

real_t flatten_height_units(real_t p_height) {
	return p_height * FLATTEN_HEIGHT_UNITS_PER_METRE + FLATTEN_HEIGHT_ZERO;
}

real_t flatten_height_metres(real_t p_units) {
	return (p_units - FLATTEN_HEIGHT_ZERO) / FLATTEN_HEIGHT_UNITS_PER_METRE;
}

real_t flatten_round_units(real_t p_height) {
	return Math::floor(flatten_height_units(p_height) + 0.5);
}
} // namespace

real_t Terrain::get_landscape_flatten_local_height(real_t p_elevation) const {
	const Transform3D world = get_global_transform();
	const real_t vertical_scale = world.basis.get_scale().y;
	if (!Math::is_finite(p_elevation) || !Math::is_finite(vertical_scale) || vertical_scale == 0.0) {
		return 0.0;
	}
	const real_t local_height = (p_elevation - world.origin.y) / vertical_scale;
	return flatten_height_metres(CLAMP(flatten_round_units(local_height), real_t(0.0), FLATTEN_HEIGHT_MAXIMUM));
}

real_t Terrain::get_landscape_flatten_hit_elevation(const Vector3 &p_local_hit) const {
	const Transform3D world = get_global_transform();
	const real_t local_height = flatten_height_metres(CLAMP(flatten_round_units(p_local_hit.y), real_t(0.0), FLATTEN_HEIGHT_MAXIMUM));
	return world.origin.y + world.basis.get_scale().y * local_height;
}

bool Terrain::sample_landscape_flatten_target(const Vector3 &p_world_hit, bool p_use_slope, bool p_combined, Vector3 &r_world_target, Vector3 &r_world_normal) const {
	if (!_has_height_data() || !p_world_hit.is_finite()) {
		return false;
	}
	const Transform3D world_from_local = is_inside_tree() ? get_global_transform() : get_transform();
	if (!world_from_local.is_finite() || world_from_local.basis.determinant() == 0.0) {
		return false;
	}

	const Vector3 local_hit = world_from_local.affine_inverse().xform(p_world_hit);
	if (!local_hit.is_finite()) {
		return false;
	}
	const int width = _sample_width();
	const int depth = _sample_depth();
	const real_t spacing = real_t(cell_size) / get_height_segments_per_cell();
	const Vector2 cursor = Vector2(local_hit.x, local_hit.z) / spacing;
	const Vector2 sample_limit(width - 1, depth - 1);
	const bool use_raw_layer = height_edit_layers.is_enabled() && !p_combined;
	// The initial raw 2x2 request belongs to the component containing the
	// floor of its original cursor. It has no data outside that component.
	if (use_raw_layer && (cursor.x < 0 || cursor.y < 0 || cursor.x >= sample_limit.x || cursor.y >= sample_limit.y)) {
		return false;
	}
	const Vector2 point = cursor.clamp(Vector2(), sample_limit);
	const Vector2i origin(point.floor());
	const Vector2i sample_size(width, depth);
	const Rect2i read_region(origin, (sample_size - origin).min(Vector2i(2, 2)));
	if (use_raw_layer && !is_editor_terrain_component_loaded(origin / get_height_segments_per_cell())) {
		return false;
	}
	const PackedFloat32Array raw = use_raw_layer ? _read_height_layer_tool_samples(read_region, true) : PackedFloat32Array();
	if (use_raw_layer && raw.size() != read_region.get_area()) {
		return false;
	}
	const Vector2i offsets[] = { Vector2i(), Vector2i(1, 0), Vector2i(0, 1), Vector2i(1, 1) };
	bool available[4] = {};
	real_t packed[4] = {};
	for (int i = 0; i < 4; ++i) {
		const Vector2i corner = origin + offsets[i];
		available[i] = read_region.has_point(corner) && _has_component_at_sample(corner);
		if (available[i]) {
			float sample;
			if (use_raw_layer) {
				sample = raw[offsets[i].y * read_region.size.x + offsets[i].x];
			} else if (p_combined) {
				sample = _read_flatten_height_reference(corner);
			} else {
				sample = heights[corner.y * width + corner.x];
			}
			packed[i] = flatten_round_units(sample);
		}
	}
	if (!available[0] && !available[1] && !available[2] && !available[3]) {
		return false;
	}
	// Missing corners borrow the adjacent sample before the diagonal. On an outer
	// edge this extends the last column or row instead of tilting into the previous quad.
	constexpr int sample_order[4][4] = { { 0, 1, 2, 3 }, { 1, 0, 3, 2 }, { 2, 0, 3, 1 }, { 3, 1, 2, 0 } };
	const auto corner_value = [&](int p_corner) {
		for (int index : sample_order[p_corner]) {
			if (available[index]) {
				return packed[index];
			}
		}
		return FLATTEN_HEIGHT_ZERO;
	};
	const real_t h00 = corner_value(0);
	const real_t h10 = corner_value(1);
	const real_t h01 = corner_value(2);
	const real_t h11 = corner_value(3);
	const Vector2 blend = point - Vector2(origin);
	const real_t interpolated = Math::lerp(Math::lerp(h00, h10, blend.x), Math::lerp(h01, h11, blend.x), blend.y);
	const real_t height = flatten_height_metres(p_use_slope ? interpolated : Math::floor(interpolated));
	r_world_target = world_from_local.xform(Vector3(point.x * spacing, height, point.y * spacing));
	r_world_normal = Vector3();
	if (p_use_slope) {
		// Average the two faces in landscape sample space before mapping the plane to metres.
		const Vector3 face_first(h00 - h10, 1.0, h10 - h11);
		const Vector3 face_second(h01 - h11, 1.0, h00 - h01);
		const Vector3 sample_normal = face_first.normalized() + face_second.normalized();
		const Vector3 local_normal(sample_normal.x / spacing, sample_normal.y * FLATTEN_HEIGHT_UNITS_PER_METRE, sample_normal.z / spacing);
		r_world_normal = world_from_local.basis.inverse().transposed().xform(local_normal).normalized();
	}
	return r_world_target.is_finite() && r_world_normal.is_finite();
}

bool Terrain::_filter_landscape_editor_detail(const Rect2i &p_region, const float *p_source, int p_source_stride, real_t p_detail_scale, Vector<float> &r_filtered) {
	return smooth_landscape_detail(p_region, p_source, p_source_stride, p_detail_scale, r_filtered);
}

void Terrain::erase_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, real_t p_strength) {
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !can_edit_active_height_edit_layer()) {
		return;
	}
	Rect2i region;
	Vector<float> weights;
	if (!_build_landscape_editor_brush(p_world_points, p_radius, p_falloff, region, weights)) {
		return;
	}

	const bool layered = height_edit_layers.is_enabled();
	const PackedFloat32Array raw_layer = layered ? _read_height_layer_tool_samples(region, true) : PackedFloat32Array();
	if (layered && raw_layer.size() != region.get_area()) {
		return;
	}
	const int stride = layered ? region.size.x : _sample_width();
	const float *source = layered ? raw_layer.ptr() : heights.ptr() + region.position.y * stride + region.position.x;
	Vector<float> values;
	ERR_FAIL_COND(values.resize(weights.size()) != OK);
	float *result = values.ptrw();
	const float *mask = weights.ptr();
	constexpr float height_units_per_meter = 128.0f;
	constexpr float neutral_height = 32768.0f;
	for (int z = 0; z < region.size.y; ++z) {
		for (int x = 0; x < region.size.x; ++x) {
			const float original = source[z * stride + x];
			const float influence = MIN(float(p_strength * *mask++), 1.0f);
			if (influence <= 0.0f) {
				*result++ = original;
				continue;
			}
			const float packed = Math::floor(original * height_units_per_meter + neutral_height + 0.5f);
			const float blended = Math::lerp(packed, neutral_height, influence);
			// Rounding toward the neutral sample removes the final height unit.
			const float rounded = packed > neutral_height ? Math::floor(blended) : Math::ceil(blended);
			*result++ = (rounded - neutral_height) / height_units_per_meter;
		}
	}
	if (layered) {
		_apply_height_layer_tool_samples(region, values, true, true);
	} else {
		_apply_advanced_sculpt_samples(region, values);
	}
}

void Terrain::smooth_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, real_t p_strength, int p_filter_radius, bool p_detail_smoothing, real_t p_detail_scale) {
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_detail_scale)) {
		return;
	}
	Rect2i region;
	Vector<float> weights;
	if (!_build_landscape_editor_brush(p_world_points, p_radius, p_falloff, region, weights)) {
		return;
	}

	const int width = region.size.x;
	const int depth = region.size.y;
	const bool layered = height_edit_layers.is_enabled();
	const PackedFloat32Array layer_samples = layered ? _read_height_layer_tool_samples(region, false) : PackedFloat32Array();
	if (layered && (!can_edit_active_height_edit_layer() || layer_samples.size() != region.get_area())) {
		return;
	}
	const int terrain_stride = layered ? width : _sample_width();
	const float *source = layered ? layer_samples.ptr() : heights.ptr() + region.position.y * terrain_stride + region.position.x;
	const auto apply = [&](const Vector<float> &p_values) {
		if (layered) {
			_apply_height_layer_tool_samples(region, p_values, false, true);
		} else {
			_apply_advanced_sculpt_samples(region, p_values);
		}
	};
	const float *mask = weights.ptr();
	const float strength = MIN(p_strength, real_t(1.0));
	constexpr float height_units_per_meter = 128.0f;
	constexpr float height_bias = 32768.0f;
	constexpr float maximum_packed_height = 65535.0f;
	Vector<float> packed_heights;
	ERR_FAIL_COND(packed_heights.resize(weights.size()) != OK);
	float *packed = packed_heights.ptrw();
	bool uniform = true;
	for (int z = 0; z < depth; ++z) {
		for (int x = 0; x < width; ++x) {
			const int index = z * width + x;
			packed[index] = Math::round(double(source[z * terrain_stride + x]) * height_units_per_meter) + height_bias;
			uniform = uniform && packed[index] == packed[0];
		}
	}
	if (uniform && (!p_detail_smoothing || (width > 1 && depth > 1))) {
		return;
	}

	const auto blend_height = [=](float p_original, float p_encoded, float p_target, float p_amount) {
		float blended = std::trunc(Math::lerp(p_encoded, p_target, p_amount));
		if (p_encoded >= 0.0f && p_encoded <= maximum_packed_height) {
			blended = CLAMP(blended, 0.0f, maximum_packed_height);
		}
		// Keep the fractional offset on imported Crimson samples while applying
		// the same integral deltas as on a native Landscape heightmap.
		return p_original + (blended - p_encoded) / height_units_per_meter;
	};
	Vector<float> values;
	if (p_detail_smoothing) {
		if (!smooth_landscape_detail(region, packed, width, p_detail_scale, values)) {
			return;
		}
		float *result = values.ptrw();
		for (int z = 0; z < depth; ++z) {
			for (int x = 0; x < width; ++x) {
				const int index = z * width + x;
				const float original = source[z * terrain_stride + x];
				result[index] = mask[index] > 0.0f ? blend_height(original, packed[index], result[index], mask[index] * strength) : original;
			}
		}
		apply(values);
		return;
	}

	ERR_FAIL_COND(values.resize(weights.size()) != OK);
	float *result = values.ptrw();
	const int filter_radius = CLAMP(p_filter_radius, 1, 31);
	for (int z = 0; z < depth; ++z) {
		const int range_z = MIN(filter_radius, MIN(z, depth - z - 1));
		for (int x = 0; x < width; ++x) {
			const int index = z * width + x;
			const float original = source[z * terrain_stride + x];
			const float amount = mask[index] * strength;
			result[index] = original;
			if (amount <= 0.0) {
				continue;
			}

			// Exclude a contributor if any of its four reflections is outside the
			// brush. Otherwise the smoothing window pulls planar slopes toward its edge.
			const int range_x = MIN(filter_radius, MIN(x, width - x - 1));
			double sum = 0.0;
			int sample_count = 0;
			for (int dz = -range_z; dz <= range_z; ++dz) {
				const float *row = packed + (z + dz) * width + x;
				const float *brush_front = mask + (z + dz) * width + x;
				const float *brush_back = mask + (z - dz) * width + x;
				for (int dx = -range_x; dx <= range_x; ++dx) {
					if (brush_front[dx] > 0.0f && brush_front[-dx] > 0.0f && brush_back[dx] > 0.0f && brush_back[-dx] > 0.0f) {
						sum += row[dx];
						++sample_count;
					}
				}
			}
			const float average = std::trunc(sum / sample_count);
			result[index] = blend_height(original, packed[index], average, amount);
		}
	}
	apply(values);
}

void Terrain::flatten_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, real_t p_strength, const Vector3 &p_world_target, int p_mode, const Vector3 &p_world_normal, real_t p_terrace_interval_units, real_t p_terrace_smoothness) {
	if (!Math::is_finite(p_strength) || !p_world_target.is_finite() || !p_world_normal.is_finite() || p_mode < 0 || p_mode > 4 ||
			!Math::is_finite(p_terrace_interval_units) || !Math::is_finite(p_terrace_smoothness)) {
		return;
	}
	const Transform3D world_from_local = is_inside_tree() ? get_global_transform() : get_transform();
	if (!world_from_local.is_finite() || world_from_local.basis.determinant() == 0.0) {
		return;
	}
	const bool use_slope = !p_world_normal.is_zero_approx();
	const bool terrace = p_mode == 3 && !use_slope;
	const bool interval = p_mode == 4 && !use_slope;
	if (p_strength <= 0.0 && !interval) {
		return;
	}
	const Vector3 plane_origin = world_from_local.affine_inverse().xform(p_world_target);
	const Vector3 normal = use_slope ? world_from_local.basis.transposed().xform(p_world_normal) : Vector3();
	const real_t vertical_scale = world_from_local.basis.get_scale().y;
	if ((use_slope && Math::abs(normal.y) <= CMP_EPSILON) || ((terrace || interval) && Math::abs(vertical_scale) <= CMP_EPSILON)) {
		return;
	}

	Rect2i region;
	Vector<float> weights;
	if (!_build_landscape_editor_brush(p_world_points, p_radius, p_falloff, region, weights)) {
		return;
	}
	const real_t spacing = real_t(cell_size) / get_height_segments_per_cell();
	const float step_in_world = terrace ? CLAMP(float(p_terrace_interval_units), 1.0f, 32768.0f) : MAX(float(p_terrace_interval_units), 1.0f);
	const float terrace_exponent = 1.0f / MAX(float(p_terrace_smoothness), 0.0001f);
	const real_t flat_target_units = flatten_round_units(plane_origin.y);
	// Evaluate the world-space stages in landscape centimetres. The intermediate
	// rounding controls interval ties and which packed height the terrace commits.
	const float world_scale_z = float(vertical_scale) * LANDSCAPE_CENTIMETRES_PER_METRE;
	const float world_origin_z = float(world_from_local.origin.y) * LANDSCAPE_CENTIMETRES_PER_METRE;
	const float target_world_height = float(flatten_height_metres(flat_target_units)) * world_scale_z + world_origin_z;
	const float interval_target = Math::floor(target_world_height / step_in_world + 0.5f) * step_in_world;
	const bool layered = height_edit_layers.is_enabled();
	const PackedFloat32Array layer_samples = layered ? _read_height_layer_tool_samples(region, false) : PackedFloat32Array();
	if (layered && (!can_edit_active_height_edit_layer() || layer_samples.size() != region.get_area())) {
		return;
	}
	const float *mask = weights.ptr();
	const int terrain_stride = layered ? region.size.x : _sample_width();
	const float *source = layered ? layer_samples.ptr() : heights.ptr() + region.position.y * terrain_stride + region.position.x;
	Vector<float> values;
	ERR_FAIL_COND(values.resize(weights.size()) != OK);
	float *result = values.ptrw();

	const Vector2i end = region.get_end();
	for (int z = region.position.y; z < end.y; ++z) {
		for (int x = region.position.x; x < end.x; ++x) {
			const real_t original = source[(z - region.position.y) * terrain_stride + x - region.position.x];
			const real_t weight = *mask++;
			if (weight <= 0.0) {
				*result++ = original;
				continue;
			}
			const real_t position_x = x * spacing;
			const real_t position_z = z * spacing;
			const real_t amount = CLAMP(weight * p_strength, real_t(0.0), real_t(1.0));
			const real_t current_units = flatten_round_units(original);
			real_t next_units = current_units;
			if (terrace || interval) {
				const float world_height = float(flatten_height_metres(current_units)) * world_scale_z + world_origin_z;
				float world_target = interval_target;
				if (terrace) {
					const float level = world_height / step_in_world;
					const float whole = Math::floor(level);
					const float phase = level - whole;
					const float half_mask = phase > 0.5f ? 1.0f : 0.0f;
					const float folded_phase = Math::lerp(phase, 1.0f - phase, half_mask) * 2.0f;
					const float curve = Math::pow(folded_phase, terrace_exponent) * 0.5f;
					const float step_offset = Math::lerp(curve, 1.0f - curve, half_mask) * step_in_world;
					world_target = whole * step_in_world + step_offset;
				}
				const float blended = Math::lerp(world_height, world_target, terrace ? float(amount) : weight);
				next_units = flatten_round_units((blended - world_origin_z) / world_scale_z);
				if (current_units >= 0.0 && current_units <= FLATTEN_HEIGHT_MAXIMUM) {
					next_units = CLAMP(next_units, real_t(0.0), FLATTEN_HEIGHT_MAXIMUM);
				}
			} else {
				real_t target_units = flat_target_units;
				if (use_slope) {
					const real_t target = plane_origin.y - (normal.x * (position_x - plane_origin.x) + normal.z * (position_z - plane_origin.z)) / normal.y;
					target_units = Math::floor(flatten_height_units(target));
				}
				const real_t difference = target_units - current_units;
				if ((difference > 0.0 && p_mode != 2) || (difference < 0.0 && p_mode != 1)) {
					const real_t intermediate = use_slope ? Math::floor(current_units + difference * amount) : target_units;
					const real_t blended = Math::lerp(current_units, intermediate, amount);
					next_units = difference > 0.0 ? Math::ceil(blended) : Math::floor(blended);
				}
			}
			// Keep existing float-authored terrain intact wherever the packed-height operation is a no-op.
			*result++ = next_units == current_units ? original : flatten_height_metres(next_units);
		}
	}
	if (layered) {
		_apply_height_layer_tool_samples(region, values, false, true);
	} else {
		_apply_advanced_sculpt_samples(region, values);
	}
}
#endif

void Terrain::noise_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amplitude, real_t p_falloff, real_t p_wavelength, int p_octaves, int p_seed, int p_direction) {
	AdvancedSculptBrush brush;
	if (!Math::is_finite(p_amplitude) || p_amplitude <= 0.0 || !Math::is_finite(p_wavelength) || p_wavelength <= 0.0 ||
			p_direction < 0 || p_direction > 2 || !_prepare_advanced_sculpt_brush(p_global_hit, p_radius, p_falloff, brush)) {
		return;
	}
	const int octaves = CLAMP(p_octaves, 1, 8);
	const real_t amplitude = p_amplitude / brush.world_from_local.basis.get_column(1).length();
	const real_t wavelength = p_wavelength / brush.step;
	Vector<float> values;
	ERR_FAIL_COND(values.resize(brush.region.get_area()) != OK);
	float *result = values.ptrw();
	const float *source = heights.ptr();
	const int width = _sample_width();
	const Vector2i end = brush.region.get_end();
	for (int z = brush.region.position.y; z < end.y; ++z) {
		for (int x = brush.region.position.x; x < end.x; ++x) {
			const real_t original = source[z * width + x];
			const real_t weight = brush.weight(Vector2i(x, z));
			if (weight <= 0.0) {
				*result++ = original;
				continue;
			}
			real_t noise = fractal_noise(Vector2(x, z), wavelength, octaves, uint32_t(p_seed));
			if (p_direction == 1) {
				noise = (noise + 1.0) * 0.5;
			} else if (p_direction == 2) {
				noise = (noise - 1.0) * 0.5;
			}
			*result++ = original + amplitude * weight * noise;
		}
	}
	_apply_advanced_sculpt_samples(brush.region, values);
}

void Terrain::erode_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_talus_degrees, int p_iterations, real_t p_surface_thickness) {
	AdvancedSculptBrush brush;
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_talus_degrees) || !Math::is_finite(p_surface_thickness) ||
			p_iterations <= 0 || !_prepare_advanced_sculpt_brush(p_global_hit, p_radius, p_falloff, brush)) {
		return;
	}
	const int area = brush.region.get_area();
	ERR_FAIL_COND_MSG(area > MAX_SIMULATION_SAMPLES, "The erosion brush covers too many height samples. Reduce its radius.");
	Vector<float> initial;
	Vector<float> brush_weights;
	Vector<float> next;
	ERR_FAIL_COND(brush.copy_brush_samples(_sample_width(), heights.ptr(), initial, brush_weights) != OK || next.resize(area) != OK);
	Vector<float> eroded = initial;
	const float *mask = brush_weights.ptr();
	const float *original = initial.ptr();
	const int width = brush.region.size.x;
	const int height = brush.region.size.y;
	const real_t vertical_scale = brush.world_from_local.basis.get_column(1).length();
	const real_t talus = Math::tan(Math::deg_to_rad(CLAMP(p_talus_degrees, real_t(0.0), real_t(89.0)))) * brush.step / vertical_scale;
	const real_t rate = MIN(p_strength, real_t(1.0)) * 0.45;
	const real_t surface_thickness = p_surface_thickness / vertical_scale;
	const int iterations = MIN(p_iterations, MAX_SIMULATION_ITERATIONS);
	for (int iteration = 0; iteration < iterations; ++iteration) {
		const float *source = eroded.ptr();
		float *result = next.ptrw();
		for (int i = 0; i < area; ++i) {
			result[i] = source[i];
		}
		bool moved = false;
		for (int z = 0; z < height; ++z) {
			for (int x = 0; x < width; ++x) {
				const int index = z * width + x;
				if (mask[index] <= 0.0f) {
					continue;
				}
				const real_t ground = source[index];
				int destinations[8] = {};
				real_t excess[8] = {};
				real_t total = 0.0;
				real_t highest = 0.0;
				for (int n = 0; n < 8; ++n) {
					const Vector2i neighbor = Vector2i(x, z) + NEIGHBORS[n];
					if (neighbor.x < 0 || neighbor.x >= width || neighbor.y < 0 || neighbor.y >= height) {
						continue;
					}
					const int target = neighbor.y * width + neighbor.x;
					const real_t threshold = n < 4 ? talus : talus * Math::SQRT2;
					const real_t loose = MAX(real_t(0.0), ground - source[target] - threshold) * MIN(mask[index], mask[target]);
					destinations[n] = target;
					excess[n] = loose;
					total += loose;
					highest = MAX(highest, loose);
				}
				if (total <= CMP_EPSILON) {
					continue;
				}
				real_t amount = highest * rate;
				if (surface_thickness > 0.0) {
					amount = MIN(amount, MAX(real_t(0.0), ground - original[index] + surface_thickness));
				}
				if (amount > CMP_EPSILON) {
					add_transfer(result, index, destinations, excess, total, amount);
					moved = true;
				}
			}
		}
		if (!moved) {
			break;
		}
		SWAP(eroded, next);
	}
	_apply_advanced_sculpt_samples(brush.region, eroded);
}

#ifdef TOOLS_ENABLED
namespace {
constexpr int LANDSCAPE_EROSION_MAX_ITERATIONS = 300;
constexpr real_t LANDSCAPE_BRUSH_FULL_STRENGTH_RADIUS = 100.0;
constexpr real_t LANDSCAPE_MAX_TOOL_STRENGTH = 10.0;
constexpr float LANDSCAPE_HEIGHT_UNITS_PER_METER = 128.0f;
constexpr float LANDSCAPE_HEIGHT_BIAS = 32768.0f;
constexpr uint32_t LANDSCAPE_MAX_PACKED_HEIGHT = 65535;

uint16_t erosion_height_units(float p_height) {
	if (!Math::is_finite(p_height)) {
		return uint16_t(LANDSCAPE_HEIGHT_BIAS);
	}
	return uint16_t(CLAMP(Math::round(p_height * LANDSCAPE_HEIGHT_UNITS_PER_METER + LANDSCAPE_HEIGHT_BIAS), 0.0f, float(LANDSCAPE_MAX_PACKED_HEIGHT)));
}

uint16_t add_noise_to_erosion_height(uint16_t p_height, float p_noise) {
	return uint16_t(CLAMP(float(p_height) + p_noise, 0.0f, float(LANDSCAPE_MAX_PACKED_HEIGHT)));
}

// Ken Perlin's Improved Noise permutation (https://cs.nyu.edu/~perlin/noise/).
constexpr uint8_t LANDSCAPE_NOISE_PERMUTATION[] = {
	151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225,
	140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148,
	247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32,
	57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
	74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122,
	60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54,
	65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169,
	200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64,
	52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212,
	207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213,
	119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9,
	129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104,
	218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241,
	81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157,
	184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93,
	222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180,
};

real_t landscape_noise_gradient(int p_x, int p_z, const Vector2 &p_offset) {
	constexpr Vector2i gradient_directions[] = {
		Vector2i(1, 1), Vector2i(-1, 1), Vector2i(1, -1), Vector2i(-1, -1),
		Vector2i(1, 0), Vector2i(-1, 0), Vector2i(1, 0), Vector2i(-1, 0),
		Vector2i(0, 1), Vector2i(0, -1), Vector2i(0, 1), Vector2i(0, -1),
		Vector2i(1, 1), Vector2i(-1, 1), Vector2i(0, 1), Vector2i(0, -1),
	};
	const int column = LANDSCAPE_NOISE_PERMUTATION[p_x & 255];
	const int lattice = LANDSCAPE_NOISE_PERMUTATION[(column + p_z) & 255];
	return p_offset.dot(Vector2(gradient_directions[LANDSCAPE_NOISE_PERMUTATION[lattice] & 15]));
}

float landscape_noise(const Vector2i &p_sample, float p_scale, float p_amplitude, int p_mode) {
	float value = 0.0f;
	const Vector2 sample(p_sample.abs());
	for (int octave = 1; octave <= 8; octave *= 2) {
		const Vector2 position = sample * (real_t(octave) / p_scale);
		const Vector2i corner(position);
		const Vector2 fraction = position - Vector2(corner);
		const Vector2 eased = fraction * fraction * fraction * (fraction * (fraction * 6.0 - Vector2(15, 15)) + Vector2(10, 10));
		const real_t upper = Math::lerp(landscape_noise_gradient(corner.x, corner.y, fraction),
				landscape_noise_gradient(corner.x + 1, corner.y, fraction - Vector2(1, 0)), eased.x);
		const real_t lower = Math::lerp(landscape_noise_gradient(corner.x, corner.y + 1, fraction - Vector2(0, 1)),
				landscape_noise_gradient(corner.x + 1, corner.y + 1, fraction - Vector2(1, 1)), eased.x);
		value += Math::lerp(upper, lower, eased.y) / octave;
	}
	// The UI orders Both, Raise or Positive, and Lower. The sign-only modes shift the noise's baseline.
	return value * p_amplitude + (p_mode == 1 ? p_amplitude : (p_mode == 2 ? -p_amplitude : 0.0f));
}
} // namespace

struct Terrain::LandscapeErosionPatch {
	Rect2i sample_extent;
	Rect2i footprint;
	Rect2i region;
	Vector<uint16_t> packed_heights;
	Vector<float> weights;
	Vector<uint8_t> available;
	float vertical_scale = 1.0f;
	bool raw_layer = false;

	bool setup(const Terrain &p_terrain, const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, bool p_halo, bool p_raw_layer = false) {
		if (!p_terrain._build_landscape_editor_brush(p_points, p_radius, p_falloff, footprint, weights)) {
			return false;
		}
		const int width = p_terrain._sample_width();
		const int height = p_terrain._sample_depth();
		sample_extent = Rect2i(0, 0, width, height);
		const bool has_component_gaps = !p_terrain.inactive_terrain_components.is_empty();
		if (p_halo && has_component_gaps) {
			// A deleted outer component ends the landscape. The simulation's virtual
			// one-vertex halo duplicates that real border and never writes into the gap.
			Vector2i first_cell;
			Vector2i last_cell = p_terrain.cell_count - Vector2i(1, 1);
			for (int axis = 0; axis < 2; ++axis) {
				const int transverse = 1 - axis;
				const auto contains_component = [&](int p_line) {
					Vector2i cell;
					cell[axis] = p_line;
					for (cell[transverse] = first_cell[transverse]; cell[transverse] <= last_cell[transverse]; ++cell[transverse]) {
						if (p_terrain.has_terrain_component(cell)) {
							return true;
						}
					}
					return false;
				};
				while (first_cell[axis] <= last_cell[axis] && !contains_component(first_cell[axis])) {
					++first_cell[axis];
				}
				if (first_cell[axis] > last_cell[axis]) {
					return false;
				}
				while (last_cell[axis] > first_cell[axis] && !contains_component(last_cell[axis])) {
					--last_cell[axis];
				}
			}
			const int segments = p_terrain.get_height_segments_per_cell();
			sample_extent = Rect2i(first_cell * segments, (last_cell - first_cell + Vector2i(1, 1)) * segments + Vector2i(1, 1));
			const Rect2i clipped = footprint.intersection(sample_extent);
			if (!clipped.has_area()) {
				return false;
			}
			if (clipped != footprint) {
				Vector<float> clipped_weights;
				ERR_FAIL_COND_V(clipped_weights.resize(clipped.get_area()) != OK, false);
				const Vector2i offset = clipped.position - footprint.position;
				const float *old_weights = weights.ptr() + offset.y * footprint.size.x + offset.x;
				float *new_weights = clipped_weights.ptrw();
				for (int row = 0; row < clipped.size.y; ++row) {
					for (int column = 0; column < clipped.size.x; ++column) {
						*new_weights++ = old_weights[row * footprint.size.x + column];
					}
				}
				footprint = clipped;
				weights = std::move(clipped_weights);
			}
		}
		region = p_halo ? footprint.grow(1) : footprint;
		raw_layer = p_raw_layer;
		const Rect2i samples = region.intersection(sample_extent);
		const bool layered = p_terrain.height_edit_layers.is_enabled();
		const PackedFloat32Array layer_samples = layered ? p_terrain._read_height_layer_tool_samples(samples, raw_layer) : PackedFloat32Array();
		if (layered && (!p_terrain.can_edit_active_height_edit_layer() || layer_samples.size() != samples.get_area())) {
			return false;
		}
		const Transform3D transform = p_terrain.is_inside_tree() ? p_terrain.get_global_transform() : p_terrain.get_transform();
		vertical_scale = transform.basis.get_column(1).length();
		if (!Math::is_finite(vertical_scale) || vertical_scale <= 0.0) {
			return false;
		}
		const int area = region.get_area();
		ERR_FAIL_COND_V_MSG(p_halo && area > MAX_SIMULATION_SAMPLES, false, "The erosion brush covers too many height samples. Reduce its radius.");
		ERR_FAIL_COND_V(packed_heights.resize(area) != OK || (has_component_gaps && available.resize(area) != OK), false);
		uint16_t *encoded = packed_heights.ptrw();
		uint8_t *exists = has_component_gaps ? available.ptrw() : nullptr;
		const float *source = layered ? layer_samples.ptr() : p_terrain.heights.ptr();
		const int stride = layered ? samples.size.x : width;
		const Vector2i offset = layered ? samples.position : Vector2i();
		const Vector2i end = region.get_end();
		const Vector2i extent_end = sample_extent.get_end() - Vector2i(1, 1);
		for (int z = region.position.y; z < end.y; ++z) {
			// The default Landscape edit cache extends its one-sample border with the closest valid height.
			const int sample_z = CLAMP(z, sample_extent.position.y, extent_end.y);
			const float *row = source + (sample_z - offset.y) * stride;
			for (int x = region.position.x; x < end.x; ++x) {
				const int sample_x = CLAMP(x, sample_extent.position.x, extent_end.x);
				*encoded++ = erosion_height_units(row[sample_x - offset.x]);
				if (exists) {
					*exists++ = p_terrain._has_component_at_sample(Vector2i(sample_x, sample_z));
				}
			}
		}
		return true;
	}

	int index(const Vector2i &p_sample) const {
		const Vector2i offset = p_sample - region.position;
		return offset.y * region.size.x + offset.x;
	}

	bool has_sample(int p_index) const {
		return available.is_empty() || available[p_index];
	}

	void apply(Terrain &p_terrain) {
		const int width = p_terrain._sample_width();
		const Rect2i bounds = region.intersection(sample_extent);
		Vector<float> values;
		ERR_FAIL_COND(values.resize(bounds.get_area()) != OK);
		float *destination = values.ptrw();
		const bool layered = p_terrain.height_edit_layers.is_enabled();
		const PackedFloat32Array layer_samples = layered ? p_terrain._read_height_layer_tool_samples(bounds, raw_layer) : PackedFloat32Array();
		if (layered && layer_samples.size() != bounds.get_area()) {
			return;
		}
		const int stride = layered ? bounds.size.x : width;
		const float *source = layered ? layer_samples.ptr() : p_terrain.heights.ptr() + bounds.position.y * width + bounds.position.x;
		const Vector2i end = bounds.get_end();
		for (int z = bounds.position.y; z < end.y; ++z) {
			const uint16_t *encoded = packed_heights.ptr() + index(Vector2i(bounds.position.x, z));
			for (int x = bounds.position.x; x < end.x; ++x) {
				const float original = source[(z - bounds.position.y) * stride + x - bounds.position.x];
				const int delta = int(*encoded++) - int(erosion_height_units(original));
				*destination++ = original + delta / LANDSCAPE_HEIGHT_UNITS_PER_METER;
			}
		}
		// The region mask weights the erosion sources. Their immediate neighbors can still receive material.
		if (layered) {
			p_terrain._apply_height_layer_tool_samples(bounds, values, raw_layer, false);
		} else {
			p_terrain._apply_advanced_sculpt_samples(bounds, values, false);
		}
	}
};

void Terrain::sculpt_landscape_noise(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, real_t p_scale, int p_mode) {
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_pressure) || p_pressure <= 0.0 || !Math::is_finite(p_scale)) {
		return;
	}
	LandscapeErosionPatch patch;
	if (!patch.setup(*this, p_points, p_radius, p_falloff, false, true)) {
		return;
	}
	const float radius_height_units = p_radius * LANDSCAPE_HEIGHT_UNITS_PER_METER / patch.vertical_scale;
	const Vector2i noise_origin = _partition_sample_offset(height_segments_per_cell);
	const float strength = MIN(p_strength, LANDSCAPE_MAX_TOOL_STRENGTH);
	const float pressure = MIN(p_pressure, 1.0);
	const float brush_size_adjustment = MIN(p_radius / LANDSCAPE_BRUSH_FULL_STRENGTH_RADIUS, 1.0);
	const float scale = CLAMP(p_scale, 1.0, 512.0);
	uint16_t *result = patch.packed_heights.ptrw();
	const float *weight = patch.weights.ptr();
	const Vector2i end = patch.footprint.get_end();
	for (int z = patch.footprint.position.y; z < end.y; ++z) {
		for (int x = patch.footprint.position.x; x < end.x; ++x, ++result, ++weight) {
			if (*weight > 0.0) {
				const float noise_amplitude = *weight * strength * pressure * radius_height_units * brush_size_adjustment;
				const float delta = landscape_noise(Vector2i(x, z) + noise_origin, scale, noise_amplitude, p_mode);
				*result = add_noise_to_erosion_height(*result, delta);
			}
		}
	}
	patch.apply(*this);
}

void Terrain::paint_landscape_noise(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, int p_layer, real_t p_scale, int p_mode, bool p_use_target, real_t p_target_weight, int p_restriction, int p_max_layers) {
	if (!Math::is_finite(p_strength) || p_strength < 0.0 || !Math::is_finite(p_pressure) || p_pressure <= 0.0 ||
			!Math::is_finite(p_scale) || !Math::is_finite(p_target_weight) || p_mode < 0 || p_mode > 2) {
		return;
	}
	const float strength = MIN(p_strength, LANDSCAPE_MAX_TOOL_STRENGTH);
	const float pressure = MIN(p_pressure, 1.0);
	const float scale = CLAMP(p_scale, 1.0, 512.0);
	const float target_weight = CLAMP(p_target_weight, 0.0, 10.0);
	const Vector2i noise_origin = _partition_sample_offset(get_paint_segments_per_cell());
	// Untargeted Noise applies the configured exponent, including zero, before checking the dose.
	const float paint_strength = p_use_target ? strength : CrimsonLandscapeBrushSettings::apply_strength_gamma(strength);
	if (paint_strength <= 0.0f) {
		return;
	}
	apply_editor_paint_operation(p_points, p_radius, p_falloff, p_layer, [=](const Vector2i &p_sample, uint8_t p_original, float p_weight) -> uint8_t {
		if (p_use_target) {
			constexpr float half_weight_range = 255.0f / 2.0f;
			const float noise = landscape_noise(p_sample + noise_origin, scale, half_weight_range, 1);
			float target = noise * target_weight;
			if (p_mode == 1 && p_original >= target) {
				return p_original;
			}
			if (p_mode == 2) {
				target += (1.0f - target_weight) * half_weight_range;
				if (p_original <= target) {
					return p_original;
				}
			}
			const float blended = Math::lerp(float(p_original), target, p_weight * paint_strength * pressure);
			return uint8_t(CLAMP(Math::round(blended), 0.0f, 255.0f));
		}
		const float amplitude = p_weight * paint_strength * pressure * 255.0f;
		const float noise = landscape_noise(p_sample + noise_origin, scale, amplitude, p_mode);
		return uint8_t(CLAMP(int(p_original + noise), 0, 255));
	}, p_restriction, p_max_layers);
}

void Terrain::sculpt_landscape_erosion(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, int p_threshold, int p_iterations, real_t p_noise_scale, int p_noise_mode, bool p_use_layer_hardness) {
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_pressure) || p_pressure < 0.0 || !Math::is_finite(p_noise_scale) || p_iterations <= 0) {
		return;
	}
	LandscapeErosionPatch patch;
	if (!patch.setup(*this, p_points, p_radius, p_falloff, true)) {
		return;
	}
	const int threshold = CLAMP(p_threshold, 0, 256);
	const float strength = MIN(p_strength, LANDSCAPE_MAX_TOOL_STRENGTH);
	const float pressure = MIN(p_pressure, 1.0);
	// Tablet pressure scales transport. Post-erosion noise uses the tool strength alone.
	const int iterations = pressure > 0.0f ? MIN(p_iterations, LANDSCAPE_EROSION_MAX_ITERATIONS) : 0;
	const Vector2i end = patch.footprint.get_end();
	uint16_t *ground = patch.packed_heights.ptrw();
	Vector<Pair<StringName, real_t>> named_hardness;
	if (iterations > 0 && p_use_layer_hardness) {
		for (const KeyValue<Variant, Variant> &entry : named_paint_target_hardness) {
			if (paint_target_materials.has(entry.key)) {
				named_hardness.push_back(Pair<StringName, real_t>(entry.key, entry.value));
			}
		}
	}
	Vector<float> softness;
	if (iterations > 0 && p_use_layer_hardness && (paint_layer_hardness != Vector4() || !named_hardness.is_empty())) {
		ERR_FAIL_COND(softness.resize(patch.weights.size()) != OK);
		const int segments = get_height_segments_per_cell();
		float *values = softness.ptrw();
		for (int z = patch.footprint.position.y; z < end.y; ++z) {
			for (int x = patch.footprint.position.x; x < end.x; ++x) {
				const Vector2 cell_position = Vector2(x, z) / segments;
				float value = 1.0f;
				// Erosion reads selected-layer weights even when it reads the combined height stack.
				for (int layer = 0; layer < PAINT_LAYER_COUNT; ++layer) {
					if (paint_layer_hardness[layer] > 0.0) {
						const float weight_byte = Math::round(_sample_active_paint_edit_layer(get_paint_target_key(layer), cell_position) * 255.0f);
						value -= (weight_byte / 255.0f) * float(paint_layer_hardness[layer]);
					}
				}
				for (const Pair<StringName, real_t> &layer : named_hardness) {
					const real_t weight_byte = Math::round(_sample_active_paint_edit_layer(layer.first, cell_position) * 255.0);
					value -= (weight_byte / 255.0) * layer.second;
				}
				*values++ = value;
			}
		}
	}
	for (int iteration = 0; iteration < iterations; ++iteration) {
		bool moved = false;
		const float *weight = patch.weights.ptr();
		int footprint_index = 0;
		for (int z = patch.footprint.position.y; z < end.y; ++z) {
			for (int x = patch.footprint.position.x; x < end.x; ++x, ++weight, ++footprint_index) {
				const float sample_softness = softness.is_empty() ? 1.0f : softness[footprint_index];
				if (*weight <= 0.0 || sample_softness <= 0.0f) {
					continue;
				}
				const Vector2i sample(x, z);
				const int source = patch.index(sample);
				if (!patch.has_sample(source)) {
					continue;
				}
				int neighbors[4];
				int differences[4] = {};
				int steepest = threshold;
				int total_difference = 0;
				for (int n = 0; n < 4; ++n) {
					const int target = patch.index(sample + NEIGHBORS[n]);
					neighbors[n] = target;
					if (!patch.has_sample(target)) {
						continue;
					}
					const int difference = ground[source] - ground[target];
					differences[n] = difference;
					if (difference * *weight > threshold) {
						steepest = MAX(steepest, difference);
						total_difference += difference;
					}
				}
				if (total_difference <= 0) {
					continue;
				}
				float moved_amount = 0.0f;
				for (int n = 0; n < 4; ++n) {
					if (differences[n] > threshold) {
						const float amount = (steepest - threshold) * (sample_softness * strength * pressure * (float(differences[n]) / total_difference) * *weight);
						ground[neighbors[n]] += uint16_t(uint32_t(amount));
						moved_amount += amount;
					}
				}
				ground[source] -= uint16_t(uint32_t(moved_amount));
				moved = true;
			}
		}
		if (!moved) {
			break;
		}
	}
	const float brush_size_adjustment = MIN(p_radius / LANDSCAPE_BRUSH_FULL_STRENGTH_RADIUS, 1.0);
	const float scale = CLAMP(p_noise_scale, 1.0, 512.0);
	const Vector2i noise_origin = _partition_sample_offset(height_segments_per_cell);
	const float *weight = patch.weights.ptr();
	for (int z = patch.footprint.position.y; z < end.y; ++z) {
		for (int x = patch.footprint.position.x; x < end.x; ++x, ++weight) {
			if (*weight > 0.0) {
				const Vector2i sample(x, z);
				const float noise_amplitude = *weight * threshold * strength * brush_size_adjustment;
				const float delta = landscape_noise(sample + noise_origin, scale, noise_amplitude, p_noise_mode);
				uint16_t &height = ground[patch.index(sample)];
				height = add_noise_to_erosion_height(height, delta);
			}
		}
	}
	patch.apply(*this);
}

void Terrain::sculpt_landscape_hydro(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, int p_rainfall, real_t p_capacity, int p_iterations, real_t p_rain_scale, int p_rain_mode, bool p_smooth, real_t p_detail_scale) {
	if (!Math::is_finite(p_strength) || p_strength < 0.0 || !Math::is_finite(p_pressure) || p_pressure < 0.0 || !Math::is_finite(p_capacity) ||
			!Math::is_finite(p_rain_scale) || (p_smooth && !Math::is_finite(p_detail_scale)) || p_iterations <= 0) {
		return;
	}
	const bool dissolve_ground = p_strength > 0.0 && p_pressure > 0.0;
	if (!dissolve_ground && !p_smooth) {
		return;
	}
	LandscapeErosionPatch patch;
	if (!patch.setup(*this, p_points, p_radius, p_falloff, true)) {
		return;
	}
	const float strength = MIN(p_strength, LANDSCAPE_MAX_TOOL_STRENGTH);
	const float pressure = MIN(p_pressure, 1.0);
	const float rainfall = CLAMP(p_rainfall, 1, 512);
	const float scale = CLAMP(p_rain_scale, 1.0, 512.0);
	const float capacity = 0.1f * float(CLAMP(p_capacity, 0.1, 1.0));
	const float dissolution_rate = 0.07f * strength * pressure;
	const float downhill_altitude_scale = float(1.0 - 0.1 * strength * pressure);
	// With no dissolution, the only height change is the full-ratio detail pass.
	const int iterations = dissolve_ground ? MIN(p_iterations, LANDSCAPE_EROSION_MAX_ITERATIONS) : 0;
	const int area = patch.region.get_area();
	Vector<uint16_t> water;
	Vector<uint16_t> sediment;
	ERR_FAIL_COND(water.resize(area) != OK || sediment.resize(area) != OK);
	water.fill(0);
	sediment.fill(0);
	uint16_t *depth = water.ptrw();
	uint16_t *suspended = sediment.ptrw();
	uint16_t *ground = patch.packed_heights.ptrw();
	const Vector2i end = patch.footprint.get_end();
	const float *weight = patch.weights.ptr();
	const Vector2i noise_origin = _partition_sample_offset(height_segments_per_cell);
	for (int z = patch.footprint.position.y; dissolve_ground && z < end.y; ++z) {
		for (int x = patch.footprint.position.x; x < end.x; ++x, ++weight) {
			if (*weight >= 1.0) {
				const Vector2i sample(x, z);
				const float rain = landscape_noise(sample + noise_origin, scale, rainfall, p_rain_mode);
				if (rain > 0.0f) {
					depth[patch.index(sample)] = uint16_t(rain);
				}
			}
		}
	}
	for (int iteration = 0; iteration < iterations; ++iteration) {
		bool wet = false;
		weight = patch.weights.ptr();
		for (int z = patch.footprint.position.y; z < end.y; ++z) {
			for (int x = patch.footprint.position.x; x < end.x; ++x, ++weight) {
				if (*weight <= 0.0) {
					continue;
				}
				const Vector2i sample(x, z);
				const int source = patch.index(sample);
				if (depth[source] == 0 || !patch.has_sample(source)) {
					continue;
				}
				const float dissolved = dissolution_rate * depth[source] * *weight;
				if (ground[source] >= dissolved) {
					ground[source] -= uint16_t(dissolved);
					suspended[source] += uint16_t(dissolved);
				}
				const uint32_t level = uint32_t(ground[source]) + depth[source];
				int neighbors[8] = {};
				uint32_t differences[8] = {};
				uint32_t downhill_difference = 0;
				float average_level = 0.0f;
				int downhill_neighbors = 0;
				bool downhill_ground = false;
				for (int n = 0; n < 8; ++n) {
					const int target = patch.index(sample + NEIGHBORS[n]);
					if (!patch.has_sample(target)) {
						continue;
					}
					const uint32_t lower_level = uint32_t(ground[target]) + depth[target];
					if (level > lower_level) {
						neighbors[n] = target;
						differences[n] = level - lower_level;
						downhill_difference += differences[n];
						average_level += lower_level;
						++downhill_neighbors;
						downhill_ground |= ground[target] < ground[source];
					}
				}
				if (downhill_neighbors > 0) {
					average_level /= downhill_neighbors;
					if (downhill_ground) {
						average_level *= downhill_altitude_scale;
					}
					const uint32_t transferred_water = uint32_t(MIN(uint32_t(depth[source]), level - uint32_t(average_level)) * *weight);
					uint32_t discharged_water = 0;
					uint32_t discharged_sediment = 0;
					for (int n = 0; n < 8; ++n) {
						if (differences[n] > 0) {
							const uint32_t drained = uint32_t(transferred_water * float(differences[n]) / downhill_difference);
							const uint32_t solids = uint32_t(suspended[source] * float(drained) / depth[source]);
							depth[neighbors[n]] += uint16_t(drained);
							suspended[neighbors[n]] += uint16_t(solids);
							discharged_water += drained;
							discharged_sediment += solids;
						}
					}
					depth[source] -= uint16_t(discharged_water);
					suspended[source] -= uint16_t(discharged_sediment);
				}
				if (depth[source] > 0) {
					wet = true;
					depth[source] /= 2;
					const float excess = suspended[source] - capacity * depth[source];
					if (excess > 0.0f) {
						suspended[source] -= uint16_t(excess);
						ground[source] = uint16_t(uint32_t(float(ground[source]) + excess));
					}
				}
			}
		}
		if (!wet) {
			break;
		}
	}
	if (p_smooth) {
		Vector<float> filter_input;
		ERR_FAIL_COND(filter_input.resize(patch.footprint.get_area()) != OK);
		float *filtered_source = filter_input.ptrw();
		for (int z = patch.footprint.position.y; z < end.y; ++z) {
			const uint16_t *row = ground + patch.index(Vector2i(patch.footprint.position.x, z));
			for (int x = 0; x < patch.footprint.size.x; ++x) {
				*filtered_source++ = row[x];
			}
		}
		Vector<float> filtered;
		if (smooth_landscape_detail(patch.footprint, filter_input.ptr(), patch.footprint.size.x, p_detail_scale, filtered)) {
			const float *target = filtered.ptr();
			weight = patch.weights.ptr();
			for (int z = patch.footprint.position.y; z < end.y; ++z) {
				for (int x = patch.footprint.position.x; x < end.x; ++x, ++target, ++weight) {
					if (*weight > 0.0f) {
						uint16_t &value = ground[patch.index(Vector2i(x, z))];
						value = uint16_t(CLAMP(Math::lerp(float(value), *target, *weight), 0.0f, float(LANDSCAPE_MAX_PACKED_HEIGHT)));
					}
				}
			}
		}
	}
	patch.apply(*this);
}
#endif // TOOLS_ENABLED

void Terrain::hydro_erode_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_rainfall, real_t p_sediment_capacity, int p_iterations, real_t p_evaporation, real_t p_rain_wavelength, int p_rain_direction) {
	AdvancedSculptBrush brush;
	if (!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_rainfall) || p_rainfall <= 0.0 ||
			!Math::is_finite(p_sediment_capacity) || p_sediment_capacity <= 0.0 || !Math::is_finite(p_evaporation) ||
			!Math::is_finite(p_rain_wavelength) || p_rain_direction < 0 || p_rain_direction > 2 || p_iterations <= 0 ||
			!_prepare_advanced_sculpt_brush(p_global_hit, p_radius, p_falloff, brush)) {
		return;
	}
	const int area = brush.region.get_area();
	ERR_FAIL_COND_MSG(area > MAX_SIMULATION_SAMPLES, "The hydro erosion brush covers too many height samples. Reduce its radius.");
	Vector<float> eroded;
	Vector<float> brush_weights;
	Vector<float> water;
	Vector<float> sediment;
	Vector<float> next_heights;
	Vector<float> next_water;
	Vector<float> next_sediment;
	ERR_FAIL_COND(brush.copy_brush_samples(_sample_width(), heights.ptr(), eroded, brush_weights) != OK || water.resize(area) != OK || sediment.resize(area) != OK ||
			next_heights.resize(area) != OK || next_water.resize(area) != OK || next_sediment.resize(area) != OK);
	const float *mask = brush_weights.ptr();
	const int width = brush.region.size.x;
	const int height = brush.region.size.y;
	const real_t vertical_scale = brush.world_from_local.basis.get_column(1).length();
	const real_t rainfall = MIN(p_rainfall / vertical_scale, real_t(10000.0));
	const real_t wavelength = MAX(real_t(2.0), p_rain_wavelength / brush.step);
	const real_t strength = MIN(p_strength, real_t(1.0));
	const real_t water_retained = 1.0 - CLAMP(p_evaporation, real_t(0.0), real_t(1.0));
	const real_t capacity = MIN(p_sediment_capacity, real_t(4.0));
	const real_t slope_scale = vertical_scale / brush.step;
	float *rain = water.ptrw();
	sediment.fill(0.0f);
	for (int z = 0; z < height; ++z) {
		for (int x = 0; x < width; ++x) {
			const int index = z * width + x;
			real_t pattern = 1.0;
			if (p_rain_wavelength > 0.0 && mask[index] > 0.0f) {
				const Vector2i sample = brush.region.position + Vector2i(x, z);
				const real_t noise = continuous_noise(Vector2(sample) / wavelength, 0xab4b11f1U);
				pattern = p_rain_direction == 0 ? (1.0 + noise) * 0.5 : MAX(real_t(0.0), p_rain_direction == 1 ? noise : -noise);
			}
			rain[index] = rainfall * mask[index] * pattern;
		}
	}

	const int iterations = MIN(p_iterations, MAX_SIMULATION_ITERATIONS);
	for (int iteration = 0; iteration < iterations; ++iteration) {
		const float *ground = eroded.ptr();
		const float *water_depth = water.ptr();
		const float *carried = sediment.ptr();
		float *terrain_next = next_heights.ptrw();
		next_water.fill(0.0f);
		next_sediment.fill(0.0f);
		float *water_next = next_water.ptrw();
		float *sediment_next = next_sediment.ptrw();
		bool wet = false;
		for (int z = 0; z < height; ++z) {
			for (int x = 0; x < width; ++x) {
				const int index = z * width + x;
				terrain_next[index] = ground[index];
				const real_t available_water = water_depth[index];
				if (available_water <= CMP_EPSILON || mask[index] <= 0.0f) {
					terrain_next[index] += carried[index];
					continue;
				}
				wet = true;
				const real_t ground_height = ground[index];
				const real_t fluid_height = ground_height + available_water;
				int destinations[8] = {};
				real_t flows[8] = {};
				real_t total_flow = 0.0;
				real_t max_flow = 0.0;
				real_t downhill = 0.0;
				for (int n = 0; n < 8; ++n) {
					const Vector2i neighbor = Vector2i(x, z) + NEIGHBORS[n];
					if (neighbor.x < 0 || neighbor.x >= width || neighbor.y < 0 || neighbor.y >= height) {
						continue;
					}
					const int target = neighbor.y * width + neighbor.x;
					const real_t inverse_distance = n < 4 ? real_t(1.0) : real_t(0.7071067811865475);
					const real_t flow = MAX(real_t(0.0), fluid_height - (real_t(ground[target]) + water_depth[target])) * inverse_distance * MIN(mask[index], mask[target]);
					destinations[n] = target;
					flows[n] = flow;
					total_flow += flow;
					max_flow = MAX(max_flow, flow);
					if (flow > 0.0) {
						downhill = MAX(downhill, (ground_height - ground[target]) * inverse_distance);
					}
				}

				const real_t transferred = MIN(available_water * 0.7, max_flow * 0.5);
				const real_t carrying_capacity = capacity * transferred * MIN(downhill * slope_scale, real_t(4.0));
				const real_t available_sediment = carried[index];
				const real_t dissolution = carrying_capacity - available_sediment;
				const real_t soil_change = dissolution > 0.0 ? MIN(dissolution, downhill) * strength * mask[index] * 0.35 : dissolution * 0.5;
				terrain_next[index] -= soil_change;
				const real_t carried_after_exchange = available_sediment + soil_change;
				water_next[index] += available_water;
				sediment_next[index] += carried_after_exchange;
				if (total_flow > CMP_EPSILON && transferred > CMP_EPSILON) {
					add_transfer(water_next, index, destinations, flows, total_flow, transferred);
					add_transfer(sediment_next, index, destinations, flows, total_flow, carried_after_exchange * transferred / available_water);
				}
			}
		}
		for (int i = 0; i < area; ++i) {
			water_next[i] = MAX(0.0f, float(water_next[i] * water_retained));
			const real_t excess = MAX(real_t(0.0), real_t(sediment_next[i]) - water_next[i] * capacity);
			terrain_next[i] += excess;
			sediment_next[i] = MAX(0.0f, float(sediment_next[i] - excess));
		}
		SWAP(eroded, next_heights);
		SWAP(water, next_water);
		SWAP(sediment, next_sediment);
		if (!wet) {
			break;
		}
	}

	// Return the remaining suspended material when the virtual water drains.
	float *result = eroded.ptrw();
	const float *remaining = sediment.ptr();
	for (int i = 0; i < area; ++i) {
		result[i] += remaining[i];
	}
	_apply_advanced_sculpt_samples(brush.region, eroded);
}
