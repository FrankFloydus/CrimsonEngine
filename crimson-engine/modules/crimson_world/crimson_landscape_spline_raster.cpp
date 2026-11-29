#ifdef TOOLS_ENABLED

#include "crimson_landscape_spline.h"
#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"

namespace {
struct RasterVertex {
	Vector2 at;
	real_t height;
	real_t side;
	real_t end;
};

RasterVertex make_raster_vertex(const Vector3 &p_sample, real_t p_side, real_t p_end) {
	return { Vector2(p_sample.x, p_sample.z), p_sample.y, p_side, p_end };
}

float cosine_coverage(real_t p_alpha) {
	return 0.5f - 0.5f * Math::cos(CLAMP(p_alpha, 0.0, 1.0) * real_t(Math::PI));
}

template <typename Pixel>
void raster_spline_triangle(const RasterVertex &p_a, const RasterVertex &p_b, const RasterVertex &p_c, const Rect2i &p_bounds, const Pixel &p_pixel) {
	const Vector2 ab = p_b.at - p_a.at;
	const Vector2 ac = p_c.at - p_a.at;
	const real_t area = ab.cross(ac);
	if (Math::abs(area) <= CMP_EPSILON) {
		return;
	}
	const Vector2 vertices[] = { p_a.at, p_b.at, p_c.at };
	const Vector2i end = p_bounds.get_end();
	const int first_z = int(CLAMP(Math::ceil(MIN(p_a.at.y, MIN(p_b.at.y, p_c.at.y))), real_t(p_bounds.position.y), real_t(end.y)));
	const int last_z = int(CLAMP(Math::ceil(MAX(p_a.at.y, MAX(p_b.at.y, p_c.at.y))), real_t(p_bounds.position.y), real_t(end.y)));
	for (int z = first_z; z < last_z; ++z) {
		real_t left = Math::INF;
		real_t right = -Math::INF;
		for (int i = 0; i < 3; ++i) {
			const Vector2 from = vertices[i];
			const Vector2 to = vertices[(i + 1) % 3];
			if (z >= MIN(from.y, to.y) && z < MAX(from.y, to.y)) {
				const real_t edge = Math::lerp(from.x, to.x, (z - from.y) / (to.y - from.y));
				left = MIN(left, edge);
				right = MAX(right, edge);
			}
		}
		const int first_x = int(CLAMP(Math::ceil(left), real_t(p_bounds.position.x), real_t(end.x)));
		const int last_x = int(CLAMP(Math::ceil(right), real_t(p_bounds.position.x), real_t(end.x)));
		for (int x = first_x; x < last_x; ++x) {
			const Vector2 offset = Vector2(x, z) - p_a.at;
			const real_t b = offset.cross(ac) / area;
			const real_t c = ab.cross(offset) / area;
			const real_t a = 1.0 - b - c;
			const float opacity = cosine_coverage(a * p_a.side + b * p_b.side + c * p_c.side) * cosine_coverage(a * p_a.end + b * p_b.end + c * p_c.end);
			if (opacity > 0.0f) {
				p_pixel(Vector2i(x, z), a * p_a.height + b * p_b.height + c * p_c.height, opacity);
			}
		}
	}
}

template <typename Pixel>
void raster_corridor(const Vector<CrimsonLandscapeSpline::Section> &p_sections, const Rect2i &p_bounds, bool p_layer, const Pixel &p_pixel) {
	for (int i = 1; i < p_sections.size(); ++i) {
		const CrimsonLandscapeSpline::Section &from = p_sections[i - 1];
		const CrimsonLandscapeSpline::Section &to = p_sections[i];
		const Vector3 *from_edges = p_layer ? from.layer_edges : from.height_edges;
		const Vector3 *to_edges = p_layer ? to.layer_edges : to.height_edges;
		for (const int strip : { 1, 0, 2 }) {
			const real_t left = strip == 0 ? 0.0 : 1.0;
			const real_t right = strip == 2 ? 0.0 : 1.0;
			const RasterVertex a = make_raster_vertex(from_edges[strip], left, from.end_alpha);
			const RasterVertex b = make_raster_vertex(from_edges[strip + 1], right, from.end_alpha);
			const RasterVertex c = make_raster_vertex(to_edges[strip], left, to.end_alpha);
			const RasterVertex d = make_raster_vertex(to_edges[strip + 1], right, to.end_alpha);
			raster_spline_triangle(a, b, c, p_bounds, p_pixel);
			raster_spline_triangle(b, c, d, p_bounds, p_pixel);
		}
	}
}

template <typename Pixel>
void raster_junction(const Vector3 &p_origin, const Vector<CrimsonLandscapeSpline::Section> &p_sections, const Rect2i &p_bounds, bool p_layer, const Pixel &p_pixel) {
	const RasterVertex center = make_raster_vertex(p_origin, 1.0, 1.0);
	for (int from = p_sections.size() - 1, to = 0; to < p_sections.size(); from = to++) {
		const Vector3 *previous = p_layer ? p_sections[from].layer_edges : p_sections[from].height_edges;
		const Vector3 *next = p_layer ? p_sections[to].layer_edges : p_sections[to].height_edges;
		const RasterVertex previous_right = make_raster_vertex(previous[2], 1.0, 1.0);
		const RasterVertex next_left = make_raster_vertex(next[1], 1.0, 1.0);
		const RasterVertex next_right = make_raster_vertex(next[2], 1.0, 1.0);
		const RasterVertex previous_outer = make_raster_vertex(previous[3], 0.0, 1.0);
		const RasterVertex next_outer = make_raster_vertex(next[0], 0.0, 1.0);
		raster_spline_triangle(center, previous_right, next_left, p_bounds, p_pixel);
		raster_spline_triangle(center, next_left, next_right, p_bounds, p_pixel);
		raster_spline_triangle(previous_right, previous_outer, next_left, p_bounds, p_pixel);
		raster_spline_triangle(previous_outer, next_left, next_outer, p_bounds, p_pixel);
	}
}

struct SplineFootprint {
	Vector<CrimsonLandscapeSpline::Section> sections;
	Rect2i bounds;
	Vector3 junction_center;
	bool junction = false;
	bool raise = false;
	bool lower = false;
	StringName paint_target;

	template <typename Pixel>
	void raster(bool p_layer, const Pixel &p_pixel) const {
		if (junction) {
			raster_junction(junction_center, sections, bounds, p_layer, p_pixel);
		} else {
			raster_corridor(sections, bounds, p_layer, p_pixel);
		}
	}
};

constexpr float HEIGHT_ZERO = 32768.0f;
constexpr float HEIGHT_UNITS = 128.0f;
constexpr float HEIGHT_MAX = 65535.0f;

Rect2i project_sections(Vector<CrimsonLandscapeSpline::Section> &r_sections, const Transform3D &p_transform, real_t p_stride, const Vector2i &p_grid_size, const Vector3 *p_center = nullptr) {
	Vector2 first = p_center ? Vector2(p_center->x, p_center->z) : Vector2(Math::INF, Math::INF);
	Vector2 last = p_center ? first : Vector2(-Math::INF, -Math::INF);
	const Vector2 limit(p_grid_size - Vector2i(1, 1));
	CrimsonLandscapeSpline::Section *rows = r_sections.ptrw();
	for (int i = 0; i < r_sections.size(); ++i) {
		for (Vector3 *edges : { rows[i].height_edges, rows[i].layer_edges }) {
			for (int j = 0; j < 4; ++j) {
				Vector3 sample = p_transform.xform(edges[j]);
				sample.x /= p_stride;
				sample.z /= p_stride;
				edges[j] = sample;
				const Vector2 at(sample.x, sample.z);
				first = first.min(at);
				last = last.max(at);
			}
		}
	}
	if (!first.is_finite() || !last.is_finite() || last.x < 0.0 || last.y < 0.0 || first.x > limit.x || first.y > limit.y) {
		return Rect2i();
	}
	const Vector2i lower(first.floor().clamp(Vector2(), limit));
	const Vector2i upper(last.ceil().clamp(Vector2(), limit));
	return Rect2i(lower, upper - lower + Vector2i(1, 1));
}

template <typename Stamp>
void for_each_spline_footprint(const CrimsonLandscapeSpline &p_graph, real_t p_stride, const Vector2i &p_grid, const Stamp &p_stamp) {
	const Transform3D transform = p_graph.get_transform();
	const TypedArray<CrimsonLandscapeSplinePoint> control_points = p_graph.get_control_points();
	for (int i = 0; i < control_points.size(); ++i) {
		const CrimsonLandscapeSplinePoint *point = Object::cast_to<CrimsonLandscapeSplinePoint>(control_points[i]);
		SplineFootprint region;
		region.raise = point->is_raising_terrain();
		region.lower = point->is_lowering_terrain();
		region.paint_target = point->get_paint_layer();
		if (!region.raise && !region.lower && region.paint_target.is_empty()) {
			continue;
		}
		region.sections = p_graph.evaluate_junction(point);
		if (region.sections.is_empty()) {
			continue;
		}
		region.junction = true;
		region.junction_center = transform.xform(point->get_position());
		region.junction_center.x /= p_stride;
		region.junction_center.z /= p_stride;
		region.bounds = project_sections(region.sections, transform, p_stride, p_grid, &region.junction_center);
		if (region.bounds.has_area()) {
			p_stamp(region);
		}
	}
	const TypedArray<CrimsonLandscapeSplineSegment> segments = p_graph.get_segments();
	for (int i = 0; i < segments.size(); ++i) {
		const CrimsonLandscapeSplineSegment *segment = Object::cast_to<CrimsonLandscapeSplineSegment>(segments[i]);
		SplineFootprint region;
		region.raise = segment->is_raising_terrain();
		region.lower = segment->is_lowering_terrain();
		region.paint_target = segment->get_paint_layer();
		if (!region.raise && !region.lower && region.paint_target.is_empty()) {
			continue;
		}
		region.sections = p_graph.evaluate_segment(segment);
		if (region.sections.size() < 2) {
			continue;
		}
		region.bounds = project_sections(region.sections, transform, p_stride, p_grid);
		if (region.bounds.has_area()) {
			p_stamp(region);
		}
	}
}

struct SplineAlphaBlock {
	Vector2i origin;
	int width = 0;
	PackedFloat32Array heights;
	PackedInt32Array alpha_flags;

	void initialize(const Vector2i &p_key, const Vector2i &p_grid_size) {
		constexpr int side = CrimsonTerrainHeightLayers::BLOCK_SIZE;
		origin = p_key * side;
		const Vector2i size = (p_grid_size - origin).min(Vector2i(side, side));
		width = size.x;
		const int count = size.x * size.y;
		heights.resize(count);
		heights.fill(0.0);
		alpha_flags.resize(count);
		// Keep Unreal's full 16-bit remaining factor while combining overlapping sections.
		alpha_flags.fill(65535 << 2);
	}

	void accumulate(const Vector2i &p_at, real_t p_height, float p_opacity, int32_t p_flags) {
		const Vector2i offset = p_at - origin;
		const int index = offset.y * width + offset.x;
		const float previous = heights[index] * HEIGHT_UNITS + HEIGHT_ZERO;
		const float source = Math::floor(CLAMP(float(p_height) * HEIGHT_UNITS + HEIGHT_ZERO, 0.0f, HEIGHT_MAX));
		const float merged = Math::floor(CLAMP(source * p_opacity + previous * (1 - p_opacity), 0.0f, HEIGHT_MAX));
		heights.ptrw()[index] = (merged - HEIGHT_ZERO) / HEIGHT_UNITS;
		const int32_t previous_alpha = alpha_flags[index];
		const int32_t remaining = int32_t((previous_alpha >> 2) * (1 - p_opacity));
		alpha_flags.ptrw()[index] = (remaining << 2) | (previous_alpha & 3) | p_flags;
	}

	Dictionary export_block() const {
		PackedInt32Array flags = alpha_flags;
		for (int i = 0; i < flags.size(); ++i) {
			const int32_t value = flags[i];
			flags.ptrw()[i] = ((value >> 4) << 2) | (value & 3);
		}
		Dictionary block;
		block["heights"] = heights;
		block["alpha_and_flags"] = flags;
		return block;
	}
};

constexpr int SPLINE_PAINT_BLOCK_SIDE = 64;
} // namespace

void CrimsonTerrain::apply_landscape_editor_spline(CrimsonLandscapeSpline *p_spline) {
	if (!p_spline || p_spline->get_terrain() != this || !_has_height_data()) {
		return;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const int width = _sample_width();
	const Vector2i grid_size(width, _sample_depth());
	for_each_spline_footprint(*p_spline, step, grid_size, [&](const SplineFootprint &p_stamp) {
		const StringName paint = p_stamp.paint_target;
		const Rect2i bounds = p_stamp.bounds;
		const Vector2i lower = bounds.position;
		const Vector2i upper = bounds.get_end() - Vector2i(1, 1);
		const int area = bounds.get_area();
		const auto raster_index = [&](const Vector2i &p_at) {
			return (p_at.y - lower.y) * bounds.size.x + p_at.x - lower.x;
		};
		if (p_stamp.raise || p_stamp.lower) {
			Vector<float> destination;
			ERR_FAIL_COND(destination.resize(area) != OK);
			float *values = destination.ptrw();
			const float *source = heights.ptr();
			for (int z = lower.y; z <= upper.y; ++z) {
				for (int x = lower.x; x <= upper.x; ++x) {
					values[raster_index(Vector2i(x, z))] = source[z * width + x];
				}
			}
			p_stamp.raster(false, [&](const Vector2i &p_at, real_t p_target, float p_opacity) {
				float &height = values[raster_index(p_at)];
				const float before = Math::round(CLAMP(height * HEIGHT_UNITS + HEIGHT_ZERO, 0.0f, HEIGHT_MAX));
				const float target = p_target * HEIGHT_UNITS + HEIGHT_ZERO;
				const float after = Math::floor(CLAMP(Math::lerp(before, target, p_opacity), 0.0f, HEIGHT_MAX));
				if ((after > before && p_stamp.raise) || (after < before && p_stamp.lower)) {
					height = (after - HEIGHT_ZERO) / HEIGHT_UNITS;
				}
			});
			_apply_advanced_sculpt_samples(bounds, destination, false);
		}
		if (!paint.is_empty()) {
			Vector<uint8_t> destination;
			ERR_FAIL_COND(destination.resize(area) != OK);
			uint8_t *values = destination.ptrw();
			for (int z = lower.y; z <= upper.y; ++z) {
				for (int x = lower.x; x <= upper.x; ++x) {
					const Vector2i sample(x, z);
					values[raster_index(sample)] = uint8_t(Math::round(CLAMP(_sample_paint_target(paint, Vector2(sample) / height_segments_per_cell), 0.0, 1.0) * 255.0));
				}
			}
			p_stamp.raster(true, [&](const Vector2i &p_at, real_t, float p_opacity) {
				uint8_t &value = values[raster_index(p_at)];
				value = uint8_t(Math::lerp(float(value), 255.0f, p_opacity));
			});
			const Rect2i edited = _edit_paint_target(paint, bounds, [&](const Vector2i &p_at, uint8_t p_previous) {
				return _has_component_at_sample(p_at) ? values[raster_index(p_at)] : p_previous;
			});
			_refresh_paint_target_cells(edited);
		}
	});
}

void CrimsonTerrain::queue_landscape_spline_layer_update() {
	if (!landscape_spline_layer_update_pending && is_inside_tree() && Engine::get_singleton()->is_editor_hint() && (get_landscape_spline_height_layer() != 0 || landscape_spline_has_paint)) {
		landscape_spline_layer_update_pending = true;
		callable_mp(this, &CrimsonTerrain::rebuild_landscape_spline_layer).call_deferred();
	}
}

void CrimsonTerrain::rebuild_landscape_spline_layer() {
	landscape_spline_layer_update_pending = false;
	const int64_t layer = get_landscape_spline_height_layer();
	if (!is_inside_tree() || !_has_height_data()) {
		return;
	}
	if (layer == 0) {
		if (landscape_spline_has_paint) {
			set_landscape_spline_paint_layer(0, Dictionary());
			landscape_spline_has_paint = false;
		}
		return;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector2i grid_size(_sample_width(), _sample_depth());
	HashMap<Vector2i, SplineAlphaBlock> height_blocks;
	HashMap<StringName, HashMap<Vector2i, PackedByteArray>> paint_targets;
	for (int child = 0; child < get_child_count(); ++child) {
		const CrimsonLandscapeSpline *graph = Object::cast_to<CrimsonLandscapeSpline>(get_child(child));
		if (!graph || !graph->is_inside_tree()) {
			continue;
		}
		for_each_spline_footprint(*graph, step, grid_size, [&](const SplineFootprint &p_stamp) {
			const int32_t flags = int32_t(p_stamp.lower) | (int32_t(p_stamp.raise) << 1);
			if (flags != 0) {
				p_stamp.raster(false, [&](const Vector2i &p_at, real_t p_height, float p_opacity) {
					if (!_has_component_at_sample(p_at)) {
						return;
					}
					const Vector2i key = p_at / CrimsonTerrainHeightLayers::BLOCK_SIZE;
					SplineAlphaBlock *block = height_blocks.getptr(key);
					if (!block) {
						block = &height_blocks[key];
						block->initialize(key, grid_size);
					}
					block->accumulate(p_at, p_height, p_opacity, flags);
				});
			}
			if (!p_stamp.paint_target.is_empty()) {
				HashMap<Vector2i, PackedByteArray> &blocks = paint_targets[p_stamp.paint_target];
				p_stamp.raster(true, [&](const Vector2i &p_at, real_t, float p_opacity) {
					if (!_has_component_at_sample(p_at)) {
						return;
					}
					const Vector2i key = p_at / SPLINE_PAINT_BLOCK_SIDE;
					PackedByteArray &block = blocks[key];
					if (block.is_empty()) {
						block.resize(SPLINE_PAINT_BLOCK_SIDE * SPLINE_PAINT_BLOCK_SIDE);
						block.fill(0);
					}
					const Vector2i local = p_at - key * SPLINE_PAINT_BLOCK_SIDE;
					uint8_t &value = block.ptrw()[local.y * SPLINE_PAINT_BLOCK_SIDE + local.x];
					value = uint8_t(Math::lerp(float(value), 255.0f, p_opacity));
				});
			}
		});
	}
	Dictionary data;
	for (const KeyValue<Vector2i, SplineAlphaBlock> &entry : height_blocks) {
		data[entry.key] = entry.value.export_block();
	}
	write_height_edit_layer_alpha_blocks(layer, data);
	Dictionary paint;
	for (const KeyValue<StringName, HashMap<Vector2i, PackedByteArray>> &target : paint_targets) {
		Dictionary blocks;
		for (const KeyValue<Vector2i, PackedByteArray> &entry : target.value) {
			blocks[entry.key] = entry.value;
		}
		paint[target.key] = blocks;
	}
	set_landscape_spline_paint_layer(layer, paint);
	landscape_spline_has_paint = !paint.is_empty();
}

#endif // TOOLS_ENABLED
