#include "crimson_terrain.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain_region_source.h"

#include <cstring>

// Remap stored layers into the resized cell grid before any old source buffers change.
namespace {
constexpr int RESIZE_PAINT_BLOCK_SIDE = 64;
constexpr int RESIZE_PAINT_CHANNELS = Terrain::PAINT_LAYER_COUNT - 1;

struct RetileSampling {
	Rect2i source_area;
	Vector2i new_cells;
	Vector2 offset;
	real_t ratio = 1.0;
	const CrimsonTerrainRegionSource *sparse_source = nullptr;

	Vector2 to_source(Vector2 p_at) const {
		return (offset + p_at * ratio).clamp(Vector2(source_area.position), Vector2(source_area.get_end()));
	}

	Rect2i sample_footprint(const Rect2i &p_source_pixels, int p_source_density, int p_destination_density) const {
		const Vector2i old_start = source_area.position * p_source_density;
		const Vector2i old_end = source_area.get_end() * p_source_density;
		const Vector2i new_end = new_cells * p_destination_density;
		const Vector2i filter_start = p_source_pixels.position - Vector2i(1, 1);
		const Vector2i filter_end = p_source_pixels.get_end();
		if (filter_start.x > old_end.x || filter_start.y > old_end.y || filter_end.x < old_start.x || filter_end.y < old_start.y) {
			return Rect2i();
		}
		const Vector2 factor = Vector2(real_t(p_destination_density) / (p_source_density * ratio), real_t(p_destination_density) / (p_source_density * ratio));
		Vector2i first = ((Vector2(filter_start) - offset * p_source_density) * factor).floor();
		Vector2i last = ((Vector2(filter_end) - offset * p_source_density) * factor).ceil();
		for (int axis = 0; axis < 2; axis++) {
			if (filter_start[axis] <= old_start[axis]) {
				first[axis] = 0;
			}
			if (filter_end[axis] >= old_end[axis]) {
				last[axis] = new_end[axis];
			}
		}
		if (last.x < first.x || last.y < first.y) {
			return Rect2i();
		}
		return Rect2i(first, last - first + Vector2i(1, 1)).intersection(Rect2i(Vector2i(), new_end + Vector2i(1, 1)));
	}
};

template <typename ReadSample>
real_t read_retile_weight(const CrimsonTerrainRegionSource *p_source, Vector2i p_at, int p_density, const ReadSample &p_read, CrimsonTerrainRegionSource::BorderValues &r_borders) {
	if (!p_source) {
		return p_read(p_at);
	}
	real_t result = 0;
	const auto read_byte = [&](Vector2i p_sample) -> real_t { return Math::round(real_t(p_read(p_sample))); };
	p_source->sample(p_at, p_density, read_byte, r_borders, result);
	return result;
}

template <typename ReadSample>
real_t interpolate_weight(Vector2 p_coord, Vector2i p_limit, const ReadSample &p_read) {
	const Vector2i first = p_coord.floor();
	const Vector2i last = (first + Vector2i(1, 1)).min(p_limit);
	const Vector2 offset = p_coord - Vector2(first);
	if (offset == Vector2()) {
		return p_read(first);
	}
	const real_t row_a = Math::lerp(p_read(first), p_read(Vector2i(last.x, first.y)), offset.x);
	const real_t row_b = Math::lerp(p_read(Vector2i(first.x, last.y)), p_read(last), offset.x);
	return Math::lerp(row_a, row_b, offset.y);
}

template <typename ReadSample>
uint8_t resample_packed_weight(const RetileSampling &p_layout, Vector2i p_destination, int p_src_density, int p_dst_density, const ReadSample &p_read) {
	const Vector2i old_extent = p_layout.source_area.size * p_src_density;
	const Vector2i new_extent = p_layout.new_cells * p_dst_density;
	const float x = MIN(p_destination.x * (float(old_extent.x) / new_extent.x), float(old_extent.x));
	const float y = MIN(p_destination.y * (float(old_extent.y) / new_extent.y), float(old_extent.y));
	const Vector2i local_first(Math::floor(x), Math::floor(y));
	const Vector2i origin = p_layout.source_area.position * p_src_density;
	const Vector2i first = origin + local_first;
	const Vector2i last = origin + (local_first + Vector2i(1, 1)).min(old_extent);
	const float frac_x = x - local_first.x;
	const float frac_y = y - local_first.y;
	// The Landscape byte raster interpolates in its integer type on each axis.
	const uint8_t upper = uint8_t(Math::lerp(float(p_read(first)), float(p_read(Vector2i(last.x, first.y))), frac_x));
	const uint8_t lower = uint8_t(Math::lerp(float(p_read(Vector2i(first.x, last.y))), float(p_read(last)), frac_x));
	return uint8_t(Math::lerp(float(upper), float(lower), frac_y));
}

template <typename Sampler>
Error remap_paint_blocks(const Dictionary &p_blocks, const RetileSampling &p_layout, int p_src_density, int p_dst_density, int p_channels, bool p_preserve_zero, const Sampler &p_sample, Dictionary &r_blocks) {
	HashSet<Vector2i> output_blocks;
	const auto add_footprint = [&](const Rect2i &p_source_pixels) {
		const Rect2i footprint = p_layout.sample_footprint(p_source_pixels, p_src_density, p_dst_density);
		if (!footprint.has_area()) {
			return;
		}
		const Vector2i first = footprint.position / RESIZE_PAINT_BLOCK_SIDE;
		const Vector2i last = (footprint.get_end() - Vector2i(1, 1)) / RESIZE_PAINT_BLOCK_SIDE;
		for (int z = first.y; z <= last.y; z++) {
			for (int x = first.x; x <= last.x; x++) {
				output_blocks.insert(Vector2i(x, z));
			}
		}
	};
	const Vector2i block_extent(RESIZE_PAINT_BLOCK_SIDE, RESIZE_PAINT_BLOCK_SIDE);
	for (const KeyValue<Variant, Variant> &entry : p_blocks) {
		add_footprint(Rect2i(Vector2i(entry.key) * RESIZE_PAINT_BLOCK_SIDE, block_extent));
	}
	if (!p_blocks.is_empty() && p_layout.sparse_source) {
		const Vector2i component_extent(p_src_density + 1, p_src_density + 1);
		for (const Vector2i &cell : p_layout.sparse_source->get_absent_cells()) {
			add_footprint(Rect2i(cell * p_src_density, component_extent));
		}
	}
	const Vector2i end = p_layout.new_cells * p_dst_density;
	for (const Vector2i &block : output_blocks) {
		const Vector2i first = block * RESIZE_PAINT_BLOCK_SIDE;
		const Vector2i last = (first + Vector2i(RESIZE_PAINT_BLOCK_SIDE - 1, RESIZE_PAINT_BLOCK_SIDE - 1)).min(end);
		PackedByteArray bytes;
		const Error error = bytes.resize_initialized(RESIZE_PAINT_BLOCK_SIDE * RESIZE_PAINT_BLOCK_SIDE * p_channels);
		if (error != OK) {
			return error;
		}
		uint8_t *data = bytes.ptrw();
		bool nonzero = false;
		for (int z = first.y; z <= last.y; z++) {
			for (int x = first.x; x <= last.x; x++) {
				uint8_t *pixel = data + ((z - first.y) * RESIZE_PAINT_BLOCK_SIDE + x - first.x) * p_channels;
				p_sample(p_layout.to_source(Vector2(x, z) / p_dst_density), Vector2i(x, z), pixel);
				for (int channel = 0; channel < p_channels; channel++) {
					nonzero = nonzero || pixel[channel] != 0;
				}
			}
		}
		if (p_preserve_zero || nonzero) {
			r_blocks[block] = bytes;
		}
	}
	return OK;
}

void sample_legacy_coarse(const Dictionary &p_blocks, Vector2i p_end, Vector2 p_cell, const CrimsonTerrainRegionSource *p_retile_source, CrimsonTerrainRegionSource::BorderValues *p_borders, uint8_t *r_pixel) {
	const Vector2 at = (p_cell * Terrain::SEGMENTS_PER_CELL).min(Vector2(p_end));
	const auto raw = [&p_blocks](Vector2i p_index, int p_channel) -> real_t {
		const Variant *entry = p_blocks.getptr(p_index / RESIZE_PAINT_BLOCK_SIDE);
		if (!entry) {
			return 0.0;
		}
		const PackedByteArray values = *entry;
		const Vector2i position = p_index % RESIZE_PAINT_BLOCK_SIDE;
		return values[(position.y * RESIZE_PAINT_BLOCK_SIDE + position.x) * RESIZE_PAINT_CHANNELS + p_channel];
	};
	int remaining = 255;
	for (int channel = 0; channel < RESIZE_PAINT_CHANNELS; channel++) {
		const auto read_channel = [&](Vector2i p_index) { return raw(p_index, channel); };
		const auto read = [&](Vector2i p_index) {
			return read_retile_weight(p_retile_source, p_index, Terrain::SEGMENTS_PER_CELL, read_channel, p_borders[channel]);
		};
		r_pixel[channel] = MIN(remaining, int(Math::round(interpolate_weight(at, p_end, read))));
		remaining -= r_pixel[channel];
	}
}
} // namespace

Error Terrain::_retile_paint_edit_layer_state(Vector2i p_count, Vector2 p_offset, real_t p_ratio, int p_target_segments, Dictionary &r_state, Rect2i p_source_area, bool p_resample, const CrimsonTerrainRegionSource *p_retile_source) const {
	if (paint_edit_layer_base == 0) {
		return OK;
	}
	const Rect2i source_area = p_source_area.has_area() ? p_source_area : Rect2i(Vector2i(), cell_count);
	const RetileSampling layout{ source_area, p_count, p_offset, p_ratio, p_retile_source };
	const Vector2i end = cell_count * paint_target_segments;
	const auto remap_layer_sources = [&](const Dictionary &p_sources, bool p_absolute, Dictionary &r_sources) -> Error {
		for (const KeyValue<Variant, Variant> &source : p_sources) {
			const Dictionary targets = source.value;
			Dictionary remapped;
			for (const KeyValue<Variant, Variant> &target : targets) {
				const Dictionary blocks = target.value;
				const StringName key = target.key;
				const int slot = !p_absolute && int64_t(source.key) == paint_edit_layer_base ? get_paint_target_keys().find(key) : -1;
				const auto read_raw = [&](Vector2i p_at) -> real_t {
					const Variant *data = blocks.getptr(p_at / RESIZE_PAINT_BLOCK_SIDE);
					if (data) {
						const Vector2i local = p_at % RESIZE_PAINT_BLOCK_SIDE;
						return PackedByteArray(*data)[local.y * RESIZE_PAINT_BLOCK_SIDE + local.x];
					}
					return _sample_legacy_paint_target(Vector2(p_at) / paint_target_segments, slot) * 255.0;
				};
				CrimsonTerrainRegionSource::BorderValues donor_borders;
				const auto read = [&](Vector2i p_at) {
					return read_retile_weight(p_retile_source, p_at, paint_target_segments, read_raw, donor_borders);
				};
				const auto sample = [&](Vector2 p_at, Vector2i p_destination, uint8_t *r_pixel) {
					if (p_resample) {
						const auto read_byte = [&](Vector2i p_source) { return uint8_t(Math::round(read(p_source))); };
						r_pixel[0] = resample_packed_weight(layout, p_destination, paint_target_segments, p_target_segments, read_byte);
						return;
					}
					const real_t value = interpolate_weight(p_at * paint_target_segments, end, read);
					r_pixel[0] = Math::round(value);
				};
				Dictionary next;
				const Error error = remap_paint_blocks(blocks, layout, paint_target_segments, p_target_segments, 1, p_absolute || (slot >= 0 && slot < PAINT_LAYER_COUNT), sample, next);
				if (error != OK) {
					return error;
				}
				if (!next.is_empty()) {
					remapped[key] = next;
				}
			}
			r_sources[source.key] = remapped;
		}
		return OK;
	};
	Dictionary maps, absolute;
	const Error maps_error = remap_layer_sources(paint_edit_layer_maps, false, maps);
	if (maps_error != OK) {
		return maps_error;
	}
	const Error absolute_error = remap_layer_sources(paint_edit_layer_absolute, true, absolute);
	if (absolute_error != OK) {
		return absolute_error;
	}
	r_state[SNAME("base")] = paint_edit_layer_base;
	r_state[SNAME("segments")] = p_target_segments;
	r_state[SNAME("maps")] = maps;
	r_state[SNAME("absolute")] = absolute;
	r_state[SNAME("alpha")] = paint_edit_layer_alpha.duplicate();
	r_state[SNAME("subtractive")] = paint_edit_layer_subtractive.duplicate();
	return OK;
}

Error Terrain::_retile_paint_weights(Vector2i p_count, Vector2 p_offset, real_t p_ratio, int p_target_segments, Dictionary &r_paint, Rect2i p_source_area, bool p_resample, const CrimsonTerrainRegionSource *p_retile_source) const {
	const Rect2i source_area = p_source_area.has_area() ? p_source_area : Rect2i(Vector2i(), cell_count);
	const RetileSampling layout{ source_area, p_count, p_offset, p_ratio, p_retile_source };
	const Vector2i coarse_end = cell_count * SEGMENTS_PER_CELL;
	const auto remap_coarse = [&](const Dictionary &p_source, Dictionary &r_target) {
		CrimsonTerrainRegionSource::BorderValues donor_borders[RESIZE_PAINT_CHANNELS];
		const auto sampling = [&](Vector2 p_at, Vector2i, uint8_t *r_pixel) {
			sample_legacy_coarse(p_source, coarse_end, p_at, p_retile_source, donor_borders, r_pixel);
		};
		return remap_paint_blocks(p_source, layout, SEGMENTS_PER_CELL, SEGMENTS_PER_CELL, RESIZE_PAINT_CHANNELS, false, sampling, r_target);
	};
	Dictionary coarse;
	Dictionary legacy;
	Dictionary fine;
	Error error = remap_coarse(paint_weights, coarse);
	if (error != OK) {
		return error;
	}
	error = remap_coarse(legacy_paint_weights, legacy);
	if (error != OK) {
		return error;
	}
	CrimsonTerrainRegionSource::BorderValues fine_borders[RESIZE_PAINT_CHANNELS];
	const Vector2i fine_end = cell_count * PAINT_SEGMENTS_PER_CELL;
	const auto sample_fine = [&](Vector2 p_at, Vector2i, uint8_t *r_pixel) {
		int remaining = 255;
		for (int channel = 0; channel < RESIZE_PAINT_CHANNELS; channel++) {
			real_t weight = _sample_legacy_paint_target(p_at, channel + 1) * 255.0;
			if (p_retile_source) {
				const auto read_channel = [&](Vector2i p_sample) { return _sample_legacy_paint_target(Vector2(p_sample) / PAINT_SEGMENTS_PER_CELL, channel + 1) * 255.0; };
				const auto read = [&](Vector2i p_sample) {
					return read_retile_weight(p_retile_source, p_sample, PAINT_SEGMENTS_PER_CELL, read_channel, fine_borders[channel]);
				};
				weight = interpolate_weight(p_at * PAINT_SEGMENTS_PER_CELL, fine_end, read);
			}
			r_pixel[channel] = MIN(remaining, int(Math::round(weight)));
			remaining -= r_pixel[channel];
		}
	};
	error = remap_paint_blocks(fine_paint_weights, layout, PAINT_SEGMENTS_PER_CELL, PAINT_SEGMENTS_PER_CELL, RESIZE_PAINT_CHANNELS, true, sample_fine, fine);
	if (error != OK) {
		return error;
	}

	Dictionary target_maps;
	for (const KeyValue<Variant, Variant> &entry : paint_target_maps) {
		const StringName key = entry.key;
		Dictionary target;
		const int density = MAX(paint_target_segments, 1);
		const Vector2i target_end = cell_count * density;
		CrimsonTerrainRegionSource::BorderValues donor_borders;
		const auto read_byte = [&](Vector2 p_at) {
			return uint8_t(Math::round(CLAMP(_sample_paint_target(key, p_at), real_t(0), real_t(1)) * 255.0));
		};
		const auto sample_target = [&](Vector2 p_at, Vector2i p_destination, uint8_t *r_pixel) {
			const auto read = [&](Vector2i p_source) -> real_t {
				const auto read_raw = [&](Vector2i p_sample) { return read_byte(Vector2(p_sample) / density); };
				return read_retile_weight(p_retile_source, p_source, density, read_raw, donor_borders);
			};
			if (p_resample) {
				r_pixel[0] = resample_packed_weight(layout, p_destination, density, p_target_segments, read);
				return;
			}
			r_pixel[0] = p_retile_source ? uint8_t(Math::round(interpolate_weight(p_at * density, target_end, read))) : read_byte(p_at);
		};
		error = remap_paint_blocks(entry.value, layout, density, p_target_segments, 1, true, sample_target, target);
		if (error != OK) {
			return error;
		}
		if (!target.is_empty()) {
			target_maps[key] = target;
		}
	}

	Dictionary allow_list;
	for (const KeyValue<Variant, Variant> &entry : paint_component_allow_list) {
		const Vector2i source = entry.key;
		if (!source_area.has_point(source) || (p_retile_source && !has_terrain_component(source))) {
			continue;
		}
		const Vector2i first = Vector2((Vector2(source) - p_offset) / p_ratio).floor();
		const Vector2i last = Vector2((Vector2(source + Vector2i(1, 1)) - p_offset) / p_ratio).ceil();
		const Rect2i covered = Rect2i(first, last - first).intersection(Rect2i(Vector2i(), p_count));
		for (int z = covered.position.y; z < covered.get_end().y; z++) {
			for (int x = covered.position.x; x < covered.get_end().x; x++) {
				const Vector2i cell(x, z);
				PackedStringArray layers = allow_list.get(cell, PackedStringArray());
				const PackedStringArray included = entry.value;
				for (const String &layer : included) {
					if (!layers.has(layer)) {
						layers.append(layer);
					}
				}
				allow_list[cell] = layers;
			}
		}
	}

	r_paint["coarse"] = coarse;
	r_paint["legacy"] = legacy;
	r_paint["fine"] = fine;
	if (!target_maps.is_empty() || !paint_target_groups.is_empty() || !allow_list.is_empty() || paint_edit_layer_base != 0) {
		Dictionary targets;
		targets["maps"] = target_maps;
		targets["segments"] = p_target_segments;
		targets["groups"] = paint_target_groups;
		targets["allow_list"] = allow_list;
		if (paint_edit_layer_base != 0) {
			Dictionary edit_layers;
			error = _retile_paint_edit_layer_state(p_count, p_offset, p_ratio, p_target_segments, edit_layers, source_area, p_resample, p_retile_source);
			if (error != OK) {
				return error;
			}
			targets[SNAME("edit_layers")] = edit_layers;
		}
		r_paint["target_state"] = targets;
	}
	return OK;
}

Error Terrain::build_landscape_resample_paint(int p_segments, Dictionary &r_state) const {
	ERR_FAIL_COND_V(!is_supported_height_resolution(p_segments), ERR_INVALID_PARAMETER);
	if (paint_resolution > 0) {
		r_state = get_paint_weights();
		return OK;
	}
	return _retile_paint_weights(cell_count, Vector2(), 1.0, p_segments, r_state, Rect2i(), true);
}

void Terrain::clear_new_terrain_component_paint(const Rect2i &p_area, Vector2i p_previous_count, const TypedArray<Vector2i> &p_previous_gaps) {
	const Rect2i area = p_area.intersection(Rect2i(Vector2i(), cell_count));
	if (!_has_height_data() || !area.has_area()) {
		return;
	}
	const Rect2i previous(Vector2i(), p_previous_count);
	HashSet<Vector2i> gaps;
	for (const Variant &gap : p_previous_gaps) {
		gaps.insert(gap);
	}
	const auto exists = [&](Vector2i p_cell) { return previous.has_point(p_cell) && !gaps.has(p_cell); };
	const auto clear_sample = [&](Vector2i p_sample, int p_pitch) {
		const Vector2i cell = p_sample / p_pitch;
		const Vector2i first = cell - Vector2i(p_sample.x % p_pitch == 0, p_sample.y % p_pitch == 0);
		bool touches_new = false;
		for (int y = MAX(0, first.y); y <= MIN(cell.y, cell_count.y - 1); ++y) {
			for (int x = MAX(0, first.x); x <= MIN(cell.x, cell_count.x - 1); ++x) {
				const Vector2i owner(x, y);
				if (exists(owner)) {
					return false;
				}
				touches_new |= area.has_point(owner);
			}
		}
		return touches_new;
	};
	bool changed = false;
	const auto clear_blocks = [&](Dictionary &r_blocks, int p_pitch, int p_channels, uint8_t p_initial) {
		if (p_pitch <= 0 || r_blocks.is_empty()) {
			return;
		}
		const Rect2i requested(area.position * p_pitch, area.size * p_pitch + Vector2i(1, 1));
		const Vector2i side(RESIZE_PAINT_BLOCK_SIDE, RESIZE_PAINT_BLOCK_SIDE);
		for (const Variant &key : r_blocks.keys()) {
			const Rect2i block(Vector2i(key) * side, side);
			const Rect2i overlap = block.intersection(requested);
			if (!overlap.has_area()) {
				continue;
			}
			PackedByteArray samples = r_blocks[key];
			uint8_t *write = nullptr;
			for (int y = overlap.position.y; y < overlap.get_end().y; ++y) {
				for (int x = overlap.position.x; x < overlap.get_end().x; ++x) {
					const Vector2i sample(x, y);
					if (!clear_sample(sample, p_pitch)) {
						continue;
					}
					const Vector2i local = sample - block.position;
					const int offset = (local.y * side.x + local.x) * p_channels;
					const uint8_t *original = samples.ptr() + offset;
					for (int channel = 0; channel < p_channels; ++channel) {
						if (original[channel] != p_initial) {
							if (!write) {
								write = samples.ptrw();
							}
							std::memset(write + offset, p_initial, p_channels);
							break;
						}
					}
				}
			}
			if (write) {
				r_blocks[key] = samples;
				changed = true;
			}
		}
	};
	const auto clear_targets = [&](Dictionary &r_targets, bool p_is_base) {
		for (const Variant &target : r_targets.keys()) {
			Dictionary values = Dictionary(r_targets[target]).duplicate();
			clear_blocks(values, paint_target_segments, 1, p_is_base && StringName(target) == SNAME("base") ? 255 : 0);
			r_targets[target] = values;
		}
	};
	clear_blocks(paint_weights, SEGMENTS_PER_CELL, RESIZE_PAINT_CHANNELS, 0);
	clear_blocks(legacy_paint_weights, SEGMENTS_PER_CELL, RESIZE_PAINT_CHANNELS, 0);
	clear_blocks(fine_paint_weights, PAINT_SEGMENTS_PER_CELL, RESIZE_PAINT_CHANNELS, 0);
	if (paint_edit_layer_base == 0) {
		clear_targets(paint_target_maps, true);
	}
	for (const Variant &id : paint_edit_layer_maps.keys()) {
		Dictionary targets = Dictionary(paint_edit_layer_maps[id]).duplicate();
		clear_targets(targets, int64_t(id) == paint_edit_layer_base);
		paint_edit_layer_maps[id] = targets;
	}
	for (const Variant &id : paint_edit_layer_absolute.keys()) {
		Dictionary targets = Dictionary(paint_edit_layer_absolute[id]).duplicate();
		clear_targets(targets, false);
		paint_edit_layer_absolute[id] = targets;
	}
	for (int y = area.position.y; y < area.get_end().y; ++y) {
		for (int x = area.position.x; x < area.get_end().x; ++x) {
			const Vector2i cell(x, y);
			if (!exists(cell)) {
				changed |= paint_component_allow_list.erase(cell);
			}
		}
	}
	if (changed) {
		paint_target_state_dirty = true;
		_refresh_paint_target_cells(Rect2i(area.position * get_paint_segments_per_cell(), area.size * get_paint_segments_per_cell() + Vector2i(1, 1)));
	}
}

#endif // TOOLS_ENABLED
