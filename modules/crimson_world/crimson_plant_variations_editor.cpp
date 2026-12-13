#include "crimson_plant_variations_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_authoring_option_picker.h"
#include "crimson_authoring_window.h"
#include "crimson_authoring_preview_camera.h"
#include "crimson_plant_variation_library.h"

#include "core/io/dir_access.h"
#include "core/io/resource_loader.h"
#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/gui/editor_toaster.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/scene/3d/node_3d_editor_gizmos.h"
#include "editor/settings/editor_settings.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/color_picker.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/slider.h"
#include "scene/gui/split_container.h"
#include "scene/main/timer.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/image_texture.h"
#include "scene/scene_string_names.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_server.h"

namespace {

void include_mesh_bounds(Node *p_node, AABB &r_bounds, bool &r_found);
PlantFormation *plant_in_edited_scene(ObjectID p_id);

class PlantLibraryPreview : public SubViewport {
	GDCLASS(PlantLibraryPreview, SubViewport);

	struct Request {
		ObjectID button;
		String scene;
	};

	Vector<Request> requests;
	HashMap<String, Ref<Texture2D>> thumbnails;
	Request current;
	Camera3D *camera = nullptr;
	Node3D *plant = nullptr;

	void _finish_preview() {
		const Ref<Image> image = get_texture()->get_image();
		if (image.is_valid() && !image->is_empty()) {
			if (thumbnails.size() >= 128) {
				thumbnails.clear();
			}
			const Ref<Texture2D> thumbnail = ImageTexture::create_from_image(image);
			thumbnails.insert(current.scene, thumbnail);
			if (Button *button = ObjectDB::get_instance<Button>(current.button)) {
				button->set_button_icon(thumbnail);
			}
		}
		current = {};
		memdelete(plant);
		plant = nullptr;
	}

	void _draw_preview() {
		// This signal also fires for a forced render, so keep all scene work in the next process tick.
		callable_mp(this, &PlantLibraryPreview::_finish_preview).call_deferred();
	}

protected:
	void _notification(int p_what) {
		if (p_what == NOTIFICATION_READY) {
			set_process(false);
			return;
		}
		if (p_what != NOTIFICATION_PROCESS || plant) {
			return;
		}
		if (current.scene.is_empty()) {
			while (!requests.is_empty() && !ObjectDB::get_instance<Button>(requests[0].button)) {
				requests.remove_at(0);
			}
			if (requests.is_empty()) {
				set_process(false);
				return;
			}
			current = requests[0];
			requests.remove_at(0);
			if (const Ref<Texture2D> *cached = thumbnails.getptr(current.scene)) {
				if (Button *button = ObjectDB::get_instance<Button>(current.button)) {
					button->set_button_icon(*cached);
				}
				current = {};
				return;
			}
			if (ResourceLoader::load_threaded_request(current.scene, "PackedScene") != OK) {
				current = {};
			}
			return;
		}
		if (ResourceLoader::load_threaded_get_status(current.scene) == ResourceLoader::THREAD_LOAD_IN_PROGRESS) {
			return;
		}
		const Ref<PackedScene> scene = ResourceLoader::load_threaded_get(current.scene);
		if (scene.is_valid() && ObjectDB::get_instance<Button>(current.button)) {
			Node *instance = scene->instantiate();
			plant = Object::cast_to<Node3D>(instance);
			if (plant) {
				add_child(plant);
				AABB bounds;
				bool found = false;
				include_mesh_bounds(plant, bounds, found);
				if (found) {
					const real_t span = MAX(bounds.size.length(), real_t(0.05));
					const Vector3 center = bounds.get_center();
					camera->set_position(center + Vector3(0.68, 0.34, 1).normalized() * span * 1.8);
					camera->look_at(center);
					camera->set_orthogonal(span * 1.1, 0.01, span * 4.0);
					RenderingServer::get_singleton()->connect(SNAME("frame_post_draw"), callable_mp(this, &PlantLibraryPreview::_draw_preview), CONNECT_ONE_SHOT);
					set_update_mode(UPDATE_ONCE);
					return;
				}
				memdelete(plant);
				plant = nullptr;
			} else if (instance) {
				memdelete(instance);
			}
		}
		current = {};
	}

public:
	void request(Button *p_button, const String &p_scene) {
		if (p_scene.is_empty() || !DisplayServer::get_singleton()->window_can_draw()) {
			return;
		}
		if (const Ref<Texture2D> *cached = thumbnails.getptr(p_scene)) {
			p_button->set_button_icon(*cached);
			return;
		}
		requests.push_back({ p_button->get_instance_id(), p_scene });
		set_process(true);
	}

	// A pending request is completed by the loader even if the editor is shutting down.
	~PlantLibraryPreview() {
		if (!current.scene.is_empty() && !plant) {
			ResourceLoader::load_threaded_get(current.scene);
		}
	}

	PlantLibraryPreview() {
		set_name("PlantLibraryPreview");
		set_size(Size2i(128, 128));
		set_update_mode(UPDATE_DISABLED);
		set_transparent_background(true);
		set_world_3d(Ref<World3D>(memnew(World3D)));
		camera = memnew(Camera3D);
		add_child(camera);
		camera->make_current();
		Ref<Environment> environment;
		environment.instantiate();
		environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
		environment->set_ambient_light_color(Color(0.85, 0.9, 1.0));
		environment->set_ambient_light_energy(0.65);
		camera->set_environment(environment);
		DirectionalLight3D *key = memnew(DirectionalLight3D);
		key->set_rotation_degrees(Vector3(-38, -32, 0));
		key->set_param(Light3D::PARAM_ENERGY, 1.1);
		add_child(key);
	}
};

class PlantLibraryCards : public VBoxContainer {
	static constexpr int CARDS_PER_PAGE = 6;
	ObjectID formation_id;
	PlantLibraryPreview *preview = nullptr;
	StringName property;
	Array entries;
	String filter;
	int page = 0;
	GridContainer *grid = nullptr;
	Button *previous = nullptr;
	Button *next = nullptr;
	Label *page_label = nullptr;

	void _choose(const String &p_value) {
		PlantFormation *formation = plant_in_edited_scene(formation_id);
		if (!formation || String(formation->get(property)) == p_value) {
			_rebuild();
			return;
		}
		EditorUndoRedoManager *history = EditorUndoRedoManager::get_singleton();
		history->create_action(property == SNAME("family") ? TTR("Choose Plant Family") : TTR("Choose Plant Form"), UndoRedo::MERGE_DISABLE, formation);
		history->add_do_property(formation, property, p_value);
		history->add_undo_property(formation, property, formation->get(property));
		if (property == SNAME("form")) {
			history->add_do_method(formation, SNAME("notify_property_list_changed"));
			history->add_undo_method(formation, SNAME("notify_property_list_changed"));
		}
		history->commit_action();
	}

	void _rebuild() {
		while (grid->get_child_count()) {
			Node *child = grid->get_child(0);
			grid->remove_child(child);
			child->queue_free();
		}
		const Object *formation = ObjectDB::get_instance(formation_id);
		if (!formation) {
			return;
		}
		const String selected = formation->get(property);
		Array matching;
		for (const Variant &variant : entries) {
			const Dictionary entry = variant;
			const String label = entry["label"];
			if (filter.is_empty() || label.findn(filter) >= 0 || String(entry["id"]).findn(filter) >= 0) {
				matching.push_back(entry);
			}
		}
		const int last = MAX(0, (matching.size() - 1) / CARDS_PER_PAGE);
		if (page < 0) {
			page = 0;
			for (int i = 0; i < matching.size(); ++i) {
				if (String(Dictionary(matching[i])["id"]) == selected) {
					page = i / CARDS_PER_PAGE;
					break;
				}
			}
		}
		page = MIN(page, last);
		for (int i = page * CARDS_PER_PAGE; i < MIN(matching.size(), (page + 1) * CARDS_PER_PAGE); ++i) {
			const Dictionary entry = matching[i];
			const String id = entry["id"];
			const String label = entry["label"];
			Button *card = memnew(Button(label));
			card->set_name("PlantCard_" + id.validate_node_name());
			card->set_tooltip_text(label);
			card->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
			card->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
			card->set_icon_alignment(HORIZONTAL_ALIGNMENT_CENTER);
			card->set_vertical_icon_alignment(VERTICAL_ALIGNMENT_TOP);
			card->add_theme_constant_override(SNAME("icon_max_width"), 76 * EDSCALE);
			card->set_custom_minimum_size(Size2(70, 112) * EDSCALE);
			card->set_h_size_flags(SIZE_EXPAND_FILL);
			card->set_toggle_mode(true);
			card->set_pressed_no_signal(id == selected);
			card->connect(SceneStringName(pressed), callable_mp(this, &PlantLibraryCards::_choose).bind(id));
			grid->add_child(card);
			preview->request(card, entry.get("preview_scene", String()));
		}
		previous->set_disabled(page == 0);
		next->set_disabled(page == last);
		page_label->set_text(matching.is_empty() ? TTR("No plants found") : vformat("%d / %d", page + 1, last + 1));
		page_label->get_parent()->set("visible", matching.is_empty() || last > 0);
	}

	void _search(const String &p_text) {
		filter = p_text.strip_edges();
		page = 0;
		_rebuild();
	}

	void _page(int p_direction) {
		page += p_direction;
		_rebuild();
	}

public:
	PlantLibraryCards(PlantFormation *p_formation, const StringName &p_property, PlantLibraryPreview *p_preview) {
		formation_id = p_formation->get_instance_id();
		property = p_property;
		preview = p_preview;
		const bool families = property == SNAME("family");
		set_name(families ? "PlantFamilyCards" : "PlantFormCards");
		const String family = p_formation->get(SNAME("family"));
		for (const Variant &variant : CrimsonPlantVariationLibrary::catalogue()) {
			const Dictionary row = variant;
			if (families) {
				Dictionary card = row.duplicate();
				card["id"] = row["preset"];
				entries.push_back(card);
			} else if (String(row["preset"]) == family) {
				const Array forms = row["forms"];
				if (!forms.is_empty()) {
					Dictionary any;
					any["id"] = "";
					any["label"] = TTR("Any Form");
					any["preview_scene"] = row["preview_scene"];
					entries.push_back(any);
					entries.append_array(forms);
				}
				break;
			}
		}
		if (entries.is_empty() && !families) {
			return;
		}
		add_child(memnew(Label(families ? TTR("Plant Family") : TTR("Plant Form"))));
		if (families && entries.size() > CARDS_PER_PAGE) {
			LineEdit *search = memnew(LineEdit);
			search->set_name("PlantSearch");
			search->set_placeholder(TTR("Search plants"));
			search->connect(SceneStringName(text_changed), callable_mp(this, &PlantLibraryCards::_search));
			add_child(search);
		}
		grid = memnew(GridContainer);
		grid->set_columns(2);
		add_child(grid);
		HBoxContainer *navigation = memnew(HBoxContainer);
		add_child(navigation);
		previous = memnew(Button(TTR("Previous")));
		previous->connect(SceneStringName(pressed), callable_mp(this, &PlantLibraryCards::_page).bind(-1));
		navigation->add_child(previous);
		page_label = memnew(Label);
		page_label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
		page_label->set_h_size_flags(SIZE_EXPAND_FILL);
		navigation->add_child(page_label);
		next = memnew(Button(TTR("Next")));
		next->connect(SceneStringName(pressed), callable_mp(this, &PlantLibraryCards::_page).bind(1));
		navigation->add_child(next);
		page = -1;
		_rebuild();
	}
};

class PlantFormationInspector : public EditorInspectorPlugin {
	Callable reroll_seed;
	Callable save_formation;
	PlantLibraryPreview *preview;

public:
	bool can_handle(Object *p_object) override {
		return Object::cast_to<PlantFormation>(p_object) != nullptr;
	}

	void parse_begin(Object *p_object) override {
		const ObjectID formation = p_object->get_instance_id();
		HBoxContainer *actions = memnew(HBoxContainer);
		Button *reroll = memnew(Button(TTRC("Reroll Seed")));
		reroll->set_name("PlantFormationRerollSeed");
		reroll->set_tooltip_text(TTRC("Change the procedural variation with a new seed."));
		reroll->connect(SceneStringName(pressed), reroll_seed.bind(formation));
		actions->add_child(reroll);

		Button *save = memnew(Button(TTRC("Save Plant Scene...")));
		save->set_name("PlantFormationSave");
		save->set_tooltip_text(TTRC("Save an editable copy of this plant at the scene origin."));
		save->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		save->connect(SceneStringName(pressed), save_formation.bind(formation));
		actions->add_child(save);
		add_custom_control(actions);
	}

	bool parse_property(Object *p_object, Variant::Type p_type, const String &p_path, PropertyHint p_hint,
			const String &p_hint_text, BitField<PropertyUsageFlags> p_usage, bool p_wide) override {
		if (p_path != "family" && p_path != "form") {
			return false;
		}
		add_property_editor(p_path, memnew(PlantLibraryCards(Object::cast_to<PlantFormation>(p_object), p_path, preview)));
		return true;
	}

	PlantFormationInspector(const Callable &p_reroll_seed, const Callable &p_save_formation, PlantLibraryPreview *p_preview) :
			reroll_seed(p_reroll_seed), save_formation(p_save_formation), preview(p_preview) {}
};

class PlantFormationGizmo : public EditorNode3DGizmoPlugin {
	void _add_mesh_selection(EditorNode3DGizmo *p_gizmo, const Node3D *p_node, const Transform3D &p_parent_transform) const {
		const Transform3D local = p_parent_transform * p_node->get_transform();
		const MeshInstance3D *instance = Object::cast_to<MeshInstance3D>(p_node);
		if (instance && instance->get_mesh().is_valid()) {
			if (local == Transform3D()) {
				// Share the mesh's existing triangle tree instead of duplicating the generated geometry.
				const Ref<TriangleMesh> triangles = instance->get_mesh()->generate_triangle_mesh();
				if (triangles.is_valid()) {
					p_gizmo->add_collision_triangles(triangles);
				}
			} else {
				// Transformed library meshes keep their own exact gizmo for ray hits.
				// Their bounds also make this authored node available to box selection.
				const AABB bounds = instance->get_aabb();
				Vector<Vector3> edges;
				edges.resize(24);
				Vector3 *points = edges.ptrw();
				for (int edge = 0; edge < 12; ++edge) {
					Vector3 from;
					Vector3 to;
					bounds.get_edge(edge, from, to);
					points[edge * 2] = local.xform(from);
					points[edge * 2 + 1] = local.xform(to);
				}
				p_gizmo->add_collision_segments(edges);
			}
		}
		for (const Node *child : p_node->iterate_children()) {
			if (const Node3D *spatial = Object::cast_to<Node3D>(child)) {
				_add_mesh_selection(p_gizmo, spatial, local);
			}
		}
	}

protected:
	bool has_gizmo(Node3D *p_node) override {
		return Object::cast_to<PlantFormation>(p_node) != nullptr;
	}

public:
	String get_gizmo_name() const override { return "PlantFormation"; }
	bool can_be_hidden() const override { return false; }

	void redraw(EditorNode3DGizmo *p_gizmo) override {
		p_gizmo->clear();
		const PlantFormation *formation = Object::cast_to<PlantFormation>(p_gizmo->get_node_3d());
		if (const Node3D *generated = formation->get_generated_plant()) {
			_add_mesh_selection(p_gizmo, generated, Transform3D());
		}
	}
};

PlantFormation *plant_in_edited_scene(ObjectID p_id) {
	PlantFormation *formation = ObjectDB::get_instance<PlantFormation>(p_id);
	const Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
	if (!formation || !scene || !formation->is_inside_tree() || (scene != formation && !scene->is_ancestor_of(formation))) {
		return nullptr;
	}
	return formation;
}

void add_field_row(VBoxContainer *p_parent, const String &p_caption, Control *p_field) {
	HBoxContainer *row = memnew(HBoxContainer);
	p_parent->add_child(row);
	Label *caption = memnew(Label(p_caption));
	caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	caption->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	row->add_child(caption);
	p_field->set_custom_minimum_size(Size2(102, 0) * EDSCALE);
	p_field->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(p_field);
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
			PlantLibraryPreview *preview_renderer = memnew(PlantLibraryPreview);
			add_child(preview_renderer);
			formation_inspector = Ref<PlantFormationInspector>(memnew(PlantFormationInspector(
					callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_reroll_formation_seed),
					callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_choose_formation_save_path),
					preview_renderer)));
			add_inspector_plugin(formation_inspector);
			formation_gizmo = Ref<PlantFormationGizmo>(memnew(PlantFormationGizmo));
			add_node_3d_gizmo_plugin(formation_gizmo);
		} break;
		case NOTIFICATION_EXIT_TREE: {
			remove_tool_menu_item(TTRC("Plant Variations"));
			remove_inspector_plugin(formation_inspector);
			formation_inspector.unref();
			remove_node_3d_gizmo_plugin(formation_gizmo);
			formation_gizmo.unref();
			if (formation_save_dialog) {
				memdelete(formation_save_dialog);
				formation_save_dialog = nullptr;
			}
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

	HSplitContainer *main = memnew(HSplitContainer);
	main->set_name("PlantSidebarSplit");
	main->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	layout->add_child(main);

	ScrollContainer *scroll = memnew(ScrollContainer);
	scroll->set_custom_minimum_size(Size2(248, 0) * EDSCALE);
	scroll->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	scroll->set_stretch_ratio(0.46);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	main->add_child(scroll);
	VBoxContainer *fields = memnew(VBoxContainer);
	fields->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	fields->add_theme_constant_override(SNAME("separation"), 6 * EDSCALE);
	scroll->add_child(fields);
	VBoxContainer *source_fields = add_crimson_authoring_section(fields, SNAME("PlantSourceSection"), TTRC("Source"));

	category = memnew(OptionButton);
	category->set_name("PlantCategory");
	category->add_item(TTRC("Plants"));
	category->set_item_metadata(0, SNAME("plants"));
	category->add_item(TTRC("Trees"));
	category->set_item_metadata(1, SNAME("trees"));
	add_field_row(source_fields, TTRC("Category"), category);
	category->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_categories_changed).unbind(1));

	preset = memnew(CrimsonAuthoringOptionPicker);
	preset->set_name("PlantPreset");
	add_field_row(source_fields, TTRC("Family"), preset);
	preset->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_presets_changed).unbind(1));

	form = memnew(CrimsonAuthoringOptionPicker);
	form->set_name("PlantForm");
	add_field_row(source_fields, TTRC("Form"), form);
	form->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_form_changed).unbind(1));

	VBoxContainer *appearance_fields = add_crimson_authoring_section(fields, SNAME("PlantAppearanceSection"), TTRC("Appearance"));
	appearance = memnew(OptionButton);
	appearance->set_name("PlantAppearance");
	appearance->add_item(TTRC("Normal"));
	appearance->set_item_metadata(0, SNAME("normal"));
	appearance->add_item(TTRC("Snowy"));
	appearance->set_item_metadata(1, SNAME("snowy"));
	add_field_row(appearance_fields, TTRC("Appearance"), appearance);
	appearance->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	season = memnew(OptionButton);
	season->set_name("PlantSeason");
	season->add_item(TTRC("Summer"));
	season->set_item_metadata(0, SNAME("summer"));
	season->add_item(TTRC("Autumn"));
	season->set_item_metadata(1, SNAME("autumn"));
	season->add_item(TTRC("Winter"));
	season->set_item_metadata(2, SNAME("winter"));
	add_field_row(appearance_fields, TTRC("Season"), season);
	season->connect(SNAME("item_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	VBoxContainer *variation_fields = add_crimson_authoring_section(fields, SNAME("PlantVariationSection"), TTRC("Variation"));
	seed = add_crimson_authoring_slider(variation_fields, SNAME("PlantSeed"), TTRC("Seed"), 1.0, 2147483647.0, 1.0, 613.0);
	seed->set_exp_ratio(true);
	seed->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	Button *reroll = memnew(Button(TTRC("Reroll Seed")));
	reroll->set_name("PlantRerollSeed");
	reroll->connect(SceneStringName(pressed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_reroll_seed));
	variation_fields->add_child(reroll);

	card_percentage = add_crimson_authoring_slider(variation_fields, SNAME("PlantCardPercentage"), TTRC("Card Budget"), 1.0, 100.0, 1.0, 45.0, "%");
	card_percentage->set_tooltip_text(TTRC("Percentage of the source foliage cards to retain. Solid cacti and modeled grass tufts keep their complete structure at every budget."));
	card_percentage->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	const String scale_suffix = String::chr(0x00d7);
	height = add_crimson_authoring_slider(variation_fields, SNAME("PlantHeight"), TTRC("Height"), 0.25, 3.0, 0.01, 1.0, scale_suffix);
	height->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	spread = add_crimson_authoring_slider(variation_fields, SNAME("PlantSpread"), TTRC("Spread"), 0.3, 3.0, 0.01, 1.0, scale_suffix);
	spread->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));

	receive_weather = memnew(CheckBox(TTRC("Receive Weather")));
	receive_weather->set_name("PlantReceiveWeather");
	receive_weather->set_tooltip_text(TTRC("Apply Dynamic Sky snow, dust and wetness to this plant."));
	receive_weather->set_pressed(true);
	receive_weather->connect(SNAME("toggled"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));
	variation_fields->add_child(receive_weather);

	wind_enabled = memnew(CheckBox(TTRC("Bend in Wind")));
	wind_enabled->set_name("PlantWindEnabled");
	wind_enabled->set_tooltip_text(TTRC("Bend this plant in response to directional wind in the scene."));
	wind_enabled->set_pressed(true);
	wind_enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_settings_changed).unbind(1));
	variation_fields->add_child(wind_enabled);

	VBoxContainer *preview_column = memnew(VBoxContainer);
	preview_column->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	main->add_child(preview_column);
	HBoxContainer *preview_controls = memnew(HBoxContainer);
	preview_column->add_child(preview_controls);
	preview_controls->add_child(memnew(Label(TTRC("Background"))));

	preview_background = memnew(ColorPickerButton);
	preview_background->set_name("PlantPreviewBackground");
	preview_background->set_custom_minimum_size(Size2(48, 0) * EDSCALE);
	preview_background->set_edit_alpha(false);
	preview_background->connect(SNAME("color_changed"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_set_preview_background));
	preview_background->connect(SNAME("popup_closed"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_store_preview_background));
	preview_controls->add_child(preview_background);

	preview_panel = memnew(CrimsonAuthoringPreviewCamera);
	preview_panel->set_name("PlantLivePreview");
	preview_panel->set_stretch(true);
	preview_panel->set_custom_minimum_size(Size2(280, 200) * EDSCALE);
	preview_panel->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	preview_panel->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	preview_column->add_child(preview_panel);
	preview_panel->add_human_reference_toggle(preview_controls);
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

	preview_background->set_pick_color(environment->get_bg_color());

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
	save_dialog->add_filter("*.tres", TTRC("Foliage Type"));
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
	_form_changed();
}

void CrimsonPlantVariationsEditorPlugin::_form_changed() {
	const Dictionary row = preset->get_selected_metadata();
	const String family = row.get("preset", String());
	const String selected_form = form->get_selected_metadata();
	const bool has_snowy = !family.is_empty() && CrimsonPlantVariationLibrary::has_appearance(family, selected_form, "snowy");
	appearance->set_item_disabled(1, !has_snowy);
	if (!has_snowy && appearance->get_selected() == 1) {
		appearance->select(0);
	}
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
	options["receive_weather"] = receive_weather->is_pressed();
	options["wind_enabled"] = wind_enabled->is_pressed();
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
		preview_panel->set_asset_bounds(AABB());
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
	preview_panel->set_asset_bounds(bounds);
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
	const String model_directory = CrimsonPlantVariationLibrary::get_model_vegetation_root();
	const bool use_model_directory = DirAccess::exists(model_directory);
	const String legacy_directory = "res://vegetation/crimson";
	if (use_model_directory || DirAccess::exists(legacy_directory)) {
		save_dialog->set_current_dir(use_model_directory ? model_directory : legacy_directory);
	}
	const String preset_name = _settings()["preset"];
	const String seed_text = itos(int64_t(seed->get_value()));
	save_dialog->set_current_file(use_model_directory ? vformat("%s_%s.tscn", preset_name.replace("-", "_"), seed_text) : vformat("%s-%s.tscn", preset_name.replace("_", "-"), seed_text));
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

void CrimsonPlantVariationsEditorPlugin::_reroll_formation_seed(ObjectID p_formation) {
	PlantFormation *formation = plant_in_edited_scene(p_formation);
	if (!formation) {
		return;
	}
	const int64_t previous = formation->get_seed();
	const int64_t rolled = 1 + Math::rand() % 2147483647;
	const int64_t next = rolled == previous ? rolled % 2147483647 + 1 : rolled;
	EditorUndoRedoManager *history = get_undo_redo();
	history->create_action(TTR("Reroll Plant Seed"), UndoRedo::MERGE_DISABLE, formation);
	history->add_do_method(formation, SNAME("set_seed"), next);
	history->add_undo_method(formation, SNAME("set_seed"), previous);
	history->commit_action();
}

void CrimsonPlantVariationsEditorPlugin::_choose_formation_save_path(ObjectID p_formation) {
	const PlantFormation *formation = plant_in_edited_scene(p_formation);
	if (!formation) {
		return;
	}
	if (!formation_save_dialog) {
		formation_save_dialog = memnew(EditorFileDialog);
		formation_save_dialog->set_name("PlantFormationSaveDialog");
		formation_save_dialog->set_title(TTRC("Save Plant Scene"));
		formation_save_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
		formation_save_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
		formation_save_dialog->add_filter("*.tscn", TTRC("Plant Scene"));
		formation_save_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonPlantVariationsEditorPlugin::_save_formation_scene));
		EditorInterface::get_singleton()->get_base_control()->add_child(formation_save_dialog);
	}
	formation_to_save = p_formation;
	const Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
	const String scene_path = scene->get_scene_file_path();
	formation_save_dialog->set_current_dir(scene_path.is_empty() ? "res://" : scene_path.get_base_dir());
	String name = formation->get_name();
	if (name == formation->get_class()) {
		name = "Plant-" + itos(formation->get_seed());
	}
	formation_save_dialog->set_current_file(name.to_snake_case().replace("_", "-").validate_filename() + ".tscn");
	formation_save_dialog->popup_file_dialog();
}

void CrimsonPlantVariationsEditorPlugin::_save_formation_scene(const String &p_path) {
	EditorToaster *messages = EditorToaster::get_singleton();
	PlantFormation *formation = plant_in_edited_scene(formation_to_save);
	formation_to_save = ObjectID();
	if (!formation) {
		messages->popup_str(TTR("The plant is no longer in the current scene."), EditorToaster::SEVERITY_WARNING);
		return;
	}

	const String path = p_path.simplify_path();
	if (path.get_extension().to_lower() != "tscn") {
		messages->popup_str(TTR("Save the plant as a .tscn scene."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	const Ref<DirAccess> resources = DirAccess::create(DirAccess::ACCESS_RESOURCES);
	const bool case_sensitive = resources->is_case_sensitive(path.get_base_dir());
	for (const String &open_scene : EditorInterface::get_singleton()->get_open_scenes()) {
		const String open_path = open_scene.simplify_path();
		const bool same_path = case_sensitive ? path == open_path : path.nocasecmp_to(open_path) == 0;
		if (same_path) {
			messages->popup_str(TTR("Choose a different path. This scene is open in the editor."), EditorToaster::SEVERITY_WARNING);
			return;
		}
	}

	const Error result = formation->save_plant_scene(path);
	if (result != OK) {
		messages->popup_str(vformat(TTR("Could not save %s (%s)."), path.get_file(), error_names[result]), EditorToaster::SEVERITY_ERROR);
		return;
	}
	EditorFileSystem::get_singleton()->update_file(path);
	messages->popup_str(vformat(TTR("Saved plant scene %s."), path.get_file()));
}

#endif // TOOLS_ENABLED
