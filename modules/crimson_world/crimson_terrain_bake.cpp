#include "crimson_terrain.h"
#include "crimson_terrain_ground_material.h"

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

#include <cstring>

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

Error CrimsonTerrain::_save_distant_heightfield(const String &p_path) const {
	static_assert(SEGMENTS_PER_CELL % DISTANT_SEGMENTS_PER_CELL == 0);
	constexpr int stride = SEGMENTS_PER_CELL / DISTANT_SEGMENTS_PER_CELL;
	const int width = cell_count.x * DISTANT_SEGMENTS_PER_CELL + 1;
	const int depth = cell_count.y * DISTANT_SEGMENTS_PER_CELL + 1;
	const int source_width = _sample_width();

	PackedFloat32Array samples;
	Error error = samples.resize(width * depth);
	ERR_FAIL_COND_V(error != OK, error);

	const float *source = heights.ptr();
	float *destination = samples.ptrw();
	for (int z = 0; z < depth; ++z) {
		const float *row = source + z * stride * source_width;
		for (int x = 0; x < width; ++x) {
			*destination++ = row[x * stride];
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
		std::memcpy(rows + z * source_width, source + z * SEGMENTS_PER_CELL * source_width, source_width * sizeof(float));
	}
	float *columns = edge_z.ptrw();
	for (int x = 0; x <= cell_count.x; ++x) {
		for (int z = 0; z < source_depth; ++z) {
			*columns++ = source[z * source_width + x * SEGMENTS_PER_CELL];
		}
	}

	const Ref<Image> image = Image::create_from_data(width, depth, false, Image::FORMAT_RF, samples.to_byte_array());
	image->set_meta(SNAME("terrain_edge_x"), edge_x);
	image->set_meta(SNAME("terrain_edge_z"), edge_z);
	if (!paint_weights.is_empty()) {
		image->set_meta(SNAME("terrain_paint_weights"), paint_weights);
	}
	return ResourceSaver::save(image, p_path, ResourceSaver::FLAG_COMPRESS);
}

Error CrimsonTerrain::save_terrain() {
	return _save_terrain(false);
}

Error CrimsonTerrain::bake_distant_terrain() {
	ERR_FAIL_COND_V_MSG(has_unsaved_changes(), ERR_BUSY, "Save the edited terrain before generating its distant heightfield.");
	return _save_terrain(true);
}

Error CrimsonTerrain::_save_terrain(bool p_distant_only) {
	ERR_FAIL_COND_V(!Engine::get_singleton()->is_editor_hint(), ERR_UNAVAILABLE);
	ERR_FAIL_COND_V(!_has_height_data(), ERR_UNCONFIGURED);
	const bool save_detailed = !p_distant_only && !dirty_cells.is_empty();
	const bool save_ground = !p_distant_only && (save_detailed || paint_palette_dirty);
	const bool save_distant = p_distant_only || save_detailed || !FileAccess::exists(get_distant_heightfield_path());
	if (!save_ground && !save_distant) {
		return OK;
	}
	ERR_FAIL_COND_V_MSG(!storage_path.begins_with("res://") || storage_path.length() <= 6 || storage_path.contains(".."),
			ERR_INVALID_PARAMETER, "Terrain requires a project storage folder.");

	// Write all changed resources first. Previous files stay recoverable if replacement fails.
	const String stage = storage_path.path_join(vformat(".bake-%d-%d", OS::get_singleton()->get_process_id(), Time::get_singleton()->get_ticks_usec()));
	Error error = DirAccess::make_dir_recursive_absolute(stage);
	ERR_FAIL_COND_V(error != OK, error);

	Vector<TerrainBakeFile> files;
	String previous_ground_path;
	bool staged_ground = false;
	if (save_ground) {
		const Ref<ShaderMaterial> &ground_material = _get_ground_material();
		const String ground_path = storage_path.path_join(CRIMSON_GROUND_MATERIAL_FILE);
		previous_ground_path = ground_material->get_path();
		if (paint_palette_dirty || previous_ground_path != ground_path || !FileAccess::exists(ground_path)) {
			// Store one material for the whole terrain instead of copying the
			// soil texture into every individual packed cell.
			files.push_back({ CRIMSON_GROUND_MATERIAL_FILE });
			error = ResourceSaver::save(ground_material, stage.path_join(CRIMSON_GROUND_MATERIAL_FILE), ResourceSaver::FLAG_COMPRESS);
			if (error == OK) {
				ground_material->set_path_cache(ground_path);
				staged_ground = true;
			}
		}
	}
	if (save_detailed && error == OK) {
		for (const Vector2i &cell : dirty_cells) {
			const String name = get_cell_scene_path(cell).get_file();
			files.push_back({ name });
			const Ref<ArrayMesh> mesh = _make_tile_mesh(cell);
			const Ref<Image> fine_paint_mask = _make_fine_paint_mask(cell);
			if (mesh.is_valid() && fine_paint_mask.is_valid()) {
				mesh->set_meta(SNAME("terrain_fine_paint_mask"), fine_paint_mask);
			}
			error = bake_cell(mesh, cell, stage.path_join(name));
			if (error != OK) {
				break;
			}
		}
		if (error == OK) {
			files.push_back({ "heightfield.res" });
			const Ref<Image> source = Image::create_from_data(_sample_width(), _sample_depth(), false, Image::FORMAT_RF, heights.to_byte_array());
			if (!paint_weights.is_empty()) {
				source->set_meta(SNAME("terrain_paint_weights"), paint_weights);
			}
			if (!fine_paint_weights.is_empty()) {
				source->set_meta(SNAME("terrain_fine_paint_weights"), fine_paint_weights);
				source->set_meta(SNAME("terrain_legacy_paint_weights"), legacy_paint_weights);
			}
			error = ResourceSaver::save(source, stage.path_join("heightfield.res"), ResourceSaver::FLAG_COMPRESS);
		}
		if (error == OK) {
			// Undoing a saved extension retires only cell scenes outside the restored footprint.
			for (int z = 0; z < saved_cell_count.y; ++z) {
				for (int x = 0; x < saved_cell_count.x; ++x) {
					if (!_is_valid_cell(Vector2i(x, z))) {
						files.push_back({ vformat("cell_%d_%d.scn", x, z), true });
					}
				}
			}
		}
	}

	if (save_distant && error == OK) {
		const String name = get_distant_heightfield_path().get_file();
		files.push_back({ name });
		error = _save_distant_heightfield(stage.path_join(name));
	}
	if (error == OK) {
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
		if (staged_ground) {
			preview_material->set_path_cache(previous_ground_path);
		}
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

	if (error == OK && save_ground) {
		_mark_saved();
	}
	return error;
}
