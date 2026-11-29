#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/io/image.h"
#include "core/object/callable_mp.h"
#include "crimson_terrain.h"
#include "crimson_terrain_raster.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/inspector/editor_resource_picker.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "scene/scene_string_names.h"
#include "streaming_world.h"

#include <iterator>

namespace {

constexpr int SECTION_QUADS[] = { 7, 15, 31, 63, 127, 255 };

Vector2i fit_component_count(Vector2i p_quads, int p_component_quads) {
	return ((p_quads + Vector2i(p_component_quads - 1, p_component_quads - 1)) / p_component_quads).max(Vector2i(1, 1));
}

} // namespace

void CrimsonTerrainEditorPlugin::_build_new_landscape_import(VBoxContainer *p_parent) {
	new_landscape_source = memnew(OptionButton);
	new_landscape_source->set_name("TerrainCreationSource");
	new_landscape_source->set_accessibility_name(TTR("Landscape Source"));
	new_landscape_source->add_item(TTR("Create New"), 0);
	new_landscape_source->add_item(TTR("Import from File"), 1);
	p_parent->add_child(new_landscape_source);

	new_landscape_import_controls = memnew(VBoxContainer);
	p_parent->add_child(new_landscape_import_controls);
	new_landscape_tiled = memnew(CheckBox(TTR("Tiled Maps")));
	new_landscape_tiled->set_name("TerrainNewTiledHeightmap");
	new_landscape_tiled->set_tooltip_text(TTR("Choose one _xN_yN file per map. Crimson assembles each heightmap or weightmap from its neighboring tiles."));
	new_landscape_import_controls->add_child(new_landscape_tiled);
	new_landscape_flip_rows = memnew(CheckBox(TTR("Flip North-South")));
	new_landscape_flip_rows->set_name("TerrainNewFlipRows");
	new_landscape_flip_rows->set_tooltip_text(TTR("Reverse the heightmap rows inside each tile while keeping the tile positions."));
	new_landscape_flip_rows->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_landscape_map_flip));
	new_landscape_import_controls->add_child(new_landscape_flip_rows);
	new_landscape_flip_rows->hide();
	HBoxContainer *actions = memnew(HBoxContainer);
	new_landscape_import_controls->add_child(actions);
	Button *browse = memnew(Button(TTR("Choose Heightmap...")));
	browse->set_name("TerrainNewChooseHeightmap");
	browse->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	browse->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_new_landscape_heightmap));
	actions->add_child(browse);
	new_landscape_fit = memnew(Button(TTR("Fit To Data")));
	new_landscape_fit->set_name("TerrainNewFitHeightmap");
	new_landscape_fit->set_tooltip_text(TTR("Choose a component layout matching the file's resolution. If no exact layout fits, extend the edges to fill the closest larger grid."));
	new_landscape_fit->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_fit_new_landscape_heightmap));
	actions->add_child(new_landscape_fit);
	new_landscape_heightmap_info = memnew(Label);
	new_landscape_heightmap_info->set_name("TerrainNewHeightmapInfo");
	new_landscape_heightmap_info->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	new_landscape_import_controls->add_child(new_landscape_heightmap_info);
	new_landscape_file = memnew(EditorFileDialog);
	new_landscape_file->set_name("TerrainNewHeightmapDialog");
	new_landscape_file->set_title(TTR("Choose a Terrain Heightmap"));
	new_landscape_file->set_access(FileDialog::ACCESS_FILESYSTEM);
	new_landscape_file->set_file_mode(FileDialog::FILE_MODE_OPEN_FILE);
	new_landscape_file->add_filter("*.png", TTR("Grayscale Heightmap"));
	new_landscape_file->add_filter("*.r16", TTR("Raw 16-bit Heightmap"));
	new_landscape_file->add_filter("*.raw", TTR("RAW with JSON Metadata"));
	new_landscape_file->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_new_landscape_heightmap_chosen));
	p_parent->add_child(new_landscape_file);

	Label *weights_title = memnew(Label(TTR("Weight Maps")));
	new_landscape_import_controls->add_child(weights_title);
	new_landscape_alpha_mode = memnew(OptionButton);
	new_landscape_alpha_mode->set_name("TerrainNewWeightImportMode");
	new_landscape_alpha_mode->set_accessibility_name(TTR("Weight Map Import Mode"));
	new_landscape_alpha_mode->add_item(TTR("Additive"), 0);
	new_landscape_alpha_mode->add_item(TTR("Layered"), 1);
	new_landscape_alpha_mode->set_tooltip_text(TTR("Additive imports each source as supplied. Layered reduces lower weight-blended rows by the coverage of the rows above them."));
	new_landscape_import_controls->add_child(new_landscape_alpha_mode);
	new_landscape_alpha_mode->hide();
	new_landscape_weights = memnew(VBoxContainer);
	new_landscape_import_controls->add_child(new_landscape_weights);
	Button *add_weight = memnew(Button(TTR("Add Weight Map")));
	add_weight->set_name("TerrainNewAddWeightMap");
	add_weight->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_add_new_landscape_weight_row));
	new_landscape_import_controls->add_child(add_weight);
	new_landscape_weight_file = memnew(EditorFileDialog);
	new_landscape_weight_file->set_name("TerrainNewWeightmapDialog");
	new_landscape_weight_file->set_title(TTR("Choose a Terrain Weight Map"));
	new_landscape_weight_file->set_access(FileDialog::ACCESS_FILESYSTEM);
	new_landscape_weight_file->set_file_mode(FileDialog::FILE_MODE_OPEN_FILE);
	new_landscape_weight_file->add_filter("*.png", TTR("Grayscale Weight Map"));
	new_landscape_weight_file->add_filter("*.r8", TTR("Raw 8-bit Weight Map"));
	new_landscape_weight_file->add_filter("*.raw", TTR("RAW with JSON Metadata"));
	new_landscape_weight_file->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_new_landscape_weightmap_chosen));
	p_parent->add_child(new_landscape_weight_file);

	new_landscape_source->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_new_landscape_source_changed).unbind(1));
	new_landscape_tiled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_new_landscape_tile_mode_changed).unbind(1));
	new_landscape_import_controls->hide();
	new_landscape_fit->set_disabled(true);
	new_landscape_heightmap_info->set_text(TTR("Choose a grayscale heightmap to import."));
}

bool CrimsonTerrainEditorPlugin::_uses_new_landscape_import() const {
	return new_landscape_source && new_landscape_source->get_selected_id() == 1;
}

bool CrimsonTerrainEditorPlugin::_new_landscape_import_ready() const {
	return _new_landscape_import_issue().is_empty();
}

String CrimsonTerrainEditorPlugin::_new_landscape_import_issue() const {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->get_instance_id() != new_landscape_heightmap_terrain || new_landscape_height_values.is_empty()) {
		return TTR("Choose a heightmap to import.");
	}
	HashSet<String> targets;
	for (const NewLandscapeWeightRow &row : new_landscape_weight_rows) {
		if (row.path.is_empty()) {
			continue;
		}
		if (row.values.is_empty()) {
			return vformat(TTR("Replace or remove the unreadable weight map %s."), row.path.get_file());
		}
		if (row.size != new_landscape_height_size) {
			return vformat(TTR("Weight map %s must match the heightmap's %d x %d samples."), row.path.get_file(), new_landscape_height_size.x, new_landscape_height_size.y);
		}
		const String target = row.target->get_text().strip_edges().to_snake_case();
		if (target.is_empty()) {
			return vformat(TTR("Name the target for %s."), row.path.get_file());
		}
		if (targets.has(target)) {
			return vformat(TTR("Target '%s' is listed more than once."), target);
		}
		targets.insert(target);
	}
	return String();
}

void CrimsonTerrainEditorPlugin::_new_landscape_source_changed() {
	new_landscape_import_controls->set_visible(_uses_new_landscape_import());
	_refresh_new_terrain_fields();
}

void CrimsonTerrainEditorPlugin::_new_landscape_tile_mode_changed() {
	new_landscape_flip_rows->set_visible(new_landscape_tiled->is_pressed());
	new_landscape_heightmap_path = String();
	new_landscape_height_values.clear();
	new_landscape_height_size = Vector2i();
	new_landscape_heightmap_info->set_text(new_landscape_tiled->is_pressed() ? TTR("Choose one grayscale tile, such as hills_x0_y0.png.") : TTR("Choose a grayscale heightmap to import."));
	new_landscape_fit->set_disabled(true);
	for (NewLandscapeWeightRow &row : new_landscape_weight_rows) {
		row.values.clear();
		row.path = String();
		row.size = Vector2i();
		row.status->set_text(TTR("Choose a weight map."));
	}
	_refresh_new_terrain_fields();
}

void CrimsonTerrainEditorPlugin::_set_landscape_map_flip(bool p_enabled) {
	terrain_map_flip->set_pressed_no_signal(p_enabled);
	new_landscape_flip_rows->set_pressed_no_signal(p_enabled);
	if (new_landscape_tiled->is_pressed() && !new_landscape_heightmap_path.is_empty()) {
		_load_new_landscape_heightmap(new_landscape_heightmap_path);
	}
}

void CrimsonTerrainEditorPlugin::_set_new_landscape_import_terrain(ObjectID p_id) {
	if (new_landscape_heightmap_terrain.is_valid() && new_landscape_heightmap_terrain != p_id) {
		_new_landscape_tile_mode_changed();
		for (const NewLandscapeWeightRow &row : new_landscape_weight_rows) {
			row.panel->queue_free();
		}
		new_landscape_weight_rows.clear();
		new_landscape_alpha_mode->hide();
	}
	new_landscape_heightmap_terrain = p_id;
}

void CrimsonTerrainEditorPlugin::_browse_new_landscape_heightmap() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	_set_new_landscape_import_terrain(terrain->get_instance_id());
	new_landscape_file->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_new_landscape_heightmap_chosen(const String &p_path) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->get_instance_id() != new_landscape_heightmap_terrain || terrain->has_terrain()) {
		return;
	}
	new_landscape_heightmap_path = p_path;
	_load_new_landscape_heightmap(p_path);
}

void CrimsonTerrainEditorPlugin::_load_new_landscape_heightmap(const String &p_path) {
	using namespace CrimsonTerrainRaster;
	Samples samples;
	String error;
	const Error opened = new_landscape_tiled->is_pressed() ?
			load_tiled(p_path, HEIGHTMAP, 100.0, new_landscape_flip_rows->is_pressed(), samples, error) :
			load(p_path, HEIGHTMAP, 100.0, false, samples, error);
	if (opened != OK) {
		new_landscape_height_size = Vector2i();
		new_landscape_height_values.clear();
		new_landscape_heightmap_info->set_text(error);
		new_landscape_fit->set_disabled(true);
		_refresh_new_terrain_fields();
		return;
	}
	new_landscape_height_size = samples.size;
	new_landscape_height_values = samples.values;
	new_landscape_heightmap_info->set_text(vformat(TTR("%s (%d x %d samples)"), p_path.get_file(), samples.size.x, samples.size.y));
	new_landscape_fit->set_disabled(false);
	_fit_new_landscape_heightmap();
}

void CrimsonTerrainEditorPlugin::_add_new_landscape_weight_row() {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	_set_new_landscape_import_terrain(terrain->get_instance_id());
	NewLandscapeWeightRow row;
	row.id = ++new_landscape_next_weight_row;
	row.panel = memnew(VBoxContainer);
	new_landscape_weights->add_child(row.panel);
	HBoxContainer *source = memnew(HBoxContainer);
	row.panel->add_child(source);
	row.target = memnew(LineEdit);
	row.target->set_name(vformat("TerrainNewWeightTarget%d", row.id));
	row.target->set_placeholder(TTR("Target name"));
	row.target->set_accessibility_name(TTR("Weight Map Target"));
	row.target->set_tooltip_text(TTR("Name of the paint target. The file name is used by default."));
	row.target->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row.target->set_max_length(128);
	row.target->connect(SNAME("text_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_new_terrain_fields).unbind(1));
	source->add_child(row.target);
	Button *choose = memnew(Button(TTR("Choose Map...")));
	choose->set_name(vformat("TerrainNewChooseWeight%d", row.id));
	choose->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_new_landscape_weightmap).bind(row.id));
	source->add_child(choose);
	Button *remove = memnew(Button(TTR("Remove")));
	remove->set_name(vformat("TerrainNewRemoveWeight%d", row.id));
	remove->set_tooltip_text(TTR("Remove this source from the creation operation."));
	remove->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_remove_new_landscape_weight_row).bind(row.id));
	source->add_child(remove);

	HBoxContainer *surface = memnew(HBoxContainer);
	row.panel->add_child(surface);
	row.blend = memnew(OptionButton);
	row.blend->set_name(vformat("TerrainNewWeightBlend%d", row.id));
	row.blend->set_accessibility_name(TTR("Target Blend Method"));
	row.blend->add_item(TTR("No Weight Blending"), CrimsonTerrain::PAINT_BLEND_NONE);
	row.blend->add_item(TTR("Weight Blending (Legacy)"), CrimsonTerrain::PAINT_BLEND_FINAL);
	row.blend->add_item(TTR("Advanced Weight Blending"), CrimsonTerrain::PAINT_BLEND_ADVANCED);
	surface->add_child(row.blend);
	row.material = memnew(EditorResourcePicker);
	row.material->set_name(vformat("TerrainNewWeightMaterial%d", row.id));
	row.material->set_base_type("LegacySpecularMaterial3D");
	row.material->set_accessibility_name(TTR("Optional Terrain Material"));
	row.material->set_tooltip_text(TTR("Assign an optional Legacy material here, or assign it to the target after import."));
	row.material->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	surface->add_child(row.material);
	row.status = memnew(Label(TTR("Choose a weight map.")));
	row.status->set_name(vformat("TerrainNewWeightStatus%d", row.id));
	row.status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	row.panel->add_child(row.status);
	new_landscape_weight_rows.push_back(row);
	new_landscape_alpha_mode->show();
}

void CrimsonTerrainEditorPlugin::_remove_new_landscape_weight_row(int p_id) {
	for (int index = 0; index < new_landscape_weight_rows.size(); ++index) {
		if (new_landscape_weight_rows[index].id == p_id) {
			new_landscape_weight_rows[index].panel->queue_free();
			new_landscape_weight_rows.remove_at(index);
			break;
		}
	}
	new_landscape_alpha_mode->set_visible(!new_landscape_weight_rows.is_empty());
	_refresh_new_terrain_fields();
}

CrimsonTerrainEditorPlugin::NewLandscapeWeightRow *CrimsonTerrainEditorPlugin::_find_new_landscape_weight_row(int p_id) {
	for (NewLandscapeWeightRow &row : new_landscape_weight_rows) {
		if (row.id == p_id) {
			return &row;
		}
	}
	return nullptr;
}

void CrimsonTerrainEditorPlugin::_browse_new_landscape_weightmap(int p_id) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain() || terrain->get_instance_id() != new_landscape_heightmap_terrain || !_find_new_landscape_weight_row(p_id)) {
		return;
	}
	new_landscape_weight_row_id = p_id;
	new_landscape_weight_file->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_new_landscape_weightmap_chosen(const String &p_path) {
	const CrimsonTerrain *terrain = _get_terrain();
	NewLandscapeWeightRow *row = _find_new_landscape_weight_row(new_landscape_weight_row_id);
	if (!row || !terrain || terrain->has_terrain() || terrain->get_instance_id() != new_landscape_heightmap_terrain) {
		return;
	}
	using namespace CrimsonTerrainRaster;
	Samples samples;
	String help;
	const Error opened = new_landscape_tiled->is_pressed() ? load_tiled(p_path, WEIGHTMAP, 100.0, false, samples, help) : load(p_path, WEIGHTMAP, 100.0, false, samples, help, new_landscape_height_size);
	row->path = p_path;
	row->size = samples.size;
	row->values = opened == OK ? samples.values : PackedFloat32Array();
	if (opened == OK && row->target->get_text().strip_edges().is_empty()) {
		row->target->set_text(p_path.get_file().get_basename().to_snake_case().left(128));
	}
	row->status->set_text(opened == OK ? vformat(TTR("%s (%d x %d samples)"), p_path.get_file(), samples.size.x, samples.size.y) : help);
	_refresh_new_terrain_fields();
}

void CrimsonTerrainEditorPlugin::_fit_new_landscape_heightmap() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain() || terrain->get_instance_id() != new_landscape_heightmap_terrain || new_landscape_height_values.is_empty()) {
		return;
	}
	const Vector2i quads = new_landscape_height_size - Vector2i(1, 1);
	const bool match_world = Object::cast_to<StreamingWorld>(terrain->get_parent()) && new_match_world->is_pressed();
	if (match_world) {
		const Vector2i count = fit_component_count(quads, terrain->get_sculpt_resolution());
		cells_x->set_value(count.x);
		cells_z->set_value(count.y);
		_refresh_new_terrain_fields();
		return;
	}

	int section = new_section_quads->get_selected_id();
	int sections_across = new_sections_per_component->get_selected_id();
	Vector2i count;
	// Prefer the largest exact section size, with one section before two,
	// as in UE's LandscapeImportHelper.
	for (int index = int(std::size(SECTION_QUADS)) - 1; index >= 0 && count == Vector2i(); index--) {
		for (int across : { 1, 2 }) {
			const int component = SECTION_QUADS[index] * across;
			const Vector2i candidate = quads / component;
			if (quads.x % component == 0 && quads.y % component == 0 && candidate.x > 0 && candidate.y > 0 &&
					candidate.x <= CrimsonTerrain::MAX_CELLS_PER_AXIS && candidate.y <= CrimsonTerrain::MAX_CELLS_PER_AXIS) {
				section = SECTION_QUADS[index];
				sections_across = across;
				count = candidate;
				break;
			}
		}
	}
	if (count == Vector2i()) {
		for (int candidate : SECTION_QUADS) {
			if (candidate >= section) {
				const Vector2i next = fit_component_count(quads, candidate * sections_across);
				if (next.x <= 32 && next.y <= 32) {
					section = candidate;
					count = next;
					break;
				}
			}
		}
	}
	if (count == Vector2i()) {
		section = 255;
		sections_across = 2;
		count = fit_component_count(quads, section * sections_across);
	}
	new_section_quads->select(new_section_quads->get_item_index(section));
	new_sections_per_component->select(new_sections_per_component->get_item_index(sections_across));
	_refresh_new_terrain_fields();
	cells_x->set_value(count.x);
	cells_z->set_value(count.y);
}

Error CrimsonTerrainEditorPlugin::_get_new_landscape_import_heights(Vector2i p_size, PackedFloat32Array &r_heights) const {
	if (!_new_landscape_import_ready()) {
		return ERR_UNCONFIGURED;
	}
	using namespace CrimsonTerrainRaster;
	const Samples source{ new_landscape_height_size, new_landscape_height_values };
	return transform(source, p_size, EXPAND, (p_size - source.size) / 2, 0.0, PackedFloat32Array(), r_heights);
}

Error CrimsonTerrainEditorPlugin::_get_new_landscape_import_weights(Vector2i p_size, Dictionary &r_images, Dictionary &r_materials, Dictionary &r_modes) const {
	if (!_new_landscape_import_ready()) {
		return ERR_INVALID_DATA;
	}
	using namespace CrimsonTerrainRaster;
	Vector<StringName> targets;
	Vector<PackedByteArray> pixels;
	for (const NewLandscapeWeightRow &row : new_landscape_weight_rows) {
		if (row.path.is_empty()) {
			continue;
		}
		const StringName target(row.target->get_text().strip_edges().to_snake_case());
		PackedFloat32Array expanded;
		const Error resized = transform(Samples{ row.size, row.values }, p_size, EXPAND, (p_size - row.size) / 2, 0.0f, PackedFloat32Array(), expanded);
		if (resized != OK) {
			return resized;
		}
		PackedByteArray weights;
		const Error allocated = weights.resize(expanded.size());
		if (allocated != OK) {
			return allocated;
		}
		const float *source = expanded.ptr();
		uint8_t *out = weights.ptrw();
		for (int64_t index = 0; index < expanded.size(); ++index) {
			out[index] = Math::round(CLAMP(source[index], 0.0f, 1.0f) * 255.0f);
		}
		const Ref<LegacySpecularMaterial3D> material = row.material->get_edited_resource();
		if (material.is_valid()) {
			r_materials[target] = material;
		}
		r_modes[target] = row.blend->get_selected_id();
		targets.push_back(target);
		pixels.push_back(weights);
	}
	if (new_landscape_alpha_mode->get_selected_id() == 1) {
		for (int top = pixels.size() - 1; top > 0; --top) {
			const uint8_t *upper = pixels[top].ptr();
			for (int bottom = top - 1; bottom >= 0; --bottom) {
				if (int(r_modes[targets[bottom]]) == CrimsonTerrain::PAINT_BLEND_NONE) {
					continue;
				}
				uint8_t *lower = pixels.write[bottom].ptrw();
				for (int64_t index = 0; index < pixels[bottom].size(); ++index) {
					lower[index] = uint8_t(int(lower[index]) * (255 - upper[index]) / 255);
				}
			}
		}
	}
	for (int index = 0; index < targets.size(); ++index) {
		const Ref<Image> image = Image::create_from_data(p_size.x, p_size.y, false, Image::FORMAT_L8, pixels[index]);
		if (image.is_null()) {
			return ERR_OUT_OF_MEMORY;
		}
		r_images[targets[index]] = image;
	}
	return OK;
}

#endif // TOOLS_ENABLED
