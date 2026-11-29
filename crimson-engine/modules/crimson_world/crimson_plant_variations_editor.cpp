#include "crimson_plant_variations_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_authoring_option_picker.h"
#include "crimson_authoring_window.h"
#include "crimson_authoring_preview_camera.h"
#include "crimson_plant_variation_library.h"

#include "core/io/dir_access.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "editor/editor_interface.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_file_dialog.h"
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
#include "scene/gui/scroll_container.h"
#include "scene/gui/spin_box.h"
#include "scene/main/timer.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/scene_string_names.h"

namespace {

void add_field_row(VBoxContainer *p_parent, const String &p_caption, Control *p_field) {
	HBoxContainer *row = memnew(HBoxContainer);
	p_parent->add_child(row);
	Label *caption = memnew(Label(p_caption));
	caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(caption);
	p_field->set_custom_minimum_size(Size2(125, 0) * EDSCALE);
	row->add_child(p_field);
}

SpinBox *create_number_field(const StringName &p_name, double p_min, double p_max, double p_step, double p_default, const String &p_suffix = String()) {
	SpinBox *field = memnew(SpinBox);
	field->set_name(p_name);
	field->set_min(p_min);
	field->set_max(p_max);
	field->set_step(p_step);
	field->set_value_no_signal(p_default);
	field->set_suffix(p_suffix);
	return field;
}

void include_mesh_bounds(Node *p_node, AABB &r_bounds, bool &r_found) {
	const MeshInstance3D *instance = Object::cast_to<MeshInstance3D>(p_node);
	if (instance && instance->get_mesh().is_valid()) {
		const AABB bounds = instance->get_global_transform().xform(instance->get_aabb());
		r_bounds = r_found ? r_bounds.merge(bounds) : bounds;
		r_found = true;
	}
	for (int i = 0; i < p_node->get_child_count(); ++i) {
		include_mesh_bounds(p_node->get_child(i), r_bounds, r_found);
	}
}

} // namespace

void CrimsonPlantVariationsEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			add_tool_menu_item(TTRC("Plant Variations"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_show_window));
		} break;
		case NOTIFICATION_EXIT_TREE: {
			remove_tool_menu_item(TTRC("Plant Variations"));
			if (window) {
				memdelete(window);
				window = nullptr;
			}
		} break;
	}
}

void CrimsonPlantVariationsEditorPlugin::_build_window() {
	window = memnew(Window);
	window->set_name("CrimsonPlantVariations");
	window->set_title(TTRC("Plant Variations"));
	window->set_min_size(Size2i(Size2(620, 420) * EDSCALE));
	window->set_transient(true);
	window->hide();
	window->connect(SNAME("close_requested"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_close_window));
	EditorInterface::get_singleton()->get_base_control()->add_child(window);

	MarginContainer *margins = memnew(MarginContainer);
	window->add_child(margins);
	margins->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT, Control::PRESET_MODE_MINSIZE, 14 * EDSCALE);
	VBoxContainer *layout = memnew(VBoxContainer);
	layout->add_theme_constant_override(SNAME("separation"), 10 * EDSCALE);
	margins->add_child(layout);

	HBoxContainer *main = memnew(HBoxContainer);
	main->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	main->add_theme_constant_override(SNAME("separation"), 14 * EDSCALE);
	layout->add_child(main);

	ScrollContainer *scroll = memnew(ScrollContainer);
	scroll->set_custom_minimum_size(Size2(230, 0) * EDSCALE);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	main->add_child(scroll);
	VBoxContainer *fields = memnew(VBoxContainer);
	fields->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	fields->add_theme_constant_override(SNAME("separation"), 6 * EDSCALE);
	scroll->add_child(fields);

	category = memnew(OptionButton);
	category->set_name("PlantCategory");
	category->add_item(TTRC("Plants"));
	category->set_item_metadata(0, SNAME("plants"));
	category->add_item(TTRC("Trees"));
	category->set_item_metadata(1, SNAME("trees"));
	add_field_row(fields, TTRC("Category"), category);
	category->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_categories_changed).unbind(1));

	preset = memnew(CrimsonAuthoringOptionPicker);
	preset->set_name("PlantPreset");
	add_field_row(fields, TTRC("Family"), preset);
	preset->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_presets_changed).unbind(1));

	form = memnew(CrimsonAuthoringOptionPicker);
	form->set_name("PlantForm");
	add_field_row(fields, TTRC("Form"), form);
	form->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	appearance = memnew(OptionButton);
	appearance->set_name("PlantAppearance");
	appearance->add_item(TTRC("Normal"));
	appearance->set_item_metadata(0, SNAME("normal"));
	appearance->add_item(TTRC("Snowy"));
	appearance->set_item_metadata(1, SNAME("snowy"));
	add_field_row(fields, TTRC("Appearance"), appearance);
	appearance->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	season = memnew(OptionButton);
	season->set_name("PlantSeason");
	season->add_item(TTRC("Summer"));
	season->set_item_metadata(0, SNAME("summer"));
	season->add_item(TTRC("Autumn"));
	season->set_item_metadata(1, SNAME("autumn"));
	season->add_item(TTRC("Winter"));
	season->set_item_metadata(2, SNAME("winter"));
	add_field_row(fields, TTRC("Season"), season);
	season->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	seed = create_number_field("PlantSeed", 1.0, 2147483647.0, 1.0, 613.0);
	add_field_row(fields, TTRC("Seed"), seed);
	seed->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	card_percentage = create_number_field("PlantCardPercentage", 1.0, 100.0, 1.0, 45.0, "%");
	card_percentage->set_tooltip_text(TTRC("Percentage of the source foliage cards to retain."));
	add_field_row(fields, TTRC("Card Budget"), card_percentage);
	card_percentage->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	height = create_number_field("PlantHeight", 0.25, 3.0, 0.01, 1.0, "x");
	add_field_row(fields, TTRC("Height"), height);
	height->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	spread = create_number_field("PlantSpread", 0.3, 3.0, 0.01, 1.0, "x");
	add_field_row(fields, TTRC("Spread"), spread);
	spread->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	Button *reroll = memnew(Button(TTRC("Reroll Seed")));
	reroll->set_name("PlantRerollSeed");
	reroll->connect(SceneStringName(pressed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_reroll_seed));
	fields->add_child(reroll);

	preview_panel = memnew(CrimsonAuthoringPreviewCamera);
	preview_panel->set_name("PlantLivePreview");
	preview_panel->set_stretch(true);
	preview_panel->set_custom_minimum_size(Size2(330, 200) * EDSCALE);
	preview_panel->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	preview_panel->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	main->add_child(preview_panel);
	preview = memnew(SubViewport);
	preview->set_name("PlantPreviewViewport");
	Ref<World3D> world;
	world.instantiate();
	preview->set_world_3d(world);
	preview->set_disable_input(true);
	preview->set_msaa_3d(Viewport::MSAA_4X);
	preview_panel->add_child(preview);

	camera = memnew(Camera3D);
	preview->add_child(camera);
	camera->set_current(true);
	Ref<Environment> environment;
	environment.instantiate();
	environment->set_background(Environment::BG_COLOR);
	const Color background = EditorSettings::get_singleton()->get_project_metadata("crimson_authoring", "plant_preview_background", Color());
	environment->set_bg_color(Color(background.r, background.g, background.b));
	environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	environment->set_ambient_light_color(Color(0.77, 0.84, 1.0));
	environment->set_ambient_light_energy(0.45);
	camera->set_environment(environment);
	preview_panel->set_preview_camera(camera);

	preview_background = memnew(ColorPickerButton);
	preview_background->set_name("PlantPreviewBackground");
	preview_background->set_edit_alpha(false);
	preview_background->set_pick_color(environment->get_bg_color());
	preview_background->connect(SNAME("color_changed"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_set_preview_background));
	preview_background->connect(SNAME("popup_closed"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_store_preview_background));
	add_field_row(fields, TTRC("Preview Background"), preview_background);

	DirectionalLight3D *key = memnew(DirectionalLight3D);
	key->set_rotation_degrees(Vector3(-38, -39, 0));
	key->set_color(Color(1.0, 0.94, 0.85));
	preview->add_child(key);
	DirectionalLight3D *fill = memnew(DirectionalLight3D);
	fill->set_rotation_degrees(Vector3(-24, 141, 0));
	fill->set_color(Color(0.64, 0.78, 1.0));
	fill->set_param(Light3D::PARAM_ENERGY, 0.58);
	preview->add_child(fill);

	HBoxContainer *actions = memnew(HBoxContainer);
	layout->add_child(actions);
	status = memnew(Label);
	status->set_name("PlantStatus");
	status->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	actions->add_child(status);
	save_button = memnew(Button(TTRC("Save Plant...")));
	save_button->set_name("PlantSave");
	save_button->set_disabled(true);
	save_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_choose_save_path));
	actions->add_child(save_button);

	preview_timer = memnew(Timer);
	preview_timer->set_one_shot(true);
	preview_timer->set_wait_time(0.15);
	preview_timer->connect(SNAME("timeout"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_refresh_preview));
	window->add_child(preview_timer);

	save_dialog = memnew(EditorFileDialog);
	save_dialog->set_name("PlantSaveDialog");
	save_dialog->set_title(TTRC("Save Plant Variation"));
	save_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	save_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
	save_dialog->add_filter("*.tscn", TTRC("Plant Scene"));
	save_dialog->add_filter("*.tres", TTRC("Crimson Foliage Type"));
	save_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_save_plant));
	window->add_child(save_dialog);

	catalogue = CrimsonPlantVariationLibrary::catalogue();
	_categories_changed();
}

void CrimsonPlantVariationsEditorPlugin::_show_window() {
	if (!window) {
		_build_window();
	}
	show_crimson_authoring_window(window, Size2i(Size2(870, 550) * EDSCALE));
	_refresh_preview();
}

void CrimsonPlantVariationsEditorPlugin::_close_window() {
	_store_preview_background();
	window->hide();
}

void CrimsonPlantVariationsEditorPlugin::_set_preview_background(const Color &p_color) {
	camera->get_environment()->set_bg_color(Color(p_color.r, p_color.g, p_color.b));
}

void CrimsonPlantVariationsEditorPlugin::_store_preview_background() {
	EditorSettings *settings = EditorSettings::get_singleton();
	const Color color = camera->get_environment()->get_bg_color();
	if (Color(settings->get_project_metadata("crimson_authoring", "plant_preview_background", Color())) != color) {
		settings->set_project_metadata("crimson_authoring", "plant_preview_background", color);
	}
}

void CrimsonPlantVariationsEditorPlugin::_categories_changed() {
	const StringName selected_category = category->get_selected_metadata();
	preset->clear();
	for (const Variant &value : catalogue) {
		const Dictionary row = value;
		if (StringName(row.get("category", StringName())) != selected_category) {
			continue;
		}
		preset->add_item(row.get("label", row["preset"]));
		preset->set_item_metadata(preset->get_item_count() - 1, row);
	}
	_presets_changed();
}

void CrimsonPlantVariationsEditorPlugin::_presets_changed() {
	const Dictionary row = preset->get_selected_metadata();
	form->clear();
	form->add_item(TTRC("Any Form"));
	form->set_item_metadata(0, StringName());
	const Array forms = row.get("forms", Array());
	for (const Variant &value : forms) {
		const Dictionary choice = value;
		form->add_item(choice.get("label", choice["id"]));
		form->set_item_metadata(form->get_item_count() - 1, choice["id"]);
	}
	form->set_disabled(forms.is_empty());
	_settings_changed();
}

void CrimsonPlantVariationsEditorPlugin::_settings_changed() {
	save_button->set_disabled(true);
	preview_timer->start();
}

Dictionary CrimsonPlantVariationsEditorPlugin::_settings() const {
	const Dictionary row = preset->get_selected_metadata();
	Dictionary options;
	options["preset"] = row.get("preset", StringName());
	options["form"] = form->get_selected_metadata();
	options["appearance"] = appearance->get_selected_metadata();
	options["season"] = season->get_selected_metadata();
	options["seed"] = int64_t(seed->get_value());
	options["card_fraction"] = card_percentage->get_value() * 0.01;
	options["height_scale"] = height->get_value();
	options["spread"] = spread->get_value();
	return options;
}

void CrimsonPlantVariationsEditorPlugin::_refresh_preview() {
	preview_timer->stop();
	String error;
	Dictionary stats;
	Node3D *plant = CrimsonPlantVariationLibrary::generate(_settings(), stats, error);
	if (preview_plant) {
		memdelete(preview_plant);
		preview_plant = nullptr;
	}
	if (!plant) {
		status->set_text(error.is_empty() ? TTRC("The plant could not be generated.") : error);
		save_button->set_disabled(true);
		return;
	}
	preview_plant = plant;
	preview->add_child(preview_plant);

	AABB bounds;
	bool has_bounds = false;
	include_mesh_bounds(preview_plant, bounds, has_bounds);
	const Vector3 focus = bounds.get_center();
	const real_t radius = MAX(bounds.size.length() * 0.5, 0.05);
	camera->set_perspective(39.0, radius * 0.035, radius * 14.0);
	preview_panel->frame(focus, radius, Vector3(0.59, 0.31, 1.0), 3.5);

	status->set_text(has_bounds
					? vformat(TTRC("Triangles: %d / %d. Foliage: %d / %d."), stats["output_triangles"], stats["source_triangles"],
							stats["output_foliage_triangles"], stats["source_foliage_triangles"])
					: TTRC("The generated plant has no preview mesh."));
	save_button->set_disabled(!has_bounds);
}

void CrimsonPlantVariationsEditorPlugin::_reroll_seed() {
	seed->set_value(double(1 + Math::rand() % 2147483647));
}

void CrimsonPlantVariationsEditorPlugin::_choose_save_path() {
	const String default_directory = "res://vegetation/crimson";
	if (DirAccess::exists(default_directory)) {
		save_dialog->set_current_dir(default_directory);
	}
	const String preset_name = _settings()["preset"];
	save_dialog->set_current_file(vformat("%s-%s.tscn", preset_name.replace("_", "-"), itos(int64_t(seed->get_value()))));
	save_dialog->popup_file_dialog();
}

void CrimsonPlantVariationsEditorPlugin::_save_plant(const String &p_path) {
	ERR_FAIL_NULL(preview_plant);
	const Error result = CrimsonPlantVariationLibrary::save(preview_plant, p_path);
	if (result != OK) {
		status->set_text(vformat(TTRC("Could not save %s: %s"), p_path.get_file(), error_names[result]));
		return;
	}
	EditorFileSystem::get_singleton()->update_file(p_path);
	status->set_text(vformat(TTRC("Saved %s"), p_path.get_file()));
}

#endif // TOOLS_ENABLED
