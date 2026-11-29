#include "crimson_terrain.h"

#include "crimson_terrain_mesh_geometry.h"
#include "crimson_terrain_render_lod.h"
#include "streaming_world.h"

#include "core/object/class_db.h"

#if defined(TOOLS_ENABLED) && defined(RD_ENABLED)
#include "core/object/callable_mp.h"
#include "main/main.h"
#include "scene/main/scene_tree.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"
#endif

#include <cstring>

namespace {
float half_sample(float p_previous, float p_first, float p_next, float p_following) {
	const float span = p_next - p_first;
	if (span == 0) {
		return p_first;
	}
	const float left = p_first - p_previous;
	const float right = p_following - p_next;
	const float m0 = left * span > 0 ? 2 * left * span / (left + span) : 0;
	const float m1 = right * span > 0 ? 2 * right * span / (right + span) : 0;
	return CLAMP((p_first + p_next) * 0.5f + (m0 - m1) * 0.125f, MIN(p_first, p_next), MAX(p_first, p_next));
}

template <typename Sample>
float subdivide_height_sample(const Sample &p_sample, const Vector2i &p_old_size, int p_segments, int p_x, int p_z, bool p_landscape_diagonal) {
	const int x = p_x / 2;
	const int z = p_z / 2;
	const bool between_x = p_x % 2 != 0;
	const bool between_z = p_z % 2 != 0;
	if (!between_x && !between_z) {
		return p_sample(x, z);
	}
	if (p_segments != CrimsonTerrain::SEGMENTS_PER_CELL) {
		// Keep the previous surface by sampling the same diagonal at a quad center.
		if (between_x && between_z && p_landscape_diagonal) {
			return (p_sample(x, z) + p_sample(x + 1, z + 1)) * 0.5f;
		}
		if (between_x) {
			return (p_sample(x + 1, z) + p_sample(x, z + int(between_z))) * 0.5f;
		}
		return (p_sample(x, z) + p_sample(x, z + 1)) * 0.5f;
	}

	// Retain the original 64-to-128 smoothing behavior and linear cell edges.
	const auto along_x = [&](int p_row) {
		const float left = p_sample(x, p_row);
		if (!between_x) {
			return left;
		}
		const float right = p_sample(x + 1, p_row);
		return p_row % p_segments == 0 ? (left + right) * 0.5f : half_sample(p_sample(MAX(0, x - 1), p_row), left, right, p_sample(MIN(x + 2, p_old_size.x - 1), p_row));
	};
	const float above = along_x(z);
	if (!between_z) {
		return above;
	}
	const float below = along_x(z + 1);
	return p_x % (2 * p_segments) == 0 ? (above + below) * 0.5f : half_sample(along_x(MAX(0, z - 1)), above, below, along_x(MIN(z + 2, p_old_size.y - 1)));
}

template <typename Sample>
float refine_height_sample(const Sample &p_sample, const Vector2i &p_old_size, int p_source_segments, int p_ratio, int p_x, int p_z, bool p_landscape_diagonal) {
	if (p_ratio == 2) {
		return subdivide_height_sample(p_sample, p_old_size, p_source_segments, p_x, p_z, p_landscape_diagonal);
	}
	DEV_ASSERT(p_ratio == 4);
	const auto midpoint = [&](int p_mid_x, int p_mid_z) {
		return subdivide_height_sample(p_sample, p_old_size, p_source_segments, p_mid_x, p_mid_z, p_landscape_diagonal);
	};
	return subdivide_height_sample(midpoint, p_old_size * 2 - Vector2i(1, 1), p_source_segments * 2, p_x, p_z, p_landscape_diagonal);
}

Dictionary refine_height_patch(const Dictionary &p_patch, const PackedFloat32Array &p_heights, const Vector2i &p_source_size, int p_source_segments, int p_target_segments, int p_block_size, bool p_landscape_diagonal) {
	const int ratio = p_target_segments / p_source_segments;
	const Vector2i target_size = (p_source_size - Vector2i(1, 1)) * ratio + Vector2i(1, 1);
	const Rect2i target_bounds(Vector2i(), target_size);
	const float *samples = p_heights.ptr();
	const auto before = [&](int p_x, int p_z) {
		return samples[(p_z * target_size.x + p_x) * ratio];
	};
	HashMap<Vector2i, PackedFloat32Array> coarse_blocks;
	HashSet<Vector2i> target_blocks;
	// Refine only the patches and their interpolation neighbors. A stroke can
	// cross a large world and still touch relatively few height samples.
	for (const KeyValue<Variant, Variant> &entry : p_patch) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_FLOAT32_ARRAY) {
			continue;
		}
		const Vector2i block = entry.key;
		if (block.x < 0 || block.y < 0 || block.x > (p_source_size.x - 1) / p_block_size || block.y > (p_source_size.y - 1) / p_block_size) {
			continue;
		}
		const Vector2i first = block * p_block_size;
		const Vector2i extent = (first + Vector2i(p_block_size, p_block_size)).min(p_source_size) - first;
		const PackedFloat32Array values = entry.value;
		if (values.size() != extent.x * extent.y) {
			continue;
		}
		Vector2i first_changed = first + extent;
		Vector2i last_changed = first - Vector2i(1, 1);
		for (int z = 0; z < extent.y; ++z) {
			for (int x = 0; x < extent.x; ++x) {
				const Vector2i at = first + Vector2i(x, z);
				const float value = values[z * extent.x + x];
				if (Math::is_finite(value) && value != before(at.x, at.y)) {
					first_changed = first_changed.min(at);
					last_changed = last_changed.max(at);
				}
			}
		}
		if (last_changed.x < first_changed.x) {
			continue;
		}
		coarse_blocks.insert(block, values);
		const Rect2i influenced = Rect2i(first_changed * ratio, (last_changed - first_changed) * ratio + Vector2i(1, 1)).grow(2 * ratio).intersection(target_bounds);
		const Vector2i from = influenced.position / p_block_size;
		const Vector2i to = (influenced.get_end() - Vector2i(1, 1)) / p_block_size;
		for (int z = from.y; z <= to.y; ++z) {
			for (int x = from.x; x <= to.x; ++x) {
				target_blocks.insert(Vector2i(x, z));
			}
		}
	}

	const auto after = [&](int p_x, int p_z) {
		const Vector2i block(p_x / p_block_size, p_z / p_block_size);
		if (const PackedFloat32Array *values = coarse_blocks.getptr(block)) {
			const int width = MIN(p_block_size, p_source_size.x - block.x * p_block_size);
			const float sample = (*values)[(p_z % p_block_size) * width + p_x % p_block_size];
			if (Math::is_finite(sample)) {
				return sample;
			}
		}
		return before(p_x, p_z);
	};
	Dictionary result;
	for (const Vector2i &block : target_blocks) {
		const Rect2i region = Rect2i(block * p_block_size, Vector2i(p_block_size, p_block_size)).intersection(target_bounds);
		PackedFloat32Array values;
		ERR_FAIL_COND_V(values.resize(region.get_area()) != OK, Dictionary());
		float *output = values.ptrw();
		bool changed = false;
		const Vector2i end = region.get_end();
		for (int z = region.position.y; z < end.y; ++z) {
			for (int x = region.position.x; x < end.x; ++x) {
				const float current = samples[z * target_size.x + x];
				const float original = refine_height_sample(before, p_source_size, p_source_segments, ratio, x, z, p_landscape_diagonal);
				const float edited = refine_height_sample(after, p_source_size, p_source_segments, ratio, x, z, p_landscape_diagonal);
				// Keep independent finer detail while replaying an older height edit.
				const float updated = current == original ? edited : float(double(current) + double(edited) - double(original));
				const float height = Math::is_finite(updated) ? updated : current;
				*output++ = height;
				changed |= height != current;
			}
		}
		if (changed) {
			result[block] = values;
		}
	}
	return result;
}
} // namespace

void CrimsonTerrain::_bind_height_edit_methods() {
	_bind_height_edit_layer_methods();
	ClassDB::bind_method(D_METHOD("set_sculpt_resolution", "segments"), &CrimsonTerrain::set_sculpt_resolution);
	ClassDB::bind_method(D_METHOD("get_sculpt_resolution"), &CrimsonTerrain::get_sculpt_resolution);
	ClassDB::bind_method(D_METHOD("get_height_segments_per_cell"), &CrimsonTerrain::get_height_segments_per_cell);
	ClassDB::bind_method(D_METHOD("prepare_height_edit"), &CrimsonTerrain::prepare_height_edit);
	ClassDB::bind_method(D_METHOD("begin_height_stroke", "editor_brush"), &CrimsonTerrain::begin_height_stroke, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("finish_height_stroke"), &CrimsonTerrain::finish_height_stroke);
	ClassDB::bind_method(D_METHOD("apply_height_patch", "patch"), &CrimsonTerrain::apply_height_patch);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "sculpt_resolution", PROPERTY_HINT_ENUM, "7:7,14:14,15:15,30:30,31:31,62:62,63:63,64:64,126:126,127:127,128:128,252:252,254:254,255:255,256:256,510:510"), "set_sculpt_resolution", "get_sculpt_resolution");
#ifdef TOOLS_ENABLED
	ClassDB::bind_method(D_METHOD("_set_landscape_heightmap_layout", "layout"), &CrimsonTerrain::set_landscape_heightmap_layout);
	ClassDB::bind_method(D_METHOD("_get_landscape_heightmap_layout"), &CrimsonTerrain::get_landscape_heightmap_layout);
	ADD_PROPERTY(PropertyInfo(Variant::DICTIONARY, "_landscape_heightmap_layout", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "_set_landscape_heightmap_layout", "_get_landscape_heightmap_layout");
#endif
}

void CrimsonTerrain::set_sculpt_resolution(int p_segments) {
	ERR_FAIL_COND(!is_supported_height_resolution(p_segments));
	sculpt_resolution = p_segments;
}

PackedFloat32Array CrimsonTerrain::_refine_heightfield(const PackedFloat32Array &p_source, Vector2i p_count, int p_source_segments, int p_target_segments, bool p_landscape_diagonal) {
	ERR_FAIL_COND_V(!can_refine_height_resolution(p_source_segments, p_target_segments), PackedFloat32Array());
	Vector2i old_size = p_count * p_source_segments + Vector2i(1, 1);
	ERR_FAIL_COND_V(p_source.size() != old_size.x * old_size.y, PackedFloat32Array());
	PackedFloat32Array current = p_source;
	for (int segments = p_source_segments; segments < p_target_segments; segments *= 2) {
		const Vector2i new_size = (old_size - Vector2i(1, 1)) * 2 + Vector2i(1, 1);
		PackedFloat32Array output;
		ERR_FAIL_COND_V(output.resize(new_size.x * new_size.y) != OK, PackedFloat32Array());
		float *result = output.ptrw();
		const float *source = current.ptr();
		const auto sample = [&](int p_x, int p_z) { return source[p_z * old_size.x + p_x]; };
		for (int z = 0; z < new_size.y; ++z) {
			for (int x = 0; x < new_size.x; ++x) {
				*result++ = subdivide_height_sample(sample, old_size, segments, x, z, p_landscape_diagonal);
			}
		}
		current = output;
		old_size = new_size;
	}
	return current;
}

void CrimsonTerrain::prepare_height_edit() {
	const int requested_resolution = get_sculpt_resolution();
	if (!_has_height_data() || height_segments_per_cell >= requested_resolution) {
		return;
	}
	ERR_FAIL_COND(height_stroke_active);
	PackedFloat32Array refined;
	if (height_edit_layers.is_enabled()) {
		const Vector2i size = cell_count * requested_resolution + Vector2i(1, 1);
		const int ratio = requested_resolution / height_segments_per_cell;
		CrimsonTerrainHeightLayers refined_layers = height_edit_layers;
		const Error error = refined_layers.remap(size, [&](const PackedFloat32Array &p_source) {
			return _refine_heightfield(p_source, cell_count, height_segments_per_cell, requested_resolution, landscape_quad_diagonal);
		}, [ratio](Vector2i p_at) {
			return (p_at + Vector2i(ratio / 2, ratio / 2)) / ratio;
		});
		ERR_FAIL_COND(error != OK);
		refined = refined_layers.compose(Rect2i(Vector2i(), size));
		ERR_FAIL_COND(refined.size() != int64_t(size.x) * size.y);
		height_edit_layers = std::move(refined_layers);
		height_edit_layers_dirty = true;
	} else {
		refined = _refine_heightfield(heights, cell_count, height_segments_per_cell, requested_resolution, landscape_quad_diagonal);
	}
	ERR_FAIL_COND(refined.is_empty());
	if (!height_erase_baseline.is_empty()) {
		height_erase_baseline = refine_height_patch(height_erase_baseline, refined, Vector2i(_sample_width(), _sample_depth()), height_segments_per_cell, requested_resolution, HEIGHT_UNDO_BLOCK, landscape_quad_diagonal);
	}
	const Dictionary visibility = build_visibility_grid_state(cell_count * requested_resolution + Vector2i(1, 1), Vector2i(), true);
	height_segments_per_cell = requested_resolution;
	heights = refined;
	if (!visibility.is_empty()) {
		_deserialize_visibility_edit_layer_state(visibility);
		visibility_composed_vertices = _compose_visibility_vertices();
		height_edit_layers_dirty = true;
	}
	if (height_edit_layers.is_enabled() || !visibility.is_empty()) {
		_update_changed_samples(Vector2i(), Vector2i(_sample_width() - 1, _sample_depth() - 1));
		return;
	}
	for (const KeyValue<Vector2i, MeshInstance3D *> &entry : preview_cells) {
		_refresh_preview_cell(entry.key);
	}
}

void CrimsonTerrain::begin_height_stroke(bool p_editor_brush) {
	ERR_FAIL_COND(height_stroke_active);
	prepare_height_edit();
	_start_height_stroke(p_editor_brush);
}

#ifdef TOOLS_ENABLED
Rect2i CrimsonTerrain::_get_landscape_heightmap_bulk_cells() const {
	return landscape_heightmap_layout.get(SNAME("bulk_components"), Rect2i(Vector2i(), cell_count));
}

int CrimsonTerrain::_get_landscape_heightmap_components_per_page() const {
	const CrimsonTerrainRenderLOD::SectionLayout section = CrimsonTerrainRenderLOD::get_section_layout(height_segments_per_cell);
	return section.is_valid() ? CrimsonTerrainHeightPublication::get_components_per_page(section.quads, section.sections) : 1;
}

void CrimsonTerrain::set_landscape_heightmap_layout(const Dictionary &p_layout) {
	Dictionary normalized;
	if (!p_layout.is_empty()) {
		const Rect2i bulk = p_layout.get(SNAME("bulk_components"), Rect2i());
		const Rect2i limits(0, 0, MAX_CELLS_PER_AXIS, MAX_CELLS_PER_AXIS);
		ERR_FAIL_COND(!bulk.has_area() || !limits.encloses(bulk));
		const Array provided = p_layout.get(SNAME("independent_components"), Array());
		TypedArray<Vector2i> independent;
		HashSet<Vector2i> seen;
		for (const Variant &entry : provided) {
			if (entry.get_type() != Variant::VECTOR2I) {
				continue;
			}
			const Vector2i cell = entry;
			if (bulk.has_point(cell) && !seen.has(cell)) {
				seen.insert(cell);
				independent.push_back(cell);
			}
		}
		independent.sort();
		normalized[SNAME("bulk_components")] = bulk;
		normalized[SNAME("independent_components")] = independent;
	}
	if (normalized != landscape_heightmap_layout) {
		landscape_heightmap_layout = normalized;
		flatten_height_layout_dirty = true;
		_clear_flatten_height_reference();
	}
}

Dictionary CrimsonTerrain::build_shifted_landscape_heightmap_layout(Vector2i p_shift) const {
	Dictionary shifted;
	Rect2i bulk = _get_landscape_heightmap_bulk_cells();
	bulk.position += p_shift;
	shifted[SNAME("bulk_components")] = bulk;
	const TypedArray<Vector2i> existing = landscape_heightmap_layout.get(SNAME("independent_components"), TypedArray<Vector2i>());
	TypedArray<Vector2i> independent;
	for (const Vector2i cell : existing) {
		independent.push_back(cell + p_shift);
	}
	shifted[SNAME("independent_components")] = independent;
	return shifted;
}

Dictionary CrimsonTerrain::build_moved_landscape_heightmap_layout(const TypedArray<Vector2i> &p_cells) const {
	const Rect2i bulk = _get_landscape_heightmap_bulk_cells();
	const int per_page = _get_landscape_heightmap_components_per_page();
	if (per_page < 2) {
		return get_landscape_heightmap_layout();
	}
	TypedArray<Vector2i> independent = landscape_heightmap_layout.get(SNAME("independent_components"), TypedArray<Vector2i>());
	independent = independent.duplicate();
	HashSet<Vector2i> split_pages;
	for (const Vector2i cell : p_cells) {
		if (bulk.has_point(cell) && !independent.has(cell)) {
			split_pages.insert((cell - bulk.position) / per_page);
		}
	}
	if (split_pages.is_empty()) {
		return get_landscape_heightmap_layout();
	}
	for (const Vector2i &page : split_pages) {
		const Vector2i first = bulk.position + page * per_page;
		const Vector2i end = (first + Vector2i(per_page, per_page)).min(bulk.get_end());
		for (int z = first.y; z < end.y; ++z) {
			for (int x = first.x; x < end.x; ++x) {
				const Vector2i cell(x, z);
				if (is_editor_terrain_component_loaded(cell) && !independent.has(cell)) {
					independent.push_back(cell);
				}
			}
		}
	}
	Dictionary result;
	result[SNAME("bulk_components")] = bulk;
	result[SNAME("independent_components")] = independent;
	return result;
}

void CrimsonTerrain::separate_landscape_component_heightmaps(const TypedArray<Vector2i> &p_cells) {
	if (p_cells.is_empty() || Object::cast_to<StreamingWorld>(get_parent())) {
		return;
	}
	const Rect2i bulk = _get_landscape_heightmap_bulk_cells();
	TypedArray<Vector2i> independent = landscape_heightmap_layout.get(SNAME("independent_components"), TypedArray<Vector2i>());
	independent = independent.duplicate();
	bool changed = false;
	for (const Vector2i cell : p_cells) {
		if (bulk.has_point(cell) && !independent.has(cell)) {
			independent.push_back(cell);
			changed = true;
		}
	}
	if (changed) {
		Dictionary layout;
		layout[SNAME("bulk_components")] = bulk;
		layout[SNAME("independent_components")] = independent;
		set_landscape_heightmap_layout(layout);
	}
}

void CrimsonTerrain::begin_landscape_height_stroke(bool p_combined, bool p_editor_brush) {
	ERR_FAIL_COND(height_stroke_active);
	begin_height_stroke(p_editor_brush);
	height_stroke_combined = p_combined;
}

void CrimsonTerrain::begin_landscape_height_publication() {
#ifdef RD_ENABLED
	RenderingServer *rendering = RenderingServer::get_singleton();
	const RenderingDevice *device = rendering ? rendering->get_rendering_device() : nullptr;
	if (!height_stroke_active || !rendering || !DisplayServer::get_singleton() ||
			!device || !DisplayServer::get_singleton()->can_any_window_draw()) {
		return;
	}
	const Vector2i size(_sample_width(), _sample_depth());
	const bool paged = device->get_device_api_name() == "Vulkan";
	if (flatten_height_size != size || paged != flatten_height_paged) {
		_clear_flatten_height_reference();
		flatten_height_size = size;
		flatten_height_paged = paged;
	}
	if (paged) {
		const int per_page = _get_landscape_heightmap_components_per_page();
		const Rect2i bulk = Object::cast_to<StreamingWorld>(get_parent()) ? Rect2i() : _get_landscape_heightmap_bulk_cells();
		if (flatten_height_layout_dirty || !flatten_height_pages.is_configured(cell_count, height_segments_per_cell, per_page, bulk)) {
			HashSet<Vector2i> independent;
			const TypedArray<Vector2i> cells = landscape_heightmap_layout.get(SNAME("independent_components"), TypedArray<Vector2i>());
			for (const Vector2i cell : cells) {
				independent.insert(cell);
			}
			_clear_flatten_height_reference();
			flatten_height_pages.configure(cell_count, height_segments_per_cell, per_page, bulk, independent);
			flatten_height_layout_dirty = false;
		}
	}
	flatten_height_capturing = true;
#endif
}

void CrimsonTerrain::end_landscape_height_publication() {
#ifdef RD_ENABLED
	if (!flatten_height_capturing) {
		return;
	}
	flatten_height_capturing = false;
	const bool captured = flatten_height_paged ? flatten_height_pages.has_captured() : !flatten_height_unsubmitted.is_empty();
	if (!captured || flatten_height_awaiting_draw != 0) {
		return;
	}
	flatten_height_awaiting_draw = ++flatten_height_next_revision;
	RenderingServer::get_singleton()->request_frame_drawn_callback(
			callable_mp_static(&_submit_flatten_height_reference).bind(get_instance_id(), flatten_height_awaiting_draw));
#endif
}

void CrimsonTerrain::_clear_flatten_height_reference() {
#ifdef RD_ENABLED
	_stop_flatten_height_resolve();
#endif
	flatten_height_pages.clear();
	flatten_height_readbacks.clear();
	flatten_height_unsubmitted = Dictionary();
	flatten_height_awaiting_draw = 0;
}

void CrimsonTerrain::_capture_flatten_height_pages(const Rect2i &p_samples) {
	const Vector2i one(1, 1);
	const Vector2i first = (p_samples.position - one).max(Vector2i()) / height_segments_per_cell;
	const Vector2i last = ((p_samples.get_end() - one) / height_segments_per_cell).min(cell_count - one);
	const Vector2i extent(height_segments_per_cell + 1, height_segments_per_cell + 1);
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i cell(x, z);
			if (!has_terrain_component(cell)) {
				continue;
			}
			// Capture both physical copies of a shared sample if this write reaches
			// their boundary. Scalar reads select the positive-side copy.
			const Rect2i component_samples(cell * height_segments_per_cell, extent);
			flatten_height_pages.capture(flatten_height_pages.page_for_component(cell), p_samples.intersection(component_samples), heights);
		}
	}
}

Vector3i CrimsonTerrain::_flatten_height_page_for_sample(Vector2i p_sample) const {
	const Vector2i cell = p_sample / height_segments_per_cell;
	const bool shared_x = p_sample.x % height_segments_per_cell == 0;
	const bool shared_z = p_sample.y % height_segments_per_cell == 0;
	const Vector2i owners[] = { cell, cell - Vector2i(shared_x, 0), cell - Vector2i(0, shared_z), cell - Vector2i(shared_x, shared_z) };
	for (const Vector2i &candidate : owners) {
		if (has_terrain_component(candidate)) {
			return flatten_height_pages.page_for_component(candidate);
		}
	}
	return Vector3i(-1, -1, -1);
}

#ifdef RD_ENABLED
void CrimsonTerrain::_submit_flatten_height_reference(ObjectID p_terrain, int64_t p_revision) {
	CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(p_terrain);
	if (!terrain || !terrain->is_inside_tree() || terrain->flatten_height_awaiting_draw != p_revision) {
		return;
	}
	terrain->flatten_height_awaiting_draw = 0;
	if (terrain->flatten_height_paged) {
		const Vector<Ref<IndependentBufferReadback>> transfers = terrain->flatten_height_pages.submit(terrain->heights);
		for (const Ref<IndependentBufferReadback> &transfer : transfers) {
			RenderingServer::get_singleton()->call_on_render_thread(
					callable_mp_static(&_request_flatten_height_page).bind(transfer));
		}
		if (!transfers.is_empty()) {
			SceneTree *tree = terrain->get_tree();
			const Callable resolve = callable_mp(terrain, &CrimsonTerrain::_resolve_flatten_height_pages);
			if (!tree->is_connected(SNAME("process_frame"), resolve)) {
				tree->connect(SNAME("process_frame"), resolve);
			}
			// A forced render can clear its redraw flag after this frame callback.
			callable_mp_static(&Main::force_redraw).call_deferred();
		}
		return;
	}
	terrain->flatten_height_readbacks.push_back({ p_revision, terrain->flatten_height_unsubmitted });
	terrain->flatten_height_unsubmitted = Dictionary();
	RenderingServer::get_singleton()->call_on_render_thread(
			callable_mp_static(&_request_flatten_height_reference).bind(p_terrain, p_revision));
}

void CrimsonTerrain::_request_flatten_height_page(const Ref<IndependentBufferReadback> &p_readback) {
	if (RenderingDevice *device = RenderingDevice::get_singleton()) {
		device->queue_independent_buffer_readback(p_readback);
	} else {
		p_readback->use_fallback();
	}
}

void CrimsonTerrain::_resolve_flatten_height_pages() {
	RenderingDevice *device = RenderingDevice::get_singleton();
	for (const Vector3i &page : flatten_height_pages.pending_pages()) {
		if (device) {
			// Each page gets its own nonblocking staging request. The editor
			// reads the prefix already staged for that page without waiting.
			device->stage_independent_buffer_readbacks(flatten_height_pages.pending_readbacks(page));
		}
		flatten_height_pages.publish_staged(page);
	}
	if (!flatten_height_pages.has_pending()) {
		_stop_flatten_height_resolve();
	}
}

void CrimsonTerrain::_stop_flatten_height_resolve() {
	if (is_inside_tree()) {
		SceneTree *tree = get_tree();
		const Callable resolve = callable_mp(this, &CrimsonTerrain::_resolve_flatten_height_pages);
		if (tree->is_connected(SNAME("process_frame"), resolve)) {
			tree->disconnect(SNAME("process_frame"), resolve);
		}
	}
}

void CrimsonTerrain::_request_flatten_height_reference(ObjectID p_terrain, int64_t p_revision) {
	RenderingDevice *device = RenderingDevice::get_singleton();
	if (device) {
		const uint8_t marker[4] = {};
		const RID buffer = device->storage_buffer_create(sizeof(marker), Span(marker, sizeof(marker)));
		if (buffer.is_valid()) {
			const Error error = device->buffer_get_data_async(buffer,
					callable_mp_static(&_flatten_height_readback_complete).bind(buffer, p_terrain, p_revision));
			if (error == OK) {
				return;
			}
			device->free_rid(buffer);
		}
	}
	_defer_flatten_height_publication(p_terrain, p_revision);
}

void CrimsonTerrain::_flatten_height_readback_complete(const PackedByteArray &p_data, RID p_buffer, ObjectID p_terrain, int64_t p_revision) {
	RenderingDevice::get_singleton()->free_rid(p_buffer);
	_defer_flatten_height_publication(p_terrain, p_revision);
}

void CrimsonTerrain::_defer_flatten_height_publication(ObjectID p_terrain, int64_t p_revision) {
	callable_mp_static(&_publish_flatten_height_reference).bind(p_terrain, p_revision).call_deferred();
}

void CrimsonTerrain::_publish_flatten_height_reference(ObjectID p_terrain, int64_t p_revision) {
	CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(p_terrain);
	if (!terrain) {
		return;
	}
	while (!terrain->flatten_height_readbacks.is_empty() && terrain->flatten_height_readbacks.front()->get().revision <= p_revision) {
		terrain->flatten_height_readbacks.pop_front();
	}
}
#endif

float CrimsonTerrain::_read_flatten_height_reference(Vector2i p_sample) const {
	if (flatten_height_size == Vector2i(_sample_width(), _sample_depth())) {
		if (flatten_height_paged) {
			float sample = 0.0f;
			if (flatten_height_pages.try_read(_flatten_height_page_for_sample(p_sample), p_sample, sample)) {
				return sample;
			}
			return heights[p_sample.y * _sample_width() + p_sample.x];
		}
		const Vector2i block = p_sample / HEIGHT_UNDO_BLOCK;
		const Variant *stored = nullptr;
		for (const FlattenHeightRevision &readback : flatten_height_readbacks) {
			stored = readback.previous_blocks.getptr(block);
			if (stored) {
				break;
			}
		}
		if (!stored) {
			stored = flatten_height_unsubmitted.getptr(block);
		}
		if (stored) {
			const PackedFloat32Array values = *stored;
			const Vector2i relative = p_sample % HEIGHT_UNDO_BLOCK;
			const int stride = MIN(HEIGHT_UNDO_BLOCK, _sample_width() - block.x * HEIGHT_UNDO_BLOCK);
			const int index = relative.y * stride + relative.x;
			if (index < values.size()) {
				return values[index];
			}
		}
	}
	return heights[p_sample.y * _sample_width() + p_sample.x];
}
#endif

void CrimsonTerrain::_start_height_stroke(bool p_editor_brush) {
	height_stroke_before = Dictionary();
	height_stroke_active = true;
	height_stroke_editor_brush = p_editor_brush;
	height_stroke_combined = height_edit_layers_combined;
	height_stroke_layer = height_edit_layers.get_selected_layer();
}

PackedFloat32Array CrimsonTerrain::_get_height_patch_block(Vector2i p_block) const {
	const Vector2i first = p_block * HEIGHT_UNDO_BLOCK;
	const Vector2i end = (first + Vector2i(HEIGHT_UNDO_BLOCK, HEIGHT_UNDO_BLOCK)).min(Vector2i(_sample_width(), _sample_depth()));
	const Vector2i extent = end - first;
	PackedFloat32Array output;
	if (extent.x <= 0 || extent.y <= 0 || first.x < 0 || first.y < 0 || output.resize(extent.x * extent.y) != OK) {
		return output;
	}
	const float *source = heights.ptr() + first.y * _sample_width() + first.x;
	float *destination = output.ptrw();
	for (int z = 0; z < extent.y; ++z) {
		std::memcpy(destination + z * extent.x, source + z * _sample_width(), extent.x * sizeof(float));
	}
	return output;
}

void CrimsonTerrain::_capture_height_patch(const Rect2i &p_samples, bool p_layer_tool) {
	const Rect2i region = p_samples.intersection(Rect2i(0, 0, _sample_width(), _sample_depth()));
	if (!region.has_area()) {
		return;
	}
#ifdef TOOLS_ENABLED
	if (flatten_height_capturing && flatten_height_paged) {
		_capture_flatten_height_pages(region);
	}
#endif
	const Vector2i first = region.position / HEIGHT_UNDO_BLOCK;
	const Vector2i last = (region.get_end() - Vector2i(1, 1)) / HEIGHT_UNDO_BLOCK;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i block(x, z);
#ifdef TOOLS_ENABLED
			if (flatten_height_capturing && !flatten_height_paged && !flatten_height_unsubmitted.has(block)) {
				flatten_height_unsubmitted[block] = _get_height_patch_block(block);
			}
#endif
			const bool baseline_needed = !height_erase_baseline.has(block);
			const bool stroke_needed = height_stroke_active && !height_stroke_before.has(block);
			if (height_edit_layers.is_enabled()) {
				if (!p_layer_tool && !pending_composite_before.has(block)) {
					pending_composite_before[block] = _get_height_patch_block(block);
				}
				if (stroke_needed && height_stroke_layer != 0) {
					height_stroke_before[block] = height_edit_layers.read_layer(height_stroke_layer, _height_layer_block_bounds(block));
				}
				if (baseline_needed) {
					height_erase_baseline[block] = _get_height_patch_block(block);
				}
				continue;
			}
			if (baseline_needed || stroke_needed) {
				const PackedFloat32Array values = _get_height_patch_block(block);
				if (baseline_needed) {
					height_erase_baseline[block] = values;
				}
				if (stroke_needed) {
					height_stroke_before[block] = values;
				}
			}
		}
	}
}

bool CrimsonTerrain::raycast_height_editor(const Vector3 &p_global_from, const Vector3 &p_global_dir, Vector3 &r_global_hit, bool p_through_holes) const {
	if (!_has_height_data() || !is_visible_in_tree() || !p_global_from.is_finite() || !p_global_dir.is_finite() || p_global_dir.is_zero_approx()) {
		return false;
	}
	const Transform3D transform = get_global_transform();
	const Transform3D inverse = transform.affine_inverse();
	const Vector3 origin = inverse.xform(p_global_from);
	const Vector3 direction = inverse.basis.xform(p_global_dir.normalized());
	if (!origin.is_finite() || !direction.is_finite()) {
		return false;
	}
	const Vector2 limit = Vector2(cell_count) * cell_size;
	const Vector2 ray_at(origin.x, origin.z);
	const Vector2 ray_delta(direction.x, direction.z);
	real_t start = 0;
	real_t end = 30000;
	for (int axis = 0; axis < 2; ++axis) {
		if (Math::is_zero_approx(ray_delta[axis])) {
			if (ray_at[axis] < 0 || ray_at[axis] > limit[axis]) {
				return false;
			}
			continue;
		}
		const real_t a = -ray_at[axis] / ray_delta[axis];
		const real_t b = (limit[axis] - ray_at[axis]) / ray_delta[axis];
		start = MAX(start, MIN(a, b));
		end = MIN(end, MAX(a, b));
	}
	if (start > end) {
		return false;
	}
	const int width = _sample_width();
	const Vector2i last_quad(width - 2, _sample_depth() - 2);
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	Vector2i at = Vector2i(((ray_at + ray_delta * start) / step).floor()).clamp(Vector2i(), last_quad);
	Vector2i increment;
	Vector2 advance;
	Vector2 next;
	for (int axis = 0; axis < 2; ++axis) {
		if (Math::is_zero_approx(ray_delta[axis])) {
			increment[axis] = 0;
			advance[axis] = Math::INF;
			next[axis] = Math::INF;
		} else {
			increment[axis] = ray_delta[axis] > 0 ? 1 : -1;
			advance[axis] = Math::abs(step / ray_delta[axis]);
			next[axis] = MAX(start, ((at[axis] + int(increment[axis] > 0)) * step - ray_at[axis]) / ray_delta[axis]);
		}
	}
	const float *samples = heights.ptr();
	const auto component_loaded = [this](const Vector2i &p_cell) {
#ifdef TOOLS_ENABLED
		return is_editor_terrain_component_loaded(p_cell);
#else
		return has_terrain_component(p_cell);
#endif
	};
	real_t current = start;
	while (at.x >= 0 && at.y >= 0 && at.x <= last_quad.x && at.y <= last_quad.y && current <= end) {
		const real_t stop = MIN(end, MIN(next.x, next.y));
		const float *row = samples + at.y * width + at.x;
		const real_t y0 = origin.y + direction.y * current;
		const real_t y1 = origin.y + direction.y * stop;
		if (MAX(y0, y1) >= MIN(MIN(row[0], row[1]), MIN(row[width], row[width + 1])) - 0.001 &&
				MIN(y0, y1) <= MAX(MAX(row[0], row[1]), MAX(row[width], row[width + 1])) + 0.001 &&
				component_loaded(at / height_segments_per_cell) &&
				(p_through_holes || !is_height_quad_hidden(at))) {
			const Vector3 entry = origin + direction * current;
			const Vector2 uv((entry.x - at.x * step) / step, (entry.z - at.y * step) / step);
			const Vector2 travel(direction.x / step, direction.z / step);
			real_t hit_distance = Math::INF;
			auto try_triangle = [&](real_t p_height, const Vector2 &p_slope, bool p_second) {
				const real_t denominator = direction.y - p_slope.dot(travel);
				if (Math::is_zero_approx(denominator)) {
					return;
				}
				const Vector2 relative = p_second && !landscape_quad_diagonal ? uv - Vector2(1, 1) : uv;
				const real_t distance = (p_height + p_slope.dot(relative) - entry.y) / denominator;
				if (distance < -0.002 || distance > stop - current + 0.002) {
					return;
				}
				// A brush centered on a shared edge or vertex must still hit the
				// surface. The generic triangle ray test excludes those points.
				constexpr real_t tolerance = 0.001;
				const Vector2 contact = uv + travel * distance;
				const real_t diagonal = landscape_quad_diagonal ? contact.y - contact.x : contact.x + contact.y - 1;
				if (contact.x >= -tolerance && contact.y >= -tolerance && contact.x <= 1 + tolerance && contact.y <= 1 + tolerance &&
						(p_second ? diagonal >= -tolerance : diagonal <= tolerance)) {
					hit_distance = MIN(hit_distance, distance);
				}
			};
			Vector2 first_slope;
			Vector2 second_slope;
			CrimsonTerrainMeshGeometry::quad_slopes(row, width, landscape_quad_diagonal, first_slope, second_slope);
			try_triangle(row[0], first_slope, false);
			try_triangle(landscape_quad_diagonal ? row[0] : row[width + 1], second_slope, true);
			if (Math::is_finite(hit_distance)) {
				r_global_hit = transform.xform(entry + direction * MAX(hit_distance, real_t(0)));
				return true;
			}
		}
		const int axis = next.x < next.y ? 0 : 1;
		current = next[axis];
		next[axis] += advance[axis];
		at[axis] += increment[axis];
	}
	return false;
}

#ifdef TOOLS_ENABLED
bool CrimsonTerrain::raycast_landscape_editor_brush(const Vector3 &p_global_from, const Vector3 &p_global_dir, real_t p_world_brush_radius, Vector3 &r_global_hit, bool p_through_holes) const {
	if (raycast_height_editor(p_global_from, p_global_dir, r_global_hit, p_through_holes)) {
		return true;
	}
	if (!_has_height_data() || !is_visible_in_tree() || !p_global_from.is_finite() || !p_global_dir.is_finite() ||
			!Math::is_finite(p_world_brush_radius) || p_world_brush_radius <= 0.0) {
		return false;
	}
	const Vector3 direction = p_global_dir.normalized();
	constexpr real_t parallel_threshold = 1e-8;
	if (Math::abs(direction.y) < parallel_threshold) {
		return false;
	}

	// Probe around the missed center ray so a brush can still reach the edge.
	// The probes are perpendicular to the ray, with staggered samples on each ring.
	const Vector3 reference_up = Math::abs(Math::abs(direction.y) - 1.0) <= parallel_threshold ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
	const Vector3 right = reference_up.cross(direction).normalized();
	const Vector3 up = direction.cross(right);
	constexpr double radius_padding = 0.5;
	constexpr double probe_spacing = 10.24;
	const double search_radius = p_world_brush_radius + radius_padding;
	const int rings = int(CLAMP(search_radius / probe_spacing, 1.0, 10.0));
	float sum_height = 0.0f;
	int hits = 0;
	for (int ring = 0; ring < rings; ++ring) {
		const double ring_radius = search_radius * (ring + 1) / rings;
		const int probes = int(CLAMP(Math::TAU * ring_radius / probe_spacing, 6.0, 12.0));
		const double phase = (ring % 2) * 0.5;
		for (int probe = 0; probe < probes; ++probe) {
			const real_t angle = float(Math::TAU * (probe + phase) / probes);
			const real_t radius = float(ring_radius);
			const Vector3 offset = (right * Math::cos(angle) + up * Math::sin(angle)) * radius;
			Vector3 probe_hit;
			if (raycast_height_editor(p_global_from + offset, direction, probe_hit, p_through_holes)) {
				sum_height += probe_hit.y;
				++hits;
			}
		}
	}
	if (hits == 0) {
		return false;
	}

	// Use the neighbor heights to extrapolate a horizontal plane, but keep the
	// projected brush center on the original ray rather than snapping to an edge.
	const real_t mean_height = sum_height / hits;
	const real_t distance = (mean_height - p_global_from.y) / direction.y;
	const Vector3 projected_hit = p_global_from + direction * distance;
	if (!projected_hit.is_finite()) {
		return false;
	}
	r_global_hit = projected_hit;
	return true;
}
#endif

void CrimsonTerrain::end_height_stroke(Dictionary &r_before, Dictionary &r_after) {
	_commit_legacy_height_layer_writes();
	r_before = Dictionary();
	r_after = Dictionary();
	for (const KeyValue<Variant, Variant> &entry : height_stroke_before) {
		const PackedFloat32Array before = entry.value;
		const PackedFloat32Array after = height_stroke_layer != 0 ? height_edit_layers.read_layer(height_stroke_layer, _height_layer_block_bounds(entry.key)) : _get_height_patch_block(entry.key);
		if (!before.is_empty() && before.size() == after.size() && std::memcmp(before.ptr(), after.ptr(), before.size() * sizeof(float)) != 0) {
			r_before[entry.key] = before;
			r_after[entry.key] = after;
		}
	}
	if (height_stroke_layer != 0 && !r_before.is_empty()) {
		r_before[SNAME("height_edit_layer")] = height_stroke_layer;
		r_after[SNAME("height_edit_layer")] = height_stroke_layer;
		r_before[SNAME("height_segments_per_cell")] = height_segments_per_cell;
		r_after[SNAME("height_segments_per_cell")] = height_segments_per_cell;
	} else if (height_segments_per_cell == SEGMENTS_PER_CELL && !r_before.is_empty()) {
		r_before[SNAME("legacy_height_grid")] = true;
		r_after[SNAME("legacy_height_grid")] = true;
	} else if (height_segments_per_cell != SEGMENTS_PER_CELL * 2 && !r_before.is_empty()) {
		r_before[SNAME("height_segments_per_cell")] = height_segments_per_cell;
		r_after[SNAME("height_segments_per_cell")] = height_segments_per_cell;
	}
	height_stroke_before = Dictionary();
	height_stroke_active = false;
	height_stroke_editor_brush = false;
	height_stroke_layer = 0;
}

Dictionary CrimsonTerrain::finish_height_stroke() {
	Dictionary before;
	Dictionary after;
	end_height_stroke(before, after);
	Dictionary result;
	result["before"] = before;
	result["after"] = after;
	return result;
}

void CrimsonTerrain::apply_height_patch(const Dictionary &p_patch) {
	if (!_has_height_data() || p_patch.is_empty()) {
		return;
	}
	if (p_patch.has(SNAME("height_edit_layer"))) {
		const int resolution = p_patch.get(SNAME("height_segments_per_cell"), 0);
		const int64_t layer = p_patch.get(SNAME("height_edit_layer"), int64_t(0));
		if (resolution != height_segments_per_cell && is_supported_height_resolution(resolution) && can_refine_height_resolution(resolution, height_segments_per_cell)) {
			const PackedFloat32Array current = height_edit_layers.read_layer(layer, Rect2i(0, 0, _sample_width(), _sample_depth()));
			if (!current.is_empty()) {
				const Vector2i patch_size = cell_count * resolution + Vector2i(1, 1);
				Dictionary mapped = refine_height_patch(p_patch, current, patch_size, resolution, height_segments_per_cell, HEIGHT_UNDO_BLOCK, landscape_quad_diagonal);
				mapped[SNAME("height_edit_layer")] = layer;
				mapped[SNAME("height_segments_per_cell")] = height_segments_per_cell;
				_apply_height_edit_layer_patch(mapped);
			}
		} else {
			_apply_height_edit_layer_patch(p_patch);
		}
		return;
	}
	// Older 128-segment patches were bare dictionaries of blocks.
	const int64_t fallback_resolution = p_patch.has(SNAME("legacy_height_grid")) ? SEGMENTS_PER_CELL : MIN(height_segments_per_cell, SEGMENTS_PER_CELL * 2);
	const int64_t patch_resolution = p_patch.get(SNAME("height_segments_per_cell"), fallback_resolution);
	ERR_FAIL_COND(!is_supported_height_resolution(patch_resolution) || !can_refine_height_resolution(int(patch_resolution), height_segments_per_cell));
	if (patch_resolution < height_segments_per_cell) {
		const Vector2i patch_size = cell_count * int(patch_resolution) + Vector2i(1, 1);
		Dictionary mapped = refine_height_patch(p_patch, heights, patch_size, int(patch_resolution), height_segments_per_cell, HEIGHT_UNDO_BLOCK, landscape_quad_diagonal);
		if (!mapped.is_empty()) {
			mapped[SNAME("height_segments_per_cell")] = height_segments_per_cell;
			apply_height_patch(mapped);
		}
		return;
	}
	const int width = _sample_width();
	const Vector2i bounds(width, _sample_depth());
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
	float *destination = heights.ptrw();
	for (const KeyValue<Variant, Variant> &entry : p_patch) {
		if (entry.key.get_type() != Variant::VECTOR2I || entry.value.get_type() != Variant::PACKED_FLOAT32_ARRAY) {
			continue;
		}
		const Vector2i block = entry.key;
		if (block.x < 0 || block.y < 0 || block.x > (bounds.x - 1) / HEIGHT_UNDO_BLOCK || block.y > (bounds.y - 1) / HEIGHT_UNDO_BLOCK) {
			continue;
		}
		const Vector2i first = block * HEIGHT_UNDO_BLOCK;
		const Vector2i extent = (first + Vector2i(HEIGHT_UNDO_BLOCK, HEIGHT_UNDO_BLOCK)).min(bounds) - first;
		const PackedFloat32Array block_samples = entry.value;
		if (block_samples.size() != extent.x * extent.y) {
			continue;
		}
		_capture_height_patch(Rect2i(first, extent));
		const float *source = block_samples.ptr();
		for (int z = 0; z < extent.y; ++z) {
			for (int x = 0; x < extent.x; ++x) {
				const float sample = source[z * extent.x + x];
				const Vector2i at = first + Vector2i(x, z);
				float &current = destination[at.y * width + at.x];
				if (Math::is_finite(sample) && sample != current) {
					current = sample;
					_mark_height_sample_cells(at, changed_cells);
					changed = true;
				}
			}
		}
	}
	if (changed) {
		_update_changed_height_cells(changed_cells);
	}
}
