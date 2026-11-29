#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

#include "core/object/callable_mp.h"
#include "editor/editor_undo_redo_manager.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/spin_box.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"

namespace {
constexpr int MAX_FOLIAGE_SELECTION_MARKERS = 2048;
constexpr int PLACEMENT_STRIDE = CrimsonFoliageRenderer::PLACEMENT_STRIDE;

Vector4 foliage_selection_key(const Vector3 &p_anchor, real_t p_seed, bool p_mesh) {
	return Vector4(p_anchor.x, p_mesh ? p_anchor.y : real_t(0), p_anchor.z, p_seed);
}
} // namespace

void CrimsonTerrainEditorPlugin::_select_foliage_in_brush(CrimsonTerrain *p_terrain, const Vector3 &p_at, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	const bool nearest_only = brush_mode == BrushMode::FOLIAGE_SELECT;
	const real_t selection_radius = nearest_only ? FOLIAGE_SELECT_RADIUS : foliage_radius->get_value();
	const real_t radius_squared = selection_radius * selection_radius;
	const real_t chunk_size = p_terrain->get_foliage_chunk_size();
	NodePath receiver_path;
	Transform3D receiver_transform;
	Vector2 center;
	Vector2i first;
	Vector2i last;
	if (p_mesh_hit) {
		const MeshInstance3D *receiver = ObjectDB::get_instance<MeshInstance3D>(p_mesh_hit->receiver);
		receiver_path = p_terrain->get_foliage_mesh_receiver_path(p_mesh_hit->receiver);
		if (!receiver || receiver_path.is_empty()) {
			return;
		}
		receiver_transform = receiver->get_global_transform();
		const Transform3D receiver_inverse = receiver_transform.affine_inverse();
		const Vector3 local_hit = receiver_inverse.xform(p_at);
		center = Vector2(local_hit.x, local_hit.z);
		const Vector2 reach = Vector2(receiver_inverse.basis.rows[0].length(), receiver_inverse.basis.rows[2].length()) * selection_radius;
		const AABB bounds = receiver->get_aabb();
		const Vector2 minimum = (center - reach).max(Vector2(bounds.position.x, bounds.position.z));
		const Vector2 maximum = (center + reach).min(Vector2(bounds.get_end().x, bounds.get_end().z));
		first = Vector2i((minimum / chunk_size).floor());
		last = Vector2i((maximum / chunk_size).floor());
	} else {
		const Vector3 local_hit = p_terrain->to_local(p_at);
		center = Vector2(local_hit.x, local_hit.z);
		const Vector2 reach(selection_radius, selection_radius);
		const Vector2i last_valid = Vector2i(Vector2(p_terrain->get_cell_count()) * p_terrain->get_cell_size() / chunk_size) - Vector2i(1, 1);
		first = Vector2i(((center - reach) / chunk_size).floor()).clamp(Vector2i(), last_valid);
		last = Vector2i(((center + reach) / chunk_size).floor()).clamp(Vector2i(), last_valid);
	}
	HashMap<Vector2i, Dictionary> &stroke_chunks = foliage_selection_stroke_chunks[receiver_path];
	const int64_t previous_count = foliage_selection_count;
	Vector2i nearest_chunk;
	int nearest_type = -1;
	Vector4 nearest_key;
	Vector3 nearest_anchor;
	real_t nearest_distance = radius_squared;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i chunk(x, z);
			const Dictionary *buckets = stroke_chunks.getptr(chunk);
			if (!buckets) {
				const Dictionary fetched = p_mesh_hit ? p_terrain->get_foliage_mesh_chunk(receiver_path, chunk) : p_terrain->get_foliage_chunk(chunk);
				buckets = &stroke_chunks.insert(chunk, fetched)->value;
			}
			for (int type : foliage_stroke_types) {
				const Variant *bucket = buckets->getptr(type);
				if (!bucket) {
					continue;
				}
				const PackedVector3Array records = *bucket;
				const Vector3 *placements = records.ptr();
				for (int64_t i = 0; i < records.size(); i += PLACEMENT_STRIDE) {
					const Vector3 &anchor = placements[i];
					const real_t seed = placements[i + 2].x;
					const real_t distance = p_mesh_hit ? p_at.distance_squared_to(receiver_transform.xform(anchor)) : center.distance_squared_to(Vector2(anchor.x, anchor.z));
					if (distance > radius_squared || !anchor.is_finite() || !Math::is_finite(seed)) {
						continue;
					}
					const Vector4 key = foliage_selection_key(anchor, seed, p_mesh_hit != nullptr);
					if (!nearest_only) {
						_change_foliage_selection(receiver_path, chunk, type, key, anchor);
					} else if (distance <= nearest_distance) {
						nearest_distance = distance;
						nearest_chunk = chunk;
						nearest_type = type;
						nearest_key = key;
						nearest_anchor = anchor;
					}
				}
			}
		}
	}
	if (nearest_type >= 0) {
		_change_foliage_selection(receiver_path, nearest_chunk, nearest_type, nearest_key, nearest_anchor);
	}
	if (previous_count != foliage_selection_count && !foliage_selection_preview_pending) {
		foliage_selection_preview_pending = true;
		callable_mp(this, &CrimsonTerrainEditorPlugin::_update_foliage_selection_preview).call_deferred();
	}
}

void CrimsonTerrainEditorPlugin::_change_foliage_selection(const NodePath &p_receiver, Vector2i p_chunk, int p_type, const Vector4 &p_key, const Vector3 &p_anchor) {
	if (!subtract_foliage_selection) {
		FoliageSelectionKeys &keys = foliage_selection[p_receiver][p_chunk][p_type];
		if (!keys.has(p_key)) {
			keys.insert(p_key, p_anchor);
			++foliage_selection_count;
		}
		return;
	}
	FoliageSelectionChunks *chunks = foliage_selection.getptr(p_receiver);
	if (!chunks) {
		return;
	}
	FoliageSelectionTypes *types = chunks->getptr(p_chunk);
	if (!types) {
		return;
	}
	FoliageSelectionKeys *keys = types->getptr(p_type);
	if (!keys || !keys->erase(p_key)) {
		return;
	}
	--foliage_selection_count;
	if (keys->is_empty()) {
		types->erase(p_type);
	}
	if (types->is_empty()) {
		chunks->erase(p_chunk);
	}
	if (chunks->is_empty()) {
		foliage_selection.erase(p_receiver);
	}
}

void CrimsonTerrainEditorPlugin::_update_foliage_selection_preview() {
	foliage_selection_preview_pending = false;
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !is_inside_tree()) {
		return;
	}
	_update_foliage_selection();
	MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(foliage_selection_preview_id);
	if (foliage_selection_count == 0) {
		if (preview) {
			preview->hide();
		}
		return;
	}
	if (!preview) {
		preview = memnew(MeshInstance3D);
		preview->set_name(SNAME("TerrainFoliageSelectionPreview"));
		preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		material->set_albedo(Color(0.43, 0.86, 1.0));
		preview->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		preview->set_mesh(mesh);
		terrain->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		foliage_selection_preview_id = preview->get_instance_id();
	}
	const Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	const Transform3D terrain_from_world = terrain->get_global_transform().affine_inverse();
	bool started = false;
	int remaining = MAX_FOLIAGE_SELECTION_MARKERS;
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		Transform3D terrain_from_receiver;
		if (!receiver.key.is_empty()) {
			const MeshInstance3D *receiver_node = Object::cast_to<MeshInstance3D>(terrain->get_node_or_null(receiver.key));
			if (!receiver_node || !receiver_node->is_visible_in_tree()) {
				continue;
			}
			terrain_from_receiver = terrain_from_world * receiver_node->get_global_transform();
		}
		for (const KeyValue<Vector2i, FoliageSelectionTypes> &chunk : receiver.value) {
			for (const KeyValue<int, FoliageSelectionKeys> &type : chunk.value) {
				for (const KeyValue<Vector4, Vector3> &placement : type.value) {
					if (!started) {
						mesh->surface_begin(Mesh::PRIMITIVE_LINES);
						started = true;
					}
					const Vector3 center = terrain_from_receiver.xform(placement.value) + Vector3(0, 0.15, 0);
					mesh->surface_add_vertex(center - Vector3(0.35, 0, 0));
					mesh->surface_add_vertex(center + Vector3(0.35, 0, 0));
					mesh->surface_add_vertex(center - Vector3(0, 0, 0.35));
					mesh->surface_add_vertex(center + Vector3(0, 0, 0.35));
					mesh->surface_add_vertex(center);
					mesh->surface_add_vertex(center + Vector3(0, 0.65, 0));
					if (--remaining == 0) {
						mesh->surface_end();
						preview->show();
						return;
					}
				}
			}
		}
	}
	if (started) {
		mesh->surface_end();
	}
	preview->set_visible(started);
}

void CrimsonTerrainEditorPlugin::_clear_foliage_selection() {
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(foliage_selection_preview_id)) {
		preview->hide();
		preview->queue_free();
	}
	foliage_selection_preview_id = ObjectID();
	if (foliage_selection_count == 0) {
		return;
	}
	foliage_selection.clear();
	foliage_selection_count = 0;
	_update_foliage_selection();
}

void CrimsonTerrainEditorPlugin::_delete_selected_foliage() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || foliage_selection.is_empty()) {
		return;
	}
	_finish_stroke();
	Dictionary before;
	Dictionary after;
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		const bool mesh = !receiver.key.is_empty();
		Dictionary receiver_before;
		Dictionary receiver_after;
		for (const KeyValue<Vector2i, FoliageSelectionTypes> &chunk : receiver.value) {
			const Dictionary original = mesh ? terrain->get_foliage_mesh_chunk(receiver.key, chunk.key) : terrain->get_foliage_chunk(chunk.key);
			Dictionary updated = original.duplicate();
			bool changed = false;
			for (const KeyValue<int, FoliageSelectionKeys> &type : chunk.value) {
				const PackedVector3Array records = original.get(type.key, PackedVector3Array());
				PackedVector3Array kept;
				kept.resize(records.size());
				Vector3 *destination = kept.ptrw();
				int64_t written = 0;
				for (int64_t i = 0; i < records.size(); i += PLACEMENT_STRIDE) {
					if (!type.value.has(foliage_selection_key(records[i], records[i + 2].x, mesh))) {
						for (int component = 0; component < PLACEMENT_STRIDE; ++component) {
							destination[written++] = records[i + component];
						}
					}
				}
				if (written == records.size()) {
					continue;
				}
				changed = true;
				if (written == 0) {
					updated.erase(type.key);
				} else {
					kept.resize(written);
					updated[type.key] = kept;
				}
			}
			if (changed) {
				receiver_before[chunk.key] = original;
				receiver_after[chunk.key] = updated;
			}
		}
		if (!receiver_before.is_empty()) {
			if (mesh) {
				before[receiver.key] = receiver_before;
				after[receiver.key] = receiver_after;
			} else {
				before.merge(receiver_before);
				after.merge(receiver_after);
			}
		}
	}
	_clear_foliage_selection();
	if (!before.is_empty()) {
		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		undo_redo->create_action(TTR("Delete Selected Foliage"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("apply_foliage_patch"), after);
		undo_redo->add_undo_method(terrain, SNAME("apply_foliage_patch"), before);
		undo_redo->commit_action();
	}
}

#endif // TOOLS_ENABLED
