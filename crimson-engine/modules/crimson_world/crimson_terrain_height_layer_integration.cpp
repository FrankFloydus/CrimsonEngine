#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "crimson_terrain_raster.h"
#include "crimson_terrain_region_source.h"
#endif

void CrimsonTerrain::_bind_height_edit_layer_methods() {
	ClassDB::bind_method(D_METHOD("enable_height_edit_layers"), &CrimsonTerrain::enable_height_edit_layers);
	ClassDB::bind_method(D_METHOD("get_height_edit_layers"), &CrimsonTerrain::get_height_edit_layers);
	ClassDB::bind_method(D_METHOD("get_height_edit_layer_state"), &CrimsonTerrain::get_height_edit_layer_state);
	ClassDB::bind_method(D_METHOD("set_height_edit_layer_state", "state"), &CrimsonTerrain::set_height_edit_layer_state);
	ClassDB::bind_method(D_METHOD("get_active_height_edit_layer"), &CrimsonTerrain::get_active_height_edit_layer);
	ClassDB::bind_method(D_METHOD("add_height_edit_layer", "name", "blend_mode"), &CrimsonTerrain::add_height_edit_layer, DEFVAL(int(CrimsonTerrainHeightLayers::ADDITIVE)));
	ClassDB::bind_method(D_METHOD("remove_height_edit_layer", "id"), &CrimsonTerrain::remove_height_edit_layer);
	ClassDB::bind_method(D_METHOD("move_height_edit_layer", "id", "destination"), &CrimsonTerrain::move_height_edit_layer);
	ClassDB::bind_method(D_METHOD("select_height_edit_layer", "id"), &CrimsonTerrain::select_height_edit_layer);
	ClassDB::bind_method(D_METHOD("rename_height_edit_layer", "id", "name"), &CrimsonTerrain::rename_height_edit_layer);
	ClassDB::bind_method(D_METHOD("set_height_edit_layer_alpha", "id", "alpha"), &CrimsonTerrain::set_height_edit_layer_alpha);
	ClassDB::bind_method(D_METHOD("set_height_edit_layer_visible", "id", "visible"), &CrimsonTerrain::set_height_edit_layer_visible);
	ClassDB::bind_method(D_METHOD("set_height_edit_layer_locked", "id", "locked"), &CrimsonTerrain::set_height_edit_layer_locked);
	ClassDB::bind_method(D_METHOD("set_height_edit_layers_combined", "enabled"), &CrimsonTerrain::set_height_edit_layers_combined);
	ClassDB::bind_method(D_METHOD("get_height_edit_layers_combined"), &CrimsonTerrain::get_height_edit_layers_combined);
	ClassDB::bind_method(D_METHOD("get_height_edit_layer_input", "id"), &CrimsonTerrain::get_height_edit_layer_input);
	ClassDB::bind_method(D_METHOD("write_height_edit_layer_surface", "id", "absolute_surface"), &CrimsonTerrain::write_height_edit_layer_surface);
	ClassDB::bind_method(D_METHOD("get_landscape_spline_height_layer"), &CrimsonTerrain::get_landscape_spline_height_layer);
	ClassDB::bind_method(D_METHOD("write_height_edit_layer_alpha_blocks", "id", "blocks"), &CrimsonTerrain::write_height_edit_layer_alpha_blocks);
	ADD_SIGNAL(MethodInfo("landscape_spline_height_layer_changed"));
}

bool CrimsonTerrain::_can_change_height_edit_layers() const {
	return Engine::get_singleton()->is_editor_hint() && _has_height_data() && !height_stroke_active && !terrain_save_in_progress;
}

#ifdef TOOLS_ENABLED
Error CrimsonTerrain::_build_height_layer_grid_state(Vector2i p_size, Vector2i p_offset, bool p_resample, bool p_taper, Dictionary &r_state, Rect2i p_source_bounds, const CrimsonTerrainRegionSource *p_retile_source) const {
	r_state = Dictionary();
	if (!height_edit_layers.is_enabled()) {
		return OK;
	}
	using namespace CrimsonTerrainRaster;
	const Vector2i source_size(_sample_width(), _sample_depth());
	const Rect2i source = p_source_bounds.has_area() ? p_source_bounds : Rect2i(Vector2i(), source_size);
	const Vector2i edge = source.size - Vector2i(1, 1);
	const Vector2 scale(real_t(edge.x) / MAX(p_size.x - 1, 1), real_t(edge.y) / MAX(p_size.y - 1, 1));
	CrimsonTerrainHeightLayers candidate = height_edit_layers;
	const Error remap_error = candidate.remap(p_size, [&](const PackedFloat32Array &p_source) {
		PackedFloat32Array values;
		PackedFloat32Array layer_heights = p_source;
		if (p_retile_source && p_retile_source->fill_missing_heights(p_source, source_size, layer_heights) != OK) {
			return PackedFloat32Array();
		}
		if (transform(Samples{ source_size, layer_heights }, p_size, p_resample ? RESAMPLE_PACKED_HEIGHT : EXPAND, p_offset, 0.0f, PackedFloat32Array(), values, source) != OK) {
			return PackedFloat32Array();
		}
		if (p_taper) {
			float *output = values.ptrw();
			for (int y = 0; y < p_size.y; ++y) {
				for (int x = 0; x < p_size.x; ++x) {
					const Vector2i at = Vector2i(x, y) - p_offset;
					const Vector2i outside = (at - at.clamp(Vector2i(), edge)).abs();
					const int distance = MAX(outside.x, outside.y);
					if (distance > 0) {
						const real_t ratio = 1.0 - real_t(MIN(distance, height_segments_per_cell)) / height_segments_per_cell;
						output[y * p_size.x + x] *= ratio * ratio * (3.0 - 2.0 * ratio);
					}
				}
			}
		}
		return values;
	}, [&](Vector2i p_at) {
		if (p_resample) {
			return source.position + Vector2i((Vector2(p_at) * scale).round()).clamp(Vector2i(), edge);
		}
		const Vector2i sample = source.position + (p_taper ? p_at - p_offset : (p_at - p_offset).clamp(Vector2i(), edge));
		return p_retile_source && !p_retile_source->is_source_sample(sample, height_segments_per_cell) ? Vector2i(-1, -1) : sample;
	});
	if (remap_error != OK) {
		return remap_error;
	}
	r_state = candidate.serialize();
	r_state[SNAME("combined")] = height_edit_layers_combined;
	return OK;
}

Error CrimsonTerrain::build_landscape_resample_layers(int p_segments, Dictionary &r_state) const {
	ERR_FAIL_COND_V(!is_supported_height_resolution(p_segments), ERR_INVALID_PARAMETER);
	return _build_height_layer_grid_state(cell_count * p_segments + Vector2i(1, 1), Vector2i(), true, false, r_state);
}
#endif

bool CrimsonTerrain::enable_height_edit_layers() {
	if (height_edit_layers.is_enabled()) {
		return true;
	}
	if (!_can_change_height_edit_layers()) {
		return false;
	}
	if (!height_edit_layers.initialize(Vector2i(_sample_width(), _sample_depth()), heights)) {
		return false;
	}
	_initialize_paint_edit_layers();
	if (!visibility_base_vertices.is_empty()) {
		visibility_edit_vertices[height_edit_layers.get_selected_layer()] = visibility_base_vertices;
		visibility_base_vertices = Dictionary();
	}
	height_edit_layers_dirty = true;
	emit_signal(SNAME("terrain_edited"));
	return true;
}

Dictionary CrimsonTerrain::get_height_edit_layer_state() const {
	Dictionary state = height_edit_layers.serialize();
	if (!state.is_empty()) {
		state[SNAME("combined")] = height_edit_layers_combined;
		state[SNAME("paint_edit_layers")] = _get_paint_edit_layer_state();
		state[SNAME("visibility_edit_layers")] = get_visibility_edit_layer_state();
	}
	return state;
}

bool CrimsonTerrain::set_height_edit_layer_state(const Dictionary &p_state) {
	if (!_can_change_height_edit_layers()) {
		return false;
	}
	const int64_t previous_spline_layer = get_landscape_spline_height_layer();
	if (p_state.is_empty()) {
		if (!height_edit_layers.is_enabled()) {
			return true;
		}
		visibility_base_vertices = _compose_visibility_vertices();
		visibility_edit_vertices.clear();
		visibility_script_deltas.clear();
		_set_paint_edit_layer_state(Dictionary());
		height_edit_layers = CrimsonTerrainHeightLayers();
		height_edit_layers_combined = true;
		height_edit_layers_dirty = true;
		emit_signal(SNAME("terrain_edited"));
		if (previous_spline_layer != 0) {
			emit_signal(SNAME("landscape_spline_height_layer_changed"));
		}
		return true;
	}
	if (!height_edit_layers.deserialize(p_state, Vector2i(_sample_width(), _sample_depth()))) {
		return false;
	}
	height_edit_layers_combined = p_state.get(SNAME("combined"), true);
	if (p_state.has(SNAME("paint_edit_layers"))) {
		ERR_FAIL_COND_V(!_set_paint_edit_layer_state(p_state[SNAME("paint_edit_layers")]), false);
	}
	if (p_state.has(SNAME("visibility_edit_layers"))) {
		_deserialize_visibility_edit_layer_state(p_state[SNAME("visibility_edit_layers")]);
	}
	_initialize_paint_edit_layers();
	_refresh_paint_edit_layers();
	_refresh_height_edit_layers();
	if (previous_spline_layer != get_landscape_spline_height_layer()) {
		emit_signal(SNAME("landscape_spline_height_layer_changed"));
	}
	return true;
}

int64_t CrimsonTerrain::add_height_edit_layer(const String &p_name, int p_blend_mode) {
	if (p_blend_mode < CrimsonTerrainHeightLayers::ADDITIVE || p_blend_mode > CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND ||
			!_can_change_height_edit_layers() || !enable_height_edit_layers()) {
		return 0;
	}
	const int64_t id = height_edit_layers.add_layer(p_name, CrimsonTerrainHeightLayers::BlendMode(p_blend_mode));
	if (id > 0) {
		height_edit_layers.select_layer(id);
		height_edit_layers_dirty = true;
		emit_signal(SNAME("terrain_edited"));
		if (p_blend_mode == CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND) {
			emit_signal(SNAME("landscape_spline_height_layer_changed"));
		}
	}
	return id;
}

bool CrimsonTerrain::remove_height_edit_layer(int64_t p_id) {
	const bool spline_layer = get_landscape_spline_height_layer() == p_id;
	if (!_can_change_height_edit_layers() || !height_edit_layers.remove_layer(p_id)) {
		return false;
	}
	_remove_paint_edit_layer(p_id);
	visibility_edit_vertices.erase(p_id);
	visibility_script_deltas.erase(p_id);
	_refresh_paint_edit_layers();
	_refresh_height_edit_layers();
	if (spline_layer) {
		emit_signal(SNAME("landscape_spline_height_layer_changed"));
	}
	return true;
}

bool CrimsonTerrain::move_height_edit_layer(int64_t p_id, int p_destination) {
	if (!_can_change_height_edit_layers() || !height_edit_layers.move_layer(p_id, p_destination)) {
		return false;
	}
	_refresh_paint_edit_layers();
	_refresh_height_edit_layers();
	if (get_landscape_spline_height_layer() != 0) {
		emit_signal(SNAME("landscape_spline_height_layer_changed"));
	}
	return true;
}

bool CrimsonTerrain::select_height_edit_layer(int64_t p_id) {
	if (!_can_change_height_edit_layers() || !height_edit_layers.select_layer(p_id)) {
		return false;
	}
	height_edit_layers_dirty = true;
	emit_signal(SNAME("terrain_edited"));
	return true;
}

bool CrimsonTerrain::rename_height_edit_layer(int64_t p_id, const String &p_name) {
	if (!_can_change_height_edit_layers() || !height_edit_layers.set_layer_name(p_id, p_name)) {
		return false;
	}
	height_edit_layers_dirty = true;
	emit_signal(SNAME("terrain_edited"));
	return true;
}

bool CrimsonTerrain::set_height_edit_layer_alpha(int64_t p_id, float p_alpha) {
	if (!_can_change_height_edit_layers() || !height_edit_layers.set_layer_alpha(p_id, p_alpha)) {
		return false;
	}
	_refresh_height_edit_layers();
	return true;
}

bool CrimsonTerrain::set_height_edit_layer_visible(int64_t p_id, bool p_visible) {
	if (!_can_change_height_edit_layers() || !height_edit_layers.set_layer_visible(p_id, p_visible)) {
		return false;
	}
	_refresh_paint_edit_layers();
	_refresh_height_edit_layers();
	return true;
}

bool CrimsonTerrain::set_height_edit_layer_locked(int64_t p_id, bool p_locked) {
	if (!_can_change_height_edit_layers() || !height_edit_layers.set_layer_locked(p_id, p_locked)) {
		return false;
	}
	height_edit_layers_dirty = true;
	emit_signal(SNAME("terrain_edited"));
	return true;
}

void CrimsonTerrain::set_height_edit_layers_combined(bool p_enabled) {
	if (!_can_change_height_edit_layers() || p_enabled == height_edit_layers_combined) {
		return;
	}
	height_edit_layers_combined = p_enabled;
	if (height_edit_layers.is_enabled()) {
		height_edit_layers_dirty = true;
		emit_signal(SNAME("terrain_edited"));
	}
}

PackedFloat32Array CrimsonTerrain::get_height_edit_layer_input(int64_t p_id) const {
	return height_edit_layers.compose_below(Rect2i(0, 0, _sample_width(), _sample_depth()), p_id);
}

Error CrimsonTerrain::write_height_edit_layer_surface(int64_t p_id, const PackedFloat32Array &p_absolute_surface) {
	if (!_can_change_height_edit_layers()) {
		return ERR_BUSY;
	}
	bool changed = false;
	const Error error = height_edit_layers.write_alpha_surface(p_id, p_absolute_surface, changed);
	if (error == OK && changed) {
		_refresh_height_edit_layers();
#ifdef TOOLS_ENABLED
		_refresh_landscape_contribution_height(p_id);
#endif
	}
	return error;
}

Error CrimsonTerrain::write_height_edit_layer_alpha_blocks(int64_t p_id, const Dictionary &p_blocks) {
	if (!_can_change_height_edit_layers()) {
		return ERR_BUSY;
	}
	bool changed = false;
	const Error error = height_edit_layers.replace_legacy_alpha_blocks(p_id, p_blocks, changed);
	if (error == OK && changed) {
		_refresh_height_edit_layers();
#ifdef TOOLS_ENABLED
		_refresh_landscape_contribution_height(p_id);
#endif
	}
	return error;
}

int64_t CrimsonTerrain::_get_height_tool_layer() const {
	return height_stroke_active ? height_stroke_layer : height_edit_layers.get_selected_layer();
}

bool CrimsonTerrain::can_edit_active_height_edit_layer() const {
	return !height_edit_layers.is_enabled() || height_edit_layers.is_editable(_get_height_tool_layer());
}

Rect2i CrimsonTerrain::_height_layer_block_bounds(Vector2i p_block) const {
	static_assert(HEIGHT_UNDO_BLOCK == CrimsonTerrainHeightLayers::BLOCK_SIZE);
	const Vector2i size(_sample_width(), _sample_depth());
	if (p_block.x < 0 || p_block.y < 0 || p_block.x > (size.x - 1) / HEIGHT_UNDO_BLOCK || p_block.y > (size.y - 1) / HEIGHT_UNDO_BLOCK) {
		return Rect2i();
	}
	return Rect2i(p_block * HEIGHT_UNDO_BLOCK, Vector2i(HEIGHT_UNDO_BLOCK, HEIGHT_UNDO_BLOCK)).intersection(Rect2i(Vector2i(), size));
}

PackedFloat32Array CrimsonTerrain::_read_height_layer_tool_samples(const Rect2i &p_region, bool p_raw) const {
	const int64_t layer = _get_height_tool_layer();
	return p_raw || !_height_tool_uses_combined_layers() ? height_edit_layers.read_layer(layer, p_region) : height_edit_layers.compose(p_region, layer);
}

#ifdef TOOLS_ENABLED
PackedFloat32Array CrimsonTerrain::get_heightmap_import_samples() const {
	return height_edit_layers.is_enabled() ? _read_height_layer_tool_samples(Rect2i(0, 0, _sample_width(), _sample_depth()), true) : heights;
}

void CrimsonTerrain::import_height_edit_layer_samples(const PackedFloat32Array &p_samples, Dictionary &r_before, Dictionary &r_after) {
	if (!_can_change_height_edit_layers() || !can_edit_active_height_edit_layer() || !height_edit_layers.is_enabled()) {
		return;
	}
	// Imported maps already match the authored grid. This edit must leave its sampling unchanged.
	_start_height_stroke(false);
	_apply_height_layer_tool_samples(Rect2i(0, 0, _sample_width(), _sample_depth()), p_samples, true, false);
	end_height_stroke(r_before, r_after);
}
#endif

bool CrimsonTerrain::_replace_composed_height_region(const Rect2i &p_region, const PackedFloat32Array &p_values, uint8_t *r_changed_cells) {
	if (!p_region.has_area() || p_values.size() != p_region.get_area()) {
		return false;
	}
	const int stride = _sample_width();
	const float *source = p_values.ptr();
	float *out = heights.ptrw();
	bool changed = false;
	for (int y = 0; y < p_region.size.y; ++y) {
		float *row = out + (p_region.position.y + y) * stride + p_region.position.x;
		for (int x = 0; x < p_region.size.x; ++x) {
			const float value = *source++;
			if (row[x] != value) {
				row[x] = value;
				if (r_changed_cells) {
					_mark_height_sample_cells(p_region.position + Vector2i(x, y), r_changed_cells);
				}
				changed = true;
			}
		}
	}
	return changed;
}

void CrimsonTerrain::_refresh_height_edit_layers() {
	_refresh_visibility_edit_layers();
	const Rect2i bounds(0, 0, _sample_width(), _sample_depth());
	height_edit_layers_dirty = true;
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	_replace_composed_height_region(bounds, height_edit_layers.compose(bounds), changed_cells);
	_update_changed_height_cells(changed_cells);
}

void CrimsonTerrain::_apply_height_layer_tool_samples(const Rect2i &p_region, const Vector<float> &p_samples, bool p_raw, bool p_apply_region_mask) {
	if (!can_edit_active_height_edit_layer() || p_samples.size() != p_region.get_area()) {
		return;
	}
	PackedFloat32Array source = _read_height_layer_tool_samples(p_region, p_raw);
	if (source.size() != p_samples.size()) {
		return;
	}
	float *out = source.ptrw();
	bool changed = false;
	for (int y = 0; y < p_region.size.y; ++y) {
		for (int x = 0; x < p_region.size.x; ++x) {
			const int i = y * p_region.size.x + x;
			const float value = p_samples[i];
			const Vector2i sample = p_region.position + Vector2i(x, y);
			if (Math::is_finite(value) && value != out[i] &&
					(p_apply_region_mask ? _is_height_sculpt_sample_allowed(sample) : _has_component_at_sample(sample))) {
				out[i] = value;
				changed = true;
			}
		}
	}
	if (!changed) {
		return;
	}
	_capture_height_patch(p_region, true);
	if (!height_edit_layers.write_layer(_get_height_tool_layer(), p_region, source, !p_raw && _height_tool_uses_combined_layers())) {
		return;
	}
	height_edit_layers_dirty = true;
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	_replace_composed_height_region(p_region, height_edit_layers.compose(p_region), changed_cells);
	_update_changed_height_cells(changed_cells);
#ifdef TOOLS_ENABLED
	_refresh_landscape_contribution_height(_get_height_tool_layer(), p_region);
#endif
}

void CrimsonTerrain::_commit_legacy_height_layer_writes() {
	if (pending_composite_before.is_empty()) {
		return;
	}
	const Dictionary before = pending_composite_before;
	pending_composite_before = Dictionary();
	const int64_t layer = _get_height_tool_layer();
#ifdef TOOLS_ENABLED
	Rect2i changed_region;
#endif
	for (const KeyValue<Variant, Variant> &entry : before) {
		const Vector2i key = entry.key;
		const Rect2i bounds = _height_layer_block_bounds(key);
		const PackedFloat32Array original = entry.value;
		const PackedFloat32Array desired = _get_height_patch_block(key);
		if (can_edit_active_height_edit_layer() && desired != original) {
			PackedFloat32Array through_active = height_edit_layers.compose(bounds, layer);
			if (through_active.size() == desired.size()) {
				float *data = through_active.ptrw();
				for (int i = 0; i < desired.size(); ++i) {
					data[i] += desired[i] - original[i];
				}
				const bool layer_changed = height_edit_layers.write_layer(layer, bounds, through_active, true);
				height_edit_layers_dirty |= layer_changed;
#ifdef TOOLS_ENABLED
				if (layer_changed) {
					changed_region = changed_region.has_area() ? changed_region.merge(bounds) : bounds;
				}
#endif
			}
		}
		_replace_composed_height_region(bounds, height_edit_layers.compose(bounds), nullptr);
	}
#ifdef TOOLS_ENABLED
	if (changed_region.has_area()) {
		_refresh_landscape_contribution_height(layer, changed_region);
	}
#endif
}

void CrimsonTerrain::_apply_height_edit_layer_patch(const Dictionary &p_patch) {
	const int64_t layer = p_patch.get(SNAME("height_edit_layer"), int64_t(0));
	if (height_stroke_active || terrain_save_in_progress || !height_edit_layers.has_layer(layer) ||
			int(p_patch.get(SNAME("height_segments_per_cell"), 0)) != height_segments_per_cell) {
		return;
	}
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
#ifdef TOOLS_ENABLED
	Rect2i changed_region;
#endif
	for (const KeyValue<Variant, Variant> &entry : p_patch) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_FLOAT32_ARRAY) {
			continue;
		}
		const Vector2i key = entry.key;
		const Rect2i bounds = _height_layer_block_bounds(key);
		if (height_edit_layers.restore_layer_block(layer, key, entry.value)) {
			_replace_composed_height_region(bounds, height_edit_layers.compose(bounds), changed_cells);
			changed = true;
#ifdef TOOLS_ENABLED
			changed_region = changed_region.has_area() ? changed_region.merge(bounds) : bounds;
#endif
		}
	}
	if (changed) {
		height_edit_layers_dirty = true;
		_update_changed_height_cells(changed_cells);
#ifdef TOOLS_ENABLED
		_refresh_landscape_contribution_height(layer, changed_region);
#endif
	}
}
