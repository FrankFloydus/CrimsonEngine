#include "crimson_terrain.h"
#include "crimson_terrain_ground_material.h"
#include "crimson_terrain_mesh_geometry.h"

#include "core/config/engine.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_format_binary.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_node.h"
#include "editor/file_system/editor_file_system.h"
#include <optional>
#endif

#include <cstring>

namespace {
struct TerrainBakeCollisionCache {
	Vector<Vector3> vertices;
	Vector<int32_t> indices;
	Ref<ConcavePolygonShape3D> shape;
};

Ref<ConcavePolygonShape3D> create_baked_terrain_collision(const Ref<ArrayMesh> &p_mesh, TerrainBakeCollisionCache &r_cache) {
	if (p_mesh->get_surface_count() != 1 || p_mesh->surface_get_primitive_type(0) != Mesh::PRIMITIVE_TRIANGLES) {
		return p_mesh->create_trimesh_shape();
	}
	const uint64_t format = p_mesh->surface_get_format(0);
	if (!(format & Mesh::ARRAY_FORMAT_INDEX) ||
			(format & (Mesh::ARRAY_FLAG_USE_2D_VERTICES | Mesh::ARRAY_FLAG_USES_EMPTY_VERTEX_ARRAY | Mesh::ARRAY_FLAG_COMPRESS_ATTRIBUTES))) {
		return p_mesh->create_trimesh_shape();
	}
	const Array arrays = p_mesh->surface_get_arrays(0);
	if (arrays.size() != Mesh::ARRAY_MAX) {
		return p_mesh->create_trimesh_shape();
	}
	const Vector<Vector3> vertices = arrays[Mesh::ARRAY_VERTEX];
	const Vector<int32_t> indices = arrays[Mesh::ARRAY_INDEX];
	if (vertices.is_empty() || indices.is_empty() || indices.size() % 3 != 0) {
		return p_mesh->create_trimesh_shape();
	}

	// Keep one previous shape during the save. Filtered holes, unequal heights,
	// spacing and winding all change these arrays and require a new shape.
	if (r_cache.shape.is_valid() && vertices.size() == r_cache.vertices.size() && indices.size() == r_cache.indices.size() &&
			std::memcmp(vertices.ptr(), r_cache.vertices.ptr(), vertices.size() * sizeof(Vector3)) == 0 &&
			std::memcmp(indices.ptr(), r_cache.indices.ptr(), indices.size() * sizeof(int32_t)) == 0) {
		return r_cache.shape;
	}

	// Mesh::create_trimesh_shape() gets these snapped faces from TriangleMesh.
	// Preserve its coordinates and index order without building its query BVH.
	const int vertex_count = vertices.size();
	Vector<Vector3> snapped_vertices = vertices;
	Vector3 *snapped = snapped_vertices.ptrw();
	for (int i = 0; i < vertex_count; ++i) {
		snapped[i].snapf(0.0001);
	}
	Vector<Vector3> faces;
	ERR_FAIL_COND_V(faces.resize(indices.size()) != OK, Ref<ConcavePolygonShape3D>());
	Vector3 *face = faces.ptrw();
	for (int32_t index : indices) {
		if (index < 0 || index >= vertex_count) {
			return p_mesh->create_trimesh_shape();
		}
		*face++ = snapped[index];
	}
	Ref<ConcavePolygonShape3D> shape;
	shape.instantiate();
	shape->set_faces(faces);
	r_cache = { vertices, indices, shape };
	return shape;
}

Error bake_cell(const Ref<ArrayMesh> &p_mesh, const Ref<ArrayMesh> &p_collision, const Vector2i &p_cell, const String &p_path, ResourceUID::ID p_uid, TerrainBakeCollisionCache &r_collision_cache) {
	ERR_FAIL_COND_V(p_mesh.is_null() || p_collision.is_null(), ERR_INVALID_DATA);
	Ref<ConcavePolygonShape3D> shape;
	if (p_collision->get_surface_count() > 0) {
		shape = create_baked_terrain_collision(p_collision, r_collision_cache);
		ERR_FAIL_COND_V(shape.is_null(), ERR_INVALID_DATA);
	}

	Node3D *cell = memnew(Node3D);
	cell->set_name(vformat("Cell_%d_%d", p_cell.x, p_cell.y));

	MeshInstance3D *surface = memnew(MeshInstance3D);
	surface->set_name("Terrain");
	surface->set_mesh(p_mesh);
	cell->add_child(surface);
	surface->set_owner(cell);

	if (shape.is_valid()) {
		StaticBody3D *body = memnew(StaticBody3D);
		body->set_name("TerrainBody");
		cell->add_child(body);
		body->set_owner(cell);

		CollisionShape3D *collision = memnew(CollisionShape3D);
		collision->set_name("TerrainCollision");
		collision->set_shape(shape);
		body->add_child(collision);
		collision->set_owner(cell);
	}

	Ref<PackedScene> packed;
	packed.instantiate();
	const Error error = packed->pack(cell);
	memdelete(cell);
	if (error != OK) {
		return error;
	}
	if (shape.is_valid()) {
		// Each baked scene allocates its own local ID. The saver leaves the
		// shared temporary shape pathless because it only gets FLAG_COMPRESS.
		shape->set_scene_unique_id(String());
	}
	ResourceFormatSaverBinaryInstance saver;
	return saver.save(p_path, packed, ResourceSaver::FLAG_COMPRESS, p_uid);
}

struct TerrainBakeFile {
	String name;
	bool remove_only = false;
	bool backed_up = false;
	bool installed = false;
};

bool finish_terrain_bake(const String &p_storage, const String &p_stage, const Vector<TerrainBakeFile> &p_files, bool p_saved) {
	if (!p_saved) {
		bool restored = true;
		for (int i = p_files.size() - 1; i >= 0; i--) {
			const TerrainBakeFile &file = p_files[i];
			const String destination = p_storage.path_join(file.name);
			if (file.installed && DirAccess::remove_absolute(destination) != OK) {
				restored = false;
			}
			if (file.backed_up && DirAccess::rename_absolute(p_stage.path_join("previous_" + file.name), destination) != OK) {
				restored = false;
			}
		}
		if (!restored) {
			ERR_PRINT(vformat("Terrain save recovery files are in %s.", p_stage));
			return false;
		}
	}
	for (const TerrainBakeFile &file : p_files) {
		const String backup = p_stage.path_join("previous_" + file.name);
		const String staged_file = p_stage.path_join(file.name);
		if (FileAccess::exists(backup)) {
			DirAccess::remove_absolute(backup);
		}
		if (FileAccess::exists(staged_file)) {
			DirAccess::remove_absolute(staged_file);
		}
	}
	DirAccess::remove_absolute(p_stage.path_join(".gdignore"));
	return DirAccess::remove_absolute(p_stage) == OK;
}

struct TerrainSaveGuard {
	bool &active;
	explicit TerrainSaveGuard(bool &r_active) : active(r_active) { active = true; }
	~TerrainSaveGuard() { active = false; }
};
} // namespace

Error CrimsonTerrain::_save_distant_heightfield(const String &p_path, ResourceUID::ID p_uid) const {
	const int height_segments = get_height_segments_per_cell();
	const int coarse_segments = CrimsonTerrainMeshGeometry::coarse_quad_count(height_segments);
	const int width = cell_count.x * coarse_segments + 1;
	const int depth = cell_count.y * coarse_segments + 1;
	const int source_width = _sample_width();

	PackedFloat32Array samples;
	Error error = samples.resize(width * depth);
	ERR_FAIL_COND_V(error != OK, error);

	const float *source = heights.ptr();
	float *destination = samples.ptrw();
	for (int z = 0; z < depth; ++z) {
		const int fine_row = CrimsonTerrainMeshGeometry::map_coarse_sample(z, height_segments, coarse_segments);
		const float *row = source + fine_row * source_width;
		for (int x = 0; x < width; ++x) {
			*destination++ = row[CrimsonTerrainMeshGeometry::map_coarse_sample(x, height_segments, coarse_segments)];
		}
	}

	// Retain detailed samples along shared cell edges for exact near/distant stitching.
	const int source_depth = _sample_depth();
	PackedFloat32Array edge_x;
	PackedFloat32Array edge_z;
	error = edge_x.resize((cell_count.y + 1) * source_width);
	ERR_FAIL_COND_V(error != OK, error);
	error = edge_z.resize((cell_count.x + 1) * source_depth);
	ERR_FAIL_COND_V(error != OK, error);

	float *rows = edge_x.ptrw();
	for (int z = 0; z <= cell_count.y; ++z) {
		std::memcpy(rows + z * source_width, source + z * height_segments * source_width, source_width * sizeof(float));
	}
	float *columns = edge_z.ptrw();
	for (int x = 0; x <= cell_count.x; ++x) {
		for (int z = 0; z < source_depth; ++z) {
			*columns++ = source[z * source_width + x * height_segments];
		}
	}

	PackedByteArray slope_edge_x;
	PackedByteArray slope_edge_z;
	error = _make_auto_slope_edges(slope_edge_x, slope_edge_z);
	ERR_FAIL_COND_V(error != OK, error);
	const Ref<Image> image = Image::create_from_data(width, depth, false, Image::FORMAT_RF, samples.to_byte_array());
	_write_height_visibility(image);
	if (!inactive_terrain_components.is_empty()) {
		image->set_meta(SNAME("terrain_inactive_components"), get_inactive_terrain_components());
	}
	image->set_meta(SNAME("terrain_height_segments_per_cell"), height_segments);
	image->set_meta(SNAME("terrain_distant_segments_per_cell"), coarse_segments);
	image->set_meta(SNAME("terrain_landscape_quad_diagonal"), landscape_quad_diagonal);
	image->set_meta(SNAME("terrain_edge_x"), edge_x);
	image->set_meta(SNAME("terrain_edge_z"), edge_z);
	if (landscape_quad_diagonal || !inactive_terrain_components.is_empty()) {
		PackedVector3Array edge_normals_x;
		PackedVector3Array edge_normals_z;
		ERR_FAIL_COND_V(edge_normals_x.resize(edge_x.size()) != OK || edge_normals_z.resize(edge_z.size()) != OK, ERR_OUT_OF_MEMORY);
		Vector3 *row_normal = edge_normals_x.ptrw();
		Vector3 *column_normal = edge_normals_z.ptrw();
		const real_t step = real_t(cell_size) / height_segments;
		const HashSet<Vector2i> *inactive = inactive_terrain_components.is_empty() ? nullptr : &inactive_terrain_components;
		for (int z = 0; z < source_depth; z += height_segments) {
			for (int x = 0; x < source_width; ++x) {
				*row_normal++ = CrimsonTerrainMeshGeometry::sample_normal(source, source_width, source_depth, x, z, 1, step, landscape_quad_diagonal, inactive, height_segments);
			}
		}
		for (int x = 0; x < source_width; x += height_segments) {
			for (int z = 0; z < source_depth; ++z) {
				*column_normal++ = CrimsonTerrainMeshGeometry::sample_normal(source, source_width, source_depth, x, z, 1, step, landscape_quad_diagonal, inactive, height_segments);
			}
		}
		image->set_meta(SNAME("terrain_edge_normals_x"), edge_normals_x);
		image->set_meta(SNAME("terrain_edge_normals_z"), edge_normals_z);
	}
	image->set_meta(SNAME("terrain_slope_edge_x"), slope_edge_x);
	image->set_meta(SNAME("terrain_slope_edge_z"), slope_edge_z);
	_write_streaming_visual_lod(image);
	if (!paint_weights.is_empty()) {
		image->set_meta(SNAME("terrain_paint_weights"), paint_weights);
	}
	if (!paint_target_materials.is_empty() && !paint_target_maps.is_empty()) {
		_write_paint_target_state(image);
		if (!fine_paint_weights.is_empty()) {
			image->set_meta(SNAME("terrain_fine_paint_weights"), fine_paint_weights);
		}
	}
	ResourceFormatSaverBinaryInstance saver;
	return saver.save(p_path, image, ResourceSaver::FLAG_COMPRESS, p_uid);
}

Error CrimsonTerrain::save_terrain() {
	return _save_terrain(false);
}

Error CrimsonTerrain::bake_distant_terrain() {
	ERR_FAIL_COND_V_MSG(has_unsaved_changes(), ERR_BUSY, "Save the edited terrain before generating its distant heightfield.");
	return _save_terrain(true);
}

#ifdef TOOLS_ENABLED
static void remove_empty_terrain_storage(const String &p_directory) {
	if (!p_directory.is_empty() && DirAccess::remove_absolute(p_directory) != OK) {
		ERR_PRINT(vformat("Terrain save recovery files are in %s.", p_directory));
	}
}

static Error reserve_terrain_storage(const String &p_scene, const String &p_previous, String &r_storage) {
	ERR_FAIL_COND_V(!p_scene.is_empty() && !p_scene.begins_with("res://"), ERR_INVALID_PARAMETER);
	const String base = p_scene.is_empty() ? "res://world/untitled_terrain" : p_scene.get_basename() + "_terrain";
	if (p_scene.is_empty()) {
		const Error create_parent = DirAccess::make_dir_recursive_absolute(base.get_base_dir());
		if (create_parent != OK) {
			return create_parent;
		}
	}
	const String previous = p_previous.simplify_path();
	for (int suffix = 1;; suffix++) {
		const String storage = suffix == 1 ? base : vformat("%s_%d", base, suffix);
		if (storage == previous) {
			continue;
		}
		const Error error = DirAccess::make_dir_absolute(storage);
		if (error == OK) {
			r_storage = storage;
			return OK;
		}
		if (error != ERR_ALREADY_EXISTS || (!DirAccess::dir_exists_absolute(storage) && !FileAccess::exists(storage))) {
			return error;
		}
	}
}

static void scan_saved_terrain_files() {
	if (Engine::get_singleton()->is_editor_hint() && EditorFileSystem::get_singleton()) {
		callable_mp(EditorFileSystem::get_singleton(), &EditorFileSystem::scan_changes).call_deferred();
	}
}

bool CrimsonTerrain::_needs_terrain_storage() const {
	// Existing scenes may have stored this default implicitly. Loading their
	// heightfield identifies that store as already owned by this terrain.
	return saved_cell_count == Vector2i() && (storage_path.is_empty() || storage_path == DEFAULT_STORAGE_PATH) && _has_height_data();
}

Error CrimsonTerrain::_save_terrain_to_new_storage(bool p_foliage_only) {
	String scene_path;
	if (EditorNode *editor = EditorNode::get_singleton()) {
		if (Node *scene = editor->get_edited_scene()) {
			if (scene == this || scene->is_ancestor_of(this)) {
				scene_path = scene->get_scene_file_path();
			}
		}
	}
	const String previous_storage = storage_path;
	String new_storage;
	const Error reserve = reserve_terrain_storage(scene_path, previous_storage, new_storage);
	if (reserve != OK) {
		return reserve;
	}
	storage_path = new_storage;
	TerrainSceneSave bake;
	bake.copy = !p_foliage_only;
	const Error error = _save_terrain(false, p_foliage_only, &bake);
	if (error == OK && bake.saved_data != 0) {
		bake.finish(true);
		_apply_terrain_save_result(bake.saved_data);
	} else {
		storage_path = previous_storage;
		remove_empty_terrain_storage(new_storage);
	}
	return error;
}

Error CrimsonTerrain::_prepare_editor_scene_save(EditorNode &p_editor) {
	CrimsonTerrain *serialized = Object::cast_to<CrimsonTerrain>(p_editor.get_scene_save_serialized_node(this));
	if (!serialized) {
		return OK;
	}
	const bool branch = serialized != this;
	const bool fresh_storage = !p_editor.get_scene_save_copy_target().is_empty() || _needs_terrain_storage();
	if (fresh_storage && !p_editor.is_scene_save_copy_owner(this)) {
		return OK;
	}
	if (p_editor.is_saving_detached_scene_copy()) {
		// The asset copy never enters the editor tree. Hydrate its saved data
		// only after excluding terrain owned by an external scene instance.
		_load_heightfield();
		if (!_has_height_data()) {
			return ERR_FILE_CORRUPT;
		}
		_load_foliage();
	}
	TerrainSceneSave bake;
	bake.copy = fresh_storage;
	String new_storage;
	const String previous_storage = storage_path;
	const String previous_material_path = preview_material.is_valid() ? preview_material->get_path() : String();
	if (fresh_storage) {
		const Error reserve = reserve_terrain_storage(p_editor.get_scene_save_destination(), previous_storage, new_storage);
		if (reserve != OK) {
			return reserve;
		}
		storage_path = new_storage;
	}
	const Error error = _save_terrain(false, false, &bake);
	if (error != OK) {
		storage_path = previous_storage;
		remove_empty_terrain_storage(new_storage);
	} else if (bake.saved_data != 0) {
		if (branch) {
			// The detached clone has only serialized properties. Bake the live
			// source without turning its pending edits into a saved undo state.
			serialized->storage_path = storage_path;
			storage_path = previous_storage;
			if (preview_material.is_valid()) {
				preview_material->set_path_cache(previous_material_path);
			}
		}
		p_editor.add_scene_save_completion([terrain_id = get_instance_id(), bake = std::move(bake), new_storage, previous_storage, previous_material_path, branch](bool p_saved) {
			const bool finished = bake.finish(p_saved);
			if (branch) {
				if (p_saved) {
					scan_saved_terrain_files();
				}
			} else {
				if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(ObjectDB::get_instance(terrain_id))) {
					if (p_saved) {
						terrain->_apply_terrain_save_result(bake.saved_data);
					} else {
						terrain->storage_path = previous_storage;
						if (terrain->preview_material.is_valid()) {
							terrain->preview_material->set_path_cache(previous_material_path);
						}
					}
				}
			}
			if (!p_saved && finished) {
				remove_empty_terrain_storage(new_storage);
			}
		});
	}
	return error;
}
#endif

Error CrimsonTerrain::_save_terrain(bool p_distant_only, bool p_foliage_only, TerrainSceneSave *r_scene_save) {
	ERR_FAIL_COND_V(!p_foliage_only && !Engine::get_singleton()->is_editor_hint(), ERR_UNAVAILABLE);
	ERR_FAIL_COND_V(!p_foliage_only && !_has_height_data(), ERR_UNCONFIGURED);
	if (terrain_save_in_progress) {
		return ERR_BUSY;
	}
#ifdef TOOLS_ENABLED
	if (!r_scene_save && !p_distant_only && Engine::get_singleton()->is_editor_hint() && (!p_foliage_only || foliage_dirty) && _needs_terrain_storage()) {
		return _save_terrain_to_new_storage(p_foliage_only);
	}
#endif
	const bool copy = r_scene_save && r_scene_save->copy;
	const bool save_detailed = !p_foliage_only && !p_distant_only && (copy || !dirty_cells.is_empty());
	const bool save_heightfield = save_detailed || (!p_foliage_only && !p_distant_only && (paint_target_state_dirty || height_edit_layers_dirty));
	const bool save_ground = !p_foliage_only && !p_distant_only && (save_detailed || paint_palette_dirty);
	// Material bindings live in the scene and ground material. Only terrain or
	// paint data changes invalidate the distant heightfield's paint payload.
	const bool save_streaming_paint = !paint_target_materials.is_empty() && save_heightfield;
	const bool save_distant = !p_foliage_only && (p_distant_only || save_detailed || save_streaming_paint || !FileAccess::exists(get_distant_heightfield_path()));
	const bool save_foliage_data = !p_distant_only && (copy || foliage_dirty);
	if (!save_ground && !save_heightfield && !save_distant && !save_foliage_data) {
		return OK;
	}
	ERR_FAIL_COND_V_MSG(!storage_path.begins_with("res://") || storage_path.length() <= 6 || storage_path.contains(".."),
			ERR_INVALID_PARAMETER, "Terrain requires a project storage folder.");

	const TerrainSaveGuard guard(terrain_save_in_progress);
	Vector<Vector2i> cells_to_save;
	if (copy) {
		// Copy authored cells even when their editor previews are unloaded.
		for (int z = 0; z < cell_count.y; ++z) {
			for (int x = 0; x < cell_count.x; ++x) {
				const Vector2i cell(x, z);
				if (has_terrain_component(cell)) {
					cells_to_save.push_back(cell);
				}
			}
		}
	} else if (save_detailed) {
		for (const Vector2i &cell : dirty_cells) {
			cells_to_save.push_back(cell);
		}
	}
#ifdef TOOLS_ENABLED
	std::optional<EditorProgress> progress;
	if (EditorNode::get_singleton() && (cells_to_save.size() > 8 || save_distant)) {
		progress.emplace(vformat("crimson_terrain_save_%d", uint64_t(get_instance_id())), TTR("Saving Terrain"), cells_to_save.size() + 3);
		progress->step(TTR("Preparing terrain files"), 0, true);
	}
#endif

	// Write all changed resources first. Previous files stay recoverable if replacement fails.
	const String stage = storage_path.path_join(vformat(".bake-%d-%d", OS::get_singleton()->get_process_id(), Time::get_singleton()->get_ticks_usec()));
	Error error = DirAccess::make_dir_recursive_absolute(stage);
	ERR_FAIL_COND_V(error != OK, error);
	const String ignore_path = stage.path_join(".gdignore");
	{
		const Ref<FileAccess> ignore = FileAccess::open(ignore_path, FileAccess::WRITE, &error);
		ERR_FAIL_COND_V(error != OK, error);
	}
	const auto target_uid = [&](const String &p_name) {
		const String path = storage_path.path_join(p_name);
		const ResourceUID::ID existing = FileAccess::exists(path) ? ResourceLoader::get_resource_uid(path) : ResourceUID::INVALID_ID;
		return existing != ResourceUID::INVALID_ID ? existing : ResourceUID::get_singleton()->create_id_for_path(path);
	};

	Vector<TerrainBakeFile> files;
	String previous_ground_path;
	bool staged_ground = false;
	if (save_foliage_data) {
		files.push_back({ "foliage.res" });
		error = _write_foliage(stage.path_join("foliage.res"), target_uid("foliage.res"));
	}
	if (save_ground && error == OK) {
		const Ref<ShaderMaterial> &ground_material = _get_ground_material();
		const String ground_path = storage_path.path_join(CRIMSON_GROUND_MATERIAL_FILE);
		previous_ground_path = ground_material->get_path();
		if (paint_palette_dirty || previous_ground_path != ground_path || !FileAccess::exists(ground_path)) {
			// Store one material for the whole terrain instead of copying the
			// soil texture into every individual packed cell.
			files.push_back({ CRIMSON_GROUND_MATERIAL_FILE });
			ResourceFormatSaverBinaryInstance saver;
			error = saver.save(stage.path_join(CRIMSON_GROUND_MATERIAL_FILE), ground_material, ResourceSaver::FLAG_COMPRESS, target_uid(CRIMSON_GROUND_MATERIAL_FILE));
			if (error == OK) {
				ground_material->set_path_cache(ground_path);
				staged_ground = true;
			}
		}
	}
	if (save_heightfield && error == OK) {
		TerrainBakeCollisionCache collision_cache;
		for (int index = 0; index < cells_to_save.size(); ++index) {
#ifdef TOOLS_ENABLED
			if (progress && index % 8 == 0) {
				progress->step(vformat(TTR("Baking tile %d of %d"), index + 1, cells_to_save.size()), index);
			}
#endif
			const Vector2i cell = cells_to_save[index];
			if (!has_terrain_component(cell)) {
				continue;
			}
			const String name = get_cell_scene_path(cell).get_file();
			files.push_back({ name });
			const Ref<ArrayMesh> mesh = _make_tile_mesh(cell);
			const Ref<Image> fine_paint_mask = _make_fine_paint_mask(cell);
			if (mesh.is_valid() && fine_paint_mask.is_valid()) {
				mesh->set_meta(SNAME("terrain_fine_paint_mask"), fine_paint_mask);
			}
			if (mesh.is_valid()) {
				const Ref<Image> slope_mask = _make_auto_slope_mask(cell);
				if (slope_mask.is_valid()) {
					mesh->set_meta(SNAME("terrain_slope_mask"), slope_mask);
				}
			}
			const Ref<ArrayMesh> collision = !visibility_composed_vertices.is_empty() && has_height_visibility_at_cell(cell) ? _make_tile_mesh(cell, true) : mesh;
			error = bake_cell(mesh, collision, cell, stage.path_join(name), target_uid(name), collision_cache);
			if (error != OK) {
				break;
			}
		}
		if (error == OK) {
#ifdef TOOLS_ENABLED
			if (progress) {
				progress->step(TTR("Writing the heightfield"), cells_to_save.size(), true);
			}
#endif
			files.push_back({ "heightfield.res" });
			const Ref<Image> source = Image::create_from_data(_sample_width(), _sample_depth(), false, Image::FORMAT_RF, heights.to_byte_array());
			_write_height_visibility(source);
			source->set_meta(SNAME("terrain_height_segments_per_cell"), get_height_segments_per_cell());
			source->set_meta(SNAME("terrain_landscape_quad_diagonal"), landscape_quad_diagonal);
			if (height_edit_layers.is_enabled()) {
				source->set_meta(SNAME("terrain_height_edit_layers"), get_height_edit_layer_state());
			}
			if (!paint_weights.is_empty()) {
				source->set_meta(SNAME("terrain_paint_weights"), paint_weights);
			}
			if (!fine_paint_weights.is_empty()) {
				source->set_meta(SNAME("terrain_fine_paint_weights"), fine_paint_weights);
				source->set_meta(SNAME("terrain_legacy_paint_weights"), legacy_paint_weights);
			}
			_write_paint_target_state(source);
			ResourceFormatSaverBinaryInstance saver;
			error = saver.save(stage.path_join("heightfield.res"), source, ResourceSaver::FLAG_COMPRESS, target_uid("heightfield.res"));
		}
		if (error == OK && !copy) {
			// Undoing a saved extension retires only cell scenes outside the restored footprint.
			for (int z = 0; z < saved_cell_count.y; ++z) {
				for (int x = 0; x < saved_cell_count.x; ++x) {
					if (!has_terrain_component(Vector2i(x, z))) {
						files.push_back({ vformat("cell_%d_%d.scn", x, z), true });
					}
				}
			}
		}
	}

	if (save_distant && error == OK) {
#ifdef TOOLS_ENABLED
		if (progress) {
			progress->step(TTR("Writing distant terrain"), cells_to_save.size() + 1, true);
		}
#endif
		const String name = get_distant_heightfield_path().get_file();
		files.push_back({ name });
		error = _save_distant_heightfield(stage.path_join(name), target_uid(name));
	}
	if (error == OK) {
#ifdef TOOLS_ENABLED
		if (progress) {
			progress->step(TTR("Updating terrain files"), cells_to_save.size() + 2, true);
		}
#endif
		for (TerrainBakeFile &file : files) {
			const String destination = storage_path.path_join(file.name);
			if (FileAccess::exists(destination)) {
				error = DirAccess::rename_absolute(destination, stage.path_join("previous_" + file.name));
				if (error != OK) {
					break;
				}
				file.backed_up = true;
			}
			if (file.remove_only) {
				continue;
			}
			error = DirAccess::rename_absolute(stage.path_join(file.name), destination);
			if (error != OK) {
				break;
			}
			file.installed = true;
		}
	}

	if (error != OK) {
		if (staged_ground) {
			preview_material->set_path_cache(previous_ground_path);
		}
		finish_terrain_bake(storage_path, stage, files, false);
		return error;
	}

	const int saved_data = (save_ground ? SAVED_TERRAIN_GROUND : 0) |
			(save_heightfield ? SAVED_TERRAIN_HEIGHTFIELD : 0) | (save_foliage_data ? SAVED_TERRAIN_FOLIAGE : 0) |
			(save_distant ? SAVED_TERRAIN_DISTANT : 0);
	if (r_scene_save) {
		// Retain the old sidecars until the scene commits its corresponding layout.
		r_scene_save->saved_data = saved_data;
		r_scene_save->finish = [storage = storage_path, stage, files = std::move(files)](bool p_saved) {
			return finish_terrain_bake(storage, stage, files, p_saved);
		};
	} else {
		finish_terrain_bake(storage_path, stage, files, true);
		_apply_terrain_save_result(saved_data);
	}
	return OK;
}

void CrimsonTerrain::_apply_terrain_save_result(int p_saved_data) {
#ifdef TOOLS_ENABLED
	scan_saved_terrain_files();
#endif
	if (p_saved_data & SAVED_TERRAIN_FOLIAGE) {
		foliage_dirty = false;
	}
	if (p_saved_data & SAVED_TERRAIN_HEIGHTFIELD) {
		paint_target_state_dirty = false;
		height_edit_layers_dirty = false;
	}
	if (p_saved_data & SAVED_TERRAIN_GROUND) {
		_mark_saved();
	} else if (p_saved_data & (SAVED_TERRAIN_HEIGHTFIELD | SAVED_TERRAIN_FOLIAGE)) {
		emit_signal(SNAME("terrain_edited"));
	}
}
