#include "crimson_terrain.h"

#include "crimson_terrain_mesh_geometry.h"
#include "crimson_foliage_attachment.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/io/resource_format_binary.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/math/random_pcg.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"

namespace {
constexpr int RECORD_SIZE = 3;
constexpr int MAX_STAMP_ATTEMPTS = 65536;
constexpr uint32_t MAX_PLACEMENT_SEED = 0xffffff;

Vector2 horizontal(const Vector3 &p_position) {
	return Vector2(p_position.x, p_position.z);
}

Vector2i grid_point(const Vector2 &p_point, real_t p_size) {
	return Vector2i(Math::floor(p_point.x / p_size), Math::floor(p_point.y / p_size));
}

void append_placement(PackedVector3Array &r_records, const Vector3 &p_point, const Vector3 &p_normal, uint32_t p_seed) {
	r_records.push_back(p_point);
	r_records.push_back(p_normal);
	r_records.push_back(Vector3(real_t(p_seed), 0, 0));
}

void collect_saved_transforms(const Dictionary &p_chunks, const Dictionary &p_transforms, Dictionary &r_saved) {
	for (const KeyValue<Variant, Variant> &chunk : p_chunks) {
		const Dictionary buckets = chunk.value;
		for (const KeyValue<Variant, Variant> &bucket : buckets) {
			const PackedVector3Array records = bucket.value;
			const Vector3 *data = records.ptr();
			for (int64_t i = 2; i < records.size(); i += RECORD_SIZE) {
				const int id = CrimsonFoliageRenderer::get_placement_transform_id(data[i]);
				if (const Variant *transform = id > 0 ? p_transforms.getptr(id) : nullptr) {
					r_saved[id] = *transform;
				}
			}
		}
	}
}
} // namespace

void Terrain::_bind_foliage_methods() {
	ClassDB::bind_method(D_METHOD("get_foliage_types"), &Terrain::get_foliage_types);
	ClassDB::bind_method(D_METHOD("set_foliage_types", "types"), &Terrain::set_foliage_types);
	ClassDB::bind_method(D_METHOD("get_foliage_instance_count", "type_index"), &Terrain::get_foliage_instance_count);
	ClassDB::bind_method(D_METHOD("begin_foliage_stroke"), &Terrain::begin_foliage_stroke);
	ClassDB::bind_method(D_METHOD("finish_foliage_stroke"), &Terrain::finish_foliage_stroke);
	ClassDB::bind_method(D_METHOD("apply_foliage_patch", "patch"), &Terrain::apply_foliage_patch);
	ClassDB::bind_method(D_METHOD("apply_foliage_brush", "global_hit", "radius", "strength", "falloff", "type_index", "mode", "seed"), &Terrain::apply_foliage_brush);
#ifdef TOOLS_ENABLED
	ClassDB::bind_method(D_METHOD("apply_foliage_editor_brush", "global_hit", "radius", "strength", "falloff", "type_index", "mode", "seed", "paint_density", "erase_density"), &Terrain::apply_foliage_editor_brush);
#endif
	ClassDB::bind_method(D_METHOD("sample_foliage_ground", "local_xz"), &Terrain::sample_foliage_ground);
	ClassDB::bind_method(D_METHOD("get_foliage_chunks"), &Terrain::get_foliage_chunks);
	ClassDB::bind_method(D_METHOD("get_foliage_mesh_receivers"), &Terrain::get_foliage_mesh_receivers);
	ClassDB::bind_method(D_METHOD("set_foliage_chunks", "chunks"), &Terrain::set_foliage_chunks);
	ClassDB::bind_method(D_METHOD("get_foliage_statistics"), &Terrain::get_foliage_statistics);
	ClassDB::bind_method(D_METHOD("save_foliage"), &Terrain::save_foliage);

	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "foliage_types", PROPERTY_HINT_ARRAY_TYPE, "FoliageType"), "set_foliage_types", "get_foliage_types");
	ADD_SIGNAL(MethodInfo("foliage_types_changed"));

	BIND_ENUM_CONSTANT(FOLIAGE_PAINT);
	BIND_ENUM_CONSTANT(FOLIAGE_ERASE);
	BIND_ENUM_CONSTANT(FOLIAGE_SINGLE);
	BIND_ENUM_CONSTANT(FOLIAGE_REAPPLY);
	BIND_ENUM_CONSTANT(FOLIAGE_FILL);
}

TypedArray<FoliageType> Terrain::get_foliage_types() const {
	return foliage_types.duplicate();
}

void Terrain::set_foliage_types(const TypedArray<FoliageType> &p_types) {
	// Placement buckets reference stable palette slots. Keep occupied slots on
	// removal/reordering attempts through the inspector or scripting.
	TypedArray<FoliageType> next = p_types.duplicate();
	for (int i = 0; i < foliage_types.size(); ++i) {
		const Ref<FoliageType> old_type = foliage_types[i];
		if (old_type.is_valid() && get_foliage_instance_count(i) > 0) {
			if (next.size() <= i) {
				next.resize(i + 1);
			}
			next[i] = old_type;
		}
	}
	for (int i = 0; i < foliage_types.size(); ++i) {
		const Ref<FoliageType> type = foliage_types[i];
		if (type.is_valid()) {
			type->disconnect_changed(callable_mp(this, &Terrain::_on_foliage_type_changed).bind(i));
		}
	}
	foliage_types = next;
	for (int i = 0; i < foliage_types.size(); ++i) {
		const Ref<FoliageType> type = foliage_types[i];
		if (type.is_valid()) {
			type->connect_changed(callable_mp(this, &Terrain::_on_foliage_type_changed).bind(i));
		}
	}
	emit_signal(SNAME("foliage_types_changed"));
}

int64_t Terrain::get_foliage_instance_count(int p_type_index) const {
	const int64_t *count = foliage_type_counts.getptr(p_type_index);
	return count ? *count : 0;
}

void Terrain::_on_foliage_type_changed(int p_index) {
	if (is_inside_tree() && get_foliage_instance_count(p_index) != 0) {
		for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
			const Dictionary buckets = entry.value;
			if (buckets.has(p_index)) {
				foliage_render_force_update.insert(entry.key);
				_queue_foliage_chunk(entry.key);
			}
		}
		for (const KeyValue<Variant, Variant> &entry : foliage_mesh_receivers) {
			const Dictionary chunks = entry.value;
			for (const KeyValue<Variant, Variant> &chunk : chunks) {
				if (Dictionary(chunk.value).has(p_index)) {
					_queue_foliage_mesh_receiver(entry.key, true);
					break;
				}
			}
		}
	}
}

bool Terrain::_sample_foliage_surface(const Vector2 &p_local_xz, Vector3 &r_position, Vector3 &r_normal) const {
	if (!_has_height_data() || !p_local_xz.is_finite() || p_local_xz.x < 0 || p_local_xz.y < 0 ||
			p_local_xz.x > real_t(cell_count.x) * cell_size || p_local_xz.y > real_t(cell_count.y) * cell_size) {
		return false;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector2 sample = p_local_xz / step;
	const int width = _sample_width();
	const int x = MIN(int(sample.x), width - 2);
	const int z = MIN(int(sample.y), _sample_depth() - 2);
	if (is_height_quad_hidden(Vector2i(x, z))) {
		return false;
	}
	const real_t u = MIN(sample.x - x, real_t(1));
	const real_t v = MIN(sample.y - z, real_t(1));
	const float *row = heights.ptr() + z * width + x;
	Vector2 first_slope;
	Vector2 second_slope;
	CrimsonTerrainMeshGeometry::quad_slopes(row, width, landscape_quad_diagonal, first_slope, second_slope);
	const bool first = landscape_quad_diagonal ? v <= u : u + v <= 1;
	const Vector2 slope = first ? first_slope : second_slope;
	const real_t y = first || landscape_quad_diagonal ? row[0] + slope.dot(Vector2(u, v)) : row[width + 1] + slope.dot(Vector2(u - 1, v - 1));
	if (!Math::is_finite(y)) {
		return false;
	}
	r_position = Vector3(p_local_xz.x, y, p_local_xz.y);
	r_normal = CrimsonTerrainMeshGeometry::normal_from_height_deltas(slope.x, slope.y, step);
	return r_normal.is_finite();
}

Dictionary Terrain::sample_foliage_ground(Vector2 p_local_xz) const {
	Vector3 position;
	Vector3 normal;
	if (!_sample_foliage_surface(p_local_xz, position, normal)) {
		return Dictionary();
	}
	Dictionary result;
	result["position"] = position;
	result["normal"] = normal;
	return result;
}

bool Terrain::_is_foliage_site_allowed(const FoliageType &p_type, const Vector3 &p_point, const Vector3 &p_normal, uint32_t p_seed) const {
	const Vector2 elevation = p_type.get_elevation_range();
	const Vector2 slope = p_type.get_slope_range();
	const real_t angle = Math::rad_to_deg(Math::acos(CLAMP(p_normal.y, real_t(-1), real_t(1))));
	if (p_point.y < MIN(elevation.x, elevation.y) || p_point.y > MAX(elevation.x, elevation.y) ||
			angle < MIN(slope.x, slope.y) || angle > MAX(slope.x, slope.y)) {
		return false;
	}
	const bool submerged = water_enabled && p_point.y < water_level;
	if ((p_type.get_water_placement() == FoliageType::WATER_ABOVE && submerged) ||
			(p_type.get_water_placement() == FoliageType::WATER_BELOW && !submerged)) {
		return false;
	}
	const Vector2 xz = horizontal(p_point);
	const int required = p_type.get_required_paint_layer();
	const int excluded = p_type.get_excluded_paint_layer();
	if ((required >= 0 && _sample_foliage_paint_layer(xz, required) < p_type.get_min_layer_weight()) ||
			(excluded >= 0 && _sample_foliage_paint_layer(xz, excluded) > p_type.get_max_excluded_layer_weight())) {
		return false;
	}
	const real_t drop = p_type.get_support_max_drop();
	if (drop > 0) {
		const Transform3D placed = p_type.make_transform(p_point, p_normal, p_seed);
		const Vector3 contact = placed.xform(p_type.get_contact_point());
		for (const Vector3 &support : p_type.get_support_points()) {
			const Vector3 foot = placed.xform(support);
			Vector3 floor;
			Vector3 normal;
			// Intentional offsets move the mesh without changing the support test.
			if (!_sample_foliage_surface(horizontal(foot), floor, normal) || p_point.y + (foot.y - contact.y) - floor.y > drop) {
				return false;
			}
		}
	}
	return true;
}

Vector2i Terrain::_foliage_chunk_at(const Vector2 &p_local_xz) const {
	return grid_point(p_local_xz, _foliage_chunk_size()).clamp(Vector2i(), cell_count * FOLIAGE_CHUNKS_PER_CELL - Vector2i(1, 1));
}

void Terrain::begin_foliage_stroke() {
	ERR_FAIL_COND(foliage_stroke_active);
	foliage_stroke_before.clear();
	foliage_stroke_active = true;
}

void Terrain::end_foliage_stroke(Dictionary &r_before, Dictionary &r_after) {
	r_before = foliage_stroke_before;
	r_after = Dictionary();
	for (const KeyValue<Variant, Variant> &entry : r_before) {
		if (entry.key.get_type() == Variant::NODE_PATH) {
			const Dictionary current = foliage_mesh_receivers.get(entry.key, Dictionary());
			Dictionary after_chunks;
			for (const KeyValue<Variant, Variant> &chunk : Dictionary(entry.value)) {
				after_chunks[chunk.key] = current.get(chunk.key, Dictionary());
			}
			r_after[entry.key] = after_chunks;
		} else {
			r_after[entry.key] = foliage_chunks.get(entry.key, Dictionary());
		}
	}
	foliage_stroke_before = Dictionary();
	foliage_stroke_active = false;
	_flush_foliage_chunks();
	if (!r_before.is_empty() && is_inside_tree()) {
		emit_signal(SNAME("terrain_edited"));
	}
}

Dictionary Terrain::finish_foliage_stroke() {
	Dictionary before;
	Dictionary after;
	end_foliage_stroke(before, after);
	Dictionary result;
	result["before"] = before;
	result["after"] = after;
	return result;
}

void Terrain::_update_foliage_count(const Dictionary &p_buckets, int p_direction) {
	for (const KeyValue<Variant, Variant> &entry : p_buckets) {
		const PackedVector3Array records = entry.value;
		const int type = entry.key;
		const int64_t next = get_foliage_instance_count(type) + p_direction * (records.size() / RECORD_SIZE);
		if (next == 0) {
			foliage_type_counts.erase(type);
		} else {
			foliage_type_counts[type] = next;
		}
	}
}

void Terrain::_replace_foliage_chunk(Vector2i p_chunk, const Dictionary &p_buckets) {
	const Dictionary old = foliage_chunks.get(p_chunk, Dictionary());
	if (foliage_stroke_active && !foliage_stroke_before.has(p_chunk)) {
		foliage_stroke_before[p_chunk] = old;
	}
	_update_foliage_count(old, -1);
	if (p_buckets.is_empty()) {
		foliage_chunks.erase(p_chunk);
	} else {
		foliage_chunks[p_chunk] = p_buckets;
		_update_foliage_count(p_buckets, 1);
	}
	foliage_dirty = true;
	_queue_foliage_chunk(p_chunk);
}

#ifdef TOOLS_ENABLED
void Terrain::clear_deleted_component_foliage(const TypedArray<Vector2i> &p_cells, Dictionary &r_before) {
	if (foliage_chunks.is_empty()) {
		return;
	}
	for (const Vector2i cell : p_cells) {
		const Vector2i first = cell * FOLIAGE_CHUNKS_PER_CELL;
		for (int z = 0; z < FOLIAGE_CHUNKS_PER_CELL; ++z) {
			for (int x = 0; x < FOLIAGE_CHUNKS_PER_CELL; ++x) {
				const Vector2i chunk = first + Vector2i(x, z);
				if (const Variant *placements = foliage_chunks.getptr(chunk)) {
					r_before[chunk] = *placements;
					_replace_foliage_chunk(chunk, Dictionary());
				}
			}
		}
	}
}
#endif

void Terrain::_queue_foliage_chunk(Vector2i p_chunk) {
	if (!is_inside_tree()) {
		return;
	}
	foliage_render_dirty.insert(p_chunk);
	_schedule_foliage_flush();
}

void Terrain::_schedule_foliage_flush() {
	if (!foliage_flush_queued) {
		foliage_flush_queued = true;
		callable_mp(this, &Terrain::_flush_foliage_chunks).call_deferred();
	}
}

void Terrain::_flush_foliage_chunks() {
	foliage_flush_queued = false;
	if (!is_inside_tree()) {
		return;
	}
	// A lazy mesh may emit Resource.changed the first time its geometry is read.
	// Drain a stable queue so callbacks can schedule another update safely.
	HashSet<Vector2i> dirty = std::move(foliage_render_dirty);
	HashSet<Vector2i> force_update = std::move(foliage_render_force_update);
	const bool runtime = !Engine::get_singleton()->is_editor_hint();
	const bool streamed = runtime && Object::cast_to<StreamingWorld>(get_parent());
	for (const Vector2i &chunk : dirty) {
		const Vector2i cell = chunk / FOLIAGE_CHUNKS_PER_CELL;
		const bool needs_loaded_level = streamed || (runtime && landscape_component_levels.has(cell));
		bool live = has_terrain_component(cell) && (!needs_loaded_level || foliage_live_cells.has(cell));
#ifdef TOOLS_ENABLED
		live = live && (runtime || !editor_hidden_level_cells.has(cell));
#endif
		const Dictionary placed = live ? Dictionary(foliage_chunks.get(chunk, Dictionary())) : Dictionary();
		Dictionary visible = placed;
		if (!placed.is_empty() && has_height_visibility_at_cell(cell)) {
			visible = placed.duplicate();
			const real_t step = real_t(cell_size) / height_segments_per_cell;
			const Vector2i limit = cell_count * height_segments_per_cell - Vector2i(1, 1);
			for (const KeyValue<Variant, Variant> &entry : placed) {
				const PackedVector3Array records = entry.value;
				PackedVector3Array kept;
				for (int64_t i = 0; i < records.size(); i += RECORD_SIZE) {
					const Vector2i quad = grid_point(horizontal(records[i]), step).clamp(Vector2i(), limit);
					if (!is_height_quad_hidden(quad)) {
						kept.push_back(records[i]);
						kept.push_back(records[i + 1]);
						kept.push_back(records[i + 2]);
					}
				}
				if (kept.size() != records.size()) {
					if (kept.is_empty()) {
						visible.erase(entry.key);
					} else {
						visible[entry.key] = kept;
					}
				}
			}
		}
		foliage_renderer.sync_chunk(*this, chunk, _foliage_chunk_size(), visible, foliage_types, foliage_instance_transforms, force_update.has(chunk));
	}
	_flush_foliage_mesh_receivers();
}

void Terrain::set_foliage_cell_live(Vector2i p_cell, bool p_live) {
	if (p_live) {
		foliage_live_cells.insert(p_cell);
	} else {
		foliage_live_cells.erase(p_cell);
	}
	for (int z = 0; z < FOLIAGE_CHUNKS_PER_CELL; ++z) {
		for (int x = 0; x < FOLIAGE_CHUNKS_PER_CELL; ++x) {
			const Vector2i chunk = p_cell * FOLIAGE_CHUNKS_PER_CELL + Vector2i(x, z);
			if (foliage_chunks.has(chunk)) {
				_queue_foliage_chunk(chunk);
			}
		}
	}
}

void Terrain::set_foliage_origin_offset(const Vector3 &p_offset) {
	foliage_renderer.set_origin_offset(*this, get_transform().basis.inverse().xform(p_offset));
}

Dictionary Terrain::get_foliage_chunks() const {
	return foliage_chunks.duplicate(true);
}

Dictionary Terrain::get_foliage_chunk(Vector2i p_chunk) const {
	return Dictionary(foliage_chunks.get(p_chunk, Dictionary())).duplicate();
}

void Terrain::set_foliage_chunks(const Dictionary &p_chunks) {
	for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
		_queue_foliage_chunk(entry.key);
		_update_foliage_count(entry.value, -1);
	}
	foliage_chunks.clear();
	foliage_dirty = true;
	apply_foliage_patch(p_chunks);
}

void Terrain::apply_foliage_patch(const Dictionary &p_patch) {
	// An authored placement still occupies the original three vectors. The
	// previously unused second component of the seed vector references this table.
	const Dictionary transforms = p_patch.get(SNAME("foliage_instance_transforms"), Dictionary());
	for (const KeyValue<Variant, Variant> &entry : transforms) {
		const int64_t id = entry.key;
		if (entry.key.get_type() != Variant::INT || id < 1 || id > CrimsonFoliageRenderer::MAX_PLACEMENT_TRANSFORM_ID) {
			continue;
		}
		if (entry.value.get_type() == Variant::NIL) {
			foliage_instance_transforms.erase(id);
		} else if (entry.value.get_type() == Variant::TRANSFORM3D) {
			const Transform3D transform = entry.value;
			if (transform.is_finite() && !Math::is_zero_approx(transform.basis.determinant())) {
				foliage_instance_transforms[id] = transform;
				next_foliage_transform_id = MAX(next_foliage_transform_id, int(id) + 1);
			}
		}
	}
	for (const KeyValue<Variant, Variant> &entry : p_patch) {
		if (entry.value.get_type() != Variant::DICTIONARY) {
			continue;
		}
		if (entry.key.get_type() == Variant::NODE_PATH) {
			_apply_foliage_mesh_patch(entry.key, entry.value);
			continue;
		}
		if (entry.key.get_type() != Variant::VECTOR2I) {
			continue;
		}
		const Vector2i chunk = entry.key;
		if (chunk.x < 0 || chunk.y < 0 || chunk.x >= MAX_CELLS_PER_AXIS * FOLIAGE_CHUNKS_PER_CELL || chunk.y >= MAX_CELLS_PER_AXIS * FOLIAGE_CHUNKS_PER_CELL) {
			continue;
		}
		_replace_foliage_chunk(chunk, _sanitize_foliage_buckets(entry.value));
	}
	if (is_inside_tree() && !p_patch.is_empty()) {
		emit_signal(SNAME("terrain_edited"));
	}
}

#ifdef TOOLS_ENABLED
int Terrain::allocate_foliage_transform_id() {
	ERR_FAIL_COND_V_MSG(next_foliage_transform_id > CrimsonFoliageRenderer::MAX_PLACEMENT_TRANSFORM_ID, 0, "The terrain has reached its foliage transform limit.");
	return next_foliage_transform_id++;
}
#endif

Dictionary Terrain::_sanitize_foliage_buckets(const Dictionary &p_buckets) {
	Dictionary buckets;
	for (const KeyValue<Variant, Variant> &bucket : p_buckets) {
		if (bucket.key.get_type() != Variant::INT || int64_t(bucket.key) < 0 || int64_t(bucket.key) >= INT32_MAX || bucket.value.get_type() != Variant::PACKED_VECTOR3_ARRAY) {
			continue;
		}
		const PackedVector3Array records = bucket.value;
		if (!records.is_empty() && records.size() % RECORD_SIZE == 0) {
			buckets[bucket.key] = records;
		}
	}
	return buckets;
}

void Terrain::_refresh_foliage_heights(Vector2i p_cell) {
	if (foliage_chunks.is_empty()) {
		return;
	}
	for (int z = 0; z < FOLIAGE_CHUNKS_PER_CELL; ++z) {
		for (int x = 0; x < FOLIAGE_CHUNKS_PER_CELL; ++x) {
			const Vector2i chunk = p_cell * FOLIAGE_CHUNKS_PER_CELL + Vector2i(x, z);
			const Dictionary previous = foliage_chunks.get(chunk, Dictionary());
			if (previous.is_empty()) {
				continue;
			}
			Dictionary next = previous.duplicate();
			bool changed = false;
			for (const KeyValue<Variant, Variant> &bucket : previous) {
				PackedVector3Array records = bucket.value;
				bool changed_bucket = false;
				for (int64_t i = 0; i < records.size(); i += RECORD_SIZE) {
					const int transform_id = CrimsonFoliageRenderer::get_placement_transform_id(records[i + 2]);
					if (transform_id && foliage_instance_transforms.has(transform_id)) {
						continue;
					}
					Vector3 point;
					Vector3 normal;
					if (_sample_foliage_surface(horizontal(records[i]), point, normal) && (point != records[i] || normal != records[i + 1])) {
						records.set(i, point);
						records.set(i + 1, normal);
						changed_bucket = true;
					}
				}
				if (changed_bucket) {
					next[bucket.key] = records;
					changed = true;
				}
			}
			if (changed) {
				_replace_foliage_chunk(chunk, next);
			} else {
				_queue_foliage_chunk(chunk);
			}
		}
	}
}

Dictionary Terrain::get_foliage_statistics() const {
	int64_t total = 0;
	for (const KeyValue<int, int64_t> &entry : foliage_type_counts) {
		total += entry.value;
	}
	Dictionary result;
	int render_instances = foliage_renderer.get_instance_count();
	int batches = foliage_renderer.get_batch_count();
	int chunks = foliage_renderer.get_chunk_count();
	int collision_instances = foliage_renderer.get_collision_instance_count();
	for (const KeyValue<NodePath, ObjectID> &entry : foliage_mesh_attachments) {
		if (const FoliageAttachment *attachment = _get_foliage_mesh_attachment(entry.key)) {
			render_instances += attachment->get_instance_count();
			batches += attachment->get_batch_count();
			chunks += attachment->get_chunk_count();
			collision_instances += attachment->get_collision_instance_count();
		}
	}
	result["instances"] = total;
	result["render_instances"] = render_instances;
	result["batches"] = batches;
	result["chunks"] = chunks;
	result["collision_instances"] = collision_instances;
	result["mesh_receivers"] = foliage_mesh_receivers.size();
	return result;
}

Error Terrain::_load_foliage() {
	if (storage_path.is_empty()) {
		return OK;
	}
	if (Engine::get_singleton()->is_editor_hint() && !has_terrain() && storage_path == DEFAULT_STORAGE_PATH &&
			!get_owner() && get_scene_file_path().is_empty() && get_scene_inherited_state().is_null()) {
		// A newly added terrain has not claimed the legacy default store.
		return OK;
	}
	const String path = storage_path.path_join("foliage.res");
	if (!foliage_dirty && foliage_chunks.is_empty() && foliage_mesh_receivers.is_empty() && ResourceLoader::exists(path)) {
		const Ref<Resource> placements = ResourceLoader::load(path, "Resource", ResourceFormatLoader::CACHE_MODE_IGNORE);
		const int version = placements.is_valid() ? int(placements->get_meta(SNAME("foliage_version"), 0)) : 0;
		ERR_FAIL_COND_V_MSG(version < 1 || version > 2, ERR_FILE_CORRUPT, vformat("Invalid foliage data at %s.", path));
		if (placements->has_meta(SNAME("foliage_instance_transforms"))) {
			Dictionary patch;
			patch[SNAME("foliage_instance_transforms")] = placements->get_meta(SNAME("foliage_instance_transforms"));
			apply_foliage_patch(patch);
		}
		apply_foliage_patch(placements->get_meta(SNAME("foliage_chunks"), Dictionary()));
		if (version == 2) {
			apply_foliage_patch(placements->get_meta(SNAME("foliage_mesh_receivers"), Dictionary()));
		}
		foliage_dirty = false;
	}
	return OK;
}

Error Terrain::_write_foliage(const String &p_path, ResourceUID::ID p_uid) const {
	Dictionary saved;
	for (const KeyValue<Variant, Variant> &entry : foliage_chunks) {
		if (_is_valid_cell(Vector2i(entry.key) / FOLIAGE_CHUNKS_PER_CELL)) {
			saved[entry.key] = entry.value;
		}
	}
	Ref<Resource> placements;
	placements.instantiate();
	placements->set_meta(SNAME("foliage_version"), 2);
	placements->set_meta(SNAME("foliage_chunks"), saved);
	const Dictionary mesh_receivers = _get_saved_foliage_mesh_receivers();
	placements->set_meta(SNAME("foliage_mesh_receivers"), mesh_receivers);
	if (!foliage_instance_transforms.is_empty()) {
		Dictionary transforms;
		collect_saved_transforms(saved, foliage_instance_transforms, transforms);
		for (const KeyValue<Variant, Variant> &receiver : mesh_receivers) {
			collect_saved_transforms(receiver.value, foliage_instance_transforms, transforms);
		}
		if (!transforms.is_empty()) {
			placements->set_meta(SNAME("foliage_instance_transforms"), transforms);
		}
	}
	ResourceFormatSaverBinaryInstance saver;
	return saver.save(p_path, placements, ResourceSaver::FLAG_COMPRESS, p_uid);
}

Error Terrain::save_foliage() {
	return _save_terrain(false, true);
}

int Terrain::FoliageBrushDensity::paint_target(real_t p_type_density, real_t p_area, RandomPCG &r_random) const {
	const real_t multiplier = Math::is_finite(paint) ? CLAMP(paint, real_t(0), real_t(1)) : 0;
	const double expected = MIN(double(INT32_MAX / 2), double(p_type_density) * p_area * multiplier / 100.0);
	return expected < 1.0 ? int(r_random.randf() < expected) : int(Math::round(expected));
}

int Terrain::FoliageBrushDensity::erase_count(real_t p_type_density, real_t p_area, int p_existing, real_t p_pressure) const {
	const real_t multiplier = Math::is_finite(erase) ? CLAMP(erase, real_t(0), real_t(1)) : 0;
	const double retained = MIN(double(p_existing), double(p_type_density) * p_area * multiplier / 100.0);
	return int(Math::round((p_existing - Math::round(retained)) * p_pressure));
}

int Terrain::FoliageBrushDensity::paint_count(int p_target, int p_sampled, int p_valid, int p_existing, real_t p_pressure) {
	if (p_sampled == 0) {
		return 0;
	}
	// A capped dab still estimates the allowed fraction of the full density target.
	const double accepted_target = double(p_target) * p_valid / p_sampled;
	return MIN(p_valid, int(Math::round(MAX(0.0, accepted_target - p_existing) * p_pressure)));
}

int Terrain::apply_foliage_brush(const Vector3 &p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed) {
	return _apply_foliage_brush(p_global_hit, p_radius, p_strength, p_falloff, p_type_index, p_mode, p_seed, {});
}

#ifdef TOOLS_ENABLED
int Terrain::apply_foliage_editor_brush(const Vector3 &p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed, real_t p_paint_density, real_t p_erase_density) {
	const FoliageBrushDensity density = { p_paint_density, p_erase_density };
	return _apply_foliage_brush(p_global_hit, p_radius, p_strength, p_falloff, p_type_index, p_mode, p_seed, {}, &density);
}
#endif

int Terrain::_apply_foliage_brush(const Vector3 &p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed,
		const std::function<real_t(const Vector2 &, const Vector3 &)> &p_patch_mask, const FoliageBrushDensity *p_density) {
	if (!_has_height_data() || p_type_index < 0 || p_type_index >= foliage_types.size() || p_mode < FOLIAGE_PAINT || p_mode > FOLIAGE_FILL ||
			!p_global_hit.is_finite() || !Math::is_finite(p_radius) || !Math::is_finite(p_strength) || !Math::is_finite(p_falloff) || p_radius <= 0 || p_strength <= 0) {
		return 0;
	}
	const Ref<FoliageType> type = foliage_types[p_type_index];
	if (type.is_null() || (p_mode != FOLIAGE_ERASE && type->get_visual_parts().is_empty())) {
		return 0;
	}
	const Transform3D world_from_terrain = is_inside_tree() ? get_global_transform() : get_transform();
	if (!world_from_terrain.is_finite() || world_from_terrain.basis.determinant() == 0) {
		return 0;
	}
	const Transform3D terrain_from_world = world_from_terrain.affine_inverse();
	const Vector3 local_hit = terrain_from_world.xform(p_global_hit);
	const Vector2 center = horizontal(local_hit);
	if (!terrain_from_world.is_finite() || !local_hit.is_finite()) {
		return 0;
	}
	const bool spherical_brush = p_density && p_mode != FOLIAGE_REAPPLY;
	const Vector2 local_extent = spherical_brush ? Vector2(terrain_from_world.basis.rows[0].length(), terrain_from_world.basis.rows[2].length()) : Vector2(1, 1);
	const real_t radius = MIN(p_radius, real_t(cell_size) * MAX(cell_count.x, cell_count.y) * 2 / MAX(local_extent.x, local_extent.y));
	const real_t radius_squared = radius * radius;
	const real_t strength = MIN(p_strength, real_t(1));
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	const bool single = p_mode == FOLIAGE_SINGLE;
	const bool adding = p_mode == FOLIAGE_PAINT || p_mode == FOLIAGE_FILL || single;
	const real_t spacing = adding && type->get_min_spacing() > 0 ? MAX(real_t(0.001), type->get_min_spacing()) : 0;
	const real_t reach = (single ? real_t(0) : radius) + spacing;
	const Vector2i first = _foliage_chunk_at(center - local_extent * reach);
	const Vector2i last = _foliage_chunk_at(center + local_extent * reach);
	const real_t area = Math::PI * radius_squared;
	RandomPCG random(p_seed);

	auto brush_distance_squared = [&](const Vector3 &p_point) {
		const Vector3 offset = p_point - local_hit;
		return spherical_brush ? world_from_terrain.basis.xform(offset).length_squared() : horizontal(offset).length_squared();
	};
	auto spacing_cell = [&](const Vector2 &p_point) {
		return grid_point(p_point / local_extent, spacing);
	};
	auto brush_can_edit_chunk = [&](Vector2i p_chunk) {
		if (!spherical_brush) {
			return true;
		}
		const Vector2i cell = p_chunk / FOLIAGE_CHUNKS_PER_CELL;
#ifdef TOOLS_ENABLED
		if (Engine::get_singleton()->is_editor_hint()) {
			return is_editor_terrain_component_loaded(cell);
		}
#endif
		return has_terrain_component(cell);
	};

	HashMap<Vector2i, Vector<Vector3>> neighbors;
	struct EraseCandidate {
		Vector2i chunk;
		int64_t offset = 0;
	};
	Vector<EraseCandidate> erase_candidates;
	int existing = 0;
	int changed = 0;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i chunk(x, z);
			if (!brush_can_edit_chunk(chunk)) {
				continue;
			}
			const Dictionary buckets = foliage_chunks.get(chunk, Dictionary());
			const PackedVector3Array records = buckets.get(p_type_index, PackedVector3Array());
			if (records.is_empty()) {
				continue;
			}
			PackedVector3Array reapplied;
			bool reapply_changed = false;
			for (int64_t i = 0; i < records.size(); i += RECORD_SIZE) {
				const Vector2 xz = horizontal(records[i]);
				const real_t distance_squared = brush_distance_squared(records[i]);
				if (adding && spacing > 0) {
					neighbors[spacing_cell(xz)].push_back(records[i]);
				}
				if (distance_squared <= radius_squared && (!p_patch_mask || p_patch_mask(xz, records[i + 1]) > 0.0)) {
					++existing;
				}
				if (p_mode != FOLIAGE_ERASE && p_mode != FOLIAGE_REAPPLY) {
					continue;
				}
				const bool in_brush = distance_squared <= radius_squared;
				const real_t weight = in_brush ? (spherical_brush && falloff == 0 ? 1 : _height_brush_falloff(Math::sqrt(distance_squared) / radius, falloff)) : 0;
				if (p_mode == FOLIAGE_ERASE) {
					if ((p_density && weight == 1) || (weight > 0 && random.randf() < weight)) {
						erase_candidates.push_back({ chunk, i });
					}
					continue;
				}
				Vector3 point = records[i];
				Vector3 normal = records[i + 1];
				const uint32_t seed = uint32_t(records[i + 2].x);
				if (weight > 0 && random.randf() < strength * weight) {
					if (!_sample_foliage_surface(xz, point, normal) || !_is_foliage_site_allowed(*type.ptr(), point, normal, seed)) {
						reapply_changed = true;
						++changed;
						continue;
					}
					if (point != records[i] || normal != records[i + 1]) {
						reapply_changed = true;
						++changed;
					}
				}
				append_placement(reapplied, point, normal, seed);
			}
			if (reapply_changed) {
				Dictionary next = buckets.duplicate();
				if (reapplied.is_empty()) {
					next.erase(p_type_index);
				} else {
					next[p_type_index] = reapplied;
				}
				_replace_foliage_chunk(chunk, next);
			}
		}
	}

	if (p_mode == FOLIAGE_ERASE) {
		int removal_goal = 0;
		if (p_density) {
			removal_goal = p_density->erase_count(type->get_density(), area, existing, strength);
		} else {
			const int target = int(MIN(real_t(existing), type->get_erase_density() * area / 100));
			const real_t amount = (existing - target) * strength;
			removal_goal = int(Math::floor(amount)) + int(random.randf() < amount - Math::floor(amount));
		}
		const int count = MIN(erase_candidates.size(), removal_goal);
		HashMap<Vector2i, HashSet<int64_t>> removals;
		EraseCandidate *candidates = erase_candidates.ptrw();
		for (int i = 0; i < count; ++i) {
			const int other = i + random.rand(uint32_t(erase_candidates.size() - i));
			SWAP(candidates[i], candidates[other]);
			removals[candidates[i].chunk].insert(candidates[i].offset);
		}
		for (const KeyValue<Vector2i, HashSet<int64_t>> &entry : removals) {
			const Dictionary previous = foliage_chunks[entry.key];
			const PackedVector3Array records = previous[p_type_index];
			PackedVector3Array kept;
			kept.resize(records.size() - entry.value.size() * RECORD_SIZE);
			Vector3 *destination = kept.ptrw();
			for (int64_t i = 0; i < records.size(); i += RECORD_SIZE) {
				if (!entry.value.has(i)) {
					*destination++ = records[i];
					*destination++ = records[i + 1];
					*destination++ = records[i + 2];
				}
			}
			Dictionary next = previous.duplicate();
			if (kept.is_empty()) {
				next.erase(p_type_index);
			} else {
				next[p_type_index] = kept;
			}
			_replace_foliage_chunk(entry.key, next);
		}
		changed = count;
	}

	if (adding) {
		const bool density_paint = p_density && !single;
		const real_t expected = MIN(real_t(INT32_MAX / 2), type->get_density() * area * strength / 100);
		const int target = density_paint ? p_density->paint_target(type->get_density(), area, random) : int(Math::floor(expected)) + int(random.randf() < expected - Math::floor(expected));
		const int goal = single ? int(!p_density || strength >= 0.5) : CLAMP(target - existing, 0, MAX_STAMP_ATTEMPTS);
		const int attempts = goal == 0 ? 0 : (single ? 1 : MIN(MAX_STAMP_ATTEMPTS, density_paint ? target : goal * 5 + 8));
		const int candidate_limit = density_paint ? attempts : goal;
		Vector2 local_tangent;
		Vector2 local_bitangent;
		if (density_paint && attempts > 0) {
			Vector3 point;
			Vector3 normal;
			if (!_sample_foliage_surface(center, point, normal)) {
				normal = Vector3::UP;
			}
			const Vector3 brush_normal = terrain_from_world.basis.transposed().xform(normal).normalized();
			const Vector3 axis = Math::abs(brush_normal.y) < 0.9 ? Vector3::UP : Vector3(1, 0, 0);
			const Vector3 tangent = brush_normal.cross(axis).normalized();
			const Vector3 bitangent = brush_normal.cross(tangent);
			local_tangent = horizontal(terrain_from_world.basis.xform(tangent));
			local_bitangent = horizontal(terrain_from_world.basis.xform(bitangent));
		}
		struct Placement {
			Vector3 point;
			Vector3 normal;
			uint32_t seed;
		};
		Vector<Placement> placements;
		for (int i = 0; i < attempts && placements.size() < candidate_limit; ++i) {
			Vector2 candidate = center;
			if (!single) {
				const real_t distance = Math::sqrt(random.randf());
				if (p_mode != FOLIAGE_FILL && (!density_paint || falloff > 0) && random.randf() >= _height_brush_falloff(distance, falloff)) {
					continue;
				}
				const real_t azimuth = Math::TAU * random.randf();
				const Vector2 disk_point = Vector2(Math::cos(azimuth), Math::sin(azimuth)) * (radius * distance);
				candidate += spherical_brush ? local_tangent * disk_point.x + local_bitangent * disk_point.y : disk_point;
			}
			Vector3 point;
			Vector3 normal;
			const uint32_t seed = random.rand() & MAX_PLACEMENT_SEED;
			if (!brush_can_edit_chunk(_foliage_chunk_at(candidate)) ||
					!_sample_foliage_surface(candidate, point, normal) ||
					(!single && spherical_brush && brush_distance_squared(point) > radius_squared) ||
					(p_patch_mask && random.randf() >= p_patch_mask(candidate, normal)) ||
					!_is_foliage_site_allowed(*type.ptr(), point, normal, seed)) {
				continue;
			}
			if (spacing > 0) {
				const Vector2i grid = spacing_cell(candidate);
				const real_t spacing_squared = spacing * spacing;
				bool separated = true;
				for (int z = -1; z <= 1 && separated; ++z) {
					for (int x = -1; x <= 1 && separated; ++x) {
						const Vector<Vector3> *points = neighbors.getptr(grid + Vector2i(x, z));
						if (!points) {
							continue;
						}
						for (const Vector3 &neighbor : *points) {
							const Vector3 offset = neighbor - point;
							const real_t distance_squared = spherical_brush ? world_from_terrain.basis.xform(offset).length_squared() : horizontal(offset).length_squared();
							if (distance_squared < spacing_squared) {
								separated = false;
								break;
							}
						}
					}
				}
				if (!separated) {
					continue;
				}
				neighbors[grid].push_back(point);
			}
			placements.push_back({ point, normal, seed });
		}
		changed = density_paint ? FoliageBrushDensity::paint_count(target, attempts, placements.size(), existing, strength) : placements.size();
		HashMap<Vector2i, PackedVector3Array> additions;
		for (int i = 0; i < changed; ++i) {
			const Placement &placement = placements[i];
			const Vector2i chunk = _foliage_chunk_at(horizontal(placement.point));
			PackedVector3Array *records = additions.getptr(chunk);
			if (!records) {
				const Dictionary buckets = foliage_chunks.get(chunk, Dictionary());
				records = &additions.insert(chunk, buckets.get(p_type_index, PackedVector3Array()))->value;
			}
			append_placement(*records, placement.point, placement.normal, placement.seed);
		}
		for (const KeyValue<Vector2i, PackedVector3Array> &entry : additions) {
			const Dictionary previous = foliage_chunks.get(entry.key, Dictionary());
			Dictionary next = previous.duplicate();
			next[p_type_index] = entry.value;
			_replace_foliage_chunk(entry.key, next);
		}
	}
	if (changed > 0 && !foliage_stroke_active && is_inside_tree()) {
		emit_signal(SNAME("terrain_edited"));
	}
	return changed;
}
