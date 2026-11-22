#include "crimson_terrain.h"

#include "core/config/engine.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_saver.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"

namespace {
Error bake_cell(const Ref<ArrayMesh> &p_mesh, const Vector2i &p_cell, const String &p_path) {
	ERR_FAIL_COND_V(p_mesh.is_null(), ERR_INVALID_DATA);
	const Ref<ConcavePolygonShape3D> shape = p_mesh->create_trimesh_shape();
	ERR_FAIL_COND_V(shape.is_null(), ERR_INVALID_DATA);

	Node3D *cell = memnew(Node3D);
	cell->set_name(vformat("Cell_%d_%d", p_cell.x, p_cell.y));

	MeshInstance3D *surface = memnew(MeshInstance3D);
	surface->set_name("Terrain");
	surface->set_mesh(p_mesh);
	cell->add_child(surface);
	surface->set_owner(cell);

	StaticBody3D *body = memnew(StaticBody3D);
	body->set_name("TerrainBody");
	cell->add_child(body);
	body->set_owner(cell);

	CollisionShape3D *collision = memnew(CollisionShape3D);
	collision->set_name("TerrainCollision");
	collision->set_shape(shape);
	body->add_child(collision);
	collision->set_owner(cell);

	Ref<PackedScene> packed;
	packed.instantiate();
	const Error error = packed->pack(cell);
	memdelete(cell);
	return error == OK ? ResourceSaver::save(packed, p_path, ResourceSaver::FLAG_COMPRESS) : error;
}

struct TerrainBakeFile {
	String name;
	bool remove_only = false;
	bool backed_up = false;
	bool installed = false;
};
} // namespace

Error CrimsonTerrain::save_terrain() {
	ERR_FAIL_COND_V(!Engine::get_singleton()->is_editor_hint(), ERR_UNAVAILABLE);
	ERR_FAIL_COND_V(!has_terrain(), ERR_UNCONFIGURED);
	if (!has_unsaved_changes()) {
		return OK;
	}
	ERR_FAIL_COND_V_MSG(!storage_path.begins_with("res://") || storage_path.length() <= 6 || storage_path.contains(".."),
			ERR_INVALID_PARAMETER, "Terrain requires a project storage folder.");

	// Write all changed resources first. Previous files stay recoverable if replacement fails.
	const String stage = storage_path.path_join(vformat(".bake-%d-%d", OS::get_singleton()->get_process_id(), Time::get_singleton()->get_ticks_usec()));
	Error error = DirAccess::make_dir_recursive_absolute(stage);
	ERR_FAIL_COND_V(error != OK, error);

	Vector<TerrainBakeFile> files;
	for (const Vector2i &cell : dirty_cells) {
		const String name = get_cell_scene_path(cell).get_file();
		files.push_back({ name });
		error = bake_cell(_make_tile_mesh(cell), cell, stage.path_join(name));
		if (error != OK) {
			break;
		}
	}
	if (error == OK) {
		files.push_back({ "heightfield.res" });
		const Ref<Image> source = Image::create_from_data(_sample_width(), _sample_depth(), false, Image::FORMAT_RF, heights.to_byte_array());
		error = ResourceSaver::save(source, stage.path_join("heightfield.res"), ResourceSaver::FLAG_COMPRESS);
	}

	if (error == OK) {
		// Undoing a saved extension retires only the previously authored cell scenes
		// outside the restored footprint, using the same rollback as replaced files.
		for (int z = 0; z < saved_cell_count.y; ++z) {
			for (int x = 0; x < saved_cell_count.x; ++x) {
				if (!_is_valid_cell(Vector2i(x, z))) {
					files.push_back({ vformat("cell_%d_%d.scn", x, z), true });
				}
			}
		}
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

	bool restored = true;
	if (error != OK) {
		for (int i = files.size() - 1; i >= 0; i--) {
			const TerrainBakeFile &file = files[i];
			const String destination = storage_path.path_join(file.name);
			if (file.installed && DirAccess::remove_absolute(destination) != OK) {
				restored = false;
			}
			if (file.backed_up && DirAccess::rename_absolute(stage.path_join("previous_" + file.name), destination) != OK) {
				restored = false;
			}
		}
	}
	if (!restored) {
		ERR_PRINT(vformat("Terrain save recovery files are in %s.", stage));
		return error;
	}
	for (const TerrainBakeFile &file : files) {
		const String backup = stage.path_join("previous_" + file.name);
		const String staged_file = stage.path_join(file.name);
		if (FileAccess::exists(backup)) {
			DirAccess::remove_absolute(backup);
		}
		if (FileAccess::exists(staged_file)) {
			DirAccess::remove_absolute(staged_file);
		}
	}
	DirAccess::remove_absolute(stage);

	if (error == OK) {
		_mark_saved();
	}
	return error;
}
