#include "crimson_terrain.h"
#include "crimson_terrain_region_source.h"
#include "crimson_terrain_visibility.h"

#include "core/io/image.h"
#include "core/object/class_db.h"
#include "scene/resources/texture.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr int SCULPT_CLIPBOARD_VERSION = 1;
constexpr int MAX_SCULPT_CLIPBOARD_SIDE = CrimsonTerrain::MAX_CELLS_PER_AXIS * CrimsonTerrain::MAX_HEIGHT_SEGMENTS_PER_CELL + 1;
constexpr int MAX_SCULPT_TEXTURE_SIDE = 1024;
constexpr int REGION_MASK_BLOCK_SIDE = 32;
constexpr int REGION_MASK_BLOCK_SIZE = REGION_MASK_BLOCK_SIDE * REGION_MASK_BLOCK_SIDE;
constexpr float LANDSCAPE_HEIGHT_UNITS = 128.0f;
constexpr float LANDSCAPE_HEIGHT_BIAS = 32768.0f;
constexpr float LANDSCAPE_HEIGHT_MAX = 65535.0f;

float encode_landscape_height(real_t p_height) {
	return Math::round(CLAMP(float(p_height) * LANDSCAPE_HEIGHT_UNITS + LANDSCAPE_HEIGHT_BIAS, 0.0f, LANDSCAPE_HEIGHT_MAX));
}

float blend_landscape_height(float p_original, real_t p_target, real_t p_weight) {
	const float original = encode_landscape_height(p_original);
	const float target = encode_landscape_height(p_target);
	const float result = Math::floor(Math::lerp(original, target, float(p_weight)));
	return result == original ? p_original : (result - LANDSCAPE_HEIGHT_BIAS) / LANDSCAPE_HEIGHT_UNITS;
}

bool terrain_local_position(const CrimsonTerrain &p_terrain, const Vector3 &p_position, Vector3 &r_position) {
	const Transform3D world_from_local = p_terrain.is_inside_tree() ? p_terrain.get_global_transform() : p_terrain.get_transform();
	if (!p_position.is_finite() || !world_from_local.is_finite() || world_from_local.basis.determinant() == 0) {
		return false;
	}
	r_position = world_from_local.affine_inverse().xform(p_position);
	return r_position.is_finite();
}

real_t interpolate_clipboard_height(const float *p_heights, const float *p_coverage, Vector2i p_size, Vector2 p_coordinate, real_t p_original, bool p_gizmo, real_t p_height_scale, real_t p_height_shift) {
	const Vector2i last = p_size - Vector2i(1, 1);
	const Vector2 point = p_gizmo ? p_coordinate : p_coordinate.clamp(Vector2(), Vector2(last));
	const Vector2i first = Vector2i(point.floor());
	const Vector2i next = p_gizmo ? first + Vector2i(1, 1) : (first + Vector2i(1, 1)).min(last);
	const Vector2 fraction = point - Vector2(first);
	const auto sample = [&](int p_x, int p_y) -> real_t {
		if (p_x < 0 || p_y < 0 || p_x >= p_size.x || p_y >= p_size.y) {
			return p_original;
		}
		const int index = p_y * p_size.x + p_x;
		const real_t target = (p_heights ? real_t(p_heights[index]) : real_t(0)) * p_height_scale + p_height_shift;
		return p_coverage ? Math::lerp(p_original, target, real_t(p_coverage[index])) : target;
	};
	return Math::lerp(Math::lerp(sample(first.x, first.y), sample(next.x, first.y), fraction.x),
			Math::lerp(sample(first.x, next.y), sample(next.x, next.y), fraction.x), fraction.y);
}

int region_mask_offset(Vector2i p_local) {
	return p_local.y * REGION_MASK_BLOCK_SIDE + p_local.x;
}

real_t read_region_mask_sample(const Dictionary &p_blocks, Vector2i p_sample) {
	const Variant *entry = p_blocks.getptr(p_sample / REGION_MASK_BLOCK_SIDE);
	if (!entry) {
		return 0.0;
	}
	const PackedFloat32Array weights = *entry;
	return weights[region_mask_offset(p_sample % REGION_MASK_BLOCK_SIDE)];
}
} // namespace

void CrimsonTerrain::_bind_region_sculpt_methods() {
	ClassDB::bind_method(D_METHOD("copy_height_region", "local_meters", "include_paint"), &CrimsonTerrain::copy_height_region, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("paste_height_region", "global_center", "clipboard", "strength", "rotation_degrees", "edge_feather_meters", "mode", "include_paint"), &CrimsonTerrain::paste_height_region, DEFVAL(1.0), DEFVAL(0.0), DEFVAL(0.0), DEFVAL(0), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("mirror_height_region", "local_meters", "direction", "smoothing", "include_paint"), &CrimsonTerrain::mirror_height_region, DEFVAL(0), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_height_region_mask", "local_meters", "inverted"), &CrimsonTerrain::set_height_region_mask, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_height_region_mask_enabled", "enabled"), &CrimsonTerrain::set_height_region_mask_enabled);
	ClassDB::bind_method(D_METHOD("set_height_region_mask_inverted", "inverted"), &CrimsonTerrain::set_height_region_mask_inverted);
	ClassDB::bind_method(D_METHOD("get_height_region_mask_state"), &CrimsonTerrain::get_height_region_mask_state);
	ClassDB::bind_method(D_METHOD("set_height_region_mask_state", "state"), &CrimsonTerrain::set_height_region_mask_state);
	ClassDB::bind_method(D_METHOD("sample_height_region_selection", "local_meters"), &CrimsonTerrain::sample_height_region_selection);
	ADD_SIGNAL(MethodInfo("height_region_mask_changed"));
	ClassDB::bind_method(D_METHOD("clear_height_region_mask"), &CrimsonTerrain::clear_height_region_mask);
	ClassDB::bind_method(D_METHOD("has_height_region_mask"), &CrimsonTerrain::has_height_region_mask);
	ClassDB::bind_method(D_METHOD("set_sculpt_falloff_curve", "curve"), &CrimsonTerrain::set_sculpt_falloff_curve);
	ClassDB::bind_method(D_METHOD("get_sculpt_falloff_curve"), &CrimsonTerrain::get_sculpt_falloff_curve);
	ClassDB::bind_method(D_METHOD("set_sculpt_brush_shape", "shape"), &CrimsonTerrain::set_sculpt_brush_shape);
	ClassDB::bind_method(D_METHOD("get_sculpt_brush_shape"), &CrimsonTerrain::get_sculpt_brush_shape);
	ClassDB::bind_method(D_METHOD("set_sculpt_brush_texture", "texture"), &CrimsonTerrain::set_sculpt_brush_texture);
	ClassDB::bind_method(D_METHOD("get_sculpt_brush_texture"), &CrimsonTerrain::get_sculpt_brush_texture);
	ClassDB::bind_method(D_METHOD("set_sculpt_brush_angle", "degrees"), &CrimsonTerrain::set_sculpt_brush_angle);
	ClassDB::bind_method(D_METHOD("get_sculpt_brush_angle"), &CrimsonTerrain::get_sculpt_brush_angle);
	ClassDB::bind_method(D_METHOD("set_sculpt_brush_pattern_size", "meters"), &CrimsonTerrain::set_sculpt_brush_pattern_size);
	ClassDB::bind_method(D_METHOD("get_sculpt_brush_pattern_size"), &CrimsonTerrain::get_sculpt_brush_pattern_size);
	ClassDB::bind_method(D_METHOD("erase_height_brush", "global_hit", "radius", "strength", "falloff"), &CrimsonTerrain::erase_height_brush);
	BIND_ENUM_CONSTANT(SCULPT_FALLOFF_SMOOTH);
	BIND_ENUM_CONSTANT(SCULPT_FALLOFF_LINEAR);
	BIND_ENUM_CONSTANT(SCULPT_FALLOFF_SPHERICAL);
	BIND_ENUM_CONSTANT(SCULPT_FALLOFF_TIP);
	BIND_ENUM_CONSTANT(SCULPT_BRUSH_CIRCLE);
	BIND_ENUM_CONSTANT(SCULPT_BRUSH_ALPHA);
	BIND_ENUM_CONSTANT(SCULPT_BRUSH_PATTERN);
}

Rect2i CrimsonTerrain::_height_samples_in_rect(const Rect2 &p_local_meters) const {
	if (!p_local_meters.is_finite() || !_has_height_data()) {
		return Rect2i();
	}
	const Rect2 region = p_local_meters.abs();
	if (!region.is_finite() || !region.has_area()) {
		return Rect2i();
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector2 limit = Vector2(_sample_width() - 1, _sample_depth() - 1);
	if (region.position.x > limit.x * step || region.position.y > limit.y * step || region.get_end().x < 0 || region.get_end().y < 0) {
		return Rect2i();
	}
	const Vector2i first = Vector2i((region.position / step).clamp(Vector2(), limit).round());
	const Vector2i last = Vector2i((region.get_end() / step).clamp(Vector2(), limit).round());
	return Rect2i(first, last - first + Vector2i(1, 1));
}

Dictionary CrimsonTerrain::copy_height_region(const Rect2 &p_local_meters, bool p_include_paint) const {
	const Rect2i region = _height_samples_in_rect(p_local_meters);
	if (!region.has_area()) {
		return Dictionary();
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	PackedFloat32Array values;
	ERR_FAIL_COND_V(values.resize(region.get_area()) != OK, Dictionary());
	const int width = _sample_width();
	const float *source = heights.ptr() + region.position.y * width + region.position.x;
	float *destination = values.ptrw();
	for (int row = 0; row < region.size.y; ++row) {
		std::memcpy(destination + row * region.size.x, source + row * width, region.size.x * sizeof(float));
	}
	Dictionary clip;
	clip["version"] = SCULPT_CLIPBOARD_VERSION;
	clip["size"] = region.size;
	clip["step"] = step;
	clip["extent"] = Vector2(region.size - Vector2i(1, 1)) * step;
	clip["heights"] = values;
	if (p_include_paint) {
		_copy_region_paint(region, clip);
	}
	if (height_sculpt_region_enabled && has_height_region_mask()) {
		PackedFloat32Array selection;
		ERR_FAIL_COND_V(selection.resize(region.get_area()) != OK, Dictionary());
		float *ratios = selection.ptrw();
		for (int z = 0; z < region.size.y; ++z) {
			for (int x = 0; x < region.size.x; ++x) {
				const Vector2 local = Vector2(region.position + Vector2i(x, z)) * step;
				ratios[z * region.size.x + x] = sample_height_region_selection(local);
			}
		}
		clip["coverage"] = selection;
	}
	return clip;
}

#ifdef TOOLS_ENABLED
Rect2i CrimsonTerrain::get_editor_terrain_height_extent() const {
	if (hidden_overview_cells.is_empty() && landscape_component_levels.is_empty() && inactive_terrain_components.is_empty()) {
		return Rect2i(Vector2i(), cell_count * height_segments_per_cell + Vector2i(1, 1));
	}
	Rect2i loaded;
	for (int z = 0; z < cell_count.y; ++z) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, z);
			if (!is_editor_terrain_component_loaded(cell)) {
				continue;
			}
			const Rect2i samples(cell * height_segments_per_cell, Vector2i(height_segments_per_cell + 1, height_segments_per_cell + 1));
			loaded = loaded.has_area() ? loaded.merge(samples) : samples;
		}
	}
	return loaded;
}

bool CrimsonTerrain::is_editor_terrain_height_sample_loaded(Vector2i p_sample) const {
	if (hidden_overview_cells.is_empty() && landscape_component_levels.is_empty()) {
		return _has_component_at_sample(p_sample);
	}
	const Vector2i cell = p_sample / height_segments_per_cell;
	const bool column_edge = p_sample.x % height_segments_per_cell == 0;
	const bool row_edge = p_sample.y % height_segments_per_cell == 0;
	return is_editor_terrain_component_loaded(cell) ||
			(column_edge && is_editor_terrain_component_loaded(cell - Vector2i(1, 0))) ||
			(row_edge && is_editor_terrain_component_loaded(cell - Vector2i(0, 1))) ||
			(column_edge && row_edge && is_editor_terrain_component_loaded(cell - Vector2i(1, 1)));
}

Dictionary CrimsonTerrain::copy_landscape_editor_region(Vector2 p_local_center, Vector2 p_size, real_t p_rotation_degrees, real_t p_bottom, real_t p_height, bool p_include_paint) const {
	const real_t top = p_bottom + p_height;
	if (!_has_height_data() || !p_local_center.is_finite() || !p_size.is_finite() || !Math::is_finite(p_rotation_degrees) || !Math::is_finite(p_bottom) ||
			!Math::is_finite(top) || p_height <= 0.0 || p_size.x <= 0.0 || p_size.y <= 0.0) {
		return Dictionary();
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector2 dimensions = (p_size / step).ceil();
	if (dimensions.x > MAX_SCULPT_CLIPBOARD_SIDE || dimensions.y > MAX_SCULPT_CLIPBOARD_SIDE) {
		return Dictionary();
	}
	const Vector2i count(dimensions);
	const real_t angle = Math::deg_to_rad(p_rotation_degrees);
	const Vector2 half = (p_size - Vector2(step, step)) * 0.5;
	const Vector2 bounds = p_size * (Math::abs(Math::cos(angle)) * 0.5) + Vector2(p_size.y, p_size.x) * (Math::abs(Math::sin(angle)) * 0.5);
	const Rect2i requested = _height_samples_in_rect(Rect2(p_local_center - bounds, bounds * 2.0).grow(step));
	const bool restrict_source = !hidden_overview_cells.is_empty() || !landscape_component_levels.is_empty() || !inactive_terrain_components.is_empty();
	CrimsonTerrainRegionSource source_area(*this, restrict_source ? requested : Rect2i());
	CrimsonTerrainRegionSource::BorderValues source_borders;
	const Rect2i paint_bounds = restrict_source ? source_area.get_resident_height_extent() : requested;
	if (!paint_bounds.has_area()) {
		return Dictionary();
	}
	PackedFloat32Array values;
	ERR_FAIL_COND_V(values.resize(count.x * count.y) != OK, Dictionary());
	const bool use_selection = height_sculpt_region_enabled && has_height_region_mask();
	const bool use_coverage = use_selection || restrict_source;
	PackedFloat32Array coverage;
	if (use_coverage) {
		ERR_FAIL_COND_V(coverage.resize(values.size()) != OK, Dictionary());
	}
	float *destination = values.ptrw();
	float *selection = use_coverage ? coverage.ptrw() : nullptr;
	const Vector2i height_size(_sample_width(), _sample_depth());
	const float *source = heights.ptr();
	const bool read_active_layer = height_edit_layers.is_enabled();
	const Rect2i layer_region = restrict_source ? source_area.get_source_height_read_extent() : requested;
	PackedFloat32Array layer_heights;
	if (read_active_layer) {
		layer_heights = _read_height_layer_tool_samples(layer_region, true);
		ERR_FAIL_COND_V(layer_heights.size() != layer_region.get_area() || layer_heights.is_empty(), Dictionary());
	}
	const float *layer_data = layer_heights.ptr();
	const auto read_packed_height = [&](Vector2i p_at) -> real_t {
		if (read_active_layer) {
			const Vector2i relative = p_at - layer_region.position;
			return encode_landscape_height(layer_data[relative.y * layer_region.size.x + relative.x]);
		}
		return encode_landscape_height(source[p_at.y * height_size.x + p_at.x]);
	};
	const Rect2i source_bounds = restrict_source ? paint_bounds : requested;
	const Vector2i last_source = source_bounds.get_end() - Vector2i(1, 1);
	PackedFloat32Array visibility;
	Dictionary source_visibility;
	float *visibility_data = nullptr;
	if (p_include_paint) {
		source_visibility = read_active_layer ? Dictionary(visibility_edit_vertices.get(_get_height_tool_layer(), Dictionary())) : visibility_base_vertices;
		if (!source_visibility.is_empty()) {
			ERR_FAIL_COND_V(visibility.resize_initialized(values.size()) != OK, Dictionary());
			visibility_data = visibility.ptrw();
		}
	}
	const auto read_visibility = [&](Vector2i p_at) -> real_t {
		const Vector2i at = p_at.clamp(source_bounds.position, last_source);
		return restrict_source && !is_editor_terrain_height_sample_loaded(at) ? 0 : CrimsonTerrainVisibility::sample_vertex(source_visibility, at);
	};
	real_t minimum = INFINITY;
	real_t maximum = -INFINITY;
	for (int z = 0; z < count.y; ++z) {
		for (int x = 0; x < count.x; ++x) {
			const Vector2 local = p_local_center + ((Vector2(x, z) * step - half).rotated(angle));
			const Vector2 source_sample = local / step;
			const int i = z * count.x + x;
			const Vector2i base = source_sample.floor();
			const Vector2 fraction = source_sample - Vector2(base);
			real_t value;
			if (restrict_source || read_active_layer) {
				const Vector2i offsets[] = { Vector2i(), Vector2i(1, 0), Vector2i(0, 1), Vector2i(1, 1) };
				real_t vertices[4] = {};
				bool available = true;
				for (int corner = 0; corner < 4; ++corner) {
					const Vector2i at = (base + offsets[corner]).clamp(source_bounds.position, last_source);
					real_t packed_height = 0;
					if (restrict_source) {
						if (!source_area.sample(at, height_segments_per_cell, read_packed_height, source_borders, packed_height)) {
							available = false;
							break;
						}
					} else {
						packed_height = read_packed_height(at);
					}
					vertices[corner] = CLAMP((packed_height - LANDSCAPE_HEIGHT_BIAS) / LANDSCAPE_HEIGHT_UNITS, p_bottom, top);
				}
				if (!available) {
					destination[i] = 0.0f;
					selection[i] = 0.0f;
					continue;
				}
				value = Math::lerp(Math::lerp(vertices[0], vertices[1], fraction.x), Math::lerp(vertices[2], vertices[3], fraction.x), fraction.y);
			} else {
				value = CLAMP(interpolate_clipboard_height(source, nullptr, height_size, source_sample, 0.0, false, 1.0, 0.0), p_bottom, top);
			}
			destination[i] = value;
			const real_t amount = use_selection ? sample_height_region_selection(local) : 1.0;
			if (selection) {
				selection[i] = amount;
			}
			if (amount > 0.0) {
				minimum = MIN(minimum, value);
				maximum = MAX(maximum, value);
				if (visibility_data) {
					const real_t first = Math::lerp(read_visibility(base), read_visibility(base + Vector2i(1, 0)), fraction.x);
					const real_t second = Math::lerp(read_visibility(base + Vector2i(0, 1)), read_visibility(base + Vector2i(1, 1)), fraction.x);
					visibility_data[i] = Math::lerp(first, second, fraction.y);
				}
			}
		}
	}
	if (!Math::is_finite(minimum) || !Math::is_finite(maximum)) {
		return Dictionary();
	}
	Dictionary clip;
	clip["version"] = SCULPT_CLIPBOARD_VERSION;
	clip["size"] = count;
	clip["step"] = step;
	clip["extent"] = (Vector2(count) - Vector2(1, 1)) * step;
	clip["heights"] = values;
	clip["gizmo_source_size"] = p_size;
	clip["gizmo_source_center"] = p_local_center;
	clip["gizmo_source_rotation"] = angle;
	clip["gizmo_source_bottom"] = p_bottom;
	clip["gizmo_source_height"] = p_height;
	clip["gizmo_data_bottom"] = minimum;
	clip["gizmo_source_relief"] = maximum - minimum;
	if (use_coverage) {
		clip["coverage"] = coverage;
	}
	if (p_include_paint) {
		if (restrict_source) {
			clip["gizmo_source_residency"] = true;
		}
		if (visibility.count(0.0f) == visibility.size()) {
			visibility.clear();
		}
		// An empty visibility array represents a copied clear channel. Height-only clips omit it.
		clip["gizmo_visibility"] = visibility;
		_copy_region_paint(paint_bounds, clip);
	}
	return clip;
}

bool CrimsonTerrain::paste_landscape_editor_region(Vector3 p_global_center, const Dictionary &p_clip, Vector3 p_scale, real_t p_rotation_degrees, real_t p_falloff, int p_mode, bool p_include_paint) {
	return _paste_height_region(p_global_center, p_clip, 1.0, p_rotation_degrees, p_falloff, p_mode, p_include_paint, p_scale, true);
}

bool CrimsonTerrain::paste_landscape_editor_brush(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, real_t p_strength, real_t p_pressure,
		Vector3 p_global_center, const Dictionary &p_clip, const Vector3 &p_scale, real_t p_rotation_degrees, int p_mode, bool p_include_paint) {
	if (!Math::is_finite(p_pressure) || p_pressure <= 0.0 || !Math::is_finite(p_strength) || p_strength <= 0.0) {
		return false;
	}
	RegionPasteBrush brush;
	if (!_build_landscape_editor_brush(p_points, p_radius, p_falloff, brush.bounds, brush.weights, false)) {
		return false;
	}
	return _paste_height_region(p_global_center, p_clip, p_strength * MIN(p_pressure, real_t(1)), p_rotation_degrees, 0.0, p_mode, p_include_paint, p_scale, true, &brush);
}
#endif

real_t CrimsonTerrain::RegionPasteBrush::get_weight(Vector2i p_sample) const {
	if (!bounds.has_point(p_sample)) {
		return 0.0;
	}
	const Vector2i relative = p_sample - bounds.position;
	return weights[relative.y * bounds.size.x + relative.x];
}

real_t CrimsonTerrain::RegionPasteBrush::interpolate_weight(Vector2 p_sample) const {
	const Vector2i first = p_sample.floor();
	const Vector2 fraction = p_sample - Vector2(first);
	const real_t top = Math::lerp(get_weight(first), get_weight(first + Vector2i(1, 0)), fraction.x);
	const real_t bottom = Math::lerp(get_weight(first + Vector2i(0, 1)), get_weight(first + Vector2i(1, 1)), fraction.x);
	return Math::lerp(top, bottom, fraction.y);
}

real_t CrimsonTerrain::_region_paste_weight(const Vector2 &p_offset, const Vector2 &p_half_extent, real_t p_edge) const {
	const Vector2 distance = p_offset.abs();
	const Vector2 remaining = p_half_extent - distance;
	if (remaining.x < -CMP_EPSILON || remaining.y < -CMP_EPSILON) {
		return 0.0;
	}
	if (p_edge <= 0.0) {
		return 1.0;
	}
	if (!height_stroke_editor_brush) {
		return Math::smoothstep(real_t(0), p_edge, MIN(remaining.x, remaining.y));
	}

	// In the Gizmo brush the rectangular footprint is normalized before the two falloff factors are combined.
	const real_t falloff = MIN(p_edge / p_half_extent.x, real_t(1));
	if (falloff <= 0.0) {
		return 1.0;
	}
	const real_t inner_radius = 1.0 - falloff;
	const Vector2 normalized = distance / p_half_extent;
	const real_t radius = normalized.length();
	if (radius <= inner_radius) {
		return 1.0;
	}
	const Vector2 one(1, 1);
	const Vector2 factors = one - (normalized * ((1.0 - inner_radius / radius) / falloff)).clamp(Vector2(), one);
	return Math::smoothstep(real_t(0), real_t(1), factors.x * factors.y);
}

bool CrimsonTerrain::paste_height_region(Vector3 p_global_center, const Dictionary &p_clip, real_t p_strength, real_t p_rotation_degrees, real_t p_edge_feather_meters, int p_mode, bool p_include_paint) {
	return _paste_height_region(p_global_center, p_clip, p_strength, p_rotation_degrees, p_edge_feather_meters, p_mode, p_include_paint, Vector3(1, 1, 1), false);
}

bool CrimsonTerrain::_paste_height_region(Vector3 p_global_center, const Dictionary &p_clip, real_t p_strength, real_t p_rotation_degrees, real_t p_edge_feather_meters, int p_mode, bool p_include_paint, const Vector3 &p_scale, bool p_gizmo, const RegionPasteBrush *p_brush) {
	if (!_has_height_data() || !Math::is_finite(p_strength) || p_strength <= 0 || !Math::is_finite(p_rotation_degrees) ||
			!Math::is_finite(p_edge_feather_meters) || !p_scale.is_finite() || Math::abs(p_scale.x) <= CMP_EPSILON || Math::abs(p_scale.z) <= CMP_EPSILON ||
			p_scale.y <= 0.0 || p_mode < 0 || p_mode > 2 || int(p_clip.get("version", 0)) != SCULPT_CLIPBOARD_VERSION) {
		return false;
	}
	const Vector2i clip_size = p_clip.get("size", Vector2i());
	const real_t clip_step = p_clip.get("step", 0.0);
	const PackedFloat32Array clip = p_clip.get("heights", PackedFloat32Array());
	const PackedFloat32Array coverage = p_clip.get("coverage", PackedFloat32Array());
	if (clip_size.x < 1 || clip_size.y < 1 || clip_size.x > MAX_SCULPT_CLIPBOARD_SIDE || clip_size.y > MAX_SCULPT_CLIPBOARD_SIDE ||
			clip.size() != int64_t(clip_size.x) * clip_size.y || !Math::is_finite(clip_step) || clip_step <= 0.0) {
		return false;
	}
	if (!coverage.is_empty() && (coverage.size() != clip.size() ||
			!std::all_of(coverage.begin(), coverage.end(), [](float p_weight) { return p_weight >= 0.0f && p_weight <= 1.0f; }))) {
		return false;
	}
	// Both editor paste routes work in the selected layer's unblended height channel.
	const bool edit_layer = p_gizmo && height_edit_layers.is_enabled();
	if (edit_layer && !can_edit_active_height_edit_layer()) {
		return false;
	}
	Vector3 local_center;
	if (!terrain_local_position(*this, p_global_center, local_center)) {
		return false;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t angle = Math::deg_to_rad(Math::fmod(p_rotation_degrees, real_t(360)));
	const Vector2 placement(local_center.x, local_center.z);
	const Vector2 content_extent = Vector2(clip_size - Vector2i(1, 1)) * (clip_step * 0.5);
	if (!content_extent.is_finite()) {
		return false;
	}
	const Vector2 planar_scale(p_scale.x, p_scale.z);
	const Vector2 source_size = p_clip.get("gizmo_source_size", Vector2(clip_size) * clip_step);
	if (p_gizmo && (!source_size.is_finite() || source_size.x <= 0.0 || source_size.y <= 0.0)) {
		return false;
	}
	// The Gizmo's texture samples are offset by half a Landscape sample from its outer bounds.
	const Vector2 bias = p_gizmo ? Vector2(step * 0.5, step * 0.5) : Vector2();
	const Vector2 extent = p_gizmo ? source_size * planar_scale.abs() * 0.5 : content_extent.max(Vector2(step * 0.5, step * 0.5));
	const Vector2 center = placement + bias.rotated(angle);
	const real_t source_bottom = p_clip.get("gizmo_source_bottom", 0.0);
	const real_t shift = p_gizmo ? local_center.y - real_t(p_clip.get("gizmo_height_fit_bottom", source_bottom)) * p_scale.y : 0.0;
	if (!extent.is_finite() || !Math::is_finite(shift)) {
		return false;
	}
	const real_t cosine = Math::cos(angle);
	const real_t sine = Math::sin(angle);
	const bool ordinary_brush = p_gizmo && p_brush;
	Vector2 footprint_center = center;
	Vector2 footprint_extent = extent;
	if (ordinary_brush) {
		// The ordinary brush can reach a fractional clipboard sample beyond the gizmo box.
		const Vector2 sample_spacing = planar_scale.abs() * clip_step;
		const Vector2 midpoint = Vector2(clip_size - Vector2i(1, 1)) * sample_spacing * 0.5;
		const Vector2 local_center_shift = (midpoint - extent + bias) * planar_scale.sign() - bias;
		footprint_center += local_center_shift.rotated(angle);
		footprint_extent = Vector2(clip_size + Vector2i(1, 1)) * sample_spacing * 0.5;
	}
	const Vector2 bounds = footprint_extent * Math::abs(cosine) + Vector2(footprint_extent.y, footprint_extent.x) * Math::abs(sine);
	const Rect2 footprint(footprint_center - bounds, bounds * 2);
	Rect2i region = _height_samples_in_rect(footprint);
	if (p_brush) {
		region = region.intersection(p_brush->bounds);
	}
	if (!region.has_area()) {
		return false;
	}

	const int width = _sample_width();
	const Vector2i end = region.get_end();
	const real_t strength = p_brush ? p_strength : MIN(real_t(1), p_strength);
	const real_t edge = p_gizmo ? CLAMP(p_edge_feather_meters, real_t(0), real_t(1)) * extent.x : MAX(real_t(0), p_edge_feather_meters);
	PackedFloat32Array layer_samples;
	if (edit_layer) {
		layer_samples = _read_height_layer_tool_samples(region, true);
		ERR_FAIL_COND_V(layer_samples.size() != region.get_area(), false);
	}
	const int stride = edit_layer ? region.size.x : width;
	const int sample_base = edit_layer ? region.position.y * stride + region.position.x : 0;
	const float *before = edit_layer ? layer_samples.ptr() : heights.ptr();
	const float *clip_data = clip.ptr();
	float *destination = nullptr;
	const int64_t visibility_layer = edit_layer ? _get_height_tool_layer() : 0;
	PackedFloat32Array clip_visibility;
	Dictionary authored_visibility;
	PackedByteArray region_visibility;
	const float *clip_visibility_data = nullptr;
	uint8_t *visibility_data = nullptr;
	bool visibility_changed = false;
	if (p_gizmo && p_include_paint && p_clip.has("gizmo_visibility")) {
		clip_visibility = p_clip["gizmo_visibility"];
		if (clip_visibility.is_empty() || clip_visibility.size() == clip.size()) {
			authored_visibility = edit_layer ? Dictionary(visibility_edit_vertices.get(visibility_layer, Dictionary())) : visibility_base_vertices;
			if (!authored_visibility.is_empty() || !clip_visibility.is_empty()) {
				region_visibility = CrimsonTerrainVisibility::read_vertices(authored_visibility, region);
				ERR_FAIL_COND_V(region_visibility.size() != region.get_area(), false);
				clip_visibility_data = clip_visibility.ptr();
				visibility_data = region_visibility.ptrw();
			}
		}
	}
	PackedByteArray paint_gate;
	uint8_t *allowed_paint = nullptr;
	bool restrict_destination = false;
#ifdef TOOLS_ENABLED
	restrict_destination = p_gizmo && (!hidden_overview_cells.is_empty() || !landscape_component_levels.is_empty());
#endif
	if (p_gizmo && p_include_paint && (p_mode != 0 || restrict_destination)) {
		ERR_FAIL_COND_V(paint_gate.resize(region.get_area()) != OK, false);
		paint_gate.fill(0);
		allowed_paint = paint_gate.ptrw();
	}
	Vector2i first_changed = end;
	Vector2i last_changed = region.position - Vector2i(1, 1);
	const float *clip_coverage = coverage.is_empty() ? nullptr : coverage.ptr();
	for (int z = region.position.y; z < end.y; ++z) {
		for (int x = region.position.x; x < end.x; ++x) {
			const Vector2i sample(x, z);
			const real_t brush_weight = p_brush ? p_brush->get_weight(sample) : 1.0;
			if (brush_weight <= 0.0) {
				continue;
			}
			if (p_gizmo && !_has_component_at_sample(sample)) {
				continue;
			}
#ifdef TOOLS_ENABLED
			if (restrict_destination && !is_editor_terrain_height_sample_loaded(sample)) {
				continue;
			}
#endif
			const real_t region_weight = _height_region_sample_weight(sample);
			if (region_weight <= 0.0) {
				continue;
			}
			const Vector2 offset = Vector2(x, z) * step - center;
			const Vector2 rotated(offset.x * cosine + offset.y * sine, offset.y * cosine - offset.x * sine);
			if (p_gizmo && !ordinary_brush && (Math::abs(rotated.x) >= extent.x || Math::abs(rotated.y) >= extent.y)) {
				continue;
			}
			const real_t falloff = ordinary_brush ? 1.0 : _region_paste_weight(rotated, extent, edge);
			if (falloff <= 0.0) {
				continue;
			}
			const int index = z * stride + x - sample_base;
			const Vector2 coordinates = p_gizmo ? ((rotated + bias) * planar_scale.sign() + extent - bias) / (planar_scale.abs() * clip_step) : (rotated + content_extent) / clip_step;
			const real_t source = interpolate_clipboard_height(clip_data, clip_coverage, clip_size, coordinates, before[index], p_gizmo, p_scale.y, shift);
			if (!Math::is_finite(source)) {
				continue;
			}
			if (p_gizmo && p_mode != 0) {
				const float current = encode_landscape_height(before[index]);
				const float target = encode_landscape_height(source);
				if ((p_mode == 1 && target <= current) || (p_mode == 2 && target >= current)) {
					continue;
				}
			}
			const int region_index = (z - region.position.y) * region.size.x + x - region.position.x;
			if (allowed_paint) {
				allowed_paint[region_index] = 1;
			}
			const real_t amount = MIN(real_t(1), strength * falloff * region_weight * brush_weight);
			if (visibility_data) {
				const uint8_t original = visibility_data[region_index];
				const real_t target = interpolate_clipboard_height(clip_visibility_data, clip_coverage, clip_size, coordinates, original, true, 1.0, 0.0);
				const uint8_t clipped = CLAMP(Math::floor(target), real_t(0), real_t(255));
				const uint8_t visible = Math::lerp(real_t(original), real_t(clipped), amount);
				visibility_data[region_index] = visible;
				visibility_changed |= visible != original;
			}
			const float value = height_stroke_editor_brush ? blend_landscape_height(before[index], source, amount) : Math::lerp(real_t(before[index]), source, amount);
			if (!Math::is_finite(value) || value == before[index] || (p_mode == 1 && value < before[index]) || (p_mode == 2 && value > before[index])) {
				continue;
			}
			if (!destination) {
				if (edit_layer) {
					destination = layer_samples.ptrw();
				} else {
					_capture_height_patch(region);
					destination = heights.ptrw();
				}
				before = destination;
			}
			destination[index] = value;
			first_changed = first_changed.min(sample);
			last_changed = last_changed.max(sample);
		}
	}
	const bool height_changed = destination != nullptr;
	if (height_changed && edit_layer) {
		_apply_height_layer_tool_samples(region, layer_samples, true, false);
	} else if (height_changed) {
		_update_changed_samples(first_changed, last_changed);
	}
	if (visibility_changed) {
		_write_region_visibility(visibility_layer, authored_visibility, region, region_visibility);
	}
	bool paint_changed = false;
	if (p_include_paint) {
		Dictionary paint_clip = p_clip;
		if (p_gizmo) {
			paint_clip = p_clip.duplicate();
			paint_clip["gizmo_destination_bias"] = bias;
			if (ordinary_brush) {
				paint_clip["gizmo_brush_footprint"] = footprint;
			}
			if (allowed_paint) {
				paint_clip["gizmo_mode_gate"] = paint_gate;
				paint_clip["gizmo_mode_gate_region"] = region;
			}
		}
		paint_changed = _paste_region_paint(paint_clip, center, angle, strength, edge, planar_scale, p_brush);
	}
	return height_changed || paint_changed || visibility_changed;
}

void CrimsonTerrain::_write_region_visibility(int64_t p_layer, const Dictionary &p_authored, const Rect2i &p_region, const PackedByteArray &p_values) {
	Dictionary vertices = p_authored.duplicate();
	CrimsonTerrainVisibility::write_vertices(vertices, p_region, p_values);
	if (p_layer == 0) {
		visibility_base_vertices = vertices;
	} else if (vertices.is_empty()) {
		visibility_edit_vertices.erase(p_layer);
	} else {
		visibility_edit_vertices[p_layer] = vertices;
	}
	_visibility_authoring_changed();
}

bool CrimsonTerrain::mirror_height_region(const Rect2 &p_local_meters, int p_direction, int p_smoothing, bool p_include_paint) {
	const Rect2i region = _height_samples_in_rect(p_local_meters);
	if (!region.has_area() || p_direction < 0 || p_direction > 7 || p_smoothing < 0) {
		return false;
	}
	const int axis = (p_direction % 4) / 2;
	return _mirror_height_region_at(region, p_direction, p_smoothing, p_include_paint, region.position[axis] + region.get_end()[axis] - 1);
}

#ifdef TOOLS_ENABLED
bool CrimsonTerrain::mirror_landscape_editor(Vector2 p_local_axis, int p_direction, int p_smoothing) {
	if (!_has_height_data() || !p_local_axis.is_finite() || p_direction < 0 || p_direction > 7 || p_smoothing < 0) {
		return false;
	}
	const int axis = (p_direction % 4) / 2;
	const Rect2i region = get_editor_terrain_height_extent();
	const real_t interval = real_t(cell_size) / height_segments_per_cell;
	const real_t position = Math::round(p_local_axis[axis] / interval);
	if (!region.has_area() || position <= region.position[axis] || position >= region.get_end()[axis] - 1) {
		return false;
	}
	return _mirror_height_region_at(region, p_direction, MIN(p_smoothing, 32768), true, int(position) * 2);
}
#endif

bool CrimsonTerrain::_mirror_height_region_at(const Rect2i &p_region, int p_direction, int p_smoothing, bool p_include_paint, int p_plane_twice) {
	const bool rotate = p_direction >= 4;
	const int axis = (p_direction % 4) / 2;
	const int other_axis = 1 - axis;
	const bool forward = (p_direction & 1) == 0;
	const bool edit_layer = height_stroke_editor_brush && height_edit_layers.is_enabled();
	if (p_region.size[axis] < 2 || (edit_layer && !can_edit_active_height_edit_layer())) {
		return false;
	}
	const Vector2i region_end = p_region.get_end();
	const int minimum = p_region.position[axis];
	const int maximum = region_end[axis] - 1;
	const real_t plane = p_plane_twice * real_t(0.5);
	const int blend_size = MIN(p_smoothing, int(Math::ceil(MAX(plane - minimum, maximum - plane))));
	Rect2i output = p_region;
	if (forward) {
		output.position[axis] = MAX(minimum, int(Math::ceil(plane - blend_size)));
		output.size[axis] = region_end[axis] - output.position[axis];
	} else {
		output.size[axis] = MIN(maximum, int(Math::floor(plane + blend_size))) - minimum + 1;
	}

	const int width = _sample_width();
	const Vector2i end = output.get_end();
	Rect2i source_region = output;
	source_region.position[axis] = CLAMP(p_plane_twice - end[axis] + 1, minimum, maximum);
	source_region.size[axis] = CLAMP(p_plane_twice - output.position[axis], minimum, maximum) - source_region.position[axis] + 1;
	Rect2i source_snapshot = source_region;
#ifdef TOOLS_ENABLED
	const bool restrict_source = height_stroke_editor_brush &&
			(!hidden_overview_cells.is_empty() || !landscape_component_levels.is_empty() || !inactive_terrain_components.is_empty());
	CrimsonTerrainRegionSource source_area(*this, restrict_source ? source_region : Rect2i());
	CrimsonTerrainRegionSource::BorderValues source_borders;
	CrimsonTerrainRegionSource::BorderValues visibility_borders;
	if (restrict_source) {
		source_snapshot = source_area.get_source_height_read_extent();
		if (!source_snapshot.has_area()) {
			return false;
		}
	}
#endif
	PackedFloat32Array source_heights;
	PackedFloat32Array layer_samples;
	if (edit_layer) {
		source_heights = _read_height_layer_tool_samples(source_snapshot, true);
		layer_samples = _read_height_layer_tool_samples(output, true);
		ERR_FAIL_COND_V(source_heights.size() != source_snapshot.get_area() || layer_samples.size() != output.get_area(), false);
	} else {
		ERR_FAIL_COND_V(source_heights.resize(source_snapshot.get_area()) != OK, false);
		float *copied = source_heights.ptrw();
		for (int z = 0; z < source_snapshot.size.y; ++z) {
			const float *source = heights.ptr() + (source_snapshot.position.y + z) * width + source_snapshot.position.x;
			std::memcpy(copied + z * source_snapshot.size.x, source, source_snapshot.size.x * sizeof(float));
		}
	}
	const float *copied = source_heights.ptr();
	const auto read_height = [&](Vector2i p_at) -> real_t {
		const Vector2i relative = p_at - source_snapshot.position;
		return copied[relative.y * source_snapshot.size.x + relative.x];
	};
	const int stride = edit_layer ? output.size.x : width;
	const int offset = edit_layer ? output.position.y * stride + output.position.x : 0;
	const float *before = edit_layer ? layer_samples.ptr() : heights.ptr();
	float *destination = nullptr;
	const int64_t visibility_layer = edit_layer ? _get_height_tool_layer() : 0;
	const Dictionary authored_visibility = !height_stroke_editor_brush || !p_include_paint ? Dictionary() :
			(visibility_layer == 0 ? visibility_base_vertices : Dictionary(visibility_edit_vertices.get(visibility_layer, Dictionary())));
	PackedByteArray mirrored_visibility;
	uint8_t *visible = nullptr;
	bool visibility_changed = false;
	if (!authored_visibility.is_empty()) {
		mirrored_visibility = CrimsonTerrainVisibility::read_vertices(authored_visibility, output);
		ERR_FAIL_COND_V(mirrored_visibility.size() != output.get_area(), false);
		visible = mirrored_visibility.ptrw();
	}
	const auto read_visibility = [&](Vector2i p_at) -> real_t {
		return CrimsonTerrainVisibility::sample_vertex(authored_visibility, p_at);
	};
	Vector2i first_changed = end;
	Vector2i last_changed = output.position - Vector2i(1, 1);
	for (int z = output.position.y; z < end.y; ++z) {
		for (int x = output.position.x; x < end.x; ++x) {
			const Vector2i sample(x, z);
			const real_t strength = height_stroke_editor_brush ? 1.0 : _height_region_sample_weight(sample);
			if (strength <= 0.0) {
				continue;
			}
			Vector2i source = sample;
			source[axis] = CLAMP(p_plane_twice - sample[axis], minimum, maximum);
			if (rotate) {
				source[other_axis] = p_region.position[other_axis] + region_end[other_axis] - 1 - sample[other_axis];
			}
			real_t source_height;
#ifdef TOOLS_ENABLED
			if (restrict_source) {
				if (!is_editor_terrain_height_sample_loaded(sample)) {
					continue;
				}
				const auto read_packed_height = [&](Vector2i p_at) -> real_t { return encode_landscape_height(read_height(p_at)); };
				real_t packed_height;
				if (!source_area.sample(source, height_segments_per_cell, read_packed_height, source_borders, packed_height)) {
					continue;
				}
				source_height = (packed_height - LANDSCAPE_HEIGHT_BIAS) / LANDSCAPE_HEIGHT_UNITS;
			} else
#endif
			{
				source_height = read_height(source);
			}
			const int index = z * stride + x - offset;
			const real_t distance_to_plane = (sample[axis] - plane) * (forward ? 1.0 : -1.0);
			const real_t ratio = CLAMP(real_t(0.5) + distance_to_plane / (real_t(2) * (blend_size + 1)), real_t(0), real_t(1));
			const real_t blend = Math::abs(distance_to_plane) <= blend_size ? real_t(0.5) - real_t(0.5) * Math::cos(Math::PI * ratio) : real_t(1);
			const real_t amount = strength * blend;
			if (visible) {
				real_t source_visibility = read_visibility(source);
#ifdef TOOLS_ENABLED
				const bool has_visibility_sample = !restrict_source ||
						source_area.sample(source, height_segments_per_cell, read_visibility, visibility_borders, source_visibility);
#else
				const bool has_visibility_sample = true;
#endif
				if (has_visibility_sample) {
					const int visibility_index = (z - output.position.y) * output.size.x + x - output.position.x;
					uint8_t &weight = visible[visibility_index];
					const uint8_t mirrored = uint8_t(Math::lerp(real_t(weight), source_visibility, amount));
					visibility_changed |= mirrored != weight;
					weight = mirrored;
				}
			}
			const float value = height_stroke_editor_brush ? blend_landscape_height(before[index], source_height, amount) : Math::lerp(real_t(before[index]), source_height, amount);
			if (!Math::is_finite(value) || value == before[index]) {
				continue;
			}
			if (!destination) {
				if (edit_layer) {
					destination = layer_samples.ptrw();
				} else {
					_capture_height_patch(output);
					destination = heights.ptrw();
				}
				before = destination;
			}
			destination[index] = value;
			first_changed = first_changed.min(sample);
			last_changed = last_changed.max(sample);
		}
	}
	const bool height_changed = destination != nullptr;
	if (height_changed && edit_layer) {
		_apply_height_layer_tool_samples(output, layer_samples, true, false);
	} else if (height_changed) {
		_update_changed_samples(first_changed, last_changed);
	}
	if (visibility_changed) {
		_write_region_visibility(visibility_layer, authored_visibility, output, mirrored_visibility);
	}
	const bool paint_changed = p_include_paint && _mirror_region_paint(p_region, p_direction, blend_size, p_plane_twice);
	return height_changed || paint_changed || visibility_changed;
}

void CrimsonTerrain::set_height_region_mask(const Rect2 &p_local_meters, bool p_inverted) {
	if (!p_local_meters.is_finite() || !p_local_meters.abs().is_finite()) {
		return;
	}
	height_sculpt_region_mask = p_local_meters.abs();
	height_sculpt_region_inverted = p_inverted;
	height_region_selection.clear();
	height_region_selection_step = 0.0;
	emit_signal(SNAME("height_region_mask_changed"));
}

void CrimsonTerrain::set_height_region_mask_enabled(bool p_enabled) {
	if (height_sculpt_region_enabled != p_enabled) {
		height_sculpt_region_enabled = p_enabled;
		emit_signal(SNAME("height_region_mask_changed"));
	}
}

void CrimsonTerrain::set_height_region_mask_inverted(bool p_inverted) {
	if (height_sculpt_region_inverted != p_inverted) {
		height_sculpt_region_inverted = p_inverted;
		emit_signal(SNAME("height_region_mask_changed"));
	}
}

Dictionary CrimsonTerrain::get_height_region_mask_state() const {
	Dictionary state;
	state["rectangle"] = height_sculpt_region_mask;
	state["enabled"] = height_sculpt_region_enabled;
	state["inverted"] = height_sculpt_region_inverted;
	state["selection"] = height_region_selection.duplicate();
	state["step"] = height_region_selection_step;
	state["block_side"] = REGION_MASK_BLOCK_SIDE;
	return state;
}

void CrimsonTerrain::set_height_region_mask_state(const Dictionary &p_state) {
	const Rect2 rectangle = p_state.get("rectangle", Rect2());
	const real_t step = p_state.get("step", 0.0);
	const Dictionary selection = p_state.get("selection", Dictionary());
	ERR_FAIL_COND(!rectangle.is_finite() || !rectangle.abs().is_finite() || !Math::is_finite(step) || step < 0.0 || (!selection.is_empty() && step == 0.0));
	for (const KeyValue<Variant, Variant> &entry : selection) {
		ERR_FAIL_COND(entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_FLOAT32_ARRAY);
		const Vector2i block = entry.key;
		const PackedFloat32Array values = entry.value;
		ERR_FAIL_COND(block.x < 0 || block.y < 0 || values.size() != REGION_MASK_BLOCK_SIZE);
		ERR_FAIL_COND(!std::all_of(values.begin(), values.end(), [](float p_weight) { return p_weight >= 0.0f && p_weight <= 1.0f; }));
	}
	height_sculpt_region_mask = rectangle.abs();
	height_sculpt_region_enabled = p_state.get("enabled", true);
	height_sculpt_region_inverted = p_state.get("inverted", true);
	height_region_selection = selection.duplicate();
	height_region_selection_step = step;
	emit_signal(SNAME("height_region_mask_changed"));
}

void CrimsonTerrain::clear_height_region_mask() {
	set_height_region_mask(Rect2(), height_sculpt_region_inverted);
}

real_t CrimsonTerrain::sample_height_region_selection(Vector2 p_local_meters) const {
	if (!p_local_meters.is_finite()) {
		return 0.0;
	}
	if (height_sculpt_region_mask.has_area()) {
		const Vector2 first = height_sculpt_region_mask.position;
		const Vector2 last = height_sculpt_region_mask.get_end();
		return p_local_meters.x >= first.x && p_local_meters.y >= first.y && p_local_meters.x <= last.x && p_local_meters.y <= last.y ? 1.0 : 0.0;
	}
	if (height_region_selection.is_empty()) {
		return 0.0;
	}
	const Vector2 point = p_local_meters / height_region_selection_step;
	const Vector2 limit = Vector2(real_t(cell_size) * cell_count.x, real_t(cell_size) * cell_count.y) / height_region_selection_step;
	if (!point.is_finite() || point.x < 0.0 || point.y < 0.0 || point.x > limit.x || point.y > limit.y ||
			point.x >= MAX_SCULPT_CLIPBOARD_SIDE || point.y >= MAX_SCULPT_CLIPBOARD_SIDE) {
		return 0.0;
	}
	const Vector2i first = point.floor();
	const Vector2 fraction = point - Vector2(first);
	const real_t top_left = read_region_mask_sample(height_region_selection, first);
	if (fraction == Vector2()) {
		return top_left;
	}
	const real_t top_right = read_region_mask_sample(height_region_selection, first + Vector2i(1, 0));
	const real_t bottom_left = read_region_mask_sample(height_region_selection, first + Vector2i(0, 1));
	const real_t bottom_right = read_region_mask_sample(height_region_selection, first + Vector2i(1, 1));
	return Math::lerp(Math::lerp(top_left, top_right, fraction.x), Math::lerp(bottom_left, bottom_right, fraction.x), fraction.y);
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::apply_height_region_mask_tick(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_falloff, bool p_erase, real_t p_pressure) {
	if (!Math::is_finite(p_strength) || !Math::is_finite(p_pressure) || p_strength <= 0.0 || p_pressure <= 0.0) {
		return;
	}
	Rect2i bounds;
	Vector<float> brush;
	if (!_build_landscape_editor_brush(p_points, p_radius, p_falloff, bounds, brush, false)) {
		return;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	bool changed = height_sculpt_region_mask.has_area();
	if (height_region_selection_step != step) {
		// Selection samples belong to the current terrain grid.
		changed |= !height_region_selection.is_empty();
		height_region_selection.clear();
		height_region_selection_step = step;
	}
	const Vector2i last = bounds.get_end() - Vector2i(1, 1);
	const Vector2i first_block = bounds.position / REGION_MASK_BLOCK_SIDE;
	const Vector2i last_block = last / REGION_MASK_BLOCK_SIDE;
	const real_t strength = MIN(p_strength, real_t(10)) * MIN(p_pressure, real_t(1)) * (p_erase ? -1.0 : 1.0);
	const float *coverage = brush.ptr();
	height_sculpt_region_mask = Rect2();
	for (int block_y = first_block.y; block_y <= last_block.y; ++block_y) {
		for (int block_x = first_block.x; block_x <= last_block.x; ++block_x) {
			const Vector2i block(block_x, block_y);
			PackedFloat32Array weights = height_region_selection.get(block, PackedFloat32Array());
			if (weights.is_empty()) {
				if (p_erase) {
					continue;
				}
				ERR_CONTINUE(weights.resize_initialized(REGION_MASK_BLOCK_SIZE) != OK);
			}
			const Vector2i origin = block * REGION_MASK_BLOCK_SIDE;
			const Vector2i first = bounds.position.max(origin);
			const Vector2i end = last.min(origin + Vector2i(REGION_MASK_BLOCK_SIDE - 1, REGION_MASK_BLOCK_SIDE - 1));
			float *destination = nullptr;
			for (int y = first.y; y <= end.y; ++y) {
				for (int x = first.x; x <= end.x; ++x) {
					const real_t weight = coverage[(y - bounds.position.y) * bounds.size.x + x - bounds.position.x];
					if (weight <= 0.0) {
						continue;
					}
					const int sample_index = region_mask_offset(Vector2i(x, y) - origin);
					const float before = weights[sample_index];
					// The selection cache is 8-bit, while brush masking uses the live float weight.
					const float cached = Math::round(before * 255.0f) / 255.0f;
					const float adjusted = CLAMP(cached + strength * weight, real_t(0), real_t(1));
					if (adjusted != before) {
						if (!destination) {
							destination = weights.ptrw();
						}
						destination[sample_index] = adjusted;
					}
				}
			}
			if (destination) {
				changed = true;
				const bool selected = !p_erase || std::any_of(weights.begin(), weights.end(), [](float p_weight) { return p_weight > 0.0f; });
				if (selected) {
					height_region_selection[block] = weights;
				} else {
					height_region_selection.erase(block);
				}
			}
		}
	}
	if (height_region_selection.is_empty()) {
		height_region_selection_step = 0.0;
	}
	if (changed) {
		emit_signal(SNAME("height_region_mask_changed"));
	}
}

bool CrimsonTerrain::clear_deleted_component_region_selection(const TypedArray<Vector2i> &p_cells) {
	if (height_region_selection.is_empty()) {
		return false;
	}

	const Vector2i block_size(REGION_MASK_BLOCK_SIDE, REGION_MASK_BLOCK_SIDE);
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const auto grid_boundary = [&](const Vector2i &p_cell) {
		if (height_region_selection_step == step) {
			return p_cell * height_segments_per_cell;
		}
		const Vector2 samples = Vector2(p_cell * cell_size) / height_region_selection_step;
		return Vector2i(MIN(Math::ceil(samples.x), real_t(MAX_SCULPT_CLIPBOARD_SIDE)),
				MIN(Math::ceil(samples.y), real_t(MAX_SCULPT_CLIPBOARD_SIDE)));
	};

	bool changed = false;
	for (const Vector2i cell : p_cells) {
		const Vector2i first = grid_boundary(cell);
		const Rect2i footprint(first, grid_boundary(cell + Vector2i(1, 1)) - first);
		if (!footprint.has_area()) {
			continue;
		}
		const Vector2i first_block = first / REGION_MASK_BLOCK_SIDE;
		const Vector2i last_block = (footprint.get_end() - Vector2i(1, 1)) / REGION_MASK_BLOCK_SIDE;
		for (int y = first_block.y; y <= last_block.y; ++y) {
			for (int x = first_block.x; x <= last_block.x; ++x) {
				const Vector2i block(x, y);
				const Rect2i block_bounds(block * REGION_MASK_BLOCK_SIDE, block_size);
				if (footprint.encloses(block_bounds)) {
					changed |= height_region_selection.erase(block);
					continue;
				}
				PackedFloat32Array weights = height_region_selection.get(block, PackedFloat32Array());
				if (weights.is_empty()) {
					continue;
				}
				// The positive borders are shared with adjacent components.
				const Rect2i inside = footprint.intersection(block_bounds);
				const Rect2i local(inside.position - block_bounds.position, inside.size);
				float *destination = nullptr;
				for (int sample_y = local.position.y; sample_y < local.get_end().y; ++sample_y) {
					for (int sample_x = local.position.x; sample_x < local.get_end().x; ++sample_x) {
						const int index = region_mask_offset(Vector2i(sample_x, sample_y));
						if (weights[index] > 0.0f) {
							if (!destination) {
								destination = weights.ptrw();
							}
							destination[index] = 0.0f;
						}
					}
				}
				if (destination) {
					changed = true;
					if (std::any_of(weights.begin(), weights.end(), [](float p_weight) { return p_weight > 0.0f; })) {
						height_region_selection[block] = weights;
					} else {
						height_region_selection.erase(block);
					}
				}
			}
		}
	}
	if (height_region_selection.is_empty()) {
		height_region_selection_step = 0.0;
	}
	if (changed) {
		emit_signal(SNAME("height_region_mask_changed"));
	}
	return changed;
}
#endif

bool CrimsonTerrain::_is_height_sculpt_sample_allowed(Vector2i p_sample) const {
	return _has_component_at_sample(p_sample) && _height_region_sample_weight(p_sample) > 0.0;
}

bool CrimsonTerrain::_is_height_sculpt_position_allowed(Vector2 p_position) const {
	return _height_region_position_weight(p_position) > 0.0;
}

real_t CrimsonTerrain::_height_region_sample_weight(Vector2i p_sample) const {
	if (!height_sculpt_region_enabled || !has_height_region_mask()) {
		return 1.0;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t mask = !height_sculpt_region_mask.has_area() && step == height_region_selection_step
			? read_region_mask_sample(height_region_selection, p_sample)
			: sample_height_region_selection(Vector2(p_sample) * step);
	return height_sculpt_region_inverted ? 1.0 - mask : mask;
}

real_t CrimsonTerrain::_height_region_position_weight(Vector2 p_position) const {
	if (!height_sculpt_region_enabled || !has_height_region_mask()) {
		return 1.0;
	}
	const real_t mask = sample_height_region_selection(p_position);
	return height_sculpt_region_inverted ? 1.0 - mask : mask;
}

void CrimsonTerrain::set_sculpt_falloff_curve(int p_curve) {
	ERR_FAIL_COND(p_curve < SCULPT_FALLOFF_SMOOTH || p_curve > SCULPT_FALLOFF_TIP);
	sculpt_falloff_curve = p_curve;
}

real_t CrimsonTerrain::_sculpt_brush_falloff(real_t p_distance, real_t p_falloff) const {
	if (sculpt_falloff_curve == SCULPT_FALLOFF_SMOOTH) {
		return _height_brush_falloff(p_distance, p_falloff);
	}
	if (p_distance >= 1.0) {
		return 0.0;
	}
	if (p_falloff <= 0.0 || p_distance <= 1.0 - p_falloff) {
		return 1.0;
	}
	const real_t remaining = (1.0 - p_distance) / p_falloff;
	if (sculpt_falloff_curve == SCULPT_FALLOFF_LINEAR) {
		return remaining;
	}
	if (sculpt_falloff_curve == SCULPT_FALLOFF_SPHERICAL) {
		const real_t distance = 1.0 - remaining;
		return Math::sqrt(MAX(real_t(0), 1.0 - distance * distance));
	}
	return 1.0 - Math::sqrt(MAX(real_t(0), 1.0 - remaining * remaining));
}

void CrimsonTerrain::set_sculpt_brush_shape(int p_shape) {
	ERR_FAIL_COND(p_shape < SCULPT_BRUSH_CIRCLE || p_shape > SCULPT_BRUSH_PATTERN);
	sculpt_brush_shape = p_shape;
}

void CrimsonTerrain::set_sculpt_brush_texture(const Ref<Texture2D> &p_texture) {
	if (sculpt_brush_texture == p_texture) {
		return;
	}
	sculpt_brush_texture = p_texture;
	sculpt_brush_texture_size = Vector2i();
	sculpt_brush_aspect = Vector2(1, 1);
	sculpt_brush_samples.clear();
	if (p_texture.is_null()) {
		return;
	}
	Ref<Image> image = p_texture->get_image();
	if (image.is_null() || image->is_empty()) {
		return;
	}
	const int longest = MAX(image->get_width(), image->get_height());
	const Vector2 aspect = Vector2(image->get_size()) / longest;
	if (image->is_compressed() || longest > MAX_SCULPT_TEXTURE_SIDE) {
		image = image->duplicate();
		if (image->is_compressed() && image->decompress() != OK) {
			return;
		}
		if (longest > MAX_SCULPT_TEXTURE_SIDE) {
			const Vector2i size = Vector2i(aspect * MAX_SCULPT_TEXTURE_SIDE).max(Vector2i(1, 1));
			image->clear_mipmaps();
			image->resize(size.x, size.y, Image::INTERPOLATE_BILINEAR);
		}
	}
	const int width = image->get_width();
	const int height = image->get_height();
	ERR_FAIL_COND(sculpt_brush_samples.resize(width * height) != OK);
	uint8_t *output = sculpt_brush_samples.ptrw();
	const bool use_alpha = image->detect_alpha() != Image::ALPHA_NONE;
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			const Color color = image->get_pixel(x, y);
			const float value = use_alpha ? color.a : color.get_luminance();
			*output++ = uint8_t(Math::round(CLAMP(value, 0.0f, 1.0f) * 255.0f));
		}
	}
	sculpt_brush_texture_size = Vector2i(width, height);
	sculpt_brush_aspect = aspect;
}

void CrimsonTerrain::set_sculpt_brush_angle(real_t p_degrees) {
	ERR_FAIL_COND(!Math::is_finite(p_degrees));
	sculpt_brush_angle = Math::fmod(p_degrees, real_t(360));
	const real_t angle = Math::deg_to_rad(sculpt_brush_angle);
	sculpt_brush_rotation = Vector2(Math::cos(angle), Math::sin(angle));
}

void CrimsonTerrain::set_sculpt_brush_pattern_size(real_t p_meters) {
	ERR_FAIL_COND(!Math::is_finite(p_meters) || p_meters <= 0);
	sculpt_brush_pattern_size = p_meters;
}

real_t CrimsonTerrain::_sculpt_brush_sample_weight(const Vector2 &p_offset, Vector2i p_sample, real_t p_sample_radius, real_t p_falloff) const {
	const real_t radial_weight = _sculpt_brush_falloff(p_offset.length() / p_sample_radius, p_falloff);
	if (radial_weight <= 0 || sculpt_brush_shape == SCULPT_BRUSH_CIRCLE || sculpt_brush_samples.is_empty()) {
		return radial_weight;
	}
	const bool repeat = sculpt_brush_shape == SCULPT_BRUSH_PATTERN;
	const Vector2 coordinate = repeat ? Vector2(p_sample) * (real_t(cell_size) / height_segments_per_cell / sculpt_brush_pattern_size) : p_offset / (p_sample_radius * 2);
	Vector2 uv(sculpt_brush_rotation.x * coordinate.x + sculpt_brush_rotation.y * coordinate.y,
			sculpt_brush_rotation.x * coordinate.y - sculpt_brush_rotation.y * coordinate.x);
	uv /= sculpt_brush_aspect;
	if (!uv.is_finite()) {
		return 0.0;
	}
	const Vector2i last = sculpt_brush_texture_size - Vector2i(1, 1);
	if (repeat) {
		uv = (uv - uv.floor()) * Vector2(sculpt_brush_texture_size);
	} else {
		uv += Vector2(0.5, 0.5);
		if (uv.x < 0 || uv.y < 0 || uv.x > 1 || uv.y > 1) {
			return 0.0;
		}
		uv *= Vector2(last);
	}
	const Vector2i base = Vector2i(uv.floor()).min(last);
	const Vector2 fraction = uv - Vector2(base);
	const Vector2i next = repeat ? (base + Vector2i(1, 1)) % sculpt_brush_texture_size : (base + Vector2i(1, 1)).min(last);
	const uint8_t *values = sculpt_brush_samples.ptr();
	const int width = sculpt_brush_texture_size.x;
	const real_t top = Math::lerp(real_t(values[base.y * width + base.x]), real_t(values[base.y * width + next.x]), fraction.x);
	const real_t bottom = Math::lerp(real_t(values[next.y * width + base.x]), real_t(values[next.y * width + next.x]), fraction.x);
	return radial_weight * Math::lerp(top, bottom, fraction.y) / 255.0;
}

void CrimsonTerrain::erase_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff) {
	if (!_has_height_data() || !Math::is_finite(p_radius) || p_radius <= 0 || !Math::is_finite(p_strength) || p_strength <= 0 || !Math::is_finite(p_falloff)) {
		return;
	}
	Vector3 local_hit;
	if (!terrain_local_position(*this, p_global_hit, local_hit)) {
		return;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t radius = p_radius / step;
	const Vector2 center = Vector2(local_hit.x, local_hit.z) / step;
	if (!center.is_finite() || !Math::is_finite(radius)) {
		return;
	}
	bool single_sample = false;
	const Rect2i region = _get_brush_samples(center, radius, single_sample);
	if (!region.has_area()) {
		return;
	}
	const real_t strength = MIN(real_t(1), p_strength);
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	const int width = _sample_width();
	const Rect2i terrain_bounds(0, 0, width, _sample_depth());
	const Vector2i first_block = region.position / HEIGHT_UNDO_BLOCK;
	const Vector2i last_block = (region.get_end() - Vector2i(1, 1)) / HEIGHT_UNDO_BLOCK;
	const float *before = heights.ptr();
	float *destination = nullptr;
	Vector2i first_changed = region.get_end();
	Vector2i last_changed = region.position - Vector2i(1, 1);
	for (int block_z = first_block.y; block_z <= last_block.y; ++block_z) {
		for (int block_x = first_block.x; block_x <= last_block.x; ++block_x) {
			const Vector2i block(block_x, block_z);
			const PackedFloat32Array saved = _get_height_erase_baseline_block(block);
			const Rect2i full_block = Rect2i(block * HEIGHT_UNDO_BLOCK, Vector2i(HEIGHT_UNDO_BLOCK, HEIGHT_UNDO_BLOCK)).intersection(terrain_bounds);
			if (saved.is_empty() || saved.size() != full_block.get_area()) {
				continue;
			}
			const Rect2i samples = full_block.intersection(region);
			const Vector2i end = samples.get_end();
			const float *baseline = saved.ptr();
			for (int z = samples.position.y; z < end.y; ++z) {
				for (int x = samples.position.x; x < end.x; ++x) {
					const Vector2i sample(x, z);
					const real_t selection = _height_region_sample_weight(sample);
					if (selection <= 0.0) {
						continue;
					}
					const Vector2 offset = single_sample ? Vector2() : Vector2(sample) - center;
					real_t weight;
#ifdef TOOLS_ENABLED
					if (height_stroke_editor_brush) {
						weight = _landscape_editor_stamp_weight(Vector2(sample), center, radius, falloff) * selection;
					} else
#endif
					{
						weight = _sculpt_brush_sample_weight(offset, sample, radius, falloff);
					}
					const int index = z * width + x;
					const Vector2i local = sample - full_block.position;
					const float value = Math::lerp(real_t(before[index]), real_t(baseline[local.y * full_block.size.x + local.x]), strength * weight);
					if (!Math::is_finite(value) || value == before[index]) {
						continue;
					}
					if (!destination) {
						_capture_height_patch(region);
						destination = heights.ptrw();
						before = destination;
					}
					destination[index] = value;
					first_changed = first_changed.min(sample);
					last_changed = last_changed.max(sample);
				}
			}
		}
	}
	if (destination) {
		_update_changed_samples(first_changed, last_changed);
	}
}
