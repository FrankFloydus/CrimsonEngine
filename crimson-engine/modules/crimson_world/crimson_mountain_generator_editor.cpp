#include "crimson_mountain_generator_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_authoring_option_picker.h"
#include "crimson_authoring_window.h"
#include "crimson_authoring_preview_camera.h"
#include "crimson_mountain_generator.h"
#include "core/io/resource_loader.h"

#include "core/io/dir_access.h"
#include "core/io/resource_saver.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/undo_redo.h"
#include "editor/editor_interface.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/inspector/editor_resource_picker.h"
#include "editor/settings/editor_settings.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/color_picker.h"
#include "scene/gui/label.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/tab_container.h"
#include "scene/main/timer.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/3d/snow_projection.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"
#include "scene/scene_string_names.h"

namespace {

class MountainMaterialPicker : public EditorResourcePicker {
public:
	void set_create_options(Object *p_menu_node) override {
		EditorResourcePicker::set_create_options(p_menu_node);
		PopupMenu *menu = Object::cast_to<PopupMenu>(p_menu_node);
		for (int index = menu->get_item_count() - 1; index >= 0; --index) {
			const String type = menu->get_item_text(index);
			if (type == "StandardMaterial3D" || type == "ORMMaterial3D") {
				menu->remove_item(index);
			}
		}
	}
};

void add_field(VBoxContainer *p_fields, const String &p_caption, Control *p_control) {
	HBoxContainer *row = memnew(HBoxContainer);
	p_fields->add_child(row);
	Label *label = memnew(Label(p_caption));
	label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(label);
	p_control->set_custom_minimum_size(Size2(115, 0) * EDSCALE);
	row->add_child(p_control);
}

void add_group(VBoxContainer *p_fields, const String &p_title) {
	Label *heading = memnew(Label(p_title));
	heading->set_theme_type_variation("HeaderSmall");
	p_fields->add_child(heading);
}

SpinBox *make_spin_box(const StringName &p_name, double p_min, double p_max, double p_step, double p_default) {
	SpinBox *spin = memnew(SpinBox);
	spin->set_name(p_name);
	spin->set_min(p_min);
	spin->set_max(p_max);
	spin->set_step(p_step);
	spin->set_value_no_signal(p_default);
	return spin;
}

Ref<LegacySpecularMaterial3D> copy_material(const Ref<LegacySpecularMaterial3D> &p_source) {
	Ref<LegacySpecularMaterial3D> copy = p_source->duplicate();
	const Ref<SnowProjection> projection = p_source->get_snow_projection();
	if (projection.is_valid()) {
		copy->set_snow_projection(projection->duplicate());
	}
	// Generated mountains use a single Legacy material with native snow projection.
	copy->set_mountain_snow_overlay_enabled(false);
	copy->set_mountain_snow_amount(0);
	copy->set_next_pass(Ref<Material>());
	return copy;
}

Ref<LegacySpecularMaterial3D> make_legacy_material(const Ref<Resource> &p_source) {
	Ref<LegacySpecularMaterial3D> source = p_source;
	if (source.is_valid()) {
		return copy_material(source);
	}

	const Ref<BaseMaterial3D> base = p_source;
	if (base.is_null()) {
		return Ref<LegacySpecularMaterial3D>();
	}

	Ref<LegacySpecularMaterial3D> converted;
	converted.instantiate();
	converted->set_name(base->get_name().is_empty() ? base->get_path().get_file().get_basename() : base->get_name());
	converted->set_albedo_color(base->get_albedo());
	converted->set_albedo_texture(base->get_texture(BaseMaterial3D::TEXTURE_ALBEDO));
	converted->set_normal_enabled(base->get_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING));
	converted->set_normal_texture(base->get_texture(BaseMaterial3D::TEXTURE_NORMAL));
	converted->set_normal_scale(base->get_normal_scale());
	converted->set_uv1_scale(base->get_uv1_scale());
	converted->set_uv1_offset(base->get_uv1_offset());
	converted->set_uv1_triplanar(base->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR));
	converted->set_uv1_triplanar_sharpness(base->get_uv1_triplanar_blend_sharpness());
	converted->set_mountain_enabled(true);
	converted->set_mountain_rock_roughness(base->get_roughness());
	converted->set_mountain_snow_amount(0);
	converted->set_specular_enabled(base->get_specular_mode() != BaseMaterial3D::SPECULAR_DISABLED);
	converted->set_specular_strength(base->get_specular() * 2.0f);
	// Legacy mountain roughness reads the green channel, matching the ORM layout.
	if (Object::cast_to<ORMMaterial3D>(base.ptr())) {
		converted->set_mountain_rock_roughness_texture(base->get_texture(BaseMaterial3D::TEXTURE_ORM));
	} else if (base->get_roughness_texture_channel() == BaseMaterial3D::TEXTURE_CHANNEL_GREEN) {
		converted->set_mountain_rock_roughness_texture(base->get_texture(BaseMaterial3D::TEXTURE_ROUGHNESS));
	}
	return converted;
}

} // namespace

void CrimsonMountainGeneratorEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			add_tool_menu_item(TTRC("Mountain Generator"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_show_window));
		} break;
		case NOTIFICATION_EXIT_TREE: {
			remove_tool_menu_item(TTRC("Mountain Generator"));
			if (window) {
				memdelete(window);
				window = nullptr;
			}
			if (history) {
				memdelete(history);
				history = nullptr;
			}
		} break;
	}
}

void CrimsonMountainGeneratorEditorPlugin::_add_parameter(VBoxContainer *p_container, const StringName &p_key, const StringName &p_name, const String &p_caption, double p_min, double p_max, double p_step, double p_default) {
	SpinBox *input = make_spin_box(p_name, p_min, p_max, p_step, p_default);
	add_field(p_container, p_caption, input);
	input->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_shape_input_changed).bind(p_caption).unbind(1));
	parameters.push_back({ p_key, input, p_default });
}

void CrimsonMountainGeneratorEditorPlugin::_build_window() {
	history = memnew(UndoRedo);
	history->set_max_steps(100);

	window = memnew(Window);
	window->set_name("CrimsonMountainGenerator");
	window->set_title(TTRC("Mountain Generator"));
	window->set_min_size(Size2i(Size2(670, 425) * EDSCALE));
	window->set_transient(true);
	window->hide();
	window->connect(SNAME("close_requested"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_store_preview_background));
	window->connect(SNAME("close_requested"), callable_mp(window, &Window::hide));
	EditorInterface::get_singleton()->get_base_control()->add_child(window);

	MarginContainer *margin = memnew(MarginContainer);
	window->add_child(margin);
	margin->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT, Control::PRESET_MODE_MINSIZE, 14 * EDSCALE);
	VBoxContainer *layout = memnew(VBoxContainer);
	layout->add_theme_constant_override(SNAME("separation"), 10 * EDSCALE);
	margin->add_child(layout);

	HBoxContainer *main = memnew(HBoxContainer);
	main->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	main->add_theme_constant_override(SNAME("separation"), 14 * EDSCALE);
	layout->add_child(main);
	TabContainer *settings_tabs = memnew(TabContainer);
	settings_tabs->set_name("MountainSettingsTabs");
	settings_tabs->set_custom_minimum_size(Size2(320, 0) * EDSCALE);
	main->add_child(settings_tabs);
	ScrollContainer *scroller = memnew(ScrollContainer);
	scroller->set_name("MountainShapeTab");
	scroller->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	settings_tabs->add_child(scroller);
	settings_tabs->set_tab_title(0, TTRC("Shape"));
	VBoxContainer *fields = memnew(VBoxContainer);
	fields->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	fields->add_theme_constant_override(SNAME("separation"), 6 * EDSCALE);
	scroller->add_child(fields);

	presets = CrimsonMountainGenerator::get_presets();
	preset = memnew(CrimsonAuthoringOptionPicker);
	preset->set_name("MountainPreset");
	for (const Variant &id : presets.keys()) {
		const Dictionary values = presets[id];
		preset->add_item(values.get("label", id));
		preset->set_item_metadata(preset->get_item_count() - 1, id);
	}
	add_field(fields, TTRC("Preset"), preset);
	preset->connect(SNAME("item_selected"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_apply_preset).unbind(1));

	seed = make_spin_box("MountainSeed", 1.0, 2147483647.0, 1.0, 1.0);
	add_field(fields, TTRC("Seed"), seed);
	seed->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_shape_input_changed).bind(String(TTRC("Seed"))).unbind(1));
	Button *reroll = memnew(Button(TTRC("Reroll Seed")));
	reroll->set_name("MountainRerollSeed");
	reroll->connect(SceneStringName(pressed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_reroll_seed));
	fields->add_child(reroll);

	add_group(fields, TTRC("Dimensions"));
	const String names[] = { TTRC("Width (X)"), TTRC("Height (Y)"), TTRC("Depth (Z)") };
	const StringName field_names[] = { SNAME("MountainWidth"), SNAME("MountainHeight"), SNAME("MountainDepth") };
	for (int axis = 0; axis < 3; ++axis) {
		dimensions[axis] = make_spin_box(field_names[axis], 1.0, 100000.0, 1.0, 200.0);
		dimensions[axis]->set_suffix(TTRC("m"));
		add_field(fields, names[axis], dimensions[axis]);
		dimensions[axis]->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_shape_input_changed).bind(names[axis]).unbind(1));
	}
	_add_parameter(fields, SNAME("resolution"), SNAME("MountainResolution"), TTRC("Resolution"), 16, 384, 1, 128);

	add_group(fields, TTRC("Shape"));
	_add_parameter(fields, SNAME("ruggedness"), SNAME("MountainRuggedness"), TTRC("Ruggedness"), 0, 1, 0.01, 0.5);
	_add_parameter(fields, SNAME("sharpness"), SNAME("MountainSharpness"), TTRC("Peak Sharpness"), 0, 1, 0.01, 0.5);
	_add_parameter(fields, SNAME("ridges"), SNAME("MountainRidges"), TTRC("Ridges"), 0, 1, 0.01, 0.5);
	_add_parameter(fields, SNAME("detail_scale"), SNAME("MountainDetailScale"), TTRC("Detail Scale"), 0.5, 3, 0.01, 1);
	_add_parameter(fields, SNAME("peak_count"), SNAME("MountainPeakCount"), TTRC("Peak Count"), 1, 9, 1, 1);
	_add_parameter(fields, SNAME("spread"), SNAME("MountainSpread"), TTRC("Peak Spread"), 0.45, 1.5, 0.01, 1);
	_add_parameter(fields, SNAME("lean"), SNAME("MountainLean"), TTRC("Peak Lean"), -1, 1, 0.01, 0);
	_add_parameter(fields, SNAME("base_level"), SNAME("MountainBaseLevel"), TTRC("Base Level"), 0, 1, 0.01, 0);
	_add_parameter(fields, SNAME("terraces"), SNAME("MountainTerraces"), TTRC("Terraces"), 0, 1, 0.01, 0);
	_add_parameter(fields, SNAME("rock_softness"), SNAME("MountainRockSoftness"), TTRC("Rock Softness"), 0, 1, 0.01, 0);
	_add_parameter(fields, SNAME("cliff_faces"), SNAME("MountainCliffFaces"), TTRC("Cliff Faces"), 0, 1, 0.01, 0);
	_add_parameter(fields, SNAME("rock_ledges"), SNAME("MountainRockLedges"), TTRC("Rock Ledges"), 0, 1, 0.01, 0);

	add_group(fields, TTRC("Erosion"));
	_add_parameter(fields, SNAME("erosion"), SNAME("MountainErosion"), TTRC("Strength"), 0, 1, 0.01, 0.5);
	_add_parameter(fields, SNAME("erosion_scale"), SNAME("MountainErosionScale"), TTRC("Scale"), 0.5, 3, 0.01, 1);
	_add_parameter(fields, SNAME("erosion_duration"), SNAME("MountainErosionDuration"), TTRC("Duration"), 0, 1, 0.01, 0.5);
	_add_parameter(fields, SNAME("deposition"), SNAME("MountainDeposition"), TTRC("Deposition"), 0, 1, 0.01, 0.5);
	_add_parameter(fields, SNAME("deposit_angle"), SNAME("MountainDepositAngle"), TTRC("Deposit Angle"), 5, 50, 0.1, 25);

	VBoxContainer *surface_settings = memnew(VBoxContainer);
	settings_tabs->add_child(surface_settings);
	settings_tabs->set_tab_title(1, TTRC("Base Material"));

	material_picker = memnew(MountainMaterialPicker);
	material_picker->set_name("MountainMaterial");
	material_picker->set_base_type("LegacySpecularMaterial3D,StandardMaterial3D,ORMMaterial3D");
	material_picker->set_tooltip_text(TTRC("Assign a Legacy material, or copy the base color, normal and UV settings from a Standard or ORM material. Mountains are saved with Legacy materials."));
	material_picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_select_material));
	add_field(surface_settings, TTRC("Material"), material_picker);

	base_color_picker = memnew(EditorResourcePicker);
	base_color_picker->set_name("MountainBaseColorTexture");
	base_color_picker->set_base_type("Texture2D");
	base_color_picker->set_tooltip_text(TTRC("Assign a Texture2D to replace the base color map on the current working material."));
	base_color_picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_select_base_color));
	add_field(surface_settings, TTRC("Base Color Texture"), base_color_picker);

	material_inspector = memnew(EditorInspector);
	material_inspector->set_name("MountainBaseInspector");
	material_inspector->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	material_inspector->set_use_doc_hints(true);
	material_inspector->set_use_folding(true);
	material_inspector->set_local_undo_redo(history);
	surface_settings->add_child(material_inspector);
	settings_tabs->set_current_tab(0);

	VBoxContainer *preview_column = memnew(VBoxContainer);
	preview_column->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	main->add_child(preview_column);
	HBoxContainer *preview_controls = memnew(HBoxContainer);
	preview_column->add_child(preview_controls);
	preview_controls->add_child(memnew(Label(TTRC("Background"))));
	ColorPickerButton *background = memnew(ColorPickerButton);
	background->set_name("MountainPreviewBackground");
	background->set_custom_minimum_size(Size2(48, 0) * EDSCALE);
	background->set_edit_alpha(false);
	const Color background_color = EditorSettings::get_singleton()->get_project_metadata(
			"crimson_authoring", "mountain_preview_background", Color(0, 0, 0, 1));
	background->set_pick_color(background_color);
	background->connect(SNAME("color_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_preview_background));
	background->connect(SNAME("popup_closed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_store_preview_background));
	preview_controls->add_child(background);

	preview_panel = memnew(CrimsonAuthoringPreviewCamera);
	preview_panel->set_name("MountainLivePreview");
	preview_panel->set_stretch(true);
	preview_panel->set_custom_minimum_size(Size2(300, 230) * EDSCALE);
	preview_panel->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	preview_panel->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	preview_column->add_child(preview_panel);
	SubViewport *preview = memnew(SubViewport);
	preview->set_name("MountainPreviewViewport");
	Ref<World3D> world;
	world.instantiate();
	preview->set_world_3d(world);
	preview->set_disable_input(true);
	preview->set_msaa_3d(Viewport::MSAA_4X);
	preview_panel->add_child(preview);

	camera = memnew(Camera3D);
	preview->add_child(camera);
	camera->set_current(true);
	preview_panel->set_preview_camera(camera);
	Ref<Environment> environment;
	environment.instantiate();
	environment->set_background(Environment::BG_COLOR);
	environment->set_bg_color(background_color);
	environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	environment->set_ambient_light_color(Color(0.78, 0.86, 1.0));
	environment->set_ambient_light_energy(0.46);
	camera->set_environment(environment);

	DirectionalLight3D *key = memnew(DirectionalLight3D);
	key->set_rotation_degrees(Vector3(-39, -28, 0));
	key->set_color(Color(1.0, 0.94, 0.84));
	preview->add_child(key);
	DirectionalLight3D *fill = memnew(DirectionalLight3D);
	fill->set_rotation_degrees(Vector3(-28, 147, 0));
	fill->set_color(Color(0.69, 0.83, 1.0));
	fill->set_param(Light3D::PARAM_ENERGY, 0.35);
	preview->add_child(fill);

	preview_mountain = memnew(MeshInstance3D);
	preview_mountain->set_name("MountainPreview");
	preview->add_child(preview_mountain);
	_load_default_material();
	_set_surface_material(copy_material(default_material));

	HBoxContainer *actions = memnew(HBoxContainer);
	layout->add_child(actions);
	undo_button = memnew(Button(TTRC("Undo")));
	undo_button->set_name("MountainUndo");
	undo_button->set_shortcut(ED_GET_SHORTCUT("ui_undo"));
	undo_button->connect(SceneStringName(pressed), callable_mp(history, &UndoRedo::undo));
	actions->add_child(undo_button);
	redo_button = memnew(Button(TTRC("Redo")));
	redo_button->set_name("MountainRedo");
	redo_button->set_shortcut(ED_GET_SHORTCUT("ui_redo"));
	redo_button->connect(SceneStringName(pressed), callable_mp(history, &UndoRedo::redo));
	actions->add_child(redo_button);
	history->connect(SNAME("version_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_update_history_controls));
	_update_history_controls();
	status = memnew(Label);
	status->set_name("MountainStatus");
	status->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	actions->add_child(status);
	save_button = memnew(Button(TTRC("Save Mountain...")));
	save_button->set_name("MountainSave");
	save_button->set_disabled(true);
	save_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_choose_save_path));
	actions->add_child(save_button);

	preview_timer = memnew(Timer);
	preview_timer->set_one_shot(true);
	preview_timer->set_wait_time(0.20);
	preview_timer->connect(SNAME("timeout"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_refresh_preview));
	window->add_child(preview_timer);

	save_dialog = memnew(EditorFileDialog);
	save_dialog->set_name("MountainSaveDialog");
	save_dialog->set_title(TTRC("Save Mountain"));
	save_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	save_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
	save_dialog->add_filter("*.tscn", TTRC("Mountain Scene"));
	save_dialog->add_filter("*.res", TTRC("Mountain Mesh Geometry"));
	save_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_save_mountain));
	window->add_child(save_dialog);

	_apply_preset();
}

void CrimsonMountainGeneratorEditorPlugin::_show_window() {
	if (!window) {
		_build_window();
	}
	show_crimson_authoring_window(window, Size2i(Size2(1000, 625) * EDSCALE));
	if (generated.is_null()) {
		_refresh_preview();
	}
}

void CrimsonMountainGeneratorEditorPlugin::_apply_preset() {
	Dictionary next = _settings();
	const Dictionary values = presets.get(preset->get_selected_metadata(), Dictionary());
	next["size"] = values.get("size", Vector3(200.0, 120.0, 200.0));
	for (const ParameterField &field : parameters) {
		next[field.key] = values.get(field.key, field.default_value);
	}
	_record_shape_options(next, TTR("Change Mountain Preset"));
}

void CrimsonMountainGeneratorEditorPlugin::_shape_input_changed(const String &p_label) {
	_record_shape_options(_settings(), vformat(TTR("Change Mountain %s"), p_label), true);
}

void CrimsonMountainGeneratorEditorPlugin::_record_shape_options(const Dictionary &p_options, const String &p_action_name, bool p_merge) {
	if (shape_options.is_empty()) {
		_set_shape_options(p_options);
		return;
	}
	history->create_action(p_action_name, p_merge ? UndoRedo::MERGE_ENDS : UndoRedo::MERGE_DISABLE);
	history->add_do_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_shape_options).bind(p_options));
	history->add_undo_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_shape_options).bind(shape_options));
	history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_set_shape_options(const Dictionary &p_options) {
	for (int index = 0; index < preset->get_item_count(); ++index) {
		if (preset->get_item_metadata(index) == p_options["preset"]) {
			preset->select(index);
			break;
		}
	}
	const Vector3 size = p_options["size"];
	for (int axis = 0; axis < 3; ++axis) {
		dimensions[axis]->set_value_no_signal(size[axis]);
	}
	seed->set_value_no_signal(p_options["seed"]);
	for (const ParameterField &field : parameters) {
		field.input->set_value_no_signal(p_options[field.key]);
	}
	shape_options = _settings();
	_settings_changed();
}

void CrimsonMountainGeneratorEditorPlugin::_update_history_controls() {
	undo_button->set_disabled(!history->has_undo());
	redo_button->set_disabled(!history->has_redo());
}

void CrimsonMountainGeneratorEditorPlugin::_settings_changed() {
	save_button->set_disabled(true);
	preview_timer->start();
}

Dictionary CrimsonMountainGeneratorEditorPlugin::_settings() const {
	Dictionary options;
	options["preset"] = preset->get_selected_metadata();
	options["seed"] = int64_t(seed->get_value());
	options["size"] = Vector3(dimensions[0]->get_value(), dimensions[1]->get_value(), dimensions[2]->get_value());
	for (const ParameterField &field : parameters) {
		if (field.key == SNAME("resolution") || field.key == SNAME("peak_count")) {
			options[field.key] = int(field.input->get_value());
		} else {
			options[field.key] = field.input->get_value();
		}
	}
	return options;
}

void CrimsonMountainGeneratorEditorPlugin::_refresh_preview() {
	preview_timer->stop();
	generated_options = _settings();
	generated = CrimsonMountainGenerator::generate(generated_options);
	preview_mountain->set_mesh(generated);
	save_button->set_disabled(generated.is_null());
	if (generated.is_null()) {
		status->set_text(TTRC("The mountain could not be generated."));
		return;
	}

	const AABB bounds = generated->get_aabb();
	const Vector3 focus = bounds.get_center();
	const real_t radius = MAX(bounds.size.length() * 0.5, 0.05);
	camera->set_perspective(42.0, radius * 0.02, radius * 10.0);
	preview_panel->frame(focus, radius, Vector3(0.68, 0.59, 1.0).normalized(), 3.15);

	int64_t vertices = 0;
	int64_t triangles = 0;
	for (int surface = 0; surface < generated->get_surface_count(); ++surface) {
		const int surface_vertices = generated->surface_get_array_len(surface);
		const int indices = generated->surface_get_array_index_len(surface);
		vertices += surface_vertices;
		if (generated->surface_get_primitive_type(surface) == Mesh::PRIMITIVE_TRIANGLES) {
			triangles += (indices > 0 ? indices : surface_vertices) / 3;
		}
	}
	status->set_text(vformat(TTRC("%d vertices, %d triangles"), vertices, triangles));
}

void CrimsonMountainGeneratorEditorPlugin::_load_default_material() {
	const String path = "res://world/materials/mountains/jointed-bedrock-and-packed-snow.tres";
	if (ResourceLoader::exists(path, "LegacySpecularMaterial3D")) {
		default_material = ResourceLoader::load(path, "LegacySpecularMaterial3D");
	}
	if (default_material.is_null()) {
		default_material.instantiate();
		default_material->set_name(TTRC("Jointed Bedrock"));
		default_material->set_albedo_color(Color(0.44, 0.41, 0.36));
		default_material->set_uv1_triplanar(true);
		default_material->set_uv1_scale(Vector3(1, 1, 1) / 10.4);
	}
}

void CrimsonMountainGeneratorEditorPlugin::_select_material(const Ref<Resource> &p_resource) {
	const Ref<LegacySpecularMaterial3D> next = p_resource.is_valid() ? make_legacy_material(p_resource) : copy_material(default_material);
	if (next.is_null()) {
		material_picker->set_edited_resource(surface_material);
		status->set_text(TTRC("Choose a Legacy, Standard, or ORM material for the mountain."));
		return;
	}
	history->create_action(TTR("Change Mountain Base Material"));
	history->add_do_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_surface_material).bind(next));
	history->add_undo_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_surface_material).bind(surface_material));
	history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_set_surface_material(const Ref<LegacySpecularMaterial3D> &p_material) {
	const Callable refresh = callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_refresh_base_color_picker);
	if (surface_material.is_valid()) {
		surface_material->disconnect_changed(refresh);
	}
	surface_material = p_material;
	surface_material->connect_changed(refresh);
	material_picker->set_edited_resource(surface_material);
	material_inspector->edit(surface_material.ptr());
	preview_mountain->set_material_override(surface_material);
	_refresh_base_color_picker();
}

void CrimsonMountainGeneratorEditorPlugin::_select_base_color(const Ref<Resource> &p_resource) {
	const Ref<Texture2D> texture = p_resource;
	if (p_resource.is_valid() && texture.is_null()) {
		_refresh_base_color_picker();
		return;
	}
	const Ref<Texture2D> previous = surface_material->get_albedo_texture();
	if (texture == previous) {
		return;
	}
	const Callable refresh = callable_mp(material_inspector, &EditorInspector::update_property).bind("albedo_texture");
	history->create_action(TTR("Change Mountain Base Color Texture"));
	history->add_do_property(surface_material.ptr(), "albedo_texture", texture);
	history->add_undo_property(surface_material.ptr(), "albedo_texture", previous);
	history->add_do_method(refresh);
	history->add_undo_method(refresh);
	history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_refresh_base_color_picker() {
	const Ref<Texture2D> texture = surface_material->get_albedo_texture();
	if (base_color_picker->get_edited_resource() != texture) {
		base_color_picker->set_edited_resource(texture);
	}
}

void CrimsonMountainGeneratorEditorPlugin::_set_preview_background(const Color &p_color) {
	camera->get_environment()->set_bg_color(Color(p_color, 1.0));
}

void CrimsonMountainGeneratorEditorPlugin::_store_preview_background() {
	EditorSettings::get_singleton()->set_project_metadata(
			"crimson_authoring", "mountain_preview_background", camera->get_environment()->get_bg_color());
}

void CrimsonMountainGeneratorEditorPlugin::_reroll_seed() {
	Dictionary next = _settings();
	next["seed"] = int64_t(1 + Math::rand() % 2147483647);
	_record_shape_options(next, TTR("Reroll Mountain Seed"));
}

void CrimsonMountainGeneratorEditorPlugin::_choose_save_path() {
	const String destination = "res://world";
	if (DirAccess::exists(destination)) {
		save_dialog->set_current_dir(destination);
	}
	const String id = generated_options["preset"];
	save_dialog->set_current_file(vformat("mountain-%s-%s.tscn", id.to_snake_case().replace("_", "-"), itos(int64_t(seed->get_value()))));
	save_dialog->popup_file_dialog();
}

void CrimsonMountainGeneratorEditorPlugin::_save_mountain(const String &p_path) {
	ERR_FAIL_COND(generated.is_null());
	const String extension = p_path.get_extension().to_lower();
	const String asset_name = p_path.get_file().get_basename();
	Ref<ArrayMesh> export_mesh = generated->duplicate();
	export_mesh->set_name(asset_name);
	export_mesh->set_meta(SNAME("mountain_generation_settings"), generated_options.duplicate(true));
	const Ref<LegacySpecularMaterial3D> base = copy_material(surface_material);
	export_mesh->surface_set_material(0, base);

	Error result = ERR_FILE_UNRECOGNIZED;
	if (extension == "res") {
		result = ResourceSaver::save(export_mesh, p_path, ResourceSaver::FLAG_COMPRESS);
	} else if (extension == "tscn") {
		MeshInstance3D *authored = memnew(MeshInstance3D);
		authored->set_name("Mountain");
		authored->set_mesh(export_mesh);
		authored->set_material_override(base);
		Ref<PackedScene> packed;
		packed.instantiate();
		result = packed->pack(authored);
		memdelete(authored);
		if (result == OK) {
			result = ResourceSaver::save(packed, p_path);
		}
	}
	if (result != OK) {
		status->set_text(vformat(TTRC("Could not save %s: %s"), p_path.get_file(), error_names[result]));
		return;
	}
	EditorFileSystem::get_singleton()->update_file(p_path);
	status->set_text(vformat(TTRC("Saved %s"), p_path.get_file()));
}

#endif // TOOLS_ENABLED
