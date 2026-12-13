#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "core/os/time.h"
#include "crimson_terrain.h"
#include "crimson_terrain_editor_map_io.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/spin_box.h"

namespace {

using namespace CrimsonTerrainMapIO;
using namespace CrimsonTerrainRaster;

struct MapBatchOptions {
	Vector2i offset;
	Vector<Vector2i> components;
	Transform fit = ORIGINAL;
	real_t z_scale = 100.0;
	int height_quads = 0;
	bool loaded_only = false;
	bool tiled = false;
	bool flip = false;
	bool raw = true;
};

struct MapBatchEntry {
	Variant target;
	String label;
	String path;
};

struct PreparedMapImport {
	Variant target;
	String label;
	PackedFloat32Array previous_height;
	PackedFloat32Array height;
	Ref<Image> weight;
	Dictionary visibility;
	Dictionary legacy_visibility;
};

struct EditChange {
	StringName method;
	Variant before;
	Variant after;
};

struct MapImportUndo {
	String label;
	Vector<EditChange> edits;
};

Error read_map(const Terrain &p_terrain, const Variant &p_target, bool p_raw, Samples &r_samples) {
	if (is_height_map(p_target)) {
		r_samples.size = terrain_map_size(p_terrain);
		r_samples.values = p_raw ? p_terrain.get_heightmap_import_samples() : p_terrain.get_heights();
		return r_samples.values.size() == int64_t(r_samples.size.x) * r_samples.size.y ? OK : ERR_INVALID_DATA;
	}
	if (is_visibility_map(p_target)) {
		return read_terrain_visibility_map(p_terrain, p_raw, r_samples);
	}
	return read_terrain_weight_map(p_terrain, p_target, p_raw, r_samples);
}

Error prepare_import_batch(Terrain &p_terrain, const Vector<MapBatchEntry> &p_entries, const MapBatchOptions &p_options, Vector<PreparedMapImport> &r_changes, String &r_message) {
	Vector2i imported_height_size;
	for (const MapBatchEntry &entry : p_entries) {
		const bool height = is_height_map(entry.target);
		const bool visibility = is_visibility_map(entry.target);
		const int quads = (height || visibility) ? p_options.height_quads : p_terrain.get_paint_segments_per_cell();
		if (!p_terrain.can_edit_paint_targets() || (height && !p_terrain.can_edit_active_height_edit_layer())) {
			r_message = vformat(TTR("The selected edit layer is locked or unavailable for %s."), entry.label);
			return ERR_UNAUTHORIZED;
		}
		const Kind kind = height ? HEIGHTMAP : WEIGHTMAP;
		Samples source;
		String detail;
		const Error loaded = p_options.tiled ? load_tiled(entry.path, kind, p_options.z_scale, p_options.flip, source, detail) :
												load(entry.path, kind, p_options.z_scale, p_options.flip, source, detail);
		if (loaded != OK) {
			r_message = vformat(TTR("%s - %s"), entry.label, detail);
			return loaded;
		}
		if (height) {
			imported_height_size = source.size;
		} else if (quads == p_options.height_quads && imported_height_size != Vector2i() && source.size != imported_height_size) {
			r_message = vformat(TTR("%s must have the same source dimensions as the selected heightmap."), entry.label);
			return ERR_INVALID_DATA;
		}
		Samples previous;
		if (read_map(p_terrain, entry.target, true, previous) != OK) {
			r_message = vformat(TTR("The %s sample grid is unavailable."), entry.label);
			return ERR_INVALID_DATA;
		}
		PackedFloat32Array output;
		if (transform_import(source, previous.size, p_options.fit, p_options.offset, kind, p_options.z_scale, previous.values, output) != OK) {
			r_message = vformat(TTR("The %s map does not fit the current sample grid."), entry.label);
			return ERR_INVALID_DATA;
		}
		if (p_options.loaded_only || visibility) {
			output = keep_unloaded_terrain_samples(previous, output, p_options.components, quads);
		}
		if (output == previous.values) {
			continue;
		}
		PreparedMapImport change;
		change.target = entry.target;
		change.label = entry.label;
		if (height) {
			change.previous_height = previous.values;
			change.height = output;
		} else {
			change.weight = pack_weight_image(previous.size, output);
			if (change.weight.is_null()) {
				r_message = vformat(TTR("There is not enough memory to prepare %s."), entry.label);
				return ERR_OUT_OF_MEMORY;
			}
			if (visibility) {
				change.visibility = p_terrain.get_visibility_edit_layer_state();
				change.legacy_visibility = p_terrain.get_height_visibility();
				const Error built = build_terrain_visibility_import(p_terrain, change.weight, change.visibility, change.legacy_visibility);
				if (built != OK) {
					r_message = TTR("The Visibility mask could not be prepared.");
					return built;
				}
				change.weight.unref();
			}
		}
		r_changes.push_back(change);
	}
	return OK;
}

bool apply_map_import(Terrain &p_terrain, const PreparedMapImport &p_change, MapImportUndo &r_action) {
	if (is_height_map(p_change.target)) {
		r_action.label = TTR("Import Heightmap");
		if (p_terrain.get_active_height_edit_layer() == 0) {
			r_action.edits.push_back({ SNAME("set_heights"), p_change.previous_height, p_change.height });
			p_terrain.set_heights(p_change.height);
		} else {
			Dictionary before, after;
			p_terrain.import_height_edit_layer_samples(p_change.height, before, after);
			if (before.is_empty()) {
				return p_terrain.get_heightmap_import_samples() == p_change.height;
			}
			r_action.edits.push_back({ SNAME("apply_height_patch"), before, after });
		}
	} else if (is_visibility_map(p_change.target)) {
		r_action.label = TTR("Import Visibility Mask");
		const Dictionary before_vertices = p_terrain.get_visibility_edit_layer_state();
		const Dictionary before_legacy = p_terrain.get_height_visibility();
		if (before_vertices != p_change.visibility) {
			r_action.edits.push_back({ SNAME("set_visibility_edit_layer_state"), before_vertices, p_change.visibility });
			p_terrain.set_visibility_edit_layer_state(p_change.visibility);
		}
		if (before_legacy != p_change.legacy_visibility) {
			r_action.edits.push_back({ SNAME("set_height_visibility"), before_legacy, p_change.legacy_visibility });
			p_terrain.set_height_visibility(p_change.legacy_visibility);
		}
	} else {
		r_action.label = vformat(TTR("Import %s"), p_change.label);
		const StringName key = p_change.target;
		const Dictionary before = p_terrain.get_paint_weights();
		if (!p_terrain.set_paint_target_image(key, p_change.weight)) {
			const Ref<Image> existing = p_terrain.get_active_paint_target_image(key);
			return existing.is_valid() && existing->get_data() == p_change.weight->get_data();
		}
		r_action.edits.push_back({ SNAME("set_paint_weights"), before, p_terrain.get_paint_weights() });
	}
	return true;
}

struct MapExportFile {
	String staging_directory;
	String staged;
	String destination;
	String backup;
	bool installed = false;
};

void clear_map_export_stages(const Vector<String> &p_stages, const HashSet<String> &p_keep = {}) {
	for (const String &directory : p_stages) {
		if (p_keep.has(directory)) {
			continue;
		}
		for (const String &name : DirAccess::get_files_at(directory)) {
			DirAccess::remove_absolute(directory.path_join(name));
		}
		DirAccess::remove_absolute(directory);
	}
}

Error stage_map_exports(const Terrain &p_terrain, const Vector<MapBatchEntry> &p_entries, const MapBatchOptions &p_options, Vector<String> &r_stages, Vector<MapExportFile> &r_files, String &r_message) {
	const String stage_prefix = vformat(".crimson-map-batch-%d-%d", OS::get_singleton()->get_process_id(), Time::get_singleton()->get_ticks_usec());
	HashSet<String> destinations;
	for (const MapBatchEntry &entry : p_entries) {
		const String path = ProjectSettings::get_singleton()->globalize_path(entry.path).simplify_path();
		const String parent = path.get_base_dir();
		if (!path.is_absolute_path() || !DirAccess::dir_exists_absolute(parent)) {
			r_message = vformat(TTR("Choose an existing destination folder for %s."), entry.label);
			return ERR_FILE_BAD_PATH;
		}
		Samples source;
		const int quads = (is_height_map(entry.target) || is_visibility_map(entry.target)) ? p_options.height_quads : p_terrain.get_paint_segments_per_cell();
		const Error read = read_map(p_terrain, entry.target, p_options.raw, source);
		if (read != OK) {
			r_message = vformat(TTR("The %s sample grid is unavailable."), entry.label);
			return read;
		}
		if (p_options.loaded_only && !p_options.tiled) {
			Samples cropped;
			const Error crop = crop_to_terrain_components(source, p_options.components, quads, cropped);
			if (crop != OK) {
				r_message = vformat(TTR("The loaded component map for %s could not be prepared."), entry.label);
				return crop;
			}
			source = cropped;
		}
		const String directory = parent.path_join(vformat("%s-%d", stage_prefix, r_stages.size()));
		const Error made = DirAccess::make_dir_absolute(directory);
		if (made != OK) {
			r_message = vformat(TTR("The destination folder for %s is inaccessible."), entry.label);
			return made;
		}
		r_stages.push_back(directory);
		const String stage_path = directory.path_join(path.get_file());
		const Kind kind = is_height_map(entry.target) ? HEIGHTMAP : WEIGHTMAP;
		String detail;
		const Error encoded = p_options.tiled ? save_tiled(stage_path, kind, p_options.z_scale, p_options.flip, source, quads, p_options.components, false, detail) :
													 save(stage_path, kind, p_options.z_scale, false, source, detail);
		if (encoded != OK) {
			r_message = vformat(TTR("%s - %s"), entry.label, detail);
			return encoded;
		}
		for (const String &name : DirAccess::get_files_at(directory)) {
			const String destination = parent.path_join(name);
#ifdef WINDOWS_ENABLED
			const String destination_key = destination.to_lower();
#else
			const String &destination_key = destination;
#endif
			if (destinations.has(destination_key) || DirAccess::dir_exists_absolute(destination)) {
				r_message = vformat(TTR("The batch output %s conflicts with another map or an existing directory."), name);
				return ERR_FILE_BAD_PATH;
			}
			destinations.insert(destination_key);
			r_files.push_back({ directory, directory.path_join(name), destination });
		}
	}
	return OK;
}

Error install_map_exports(Vector<MapExportFile> &r_files, bool p_overwrite, HashSet<String> &r_keep, String &r_message) {
	for (const MapExportFile &file : r_files) {
		if (!p_overwrite && FileAccess::exists(file.destination)) {
			r_message = TTR("One or more batch files already exist. Replace the maps and their metadata?");
			return ERR_ALREADY_EXISTS;
		}
	}
	Error error = OK;
	for (int i = 0; i < r_files.size(); ++i) {
		MapExportFile &file = r_files.write[i];
		if (FileAccess::exists(file.destination)) {
			if (!p_overwrite) {
				error = ERR_ALREADY_EXISTS;
				break;
			}
			const String backup = file.staging_directory.path_join(vformat(".original-%d", i));
			error = DirAccess::rename_absolute(file.destination, backup);
			if (error != OK) {
				break;
			}
			file.backup = backup;
		}
		error = DirAccess::rename_absolute(file.staged, file.destination);
		if (error != OK) {
			break;
		}
		file.installed = true;
	}
	if (error == OK) {
		return OK;
	}
	PackedStringArray remaining_outputs;
	for (int i = r_files.size() - 1; i >= 0; --i) {
		const MapExportFile &file = r_files[i];
		if (file.installed && DirAccess::remove_absolute(file.destination) != OK && file.backup.is_empty() && FileAccess::exists(file.destination)) {
			remaining_outputs.push_back(file.destination);
		}
		if (!file.backup.is_empty() && DirAccess::rename_absolute(file.backup, file.destination) != OK) {
			r_keep.insert(file.staging_directory);
		}
	}
	if (!r_keep.is_empty() || !remaining_outputs.is_empty()) {
		PackedStringArray directories;
		for (const String &directory : r_keep) {
			directories.push_back(directory);
		}
		r_message = TTR("Export was interrupted.");
		if (!directories.is_empty()) {
			r_message += " " + vformat(TTR("Original files remain in %s."), String(", ").join(directories));
		}
		if (!remaining_outputs.is_empty()) {
			r_message += " " + vformat(TTR("New files could not be removed at %s."), String(", ").join(remaining_outputs));
		}
		return ERR_FILE_CANT_WRITE;
	}
	r_message = error == ERR_ALREADY_EXISTS ? TTR("A batch file already exists. Replace the maps and their metadata?") : TTR("The batch could not be installed at the selected destinations.");
	return error;
}

} // namespace

void CrimsonTerrainEditorPlugin::_build_terrain_map_batch(VBoxContainer *p_parent) {
	Button *open = memnew(Button(TTR("Batch Transfer")));
	open->set_name("TerrainMapBatchOpen");
	open->set_tooltip_text(TTR("Choose multiple height, visibility and paint maps and transfer them with the current map settings."));
	open->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_open_terrain_map_batch));
	p_parent->add_child(open);

	terrain_map_batch = memnew(AcceptDialog);
	terrain_map_batch->set_name("TerrainMapBatchDialog");
	terrain_map_batch->set_title(TTR("Batch Landscape Maps"));
	terrain_map_batch->set_hide_on_ok(false);
	terrain_map_batch->add_cancel_button(TTR("Close"));
	terrain_map_batch->get_ok_button()->set_name("TerrainMapBatchApply");
	terrain_map_batch->connect(SNAME("confirmed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_transfer_terrain_map_batch).bind(false));
	p_parent->add_child(terrain_map_batch);

	VBoxContainer *panel = memnew(VBoxContainer);
	terrain_map_batch->add_child(panel);
	HBoxContainer *header = memnew(HBoxContainer);
	panel->add_child(header);
	terrain_map_batch_mode = memnew(OptionButton);
	terrain_map_batch_mode->set_name("TerrainMapBatchMode");
	terrain_map_batch_mode->set_accessibility_name(TTR("Batch Transfer Direction"));
	terrain_map_batch_mode->add_item(TTR("Import"));
	terrain_map_batch_mode->add_item(TTR("Export"));
	terrain_map_batch_mode->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_terrain_map_batch_mode));
	header->add_child(terrain_map_batch_mode);
	terrain_map_batch_scope = memnew(Label);
	terrain_map_batch_scope->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);
	terrain_map_batch_scope->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	terrain_map_batch_scope->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	header->add_child(terrain_map_batch_scope);

	ScrollContainer *scroll = memnew(ScrollContainer);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_custom_minimum_size(Size2(0, 180) * EDSCALE);
	panel->add_child(scroll);
	terrain_map_batch_rows_box = memnew(VBoxContainer);
	terrain_map_batch_rows_box->set_name("TerrainMapBatchRows");
	terrain_map_batch_rows_box->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->add_child(terrain_map_batch_rows_box);
	terrain_map_batch_status = memnew(Label);
	terrain_map_batch_status->set_name("TerrainMapBatchStatus");
	terrain_map_batch_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	panel->add_child(terrain_map_batch_status);

	terrain_map_batch_file = memnew(EditorFileDialog);
	terrain_map_batch_file->set_name("TerrainMapBatchFileDialog");
	terrain_map_batch_file->set_access(FileDialog::ACCESS_FILESYSTEM);
	terrain_map_batch_file->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_terrain_map_batch_file));
	terrain_map_batch->add_child(terrain_map_batch_file);
	terrain_map_batch_overwrite = memnew(ConfirmationDialog);
	terrain_map_batch_overwrite->set_name("TerrainMapBatchOverwrite");
	terrain_map_batch_overwrite->set_title(TTR("Replace Batch Exports"));
	terrain_map_batch_overwrite->connect(SNAME("confirmed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_transfer_terrain_map_batch).bind(true));
	terrain_map_batch->add_child(terrain_map_batch_overwrite);
}

void CrimsonTerrainEditorPlugin::_open_terrain_map_batch() {
	const Terrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	Dictionary previous;
	if (terrain->get_instance_id() == terrain_map_batch_terrain) {
		for (const TerrainMapBatchRow &row : terrain_map_batch_rows) {
			Dictionary stored;
			stored[SNAME("enabled")] = row.enabled->is_pressed();
			stored[SNAME("import")] = terrain_map_batch_importing ? row.path->get_text() : row.import_path;
			stored[SNAME("export")] = terrain_map_batch_importing ? row.export_path : row.path->get_text();
			previous[row.target] = stored;
		}
	}
	while (terrain_map_batch_rows_box->get_child_count()) {
		Node *child = terrain_map_batch_rows_box->get_child(0);
		terrain_map_batch_rows_box->remove_child(child);
		child->queue_free();
	}
	terrain_map_batch_rows.clear();
	terrain_map_batch_pending_outputs.clear();
	terrain_map_batch_browse_row = -1;
	terrain_map_batch_terrain = terrain->get_instance_id();
	terrain_map_batch_edit_layer = terrain->get_active_height_edit_layer();
	for (int i = 0; i < terrain_map_target->get_item_count(); ++i) {
		TerrainMapBatchRow row;
		row.target = terrain_map_target->get_item_metadata(i);
		const String label = terrain_map_target->get_item_text(i);
		const Dictionary stored = previous.get(row.target, Dictionary());
		row.import_path = stored.get(SNAME("import"), String());
		row.export_path = stored.get(SNAME("export"), String());
		HBoxContainer *line = memnew(HBoxContainer);
		line->set_meta(SNAME("map_target"), row.target);
		terrain_map_batch_rows_box->add_child(line);
		row.enabled = memnew(CheckBox(label));
		row.enabled->set_name("Enabled");
		row.enabled->set_tooltip_text(label);
		row.enabled->set_clip_text(true);
		row.enabled->set_custom_minimum_size(Size2(180, 0) * EDSCALE);
		row.enabled->set_pressed_no_signal(stored.get(SNAME("enabled"), false));
		row.enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_terrain_map_batch).unbind(1));
		line->add_child(row.enabled);
		row.path = memnew(LineEdit);
		row.path->set_name("Path");
		row.path->set_accessibility_name(vformat(TTR("File for %s"), label));
		row.path->set_placeholder(TTR("Select or enter a file path"));
		row.path->set_text(terrain_map_batch_importing ? row.import_path : row.export_path);
		row.path->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		row.path->connect(SNAME("text_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_terrain_map_batch).unbind(1));
		line->add_child(row.path);
		Button *browse = memnew(Button(TTR("Browse")));
		browse->set_name("Browse");
		browse->set_accessibility_name(vformat(TTR("Browse for %s"), label));
		browse->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_terrain_map_batch).bind(i));
		line->add_child(browse);
		terrain_map_batch_rows.push_back(row);
	}
	terrain_map_batch_status->set_text(String());
	_refresh_terrain_map_batch();
	terrain_map_batch->popup_centered_clamped((Size2(720, 440) * EDSCALE).round());
}

void CrimsonTerrainEditorPlugin::_select_terrain_map_batch_mode(int p_mode) {
	for (TerrainMapBatchRow &row : terrain_map_batch_rows) {
		String &previous = terrain_map_batch_importing ? row.import_path : row.export_path;
		previous = row.path->get_text();
		row.path->set_text(p_mode == 0 ? row.import_path : row.export_path);
	}
	terrain_map_batch_importing = p_mode == 0;
	terrain_map_batch_pending_outputs.clear();
	terrain_map_batch_status->set_text(String());
	_refresh_terrain_map_batch();
}

void CrimsonTerrainEditorPlugin::_refresh_terrain_map_batch() {
	bool selected = false;
	bool complete = true;
	for (const TerrainMapBatchRow &row : terrain_map_batch_rows) {
		if (row.enabled->is_pressed()) {
			selected = true;
			complete = complete && !row.path->get_text().strip_edges().is_empty();
		}
	}
	const bool raw = terrain_map_batch_importing || terrain_map_export_edit_layer->is_pressed();
	const String components = terrain_map_loaded->is_visible() && terrain_map_loaded->is_pressed() ? TTR("Loaded components") : TTR("All components");
	const String layer_scope = raw ? TTR("Selected edit layer") : TTR("Blended result");
	const String files_scope = terrain_map_files->get_item_text(terrain_map_files->get_selected());
	terrain_map_batch_scope->set_text(vformat(TTR("%s | %s | %s"), components, files_scope, layer_scope));
	terrain_map_batch->set_ok_button_text(terrain_map_batch_importing ? TTR("Import Selected Maps") : TTR("Export Selected Maps"));
	terrain_map_batch->get_ok_button()->set_disabled(!selected || !complete);
}

void CrimsonTerrainEditorPlugin::_browse_terrain_map_batch(int p_row) {
	ERR_FAIL_INDEX(p_row, terrain_map_batch_rows.size());
	const TerrainMapBatchRow &row = terrain_map_batch_rows[p_row];
	const bool height = CrimsonTerrainMapIO::is_height_map(row.target);
	terrain_map_batch_browse_row = p_row;
	terrain_map_batch_file->set_title(vformat(TTR("Choose File for %s"), row.enabled->get_text()));
	terrain_map_batch_file->set_file_mode(terrain_map_batch_importing ? FileDialog::FILE_MODE_OPEN_FILE : FileDialog::FILE_MODE_SAVE_FILE);
	terrain_map_batch_file->clear_filters();
	terrain_map_batch_file->add_filter("*.png", height ? TTR("Grayscale Heightmap") : TTR("Grayscale 8-bit Map"));
	terrain_map_batch_file->add_filter(height ? "*.r16" : "*.r8", height ? TTR("Raw 16-bit Heightmap") : TTR("Raw 8-bit Map"));
	terrain_map_batch_file->add_filter("*.raw", TTR("RAW with JSON Metadata"));
	if (!row.path->get_text().is_empty()) {
		terrain_map_batch_file->set_current_path(row.path->get_text());
	} else if (!terrain_map_batch_importing) {
		terrain_map_batch_file->set_current_file(row.enabled->get_text().to_lower().replace(" ", "-").validate_filename() + ".png");
	}
	terrain_map_batch_file->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_select_terrain_map_batch_file(const String &p_path) {
	if (!terrain_map_batch->is_visible() || terrain_map_batch_browse_row < 0 || terrain_map_batch_browse_row >= terrain_map_batch_rows.size()) {
		return;
	}
	const TerrainMapBatchRow &row = terrain_map_batch_rows[terrain_map_batch_browse_row];
	row.path->set_text(p_path);
	row.enabled->set_pressed_no_signal(true);
	terrain_map_batch_browse_row = -1;
	_refresh_terrain_map_batch();
}

void CrimsonTerrainEditorPlugin::_transfer_terrain_map_batch(bool p_overwrite) {
	using namespace CrimsonTerrainMapIO;
	using namespace CrimsonTerrainRaster;
	Terrain *terrain = _get_terrain();
	const bool transfer_raw = terrain_map_batch_importing || terrain_map_export_edit_layer->is_pressed();
	if (!terrain || terrain->get_instance_id() != terrain_map_batch_terrain || !terrain->has_terrain() ||
			(transfer_raw && terrain->get_active_height_edit_layer() != terrain_map_batch_edit_layer)) {
		terrain_map_batch_status->set_text(TTR("The terrain or selected edit layer changed. Reopen Batch Transfer."));
		return;
	}
	Vector<MapBatchEntry> entries;
	for (const TerrainMapBatchRow &row : terrain_map_batch_rows) {
		if (!row.enabled->is_pressed()) {
			continue;
		}
		const String path = row.path->get_text().strip_edges();
		if (path.is_empty()) {
			terrain_map_batch_status->set_text(vformat(TTR("Choose a file for %s."), row.enabled->get_text()));
			return;
		}
		bool available = false;
		for (int i = 0; i < terrain_map_target->get_item_count(); ++i) {
			available |= terrain_map_target->get_item_metadata(i) == row.target;
		}
		if (!available) {
			terrain_map_batch_status->set_text(vformat(TTR("%s is no longer available. Reopen Batch Transfer."), row.enabled->get_text()));
			return;
		}
		entries.push_back({ row.target, row.enabled->get_text(), path });
	}
	if (entries.is_empty()) {
		terrain_map_batch_status->set_text(TTR("Select at least one map."));
		return;
	}
	MapBatchOptions options;
	options.height_quads = terrain->get_height_segments_per_cell();
	options.offset = Vector2i(terrain_map_offset_x->get_value(), terrain_map_offset_z->get_value());
	options.fit = Transform(terrain_map_transform->get_selected_id());
	options.z_scale = terrain_map_z_scale->get_value();
	options.loaded_only = terrain_map_loaded->is_visible() && terrain_map_loaded->is_pressed();
	options.tiled = terrain_map_files->get_selected_id() == 1;
	options.flip = terrain_map_flip->is_pressed();
	options.raw = transfer_raw;
	options.components = terrain_transfer_components(*terrain, options.loaded_only);
	if (options.loaded_only && options.components.is_empty()) {
		terrain_map_batch_status->set_text(TTR("Load at least one component first, or transfer all components."));
		return;
	}
	String message;
	if (!terrain_map_batch_importing) {
		Vector<String> stages;
		Vector<MapExportFile> files;
		HashSet<String> keep;
		Error error = stage_map_exports(*terrain, entries, options, stages, files, message);
		PackedStringArray destinations;
		if (error == OK) {
			for (const MapExportFile &file : files) {
				destinations.push_back(file.destination);
			}
			destinations.sort();
			error = install_map_exports(files, p_overwrite && destinations == terrain_map_batch_pending_outputs, keep, message);
		}
		clear_map_export_stages(stages, keep);
		if (error == ERR_ALREADY_EXISTS && !destinations.is_empty()) {
			terrain_map_batch_pending_outputs = destinations;
			terrain_map_batch_overwrite->set_text(message);
			terrain_map_batch_overwrite->popup_centered();
		} else {
			terrain_map_batch_pending_outputs.clear();
			terrain_map_batch_status->set_text(error == OK ? vformat(TTR("Exported %d maps."), entries.size()) : message);
		}
		return;
	}

	_finish_stroke();
	Vector<PreparedMapImport> prepared;
	if (prepare_import_batch(*terrain, entries, options, prepared, message) != OK) {
		terrain_map_batch_status->set_text(message);
		return;
	}
	Vector<MapImportUndo> applied;
	for (const PreparedMapImport &change : prepared) {
		MapImportUndo action;
		const bool succeeded = apply_map_import(*terrain, change, action);
		if (!action.edits.is_empty()) {
			applied.push_back(action);
		}
		if (!succeeded) {
			for (int i = applied.size() - 1; i >= 0; --i) {
				for (const EditChange &edit : applied[i].edits) {
					terrain->call(edit.method, edit.before);
				}
			}
			terrain_map_batch_status->set_text(vformat(TTR("The %s map could not be applied. Batch edits were restored."), change.label));
			return;
		}
	}
	EditorUndoRedoManager *history = EditorUndoRedoManager::get_singleton();
	for (const MapImportUndo &action : applied) {
		history->create_action(action.label, UndoRedo::MERGE_DISABLE, terrain);
		for (const EditChange &edit : action.edits) {
			history->add_do_method(terrain, edit.method, edit.after);
			history->add_undo_method(terrain, edit.method, edit.before);
		}
		history->commit_action(false);
	}
	terrain_map_batch_status->set_text(applied.is_empty() ? TTR("The selected maps match the terrain samples.") : vformat(TTR("Imported %d maps."), applied.size()));
}

#endif // TOOLS_ENABLED
