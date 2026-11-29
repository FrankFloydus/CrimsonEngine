#include "crimson_terrain.h"

#ifdef TOOLS_ENABLED

#include "core/config/engine.h"
#include "crimson_terrain_raster.h"
#include "crimson_terrain_region_source.h"
#include "crimson_terrain_visibility.h"
#include "streaming_world.h"

void CrimsonTerrain::replace_landscape_sampling(int p_segments, int p_editor_segments, const PackedFloat32Array &p_heights, const Dictionary &p_layers, const Dictionary &p_visibility, const Dictionary &p_paint) {
	ERR_FAIL_COND(!Engine::get_singleton()->is_editor_hint() || !_has_height_data() || height_stroke_active);
	ERR_FAIL_COND(Object::cast_to<StreamingWorld>(get_parent()));
	ERR_FAIL_COND(!is_supported_height_resolution(p_segments) || !is_supported_height_resolution(p_editor_segments));
	const Vector2i size = cell_count * p_segments + Vector2i(1, 1);
	ERR_FAIL_COND(p_heights.size() != size.x * size.y);
	for (const float value : p_heights) {
		ERR_FAIL_COND(!Math::is_finite(value));
	}
	if (p_segments == height_segments_per_cell && p_editor_segments == sculpt_resolution && p_heights == heights) {
		return;
	}
	Dictionary paint_state = p_paint;
	if (paint_state.is_empty()) {
		ERR_FAIL_COND(build_landscape_resample_paint(p_segments, paint_state) != OK);
	}
	CrimsonTerrainHeightLayers next_layers;
	Dictionary layer_state = p_layers;
	if (layer_state.is_empty() && height_edit_layers.is_enabled()) {
		ERR_FAIL_COND(build_landscape_resample_layers(p_segments, layer_state) != OK);
	}
	PackedFloat32Array next_heights = p_heights;
	if (!layer_state.is_empty()) {
		ERR_FAIL_COND(!next_layers.deserialize(layer_state, size));
		next_heights = next_layers.compose(Rect2i(Vector2i(), size));
		ERR_FAIL_COND(next_heights.size() != p_heights.size());
		height_edit_layers = std::move(next_layers);
		height_edit_layers_combined = layer_state.get(SNAME("combined"), true);
		height_edit_layers_dirty = true;
	}
	const Dictionary visibility_state = p_visibility.is_empty() ? build_visibility_grid_state(size, Vector2i(), true) : p_visibility;
	height_segments_per_cell = p_segments;
	sculpt_resolution = p_editor_segments;
	heights = next_heights;
	set_paint_weights(paint_state);
	height_erase_baseline.clear();
	_deserialize_visibility_edit_layer_state(visibility_state);
	visibility_composed_vertices = _compose_visibility_vertices();
	_update_changed_samples(Vector2i(), size - Vector2i(1, 1));
	emit_signal(SNAME("terrain_cells_changed"));
}

Rect2i CrimsonTerrain::get_landscape_resize_bounds() const {
	if (inactive_terrain_components.is_empty()) {
		return Rect2i(Vector2i(), cell_count);
	}
	Vector2i first = cell_count;
	Vector2i last(-1, -1);
	for (int z = 0; z < cell_count.y; ++z) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, z);
			if (!inactive_terrain_components.has(cell)) {
				first = first.min(cell);
				last = last.max(cell);
			}
		}
	}
	return last.x >= first.x && last.y >= first.y ? Rect2i(first, last - first + Vector2i(1, 1)) : Rect2i();
}

bool CrimsonTerrain::get_landscape_retile_grid(int p_segments, bool p_expand, Vector2i &r_count, real_t &r_component_width, bool p_resample) const {
	if (!_has_height_data() || !is_supported_height_resolution(p_segments) || !is_supported_height_resolution(height_segments_per_cell)) {
		return false;
	}
	const Rect2i occupied = get_landscape_resize_bounds();
	if (!occupied.has_area()) {
		return false;
	}
	if (p_resample) {
		r_count = occupied.size;
		r_component_width = cell_size;
		return true;
	}
	const int64_t numerator = int64_t(cell_size) * p_segments;
	if (numerator > int64_t(INT32_MAX) * height_segments_per_cell) {
		return false;
	}
	const Vector2i quads = occupied.size * height_segments_per_cell;
	const Vector2i bias = p_expand ? Vector2i(p_segments - 1, p_segments - 1) : Vector2i();
	r_count = ((quads + bias) / p_segments).max(Vector2i(1, 1));
	r_component_width = real_t(double(numerator) / height_segments_per_cell);
	return r_count.x <= MAX_CELLS_PER_AXIS && r_count.y <= MAX_CELLS_PER_AXIS;
}

Dictionary CrimsonTerrain::_landscape_retile_snapshot() const {
	Dictionary state;
	state[SNAME("transform")] = get_transform();
	state[SNAME("count")] = cell_count;
	state[SNAME("cell_size")] = cell_size;
	state[SNAME("segments")] = height_segments_per_cell;
	state[SNAME("sculpt_resolution")] = sculpt_resolution;
	state[SNAME("heights")] = heights;
	if (height_edit_layers.is_enabled()) {
		state[SNAME("height_edit_layers")] = get_height_edit_layer_state();
	}
	state[SNAME("paint")] = get_paint_weights();
	state[SNAME("visibility")] = get_height_visibility();
	state[SNAME("visibility_edit_layers")] = get_visibility_edit_layer_state();
	state[SNAME("inactive_components")] = get_inactive_terrain_components();
	state[SNAME("component_levels")] = get_landscape_component_levels();
	state[SNAME("heightmap_layout")] = get_landscape_heightmap_layout();
	state[SNAME("foliage")] = get_foliage_chunks();
	return state;
}

Error CrimsonTerrain::build_landscape_retile(int p_segments, bool p_expand, Dictionary &r_before, Dictionary &r_after, bool p_resample) const {
	if (!Engine::get_singleton()->is_editor_hint() || Object::cast_to<StreamingWorld>(get_parent())) {
		return ERR_UNAVAILABLE;
	}
	Vector2i count;
	real_t component_width;
	if (!get_landscape_retile_grid(p_segments, p_expand, count, component_width, p_resample)) {
		return ERR_INVALID_PARAMETER;
	}
	const int64_t interval = int64_t(cell_size) * p_segments;
	const int next_cell_size = p_resample ? cell_size : MAX(int((interval + height_segments_per_cell / 2) / height_segments_per_cell), 1);
	const real_t grid_scale = component_width / next_cell_size;
	const Vector2i old_samples(_sample_width(), _sample_depth());
	const Rect2i occupied = get_landscape_resize_bounds();
	const Rect2i source_samples(occupied.position * height_segments_per_cell, occupied.size * height_segments_per_cell + Vector2i(1, 1));
	const Vector2i new_samples = count * p_segments + Vector2i(1, 1);
	const Vector2i window_offset = p_resample ? Vector2i() : (source_samples.size - new_samples) / 2;
	const Vector2i offset = source_samples.position + window_offset;
	const Vector2 offset_meters = Vector2(offset) * (real_t(cell_size) / height_segments_per_cell);
	const real_t component_ratio = p_resample ? real_t(1.0) : real_t(p_segments) / height_segments_per_cell;
	const Vector2 component_offset = Vector2(offset) / height_segments_per_cell;
	Dictionary next_component_levels;
	if (!landscape_component_levels.is_empty()) {
		const int source_span = p_resample ? height_segments_per_cell : p_segments;
		const Vector2i new_component_size(source_span, source_span);
		const Rect2i old_grid(source_samples.position, source_samples.size - Vector2i(1, 1));
		for (int z = 0; z < count.y; ++z) {
			for (int x = 0; x < count.x; ++x) {
				const Vector2i cell(x, z);
				const Rect2i overlap = old_grid.intersection(Rect2i(offset + cell * source_span, new_component_size));
				if (!overlap.has_area()) {
					continue;
				}
				const Vector2i first = overlap.position / height_segments_per_cell;
				const Vector2i last = (overlap.get_end() - Vector2i(1, 1)) / height_segments_per_cell;
				NodePath level;
				bool has_source = false;
				for (int source_z = first.y; source_z <= last.y; ++source_z) {
					for (int source_x = first.x; source_x <= last.x; ++source_x) {
						const Vector2i source(source_x, source_z);
						if (!has_terrain_component(source)) {
							continue;
						}
						const NodePath source_level = landscape_component_levels.get(source, NodePath());
						if (has_source && level != source_level) {
							return ERR_ALREADY_IN_USE;
						}
						level = source_level;
						has_source = true;
					}
				}
				if (!level.is_empty()) {
					next_component_levels[cell] = level;
				}
			}
		}
	}

	const Rect2i used_samples = !p_resample && !inactive_terrain_components.is_empty() ? source_samples.intersection(Rect2i(offset, new_samples)) : Rect2i();
	const CrimsonTerrainRegionSource source_region(*this, used_samples, CrimsonTerrainRegionSource::ComponentSource::AUTHORED_COMPONENTS);
	const CrimsonTerrainRegionSource *sparse_source = source_region.get_absent_cells().is_empty() ? nullptr : &source_region;
	PackedFloat32Array source_heights = heights;
	Error error = sparse_source ? sparse_source->fill_missing_heights(heights, old_samples, source_heights) : OK;
	if (error != OK) {
		return error;
	}
	PackedFloat32Array next_heights;
	using namespace CrimsonTerrainRaster;
	error = transform(Samples{ old_samples, source_heights }, new_samples, p_resample ? RESAMPLE_PACKED_HEIGHT : EXPAND, -window_offset, 0.0, PackedFloat32Array(), next_heights, source_samples);
	if (error != OK) {
		return error;
	}
	Dictionary next_layers;
	error = _build_height_layer_grid_state(new_samples, -window_offset, p_resample, false, next_layers, source_samples, sparse_source);
	if (error != OK) {
		return error;
	}
	Dictionary next_paint;
	error = _retile_paint_weights(count, component_offset, component_ratio, p_segments, next_paint, occupied, p_resample, sparse_source);
	if (error != OK) {
		return error;
	}
	Dictionary next_visibility;
	TypedArray<Vector2i> next_inactive;
	_retile_visibility(count, component_ratio, component_offset, occupied, next_visibility, next_inactive);
	Transform3D next_transform = get_transform();
	next_transform.origin += next_transform.basis.xform(Vector3(offset_meters.x, 0, offset_meters.y));
	// Component storage uses an integer width. Carry the fractional part in
	// the horizontal transform so the original world sample spacing survives.
	next_transform.basis = next_transform.basis.scaled_local(Vector3(grid_scale, 1.0, grid_scale));

	r_before = _landscape_retile_snapshot();
	r_after[SNAME("transform")] = next_transform;
	r_after[SNAME("count")] = count;
	r_after[SNAME("cell_size")] = next_cell_size;
	r_after[SNAME("segments")] = p_segments;
	r_after[SNAME("sculpt_resolution")] = p_segments;
	r_after[SNAME("heights")] = next_heights;
	if (!next_layers.is_empty()) {
		r_after[SNAME("height_edit_layers")] = next_layers;
	}
	r_after[SNAME("paint")] = next_paint;
	r_after[SNAME("visibility")] = next_visibility;
	r_after[SNAME("visibility_edit_layers")] = build_visibility_grid_state(new_samples, -window_offset, p_resample, source_samples, sparse_source);
	r_after[SNAME("inactive_components")] = next_inactive;
	r_after[SNAME("component_levels")] = next_component_levels;
	r_after[SNAME("heightmap_layout")] = Dictionary();
	r_after[SNAME("foliage")] = _retile_foliage(count, next_cell_size, offset_meters, grid_scale);
	return OK;
}

void CrimsonTerrain::apply_landscape_retile(const Dictionary &p_state) {
	ERR_FAIL_COND(!Engine::get_singleton()->is_editor_hint() || !_has_height_data() || height_stroke_active);
	ERR_FAIL_COND(Object::cast_to<StreamingWorld>(get_parent()));
	const Vector2i count = p_state.get(SNAME("count"), Vector2i());
	const int next_cell_size = p_state.get(SNAME("cell_size"), 0);
	const int segments = p_state.get(SNAME("segments"), 0);
	const int editor_segments = p_state.get(SNAME("sculpt_resolution"), 0);
	ERR_FAIL_COND(count.x < 1 || count.y < 1 || count.x > MAX_CELLS_PER_AXIS || count.y > MAX_CELLS_PER_AXIS || next_cell_size < 1);
	ERR_FAIL_COND(!is_supported_height_resolution(segments) || !is_supported_height_resolution(editor_segments));
	PackedFloat32Array next_heights = p_state.get(SNAME("heights"), PackedFloat32Array());
	const Vector2i size = count * segments + Vector2i(1, 1);
	ERR_FAIL_COND(next_heights.size() != size.x * size.y);
	for (const float value : next_heights) {
		ERR_FAIL_COND(!Math::is_finite(value));
	}
	const Dictionary layer_state = p_state.get(SNAME("height_edit_layers"), Dictionary());
	CrimsonTerrainHeightLayers next_layers;
	if (!layer_state.is_empty()) {
		ERR_FAIL_COND(!next_layers.deserialize(layer_state, size));
		next_heights = next_layers.compose(Rect2i(Vector2i(), size));
		ERR_FAIL_COND(next_heights.size() != int64_t(size.x) * size.y);
	}
	ERR_FAIL_COND_MSG(height_edit_layers.is_enabled() && !next_layers.is_enabled(), "Missing height edit layers in the terrain resize snapshot.");

	const Transform3D previous = get_transform();
	const Transform3D next_transform = p_state.get(SNAME("transform"), previous);
	ERR_FAIL_COND(!next_transform.is_finite() || Math::is_zero_approx(next_transform.basis.determinant()));
	const Transform3D child_offset = next_transform.affine_inverse() * previous;
	for (int index = 0; index < get_child_count(); index++) {
		if (Node3D *child = Object::cast_to<Node3D>(get_child(index))) {
			child->set_transform(child_offset * child->get_transform());
		}
	}
	while (!preview_cells.is_empty()) {
		_remove_cell_preview(preview_cells.begin()->key);
	}
	_clear_overview();
	hidden_overview_cells.clear();
	selected_terrain_components.clear();
	inactive_terrain_components.clear();
	dirty_cells.clear();
	cell_count = count;
	cell_size = next_cell_size;
	height_segments_per_cell = segments;
	sculpt_resolution = editor_segments;
	heights = next_heights;
	if (next_layers.is_enabled()) {
		height_edit_layers = std::move(next_layers);
		height_edit_layers_combined = layer_state.get(SNAME("combined"), true);
		height_edit_layers_dirty = true;
	}
	height_erase_baseline.clear();
	set_transform(next_transform);
	set_paint_weights(p_state.get(SNAME("paint"), Dictionary()));
	height_visibility = _sanitize_height_visibility(p_state.get(SNAME("visibility"), Dictionary()));
	_deserialize_visibility_edit_layer_state(p_state.get(SNAME("visibility_edit_layers"), Dictionary()));
	visibility_composed_vertices = _compose_visibility_vertices();
	const TypedArray<Vector2i> inactive = p_state.get(SNAME("inactive_components"), TypedArray<Vector2i>());
	for (const Vector2i cell : inactive) {
		inactive_terrain_components.insert(cell);
	}
	set_foliage_chunks(p_state.get(SNAME("foliage"), Dictionary()));
	set_landscape_component_levels(p_state.get(SNAME("component_levels"), Dictionary()));
	set_landscape_heightmap_layout(p_state.get(SNAME("heightmap_layout"), Dictionary()));
	_refresh_water_surface();

	const int tiles = count.x * count.y;
	if (tiles > MAX_CELL_PREVIEWS) {
		set_show_terrain_overview(true);
	} else {
		for (int z = 0; z < count.y; z++) {
			for (int x = 0; x < count.x; x++) {
				set_cell_preview_visible(Vector2i(x, z), true);
			}
		}
	}
	_update_changed_samples(Vector2i(), size - Vector2i(1, 1));
	emit_signal(SNAME("terrain_cells_changed"));
}

Dictionary CrimsonTerrain::_retile_foliage(Vector2i p_count, int p_cell_size, Vector2 p_offset, real_t p_grid_scale) const {
	Dictionary result;
	const Vector2 extent = Vector2(p_count) * p_cell_size;
	const real_t chunk_size = real_t(p_cell_size) / FOLIAGE_CHUNKS_PER_CELL;
	const Vector2i last_chunk = p_count * FOLIAGE_CHUNKS_PER_CELL - Vector2i(1, 1);
	// Foliage stores triples of position, normal, and variation per type.
	for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
		const Dictionary source = entry.value;
		for (const KeyValue<Variant, Variant> &bucket : source) {
			const PackedVector3Array records = bucket.value;
			for (int64_t i = 0; i + 2 < records.size(); i += 3) {
				Vector3 position = records[i];
				position.x = (position.x - p_offset.x) / p_grid_scale;
				position.z = (position.z - p_offset.y) / p_grid_scale;
				const Vector2 at(position.x, position.z);
				if (at.x < 0 || at.y < 0 || at.x > extent.x || at.y > extent.y) {
					continue;
				}
				const Vector2i chunk = Vector2i((at / chunk_size).floor()).min(last_chunk);
				Dictionary destination = result.get(chunk, Dictionary());
				PackedVector3Array moved = destination.get(bucket.key, PackedVector3Array());
				moved.push_back(position);
				const Vector3 normal = records[i + 1];
				moved.push_back(p_grid_scale == 1.0 ? normal : (normal * Vector3(p_grid_scale, 1.0, p_grid_scale)).normalized());
				moved.push_back(records[i + 2]);
				destination[bucket.key] = moved;
				result[chunk] = destination;
			}
		}
	}
	return result;
}

void CrimsonTerrain::_retile_visibility(Vector2i p_count, real_t p_component_ratio, Vector2 p_offset, const Rect2i &p_source_area, Dictionary &r_visibility, TypedArray<Vector2i> &r_inactive) const {
	if (height_visibility.is_empty() && inactive_terrain_components.is_empty()) {
		return;
	}
	using namespace CrimsonTerrainVisibility;
	const real_t size = p_component_ratio;
	for (int z = 0; z < p_count.y; z++) {
		for (int x = 0; x < p_count.x; x++) {
			const Vector2i cell(x, z);
			const Vector2 source = p_offset + Vector2(cell) * size;
			const Vector2i first = source.floor();
			const Vector2i end = (source + Vector2(size, size)).ceil();
			const Rect2i overlap = Rect2i(first, end - first).intersection(p_source_area);
			bool has_holes = false;
			bool has_active = false;
			for (int sy = overlap.position.y; sy < overlap.get_end().y; sy++) {
				for (int sx = overlap.position.x; sx < overlap.get_end().x; sx++) {
					const Vector2i at(sx, sy);
					const bool inactive = inactive_terrain_components.has(at);
					has_active |= !inactive;
					has_holes |= !inactive && height_visibility.has(at);
				}
			}
			if (!has_active) {
				r_inactive.push_back(cell);
				continue;
			}
			if (!has_holes) {
				continue;
			}

			PackedByteArray mask;
			ERR_FAIL_COND(mask.resize_initialized(MASK_BYTES) != OK);
			uint8_t *bits = mask.ptrw();
			bool any_hidden = false;
			for (int qz = 0; qz < CrimsonTerrainVisibility::SEGMENTS; qz++) {
				for (int qx = 0; qx < CrimsonTerrainVisibility::SEGMENTS; qx++) {
					const Vector2 at = source + Vector2(qx + 0.5, qz + 0.5) * (size / CrimsonTerrainVisibility::SEGMENTS);
					const Vector2i old_cell = at.floor();
					bool hidden = false;
					if (p_source_area.has_point(old_cell) && !inactive_terrain_components.has(old_cell)) {
						const Variant *old_mask = height_visibility.getptr(old_cell);
						if (old_mask) {
							const PackedByteArray bytes = *old_mask;
							const Vector2i source_quad = ((at - Vector2(old_cell)) * CrimsonTerrainVisibility::SEGMENTS).floor();
							const int bit = source_quad.y * CrimsonTerrainVisibility::SEGMENTS + source_quad.x;
							hidden = bytes[bit / 8] & (1 << (bit % 8));
						}
					}
					if (hidden) {
						const int bit = qz * CrimsonTerrainVisibility::SEGMENTS + qx;
						bits[bit / 8] |= 1 << (bit % 8);
						any_hidden = true;
					}
				}
			}
			if (any_hidden) {
				r_visibility[cell] = mask;
			}
		}
	}
}

#endif // TOOLS_ENABLED
