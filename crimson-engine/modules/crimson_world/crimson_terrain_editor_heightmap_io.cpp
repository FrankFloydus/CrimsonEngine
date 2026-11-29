#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "core/object/callable_mp.h"
#include "crimson_authoring_option_picker.h"
#include "crimson_terrain.h"
#include "crimson_terrain_editor_map_io.h"
#include "crimson_terrain_visibility.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_file_dialog.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/scene_string_names.h"
#include "streaming_world.h"

#include <cstring>

namespace CrimsonTerrainMapIO {

using namespace CrimsonTerrainRaster;

enum ResizeMode { RESIZE_EXPAND, RESIZE_CLIP, RESIZE_RESAMPLE };
constexpr int RESIZE_SECTION_QUADS[] = { 7, 15, 31, 63, 127, 255 };
constexpr int VISIBILITY_MAP_ID = CrimsonTerrain::PAINT_LAYER_COUNT + 1;

bool is_visibility_map(const Variant &p_target) {
	return p_target.get_type() == Variant::INT && int(p_target) == VISIBILITY_MAP_ID;
}

bool is_height_map(const Variant &p_target) {
	return !is_visibility_map(p_target) && StringName(p_target).is_empty();
}

void record_resize_sections(EditorUndoRedoManager &p_history, CrimsonTerrain &p_terrain, int p_component_quads) {
	int sections = 1;
	for (int quads : RESIZE_SECTION_QUADS) {
		if (p_component_quads == 2 * quads) {
			sections = 2;
			break;
		}
	}
	const StringName section_quads = SNAME("landscape_quads_per_section");
	const StringName sections_axis = SNAME("landscape_sections_per_component_axis");
	p_history.add_do_method(&p_terrain, SNAME("set_meta"), section_quads, p_component_quads / sections);
	p_history.add_do_method(&p_terrain, SNAME("set_meta"), sections_axis, sections);
	p_history.add_undo_method(&p_terrain, SNAME("set_meta"), section_quads, p_terrain.has_meta(section_quads) ? p_terrain.get_meta(section_quads) : Variant());
	p_history.add_undo_method(&p_terrain, SNAME("set_meta"), sections_axis, p_terrain.has_meta(sections_axis) ? p_terrain.get_meta(sections_axis) : Variant());
}

Vector2i terrain_map_size(const CrimsonTerrain &p_terrain) {
	return p_terrain.get_cell_count() * p_terrain.get_height_segments_per_cell() + Vector2i(1, 1);
}

SpinBox *terrain_map_number(const StringName &p_name, const String &p_accessibility_name, double p_minimum, double p_maximum, double p_default) {
	SpinBox *field = memnew(SpinBox);
	field->set_name(p_name);
	field->set_accessibility_name(p_accessibility_name);
	field->set_min(p_minimum);
	field->set_max(p_maximum);
	field->set_step(1.0);
	field->set_value(p_default);
	field->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	return field;
}

Error unpack_weight_image(const Ref<Image> &p_image, Samples &r_samples) {
	if (p_image.is_null() || p_image->is_empty() || p_image->get_format() != Image::FORMAT_L8) {
		return ERR_INVALID_DATA;
	}
	r_samples.size = p_image->get_size();
	const PackedByteArray bytes = p_image->get_data();
	const Error result = r_samples.values.resize(bytes.size());
	if (result != OK) {
		return result;
	}
	float *output = r_samples.values.ptrw();
	const uint8_t *input = bytes.ptr();
	for (int i = 0; i < bytes.size(); i++) {
		output[i] = input[i] / 255.0f;
	}
	return OK;
}

Error read_terrain_weight_map(const CrimsonTerrain &p_terrain, const StringName &p_target, bool p_raw, Samples &r_samples) {
	const Ref<Image> source = p_raw ? p_terrain.get_active_paint_target_image(p_target) : p_terrain.get_paint_target_image(p_target);
	const Error error = unpack_weight_image(source, r_samples);
	if (error != OK || p_raw || p_terrain.get_paint_target_blend_mode(p_target) != CrimsonTerrain::PAINT_BLEND_FINAL) {
		return error;
	}
	// Legacy weight blending normalizes its complete target group after the edit layers are merged.
	float *weights = r_samples.values.ptrw();
	const int count = r_samples.values.size();
	for (const String &key : p_terrain.get_paint_targets_in_material_order()) {
		if (StringName(key) == p_target || p_terrain.get_paint_target_blend_mode(key) != CrimsonTerrain::PAINT_BLEND_FINAL) {
			continue;
		}
		const Ref<Image> peer = p_terrain.get_paint_target_image(key);
		if (peer.is_null() || peer->get_size() != r_samples.size || peer->get_format() != Image::FORMAT_L8) {
			return ERR_INVALID_DATA;
		}
		const PackedByteArray bytes = peer->get_data();
		const uint8_t *data = bytes.ptr();
		for (int i = 0; i < count; ++i) {
			weights[i] += data[i] / 255.0f;
		}
	}
	const PackedByteArray original = source->get_data();
	const uint8_t *data = original.ptr();
	for (int i = 0; i < count; ++i) {
		if (weights[i] > 0.0f) {
			weights[i] = (data[i] / 255.0f) / weights[i];
		}
	}
	return OK;
}

Ref<Image> pack_weight_image(Vector2i p_size, const PackedFloat32Array &p_values) {
	PackedByteArray bytes;
	if (bytes.resize(p_values.size()) != OK) {
		return Ref<Image>();
	}
	uint8_t *output = bytes.ptrw();
	const float *input = p_values.ptr();
	for (int i = 0; i < p_values.size(); i++) {
		output[i] = Math::round(CLAMP(input[i], 0.0f, 1.0f) * 255.0f);
	}
	return Image::create_from_data(p_size.x, p_size.y, false, Image::FORMAT_L8, bytes);
}

bool uses_legacy_visibility(const CrimsonTerrain &p_terrain, int64_t p_id) {
	const Array layers = p_terrain.get_height_edit_layers();
	return p_id == 0 || (!layers.is_empty() && int64_t(Dictionary(layers[0])[SNAME("id")]) == p_id);
}

Dictionary raw_visibility_blocks(const Dictionary &p_state, int64_t p_id) {
	if (p_id == 0) {
		return p_state.get(SNAME("base"), Dictionary());
	}
	return Dictionary(p_state.get(SNAME("layers"), Dictionary())).get(p_id, Dictionary());
}

template <typename Func>
void visit_legacy_visibility_samples(Vector2i p_cell, Vector2i p_cells, int p_quads, const PackedByteArray &p_bits, Func &&p_visit) {
	using namespace CrimsonTerrainVisibility;
	const Vector2i origin = p_cell * p_quads;
	const int width = p_cells.x * p_quads + 1;
	const int last_x = p_quads - (p_cell.x + 1 < p_cells.x);
	const int last_z = p_quads - (p_cell.y + 1 < p_cells.y);
	const uint8_t *bits = p_bits.ptr();
	for (int z = 0; z <= last_z; ++z) {
		for (int x = 0; x <= last_x; ++x) {
			const int bit = (MIN(z, p_quads - 1) * SEGMENTS / p_quads) * SEGMENTS + MIN(x, p_quads - 1) * SEGMENTS / p_quads;
			const uint8_t mask = 1U << (bit & 7);
			if (bits[bit >> 3] & mask) {
				p_visit(int64_t(origin.y + z) * width + origin.x + x, bit >> 3, mask);
			}
		}
	}
}

Error read_terrain_visibility_map(const CrimsonTerrain &p_terrain, bool p_raw, Samples &r_samples) {
	using namespace CrimsonTerrainVisibility;
	const Vector2i size = terrain_map_size(p_terrain);
	const int64_t id = p_raw ? p_terrain.get_active_height_edit_layer() : 0;
	const Dictionary blocks = p_raw ? raw_visibility_blocks(p_terrain.get_visibility_edit_layer_state(), id) : p_terrain.get_composed_visibility_vertices();
	PackedByteArray pixels = read_vertices(blocks, Rect2i(Vector2i(), size));
	if (pixels.is_empty()) {
		return ERR_OUT_OF_MEMORY;
	}
	if (uses_legacy_visibility(p_terrain, id)) {
		const Dictionary legacy = p_terrain.get_height_visibility();
		uint8_t *data = pixels.ptrw();
		for (const KeyValue<Variant, Variant> &entry : legacy) {
			visit_legacy_visibility_samples(entry.key, p_terrain.get_cell_count(), p_terrain.get_height_segments_per_cell(), entry.value,
					[&](int64_t p_index, int, uint8_t) { data[p_index] = 255; });
		}
	}
	return unpack_weight_image(Image::create_from_data(size.x, size.y, false, Image::FORMAT_L8, pixels), r_samples);
}

Error build_terrain_visibility_import(const CrimsonTerrain &p_terrain, const Ref<Image> &p_image, Dictionary &r_vertices, Dictionary &r_legacy) {
	using namespace CrimsonTerrainVisibility;
	if (p_image.is_null()) {
		return ERR_OUT_OF_MEMORY;
	}
	const Vector2i size = p_image->get_size();
	const int64_t id = p_terrain.get_active_height_edit_layer();
	PackedByteArray pixels = p_image->get_data();
	uint8_t *data = pixels.ptrw();
	if (!r_legacy.is_empty() && uses_legacy_visibility(p_terrain, id)) {
		const PackedByteArray original = read_vertices(raw_visibility_blocks(r_vertices, id), Rect2i(Vector2i(), size));
		if (original.is_empty()) {
			return ERR_OUT_OF_MEMORY;
		}
		const uint8_t *original_data = original.ptr();
		for (const Variant &key : r_legacy.keys()) {
			const Vector2i cell = key;
			const PackedByteArray source = r_legacy[cell];
			PackedByteArray kept = source;
			// A changed coarse bit is represented by its replacement vertices. Other coarse bits keep their existing shape.
			visit_legacy_visibility_samples(cell, p_terrain.get_cell_count(), p_terrain.get_height_segments_per_cell(), source,
					[&](int64_t p_index, int p_byte, uint8_t p_mask) {
						if (data[p_index] != 255) {
							kept.set(p_byte, kept[p_byte] & ~p_mask);
						}
					});
			visit_legacy_visibility_samples(cell, p_terrain.get_cell_count(), p_terrain.get_height_segments_per_cell(), kept,
					[&](int64_t p_index, int, uint8_t) { data[p_index] = original_data[p_index]; });
			if (kept.count(0) == MASK_BYTES) {
				r_legacy.erase(cell);
			} else if (kept != source) {
				r_legacy[cell] = kept;
			}
		}
	}

	Dictionary blocks;
	for (int z = 0; z < size.y; z += VERTEX_BLOCK_SIZE) {
		for (int x = 0; x < size.x; x += VERTEX_BLOCK_SIZE) {
			const int rows = MIN(VERTEX_BLOCK_SIZE, size.y - z);
			const int columns = MIN(VERTEX_BLOCK_SIZE, size.x - x);
			PackedByteArray block;
			for (int row = 0; row < rows; ++row) {
				for (int column = 0; column < columns; ++column) {
					const uint8_t amount = data[int64_t(z + row) * size.x + x + column];
					if (amount != 0) {
						if (block.is_empty() && block.resize_initialized(VERTEX_BLOCK_VALUES) != OK) {
							return ERR_OUT_OF_MEMORY;
						}
						block.set(row * VERTEX_BLOCK_SIZE + column, amount);
					}
				}
			}
			if (!block.is_empty()) {
				blocks[Vector2i(x, z) / VERTEX_BLOCK_SIZE] = block;
			}
		}
	}
	r_vertices[SNAME("version")] = VERTEX_FORMAT_VERSION;
	r_vertices[SNAME("sample_size")] = size;
	if (id == 0) {
		r_vertices[SNAME("base")] = blocks;
	} else {
		Dictionary layers = Dictionary(r_vertices.get(SNAME("layers"), Dictionary())).duplicate();
		if (blocks.is_empty()) {
			layers.erase(id);
		} else {
			layers[id] = blocks;
		}
		r_vertices[SNAME("layers")] = layers;
	}
	return OK;
}

Vector<Vector2i> terrain_transfer_components(const CrimsonTerrain &p_terrain, bool p_loaded_only) {
	Vector<Vector2i> components;
	const Vector2i count = p_terrain.get_cell_count();
	for (int z = 0; z < count.y; z++) {
		for (int x = 0; x < count.x; x++) {
			const Vector2i at(x, z);
			if (p_terrain.has_terrain_component(at) && (!p_loaded_only || p_terrain.is_cell_preview_visible(at))) {
				components.push_back(at);
			}
		}
	}
	return components;
}

Error crop_to_terrain_components(const Samples &p_source, const Vector<Vector2i> &p_components, int p_quads, Samples &r_crop) {
	if (p_components.is_empty()) {
		return ERR_UNCONFIGURED;
	}
	Vector2i first = p_components[0];
	Vector2i last = first;
	for (const Vector2i &component : p_components) {
		first = first.min(component);
		last = last.max(component);
	}
	r_crop.size = (last - first + Vector2i(1, 1)) * p_quads + Vector2i(1, 1);
	const Error error = r_crop.values.resize_initialized(int64_t(r_crop.size.x) * r_crop.size.y);
	if (error != OK) {
		return error;
	}
	const float *source = p_source.values.ptr();
	float *target = r_crop.values.ptrw();
	for (const Vector2i &component : p_components) {
		const Vector2i read = component * p_quads;
		const Vector2i write = (component - first) * p_quads;
		for (int y = 0; y <= p_quads; y++) {
			std::memcpy(target + (write.y + y) * r_crop.size.x + write.x,
					source + (read.y + y) * p_source.size.x + read.x, (p_quads + 1) * sizeof(float));
		}
	}
	return OK;
}

PackedFloat32Array keep_unloaded_terrain_samples(const Samples &p_previous, const PackedFloat32Array &p_imported, const Vector<Vector2i> &p_components, int p_quads) {
	PackedFloat32Array data = p_previous.values;
	const float *source = p_imported.ptr();
	float *target = data.ptrw();
	for (const Vector2i &component : p_components) {
		const Vector2i first = component * p_quads;
		for (int y = 0; y <= p_quads; y++) {
			const int offset = (first.y + y) * p_previous.size.x + first.x;
			std::memcpy(target + offset, source + offset, (p_quads + 1) * sizeof(float));
		}
	}
	return data;
}

} // namespace CrimsonTerrainMapIO

using namespace CrimsonTerrainMapIO;
using namespace CrimsonTerrainRaster;

void CrimsonTerrainEditorPlugin::_build_heightmap_io(VBoxContainer *p_parent) {
	GridContainer *form = memnew(GridContainer);
	form->set_columns(2);
	p_parent->add_child(form);

	form->add_child(memnew(Label(TTR("Map"))));
	terrain_map_target = memnew(CrimsonAuthoringOptionPicker);
	terrain_map_target->set_name("TerrainMapTarget");
	terrain_map_target->set_accessibility_name(TTR("Map"));
	terrain_map_target->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	terrain_map_target->set_clip_text(true);
	terrain_map_target->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_terrain_map_fields).unbind(1));
	form->add_child(terrain_map_target);
	form->add_child(memnew(Label(TTR("Files"))));
	terrain_map_files = memnew(OptionButton);
	terrain_map_files->set_name("TerrainMapFiles");
	terrain_map_files->set_accessibility_name(TTR("Map Files"));
	terrain_map_files->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	terrain_map_files->add_item(TTR("Single File"), 0);
	terrain_map_files->add_item(TTR("Tiled Set"), 1);
	terrain_map_files->set_item_tooltip(1, TTR("Import by choosing one file in an _xN_yN tile set. Export one file per component."));
	terrain_map_files->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_terrain_map_fields).unbind(1));
	form->add_child(terrain_map_files);

	form->add_child(memnew(Label(TTR("Import Fit"))));
	terrain_map_transform = memnew(OptionButton);
	terrain_map_transform->set_name("TerrainMapTransform");
	terrain_map_transform->set_accessibility_name(TTR("Import Fit"));
	terrain_map_transform->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	terrain_map_transform->set_fit_to_longest_item(false);
	terrain_map_transform->set_clip_text(true);
	terrain_map_transform->add_item(TTR("Original"), ORIGINAL);
	terrain_map_transform->set_item_tooltip(0, TTR("Copy at the given offset and leave the surrounding samples unchanged."));
	terrain_map_transform->add_item(TTR("Expand"), EXPAND);
	terrain_map_transform->set_item_tooltip(1, TTR("Extend the nearest image edge to fill the outside area. A larger image is clipped."));
	terrain_map_transform->add_item(TTR("Resample"), RESAMPLE);
	terrain_map_transform->set_item_tooltip(2, TTR("Scale the entire image to the terrain sample grid."));
	terrain_map_transform->add_item(TTR("Subregion"), SUBREGION);
	terrain_map_transform->set_item_tooltip(3, TTR("Copy at the given offset and reset all samples outside it. Height resets to the format minimum."));
	terrain_map_transform->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_terrain_map_fields).unbind(1));
	form->add_child(terrain_map_transform);

	terrain_map_offset_label = memnew(Label(TTR("Import Offset")));
	form->add_child(terrain_map_offset_label);
	HBoxContainer *offset = memnew(HBoxContainer);
	form->add_child(offset);
	constexpr int max_offset = CrimsonTerrain::MAX_CELLS_PER_AXIS * CrimsonTerrain::MAX_HEIGHT_SEGMENTS_PER_CELL + 1;
	terrain_map_offset_x = terrain_map_number(SNAME("TerrainMapOffsetX"), TTR("Sample Offset X"), -max_offset, max_offset, 0.0);
	terrain_map_offset_z = terrain_map_number(SNAME("TerrainMapOffsetZ"), TTR("Sample Offset Z"), -max_offset, max_offset, 0.0);
	terrain_map_offset_x->set_prefix("X");
	terrain_map_offset_z->set_prefix("Z");
	offset->add_child(terrain_map_offset_x);
	offset->add_child(terrain_map_offset_z);

	terrain_map_scale_label = memnew(Label(TTR("Z Scale")));
	form->add_child(terrain_map_scale_label);
	terrain_map_z_scale = terrain_map_number(SNAME("TerrainMapZScale"), TTR("Unreal Z Scale"), 0.01, 10000.0, 100.0);
	terrain_map_z_scale->set_step(0.01);
	terrain_map_z_scale->set_value(100.0);
	terrain_map_z_scale->set_tooltip_text(TTR("Unreal Landscape height scale. At 100, a 16-bit map covers -256 m to about +256 m."));
	form->add_child(terrain_map_z_scale);

	terrain_map_flip = memnew(CheckBox(TTR("Flip North-South")));
	terrain_map_flip->set_name("TerrainMapFlipRows");
	terrain_map_flip->set_tooltip_text(TTR("Import reverses rows within each image. Export reverses Y indices in tile filenames and preserves the image rows."));
	terrain_map_flip->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_landscape_map_flip));
	p_parent->add_child(terrain_map_flip);
	terrain_map_loaded = memnew(CheckBox(TTR("Loaded Components Only")));
	terrain_map_loaded->set_name("TerrainMapLoadedOnly");
	terrain_map_loaded->set_tooltip_text(TTR("Transfer only components currently loaded for editing in StreamingWorld."));
	terrain_map_loaded->set_pressed_no_signal(true);
	p_parent->add_child(terrain_map_loaded);
	terrain_map_loaded->hide();
	terrain_map_export_edit_layer = memnew(CheckBox(TTR("Export Selected Edit Layer")));
	terrain_map_export_edit_layer->set_name("TerrainMapExportEditLayer");
	terrain_map_export_edit_layer->set_tooltip_text(TTR("Export raw samples from the selected edit layer. Turn this off to export the blended result."));
	terrain_map_export_edit_layer->set_pressed_no_signal(true);
	p_parent->add_child(terrain_map_export_edit_layer);
	terrain_map_export_edit_layer->hide();

	HBoxContainer *actions = memnew(HBoxContainer);
	p_parent->add_child(actions);
	Button *import_button = memnew(Button(TTR("Import Map...")));
	import_button->set_name("TerrainMapImport");
	import_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	import_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_terrain_map).bind(true));
	actions->add_child(import_button);
	Button *export_button = memnew(Button(TTR("Export Map...")));
	export_button->set_name("TerrainMapExport");
	export_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	export_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_browse_terrain_map).bind(false));
	actions->add_child(export_button);
	_build_terrain_map_batch(p_parent);
	terrain_map_status = memnew(Label);
	terrain_map_status->set_name("TerrainMapStatus");
	terrain_map_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	p_parent->add_child(terrain_map_status);

	terrain_map_import = memnew(EditorFileDialog);
	terrain_map_import->set_name("TerrainMapImportDialog");
	terrain_map_import->set_access(FileDialog::ACCESS_FILESYSTEM);
	terrain_map_import->set_file_mode(FileDialog::FILE_MODE_OPEN_FILE);
	terrain_map_import->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_terrain_map_file_selected).bind(true, false));
	p_parent->add_child(terrain_map_import);
	terrain_map_export = memnew(EditorFileDialog);
	terrain_map_export->set_name("TerrainMapExportDialog");
	terrain_map_export->set_access(FileDialog::ACCESS_FILESYSTEM);
	terrain_map_export->set_file_mode(FileDialog::FILE_MODE_SAVE_FILE);
	terrain_map_export->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_terrain_map_file_selected).bind(false, false));
	p_parent->add_child(terrain_map_export);
	terrain_map_overwrite = memnew(ConfirmationDialog);
	terrain_map_overwrite->set_name("TerrainMapOverwriteTiles");
	terrain_map_overwrite->set_title(TTR("Replace Exported Tiles"));
	terrain_map_overwrite->connect(SNAME("confirmed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_overwrite_terrain_map_tiles));
	p_parent->add_child(terrain_map_overwrite);
	_refresh_terrain_map_targets();
}

void CrimsonTerrainEditorPlugin::_refresh_terrain_map_targets() {
	const Variant selected = terrain_map_target->get_selected_metadata();
	terrain_map_target->clear();
	terrain_map_target->add_item(TTR("Heightmap"), 0);
	terrain_map_target->set_item_metadata(0, StringName());
	const CrimsonTerrain *terrain = _get_terrain();
	if (terrain) {
		terrain_map_target->add_item(TTR("Visibility"), VISIBILITY_MAP_ID);
		terrain_map_target->set_item_metadata(1, VISIBILITY_MAP_ID);
		terrain_map_target->set_item_tooltip(1, TTR("8-bit visibility mask. Zero is visible and 255 is a hole."));
		for (int slot = 0; slot < CrimsonTerrain::PAINT_LAYER_COUNT; ++slot) {
			const String label = slot == 0 ? TTR("Base Weight") : vformat(TTR("Layer %d Weight"), slot);
			terrain_map_target->add_item(label, slot + 1);
			terrain_map_target->set_item_metadata(terrain_map_target->get_item_count() - 1, CrimsonTerrain::get_paint_target_key(slot));
		}
		const PackedStringArray declared = terrain->get_paint_targets_in_material_order();
		const PackedStringArray available = terrain->get_visible_paint_target_keys();
		for (const String &name : declared) {
			if (available.find(name) < CrimsonTerrain::PAINT_LAYER_COUNT) {
				continue;
			}
			const int row = terrain_map_target->get_item_count();
			terrain_map_target->add_item(vformat(TTR("%s Weight"), name.capitalize()), row);
			terrain_map_target->set_item_metadata(row, StringName(name));
			terrain_map_target->set_item_tooltip(row, name);
		}
	}
	terrain_map_target->select(0);
	for (int row = 1; row < terrain_map_target->get_item_count(); ++row) {
		if (terrain_map_target->get_item_metadata(row) == selected) {
			terrain_map_target->select(row);
			break;
		}
	}
	_refresh_terrain_map_fields();
}

void CrimsonTerrainEditorPlugin::_refresh_terrain_map_scope() {
	if (terrain_map_loaded) {
		const CrimsonTerrain *terrain = _get_terrain();
		terrain_map_loaded->set_visible(terrain && Object::cast_to<StreamingWorld>(terrain->get_parent()));
		terrain_map_export_edit_layer->set_visible(terrain && terrain->get_active_height_edit_layer() != 0);
	}
}

void CrimsonTerrainEditorPlugin::_refresh_terrain_map_fields() {
	const bool has_offset = terrain_map_transform->get_selected_id() != RESAMPLE;
	Control *offset = Object::cast_to<Control>(terrain_map_offset_x->get_parent());
	offset->set_visible(has_offset);
	terrain_map_offset_label->set_visible(has_offset);
	const bool heights = is_height_map(terrain_map_target->get_selected_metadata());
	terrain_map_z_scale->set_visible(heights);
	terrain_map_scale_label->set_visible(heights);
	terrain_map_status->set_text(String());
}

void CrimsonTerrainEditorPlugin::_browse_terrain_map(bool p_importing) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	terrain_map_terrain = terrain->get_instance_id();
	terrain_map_dialog_target = terrain_map_target->get_selected_metadata();
	terrain_map_dialog_edit_layer = (p_importing || terrain_map_export_edit_layer->is_pressed()) ? terrain->get_active_height_edit_layer() : 0;
	const bool heights = is_height_map(terrain_map_dialog_target);
	const bool visibility = is_visibility_map(terrain_map_dialog_target);
	EditorFileDialog *dialog = p_importing ? terrain_map_import : terrain_map_export;
	const bool tiled = terrain_map_files->get_selected_id() == 1;
	dialog->set_title(p_importing && tiled ? TTR("Choose One Terrain Tile") : (p_importing ? TTR("Import Terrain Map") : TTR("Export Terrain Map")));
	dialog->clear_filters();
	dialog->add_filter("*.png", heights ? TTR("Grayscale Heightmap") : (visibility ? TTR("Grayscale Visibility Mask") : TTR("Grayscale Layer Weight")));
	dialog->add_filter(heights ? "*.r16" : "*.r8", heights ? TTR("Raw 16-bit Heightmap") : (visibility ? TTR("Raw 8-bit Visibility Mask") : TTR("Raw 8-bit Layer Weight")));
	dialog->add_filter("*.raw", TTR("RAW with JSON Metadata"));
	if (!p_importing) {
		dialog->set_current_file(heights ? "heightmap.png" : (visibility ? "visibility.png" : vformat("%s-weight.png", String(terrain_map_dialog_target).validate_filename())));
	}
	dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_overwrite_terrain_map_tiles() {
	_terrain_map_file_selected(terrain_map_overwrite_path, false, true);
}

void CrimsonTerrainEditorPlugin::_terrain_map_file_selected(const String &p_path, bool p_importing, bool p_overwrite) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->get_instance_id() != terrain_map_terrain || !terrain->has_terrain()) {
		terrain_map_status->set_text(TTR("The terrain selection changed. Open the file picker again."));
		return;
	}
	const Variant map_target = terrain_map_target->get_selected_metadata();
	const bool raw_edit_layer = p_importing || terrain_map_export_edit_layer->is_pressed();
	if (map_target != terrain_map_dialog_target || (raw_edit_layer ? terrain->get_active_height_edit_layer() : 0) != terrain_map_dialog_edit_layer) {
		terrain_map_status->set_text(TTR("The map or edit layer changed. Open the file picker again."));
		return;
	}
	const bool visibility = is_visibility_map(map_target);
	const StringName layer = visibility ? StringName() : StringName(map_target);
	const Kind kind = is_height_map(map_target) ? HEIGHTMAP : WEIGHTMAP;
	if (p_importing) {
		_finish_stroke();
		if (kind == WEIGHTMAP && !terrain->can_edit_paint_targets()) {
			terrain_map_status->set_text(visibility ? TTR("Select an editable Visibility layer before importing.") : TTR("Select an editable paint layer before importing."));
			return;
		}
	}
	const Vector2i size = terrain_map_size(*terrain);
	const real_t z_scale = terrain_map_z_scale->get_value();
	const bool flip = terrain_map_flip->is_pressed();
	const bool tiled = terrain_map_files->get_selected_id() == 1;
	const bool loaded_only = terrain_map_loaded->is_visible() && terrain_map_loaded->is_pressed();
	const Vector<Vector2i> components = loaded_only || tiled || visibility ? terrain_transfer_components(*terrain, loaded_only) : Vector<Vector2i>();
	const int quads = terrain->get_height_segments_per_cell();
	if (loaded_only && components.is_empty()) {
		terrain_map_status->set_text(TTR("Load at least one component first, or transfer all components."));
		return;
	}
	String message;
	Samples previous;
	if (kind == HEIGHTMAP) {
		previous.size = size;
		previous.values = raw_edit_layer ? terrain->get_heightmap_import_samples() : terrain->get_heights();
		if (p_importing && terrain->get_active_height_edit_layer() != 0 && !terrain->can_edit_active_height_edit_layer()) {
			terrain_map_status->set_text(TTR("Select an editable height layer before importing."));
			return;
		}
		if (previous.values.size() != int64_t(size.x) * size.y) {
			terrain_map_status->set_text(TTR("The heightmap sample grid is unavailable."));
			return;
		}
	} else {
		const Error error = visibility ? read_terrain_visibility_map(*terrain, raw_edit_layer, previous) : read_terrain_weight_map(*terrain, layer, raw_edit_layer, previous);
		if (error != OK) {
			terrain_map_status->set_text(visibility ? TTR("The Visibility sample grid is unavailable.") : TTR("The selected paint layer has no available sample grid."));
			return;
		}
	}
	if (!p_importing) {
		if (tiled) {
			const Error error = save_tiled(p_path, kind, z_scale, flip, previous, quads, components, p_overwrite, message);
			if (error == ERR_ALREADY_EXISTS) {
				terrain_map_overwrite_path = p_path;
				terrain_map_overwrite->set_text(message);
				terrain_map_overwrite->popup_centered();
			} else {
				terrain_map_status->set_text(error == OK ? vformat(TTR("Exported %d tiles."), components.size()) : message);
			}
			return;
		}
		Samples source = previous;
		if (loaded_only && crop_to_terrain_components(previous, components, quads, source) != OK) {
			terrain_map_status->set_text(TTR("The loaded component map could not be prepared."));
			return;
		}
		const Error error = save(p_path, kind, z_scale, false, source, message);
		terrain_map_status->set_text(error == OK ? vformat(TTR("Exported %s (%d x %d)."), p_path.get_file(), source.size.x, source.size.y) : message);
		return;
	}

	Samples samples;
	const Error loaded = tiled ? load_tiled(p_path, kind, z_scale, flip, samples, message) : load(p_path, kind, z_scale, flip, samples, message);
	if (loaded != OK) {
		terrain_map_status->set_text(message);
		return;
	}
	const Transform fit = Transform(terrain_map_transform->get_selected_id());
	const Vector2i map_offset(terrain_map_offset_x->get_value(), terrain_map_offset_z->get_value());
	PackedFloat32Array output;
	if (transform_import(samples, size, fit, map_offset, kind, z_scale, previous.values, output) != OK) {
		terrain_map_status->set_text(TTR("The map could not be placed on the terrain grid. Check the offset and dimensions."));
		return;
	}
	if (loaded_only || visibility) {
		output = keep_unloaded_terrain_samples(previous, output, components, quads);
	}
	if (output == previous.values) {
		terrain_map_status->set_text(TTR("The imported map matches the current samples."));
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	if (kind == HEIGHTMAP && terrain->get_active_height_edit_layer() != 0) {
		Dictionary before;
		Dictionary after;
		terrain->import_height_edit_layer_samples(output, before, after);
		if (before.is_empty()) {
			terrain_map_status->set_text(TTR("The import did not change the selected height layer."));
			return;
		}
		undo_redo->create_action(TTR("Import Heightmap"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("apply_height_patch"), after);
		undo_redo->add_undo_method(terrain, SNAME("apply_height_patch"), before);
		undo_redo->commit_action(false);
	} else if (kind == HEIGHTMAP) {
		undo_redo->create_action(TTR("Import Heightmap"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("set_heights"), output);
		undo_redo->add_undo_method(terrain, SNAME("set_heights"), previous.values);
		undo_redo->commit_action();
	} else if (visibility) {
		const Dictionary before_vertices = terrain->get_visibility_edit_layer_state();
		const Dictionary before_legacy = terrain->get_height_visibility();
		Dictionary after_vertices = before_vertices.duplicate(true);
		Dictionary after_legacy = before_legacy.duplicate();
		if (build_terrain_visibility_import(*terrain, pack_weight_image(size, output), after_vertices, after_legacy) != OK) {
			terrain_map_status->set_text(TTR("The Visibility map could not be applied to this layer."));
			return;
		}
		undo_redo->create_action(TTR("Import Visibility Mask"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("set_visibility_edit_layer_state"), after_vertices);
		undo_redo->add_undo_method(terrain, SNAME("set_visibility_edit_layer_state"), before_vertices);
		if (before_legacy != after_legacy) {
			undo_redo->add_do_method(terrain, SNAME("set_height_visibility"), after_legacy);
			undo_redo->add_undo_method(terrain, SNAME("set_height_visibility"), before_legacy);
		}
		undo_redo->commit_action();
	} else {
		const Dictionary previous_paint = terrain->get_paint_weights();
		if (!terrain->set_paint_target_image(layer, pack_weight_image(size, output))) {
			terrain_map_status->set_text(TTR("The weight map could not be applied to this layer."));
			return;
		}
		const Dictionary updated_paint = terrain->get_paint_weights();
		undo_redo->create_action(TTR("Import Terrain Layer Weight"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("set_paint_weights"), updated_paint);
		undo_redo->add_undo_method(terrain, SNAME("set_paint_weights"), previous_paint);
		undo_redo->commit_action(false);
	}
	terrain_map_status->set_text(vformat(TTR("Imported %s (%d x %d)."), p_path.get_file(), samples.size.x, samples.size.y));
}

void CrimsonTerrainEditorPlugin::_build_landscape_resize(VBoxContainer *p_parent) {
	terrain_resize_description = memnew(Label);
	terrain_resize_description->set_name("TerrainResizeDescription");
	terrain_resize_description->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	p_parent->add_child(terrain_resize_description);
	GridContainer *resolution = memnew(GridContainer);
	resolution->set_columns(2);
	p_parent->add_child(resolution);
	resolution->add_child(memnew(Label(TTR("Resize Mode"))));
	terrain_resize_mode = memnew(OptionButton);
	terrain_resize_mode->set_name("TerrainResizeMode");
	terrain_resize_mode->set_accessibility_name(TTR("Resize Mode"));
	terrain_resize_mode->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	terrain_resize_mode->add_item(TTR("Expand"), RESIZE_EXPAND);
	terrain_resize_mode->set_item_tooltip(0, TTR("Round up to whole components at the original sample spacing. Pad the terrain with its edge heights."));
	terrain_resize_mode->add_item(TTR("Clip"), RESIZE_CLIP);
	terrain_resize_mode->set_item_tooltip(1, TTR("Round down to whole components at the original sample spacing. Clip around the center."));
	terrain_resize_mode->add_item(TTR("Resample"), RESIZE_RESAMPLE);
	terrain_resize_mode->set_item_tooltip(2, TTR("Change sample density while keeping the component footprints and landscape dimensions."));
	resolution->add_child(terrain_resize_mode);
	resolution->add_child(memnew(Label(TTR("Quads per Component"))));
	terrain_resize_segments = memnew(OptionButton);
	terrain_resize_segments->set_name("TerrainResizeResolution");
	terrain_resize_segments->set_accessibility_name(TTR("Quads per Component"));
	terrain_resize_segments->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	for (int quads : RESIZE_SECTION_QUADS) {
		for (int across : { 1, 2 }) {
			const int segments = quads * across;
			if (CrimsonTerrain::is_supported_height_resolution(segments)) {
				const String layout = across == 1 ? TTR("1 section") : TTR("2 x 2 sections");
				terrain_resize_segments->add_item(vformat(TTR("%d quads (%d per section, %s)"), segments, quads, layout), segments);
			}
		}
	}
	for (int segments : { 64, 128, 252, 256 }) {
		if (CrimsonTerrain::is_supported_height_resolution(segments)) {
			terrain_resize_segments->add_item(vformat(TTR("%d quads (legacy)"), segments), segments);
		}
	}
	terrain_resize_segments->set_fit_to_longest_item(false);
	terrain_resize_segments->set_clip_text(true);
	resolution->add_child(terrain_resize_segments);
	terrain_resize_apply = memnew(Button(TTR("Apply Resize")));
	terrain_resize_apply->set_name("TerrainResizeApply");
	terrain_resize_apply->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_resize_landscape));
	p_parent->add_child(terrain_resize_apply);
	terrain_resize_mode->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_landscape_resize).unbind(1));
	terrain_resize_segments->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_landscape_resize).unbind(1));
}

void CrimsonTerrainEditorPlugin::_refresh_landscape_resize() {
	if (!terrain_resize_apply) {
		return;
	}
	const CrimsonTerrain *terrain = _get_terrain();
	const bool available = terrain && terrain->has_terrain();
	const bool streamed = available && Object::cast_to<StreamingWorld>(terrain->get_parent());
	const Rect2i occupied = available && !streamed ? terrain->get_landscape_resize_bounds() : Rect2i();
	const bool enabled = occupied.has_area();
	if (available && terrain_resize_context != terrain->get_instance_id()) {
		terrain_resize_context = terrain->get_instance_id();
		const int stored = terrain_resize_segments->get_item_index(terrain->get_height_segments_per_cell());
		if (stored >= 0) {
			terrain_resize_segments->select(stored);
		}
	}
	const int selected = terrain_resize_segments->get_selected_id();
	const int mode = terrain_resize_mode->get_selected_id();
	terrain_resize_mode->set_disabled(!enabled);
	terrain_resize_segments->set_disabled(!enabled);
	Vector2i target_components;
	real_t target_cell_size = 0;
	const bool supported = enabled && terrain->get_landscape_retile_grid(selected, mode == RESIZE_EXPAND, target_components, target_cell_size, mode == RESIZE_RESAMPLE);
	terrain_resize_apply->set_disabled(!supported || selected == terrain->get_height_segments_per_cell());
	if (streamed) {
		terrain_resize_description->set_text(TTR("Resize is available for standalone landscapes. Streaming components use the StreamingWorld grid."));
	} else if (supported) {
		const Vector2i present = occupied.size * terrain->get_height_segments_per_cell() + Vector2i(1, 1);
		const Vector2i proposed = target_components * selected + Vector2i(1, 1);
		const Basis basis = terrain->get_global_basis();
		const real_t width = target_cell_size * basis.get_column(0).length();
		const real_t depth = target_cell_size * basis.get_column(2).length();
		terrain_resize_description->set_text(vformat(TTR("Current: %d x %d samples. New: %d x %d samples in %d x %d components (%.2f x %.2f m each)."), present.x, present.y, proposed.x, proposed.y, target_components.x, target_components.y, width, depth));
	} else if (available && !enabled) {
		terrain_resize_description->set_text(TTR("There are no landscape components to resize."));
	} else if (available) {
		terrain_resize_description->set_text(TTR("The new component grid exceeds the supported landscape dimensions."));
	} else {
		terrain_resize_description->set_text(String());
	}
}

void CrimsonTerrainEditorPlugin::_resize_landscape() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain() || Object::cast_to<StreamingWorld>(terrain->get_parent())) {
		return;
	}
	const Rect2i occupied = terrain->get_landscape_resize_bounds();
	if (!occupied.has_area()) {
		return;
	}
	_finish_stroke();
	const int previous_segments = terrain->get_height_segments_per_cell();
	const int next_segments = terrain_resize_segments->get_selected_id();
	if (previous_segments == next_segments) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	const int mode = terrain_resize_mode->get_selected_id();
	const bool resampling = mode == RESIZE_RESAMPLE;
	const bool has_deleted_outer_components = occupied != Rect2i(Vector2i(), terrain->get_cell_count());
	if (!resampling || has_deleted_outer_components) {
		Dictionary previous;
		Dictionary next;
		const Error error = terrain->build_landscape_retile(next_segments, mode == RESIZE_EXPAND, previous, next, resampling);
		if (error == ERR_ALREADY_IN_USE) {
			terrain_resize_description->set_text(TTR("The new grid would merge components from different levels. Move them to the same level or choose another component size."));
			return;
		}
		if (error != OK) {
			terrain_resize_description->set_text(TTR("The landscape data could not be converted to the selected component grid."));
			return;
		}
		undo_redo->create_action(resampling ? TTR("Resample Landscape") : TTR("Resize Landscape Components"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("_apply_landscape_retile"), next);
		undo_redo->add_undo_method(terrain, SNAME("_apply_landscape_retile"), previous);
		record_resize_sections(*undo_redo, *terrain, next_segments);
		undo_redo->commit_action();
		return;
	}
	const Samples source{ terrain_map_size(*terrain), terrain->get_heights() };
	const Vector2i next_size = terrain->get_cell_count() * next_segments + Vector2i(1, 1);
	PackedFloat32Array output;
	if (transform(source, next_size, RESAMPLE_PACKED_HEIGHT, Vector2i(), 0.0, PackedFloat32Array(), output) != OK) {
		terrain_resize_description->set_text(TTR("There was not enough memory to resample the heightfield."));
		return;
	}
	Dictionary layer_state;
	if (terrain->build_landscape_resample_layers(next_segments, layer_state) != OK) {
		terrain_resize_description->set_text(TTR("The edit layers could not be resampled to the selected grid."));
		return;
	}
	Dictionary resized_paint;
	if (terrain->build_landscape_resample_paint(next_segments, resized_paint) != OK) {
		terrain_resize_description->set_text(TTR("The painted layers could not be resampled to the selected grid."));
		return;
	}
	undo_redo->create_action(TTR("Resample Landscape"), UndoRedo::MERGE_DISABLE, terrain);
	const Dictionary resized_visibility = terrain->build_visibility_grid_state(next_size, Vector2i(), true);
	undo_redo->add_do_method(terrain, SNAME("_replace_landscape_sampling"), next_segments, next_segments, output, layer_state, resized_visibility, resized_paint);
	undo_redo->add_undo_method(terrain, SNAME("_replace_landscape_sampling"), previous_segments, terrain->get_sculpt_resolution(), source.values, terrain->get_height_edit_layer_state(), terrain->get_visibility_edit_layer_state(), terrain->get_paint_weights());
	record_resize_sections(*undo_redo, *terrain, next_segments);
	undo_redo->commit_action();
}

#endif // TOOLS_ENABLED
