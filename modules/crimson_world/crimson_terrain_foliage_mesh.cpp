#include "crimson_foliage_attachment.h"
#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/math/random_pcg.h"
#include "scene/3d/mesh_instance_3d.h"

FoliageAttachment *Terrain::_get_foliage_mesh_attachment(const NodePath &p_path) const {
	const ObjectID *id = foliage_mesh_attachments.getptr(p_path);
	FoliageAttachment *attachment = id ? ObjectDB::get_instance<FoliageAttachment>(*id) : nullptr;
	return attachment && !attachment->is_queued_for_deletion() ? attachment : nullptr;
}

#ifdef TOOLS_ENABLED
void Terrain::create_foliage_drag_preview(const NodePath &p_receiver, const CrimsonFoliageRenderer::EditorSelectionChunks &p_selection,
		Node3D &p_group, LocalVector<CrimsonFoliageRenderer::DragPreviewBatch> &r_batches) const {
	if (p_receiver.is_empty()) {
		foliage_renderer.create_drag_preview(p_selection, foliage_instance_transforms, Basis(), false, p_group, r_batches);
	} else if (const FoliageAttachment *attachment = _get_foliage_mesh_attachment(p_receiver)) {
		attachment->create_drag_preview(p_selection, p_group, r_batches);
	}
}
#endif

MeshInstance3D *Terrain::_resolve_foliage_mesh_receiver(const NodePath &p_path) const {
	const ObjectID *id = foliage_mesh_bound_nodes.getptr(p_path);
	MeshInstance3D *receiver = id ? ObjectDB::get_instance<MeshInstance3D>(*id) : nullptr;
	if (receiver && receiver->is_inside_tree() && !receiver->is_queued_for_deletion() && receiver->get_tree() == get_tree()) {
		return receiver;
	}
	return Object::cast_to<MeshInstance3D>(get_node_or_null(p_path));
}

NodePath Terrain::get_foliage_mesh_receiver_path(ObjectID p_receiver) const {
	const MeshInstance3D *receiver = ObjectDB::get_instance<MeshInstance3D>(p_receiver);
	if (!receiver || !receiver->is_inside_tree() || !is_inside_tree() || receiver->get_tree() != get_tree()) {
		return NodePath();
	}
	for (const KeyValue<NodePath, ObjectID> &entry : foliage_mesh_bound_nodes) {
		if (entry.value == p_receiver) {
			return entry.key;
		}
	}
	return get_path_to(receiver);
}

Dictionary Terrain::get_foliage_mesh_receivers() const {
	return foliage_mesh_receivers.duplicate(true);
}

Dictionary Terrain::get_foliage_mesh_chunk(const NodePath &p_path, Vector2i p_chunk) const {
	const Dictionary chunks = foliage_mesh_receivers.get(p_path, Dictionary());
	return Dictionary(chunks.get(p_chunk, Dictionary())).duplicate();
}

void Terrain::_replace_foliage_mesh_chunk(const NodePath &p_path, Vector2i p_chunk, const Dictionary &p_buckets) {
	Dictionary chunks = foliage_mesh_receivers.get(p_path, Dictionary());
	const Dictionary previous = chunks.get(p_chunk, Dictionary());
	if (p_buckets == previous) {
		return;
	}
	if (foliage_stroke_active) {
		Dictionary before = foliage_stroke_before.get(p_path, Dictionary());
		if (!before.has(p_chunk)) {
			before[p_chunk] = previous;
			foliage_stroke_before[p_path] = before;
		}
	}
	_update_foliage_count(previous, -1);
	if (p_buckets.is_empty()) {
		chunks.erase(p_chunk);
	} else {
		chunks[p_chunk] = p_buckets;
		_update_foliage_count(p_buckets, 1);
	}
	if (chunks.is_empty()) {
		foliage_mesh_receivers.erase(p_path);
	} else {
		foliage_mesh_receivers[p_path] = chunks;
	}
	foliage_dirty = true;
	_queue_foliage_mesh_receiver(p_path);
}

void Terrain::_apply_foliage_mesh_patch(const NodePath &p_path, const Dictionary &p_chunks) {
	if (p_path.is_empty() || p_path.is_absolute() || p_path.get_subname_count() != 0) {
		return;
	}
	for (const KeyValue<Variant, Variant> &entry : p_chunks) {
		if (entry.key.get_type() == Variant::VECTOR2I && entry.value.get_type() == Variant::DICTIONARY) {
			_replace_foliage_mesh_chunk(p_path, entry.key, _sanitize_foliage_buckets(entry.value));
		}
	}
}

void Terrain::_queue_foliage_mesh_receiver(const NodePath &p_path, bool p_force) {
	if (!is_inside_tree()) {
		return;
	}
	foliage_mesh_dirty_receivers.insert(p_path);
	if (p_force) {
		foliage_mesh_force_update.insert(p_path);
	}
	_schedule_foliage_flush();
}

void Terrain::_on_foliage_receiver_tree_changed() {
	if (!is_inside_tree() || foliage_mesh_receivers.is_empty()) {
		return;
	}
	for (const KeyValue<Variant, Variant> &entry : foliage_mesh_receivers) {
		const NodePath path = entry.key;
		const FoliageAttachment *attachment = _get_foliage_mesh_attachment(path);
		const Node *parent = attachment ? attachment->get_parent() : nullptr;
		if (!parent || !parent->is_inside_tree()) {
			if (_resolve_foliage_mesh_receiver(path)) {
				_queue_foliage_mesh_receiver(path);
			}
		} else if (Engine::get_singleton()->is_editor_hint() && get_node_or_null(path) != parent) {
			// Persist the current relative path on scene save. Keep the original
			// in-memory key so earlier stroke Undo actions still find this receiver.
			foliage_dirty = true;
		}
	}
}

void Terrain::_flush_foliage_mesh_receivers() {
	HashSet<NodePath> dirty = std::move(foliage_mesh_dirty_receivers);
	HashSet<NodePath> force = std::move(foliage_mesh_force_update);
	for (const NodePath &path : dirty) {
		FoliageAttachment *attachment = _get_foliage_mesh_attachment(path);
		const Dictionary chunks = foliage_mesh_receivers.get(path, Dictionary());
		MeshInstance3D *receiver = attachment ? Object::cast_to<MeshInstance3D>(attachment->get_parent()) : nullptr;
		if (chunks.is_empty()) {
			foliage_mesh_attachments.erase(path);
			if (attachment) {
				if (receiver) {
					attachment->sync(*receiver, Dictionary(), _foliage_chunk_size(), foliage_types, foliage_instance_transforms);
				}
				attachment->queue_free();
			}
			continue;
		}
		if (!receiver || !receiver->is_inside_tree() || receiver->is_queued_for_deletion()) {
			receiver = _resolve_foliage_mesh_receiver(path);
			if (!receiver || receiver->is_queued_for_deletion()) {
				continue;
			}
			if (attachment) {
				attachment->queue_free();
			}
			attachment = nullptr;
		}
		if (!attachment) {
			attachment = memnew(FoliageAttachment);
			foliage_mesh_bound_nodes.insert(path, receiver->get_instance_id());
			foliage_mesh_attachments.insert(path, attachment->get_instance_id());
			receiver->add_child(attachment, false, INTERNAL_MODE_BACK);
		}
		attachment->sync(*receiver, chunks, _foliage_chunk_size(), foliage_types, foliage_instance_transforms, force.has(path));
	}
}

void Terrain::_clear_foliage_mesh_attachments() {
	for (const KeyValue<NodePath, ObjectID> &entry : foliage_mesh_attachments) {
		if (FoliageAttachment *attachment = _get_foliage_mesh_attachment(entry.key)) {
			if (MeshInstance3D *receiver = Object::cast_to<MeshInstance3D>(attachment->get_parent())) {
				attachment->sync(*receiver, Dictionary(), _foliage_chunk_size(), foliage_types, foliage_instance_transforms);
			}
			attachment->queue_free();
		}
	}
	foliage_mesh_attachments.clear();
	foliage_mesh_bound_nodes.clear();
	foliage_mesh_dirty_receivers.clear();
	foliage_mesh_force_update.clear();
}

Dictionary Terrain::_get_saved_foliage_mesh_receivers() const {
	Dictionary saved;
	for (const KeyValue<Variant, Variant> &entry : foliage_mesh_receivers) {
		NodePath path = entry.key;
		if (const FoliageAttachment *attachment = _get_foliage_mesh_attachment(path)) {
			if (const Node *parent = attachment->get_parent(); parent && parent->is_inside_tree() && is_inside_tree()) {
				path = get_path_to(parent);
			}
		}
		saved[path] = entry.value;
	}
	return saved;
}

#ifdef TOOLS_ENABLED

namespace {
constexpr int RECORD_STRIDE = CrimsonFoliageRenderer::PLACEMENT_STRIDE;
constexpr int MAX_MESH_STAMP_ATTEMPTS = 65536;

Vector2i foliage_mesh_cell(const Vector2 &p_point, real_t p_span) {
	const double x = Math::floor(double(p_point.x) / p_span);
	const double z = Math::floor(double(p_point.y) / p_span);
	return Vector2i(CLAMP(x, -2000000000.0, 2000000000.0), CLAMP(z, -2000000000.0, 2000000000.0));
}

void append_mesh_foliage(PackedVector3Array &r_records, const Vector3 &p_anchor, const Vector3 &p_normal, const Vector3 &p_seed) {
	r_records.push_back(p_anchor);
	r_records.push_back(p_normal);
	r_records.push_back(p_seed);
}
} // namespace

int Terrain::apply_foliage_mesh_brush(CrimsonFoliageMeshQuery &p_query, const CrimsonFoliageMeshQuery::Hit &p_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed, const FoliageBrushDensity *p_density) {
	if (p_type_index < 0 || p_type_index >= foliage_types.size() || p_mode < FOLIAGE_PAINT || p_mode > FOLIAGE_FILL ||
			!p_hit.position.is_finite() || !p_hit.normal.is_finite() || p_hit.normal.is_zero_approx() ||
			!Math::is_finite(p_radius) || !Math::is_finite(p_strength) || !Math::is_finite(p_falloff) || p_radius <= 0 || p_strength <= 0) {
		return 0;
	}
	const Ref<FoliageType> type = foliage_types[p_type_index];
	const MeshInstance3D *receiver = ObjectDB::get_instance<MeshInstance3D>(p_hit.receiver);
	if (!receiver || !receiver->is_inside_tree() || type.is_null() || (p_mode != FOLIAGE_ERASE && type->get_visual_parts().is_empty())) {
		return 0;
	}
	const NodePath path = get_foliage_mesh_receiver_path(p_hit.receiver);
	const Transform3D world_from_mesh = receiver->get_global_transform();
	if (path.is_empty() || !world_from_mesh.is_finite() || world_from_mesh.basis.determinant() == 0) {
		return 0;
	}
	const Transform3D mesh_from_world = world_from_mesh.affine_inverse();
	if (!mesh_from_world.is_finite()) {
		return 0;
	}
	const Basis mesh_normal_from_world = world_from_mesh.basis.transposed();
	const Basis world_normal_from_mesh = mesh_from_world.basis.transposed();
	const Vector3 brush_normal = p_hit.normal.normalized();
	const Vector3 axis = Math::abs(brush_normal.y) < 0.9 ? Vector3::UP : Vector3(1, 0, 0);
	const Vector3 tangent = brush_normal.cross(axis).normalized();
	const Vector3 bitangent = brush_normal.cross(tangent);
	const real_t radius = MIN(p_radius, real_t(8192));
	const real_t radius_squared = radius * radius;
	const real_t strength = MIN(p_strength, real_t(1));
	const real_t falloff = CLAMP(p_falloff, real_t(0), real_t(1));
	const real_t area = Math::PI * radius_squared;
	const bool single = p_mode == FOLIAGE_SINGLE;
	const bool adding = p_mode == FOLIAGE_PAINT || p_mode == FOLIAGE_FILL || single;
	const real_t spacing = adding && type->get_min_spacing() > 0 ? MAX(real_t(0.001), type->get_min_spacing()) : 0;
	const real_t reach = (single ? real_t(0) : radius) + spacing;
	const Vector3 local_center = mesh_from_world.xform(p_hit.position);
	const Vector3 box = Vector3(mesh_from_world.basis.rows[0].length(), 0, mesh_from_world.basis.rows[2].length()) * reach;
	const real_t span = _foliage_chunk_size();
	const Vector2i first = foliage_mesh_cell(Vector2(local_center.x - box.x, local_center.z - box.z), span);
	const Vector2i last = foliage_mesh_cell(Vector2(local_center.x + box.x, local_center.z + box.z), span);
	const Dictionary chunks = foliage_mesh_receivers.get(path, Dictionary());
	const Transform3D terrain_from_world = get_global_transform().affine_inverse();
	const Vector2 slope = type->get_slope_range();
	const Vector2 elevation = type->get_elevation_range();
	const real_t support_drop = type->get_support_max_drop();
	RandomPCG random(p_seed);

	auto allowed = [&](const CrimsonFoliageMeshQuery::Hit &p_site, uint32_t p_instance_seed) {
		const real_t height = terrain_from_world.xform(p_site.position).y;
		const real_t angle = Math::rad_to_deg(Math::acos(CLAMP(p_site.normal.y, real_t(-1), real_t(1))));
		if (height < MIN(elevation.x, elevation.y) || height > MAX(elevation.x, elevation.y) ||
				angle < MIN(slope.x, slope.y) - 0.001 || angle > MAX(slope.x, slope.y) + 0.001) {
			return false;
		}
		const bool submerged = water_enabled && height < water_level;
		if ((type->get_water_placement() == FoliageType::WATER_ABOVE && submerged) ||
				(type->get_water_placement() == FoliageType::WATER_BELOW && !submerged)) {
			return false;
		}
		if (support_drop > 0) {
			const Transform3D placement = type->make_transform(p_site.position, p_site.normal, p_instance_seed);
			const Vector3 contact = placement.xform(type->get_contact_point());
			for (const Vector3 &support : type->get_support_points()) {
				const Vector3 foot = p_site.position + placement.xform(support) - contact;
				const real_t probe = MAX(support_drop * 2, real_t(0.1));
				CrimsonFoliageMeshQuery::Hit under_foot;
				if (!p_query.raycast(foot + p_site.normal * probe, -p_site.normal, probe + support_drop + 0.001, under_foot, p_hit.receiver)) {
					return false;
				}
			}
		}
		return true;
	};

	auto spacing_cell = [&](const Vector3 &p_world) {
		const Vector3 offset = p_world - p_hit.position;
		return foliage_mesh_cell(Vector2(tangent.dot(offset), bitangent.dot(offset)), spacing);
	};

	struct EraseSite {
		Vector2i chunk;
		int64_t record = 0;
	};
	int existing = 0;
	int changed = 0;
	HashMap<Vector2i, Vector<Vector3>> nearby;
	Vector<EraseSite> erase_sites;
	HashMap<Vector2i, PackedVector3Array> changed_chunks;
	HashMap<Vector2i, PackedVector3Array> reapply_moved;
	for (const KeyValue<Variant, Variant> &entry : chunks) {
		const Vector2i key = entry.key;
		if (key.x < first.x || key.y < first.y || key.x > last.x || key.y > last.y) {
			continue;
		}
		const Dictionary types = entry.value;
		const PackedVector3Array records = types.get(p_type_index, PackedVector3Array());
		if (records.is_empty()) {
			continue;
		}
		PackedVector3Array filtered;
		bool reapply_changed = false;
		for (int64_t i = 0; i < records.size(); i += RECORD_STRIDE) {
			const Vector3 world = world_from_mesh.xform(records[i]);
			const real_t distance_squared = world.distance_squared_to(p_hit.position);
			if (distance_squared <= radius_squared) {
				++existing;
			}
			if (spacing > 0 && distance_squared <= reach * reach) {
				nearby[spacing_cell(world)].push_back(world);
			}
			if (p_mode != FOLIAGE_ERASE && p_mode != FOLIAGE_REAPPLY) {
				continue;
			}
			const real_t weight = p_density && p_mode == FOLIAGE_ERASE && falloff == 0 ?
					real_t(distance_squared <= radius_squared) :
					(distance_squared < radius_squared ? _height_brush_falloff(Math::sqrt(distance_squared) / radius, falloff) : 0);
			if (p_mode == FOLIAGE_ERASE) {
				if ((p_density && weight == 1) || (weight > 0 && random.randf() < weight)) {
					erase_sites.push_back({ key, i });
				}
				continue;
			}
			Vector3 point = records[i];
			Vector3 normal = records[i + 1];
			if (weight > 0 && random.randf() < strength * weight) {
				const Vector3 direction = world_normal_from_mesh.xform(normal).normalized();
				const real_t depth = MAX(radius * 0.2, real_t(0.15));
				CrimsonFoliageMeshQuery::Hit site;
				if (!p_query.raycast(world + direction * depth, -direction, depth * 2, site, p_hit.receiver) || !allowed(site, uint32_t(records[i + 2].x))) {
					++changed;
					reapply_changed = true;
					continue;
				}
				point = mesh_from_world.xform(site.position);
				normal = mesh_normal_from_world.xform(site.normal).normalized();
				if (!point.is_equal_approx(records[i]) || !normal.is_equal_approx(records[i + 1])) {
					++changed;
					reapply_changed = true;
				}
				const Vector2i next_key = foliage_mesh_cell(Vector2(point.x, point.z), span);
				if (next_key != key) {
					reapply_changed = true;
					append_mesh_foliage(reapply_moved[next_key], point, normal, records[i + 2]);
					continue;
				}
			}
			append_mesh_foliage(filtered, point, normal, records[i + 2]);
		}
		if (reapply_changed) {
			changed_chunks.insert(key, filtered);
		}
	}

	if (p_mode == FOLIAGE_ERASE) {
		int removal_goal = 0;
		if (p_density) {
			removal_goal = p_density->erase_count(type->get_density(), area, existing, strength);
		} else {
			const real_t amount = (existing - MIN(real_t(existing), type->get_erase_density() * area / 100)) * strength;
			removal_goal = int(Math::floor(amount)) + int(random.randf() < amount - Math::floor(amount));
		}
		const int remove_count = MIN(erase_sites.size(), removal_goal);
		HashMap<Vector2i, HashSet<int64_t>> removals;
		EraseSite *sites = erase_sites.ptrw();
		for (int i = 0; i < remove_count; ++i) {
			const int j = i + random.rand(uint32_t(erase_sites.size() - i));
			SWAP(sites[i], sites[j]);
			removals[sites[i].chunk].insert(sites[i].record);
		}
		for (const KeyValue<Vector2i, HashSet<int64_t>> &entry : removals) {
			const Dictionary types = chunks[entry.key];
			const PackedVector3Array records = types[p_type_index];
			PackedVector3Array kept;
			for (int64_t i = 0; i < records.size(); i += RECORD_STRIDE) {
				if (!entry.value.has(i)) {
					append_mesh_foliage(kept, records[i], records[i + 1], records[i + 2]);
				}
			}
			changed_chunks.insert(entry.key, kept);
		}
		changed = remove_count;
	}

	auto changed_chunk = [&](Vector2i p_chunk) -> PackedVector3Array & {
		if (PackedVector3Array *record = changed_chunks.getptr(p_chunk)) {
			return *record;
		}
		const Dictionary types = chunks.get(p_chunk, Dictionary());
		return changed_chunks.insert(p_chunk, types.get(p_type_index, PackedVector3Array()))->value;
	};
	for (const KeyValue<Vector2i, PackedVector3Array> &entry : reapply_moved) {
		changed_chunk(entry.key).append_array(entry.value);
	}
	if (adding) {
		const bool density_paint = p_density && !single;
		const real_t expected = MIN(real_t(INT32_MAX / 2), type->get_density() * area * strength / 100);
		const int target = density_paint ? p_density->paint_target(type->get_density(), area, random) : int(Math::floor(expected)) + int(random.randf() < expected - Math::floor(expected));
		const int goal = single ? int(!p_density || strength >= 0.5) : CLAMP(target - existing, 0, MAX_MESH_STAMP_ATTEMPTS);
		const int attempts = goal == 0 ? 0 : (single ? 1 : MIN(MAX_MESH_STAMP_ATTEMPTS, density_paint ? target : goal * 5 + 8));
		const int candidate_limit = density_paint ? attempts : goal;
		struct Placement {
			Vector3 point;
			Vector3 normal;
			uint32_t seed;
		};
		Vector<Placement> placements;
		for (int i = 0; i < attempts && placements.size() < candidate_limit; ++i) {
			CrimsonFoliageMeshQuery::Hit site = p_hit;
			if (!single) {
				const real_t distance = Math::sqrt(random.randf());
				if (p_mode != FOLIAGE_FILL && (!density_paint || falloff > 0) && random.randf() >= _height_brush_falloff(distance, falloff)) {
					continue;
				}
				const real_t angle = Math::TAU * random.randf();
				const Vector3 candidate = p_hit.position + (tangent * Math::cos(angle) + bitangent * Math::sin(angle)) * (distance * radius);
				const real_t depth = density_paint ? radius * Math::sqrt(MAX(real_t(0.001), 1 - distance * distance)) : MAX(radius * 0.5, real_t(0.05));
				if (!p_query.raycast(candidate + brush_normal * depth, -brush_normal, depth * 2, site, p_hit.receiver) ||
						site.position.distance_squared_to(p_hit.position) > radius_squared || site.normal.dot(brush_normal) <= 0.1) {
					continue;
				}
			}
			const uint32_t seed = random.rand() & 0xffffff;
			if (!allowed(site, seed)) {
				continue;
			}
			if (spacing > 0) {
				const Vector2i grid = spacing_cell(site.position);
				bool separated = true;
				for (int y = -1; y <= 1 && separated; ++y) {
					for (int x = -1; x <= 1 && separated; ++x) {
						const Vector<Vector3> *sites = nearby.getptr(grid + Vector2i(x, y));
						if (!sites) {
							continue;
						}
						for (const Vector3 &neighbor : *sites) {
							if (neighbor.distance_squared_to(site.position) < spacing * spacing) {
								separated = false;
								break;
							}
						}
					}
				}
				if (!separated) {
					continue;
				}
				nearby[grid].push_back(site.position);
			}
			placements.push_back({ site.position, site.normal, seed });
		}
		changed = density_paint ? FoliageBrushDensity::paint_count(target, attempts, placements.size(), existing, strength) : placements.size();
		for (int i = 0; i < changed; ++i) {
			const Placement &placement = placements[i];
			const Vector3 point = mesh_from_world.xform(placement.point);
			const Vector3 normal = mesh_normal_from_world.xform(placement.normal).normalized();
			append_mesh_foliage(changed_chunk(foliage_mesh_cell(Vector2(point.x, point.z), span)), point, normal, Vector3(real_t(placement.seed), 0, 0));
		}
	}

	for (const KeyValue<Vector2i, PackedVector3Array> &entry : changed_chunks) {
		Dictionary next = Dictionary(chunks.get(entry.key, Dictionary())).duplicate();
		if (entry.value.is_empty()) {
			next.erase(p_type_index);
		} else {
			next[p_type_index] = entry.value;
		}
		_replace_foliage_mesh_chunk(path, entry.key, next);
	}
	if (changed > 0 && !foliage_stroke_active && is_inside_tree()) {
		emit_signal(SNAME("terrain_edited"));
	}
	return changed;
}

#endif // TOOLS_ENABLED
