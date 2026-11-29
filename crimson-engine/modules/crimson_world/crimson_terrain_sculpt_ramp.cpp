#include "crimson_terrain.h"

namespace {
// Landscape scanlines include their left/top edge and exclude their right/bottom edge.
Vector2i ramp_scanline(const Vector2 (&p_corners)[4], int p_row, int p_width) {
	real_t first = p_width;
	real_t last = -1.0;
	for (int i = 0; i < 4; ++i) {
		const Vector2 a = p_corners[i];
		const Vector2 b = p_corners[(i + 1) % 4];
		if (p_row >= MIN(a.y, b.y) && p_row < MAX(a.y, b.y)) {
			const real_t edge = Math::lerp(a.x, b.x, (p_row - a.y) / (b.y - a.y));
			first = MIN(first, edge);
			last = MAX(last, edge);
		}
	}
	return Vector2i(CLAMP(Math::ceil(first), real_t(0), real_t(p_width)), CLAMP(Math::ceil(last), real_t(0), real_t(p_width)));
}

constexpr float LANDSCAPE_HEIGHT_UNITS = 128.0f;
constexpr float LANDSCAPE_HEIGHT_BIAS = 32768.0f;
constexpr float LANDSCAPE_HEIGHT_MAX = 65535.0f;
} // namespace

void CrimsonTerrain::apply_height_ramp(Vector3 p_global_from, Vector3 p_global_to, real_t p_width, real_t p_side_falloff, real_t p_strength) {
#ifdef TOOLS_ENABLED
	if (height_stroke_editor_brush) {
		apply_landscape_editor_ramp(p_global_from, p_global_to, p_width, p_side_falloff);
		return;
	}
#endif
	_apply_height_ramp_profile(p_global_from, p_global_to, p_width, p_side_falloff, p_strength, false);
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::apply_landscape_editor_ramp(Vector3 p_global_from, Vector3 p_global_to, real_t p_width, real_t p_side_falloff) {
	const real_t horizontal_scale = get_global_transform().basis.get_column(0).length();
	if (Math::is_finite(horizontal_scale) && horizontal_scale > CMP_EPSILON) {
		_apply_height_ramp_profile(p_global_from, p_global_to, p_width / horizontal_scale, p_side_falloff, 1.0, true);
	}
}
#endif

void CrimsonTerrain::_apply_height_ramp_profile(Vector3 p_global_from, Vector3 p_global_to, real_t p_width, real_t p_side_falloff, real_t p_strength, bool p_landscape_profile) {
	if (!_has_height_data() || !p_global_from.is_finite() || !p_global_to.is_finite() ||
			!Math::is_finite(p_width) || !Math::is_finite(p_side_falloff) || !Math::is_finite(p_strength) || p_width <= 0 || p_strength <= 0) {
		return;
	}

	const Vector3 from = to_local(p_global_from);
	const Vector3 to = to_local(p_global_to);
	const Vector2 start(from.x, from.z);
	const Vector2 end(to.x, to.z);
	const Vector2 delta = end - start;
	const real_t length_squared = delta.length_squared();
	if (!from.is_finite() || !to.is_finite() || !Math::is_finite(length_squared) || length_squared <= CMP_EPSILON2) {
		return;
	}

	const int width = _sample_width();
	const int depth = _sample_depth();
	const real_t step = real_t(cell_size) / get_height_segments_per_cell();
	const real_t half_width = p_width * real_t(0.5);
	const Vector2 padding(half_width, half_width);
	const Vector2 limit(width - 1, depth - 1);
	Vector2i first_sample(((start.min(end) - padding) / step).floor().clamp(Vector2(), limit));
	Vector2i last_sample(((start.max(end) + padding) / step).ceil().clamp(Vector2(), limit));
#ifdef TOOLS_ENABLED
	if (p_landscape_profile) {
		const Rect2i loaded = get_editor_terrain_height_extent();
		if (!loaded.has_area()) {
			return;
		}
		first_sample = first_sample.max(loaded.position);
		last_sample = last_sample.min(loaded.get_end() - Vector2i(1, 1));
		if (first_sample.x > last_sample.x || first_sample.y > last_sample.y) {
			return;
		}
	}
#endif
	const real_t strength = MIN(p_strength, real_t(1));
	const real_t side_falloff = CLAMP(p_side_falloff, real_t(0), real_t(1));
	const real_t inverse_length_squared = 1 / length_squared;
	const real_t half_width_squared = half_width * half_width;
	const Vector2 side = Vector2(-delta.y, delta.x) * (half_width / Math::sqrt(length_squared));
	const Vector2 corners[] = { (start - side) / step, (start + side) / step, (end + side) / step, (end - side) / step };

	Vector2i changed_first(width, depth);
	Vector2i changed_last(-1, -1);
	const bool layered = p_landscape_profile && height_edit_layers.is_enabled();
	const Rect2i bounds(first_sample, last_sample - first_sample + Vector2i(1, 1));
	Vector<float> layer_samples = layered ? _read_height_layer_tool_samples(bounds, false) : Vector<float>();
	if (layered && (!can_edit_active_height_edit_layer() || layer_samples.size() != bounds.get_area())) {
		return;
	}
	float *samples = layered ? layer_samples.ptrw() : heights.ptrw();
	for (int z = first_sample.y; z <= last_sample.y; ++z) {
		int x_min = first_sample.x;
		int x_max = last_sample.x;
		if (p_landscape_profile) {
			const Vector2i span = ramp_scanline(corners, z, width);
			x_min = MAX(span.x, first_sample.x);
			x_max = MIN(span.y - 1, last_sample.x);
			if (x_min > x_max) {
				continue;
			}
		} else if (!Math::is_zero_approx(delta.y)) {
			const real_t across_z = z * step - start.y;
			const real_t t_first = CLAMP((across_z - half_width) / delta.y, real_t(0), real_t(1));
			const real_t t_last = CLAMP((across_z + half_width) / delta.y, real_t(0), real_t(1));
			const real_t x_first = start.x + delta.x * t_first;
			const real_t x_last = start.x + delta.x * t_last;
			x_min = CLAMP(Math::floor((MIN(x_first, x_last) - half_width) / step), x_min, x_max);
			x_max = CLAMP(Math::ceil((MAX(x_first, x_last) + half_width) / step), x_min, x_max);
		}
		if (!layered) {
			_capture_height_patch(Rect2i(x_min, z, x_max - x_min + 1, 1));
		}
		for (int x = x_min; x <= x_max; ++x) {
#ifdef TOOLS_ENABLED
			if (p_landscape_profile && !is_editor_terrain_height_sample_loaded(Vector2i(x, z))) {
				continue;
			}
#endif
			const Vector2 offset = Vector2(x, z) * step - start;
			const real_t along = offset.dot(delta) * inverse_length_squared;
			const real_t progress = CLAMP(along, real_t(0), real_t(1));
			const real_t distance_squared = (offset - delta * progress).length_squared();
			if (!p_landscape_profile && (distance_squared >= half_width_squared || !_is_height_sculpt_sample_allowed(Vector2i(x, z)))) {
				continue;
			}
			const real_t edge_distance = Math::sqrt(distance_squared) / half_width;
			const int index = layered ? (z - bounds.position.y) * bounds.size.x + x - bounds.position.x : z * width + x;
			const real_t target = Math::lerp(from.y, to.y, progress);
			float height;
			if (p_landscape_profile) {
				const real_t shoulder = side_falloff > 0.0 ? CLAMP((1.0 - edge_distance) / side_falloff, real_t(0.0), real_t(1.0)) : 1.0;
				const float weight = 0.5 - 0.5 * Math::cos(shoulder * Math::PI);
				const float source = Math::round(CLAMP(samples[index] * LANDSCAPE_HEIGHT_UNITS + LANDSCAPE_HEIGHT_BIAS, 0.0f, LANDSCAPE_HEIGHT_MAX));
				const float packed_target = target * LANDSCAPE_HEIGHT_UNITS + LANDSCAPE_HEIGHT_BIAS;
				const float packed_result = Math::floor(CLAMP(Math::lerp(source, packed_target, weight), 0.0f, LANDSCAPE_HEIGHT_MAX));
				if (packed_result == source) {
					continue;
				}
				height = (packed_result - LANDSCAPE_HEIGHT_BIAS) / LANDSCAPE_HEIGHT_UNITS;
			} else {
				const real_t weight = _height_brush_falloff(edge_distance, side_falloff);
				height = Math::lerp(real_t(samples[index]), target, strength * weight);
			}
			if (height != samples[index] && Math::is_finite(height)) {
				samples[index] = height;
				changed_first = changed_first.min(Vector2i(x, z));
				changed_last = changed_last.max(Vector2i(x, z));
			}
		}
	}
	if (changed_last.x >= 0) {
		if (layered) {
			_apply_height_layer_tool_samples(bounds, layer_samples, false, false);
		} else {
			_update_changed_samples(changed_first, changed_last);
		}
	}
}
