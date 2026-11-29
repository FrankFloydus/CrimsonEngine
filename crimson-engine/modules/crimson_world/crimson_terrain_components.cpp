#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "crimson_terrain_raster.h"

void CrimsonTerrain::_bind_component_methods() {
	ClassDB::bind_method(D_METHOD("has_terrain_component", "cell"), &CrimsonTerrain::has_terrain_component);
	ClassDB::bind_method(D_METHOD("get_inactive_terrain_components"), &CrimsonTerrain::get_inactive_terrain_components);
	ClassDB::bind_method(D_METHOD("set_inactive_terrain_components", "components"), &CrimsonTerrain::set_inactive_terrain_components);
	ClassDB::bind_method(D_METHOD("get_selected_terrain_components"), &CrimsonTerrain::get_selected_terrain_components);
	ClassDB::bind_method(D_METHOD("set_selected_terrain_components", "components"), &CrimsonTerrain::set_selected_terrain_components);
	ClassDB::bind_method(D_METHOD("_undo_create_landscape"), &CrimsonTerrain::_undo_create_landscape);
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "_inactive_terrain_components", PROPERTY_HINT_ARRAY_TYPE, "Vector2i", PROPERTY_USAGE_STORAGE), "set_inactive_terrain_components", "get_inactive_terrain_components");
}

void CrimsonTerrain::_undo_create_landscape() {
	ERR_FAIL_COND(!Engine::get_singleton()->is_editor_hint());
	while (!preview_cells.is_empty()) {
		_remove_cell_preview(preview_cells.begin()->key);
	}
#ifdef TOOLS_ENABLED
	_clear_overview();
	set_landscape_heightmap_layout(Dictionary());
#endif
	cell_count = Vector2i();
	heights.clear();
	paint_weights.clear();
	fine_paint_weights.clear();
	legacy_paint_weights.clear();
	paint_target_maps.clear();
	imported_paint_target_keys.clear();
	paint_target_groups.clear();
	paint_component_allow_list.clear();
	paint_target_segments = 0;
	_set_paint_edit_layer_state(Dictionary());
	paint_target_state_dirty = false;
	height_edit_layers = CrimsonTerrainHeightLayers();
	height_edit_layers_dirty = false;
	pending_composite_before.clear();
	height_erase_baseline.clear();
	height_visibility.clear();
	_deserialize_visibility_edit_layer_state(Dictionary());
	visibility_composed_vertices.clear();
	inactive_terrain_components.clear();
	selected_terrain_components.clear();
	dirty_cells.clear();
	remove_meta(SNAME("landscape_quads_per_section"));
	remove_meta(SNAME("landscape_sections_per_component_axis"));
	_refresh_water_surface();
	notify_property_list_changed();
	emit_signal(SNAME("terrain_cells_changed"));
	emit_signal(SNAME("terrain_edited"));
}

void CrimsonTerrain::set_selected_terrain_components(const TypedArray<Vector2i> &p_cells) {
	HashSet<Vector2i> seen;
	selected_terrain_components.clear();
	for (int index = 0; index < p_cells.size(); ++index) {
		const Vector2i cell = p_cells[index];
#ifdef TOOLS_ENABLED
		if (Engine::get_singleton()->is_editor_hint() && !is_editor_terrain_component_loaded(cell)) {
			continue;
		}
#endif
		if (has_terrain_component(cell) && !seen.has(cell)) {
			seen.insert(cell);
			selected_terrain_components.push_back(cell);
		}
	}
}

bool CrimsonTerrain::has_terrain_component(Vector2i p_cell) const {
	return _is_valid_cell(p_cell) && !inactive_terrain_components.has(p_cell);
}

Error CrimsonTerrain::build_component_expansion(const Rect2i &p_bounds, Dictionary &r_before, Dictionary &r_with_gaps) const {
	ERR_FAIL_COND_V(!_has_height_data(), ERR_UNCONFIGURED);
	const Vector2i new_count = p_bounds.size;
	const int component_limit = MIN(MAX_CELLS_PER_AXIS, 8191 / height_segments_per_cell);
	if (!p_bounds.encloses(Rect2i(Vector2i(), cell_count)) || new_count.x > component_limit || new_count.y > component_limit) {
		return ERR_INVALID_PARAMETER;
	}
	const Vector2i offset = p_bounds.position;
	const Vector2i old_samples(_sample_width(), _sample_depth());
	const Vector2i new_samples = new_count * height_segments_per_cell + Vector2i(1, 1);
	PackedFloat32Array next_heights;
	using namespace CrimsonTerrainRaster;
	Error error = transform(Samples{ old_samples, heights }, new_samples, EXPAND, -offset * height_segments_per_cell, 0.0, PackedFloat32Array(), next_heights);
	if (error != OK) {
		return error;
	}
	Dictionary next_layers;
	error = _build_height_layer_grid_state(new_samples, -offset * height_segments_per_cell, false, false, next_layers);
	if (error != OK) {
		return error;
	}
	Dictionary next_paint;
	error = _retile_paint_weights(new_count, Vector2(offset), 1.0, height_segments_per_cell, next_paint);
	if (error != OK) {
		return error;
	}

	TypedArray<Vector2i> next_gaps;
	for (int z = 0; z < new_count.y; ++z) {
		for (int x = 0; x < new_count.x; ++x) {
			const Vector2i cell(x, z);
			if (!has_terrain_component(cell + offset)) {
				next_gaps.push_back(cell);
			}
		}
	}
	Dictionary next_visibility;
	for (const KeyValue<Variant, Variant> &entry : height_visibility) {
		next_visibility[Vector2i(entry.key) - offset] = entry.value;
	}
	const Vector2 offset_meters = Vector2(offset) * cell_size;
	Transform3D next_transform = get_transform();
	next_transform.origin += next_transform.basis.xform(Vector3(offset_meters.x, 0, offset_meters.y));

	r_before = _landscape_retile_snapshot();
	r_with_gaps = r_before.duplicate();
#ifdef TOOLS_ENABLED
	r_with_gaps[SNAME("heightmap_layout")] = build_shifted_landscape_heightmap_layout(-offset);
#endif
	const Dictionary component_levels = r_before.get(SNAME("component_levels"), Dictionary());
	Dictionary shifted_levels;
	for (const KeyValue<Variant, Variant> &entry : component_levels) {
		shifted_levels[Vector2i(entry.key) - offset] = entry.value;
	}
	r_with_gaps[SNAME("component_levels")] = shifted_levels;
	r_with_gaps[SNAME("transform")] = next_transform;
	r_with_gaps[SNAME("count")] = new_count;
	r_with_gaps[SNAME("heights")] = next_heights;
	if (!next_layers.is_empty()) {
		r_with_gaps[SNAME("height_edit_layers")] = next_layers;
	}
	r_with_gaps[SNAME("paint")] = next_paint;
	r_with_gaps[SNAME("inactive_components")] = next_gaps;
	r_with_gaps[SNAME("visibility")] = next_visibility;
	r_with_gaps[SNAME("visibility_edit_layers")] = build_visibility_grid_state(new_samples, -offset * height_segments_per_cell, false);
	r_with_gaps[SNAME("foliage")] = _retile_foliage(new_count, cell_size, offset_meters);
	return OK;
}

void CrimsonTerrain::fill_new_component_heights(const Rect2i &p_area, Vector2i p_previous_count, const TypedArray<Vector2i> &p_previous_gaps, const PackedFloat32Array &p_previous_heights) {
	const int segments = get_height_segments_per_cell();
	const int previous_stride = p_previous_count.x * segments + 1;
	const int stride = _sample_width();
	const Rect2i old_region(Vector2i(), p_previous_count);
	const Rect2i area = p_area.intersection(Rect2i(Vector2i(), cell_count));
	if (!area.has_area()) {
		return;
	}
	const Rect2i search_region = p_area.grow(1).intersection(old_region);
	const Vector2i directions[] = { Vector2i(-1, 0), Vector2i(1, 0), Vector2i(0, -1), Vector2i(0, 1) };
	HashSet<Vector2i> previous_gaps;
	for (int i = 0; i < p_previous_gaps.size(); ++i) {
		previous_gaps.insert(p_previous_gaps[i]);
	}
	const auto existed = [&](Vector2i p_cell) {
		return old_region.has_point(p_cell) && !previous_gaps.has(p_cell);
	};
	const auto fill_samples = [&](const PackedFloat32Array &p_source, const Rect2i &p_source_bounds,
								  PackedFloat32Array &r_target, const Rect2i &p_target_bounds) {
		const float *previous = p_source.ptr();
		float *height = r_target.ptrw();
		for (int cz = area.position.y; cz < area.get_end().y; ++cz) {
			for (int cx = area.position.x; cx < area.get_end().x; ++cx) {
				const Vector2i cell(cx, cz);
				if (existed(cell)) {
					continue;
				}
				Vector2i neighbors[4];
				bool found[4] = {};
				for (int side = 0; side < 4; ++side) {
					const Vector2i direction = directions[side];
					for (Vector2i neighbor = cell + direction; search_region.has_point(neighbor); neighbor += direction) {
						if (existed(neighbor)) {
							neighbors[side] = neighbor;
							found[side] = true;
							break;
						}
					}
				}
				const Vector2i origin = cell * segments;
				for (int z = 0; z <= segments; ++z) {
					for (int x = 0; x <= segments; ++x) {
						const Vector2i sample = origin + Vector2i(x, z);
						// Preserve every sample owned by a neighboring component, including diagonal corners.
						if ((x == 0 && existed(cell + directions[0])) || (x == segments && existed(cell + directions[1])) ||
								(z == 0 && existed(cell + directions[2])) || (z == segments && existed(cell + directions[3])) ||
								((x == 0 || x == segments) && (z == 0 || z == segments) &&
										existed(cell + Vector2i(x == 0 ? -1 : 1, z == 0 ? -1 : 1)))) {
							continue;
						}
						float edge[4] = {};
						int distance[4] = {};
						for (int side = 0; side < 4; ++side) {
							if (!found[side]) {
								continue;
							}
							const bool horizontal = side < 2;
							const int facing_edge = (side & 1) == 0 ? segments : 0;
							const Vector2i contact = horizontal ? Vector2i(neighbors[side].x * segments + facing_edge, sample.y) : Vector2i(sample.x, neighbors[side].y * segments + facing_edge);
							const Vector2i source = contact - p_source_bounds.position;
							edge[side] = previous[source.y * p_source_bounds.size.x + source.x];
							const Vector2i offset = (contact - sample).abs();
							distance[side] = offset.x + offset.y;
						}
						float value[2] = {};
						int closest[2] = {};
						bool has_axis[2] = {};
						for (int axis = 0; axis < 2; ++axis) {
							const int a = axis * 2;
							const int b = a + 1;
							has_axis[axis] = found[a] || found[b];
							if (found[a] && found[b]) {
								value[axis] = (edge[a] * distance[b] + edge[b] * distance[a]) / (distance[a] + distance[b]);
								closest[axis] = MIN(distance[a], distance[b]);
							} else if (has_axis[axis]) {
								const int side = found[a] ? a : b;
								value[axis] = edge[side];
								closest[axis] = distance[side];
							}
						}
						float interpolated = has_axis[0] ? value[0] : value[1];
						if (has_axis[0] && has_axis[1]) {
							interpolated = (value[0] * closest[1] + value[1] * closest[0]) / (closest[0] + closest[1]);
						}
						const Vector2i destination = sample - p_target_bounds.position;
						height[destination.y * p_target_bounds.size.x + destination.x] = std::floor(interpolated * 128.0f) / 128.0f;
					}
				}
			}
		}
	};

	if (height_edit_layers.is_enabled()) {
		const Vector2i border(1, 1);
		const Rect2i source_bounds(search_region.position * segments, search_region.size * segments + border);
		const Rect2i target_bounds(area.position * segments, area.size * segments + border);
		CrimsonTerrainHeightLayers candidate = height_edit_layers;
		bool changed = false;
		for (const Dictionary layer : height_edit_layers.get_layers()) {
			// Spline and script layers author their output separately from the manual height maps.
			if (int(layer["blend"]) != CrimsonTerrainHeightLayers::ADDITIVE) {
				continue;
			}
			const int64_t id = layer["id"];
			const PackedFloat32Array source = height_edit_layers.read_layer(id, source_bounds);
			const PackedFloat32Array original = height_edit_layers.read_layer(id, target_bounds);
			ERR_FAIL_COND(source.size() != source_bounds.get_area() || original.size() != target_bounds.get_area());
			PackedFloat32Array updated = original;
			fill_samples(source, source_bounds, updated, target_bounds);
			if (updated != original) {
				ERR_FAIL_COND(!candidate.write_layer(id, target_bounds, updated, false, true));
				changed = true;
			}
		}
		if (changed) {
			height_edit_layers = std::move(candidate);
			_refresh_height_edit_layers();
		}
		return;
	}

	PackedFloat32Array result = heights;
	fill_samples(p_previous_heights, Rect2i(0, 0, previous_stride, p_previous_count.y * segments + 1),
			result, Rect2i(0, 0, stride, _sample_depth()));
	set_heights(result);
}

bool CrimsonTerrain::_has_component_at_sample(Vector2i p_sample) const {
	if (inactive_terrain_components.is_empty()) {
		return true;
	}

	const int segments = get_height_segments_per_cell();
	const Vector2i cell = p_sample / segments;
	const bool on_column_edge = p_sample.x % segments == 0;
	const bool on_row_edge = p_sample.y % segments == 0;
	return has_terrain_component(cell) ||
			(on_column_edge && has_terrain_component(cell - Vector2i(1, 0))) ||
			(on_row_edge && has_terrain_component(cell - Vector2i(0, 1))) ||
			(on_column_edge && on_row_edge && has_terrain_component(cell - Vector2i(1, 1)));
}

TypedArray<Vector2i> CrimsonTerrain::get_inactive_terrain_components() const {
	TypedArray<Vector2i> components;
	for (const Vector2i &cell : inactive_terrain_components) {
		components.push_back(cell);
	}
	components.sort();
	return components;
}

void CrimsonTerrain::set_inactive_terrain_components(const TypedArray<Vector2i> &p_cells) {
	HashSet<Vector2i> next;
	for (int index = 0; index < p_cells.size(); ++index) {
		const Vector2i cell = p_cells[index];
		if (cell.x >= 0 && cell.y >= 0 && cell.x < MAX_CELLS_PER_AXIS && cell.y < MAX_CELLS_PER_AXIS) {
			next.insert(cell);
		}
	}

	Vector<Vector2i> changed;
	for (const Vector2i &cell : inactive_terrain_components) {
		if (!next.has(cell) && _is_valid_cell(cell)) {
			changed.push_back(cell);
		}
	}
	for (const Vector2i &cell : next) {
		if (!inactive_terrain_components.has(cell) && _is_valid_cell(cell)) {
			changed.push_back(cell);
		}
	}
	inactive_terrain_components = std::move(next);
	if (changed.is_empty() || !_has_height_data() || !is_inside_tree()) {
		return;
	}

	HashSet<Vector2i> neighbors;
	for (const Vector2i &cell : changed) {
		dirty_cells.insert(cell);
		if (has_terrain_component(cell)) {
			set_cell_preview_visible(cell, true);
		} else {
			_remove_cell_preview(cell);
		}
#ifdef TOOLS_ENABLED
		hidden_overview_cells.erase(cell);
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
#endif
		for (int z = 0; z < FOLIAGE_CHUNKS_PER_CELL; ++z) {
			for (int x = 0; x < FOLIAGE_CHUNKS_PER_CELL; ++x) {
				_queue_foliage_chunk(cell * FOLIAGE_CHUNKS_PER_CELL + Vector2i(x, z));
			}
		}
		for (int z = -1; z <= 1; ++z) {
			for (int x = -1; x <= 1; ++x) {
				const Vector2i neighbor = cell + Vector2i(x, z);
				if (has_terrain_component(neighbor)) {
					neighbors.insert(neighbor);
				}
			}
		}
	}
	for (const Vector2i &cell : neighbors) {
		_refresh_changed_height_cell(cell);
	}
	emit_signal(SNAME("terrain_cells_changed"));
	emit_signal(SNAME("terrain_edited"));
}
