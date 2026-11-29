#include "crimson_terrain_raster.h"

#ifdef TOOLS_ENABLED

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/templates/hash_map.h"
#include "crimson_terrain.h"

#include <cstring>

namespace CrimsonTerrainRaster {
namespace {

constexpr int MAX_AXIS = CrimsonTerrain::MAX_CELLS_PER_AXIS * CrimsonTerrain::MAX_HEIGHT_SEGMENTS_PER_CELL + 1;

struct TileName {
	String stem;
	Vector2i coordinate;
	bool valid = false;
};

TileName parse_tile_name(const String &p_filename) {
	TileName result;
	const String basename = p_filename.get_basename();
	const int y_marker = basename.rfindn("_y");
	const int x_marker = basename.rfindn("_x", y_marker);
	if (x_marker < 1 || y_marker <= x_marker + 2) {
		return result;
	}
	const String x = basename.substr(x_marker + 2, y_marker - x_marker - 2);
	const String y = basename.substr(y_marker + 2);
	if (!x.is_valid_int() || !y.is_valid_int()) {
		return result;
	}
	const int64_t column = x.to_int();
	const int64_t row = y.to_int();
	if (column < INT32_MIN || column > INT32_MAX || row < INT32_MIN || row > INT32_MAX) {
		return result;
	}
	result.stem = basename.substr(0, x_marker);
	result.coordinate = Vector2i(column, row);
	result.valid = true;
	return result;
}

} // namespace

Error load_tiled(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, Samples &r_samples, String &r_message) {
	const TileName selection = parse_tile_name(p_path.get_file());
	if (!selection.valid) {
		r_message = TTR("Choose a tile named like landscape_x0_y0.png.");
		return ERR_INVALID_PARAMETER;
	}
	const String directory = p_path.get_base_dir();
	const String extension = p_path.get_extension().to_lower();
	HashMap<Vector2i, String> paths;
	Vector2i first = selection.coordinate;
	Vector2i last = selection.coordinate;
	for (const String &filename : DirAccess::get_files_at(directory)) {
		if (filename.get_extension().to_lower() != extension || !filename.begins_with(selection.stem)) {
			continue;
		}
		const TileName tile = parse_tile_name(filename);
		if (!tile.valid || tile.stem != selection.stem) {
			continue;
		}
		if (paths.has(tile.coordinate)) {
			r_message = TTR("More than one file has the same tile coordinate.");
			return ERR_FILE_CORRUPT;
		}
		first = first.min(tile.coordinate);
		last = last.max(tile.coordinate);
		paths.insert(tile.coordinate, directory.path_join(filename));
	}
	if (paths.is_empty()) {
		r_message = TTR("No matching tiles were found.");
		return ERR_FILE_NOT_FOUND;
	}

	Samples first_tile;
	Error error = load(p_path, p_kind, p_z_scale, p_flip_z, first_tile, r_message);
	if (error != OK) {
		return error;
	}
	const int64_t width = (int64_t(last.x) - first.x + 1) * first_tile.size.x;
	const int64_t height = (int64_t(last.y) - first.y + 1) * first_tile.size.y;
	if (width > MAX_AXIS || height > MAX_AXIS) {
		r_message = TTR("The combined tiles exceed the largest landscape grid.");
		return ERR_INVALID_PARAMETER;
	}
	PackedFloat32Array field;
	error = field.resize_initialized(width * height);
	if (error != OK) {
		r_message = TTR("There is not enough memory to merge the tiles.");
		return error;
	}
	float *destination = field.ptrw();
	for (const KeyValue<Vector2i, String> &entry : paths) {
		Samples tile = first_tile;
		if (entry.key != selection.coordinate) {
			error = load(entry.value, p_kind, p_z_scale, p_flip_z, tile, r_message);
			if (error != OK) {
				r_message = vformat(TTR("%s: %s"), entry.value.get_file(), r_message);
				return error;
			}
		}
		if (tile.size != first_tile.size) {
			r_message = vformat(TTR("%s does not match the other tile dimensions."), entry.value.get_file());
			return ERR_FILE_CORRUPT;
		}
		const Vector2i offset = (entry.key - first) * tile.size;
		const float *source = tile.values.ptr();
		for (int y = 0; y < tile.size.y; y++) {
			std::memcpy(destination + (int64_t(offset.y) + y) * width + offset.x,
					source + y * tile.size.x, tile.size.x * sizeof(float));
		}
	}
	r_samples.size = Vector2i(width, height);
	r_samples.values = field;
	return OK;
}

Error save_tiled(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, const Samples &p_samples, int p_tile_quads, const Vector<Vector2i> &p_cells, bool p_overwrite, String &r_message) {
	const Vector2i landscape_size = p_samples.size;
	const Vector2i quads = landscape_size - Vector2i(1, 1);
	if (p_cells.is_empty() || p_tile_quads < 1 || quads.x % p_tile_quads != 0 || quads.y % p_tile_quads != 0 ||
			p_samples.values.size() != int64_t(landscape_size.x) * landscape_size.y) {
		r_message = TTR("No complete components are available to export.");
		return ERR_INVALID_PARAMETER;
	}
	const Vector2i grid = quads / p_tile_quads;
	const String extension = p_path.get_extension().to_lower();
	const TileName selected_name = parse_tile_name(p_path.get_file());
	const String base = selected_name.valid ? p_path.get_base_dir().path_join(selected_name.stem) : p_path.get_basename();
	Samples tile;
	tile.size = Vector2i(p_tile_quads, p_tile_quads);
	const Error allocated = tile.values.resize(int64_t(p_tile_quads) * p_tile_quads);
	if (allocated != OK) {
		r_message = TTR("There is not enough memory to export a tile.");
		return allocated;
	}
	const float *source = p_samples.values.ptr();
	float *target = tile.values.ptrw();
	const Rect2i valid(Vector2i(), grid);
	const auto tile_path = [&](Vector2i p_cell) {
		const int output_row = p_flip_z ? grid.y - 1 - p_cell.y : p_cell.y;
		return vformat("%s_x%d_y%d.%s", base, p_cell.x, output_row, extension);
	};
	for (const Vector2i cell : p_cells) {
		const String filename = tile_path(cell);
		if (!p_overwrite && (FileAccess::exists(filename) || (extension != "png" && FileAccess::exists(filename.get_basename() + ".json")))) {
			r_message = TTR("Some tiles already exist. Replace them with this export?");
			return ERR_ALREADY_EXISTS;
		}
	}
	for (const Vector2i cell : p_cells) {
		if (!valid.has_point(cell)) {
			r_message = TTR("A selected component lies outside the landscape.");
			return ERR_INVALID_PARAMETER;
		}
		const String filename = tile_path(cell);
		const Vector2i corner = cell * p_tile_quads;
		for (int y = 0; y < p_tile_quads; y++) {
			std::memcpy(target + y * p_tile_quads, source + (corner.y + y) * landscape_size.x + corner.x,
					p_tile_quads * sizeof(float));
		}
		const Error written = save(filename, p_kind, p_z_scale, false, tile, r_message);
		if (written != OK) {
			r_message = vformat(TTR("%s: %s"), filename.get_file(), r_message);
			return written;
		}
	}
	return OK;
}

} // namespace CrimsonTerrainRaster

#endif // TOOLS_ENABLED
