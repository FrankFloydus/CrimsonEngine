#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/object/worker_thread_pool.h"
#include "core/os/os.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/mesh.h"
#include "scene/resources/packed_scene.h"

#include <algorithm>
#include <vector>

#ifdef WINDOWS_ENABLED
#include <windows.h>
#endif

namespace {
// The Windows Kit can be closed while staging. A named kernel object vanishes
// when the worker dies, without a stale lock file or a PID-reuse race.
struct SculptSaveLock {
	bool acquired = false;
#ifdef WINDOWS_ENABLED
	HANDLE handle = nullptr;
	explicit SculptSaveLock(const String &p_storage) {
		const String absolute = ProjectSettings::get_singleton()->globalize_path(p_storage).to_lower();
		const String name = "Global\\DreadTerrainSculpt." + absolute.sha256_text();
		const Char16String wide_name = name.utf16();
		handle = CreateMutexW(nullptr, FALSE, reinterpret_cast<LPCWSTR>(wide_name.get_data()));
		acquired = handle && GetLastError() != ERROR_ALREADY_EXISTS;
	}
	~SculptSaveLock() {
		if (handle) {
			CloseHandle(handle);
		}
	}
#else
	String path;
	explicit SculptSaveLock(const String &p_storage) {
		path = p_storage.path_join(".sculpt-save");
		acquired = DirAccess::make_dir_absolute(path) == OK;
	}
	~SculptSaveLock() {
		if (acquired) {
			DirAccess::remove_absolute(path);
		}
	}
#endif
};

String pending_terrain_recovery(const String &p_storage) {
	Ref<DirAccess> storage = DirAccess::open(p_storage);
	if (storage.is_null()) {
		return vformat("Cannot open terrain storage at %s.", p_storage);
	}
	storage->set_include_hidden(true);
	for (const String &directory : storage->get_directories()) {
		const String path = p_storage.path_join(directory);
#ifdef WINDOWS_ENABLED
		if (directory == ".sculpt-save") {
			return vformat("An unresolved terrain lock exists at %s. Verify ownership before removing it.", path);
		}
#endif
		if (!directory.begins_with(".bake-")) {
			continue;
		}
		Ref<DirAccess> stage = DirAccess::open(path);
		if (stage.is_null()) {
			return vformat("Cannot inspect the terrain staging directory at %s.", path);
		}
		// Staging alone cannot affect published data. A previous_* backup
		// means replacement began. Never guess which revision should survive.
		stage->set_include_hidden(true);
		for (const String &file : stage->get_files()) {
			if (file.begins_with("previous_")) {
				return vformat("Terrain publication is incomplete or in progress. Check recovery files at %s.", path);
			}
		}
	}
	return String();
}

// Only edit an existing, exclusively owned store. A copied or inherited level
// must first allocate its own storage through Godot's scene-save path.
String check_storage_owner(const String &p_scene, const String &p_storage) {
	const String directory = p_scene.get_base_dir();
	const String reference = "\"" + p_storage + "\"";
	for (const String &name : DirAccess::get_files_at(directory)) {
		if (name.get_extension().to_lower() != "tscn") {
			continue;
		}
		const String path = directory.path_join(name);
		Error error;
		const String text = FileAccess::get_file_as_string(path, &error);
		if (error != OK || text.countn(reference) != (path == p_scene ? 1 : 0)) {
			return vformat("Terrain storage %s has no unique owner. Check %s in Godot.", p_storage, path);
		}
	}
	return String();
}

struct TerrainFileDigest {
	String path;
	String hash;
};

void hash_terrain_file(void *p_data, uint32_t p_index) {
	TerrainFileDigest &file = static_cast<TerrainFileDigest *>(p_data)[p_index];
	file.hash = FileAccess::get_sha256(file.path);
}

Dictionary terrain_hashes(const String &p_scene, const String &p_storage) {
	Dictionary hashes;
	hashes[p_scene] = FileAccess::get_sha256(p_scene);
	std::vector<TerrainFileDigest> files;
	for (const String &name : DirAccess::get_files_at(p_storage)) {
		if (name.ends_with(".res") || (name.begins_with("cell_") && name.ends_with(".scn"))) {
			files.push_back({ p_storage.path_join(name), String() });
		}
	}
	// Each worker owns a single digest slot. Only the caller populates the
	// Dictionary, preserving the original revision order and failed-read checks.
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (files.size() >= 8 && pool && pool->get_thread_count() > 1) {
		const int tasks = MIN(pool->get_thread_count(), 8);
		const WorkerThreadPool::GroupID group = pool->add_native_group_task(
				hash_terrain_file, files.data(), int(files.size()), tasks, true, SNAME("Terrain revision"));
		pool->wait_for_group_task_completion(group);
	} else {
		for (TerrainFileDigest &file : files) {
			file.hash = FileAccess::get_sha256(file.path);
		}
	}
	for (const TerrainFileDigest &file : files) {
		hashes[file.path] = file.hash;
	}
	return hashes;
}

String terrain_revision(const Dictionary &p_hashes) {
	String digest;
	for (const KeyValue<Variant, Variant> &entry : p_hashes) {
		digest += String(entry.key) + "\n" + String(entry.value) + "\n";
	}
	return digest.sha256_text();
}

String check_terrain_revision(const Dictionary &p_expected, const String &p_scene, const String &p_storage) {
	const String pending = pending_terrain_recovery(p_storage);
	if (!pending.is_empty()) {
		return pending;
	}
	const Dictionary current = terrain_hashes(p_scene, p_storage);
	for (const KeyValue<Variant, Variant> &entry : p_expected) {
		if (String(entry.value).is_empty() || current.get(entry.key, Variant()) != entry.value) {
			return vformat("Terrain revision conflict at %s. The local draft was preserved.", entry.key);
		}
	}
	for (const KeyValue<Variant, Variant> &entry : current) {
		if (!p_expected.has(entry.key)) {
			return vformat("Terrain revision conflict at %s. The local draft was preserved.", entry.key);
		}
	}
	return check_storage_owner(p_scene, p_storage);
}

Vector3 sculpt_origin_offset(const Terrain &p_terrain) {
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(p_terrain.get_parent());
	return world ? world->get_global_transform().basis.xform(world->get_origin_offset()) : Vector3();
}

bool managed_partition(const Terrain &p_terrain) {
	const Node *owner = p_terrain.get_owner();
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(p_terrain.get_parent());
	return owner && owner->has_meta(SNAME("worldspace_name")) && world && world->get_parent() == owner &&
			world->get_owner() == owner && world->has_meta(SNAME("cell_offset")) && world->get_heightfield_terrain() == &p_terrain;
}

bool valid_brush_tool(const StringName &p_tool, bool p_painting) {
	if (p_tool == SNAME("smooth") || p_tool == SNAME("flatten") || p_tool == SNAME("noise") ||
			p_tool == SNAME("visibility") || p_tool == SNAME("region_selection")) {
		return true;
	}
	if (p_painting) {
		return p_tool == SNAME("paint");
	}
	return p_tool == SNAME("raise") || p_tool == SNAME("lower") || p_tool == SNAME("erase") ||
			p_tool == SNAME("ramp") || p_tool == SNAME("ridge") || p_tool == SNAME("erosion") ||
			p_tool == SNAME("hydro_erosion");
}

real_t brush_option(const Dictionary &p_settings, const StringName &p_key, real_t p_default, real_t p_min, real_t p_max) {
	const Variant *value = p_settings.getptr(p_key);
	if (!value || (value->get_type() != Variant::INT && value->get_type() != Variant::FLOAT)) {
		return p_default;
	}
	const real_t number = *value;
	return Math::is_finite(number) ? CLAMP(number, p_min, p_max) : p_default;
}

// External images selected in the Kit do not go through the project's importer.
// Retain the last decoded mask for repeated strokes, just like a resource texture.
bool read_brush_texture(const Variant &p_mask, const Ref<Texture2D> &p_previous, Ref<Texture2D> &r_texture) {
	if (p_mask.get_type() == Variant::OBJECT) {
		r_texture = p_mask;
		return r_texture.is_valid();
	}
	if (p_mask.get_type() != Variant::STRING) {
		return false;
	}
	const String path = String(p_mask).strip_edges().replace("\\", "/");
	if (path.is_empty()) {
		return true; // Use the Landscape editor's built-in mask.
	}
	if (path.begins_with("res://") && ResourceLoader::exists(path, "Texture2D")) {
		r_texture = ResourceLoader::load(path, "Texture2D");
		return r_texture.is_valid();
	}
	if (!path.is_absolute_path() || !FileAccess::exists(path)) {
		return false;
	}
	const String extension = path.get_extension().to_lower();
	if (extension != "png" && extension != "jpg" && extension != "jpeg" && extension != "webp") {
		return false;
	}
	const int64_t modified = FileAccess::get_modified_time(path);
	if (p_previous.is_valid() && String(p_previous->get_meta(SNAME("_brush_path"), String())) == path &&
			int64_t(p_previous->get_meta(SNAME("_brush_modified"), -1)) == modified) {
		r_texture = p_previous;
		return true;
	}
	Ref<Image> image;
	image.instantiate();
	if (image->load(path) != OK || image->is_empty()) {
		return false;
	}
	r_texture = ImageTexture::create_from_image(image);
	if (r_texture.is_null()) {
		return false;
	}
	r_texture->set_meta(SNAME("_brush_path"), path);
	r_texture->set_meta(SNAME("_brush_modified"), modified);
	return true;
}

bool read_brush_profile(const Dictionary &p_settings, const StringName &p_tool, const Ref<Texture2D> &p_previous, Terrain::LandscapeEditorBrushSettings &r_profile) {
	if (p_tool == SNAME("ramp") || p_tool == SNAME("ridge")) {
		return true;
	}
	if (p_tool != SNAME("erase")) {
		r_profile.shape = int(brush_option(p_settings, SNAME("shape"), 0, 0, 3));
	}
	if (r_profile.shape == Terrain::SCULPT_BRUSH_CIRCLE) {
		r_profile.falloff_curve = int(brush_option(p_settings, SNAME("falloff_curve"), 0, 0, 3));
		return true;
	}
	if (r_profile.shape == Terrain::SCULPT_BRUSH_COMPONENT) {
		r_profile.component_size = int(brush_option(p_settings, SNAME("component_size"), 1, 1, 64));
		r_profile.component_include_border = p_settings.get(SNAME("component_include_border"), true);
		return true;
	}
	r_profile.texture_channel = int(brush_option(p_settings, SNAME("texture_channel"), 0, 0, 3));
	r_profile.auto_rotate = p_settings.get(SNAME("auto_rotate"), true);
	r_profile.rotation_degrees = brush_option(p_settings, SNAME("rotation_degrees"), 0, -360, 360);
	r_profile.pattern_scale = brush_option(p_settings, SNAME("pattern_scale"), 0.5, 0.005, 5);
	r_profile.pattern_pan = Vector2(brush_option(p_settings, SNAME("pan_u"), 0.5, 0, 1), brush_option(p_settings, SNAME("pan_v"), 0.5, 0, 1));
	r_profile.pattern_world_space = p_settings.get(SNAME("pattern_world_space"), false);
	r_profile.pattern_world_origin = Vector2(brush_option(p_settings, SNAME("origin_x"), 0, -1000000, 1000000), brush_option(p_settings, SNAME("origin_z"), 0, -1000000, 1000000));
	r_profile.pattern_world_rotation_degrees = r_profile.rotation_degrees;
	r_profile.pattern_world_centered = p_settings.get(SNAME("pattern_world_centered"), false);
	r_profile.pattern_world_repeat_m = brush_option(p_settings, SNAME("pattern_world_repeat_m"), 32, 0.005, 10000);
	return read_brush_texture(p_settings.get(SNAME("texture"), String()), p_previous, r_profile.texture);
}

Dictionary visibility_snapshot(const Terrain &p_terrain) {
	Dictionary state;
	state[SNAME("legacy")] = p_terrain.get_height_visibility();
	state[SNAME("vertices")] = p_terrain.get_visibility_edit_layer_state();
	return state;
}
} // namespace

Error Terrain::hydrate_terrain_source() {
	if (sculpt_session || terrain_save_in_progress || height_stroke_active || foliage_stroke_active || editor_paint_stroke_active ||
			!dirty_cells.is_empty() || height_edit_layers_dirty || paint_target_state_dirty || foliage_dirty) {
		return ERR_BUSY;
	}
	if (!has_terrain() || !storage_path.begins_with("res://") || storage_path != storage_path.simplify_path() || storage_path.length() <= 6) {
		return ERR_INVALID_PARAMETER;
	}
	const Error error = _load_heightfield(true);
	if (error != OK) {
		return error;
	}
	return _load_foliage();
}

Dictionary Terrain::open_sculpt_session(Node *p_scene, const String &p_scene_sha256) {
	if (sculpt_session) {
		return _sculpt_status();
	}
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent());
	if (Engine::get_singleton()->is_editor_hint() || !is_inside_tree() || !world || world->get_heightfield_terrain() != this ||
			world->get_cell_size() != cell_size || !p_scene || get_owner() != p_scene || !can_save_scene_data(p_scene) ||
			p_scene->get_scene_inherited_state().is_valid() || !get_scene_file_path().is_empty()) {
		return _sculpt_status("Sculpt requires a direct Terrain owned by the saved streaming level.");
	}
	const String scene = p_scene->get_scene_file_path();
	if (!scene.begins_with("res://") || !scene.ends_with(".tscn") || scene != scene.simplify_path() ||
			!storage_path.begins_with("res://") || storage_path != storage_path.simplify_path() || storage_path.length() <= 6) {
		return _sculpt_status("Save the level and its terrain storage in the project before sculpting.");
	}
	const String pending = pending_terrain_recovery(storage_path);
	if (!pending.is_empty()) {
		return _sculpt_status(pending);
	}
	const Dictionary hashes = terrain_hashes(scene, storage_path);
	if (!p_scene_sha256.is_empty() && hashes[scene] != p_scene_sha256) {
		return _sculpt_status(vformat("The level changed since it was opened. Reload %s.", scene));
	}
	if (!hashes.has(storage_path.path_join("ground_material.res")) || !hashes.has(get_distant_heightfield_path())) {
		return _sculpt_status(vformat("Bake the terrain in Godot before editing %s.", storage_path));
	}
	for (int z = 0; z < cell_count.y; ++z) {
		for (int x = 0; x < cell_count.x; ++x) {
			const Vector2i cell(x, z);
			if (has_terrain_component(cell) && !hashes.has(get_cell_scene_path(cell))) {
				return _sculpt_status(vformat("Missing baked terrain cell %s.", get_cell_scene_path(cell)));
			}
		}
	}
	const Error error = hydrate_terrain_source();
	if (error != OK || !_has_height_data()) {
		return _sculpt_status(vformat("Could not validate terrain source data in %s (error %d).", storage_path, error));
	}
	const String conflict = check_terrain_revision(hashes, scene, storage_path);
	if (!conflict.is_empty()) {
		return _sculpt_status(conflict);
	}
	sculpt_session = std::make_unique<SculptSession>();
	sculpt_session->scene = scene;
	sculpt_session->storage = storage_path;
	sculpt_session->hashes = hashes;
	sculpt_session->revision = terrain_revision(hashes);
	return _sculpt_status();
}

Dictionary Terrain::_sculpt_status(const String &p_error) const {
	Dictionary status;
	status["ok"] = p_error.is_empty();
	status["error"] = p_error;
	if (sculpt_session) {
		const SculptSession &session = *sculpt_session;
		status["revision"] = session.revision;
		status["scene_revision"] = session.hashes[session.scene];
		const bool active = height_stroke_active || editor_paint_stroke_active || session.auxiliary_active;
		status["dirty"] = session.cursor != session.published || (active && session.tool != SNAME("region_selection"));
		status["has_selection"] = has_height_region_mask();
		status["active"] = active;
		// The Kit interleaves session-only visibility changes with actual
		// height patches. Empty or cancelled strokes never advance this cursor.
		status["history_cursor"] = session.cursor;
		status["can_undo"] = !active && session.cursor > 0;
		status["can_redo"] = !active && session.cursor < session.history.size();
		status["dirty_cells"] = dirty_cells.size();
		status["baked_cells"] = session.baked_cells;
		status["bake_ms"] = session.bake_ms;
		status["sample_ms"] = session.sample_ms;
	}
	return status;
}

Variant Terrain::sculpt_hit(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius) const {
	if (!sculpt_session || !is_inside_tree() || !Math::is_finite(p_radius) || p_radius <= 0 ||
			!p_origin.is_finite() || !p_direction.is_finite() || p_direction.is_zero_approx()) {
		return Variant();
	}
	const Vector3 offset = sculpt_origin_offset(*this);
	Vector3 hit;
	if (raycast_landscape_editor_brush(p_origin + offset, p_direction, p_radius, hit, true)) {
		return hit - offset;
	}
	return Variant();
}

void Terrain::apply_landscape_sculpt_tick(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_delta, real_t p_falloff, bool p_lower, bool p_clay) {
	const real_t frame_seconds = p_delta > 0.0 ? MIN(p_delta, real_t(0.1)) : real_t(1.0 / 60.0);
	const real_t distance = p_strength * p_radius * p_pressure * frame_seconds * 3.0;
	apply_landscape_editor_sculpt(p_points, p_radius, p_lower ? -distance : distance, p_falloff, p_clay);
}

real_t Terrain::kit_manual_coverage_at(Vector2 p_at) const {
	StringName picked;
	real_t strongest;
	return MIN(real_t(1), manual_paint_weights(p_at, _project_paint_targets(p_at), get_visible_paint_target_keys(), picked, strongest));
}

real_t Terrain::manual_paint_weights(const Vector2 &at, const Color &projected, const PackedStringArray &keys, StringName &picked, real_t &strongest) const {
	real_t sum = 0;
	strongest = 0;
	picked = SNAME("base");
	for (int i = 1; i < keys.size(); ++i) {
		const StringName key = keys[i];
		if (is_deleted_paint_target(key) || get_paint_target_material(key).is_null()) {
			continue;
		}
		const real_t weight = i < PAINT_LAYER_COUNT ? projected[i - 1] : _sample_paint_target(key, at);
		sum += weight;
		if (weight > strongest) {
			strongest = weight;
			picked = key;
		}
	}
	return sum;
}

StringName Terrain::pick_paint_target(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius) const {
	const Variant contact = sculpt_hit(p_origin, p_direction, p_radius);
	if (contact.get_type() != Variant::VECTOR3) {
		return StringName();
	}
	const Vector3 local = to_local(Vector3(contact) + sculpt_origin_offset(*this));
	const Vector2 at = Vector2(local.x, local.z) / cell_size;
	const Color projected = _project_paint_targets(at);
	real_t strongest;
	StringName picked;
	const PackedStringArray keys = get_visible_paint_target_keys();
	const real_t sum = manual_paint_weights(at, projected, keys, picked, strongest);
	const real_t available = MAX(real_t(0), 1 - sum);
	real_t base = available;
	const PackedFloat32Array generated = _generated_weights_at(at);
	if (!generated.is_empty()) {
		const Array paths = kit_generated_targets().keys();
		for (int i = 0; i < MIN(paths.size(), generated.size()); ++i) {
			const String path = paths[i];
			const real_t amount = available * generated[i];
			base -= amount;
			if (amount <= 0) {
				continue;
			}
			StringName key("@generated:" + path);
			real_t contribution = amount;
			for (int j = 1; j < keys.size(); ++j) {
				const Ref<Material> material = get_paint_target_material(keys[j]);
				if (material.is_valid() && material->get_path() == path && !is_deleted_paint_target(keys[j])) {
					key = keys[j];
					contribution += j < PAINT_LAYER_COUNT ? projected[j - 1] : _sample_paint_target(key, at);
					break;
				}
			}
			if (contribution > strongest) {
				strongest = contribution;
				picked = key;
			}
		}
	}
	return strongest > base ? picked : SNAME("base");
}

PackedVector3Array Terrain::sculpt_selection_points(int p_limit) const {
	PackedVector3Array points;
	if (!sculpt_session || !is_inside_tree() || height_region_selection.is_empty() || p_limit <= 0) {
		return points;
	}
	// The Kit draws a sparse overlay. Keep it bounded even when whole cells
	// are selected and never copy the full terrain into the bridge.
	const int limit = MIN(p_limit, 16384);
	const int block_side = get_height_region_mask_state()[SNAME("block_side")];
	const int stride = MAX(1, int(Math::ceil(Math::sqrt(real_t(height_region_selection.size()) / limit) * block_side)));
	const Vector3 offset = sculpt_origin_offset(*this);
	const int width = _sample_width();
	const int depth = _sample_depth();
	for (const KeyValue<Variant, Variant> &entry : height_region_selection) {
		const Vector2i origin = Vector2i(entry.key) * block_side;
		const PackedFloat32Array weights = entry.value;
		for (int z = (stride - origin.y % stride) % stride; z < block_side && origin.y + z < depth; z += stride) {
			for (int x = (stride - origin.x % stride) % stride; x < block_side && origin.x + x < width; x += stride) {
				if (weights[z * block_side + x] <= 0.0f) {
					continue;
				}
				const Vector2i at = origin + Vector2i(x, z);
				const Vector3 local(at.x * height_region_selection_step, heights[at.y * width + at.x], at.y * height_region_selection_step);
				points.push_back(to_global(local) - offset);
				if (points.size() == limit) {
					return points;
				}
			}
		}
	}
	return points;
}

bool Terrain::sculpt_sample(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius, real_t p_strength, bool p_lower, real_t p_delta, bool p_begin, real_t p_falloff, const StringName &p_tool, const Dictionary &p_settings) {
	return _sample_terrain_brush(p_origin, p_direction, p_radius, p_strength, p_lower, p_delta, p_begin, StringName(), p_falloff, 1.0, p_tool.is_empty() ? SNAME("raise") : p_tool, p_settings);
}

bool Terrain::paint_sample(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius, real_t p_strength, bool p_erase, real_t p_delta, bool p_begin, const StringName &p_target, real_t p_falloff, real_t p_opacity, const StringName &p_tool, const Dictionary &p_settings) {
	if (p_target.is_empty() && p_tool != SNAME("visibility") && p_tool != SNAME("region_selection")) {
		return false;
	}
	return _sample_terrain_brush(p_origin, p_direction, p_radius, p_strength, p_erase, p_delta, p_begin, p_target.is_empty() ? SNAME("base") : p_target, p_falloff, p_opacity, p_tool.is_empty() ? SNAME("paint") : p_tool, p_settings);
}

bool Terrain::_sample_terrain_brush(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius, real_t p_strength, bool p_invert, real_t p_delta, bool p_begin, const StringName &p_target, real_t p_falloff, real_t p_opacity, const StringName &p_tool, const Dictionary &p_settings) {
	const bool painting = !p_target.is_empty();
	const bool visibility = p_tool == SNAME("visibility");
	const bool selection = p_tool == SNAME("region_selection");
	const bool mask = visibility || selection;
	if (!sculpt_session || terrain_save_in_progress || !valid_brush_tool(p_tool, painting) ||
			p_begin == (height_stroke_active || editor_paint_stroke_active || sculpt_session->auxiliary_active) ||
			(!p_begin && (p_tool != sculpt_session->tool || painting != sculpt_session->texture_stroke)) ||
			!Math::is_finite(p_delta) || !Math::is_finite(p_falloff) || p_falloff < 0 || p_falloff > 1 ||
			!Math::is_finite(p_opacity) || p_opacity < 0 || p_opacity > 1 ||
			!Math::is_finite(p_strength) || p_strength <= 0 || p_strength > 1 ||
			(!selection && !(painting || visibility ? can_edit_paint_targets() : can_edit_active_height_edit_layer()))) {
		return false;
	}
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	SculptSession &session = *sculpt_session;
	if (painting && !mask && p_begin) {
		// Record selection is keyed by name, never by row in the Kit's sorted list.
		const String requested = p_target;
		const bool generated = requested.begins_with("@generated:") && p_tool == SNAME("paint");
		session.cover_base = requested == "@base" && p_tool == SNAME("paint");
		session.paint_path = String();
		session.cut_key = StringName();
		session.edited_cuts.clear();
		session.stroke_palette = Dictionary();
		const PackedStringArray keys = get_visible_paint_target_keys();
		int slot = session.cover_base ? 0 : keys.find(requested);
		if (generated) {
			session.paint_path = requested.trim_prefix("@generated:");
			if (!session.paint_path.begins_with("res://") || session.paint_path != session.paint_path.simplify_path()) {
				return false;
			}
			// A negative dab needs no palette entry. A positive dab registers
			// the material as part of this same undoable stroke below.
			slot = 0;
			for (int i = 1; i < keys.size(); ++i) {
				const Ref<Material> material = get_paint_target_material(keys[i]);
				if (material.is_valid() && material->get_path() == session.paint_path && !is_deleted_paint_target(keys[i])) {
					slot = i;
					break;
				}
			}
		} else if (slot < 0 || is_deleted_paint_target(p_target) || (slot != 0 && get_paint_target_material(p_target).is_null())) {
			return false;
		} else if (slot != 0 && p_tool == SNAME("paint")) {
			session.paint_path = get_paint_target_material(p_target)->get_path();
		}
		if (!session.paint_path.is_empty() && (generated || kit_generated_targets().has(session.paint_path))) {
			session.cut_key = _generated_cut_key(session.paint_path);
		}
		session.paint_slot = slot;
	}
	if (p_begin) {
		LandscapeEditorBrushSettings profile;
		if (!read_brush_profile(p_settings, p_tool, landscape_editor_brush.texture, profile)) {
			return false;
		}
		set_landscape_editor_brush_settings(profile);
	}
	const Dictionary &settings = p_begin ? p_settings : session.settings;
	const bool component = landscape_editor_brush.shape == SCULPT_BRUSH_COMPONENT;
	const int restriction = int(brush_option(settings, SNAME("restriction"), 0, 0, 3));
	const int max_layers = int(brush_option(settings, SNAME("max_layers"), 0, 0, 64));
	const bool restore = p_tool == SNAME("paint") && session.paint_slot == 0 && !session.cover_base && session.cut_key.is_empty();
	const int allow_action = !restore && session.paint_slot > 0 && p_tool == SNAME("paint") && restriction == 3 ? int(brush_option(settings, SNAME("allow_list_action"), 0, -1, 1)) : 0;
	if (component && allow_action != 0) {
		return false;
	}
	Vector3 hit;
	if (const Variant *shared = p_settings.getptr(SNAME("partition_hit"))) {
		// A border dab has exactly one contact in render space. Adjacent
		// partitions cannot raycast the same ray when its centre lies outside.
		if (!managed_partition(*this) || shared->get_type() != Variant::VECTOR3 ||
				!Math::is_finite(p_radius) || p_radius <= 0.0 || !Vector3(*shared).is_finite()) {
			return false;
		}
		hit = Vector3(*shared) + sculpt_origin_offset(*this);
		const Vector3 local = to_local(hit);
		const Vector2 point(local.x, local.z);
		const Vector2 nearest = point.clamp(Vector2(), Vector2(cell_count * cell_size));
		const real_t radius = _landscape_editor_local_radius(p_radius);
		const real_t extent = component ? real_t(landscape_editor_brush.component_size * cell_size) * Math::SQRT2 : radius;
		if (!local.is_finite() || !Math::is_finite(radius) || radius <= 0.0 || point.distance_squared_to(nearest) > extent * extent) {
			return false;
		}
	} else {
		const Variant contact = sculpt_hit(p_origin, p_direction, p_radius);
		if (contact.get_type() != Variant::VECTOR3) {
			return false;
		}
		hit = Vector3(contact) + sculpt_origin_offset(*this);
	}
	Rect2i components;
	if (component) {
		components = get_landscape_component_brush_rectangle(hit, landscape_editor_brush.component_size).intersection(Rect2i(Vector2i(), cell_count));
		if (!components.has_area()) {
			return false;
		}
	}
	if (restriction != 0 && (visibility || (painting && !selection && !restore && !component && allow_action == 0)) &&
			!can_apply_editor_paint_at_hover(hit, p_radius, session.paint_slot, restriction, max_layers, p_begin, visibility)) {
		return false;
	}
	const bool paint_pass = painting && p_tool == SNAME("paint") && allow_action == 0;
	const bool new_pass = p_begin || (paint_pass && !restore && session.paint_pass_inverted != p_invert);
	Vector<Vector3> points;
	if (!new_pass && !_landscape_editor_uses_single_stamp()) {
		// Include the previous contact so a sparse drag covers the same
		// segment as a dense drag, including the first half radius.
		if (paint_pass && hit != session.last_hit && !component) {
			points.push_back(session.last_hit);
		}
		// Subsample fast pointer motion at most as densely as the editor tick.
		const int count = CLAMP(int(Math::ceil(session.last_hit.distance_to(hit) / p_radius * 2)), 1, 10);
		for (int i = 1; i < count; ++i) {
			points.push_back(session.last_hit.lerp(hit, real_t(i) / count));
		}
	}
	points.push_back(hit);
	if (is_landscape_editor_brush_blocked(points.span(), p_radius)) {
		return false;
	}
	// Kit has no hover ticks. Seed auto-rotation at the first contact and
	// still apply the dab, then follow motion only within this stroke.
	if (landscape_editor_brush.shape == SCULPT_BRUSH_ALPHA && landscape_editor_brush.auto_rotate) {
		if (p_begin) {
			landscape_editor_alpha_position = Vector2();
			prepare_landscape_editor_brush_tick(hit, start);
		} else {
			move_landscape_editor_brush(hit, start);
		}
	}
	const int direction = int(brush_option(settings, SNAME("direction"), 0, 0, !painting && p_tool == SNAME("flatten") ? 4 : 2));
	const bool repick = !painting && p_tool == SNAME("flatten") && bool(settings.get(SNAME("pick_each_apply"), false));
	const bool slope = direction < 3 && !settings.has(SNAME("target_height")) && bool(settings.get(SNAME("match_slope"), false));
	if (repick && !p_begin && !sample_landscape_flatten_target(points[0], slope, height_edit_layers_combined, session.path.write[0], session.path.write[1])) {
		return false;
	}
	if (paint_pass && new_pass && session.paint_slot == 0 && !session.cut_key.is_empty()) {
		// If Shift was held on press a manual slot may only become necessary
		// now. Keep the original stroke snapshot, including the first pass.
		const Ref<Material> base = get_paint_target_material(SNAME("base"));
		session.cover_base = !p_invert && base.is_valid() && base->get_path() == session.paint_path;
		if (!p_invert && !session.cover_base) {
			Dictionary add;
			add["op"] = "add";
			add["material"] = session.paint_path;
			session.stroke_palette = capture_kit_palette();
			if (!p_begin) {
				end_editor_paint_stroke();
			}
			const String error = edit_kit_palette(add);
			if (error.is_empty()) {
				const PackedStringArray keys = get_visible_paint_target_keys();
				for (int i = 1; i < keys.size(); ++i) {
					const Ref<Material> material = get_paint_target_material(keys[i]);
					if (material.is_valid() && material->get_path() == session.paint_path) {
						session.paint_slot = i;
						break;
					}
				}
				if (session.paint_slot == 0) {
					restore_kit_palette(session.stroke_palette);
				}
			}
			if (!p_begin) {
				begin_editor_paint_stroke();
				paint_stroke_gamma = brush_option(settings, SNAME("gamma"), 1.0, 0.1, 5);
				session.stroke_palette["weights"] = session.paint_before;
			}
			if (session.paint_slot == 0) {
				session.stroke_palette = Dictionary();
				return false;
			}
		}
	}
	if (p_begin) {
		session.tool = p_tool;
		session.texture_stroke = painting;
		session.settings = p_settings.duplicate();
		session.path.clear();
		session.partition_samples = Rect2i();
		session.edges_finished = false;
		if (p_tool == SNAME("flatten")) {
			if (painting) {
				uint8_t target = 0;
				if (p_settings.has(SNAME("target_weight"))) {
					target = uint8_t(Math::round(brush_option(p_settings, SNAME("target_weight"), 0.0, 0.0, 1.0) * 255));
				} else if (!sample_editor_paint_target(hit, session.paint_slot, target)) {
					return false;
				}
				session.anchor = target;
			} else {
				Vector3 anchor = hit;
				Vector3 normal;
				if (!repick && p_settings.has(SNAME("target_height"))) {
					anchor.y = brush_option(p_settings, SNAME("target_height"), hit.y, -1000000, 1000000);
				} else if (!sample_landscape_flatten_target(hit, slope, height_edit_layers_combined, anchor, normal)) {
					return false;
				}
				session.path.push_back(anchor);
				session.path.push_back(normal);
			}
		}
		if (mask) {
			session.auxiliary_active = true;
			session.mask_before = selection ? get_height_region_mask_state() : visibility_snapshot(*this);
		} else if (painting) {
			begin_editor_paint_stroke();
			paint_stroke_gamma = brush_option(settings, SNAME("gamma"), 1.0, 0.1, 5);
			session.paint_changed = false;
			session.paint_before = get_paint_weights();
		} else {
			// A sparse height patch cannot undo a change in resolution.
			_start_height_stroke(true);
			begin_foliage_stroke();
		}
	}

	if (paint_pass && new_pass) {
		_ensure_paint_target_grid();
		_initialize_paint_edit_layers();
		// Blocks are copy-on-write. Snapshot just the active layer's map,
		// never the composite (which also includes underlying paint).
		session.paint_pass_sources = paint_edit_layer_base == 0 ? paint_target_maps.duplicate() :
				Dictionary(paint_edit_layer_maps.get(height_edit_layers.get_selected_layer(), Dictionary()));
		session.paint_pass_inverted = p_invert;
	}

	// Wheel shortcuts can change the active radius and strength mid-stroke.
	// Keep the operation, layer, anchor and advanced options fixed until release.
	session.radius = p_radius;
	session.strength = p_strength;
	session.falloff = p_falloff;
	session.opacity = p_opacity;
	session.last_hit = hit;
	if (!mask && session.settings.has(SNAME("partition_hit"))) {
		const int pitch = painting ? get_paint_segments_per_cell() : height_segments_per_cell;
		const real_t scale = real_t(pitch) / cell_size;
		const Vector3 local = to_local(hit);
		const Vector2 center(local.x * scale, local.z * scale);
		const real_t extent = _landscape_editor_local_radius(p_radius) * scale + 1;
		const Vector2 span(extent, extent);
		const Vector2 limit(cell_count * pitch);
		const Vector2i low = (center - span).floor().clamp(Vector2(), limit);
		const Vector2i high = (center + span).ceil().clamp(Vector2(), limit);
		const Rect2i samples = component ? Rect2i(components.position * pitch, components.size * pitch + Vector2i(1, 1)) : Rect2i(low, high - low + Vector2i(1, 1));
		session.partition_samples = session.partition_samples.has_area() ? session.partition_samples.merge(samples) : samples;
	}
	const bool detail = settings.get(SNAME("detail_smooth"), p_tool == SNAME("hydro_erosion"));
	const real_t detail_scale = brush_option(settings, SNAME("detail_scale"), p_tool == SNAME("hydro_erosion") ? 0.01 : 0.3, 0.0, 0.99);
	const int kernel = int(brush_option(settings, SNAME("kernel"), 4, 1, 31));
	const real_t scale = brush_option(settings, SNAME("noise_scale"), p_tool == SNAME("noise") ? 128 : 60, 1, 512);
	if (selection) {
		apply_height_region_mask_tick(points, p_radius, p_strength, p_falloff, p_invert);
		if (has_height_region_mask()) {
			set_height_region_mask_enabled(true);
			set_height_region_mask_inverted(settings.get(SNAME("invert_selection"), false));
		}
	} else if (visibility) {
		apply_editor_visibility_tick(points, p_radius, !p_invert, p_falloff);
	} else if (painting) {
		const int slot = session.paint_slot;
		const bool use_target = settings.has(SNAME("target_weight"));
		const real_t weight = brush_option(settings, SNAME("target_weight"), 1.0, 0.0, 1.0);
		if (p_tool == SNAME("smooth")) {
			smooth_editor_paint_target(points, p_radius, p_falloff, slot, p_strength, 1.0, kernel, detail, detail_scale, restriction, max_layers);
		} else if (p_tool == SNAME("flatten")) {
			flatten_editor_paint_target(points, p_radius, p_falloff, slot, p_strength, 1.0, uint8_t(session.anchor), direction, restriction, max_layers);
		} else if (p_tool == SNAME("noise")) {
			paint_landscape_noise(points, p_radius, p_strength, 1.0, p_falloff, slot, scale, direction, use_target, weight, restriction, max_layers);
		} else {
			// An allow-list addition can change metadata without writing a single
			// sample. Keep its exact revision in the same history as paint strokes.
			if (allow_action != 0) {
				const StringName target = _editor_paint_target_key(slot);
				for (const Vector2i &cell : _landscape_paint_overlapped_components(points, p_radius, false)) {
					if (is_paint_component_allowed(target, cell) != (allow_action > 0)) {
						session.paint_changed = true;
						dirty_cells.insert(cell);
					}
				}
			}
			const int exclusive = int(brush_option(settings, SNAME("exclusive_mode"), 1, 0, 3));
			apply_editor_paint_tick(points, p_radius, p_strength, p_falloff, restore ? -1 : slot, p_invert, use_target, weight,
					1.0, settings.get(SNAME("alternate"), false), exclusive, restore ? 0 : restriction, max_layers, allow_action);
		}
	} else if (p_tool == SNAME("ramp") || p_tool == SNAME("ridge")) {
		// Deferred tools must only modify the terrain once, on release.
		if (p_begin || (p_tool == SNAME("ridge") && session.path[session.path.size() - 1].distance_to(hit) >= MAX(real_t(cell_size) / height_segments_per_cell, p_radius * real_t(0.05)))) {
			session.path.push_back(hit);
		}
	} else {
		begin_landscape_height_publication();
		if (p_tool == SNAME("smooth")) {
			smooth_landscape_editor_brush(points, p_radius, p_falloff, p_strength, kernel, detail, detail_scale);
		} else if (p_tool == SNAME("flatten")) {
			const real_t interval_cm = brush_option(settings, SNAME("terrace_interval"), 1, 0.01, 327.68) * 100;
			flatten_landscape_editor_brush(points, p_radius, p_falloff, p_strength, session.path[0], direction, session.path[1],
					interval_cm, brush_option(settings, SNAME("terrace_smoothness"), 0.0001, 0.0001, 1));
		} else if (p_tool == SNAME("erosion")) {
			sculpt_landscape_erosion(points, p_radius, p_strength, 1.0, p_falloff,
					int(brush_option(settings, SNAME("talus"), 64, 0, 256)), int(brush_option(settings, SNAME("iterations"), 28, 1, 300)),
					scale, direction, settings.get(SNAME("layer_hardness"), false));
		} else if (p_tool == SNAME("hydro_erosion")) {
			sculpt_landscape_hydro(points, p_radius, p_strength, 1.0, p_falloff,
					int(brush_option(settings, SNAME("rainfall"), 128, 1, 512)), brush_option(settings, SNAME("sediment"), 0.3, 0.1, 1.0),
					int(brush_option(settings, SNAME("iterations"), 75, 1, 300)), scale, MIN(direction, 1), detail, detail_scale);
		} else if (p_tool == SNAME("noise")) {
			sculpt_landscape_noise(points, p_radius, p_strength, 1.0, p_falloff, scale, direction);
		} else if (p_tool == SNAME("erase")) {
			erase_landscape_editor_brush(points, p_radius, p_falloff, p_strength);
		} else {
			apply_landscape_sculpt_tick(points, p_radius, p_strength, 1.0, p_delta, p_falloff, (p_tool == SNAME("lower")) != p_invert, settings.get(SNAME("clay"), false));
		}
		end_landscape_height_publication();
	}
	session.sample_ms = (OS::get_singleton()->get_ticks_usec() - start) / 1000.0;
	return true;
}

void Terrain::_apply_deferred_sculpt_tool() {
	SculptSession &session = *sculpt_session;
	if (session.path.is_empty() || (session.tool != SNAME("ramp") && session.tool != SNAME("ridge"))) {
		return;
	}
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	begin_landscape_height_publication();
	if (session.tool == SNAME("ramp")) {
		apply_landscape_editor_ramp(session.path[0], session.last_hit, session.radius * 2, session.falloff);
	} else {
		const real_t rise = brush_option(session.settings, SNAME("rise"), session.strength * session.radius, 0.0, 100000.0);
		apply_mountain_ridge(session.path, session.radius * 2, rise);
	}
	end_landscape_height_publication();
	session.path.clear();
	session.sample_ms = (OS::get_singleton()->get_ticks_usec() - start) / 1000.0;
}

void Terrain::_copy_partition_edge(const Terrain &p_source, const Rect2i &p_area, Vector2i p_source_delta) {
	if (editor_paint_stroke_active) {
		const int pitch = get_paint_segments_per_cell();
		Rect2i changed;
		// Restore Automatic and exclusive blend groups may touch more than one target.
		PackedStringArray targets = p_source.get_paint_targets_in_material_order();
		// Do not overwrite another material's local corrections on this edge.
		for (const Terrain *owner : { &p_source, static_cast<const Terrain *>(this) }) {
			if (owner->sculpt_session) {
				for (const StringName &cut : owner->sculpt_session->edited_cuts) {
					if (!targets.has(String(cut))) {
						targets.push_back(String(cut));
					}
				}
			}
		}
		for (const String &target : targets) {
			StringName key(target);
			const Ref<Material> source = p_source.get_paint_target_material(key);
			if (source.is_valid() && key != SNAME("base") && source != get_paint_target_material(key)) {
				key = StringName();
				for (const String &other : get_visible_paint_target_keys()) {
					if (other != "base" && get_paint_target_material(other) == source) {
						key = other;
						break;
					}
				}
				if (key.is_empty()) {
					continue;
				}
			}
			if (sculpt_session->tool != SNAME("paint") && key != _editor_paint_target_key(sculpt_session->paint_slot)) {
				continue;
			}
			const Rect2i edited = _edit_paint_samples(key, p_area, [&](const Vector2i &p_at, uint8_t) -> uint8_t {
				const real_t weight = p_source._sample_active_paint_edit_layer(target, Vector2(p_at + p_source_delta) / pitch);
				return uint8_t(Math::round(CLAMP(weight, real_t(0), real_t(1)) * 255));
			});
			if (edited.has_area()) {
				changed = changed.has_area() ? changed.merge(edited) : edited;
			}
		}
		_refresh_paint_target_cells(changed);
		return;
	}
	Vector<float> samples;
	ERR_FAIL_COND(samples.resize(p_area.get_area()) != OK);
	float *out = samples.ptrw();
	const Vector2i start = p_area.position + p_source_delta;
	for (int z = 0; z < p_area.size.y; ++z) {
		const float *row = p_source.heights.ptr() + (start.y + z) * p_source._sample_width() + start.x;
		std::copy_n(row, p_area.size.x, out);
		out += p_area.size.x;
	}
	_apply_advanced_sculpt_samples(p_area, samples, false);
}

void Terrain::_finish_partition_edges() {
	SculptSession &session = *sculpt_session;
	if (session.edges_finished) {
		return;
	}
	if (!session.partition_samples.has_area() || !managed_partition(*this)) {
		_apply_deferred_sculpt_tool();
		return;
	}
	struct Participant {
		Terrain *terrain;
		Rect2i touched;
		Vector2i origin;
	};
	// All participants remain inside their stroke until the first End. Resolve
	// deferred tools first, then apply shared samples through normal patch capture.
	std::vector<Participant> peers;
	const int pitch = session.texture_stroke ? get_paint_segments_per_cell() : height_segments_per_cell;
	for (int i = 0; i < get_owner()->get_child_count(); ++i) {
		StreamingWorld *world = Object::cast_to<StreamingWorld>(get_owner()->get_child(i));
		Terrain *terrain = world ? world->get_heightfield_terrain() : nullptr;
		if (!terrain || !terrain->sculpt_session || !managed_partition(*terrain) ||
				terrain->cell_size != cell_size || terrain->height_segments_per_cell != height_segments_per_cell ||
				terrain->get_paint_segments_per_cell() != get_paint_segments_per_cell() ||
				!(session.texture_stroke ? terrain->editor_paint_stroke_active : terrain->height_stroke_active)) {
			continue;
		}
		SculptSession &other = *terrain->sculpt_session;
		if (other.edges_finished || other.tool != session.tool || !other.partition_samples.has_area()) {
			continue;
		}
		other.edges_finished = true;
		terrain->_apply_deferred_sculpt_tool();
		const Vector2i origin = Vector2i(world->get_meta(SNAME("cell_offset"))) * pitch;
		peers.push_back({ terrain, Rect2i(origin + other.partition_samples.position, other.partition_samples.size), origin });
	}
	// A top/left owner gives corners the same value independently of the order
	// in which the user entered regions, including for non-local filters.
	std::sort(peers.begin(), peers.end(), [](const Participant &a, const Participant &b) {
		return a.origin.y != b.origin.y ? a.origin.y < b.origin.y : a.origin.x < b.origin.x;
	});
	for (size_t i = 0; i < peers.size(); ++i) {
		const Participant &source = peers[i];
		for (size_t j = i + 1; j < peers.size(); ++j) {
			const Participant &destination = peers[j];
			const Rect2i edge = source.touched.intersection(destination.touched);
			if (edge.has_area() && (edge.size.x == 1 || edge.size.y == 1)) {
				destination.terrain->_copy_partition_edge(*source.terrain, Rect2i(edge.position - destination.origin, edge.size), destination.origin - source.origin);
			}
		}
	}
}

Ref<ArrayMesh> Terrain::get_sculpt_mesh(Vector2i p_cell) const {
	if (!sculpt_session || !has_terrain_component(p_cell)) {
		return Ref<ArrayMesh>();
	}
	const Ref<ArrayMesh> mesh = _make_tile_mesh(p_cell);
	const Ref<Image> slope = _make_auto_slope_mask(p_cell);
	if (mesh.is_valid() && slope.is_valid()) {
		mesh->set_meta(SNAME("terrain_slope_mask"), slope);
	}
	return mesh;
}

Dictionary Terrain::kit_terrain_edit(const Dictionary &p_request) {
	if (!sculpt_session || !is_inside_tree()) {
		return _sculpt_status("Open a terrain session first.");
	}
	SculptSession &session = *sculpt_session;
	if (terrain_save_in_progress || height_stroke_active || editor_paint_stroke_active || session.auxiliary_active) {
		return _sculpt_status("Finish the current operation before changing materials or edit layers.");
	}
	const String command = p_request.get("command", "");
	const bool palette = command == "palette";
	if (!palette && command != "layers") {
		return _sculpt_status("Unknown terrain edit.");
	}
	SculptStroke stroke;
	if (palette) {
		stroke.before.palette = capture_kit_palette();
	} else {
		stroke.before.layers = capture_kit_layers();
	}
	const String error = palette ? edit_kit_palette(p_request) : edit_kit_layers(p_request);
	if (!error.is_empty()) {
		return _sculpt_status(error);
	}
	if (palette) {
		stroke.after.palette = capture_kit_palette();
		if (stroke.before.palette == stroke.after.palette) {
			return _sculpt_status();
		}
		paint_palette_dirty = true;
	} else {
		stroke.after.layers = capture_kit_layers();
		if (stroke.before.layers == stroke.after.layers) {
			return _sculpt_status();
		}
		height_edit_layers_dirty = true;
	}
	if (session.published > session.cursor) {
		session.published = -1;
	}
	session.history.resize(session.cursor);
	session.history.push_back(stroke);
	++session.cursor;
	session.remember(stroke.before);
	return _sculpt_status();
}

void Terrain::_restore_sculpt_patch(const SculptPatch &p_patch) {
	if (!p_patch.palette.is_empty()) {
		restore_kit_palette(p_patch.palette);
		paint_palette_dirty = true;
	}
	if (!p_patch.layers.is_empty()) {
		restore_kit_layers(p_patch.layers);
		height_edit_layers_dirty = true;
	}
	if (!p_patch.height.is_empty()) {
		apply_height_patch(p_patch.height);
	}
	if (p_patch.paint.get_type() == Variant::DICTIONARY) {
		set_paint_weights(p_patch.paint);
	}
	if (p_patch.visibility.get_type() == Variant::DICTIONARY) {
		const Dictionary snapshot = p_patch.visibility;
		set_height_visibility(snapshot[SNAME("legacy")]);
		set_visibility_edit_layer_state(snapshot[SNAME("vertices")]);
	}
	if (p_patch.selection.get_type() == Variant::DICTIONARY) {
		set_height_region_mask_state(p_patch.selection);
	}
	if (!p_patch.foliage.is_empty()) {
		apply_foliage_patch(p_patch.foliage);
	}
}

Dictionary Terrain::sculpt_command(const StringName &p_action) {
	if (!sculpt_session || !is_inside_tree()) {
		return _sculpt_status("Open a Sculpt session first.");
	}
	SculptSession &session = *sculpt_session;
	if (p_action == SNAME("status")) {
		return _sculpt_status();
	}
	if (terrain_save_in_progress) {
		return _sculpt_status("Terrain save in progress.");
	}
	const bool active = height_stroke_active || editor_paint_stroke_active || session.auxiliary_active;
	if (p_action == SNAME("close")) {
		if (active || session.cursor != session.published) {
			return _sculpt_status("Finish and save or discard your terrain edits first.");
		}
		clear_height_region_mask();
		if (managed_partition(*this) && !has_unsaved_changes() && preview_cells.is_empty()) {
			// Publish queued live mesh changes while the full grid still exists.
			// Runtime tiles retain baked LOD, paint and visibility independently.
			if (!pending_height_previews.is_empty()) {
				_update_height_previews();
			}
			if (!pending_fine_paint_previews.is_empty()) {
				_update_fine_paint_previews();
			}
			if (StreamingWorld *world = Object::cast_to<StreamingWorld>(get_parent())) {
				world->close_terrain_preview();
			}
			_clear_flatten_height_reference();
			heights.clear();
			height_edit_layers = CrimsonTerrainHeightLayers();
		}
		sculpt_session.reset();
		return _sculpt_status();
	}
	const bool clear_selection = p_action == SNAME("clear_selection");
	if (active || clear_selection) {
		if (active && p_action != SNAME("end") && p_action != SNAME("cancel") && p_action != SNAME("discard")) {
			return _sculpt_status("Finish or cancel the current stroke first.");
		}
		SculptStroke stroke;
		bool changed;
		if (p_action == SNAME("end") && !session.auxiliary_active) {
			_finish_partition_edges();
		}
		const bool selection = clear_selection || (session.auxiliary_active && session.tool == SNAME("region_selection"));
		if (selection) {
			stroke.before.selection = clear_selection ? get_height_region_mask_state() : session.mask_before;
			if (clear_selection) {
				clear_height_region_mask();
			}
			stroke.after.selection = get_height_region_mask_state();
			changed = stroke.before.selection != stroke.after.selection;
		} else if (session.auxiliary_active) {
			stroke.before.visibility = session.mask_before;
			stroke.after.visibility = visibility_snapshot(*this);
			changed = stroke.before.visibility != stroke.after.visibility;
		} else if (editor_paint_stroke_active) {
			end_editor_paint_stroke();
			stroke.before.paint = session.paint_before;
			session.paint_before = Dictionary();
			session.paint_pass_sources = Dictionary();
			stroke.after.paint = get_paint_weights();
			changed = session.paint_changed && stroke.before.paint != stroke.after.paint;
			if (!session.stroke_palette.is_empty()) {
				stroke.before.palette = session.stroke_palette;
				stroke.after.palette = capture_kit_palette();
				session.stroke_palette = Dictionary();
				stroke.before.paint = Variant();
				stroke.after.paint = Variant();
			}
		} else {
			end_height_stroke(stroke.before.height, stroke.after.height);
			end_foliage_stroke(stroke.before.foliage, stroke.after.foliage);
			changed = !stroke.after.height.is_empty();
		}
		session.auxiliary_active = false;
		session.mask_before = Dictionary();
		session.path.clear();
		if ((!clear_selection && p_action != SNAME("end")) || !changed) {
			_restore_sculpt_patch(stroke.before);
		} else {
			if (session.published > session.cursor) {
				session.published = -1;
			} else if (selection && session.published == session.cursor) {
				// A selection has history but never changes the published world.
				++session.published;
			}
			session.history.resize(session.cursor);
			session.history.push_back(stroke);
			++session.cursor;
			session.remember(stroke.before);
		}
	}
	if (p_action == SNAME("undo") || p_action == SNAME("redo")) {
		const bool undo = p_action == SNAME("undo");
		if (undo ? session.cursor == 0 : session.cursor >= session.history.size()) {
			return _sculpt_status(undo ? "Nothing to undo." : "Nothing to redo.");
		}
		const bool at_publication = session.cursor == session.published;
		const SculptStroke &stroke = session.history[undo ? --session.cursor : session.cursor++];
		if (at_publication && stroke.before.selection.get_type() == Variant::DICTIONARY) {
			session.published = session.cursor;
		}
		const SculptPatch &previous = undo ? stroke.after : stroke.before;
		// First value per block since publication survives a branched redo stack.
		session.remember(previous);
		_restore_sculpt_patch(undo ? stroke.before : stroke.after);
	} else if (p_action == SNAME("discard")) {
		_restore_sculpt_patch(session.baseline);
		for (int i = session.checkpoints.size() - 1; i >= 0; --i) {
			_restore_sculpt_patch(session.checkpoints[i]);
		}
		// Selection isn't part of a baked revision. A discarded history must
		// never leave an invisible restriction on the next stroke.
		clear_height_region_mask();
		session.history.clear();
		session.cursor = 0;
		session.published = 0;
	} else if (p_action == SNAME("save") || p_action == SNAME("save_group")) {
		if (p_action == SNAME("save_group") && !managed_partition(*this)) {
			return _sculpt_status("Group publication requires an authored worldspace partition.");
		}
		if (session.cursor != session.published || managed_partition(*this)) {
			return _sculpt_status(_save_sculpt_session());
		}
	} else if (!clear_selection && p_action != SNAME("end") && p_action != SNAME("cancel")) {
		return _sculpt_status("Unknown Sculpt command.");
	}
	if (session.cursor == session.published) {
		session.reset_baseline();
		dirty_cells.clear();
		paint_palette_dirty = false;
		height_edit_layers_dirty = false;
		paint_target_state_dirty = false;
		foliage_dirty = false;
		height_erase_baseline.clear();
	}
	return _sculpt_status();
}

namespace {
// TSCN writes a vacant typed Material slot as null. The text loader may
// return NIL instead of a null object. Keep positions and real references exact.
bool palette_field_matches(const Variant &p_expected, const Variant &p_saved) {
	if (p_expected.get_type() == Variant::ARRAY && p_saved.get_type() == Variant::ARRAY) {
		const Array expected = p_expected;
		const Array saved = p_saved;
		if (expected.size() != saved.size()) {
			return false;
		}
		for (int i = 0; i < expected.size(); ++i) {
			if (!palette_field_matches(expected[i], saved[i])) {
				return false;
			}
		}
		return true;
	}
	if (p_expected.get_type() == Variant::OBJECT && p_saved.get_type() == Variant::OBJECT && p_expected != p_saved) {
		// Reloading a staged scene constructs a new instance for a built-in
		// profile. Its scene-local ID survives the staging filename change.
		const Ref<TerrainAutoMaterial> expected = p_expected;
		const Ref<TerrainAutoMaterial> saved = p_saved;
		if (expected.is_valid() && saved.is_valid()) {
			if (!expected->is_built_in()) {
				return saved->get_path() == expected->get_path();
			}
			return saved->is_built_in() && !expected->get_scene_unique_id().is_empty() &&
					saved->get_scene_unique_id() == expected->get_scene_unique_id();
		}
	}
	if (p_expected.get_type() == Variant::FLOAT && p_saved.is_num()) {
		return Math::is_equal_approx(double(p_saved), double(p_expected));
	}
	if (p_expected.get_type() == Variant::OBJECT && p_saved.get_type() == Variant::NIL) {
		return p_expected.is_zero();
	}
	if (p_saved.get_type() == Variant::OBJECT && p_expected.get_type() == Variant::NIL) {
		return p_saved.is_zero();
	}
	return p_expected == p_saved;
}

// Edit a fresh instance of the source level, never the running preview (which
// has no player and has extra authoring nodes). Only the changed Terrain nodes
// contribute palette properties. The storage transaction is still reversible
// until the validated scene replaces the previous revision.
String publish_kit_scene(const String &p_scene, const String &p_expected, const HashMap<NodePath, Dictionary> &p_updates, String &r_digest) {
	Ref<PackedScene> source = ResourceLoader::load(p_scene, "PackedScene", ResourceFormatLoader::CACHE_MODE_IGNORE);
	Node *level = source.is_valid() ? source->instantiate(PackedScene::GEN_EDIT_STATE_MAIN) : nullptr;
	if (!level) {
		return "Cannot reopen the level to save terrain materials.";
	}
	bool valid = true;
	for (const KeyValue<NodePath, Dictionary> &entry : p_updates) {
		Terrain *copy = Object::cast_to<Terrain>(level->get_node_or_null(entry.key));
		if (!copy || copy->get_owner() != level) {
			valid = false;
			break;
		}
		for (const KeyValue<Variant, Variant> &field : entry.value) {
			bool assigned = false;
			copy->set(field.key, field.value, &assigned);
			valid &= assigned;
		}
	}
	Ref<PackedScene> packed;
	packed.instantiate();
	valid = valid && packed->pack(level) == OK;
	memdelete(level);
	if (!valid || packed->get_state()->get_node_count() != source->get_state()->get_node_count()) {
		return "Cannot preserve all scene nodes while saving terrain materials.";
	}
	const String staged = p_scene.get_base_dir().path_join(vformat(".kit_%d_%d.tscn", OS::get_singleton()->get_process_id(), OS::get_singleton()->get_ticks_usec()));
	const ResourceUID::ID uid = ResourceLoader::get_resource_uid(p_scene);
	String mismatch;
	Error error = ResourceSaver::save(packed, staged);
	if (error == OK && uid != ResourceUID::INVALID_ID) {
		error = ResourceSaver::set_uid(staged, uid);
	}
	if (error == OK) {
		Ref<PackedScene> verify = ResourceLoader::load(staged, "PackedScene", ResourceFormatLoader::CACHE_MODE_IGNORE);
		Node *check = verify.is_valid() ? verify->instantiate() : nullptr;
		valid = check != nullptr;
		if (check) {
			for (const KeyValue<NodePath, Dictionary> &entry : p_updates) {
				Terrain *copy = Object::cast_to<Terrain>(check->get_node_or_null(entry.key));
				if (!copy) {
					valid = false;
					break;
				}
				for (const KeyValue<Variant, Variant> &field : entry.value) {
					const Variant reopened = copy->get(field.key);
					if (!palette_field_matches(field.value, reopened)) {
						mismatch += vformat(" Cannot verify %s.%s.", entry.key, field.key);
						valid = false;
					}
				}
			}
			memdelete(check);
		}
		r_digest = FileAccess::get_sha256(staged);
		if (!valid || r_digest.is_empty() || FileAccess::get_sha256(p_scene) != p_expected) {
			error = ERR_INVALID_DATA;
		}
	}
	if (error == OK) {
#ifdef WINDOWS_ENABLED
		const Char16String from = ProjectSettings::get_singleton()->globalize_path(staged).utf16();
		const Char16String to = ProjectSettings::get_singleton()->globalize_path(p_scene).utf16();
		if (!MoveFileExW(reinterpret_cast<LPCWSTR>(from.get_data()), reinterpret_cast<LPCWSTR>(to.get_data()), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			error = ERR_CANT_CREATE;
		}
#else
		error = DirAccess::rename_absolute(staged, p_scene);
#endif
	}
	if (error != OK) {
		if (FileAccess::exists(staged)) {
			DirAccess::remove_absolute(staged);
		}
		return vformat("Terrain materials could not be published to %s. Check the scene revision and permissions (error %d).", p_scene, error) + mismatch;
	}
	return String();
}
} // namespace

String Terrain::_save_sculpt_session() {
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	Node *owner = get_owner();
	const bool grouped = managed_partition(*this);
	struct Publication {
		Terrain *terrain = nullptr;
		std::unique_ptr<SculptSaveLock> lock;
		TerrainSceneSave bake;
		Dictionary published;
		int cells = 0;
	};
	std::vector<Publication> pending;
	HashMap<NodePath, Dictionary> updates;
	Vector<Terrain *> participants;
	String failure;
	int cell_total = 0;
	sculpt_session->baked_cells = 0;
	sculpt_session->bake_ms = 0;

	// Acquire all locks and check all input revisions before the first write.
	// Each lock is non-blocking and remains held through rollback or completion.
	for (int i = 0; i < (grouped ? owner->get_child_count() : 1); ++i) {
		Terrain *terrain = this;
		if (grouped) {
			StreamingWorld *world = Object::cast_to<StreamingWorld>(owner->get_child(i));
			terrain = world ? world->get_heightfield_terrain() : nullptr;
			if (!terrain || !terrain->sculpt_session) {
				continue;
			}
			if (!managed_partition(*terrain)) {
				return "The worldspace partition layout changed. Reload the level.";
			}
		}
		SculptSession &session = *terrain->sculpt_session;
		if (terrain->terrain_save_in_progress || terrain->height_stroke_active || terrain->editor_paint_stroke_active || session.auxiliary_active) {
			return "Finish the current operation on every partition before saving.";
		}
		participants.push_back(terrain);
		if (session.cursor == session.published) {
			continue;
		}
		if (!owner || terrain->get_owner() != owner || owner->get_scene_file_path() != session.scene ||
				session.storage != terrain->storage_path) {
			return "The terrain owner or storage changed. Reload the level.";
		}
		if (session.palette_changed) {
			Dictionary fields = terrain->capture_kit_palette();
			fields.erase("weights");
			updates.insert(owner->get_path_to(terrain), fields);
			terrain->paint_palette_dirty = true;
		}
		Publication &item = pending.emplace_back();
		item.terrain = terrain;
		item.cells = terrain->dirty_cells.size();
		cell_total += item.cells;
		item.lock = std::make_unique<SculptSaveLock>(session.storage);
		if (!item.lock->acquired) {
			return vformat("Terrain storage is busy or read-only at %s.", session.storage);
		}
		failure = check_terrain_revision(session.hashes, session.scene, session.storage);
		if (!failure.is_empty()) {
			return failure;
		}
	}

	std::unique_ptr<SculptSaveLock> scene_lock;
	if (!updates.is_empty()) {
		scene_lock = std::make_unique<SculptSaveLock>(sculpt_session->scene.get_basename());
		if (!scene_lock->acquired) {
			return "Another terrain session is publishing materials for this scene.";
		}
	}
	// Progress signals may call back into another session. Keep all participants
	// busy, handing the flag to _save_terrain's own guard during each bake.
	for (Publication &item : pending) {
		item.terrain->terrain_save_in_progress = true;
	}
	for (Publication &item : pending) {
		Terrain *terrain = item.terrain;
		SculptSession &session = *terrain->sculpt_session;
		item.bake.validate_publication = [&failure, &session]() {
			failure = check_terrain_revision(session.hashes, session.scene, session.storage);
			return failure.is_empty() ? OK : ERR_BUSY;
		};
		terrain->terrain_save_in_progress = false;
		const Error error = terrain->_save_terrain(false, false, &item.bake);
		terrain->terrain_save_in_progress = true;
		if (error != OK || !item.bake.finish) {
			if (failure.is_empty()) {
				failure = vformat("Could not bake %s (error %d). The draft was preserved.", session.storage, error);
			}
			break;
		}
		item.published = terrain_hashes(session.scene, session.storage);
		if (item.published[session.scene] != session.hashes[session.scene] || item.published.values().has(String())) {
			failure = vformat("Publication rolled back. Check the revision of %s.", session.scene);
			break;
		}
	}

	if (failure.is_empty() && !updates.is_empty()) {
		const String scene = sculpt_session->scene;
		String digest;
		failure = publish_kit_scene(scene, sculpt_session->hashes[scene], updates, digest);
		if (failure.is_empty()) {
			for (Publication &item : pending) {
				item.published[scene] = digest;
			}
			for (Terrain *terrain : participants) {
				SculptSession &session = *terrain->sculpt_session;
				session.hashes[scene] = digest;
				session.revision = terrain_revision(session.hashes);
			}
		}
	}
	// All previous_* sidecars still exist. A later partition may have failed
	// staging or observed an intervening external revision.
	if (!failure.is_empty()) {
		for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
			if (it->bake.finish && !it->bake.finish(false)) {
				failure += vformat(" Check recovery files at %s.", it->terrain->storage_path);
			}
		}
	} else {
		for (Publication &item : pending) {
			SculptSession &session = *item.terrain->sculpt_session;
			if (!item.bake.finish(true)) {
				WARN_PRINT(vformat("Saved terrain, but could not remove staging files in %s.", session.storage));
			}
			session.hashes = item.published;
			session.revision = terrain_revision(item.published);
			session.reset_baseline();
			session.published = session.cursor;
		}
		// Commit cursors for the entire group before emitting terrain signals.
		for (Publication &item : pending) {
			item.terrain->_apply_terrain_save_result(item.bake.saved_data);
		}
	}
	const double elapsed = (OS::get_singleton()->get_ticks_usec() - start) / 1000.0;
	for (Publication &item : pending) {
		item.terrain->terrain_save_in_progress = false;
		item.terrain->sculpt_session->baked_cells = failure.is_empty() ? item.cells : 0;
		item.terrain->sculpt_session->bake_ms = elapsed;
	}
	sculpt_session->baked_cells = failure.is_empty() ? cell_total : 0;
	sculpt_session->bake_ms = elapsed;
	return failure;
}

#endif // TOOLS_ENABLED
