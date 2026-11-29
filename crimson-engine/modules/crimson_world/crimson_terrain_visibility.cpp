#include "crimson_terrain.h"

#include "crimson_terrain_visibility.h"

#include "core/io/image.h"
#include "core/object/class_db.h"

namespace {
using namespace CrimsonTerrainVisibility;
static_assert(CrimsonTerrain::SEGMENTS_PER_CELL == SEGMENTS);

int quad_index(Vector2i p_quad) {
	return p_quad.y * SEGMENTS + p_quad.x;
}

bool has_hidden_bits(const PackedByteArray &p_mask) {
	for (const uint8_t byte : p_mask) {
		if (byte != 0) {
			return true;
		}
	}
	return false;
}
} // namespace

bool CrimsonTerrainVisibility::is_region_hidden(const PackedByteArray &p_mask, const Rect2i &p_local_quads) {
	if (p_mask.size() != MASK_BYTES || !p_local_quads.has_area()) {
		return false;
	}
	const uint8_t *mask = p_mask.ptr();
	const Vector2i end = p_local_quads.get_end();
	for (int z = p_local_quads.position.y; z < end.y; ++z) {
		for (int x = p_local_quads.position.x; x < end.x; ++x) {
			const int sample = quad_index(Vector2i(x, z));
			if (!(mask[sample >> 3] & (1U << (sample & 7)))) {
				return false;
			}
		}
	}
	return true;
}

void CrimsonTerrain::_bind_height_visibility_methods() {
	ClassDB::bind_method(D_METHOD("apply_height_visibility_brush", "global_hit", "radius", "hide"), &CrimsonTerrain::apply_height_visibility_brush);
	ClassDB::bind_method(D_METHOD("get_height_visibility"), &CrimsonTerrain::get_height_visibility);
	ClassDB::bind_method(D_METHOD("set_height_visibility", "masks"), &CrimsonTerrain::set_height_visibility);
	ClassDB::bind_method(D_METHOD("is_height_quad_hidden", "quad"), &CrimsonTerrain::is_height_quad_hidden);
	ClassDB::bind_method(D_METHOD("get_visibility_edit_layer_state"), &CrimsonTerrain::get_visibility_edit_layer_state);
	ClassDB::bind_method(D_METHOD("set_visibility_edit_layer_state", "state"), &CrimsonTerrain::set_visibility_edit_layer_state);
	ClassDB::bind_method(D_METHOD("get_visibility_edit_layer_input", "id"), &CrimsonTerrain::get_visibility_edit_layer_input);
	ClassDB::bind_method(D_METHOD("write_visibility_edit_layer_surface", "id", "surface"), &CrimsonTerrain::write_visibility_edit_layer_surface);
}

Dictionary CrimsonTerrain::_sanitize_height_visibility(const Dictionary &p_masks) const {
	Dictionary result;
	for (const KeyValue<Variant, Variant> &entry : p_masks) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_BYTE_ARRAY || !_is_valid_cell(Vector2i(entry.key))) {
			continue;
		}
		const PackedByteArray mask = entry.value;
		if (mask.size() == MASK_BYTES && has_hidden_bits(mask)) {
			result[entry.key] = mask;
		}
	}
	return result;
}

void CrimsonTerrain::_load_height_visibility(const Ref<Image> &p_heightfield) {
	height_visibility = _sanitize_height_visibility(p_heightfield->get_meta(SNAME("terrain_height_visibility"), Dictionary()));
	const Dictionary height_layers = p_heightfield->get_meta(SNAME("terrain_height_edit_layers"), Dictionary());
	_deserialize_visibility_edit_layer_state(p_heightfield->get_meta(SNAME("terrain_visibility_edit_layer_state"), height_layers.get(SNAME("visibility_edit_layers"), Dictionary())));
	if (int(p_heightfield->get_meta(SNAME("terrain_visibility_version"), 0)) == VERTEX_FORMAT_VERSION) {
		visibility_composed_vertices = sanitize_vertices(p_heightfield->get_meta(SNAME("terrain_visibility_vertices"), Dictionary()), Vector2i(_sample_width(), _sample_depth()));
	} else {
		visibility_composed_vertices.clear();
	}
}

void CrimsonTerrain::_write_height_visibility(const Ref<Image> &p_heightfield) const {
	if (!height_visibility.is_empty()) {
		const Dictionary valid = _sanitize_height_visibility(height_visibility);
		if (!valid.is_empty()) {
			p_heightfield->set_meta(SNAME("terrain_height_visibility"), valid);
		}
	}
	const bool is_detailed = p_heightfield->get_width() == _sample_width() && p_heightfield->get_height() == _sample_depth();
	const Dictionary state = is_detailed && !height_edit_layers.is_enabled() ? get_visibility_edit_layer_state() : Dictionary();
	if (!state.is_empty() || !visibility_composed_vertices.is_empty()) {
		p_heightfield->set_meta(SNAME("terrain_visibility_version"), VERTEX_FORMAT_VERSION);
		p_heightfield->set_meta(SNAME("terrain_visibility_vertices"), visibility_composed_vertices);
		if (!state.is_empty()) {
			p_heightfield->set_meta(SNAME("terrain_visibility_edit_layer_state"), state);
		}
	}
}

Dictionary CrimsonTerrain::get_height_visibility() const {
	return height_visibility.duplicate(true);
}

void CrimsonTerrain::set_height_visibility(const Dictionary &p_masks) {
	Dictionary incoming = _sanitize_height_visibility(p_masks);
	if (incoming == height_visibility) {
		return;
	}
	const bool previously_intact = height_visibility.is_empty();
	uint8_t changed[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	for (const KeyValue<Variant, Variant> &entry : height_visibility) {
		const Vector2i cell = entry.key;
		if (_is_valid_cell(cell) && incoming.get(entry.key, Variant()) != entry.value) {
			changed[cell.y * cell_count.x + cell.x] = 1;
		}
	}
	for (const KeyValue<Variant, Variant> &entry : incoming) {
		const Vector2i cell = entry.key;
		if (!height_visibility.has(entry.key)) {
			changed[cell.y * cell_count.x + cell.x] = 1;
		}
	}
	height_visibility = incoming;
	_update_changed_height_cells(changed);
	if (previously_intact != height_visibility.is_empty()) {
		_refresh_visual_lod_visibility();
	}
}

void CrimsonTerrain::set_runtime_height_visibility(const Dictionary &p_masks) {
	const Dictionary incoming = _sanitize_height_visibility(p_masks);
	if (incoming == height_visibility) {
		return;
	}
	height_visibility = incoming;
	for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
		_queue_foliage_chunk(entry.key);
	}
}

void CrimsonTerrain::set_runtime_visibility_vertices(const Dictionary &p_vertices, int p_segments) {
	// Streaming does not load the full heightfield into the terrain node. The
	// baked distant resource is authoritative for the native sample pitch.
	if (!_has_height_data() && is_supported_height_resolution(p_segments)) {
		height_segments_per_cell = p_segments;
	}
	const Dictionary incoming = sanitize_vertices(p_vertices, Vector2i(_sample_width(), _sample_depth()));
	if (incoming == visibility_composed_vertices) {
		return;
	}
	visibility_composed_vertices = incoming;
	for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
		_queue_foliage_chunk(entry.key);
	}
}

bool CrimsonTerrain::has_height_visibility_at_cell(Vector2i p_cell) const {
	if (height_visibility.has(p_cell)) {
		return true;
	}
	if (visibility_composed_vertices.is_empty()) {
		return false;
	}
	const Vector2i first = p_cell * height_segments_per_cell / VERTEX_BLOCK_SIZE;
	const Vector2i last = (p_cell + Vector2i(1, 1)) * height_segments_per_cell / VERTEX_BLOCK_SIZE;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			if (visibility_composed_vertices.has(Vector2i(x, z))) {
				return true;
			}
		}
	}
	return false;
}

bool CrimsonTerrain::configure_height_visibility_material(const Ref<ShaderMaterial> &p_material, const Rect2i &p_cells) const {
	return configure_material(p_material, visibility_composed_vertices, p_cells, height_segments_per_cell, cell_size);
}

bool CrimsonTerrain::is_height_quad_hidden(Vector2i p_quad) const {
	if ((!has_any_height_visibility() && inactive_terrain_components.is_empty()) || p_quad.x < 0 || p_quad.y < 0 ||
			!Rect2i(Vector2i(), cell_count * height_segments_per_cell).has_point(p_quad)) {
		return false;
	}
	const Vector2i cell = p_quad / height_segments_per_cell;
	if (inactive_terrain_components.has(cell) || sample_vertex(visibility_composed_vertices, p_quad) > HOLE_THRESHOLD) {
		return true;
	}
	return _is_legacy_height_quad_hidden(p_quad);
}

bool CrimsonTerrain::_is_legacy_height_quad_hidden(Vector2i p_quad) const {
	const Vector2i cell = p_quad / height_segments_per_cell;
	const Variant *entry = height_visibility.getptr(cell);
	if (!entry) {
		return false;
	}
	const PackedByteArray mask = *entry;
	const Vector2i local = (p_quad - cell * height_segments_per_cell) * SEGMENTS / height_segments_per_cell;
	const int bit = quad_index(local);
	return (mask.ptr()[bit >> 3] & (1U << (bit & 7))) != 0;
}

bool CrimsonTerrain::is_height_visibility_region_hidden(const Rect2i &p_quads, bool p_collision) const {
	if ((!has_any_height_visibility() && inactive_terrain_components.is_empty()) || !p_quads.has_area() || !Rect2i(Vector2i(), cell_count * height_segments_per_cell).encloses(p_quads)) {
		return false;
	}
	if (p_collision && !visibility_composed_vertices.is_empty()) {
		for (int z = p_quads.position.y; z < p_quads.get_end().y; ++z) {
			for (int x = p_quads.position.x; x < p_quads.get_end().x; ++x) {
				if (!is_height_quad_hidden(Vector2i(x, z))) {
					return false;
				}
			}
		}
		return true;
	}
	const Vector2i last_quad = p_quads.get_end() - Vector2i(1, 1);
	const Vector2i first_cell = p_quads.position / height_segments_per_cell;
	const Vector2i last_cell = last_quad / height_segments_per_cell;
	for (int z = first_cell.y; z <= last_cell.y; ++z) {
		for (int x = first_cell.x; x <= last_cell.x; ++x) {
			const Vector2i cell(x, z);
			if (inactive_terrain_components.has(cell)) {
				continue;
			}
			const Variant *entry = height_visibility.getptr(cell);
			if (!entry) {
				return false;
			}
			const Vector2i origin = cell * height_segments_per_cell;
			const Vector2i first = (p_quads.position - origin).max(Vector2i()) * SEGMENTS / height_segments_per_cell;
			const Vector2i limit(height_segments_per_cell - 1, height_segments_per_cell - 1);
			const Vector2i last = (last_quad - origin).min(limit) * SEGMENTS / height_segments_per_cell;
			if (!is_region_hidden(*entry, Rect2i(first, last - first + Vector2i(1, 1)))) {
				return false;
			}
		}
	}
	return true;
}

void CrimsonTerrain::apply_height_visibility_brush(Vector3 p_global_hit, real_t p_radius, bool p_hide) {
	Vector<Vector3> points;
	points.push_back(p_global_hit);
	_apply_height_visibility_disks(points, p_radius, p_hide, false, 0.0);
}

void CrimsonTerrain::apply_editor_visibility_tick(const Vector<Vector3> &p_points, real_t p_radius, bool p_hide, real_t p_falloff) {
	_apply_native_height_visibility(p_points, p_radius, p_hide, p_falloff);
}

void CrimsonTerrain::_apply_height_visibility_disks(const Vector<Vector3> &p_points, real_t p_radius, bool p_hide, bool p_editor, real_t p_falloff) {
	if (!_has_height_data() || p_points.is_empty() || !Math::is_finite(p_radius) || p_radius <= 0.0 || !Math::is_finite(p_falloff) ||
			(!p_hide && height_visibility.is_empty())) {
		return;
	}
	const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
	if (!world.is_finite() || world.basis.determinant() == 0.0) {
		return;
	}
	const Transform3D local_from_world = world.affine_inverse();
	const real_t step = real_t(cell_size) / SEGMENTS;
	real_t local_radius = p_radius;
	bool newest_only = false;
#ifdef TOOLS_ENABLED
	const real_t height_grid_scale = real_t(height_segments_per_cell) / SEGMENTS;
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	if (p_editor) {
		local_radius = _landscape_editor_local_radius(p_radius);
		newest_only = _landscape_editor_uses_single_stamp();
	}
#endif
	const real_t radius = local_radius / step;
	if (!Math::is_finite(radius) || radius <= 0.0) {
		return;
	}
	const Vector2 limit = Vector2(cell_count * SEGMENTS - Vector2i(1, 1));
	const Vector2 span(radius, radius);
	const real_t radius_squared = radius * radius;
	uint8_t changed[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	const bool previously_intact = height_visibility.is_empty();
	bool edited = false;
	const int stamp_count = newest_only ? 1 : (p_editor ? MIN(p_points.size(), 10) : p_points.size());
	for (int stamp = 0; stamp < stamp_count; ++stamp) {
		const int input = newest_only ? p_points.size() - 1 : (stamp_count > 1 ? stamp * (p_points.size() - 1) / (stamp_count - 1) : 0);
		const Vector3 hit = local_from_world.xform(p_points[input]);
		const Vector2 hit_in_grid = Vector2(hit.x, hit.z) / step;
		const Vector2 quad_center_offset(0.5, 0.5);
		const Vector2 center = hit_in_grid - quad_center_offset;
		if (!center.is_finite()) {
			continue;
		}
		const Vector2 nearest = center.round().clamp(Vector2(), limit);
		const bool single_quad = !p_editor && center.x >= -0.5 && center.y >= -0.5 && center.x <= limit.x + 0.5 && center.y <= limit.y + 0.5 &&
				center.distance_squared_to(nearest) >= radius_squared;
		const Vector2i begin(single_quad ? nearest : (center - span).ceil().clamp(Vector2(), limit));
		const Vector2i end(single_quad ? nearest : (center + span).floor().clamp(Vector2(), limit));
		const Vector2i first_cell = begin / SEGMENTS;
		const Vector2i last_cell = end / SEGMENTS;
		for (int cell_z = first_cell.y; cell_z <= last_cell.y; ++cell_z) {
			for (int cell_x = first_cell.x; cell_x <= last_cell.x; ++cell_x) {
				const Vector2i cell(cell_x, cell_z);
				PackedByteArray mask = height_visibility.get(cell, PackedByteArray());
				if (mask.is_empty()) {
					if (!p_hide) {
						continue;
					}
					ERR_CONTINUE(mask.resize_initialized(MASK_BYTES) != OK);
				}
				const Vector2i origin = cell * SEGMENTS;
				const Vector2i local_first = (begin - origin).max(Vector2i());
				const Vector2i local_last = (end - origin).min(Vector2i(SEGMENTS - 1, SEGMENTS - 1));
				const uint8_t *source = mask.ptr();
				uint8_t *destination = nullptr;
				for (int z = local_first.y; z <= local_last.y; ++z) {
					for (int x = local_first.x; x <= local_last.x; ++x) {
						const Vector2i quad = origin + Vector2i(x, z);
						const Vector2 sample = Vector2(quad) + quad_center_offset;
						bool covered = single_quad || center.distance_squared_to(Vector2(quad)) < radius_squared;
#ifdef TOOLS_ENABLED
						if (p_editor) {
							covered = _height_region_position_weight(sample * step) > 0.0 &&
									_landscape_editor_stamp_weight(sample * height_grid_scale, hit_in_grid * height_grid_scale,
											radius * height_grid_scale, falloff) > 0.0;
						}
#endif
						if (!covered || (!p_editor && !_is_height_sculpt_position_allowed(sample * step))) {
							continue;
						}
						const int index = quad_index(Vector2i(x, z));
						const int byte = index >> 3;
						const uint8_t bit = 1U << (index & 7);
						const uint8_t old = source[byte];
						const uint8_t next = p_hide ? (old | bit) : (old & ~bit);
						if (next != old) {
							if (!destination) {
								destination = mask.ptrw();
								source = destination;
							}
							destination[byte] = next;
						}
					}
				}
				if (destination) {
					if (p_hide || has_hidden_bits(mask)) {
						height_visibility[cell] = mask;
					} else {
						height_visibility.erase(cell);
					}
					changed[cell.y * cell_count.x + cell.x] = 1;
					edited = true;
				}
			}
		}
	}
	if (edited) {
		_update_changed_height_cells(changed);
		if (previously_intact != height_visibility.is_empty()) {
			_refresh_visual_lod_visibility();
		}
	}
}
