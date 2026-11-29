#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/io/file_access.h"
#include "core/io/resource_loader.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "crimson_terrain_ground_material.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"
#include "scene/scene_string_names.h"
#include "streaming_world.h"

void CrimsonTerrain::_bind_landscape_component_level_methods() {
	ClassDB::bind_method(D_METHOD("get_landscape_component_levels"), &CrimsonTerrain::get_landscape_component_levels);
	ClassDB::bind_method(D_METHOD("set_landscape_component_levels", "levels"), &CrimsonTerrain::set_landscape_component_levels);
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "_landscape_component_levels", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_landscape_component_levels", "get_landscape_component_levels");
}

void CrimsonTerrain::set_landscape_component_levels(const Dictionary &p_levels) {
	Dictionary normalized;
	for (const KeyValue<Variant, Variant> &entry : p_levels) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::NODE_PATH) {
			continue;
		}
		const Vector2i cell = entry.key;
		const NodePath level = entry.value;
		if (cell.x < 0 || cell.y < 0 || cell.x >= MAX_CELLS_PER_AXIS || cell.y >= MAX_CELLS_PER_AXIS ||
				level.is_empty() || level.is_absolute() || level.get_subname_count() != 0) {
			continue;
		}
		normalized[cell] = level;
	}
	if (normalized == landscape_component_levels) {
		return;
	}
	const Dictionary previous = landscape_component_levels;
	landscape_component_levels = normalized;
	if (is_inside_tree() && !Object::cast_to<StreamingWorld>(get_parent())) {
		_start_standalone_level_tracking();
		if (!Engine::get_singleton()->is_editor_hint()) {
			for (const KeyValue<Variant, Variant> &entry : previous) {
				if (!landscape_component_levels.has(entry.key)) {
					set_foliage_cell_live(entry.key, false);
				}
			}
		}
		_queue_standalone_level_refresh();
	}
	emit_signal(SNAME("terrain_edited"));
}

Node3D *CrimsonTerrain::_instantiate_standalone_component(Vector2i p_cell) {
	const String path = get_cell_scene_path(p_cell);
	if (!FileAccess::exists(path)) {
		return nullptr;
	}
	const Ref<PackedScene> packed = ResourceLoader::load(path, "PackedScene");
	if (packed.is_null()) {
		return nullptr;
	}
	Node *baked = packed->instantiate();
	Node3D *tile = Object::cast_to<Node3D>(baked);
	if (!tile) {
		if (baked) {
			memdelete(baked);
		}
		return nullptr;
	}
	tile->set_meta(SNAME("landscape_component"), p_cell);
	MeshInstance3D *surface = Object::cast_to<MeshInstance3D>(tile->get_node_or_null(NodePath("Terrain")));
	if (surface && surface->get_mesh().is_valid() && surface->get_mesh()->get_surface_count() > 0) {
		const Ref<Mesh> mesh = surface->get_mesh();
		const Ref<Image> slope = mesh->has_meta(SNAME("terrain_slope_mask")) ? Ref<Image>(mesh->get_meta(SNAME("terrain_slope_mask"))) : Ref<Image>();
		const Ref<Image> paint = mesh->has_meta(SNAME("terrain_fine_paint_mask")) ? Ref<Image>(mesh->get_meta(SNAME("terrain_fine_paint_mask"))) : Ref<Image>();
		Ref<ShaderMaterial> ground = _get_ground_material()->duplicate();
		if (paint.is_valid() && !paint->is_empty()) {
			configure_fine_paint_material(ground, paint, p_cell, cell_size);
		}
		configure_named_paint_material(ground, Rect2i(p_cell, Vector2i(1, 1)), height_segments_per_cell);
		configure_height_visibility_material(ground, Rect2i(p_cell, Vector2i(1, 1)));
		set_crimson_terrain_slope_mask(ground, slope, p_cell, cell_size);
		configure_visual_lod(ground, mesh, p_cell);
		surface->set_surface_override_material(0, ground);
	}
	return tile;
}

void CrimsonTerrain::_attach_standalone_terrain() {
	if (!is_inside_tree() || Engine::get_singleton()->is_editor_hint() || Object::cast_to<StreamingWorld>(get_parent()) ||
			!has_terrain()) {
		return;
	}
	if (!has_node(NodePath("StandaloneTerrainCells"))) {
		Node3D *cells = memnew(Node3D);
		cells->set_name(SNAME("StandaloneTerrainCells"));
		add_child(cells, false, Node::INTERNAL_MODE_BACK);
	}
	_start_standalone_level_tracking();
	_refresh_standalone_terrain_levels();
}

void CrimsonTerrain::_start_standalone_level_tracking() {
	if (!landscape_component_levels.is_empty() && !standalone_levels_connected) {
		get_tree()->connect(SNAME("tree_changed"), callable_mp(this, &CrimsonTerrain::_queue_standalone_level_refresh));
		standalone_levels_connected = true;
	}
}

void CrimsonTerrain::_queue_standalone_level_refresh() {
	if (!standalone_levels_connected || standalone_levels_refresh_pending) {
		return;
	}
	standalone_levels_refresh_pending = true;
	callable_mp(this, &CrimsonTerrain::_refresh_standalone_terrain_levels).call_deferred();
}

void CrimsonTerrain::_refresh_standalone_terrain_levels() {
	standalone_levels_refresh_pending = false;
	if (!is_inside_tree() || Object::cast_to<StreamingWorld>(get_parent())) {
		return;
	}
	if (Engine::get_singleton()->is_editor_hint()) {
#ifdef TOOLS_ENABLED
		_refresh_editor_terrain_levels();
#endif
		return;
	}
	Node3D *base = Object::cast_to<Node3D>(get_node_or_null(NodePath("StandaloneTerrainCells")));
	if (!base) {
		return;
	}
	HashSet<ObjectID> next_anchors;
	const Transform3D terrain_transform = get_global_transform();
	for (int z = 0; z < cell_count.y; z++) {
		for (int x = 0; x < cell_count.x; x++) {
			const Vector2i cell(x, z);
			const NodePath level = landscape_component_levels.get(cell, NodePath());
			Node3D *destination = level.is_empty() ? base : Object::cast_to<Node3D>(get_node_or_null(level));
			if (destination && (destination == this || (is_ancestor_of(destination) && destination != base) || destination->is_ancestor_of(this))) {
				destination = nullptr;
			}
			if (destination && !level.is_empty()) {
				next_anchors.insert(destination->get_instance_id());
				if (!destination->is_inside_tree() || !destination->is_visible_in_tree() ||
						Math::is_zero_approx(destination->get_global_basis().determinant())) {
					destination = nullptr;
				}
			}
			if (!has_terrain_component(cell)) {
				destination = nullptr;
			}

			const ObjectID *mounted = standalone_component_instances.getptr(cell);
			Node3D *tile = mounted ? ObjectDB::get_instance<Node3D>(*mounted) : nullptr;
			if (tile && (!destination || tile->get_parent() != destination || tile->is_queued_for_deletion())) {
				if (Node *prior = tile->get_parent()) {
					prior->remove_child(tile);
				}
				tile->queue_free();
				standalone_component_instances.erase(cell);
				tile = nullptr;
			}
			if (destination) {
				Transform3D cell_transform;
				cell_transform.origin = Vector3(real_t(x) * cell_size, 0, real_t(z) * cell_size);
				if (destination != base) {
					cell_transform = destination->get_global_transform().affine_inverse() * terrain_transform * cell_transform;
				}
				if (!tile) {
					tile = _instantiate_standalone_component(cell);
					if (tile) {
						tile->set_transform(cell_transform);
						destination->add_child(tile, false, destination == base ? Node::INTERNAL_MODE_DISABLED : Node::INTERNAL_MODE_BACK);
						standalone_component_instances.insert(cell, tile->get_instance_id());
					}
				} else if (!tile->get_transform().is_equal_approx(cell_transform)) {
					tile->set_transform(cell_transform);
				}
			}
			const bool foliage_live = !level.is_empty() && tile != nullptr;
			if (foliage_live_cells.has(cell) != foliage_live) {
				set_foliage_cell_live(cell, foliage_live);
			}
		}
	}
	_update_standalone_level_anchors(std::move(next_anchors));
}

void CrimsonTerrain::_update_standalone_level_anchors(HashSet<ObjectID> p_anchors) {
	const Callable changed = callable_mp(this, &CrimsonTerrain::_queue_standalone_level_refresh);
	for (const ObjectID &anchor : p_anchors) {
		if (!standalone_level_anchors.has(anchor)) {
			if (Node3D *node = ObjectDB::get_instance<Node3D>(anchor)) {
				node->connect(SceneStringName(visibility_changed), changed);
			}
		}
	}
	for (const ObjectID &anchor : standalone_level_anchors) {
		if (!p_anchors.has(anchor)) {
			if (Node3D *node = ObjectDB::get_instance<Node3D>(anchor)) {
				node->disconnect(SceneStringName(visibility_changed), changed);
			}
		}
	}
	standalone_level_anchors = std::move(p_anchors);
	if (standalone_levels_connected && landscape_component_levels.is_empty()) {
		get_tree()->disconnect(SNAME("tree_changed"), changed);
		standalone_levels_connected = false;
	}
}

#ifdef TOOLS_ENABLED
void CrimsonTerrain::_refresh_editor_terrain_levels() {
	HashSet<ObjectID> anchors;
	HashSet<Vector2i> next_hidden;
	for (const KeyValue<Variant, Variant> &entry : landscape_component_levels) {
		const Node3D *owner = Object::cast_to<Node3D>(get_node_or_null(entry.value));
		if (owner) {
			anchors.insert(owner->get_instance_id());
		}
		if (!owner || !owner->is_visible_in_tree()) {
			next_hidden.insert(entry.key);
		}
	}
	_update_standalone_level_anchors(std::move(anchors));

	Vector<Vector2i> changed;
	for (const Vector2i &cell : next_hidden) {
		if (!editor_hidden_level_cells.has(cell)) {
			changed.push_back(cell);
		}
	}
	for (const Vector2i &cell : editor_hidden_level_cells) {
		if (!next_hidden.has(cell)) {
			changed.push_back(cell);
		}
	}
	editor_hidden_level_cells = std::move(next_hidden);
	bool residency_changed = false;
	for (const Vector2i &cell : changed) {
		residency_changed = residency_changed || (has_terrain_component(cell) && !hidden_overview_cells.has(cell));
		if (MeshInstance3D *const *preview = preview_cells.getptr(cell)) {
			(*preview)->set_visible(!editor_hidden_level_cells.has(cell));
		}
		_queue_overview_update(Rect2i(cell, Vector2i(1, 1)));
		const Vector2i first_chunk = cell * FOLIAGE_CHUNKS_PER_CELL;
		for (int z = 0; z < FOLIAGE_CHUNKS_PER_CELL; ++z) {
			for (int x = 0; x < FOLIAGE_CHUNKS_PER_CELL; ++x) {
				const Vector2i chunk = first_chunk + Vector2i(x, z);
				if (foliage_chunks.has(chunk)) {
					_queue_foliage_chunk(chunk);
				}
			}
		}
	}
	if (residency_changed) {
		emit_signal(SNAME("terrain_component_residency_changed"));
	}
}
#endif

void CrimsonTerrain::_detach_standalone_terrain_levels() {
#ifdef TOOLS_ENABLED
	editor_hidden_level_cells.clear();
#endif
	if (!standalone_levels_connected && standalone_level_anchors.is_empty()) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrain::_queue_standalone_level_refresh);
	if (standalone_levels_connected) {
		get_tree()->disconnect(SNAME("tree_changed"), changed);
		standalone_levels_connected = false;
	}
	standalone_levels_refresh_pending = false;
	for (const ObjectID &anchor : standalone_level_anchors) {
		if (Node3D *node = ObjectDB::get_instance<Node3D>(anchor)) {
			node->disconnect(SceneStringName(visibility_changed), changed);
		}
	}
	standalone_level_anchors.clear();

	for (const KeyValue<Variant, Variant> &entry : landscape_component_levels) {
		const Vector2i cell = entry.key;
		if (const ObjectID *mounted = standalone_component_instances.getptr(cell)) {
			if (Node3D *tile = ObjectDB::get_instance<Node3D>(*mounted)) {
				tile->queue_free();
			}
		}
		standalone_component_instances.erase(cell);
	}
}
