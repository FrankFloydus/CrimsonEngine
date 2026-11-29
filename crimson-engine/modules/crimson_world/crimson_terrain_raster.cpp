#include "crimson_terrain_raster.h"

#ifdef TOOLS_ENABLED

#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/string/translation.h"
#include "crimson_terrain.h"
#include "drivers/png/png_driver_common.h"

#include <cstring>

namespace CrimsonTerrainRaster {
namespace {

constexpr int HEIGHT_MIDPOINT = 32768;
constexpr int MAX_HEIGHT_SAMPLE = 65535;
constexpr int WEIGHT_RANGE = 255;
// The largest grid that can be edited on a CrimsonTerrain.
constexpr int MAX_RASTER_AXIS = CrimsonTerrain::MAX_CELLS_PER_AXIS * CrimsonTerrain::MAX_HEIGHT_SEGMENTS_PER_CELL + 1;

bool valid_size(Vector2i p_size) {
	return p_size.x > 0 && p_size.y > 0 && p_size.x <= MAX_RASTER_AXIS && p_size.y <= MAX_RASTER_AXIS;
}

bool valid_scale(real_t p_z_scale) {
	return Math::is_finite(p_z_scale) && p_z_scale > 0.0;
}

Error read_raw(FileAccess &p_file, const String &p_path, int p_bits, Vector2i &r_size, Vector<uint8_t> &r_bytes, String &r_message, Vector2i p_raw_size) {
	const uint64_t byte_count = p_file.get_length();
	const String sidecar = p_path.get_basename() + ".json";
	if (p_raw_size != Vector2i()) {
		r_size = p_raw_size;
	} else if (FileAccess::exists(sidecar)) {
		const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(sidecar));
		if (parsed.get_type() != Variant::DICTIONARY) {
			r_message = TTR("The RAW file's JSON metadata is invalid.");
			return ERR_FILE_CORRUPT;
		}
		const Dictionary metadata = parsed;
		const double width = metadata.get("width", 0);
		const double height = metadata.get("height", 0);
		const double depth = metadata.get("bpp", metadata.get("bbp", 0));
		if (!Math::is_finite(width) || !Math::is_finite(height) || width < 1 || width > MAX_RASTER_AXIS || height < 1 || height > MAX_RASTER_AXIS || Math::floor(width) != width || Math::floor(height) != height || depth != p_bits) {
			r_message = vformat(TTR("RAW metadata needs whole-number width and height and a bit depth of %d."), p_bits);
			return ERR_FILE_CORRUPT;
		}
		r_size = Vector2i(int(width), int(height));
	} else if (p_path.get_extension().to_lower() != "raw" && byte_count % (p_bits / 8) == 0) {
		const uint64_t samples = byte_count / (p_bits / 8);
		const uint64_t dimension = Math::sqrt(double(samples));
		if (dimension <= MAX_RASTER_AXIS && dimension * dimension == samples) {
			r_size = Vector2i(dimension, dimension);
		}
	}
	if (!valid_size(r_size)) {
		r_message = TTR("Supply a matching .json file for RAW data or rectangular R16 or R8 data.");
		return ERR_FILE_CORRUPT;
	}
	if (byte_count != uint64_t(r_size.x) * r_size.y * (p_bits / 8)) {
		r_message = TTR("The RAW file length does not match its declared resolution.");
		return ERR_FILE_CORRUPT;
	}
	const Error error = r_bytes.resize(byte_count);
	if (error != OK) {
		r_message = TTR("The map is too large to load into memory.");
		return error;
	}
	if (p_file.get_buffer(r_bytes.ptrw(), byte_count) != byte_count) {
		r_message = TTR("The RAW file ended before all samples were read.");
		return ERR_FILE_CORRUPT;
	}
	return OK;
}

bool accepts_extension(const String &p_extension, Kind p_kind) {
	return p_extension == "png" || p_extension == "raw" || p_extension == (p_kind == HEIGHTMAP ? "r16" : "r8");
}

float bilerp_packed(float p_upper_left, float p_upper_right, float p_lower_left, float p_lower_right, float p_x, float p_y) {
	// Each interpolation in Landscape's unsigned grid returns an integer.
	const float upper = Math::floor(Math::lerp(p_upper_left, p_upper_right, p_x));
	const float lower = Math::floor(Math::lerp(p_lower_left, p_lower_right, p_x));
	return Math::floor(Math::lerp(upper, lower, p_y));
}

float bilerp_packed_height(float p_h00, float p_h10, float p_h01, float p_h11, float p_x, float p_y) {
	constexpr float units_per_metre = 128.0f;
	constexpr float min_height = -HEIGHT_MIDPOINT / units_per_metre;
	constexpr float max_height = (MAX_HEIGHT_SAMPLE - HEIGHT_MIDPOINT) / units_per_metre;
	const float corners[] = { p_h00, p_h10, p_h01, p_h11 };
	float encoded[4];
	float residual[4];
	for (int i = 0; i < 4; ++i) {
		if (corners[i] < min_height || corners[i] > max_height) {
			return Math::lerp(Math::lerp(p_h00, p_h10, p_x), Math::lerp(p_h01, p_h11, p_x), p_y);
		}
		encoded[i] = Math::round(corners[i] * units_per_metre + HEIGHT_MIDPOINT);
		residual[i] = corners[i] - (encoded[i] - HEIGHT_MIDPOINT) / units_per_metre;
	}
	const float result = (bilerp_packed(encoded[0], encoded[1], encoded[2], encoded[3], p_x, p_y) - HEIGHT_MIDPOINT) / units_per_metre;
	// Existing Crimson terrain can contain offsets smaller than one height unit.
	return result + Math::lerp(Math::lerp(residual[0], residual[1], p_x), Math::lerp(residual[2], residual[3], p_x), p_y);
}

} // namespace

float height_from_sample(uint16_t p_value, real_t p_z_scale) {
	return (int(p_value) - HEIGHT_MIDPOINT) * (p_z_scale / (128.0 * 100.0));
}

Error load(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, Samples &r_samples, String &r_message, Vector2i p_raw_size) {
	const String extension = p_path.get_extension().to_lower();
	if (!accepts_extension(extension, p_kind) || !valid_scale(p_z_scale)) {
		r_message = TTR("Choose a supported map format and a positive Z Scale.");
		return ERR_INVALID_PARAMETER;
	}
	Error error;
	const Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ, &error);
	if (file.is_null()) {
		r_message = TTR("The map could not be opened.");
		return error;
	}
	Vector<uint8_t> bytes;
	Vector2i size;
	int bits = p_kind == HEIGHTMAP ? 16 : 8;
	const bool png = extension == "png";
	if (png) {
		error = PNGDriverCommon::read_grayscale(**file, MAX_RASTER_AXIS, size, bits, bytes);
		if (error != OK) {
			r_message = error == ERR_UNAVAILABLE ? TTR("Use a grayscale PNG for terrain maps.") : TTR("The PNG could not be decoded or exceeds the terrain resolution limits.");
			return error;
		}
	} else {
		error = read_raw(**file, p_path, bits, size, bytes, r_message, p_raw_size);
		if (error != OK) {
			return error;
		}
	}
	PackedFloat32Array heights;
	error = heights.resize(size.x * size.y);
	if (error != OK) {
		r_message = TTR("The map is too large to load into memory.");
		return error;
	}
	const int bytes_per_sample = bits / 8;
	const uint8_t *source = bytes.ptr();
	float *target = heights.ptrw();
	for (int y = 0; y < size.y; y++) {
		const int row = p_flip_z ? size.y - 1 - y : y;
		const uint8_t *input = source + row * size.x * bytes_per_sample;
		for (int x = 0; x < size.x; x++, input += bytes_per_sample) {
			const uint16_t sample = bits == 8 ? uint16_t(input[0]) * 257 : (uint16_t(input[png ? 0 : 1]) << 8) | input[png ? 1 : 0];
			target[y * size.x + x] = p_kind == HEIGHTMAP ? height_from_sample(sample, p_z_scale) : sample / float(MAX_HEIGHT_SAMPLE);
		}
	}
	r_samples.size = size;
	r_samples.values = heights;
	return OK;
}

Error save(const String &p_path, Kind p_kind, real_t p_z_scale, bool p_flip_z, const Samples &p_samples, String &r_message) {
	const String extension = p_path.get_extension().to_lower();
	const Vector2i size = p_samples.size;
	if (!accepts_extension(extension, p_kind) || !valid_scale(p_z_scale) || !valid_size(size) || p_samples.values.size() != size.x * size.y) {
		r_message = TTR("Choose a supported format and a positive Z Scale for the current terrain.");
		return ERR_INVALID_PARAMETER;
	}
	const bool png = extension == "png";
	const int bits = p_kind == HEIGHTMAP ? 16 : 8;
	const int bytes_per_sample = bits / 8;
	Vector<uint8_t> bytes;
	Error error = bytes.resize(size.x * size.y * bytes_per_sample);
	if (error != OK) {
		r_message = TTR("The map is too large to export from memory.");
		return error;
	}
	const float *source = p_samples.values.ptr();
	uint8_t *target = bytes.ptrw();
	const double height_scale = 128.0 * 100.0 / p_z_scale;
	for (int y = 0; y < size.y; y++) {
		const int row = p_flip_z ? size.y - 1 - y : y;
		for (int x = 0; x < size.x; x++, target += bytes_per_sample) {
			const float value = source[row * size.x + x];
			if (!Math::is_finite(value)) {
				r_message = TTR("The map contains a non-finite sample.");
				return ERR_INVALID_DATA;
			}
			if (bits == 8) {
				target[0] = Math::round(CLAMP(value, 0.0f, 1.0f) * WEIGHT_RANGE);
			} else {
				const double sample = value * height_scale + HEIGHT_MIDPOINT;
				if (sample < 0 || sample > MAX_HEIGHT_SAMPLE) {
					r_message = TTR("Some heights are outside the 16-bit range. Increase Z Scale to export them.");
					return ERR_PARAMETER_RANGE_ERROR;
				}
				const uint16_t encoded = Math::round(sample);
				target[png ? 0 : 1] = encoded >> 8;
				target[png ? 1 : 0] = encoded & 0xff;
			}
		}
	}
	{
		const Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::WRITE, &error);
		if (file.is_null()) {
			r_message = TTR("The export file could not be opened for writing.");
			return error;
		}
		error = png ? PNGDriverCommon::write_grayscale(**file, size, bits, bytes) : (file->store_buffer(bytes) ? OK : ERR_FILE_CANT_WRITE);
		if (error != OK) {
			r_message = TTR("The exported map could not be written.");
			return error;
		}
	}
	if (!png) {
		const Ref<FileAccess> metadata = FileAccess::open(p_path.get_basename() + ".json", FileAccess::WRITE, &error);
		Dictionary fields;
		fields["width"] = size.x;
		fields["height"] = size.y;
		fields["bpp"] = bits;
		if (metadata.is_null() || !metadata->store_string(JSON::stringify(fields, "\t"))) {
			r_message = TTR("The RAW map was written, but its JSON metadata could not be saved.");
			return ERR_FILE_CANT_WRITE;
		}
	}
	return OK;
}

template <typename Bilerp>
static Error transform_samples(const Samples &p_source, Vector2i p_size, Transform p_transform, Vector2i p_offset, float p_empty_value, const PackedFloat32Array &p_original, PackedFloat32Array &r_output, Rect2i p_source_bounds, const Bilerp &p_bilerp) {
	const Vector2i stored = p_source.size;
	const Rect2i stored_bounds(Vector2i(), stored);
	const Rect2i source_bounds = p_source_bounds.has_area() ? p_source_bounds : stored_bounds;
	const Vector2i source = source_bounds.size;
	if (!valid_size(stored) || !valid_size(p_size) || !stored_bounds.encloses(source_bounds) || p_source.values.size() != stored.x * stored.y || p_offset.x < -MAX_RASTER_AXIS || p_offset.x > MAX_RASTER_AXIS || p_offset.y < -MAX_RASTER_AXIS || p_offset.y > MAX_RASTER_AXIS) {
		return ERR_INVALID_PARAMETER;
	}
	if (p_transform == ORIGINAL && p_original.size() != p_size.x * p_size.y) {
		return ERR_INVALID_PARAMETER;
	}
	const bool resampling = p_transform == RESAMPLE || p_transform == RESAMPLE_PACKED_HEIGHT;
	if (source_bounds == stored_bounds && source == p_size && (resampling || p_offset == Vector2i())) {
		r_output = p_source.values;
		return OK;
	}
	const int stride = stored.x;
	const float *input = p_source.values.ptr() + source_bounds.position.y * stride + source_bounds.position.x;
	if (p_transform == ORIGINAL || p_transform == SUBREGION) {
		const Rect2i overlap = Rect2i(p_offset, source).intersection(Rect2i(Vector2i(), p_size));
		if (overlap.has_area() == false && p_transform == ORIGINAL) {
			return ERR_INVALID_PARAMETER;
		}
		if (p_transform == ORIGINAL) {
			r_output = p_original;
		} else {
			const Error error = r_output.resize(p_size.x * p_size.y);
			if (error != OK) {
				return error;
			}
			r_output.fill(p_empty_value);
		}
		float *output = r_output.ptrw();
		const Vector2i first = overlap.position - p_offset;
		for (int y = 0; y < overlap.size.y; y++) {
			const int row = (overlap.position.y + y) * p_size.x;
			const int source_row = (first.y + y) * stride;
			std::memcpy(output + row + overlap.position.x, input + source_row + first.x, overlap.size.x * sizeof(float));
		}
		return OK;
	}
	const Error error = r_output.resize(p_size.x * p_size.y);
	if (error != OK) {
		return error;
	}
	float *output = r_output.ptrw();
	if (p_transform == EXPAND) {
		for (int y = 0; y < p_size.y; y++) {
			const float *row = input + CLAMP(y - p_offset.y, 0, source.y - 1) * stride;
			for (int x = 0; x < p_size.x; x++) {
				output[y * p_size.x + x] = row[CLAMP(x - p_offset.x, 0, source.x - 1)];
			}
		}
	} else {
		const float x_scale = float(source.x - 1) / MAX(p_size.x - 1, 1);
		const float y_scale = float(source.y - 1) / MAX(p_size.y - 1, 1);
		for (int y = 0; y < p_size.y; y++) {
			const float sy = MIN(y * y_scale, float(source.y - 1));
			const int y0 = Math::floor(sy);
			const int y1 = MIN(y0 + 1, source.y - 1);
			for (int x = 0; x < p_size.x; x++) {
				const float sx = MIN(x * x_scale, float(source.x - 1));
				const int x0 = Math::floor(sx);
				const int x1 = MIN(x0 + 1, source.x - 1);
				const float h00 = input[y0 * stride + x0];
				const float h10 = input[y0 * stride + x1];
				const float h01 = input[y1 * stride + x0];
				const float h11 = input[y1 * stride + x1];
				output[y * p_size.x + x] = p_bilerp(h00, h10, h01, h11, sx - x0, sy - y0);
			}
		}
	}
	return OK;
}

Error transform(const Samples &p_source, Vector2i p_size, Transform p_transform, Vector2i p_offset, float p_empty_value, const PackedFloat32Array &p_original, PackedFloat32Array &r_output, Rect2i p_source_bounds) {
	return transform_samples(p_source, p_size, p_transform, p_offset, p_empty_value, p_original, r_output, p_source_bounds, bilerp_packed_height);
}

Error transform_import(const Samples &p_source, Vector2i p_size, Transform p_transform, Vector2i p_offset, Kind p_kind, real_t p_z_scale, const PackedFloat32Array &p_original, PackedFloat32Array &r_output) {
	if (!valid_scale(p_z_scale)) {
		return ERR_INVALID_PARAMETER;
	}
	const double unit_size = p_kind == HEIGHTMAP ? p_z_scale / (128.0 * 100.0) : 1.0 / WEIGHT_RANGE;
	const int midpoint = p_kind == HEIGHTMAP ? HEIGHT_MIDPOINT : 0;
	const float empty = -midpoint * unit_size;
	// Recover the exact values from the file before performing either interpolation.
	const auto encode = [unit_size, midpoint](float p_value) -> float {
		return Math::round(p_value / unit_size + midpoint);
	};
	const auto bilerp = [=](float p_h00, float p_h10, float p_h01, float p_h11, float p_x, float p_y) -> float {
		const float sample = bilerp_packed(encode(p_h00), encode(p_h10), encode(p_h01), encode(p_h11), p_x, p_y);
		return (sample - midpoint) * unit_size;
	};
	// Manage Expand only applies the gizmo offset when fitting a different resolution.
	const Vector2i offset = p_transform == EXPAND && p_source.size == p_size ? Vector2i() : p_offset;
	return transform_samples(p_source, p_size, p_transform, offset, empty, p_original, r_output, Rect2i(), bilerp);
}

} // namespace CrimsonTerrainRaster

#endif // TOOLS_ENABLED
