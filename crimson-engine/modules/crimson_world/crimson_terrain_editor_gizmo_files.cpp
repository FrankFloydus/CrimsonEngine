#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "crimson_terrain_raster.h"

#include "core/object/callable_mp.h"
#include "editor/gui/editor_file_dialog.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"
#include "scene/scene_string_names.h"

namespace {
using namespace CrimsonTerrainRaster;

constexpr float GIZMO_HEIGHT_TICKS = 65535.0f;
constexpr int MAX_GIZMO_RASTER_SIDE = CrimsonTerrain::MAX_CELLS_PER_AXIS * CrimsonTerrain::MAX_HEIGHT_SEGMENTS_PER_CELL + 1;

SpinBox *gizmo_dimension(GridContainer *p_parent, const StringName &p_name, const String &p_label) {
	p_parent->add_child(memnew(Label(p_label)));
	SpinBox *field = memnew(SpinBox);
	field->set_name(p_name);
	field->set_accessibility_name(p_label);
	field->set_min(0);
	field->set_max(MAX_GIZMO_RASTER_SIDE);
	field->set_step(1);
	field->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	field->set_tooltip_text(TTR("Enter the raw file dimensions when it has no metadata. Zero uses the dimensions stored with the file."));
	p_parent->add_child(field);
	return field;
}

real_t sample_gizmo_weight(const PackedByteArray &p_bytes, Vector2i p_size, const Vector2 &p_sample) {
	const Vector2i last = p_size - Vector2i(1, 1);
	const Vector2 position = p_sample.clamp(Vector2(), Vector2(last));
	const Vector2i a = position.floor();
	const Vector2i b = (a + Vector2i(1, 1)).min(last);
	const Vector2 weight = position - Vector2(a);
	const uint8_t *data = p_bytes.ptr();
	return Math::lerp(Math::lerp(real_t(data[a.y * p_size.x + a.x]), real_t(data[a.y * p_size.x + b.x]), weight.x),
			Math::lerp(real_t(data[b.y * p_size.x + a.x]), real_t(data[b.y * p_size.x + b.x]), weight.x), weight.y) / 255.0;
}

Error make_gizmo_export(const Dictionary &p_clip, const StringName &p_target, Samples &r_samples) {
	const Vector2i size = p_clip.get("size", Vector2i());
	const PackedFloat32Array heights = p_clip.get("heights", PackedFloat32Array());
	const PackedFloat32Array coverage = p_clip.get("coverage", PackedFloat32Array());
	if (size.x < 1 || size.y < 1 || heights.size() != int64_t(size.x) * size.y || (!coverage.is_empty() && coverage.size() != heights.size())) {
		return ERR_INVALID_DATA;
	}
	Vector2i first;
	Vector2i last = size - Vector2i(1, 1);
	if (!coverage.is_empty()) {
		first = size;
		last = Vector2i(-1, -1);
		for (int z = 0; z < size.y; ++z) {
			for (int x = 0; x < size.x; ++x) {
				if (coverage[z * size.x + x] > 0.0) {
					first = first.min(Vector2i(x, z));
					last = last.max(Vector2i(x, z));
				}
			}
		}
		if (last.x < 0) {
			return ERR_UNCONFIGURED;
		}
	}

	r_samples.size = last - first + Vector2i(1, 1);
	const Error allocation = r_samples.values.resize(r_samples.size.x * r_samples.size.y);
	if (allocation != OK) {
		return allocation;
	}
	float *values = r_samples.values.ptrw();
	if (p_target == StringName()) {
		const PackedFloat32Array raw = p_clip.get("gizmo_heightmap_samples", PackedFloat32Array());
		const real_t bottom = p_clip.get("gizmo_source_bottom", 0.0);
		const real_t length = p_clip.get("gizmo_source_height", 1.0);
		if (length <= 0.0 || !Math::is_finite(length) || (!raw.is_empty() && raw.size() != heights.size())) {
			return ERR_INVALID_DATA;
		}
		for (int z = first.y; z <= last.y; ++z) {
			for (int x = first.x; x <= last.x; ++x) {
				const int i = z * size.x + x;
				const bool selected = coverage.is_empty() || coverage[i] > 0.0;
				if (!selected) {
					*values++ = height_from_sample(0, 100.0);
				} else if (!raw.is_empty()) {
					*values++ = raw[i];
				} else {
					const real_t normalized = CLAMP((heights[i] - bottom) / length, real_t(0), real_t(1));
					*values++ = height_from_sample(uint16_t(normalized * GIZMO_HEIGHT_TICKS), 100.0);
				}
			}
		}
		return OK;
	}

	const Dictionary imported = p_clip.get("gizmo_layer_pixels", Dictionary());
	const Dictionary captured = p_clip.get("paint_target_pixels", Dictionary());
	const bool direct_samples = imported.has(p_target);
	const PackedByteArray bytes = direct_samples ? imported.get(p_target, PackedByteArray()) : captured.get(p_target, PackedByteArray());
	const Vector2i data_size = direct_samples ? size : Vector2i(p_clip.get("paint_target_size", size));
	const bool implicit_samples = !direct_samples && captured.has(p_target) && bytes.is_empty();
	if (!implicit_samples && bytes.size() != int64_t(data_size.x) * data_size.y) {
		return ERR_DOES_NOT_EXIST;
	}
	const float default_weight = p_target == SNAME("base") ? 1.0f : 0.0f;
	const real_t pitch = p_clip.get("step", 1.0);
	const real_t data_pitch = p_clip.get("paint_target_step", pitch);
	const Vector2 center = p_clip.get("gizmo_source_center", Vector2());
	const Vector2 box_size = p_clip.get("gizmo_source_size", Vector2(size) * pitch);
	const Vector2 data_origin = p_clip.get("paint_target_origin", Vector2());
	const real_t rotation = p_clip.get("gizmo_source_rotation", 0.0);
	const Vector2 half_content = (box_size - Vector2(pitch, pitch)) * 0.5;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const int i = z * size.x + x;
			const Vector2 local = center + (Vector2(x, z) * pitch - half_content).rotated(rotation);
			if (!coverage.is_empty() && coverage[i] <= 0.0) {
				*values++ = 0.0;
			} else if (implicit_samples) {
				*values++ = default_weight;
			} else {
				*values++ = direct_samples ? bytes[i] / 255.0f : sample_gizmo_weight(bytes, data_size, (local - data_origin) / data_pitch);
			}
		}
	}
	return OK;
}
} // namespace

void CrimsonTerrainEditorPlugin::_build_region_gizmo_files(VBoxContainer *p_parent) {
	region_file_controls = memnew(VBoxContainer);
	p_parent->add_child(region_file_controls);
	GridContainer *fields = memnew(GridContainer);
	fields->set_columns(2);
	region_file_controls->add_child(fields);
	fields->add_child(memnew(Label(TTR("Gizmo File"))));
	region_file_target = memnew(OptionButton);
	region_file_target->set_name("TerrainRegionFileTarget");
	region_file_target->set_accessibility_name(TTR("Gizmo File"));
	region_file_target->set_fit_to_longest_item(false);
	region_file_target->set_clip_text(true);
	region_file_target->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_file_target->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_region_gizmo_files).unbind(1));
	fields->add_child(region_file_target);
	region_file_width = gizmo_dimension(fields, SNAME("TerrainRegionFileWidth"), TTR("RAW Width"));
	region_file_depth = gizmo_dimension(fields, SNAME("TerrainRegionFileDepth"), TTR("RAW Height"));
	HBoxContainer *buttons = memnew(HBoxContainer);
	region_file_controls->add_child(buttons);
	region_file_import = memnew(Button(TTR("Import Gizmo")));
	region_file_import->set_name("TerrainRegionFileImport");
	region_file_import->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_file_import->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_open_region_gizmo_file).bind(false));
	buttons->add_child(region_file_import);
	region_file_export = memnew(Button(TTR("Export Gizmo")));
	region_file_export->set_name("TerrainRegionFileExport");
	region_file_export->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_file_export->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_open_region_gizmo_file).bind(true));
	buttons->add_child(region_file_export);
	region_file_status = memnew(Label);
	region_file_status->set_name("TerrainRegionFileStatus");
	region_file_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	region_file_controls->add_child(region_file_status);

	region_file_dialog = memnew(EditorFileDialog);
	region_file_dialog->set_name("TerrainRegionGizmoFileDialog");
	region_file_dialog->set_access(EditorFileDialog::ACCESS_FILESYSTEM);
	region_file_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_region_gizmo_file_selected));
	region_file_controls->add_child(region_file_dialog);
}

void CrimsonTerrainEditorPlugin::_refresh_region_gizmo_files() {
	const bool visible = sculpt_mode == BrushMode::REGION_COPY_PASTE;
	region_file_controls->set_visible(visible);
	if (!visible) {
		return;
	}
	CrimsonTerrain *terrain = _get_terrain();
	const int selected = region_file_target->get_selected();
	const StringName target = selected >= 1 ? StringName(region_file_target->get_item_metadata(selected)) : StringName();
	const PackedStringArray layers = terrain ? terrain->get_paint_target_keys() : PackedStringArray();
	bool list_changed = int(layers.size()) + 1 != region_file_target->get_item_count();
	for (int i = 0; !list_changed && i < layers.size(); ++i) {
		list_changed = StringName(region_file_target->get_item_metadata(i + 1)) != StringName(layers[i]);
	}
	if (list_changed) {
		region_file_target->clear();
		region_file_target->add_item(TTR("Heightmap"));
		int restore = 0;
		for (const String &layer : layers) {
			const int item = region_file_target->get_item_count();
			region_file_target->add_item(layer.capitalize());
			region_file_target->set_item_metadata(item, StringName(layer));
			if (StringName(layer) == target) {
				restore = item;
			}
		}
		region_file_target->select(restore);
	}
	const int item = region_file_target->get_selected();
	const StringName active_target = item > 0 ? StringName(region_file_target->get_item_metadata(item)) : StringName();
	const bool clipboard = !sculpt_height_clipboard.is_empty();
	const Dictionary imported = sculpt_height_clipboard.get("gizmo_layer_pixels", Dictionary());
	const Dictionary captured = sculpt_height_clipboard.get("paint_target_pixels", Dictionary());
	region_file_import->set_disabled(!terrain || (!clipboard && active_target != StringName()));
	region_file_export->set_disabled(!clipboard || (active_target != StringName() && !imported.has(active_target) && !captured.has(active_target)));
}

void CrimsonTerrainEditorPlugin::_open_region_gizmo_file(bool p_export) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || (p_export ? region_file_export : region_file_import)->is_disabled()) {
		return;
	}
	const int item = region_file_target->get_selected();
	region_file_selected_target = item > 0 ? StringName(region_file_target->get_item_metadata(item)) : StringName();
	region_file_exporting = p_export;
	region_file_terrain = terrain->get_instance_id();
	const bool heightmap = region_file_selected_target == StringName();
	region_file_dialog->set_file_mode(p_export ? EditorFileDialog::FILE_MODE_SAVE_FILE : EditorFileDialog::FILE_MODE_OPEN_FILE);
	region_file_dialog->clear_filters();
	region_file_dialog->add_filter(heightmap ? "*.r16,*.raw" : "*.r8,*.raw", heightmap ? TTR("16-bit Gizmo Heights") : TTR("8-bit Gizmo Weights"));
	if (p_export) {
		region_file_dialog->set_current_file(heightmap ? String("Gizmo.r16") : vformat("Gizmo_%s.r8", region_file_selected_target));
	}
	region_file_dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_region_gizmo_file_selected(const String &p_path) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->get_instance_id() != region_file_terrain) {
		return;
	}
	const bool heightmap = region_file_selected_target == StringName();
	const Kind kind = heightmap ? HEIGHTMAP : WEIGHTMAP;
	String message;
	Samples samples;
	if (region_file_exporting) {
		Error result = make_gizmo_export(sculpt_height_clipboard, region_file_selected_target, samples);
		if (result == OK) {
			result = save(p_path, kind, 100.0, false, samples, message);
		}
		region_file_status->set_text(result == OK ? vformat(TTR("Exported %s."), p_path.get_file()) : (message.is_empty() ? TTR("The gizmo has no data for this file target.") : message));
		return;
	}

	const Vector2i size = heightmap ? Vector2i(region_file_width->get_value(), region_file_depth->get_value()) : Vector2i(sculpt_height_clipboard.get("size", Vector2i()));
	const Error result = load(p_path, kind, 100.0, false, samples, message, size);
	if (result != OK || (!heightmap && samples.size != size)) {
		region_file_status->set_text(message.is_empty() ? TTR("The raw file does not match the gizmo dimensions.") : message);
		return;
	}
	if (heightmap) {
		const real_t pitch = real_t(terrain->get_cell_size()) / terrain->get_height_segments_per_cell();
		const Vector2 box_size = Vector2(samples.size) * pitch;
		const bool has_box = _has_region_gizmo(terrain);
		const Vector3 scale = has_box ? _region_gizmo_scale() : Vector3(1, 1, 1);
		const real_t height = has_box ? sculpt_gizmo_height * scale.y : real_t(6);
		const Vector2 physical_size = has_box ? (sculpt_gizmo_size * Vector2(scale.x, scale.z)).abs() : box_size;
		if (!has_box) {
			const Vector2 center = Vector2(terrain->get_cell_count()) * (terrain->get_cell_size() * 0.5);
			Vector3 point;
			Vector3 normal;
			const real_t ground = terrain->sample_foliage_surface(center, point, normal) ? point.y : 0.0;
			sculpt_gizmo_center = Vector3(center.x, ground - 3.0, center.y);
			region_paste_rotation->set_value_no_signal(0.0);
		}
		Dictionary clip;
		clip["version"] = 1;
		clip["size"] = samples.size;
		clip["step"] = pitch;
		clip["extent"] = box_size - Vector2(pitch, pitch);
		clip["gizmo_source_size"] = box_size;
		clip["gizmo_source_center"] = Vector2(sculpt_gizmo_center.x, sculpt_gizmo_center.z);
		clip["gizmo_source_rotation"] = Math::deg_to_rad(real_t(region_paste_rotation->get_value()));
		clip["gizmo_source_bottom"] = 0.0;
		clip["gizmo_source_origin_y"] = sculpt_gizmo_center.y;
		clip["gizmo_source_height"] = height;
		clip["gizmo_source_scale"] = Vector3(physical_size.x / box_size.x, 1.0, physical_size.y / box_size.y);
		clip["gizmo_heightmap_samples"] = samples.values;
		float *heights = samples.values.ptrw();
		real_t minimum = height;
		real_t maximum = 0.0;
		for (int i = 0; i < samples.values.size(); ++i) {
			const real_t normalized = (heights[i] * 128.0 + 32768.0) / GIZMO_HEIGHT_TICKS;
			heights[i] = normalized * height;
			minimum = MIN(minimum, real_t(heights[i]));
			maximum = MAX(maximum, real_t(heights[i]));
		}
		clip["heights"] = samples.values;
		clip["gizmo_data_bottom"] = minimum;
		clip["gizmo_source_relief"] = maximum - minimum;
		sculpt_height_clipboard = clip;
		sculpt_gizmo_terrain = terrain->get_instance_id();
		sculpt_gizmo_size = box_size;
		sculpt_gizmo_height = height;
		region_gizmo_scale[0]->set_value_no_signal(physical_size.x / box_size.x);
		region_gizmo_scale[1]->set_value_no_signal(1.0);
		region_gizmo_scale[2]->set_value_no_signal(physical_size.y / box_size.y);
		region_file_width->set_value_no_signal(samples.size.x);
		region_file_depth->set_value_no_signal(samples.size.y);
		_cancel_sculpt_region();
		_refresh_sculpt_controls();
		update_overlays();
	} else {
		PackedByteArray pixels;
		if (pixels.resize(samples.values.size()) != OK) {
			region_file_status->set_text(TTR("The RAW weightmap could not be loaded into the gizmo."));
			return;
		}
		uint8_t *data = pixels.ptrw();
		const float *weights = samples.values.ptr();
		for (int i = 0; i < pixels.size(); ++i) {
			data[i] = uint8_t(Math::round(weights[i] * 255.0f));
		}
		Dictionary layers = sculpt_height_clipboard.get("gizmo_layer_pixels", Dictionary());
		layers[region_file_selected_target] = pixels;
		sculpt_height_clipboard["gizmo_layer_pixels"] = layers;
	}
	region_file_status->set_text(vformat(TTR("Imported %s into the gizmo."), p_path.get_file()));
	_refresh_region_gizmo_files();
	update_overlays();
}

#endif
