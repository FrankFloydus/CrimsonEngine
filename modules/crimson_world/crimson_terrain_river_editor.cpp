#include "crimson_terrain_river_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_river.h"
#include "crimson_terrain.h"

#include "core/config/project_settings.h"
#include "core/input/input_event.h"
#include "core/io/resource_uid.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "editor/editor_data.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/inspector/editor_resource_picker.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/gui/button.h"
#include "scene/gui/check_button.h"
#include "scene/gui/foldable_container.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/separator.h"
#include "scene/gui/spin_box.h"

namespace {

constexpr int MIN_RIVERS_FOR_SEARCH = 7;
constexpr real_t MIN_WIDTH = RiverPoint::MIN_SECTION_WIDTH;
constexpr real_t MIN_POINT_DISTANCE = 0.45;
constexpr real_t MIN_WATERFALL_DROP = 0.15;

const Color COURSE_COLOR(0.30f, 0.80f, 1.0f);
const Color FALL_COLOR(0.85f, 0.64f, 1.0f);
const Color OUTLINE_COLOR(0.04f, 0.08f, 0.12f, 0.88f);

Vector2 horizontal(const Vector3 &p_position) {
	return Vector2(p_position.x, p_position.z);
}

void collect_rivers(Node *p_node, Node *p_scene, Vector<ObjectID> &r_rivers) {
	// Instance roots owned by this scene are editable. Internal children of
	// packed instances must be edited in their own scene or enabled explicitly.
	Node *owner = p_node->get_owner();
	if (p_node != p_scene && owner != p_scene && (!owner || !p_scene->is_editable_instance(owner))) {
		return;
	}
	if (River *river = Object::cast_to<River>(p_node)) {
		r_rivers.push_back(river->get_instance_id());
		return;
	}
	for (int i = 0; i < p_node->get_child_count(); ++i) {
		collect_rivers(p_node->get_child(i), p_scene, r_rivers);
	}
}

Button *add_button(BoxContainer *p_row, const char *p_name, const String &p_text, const String &p_hint) {
	Button *button = memnew(Button);
	button->set_name(p_name);
	button->set_text(p_text);
	button->set_tooltip_text(p_hint);
	button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	p_row->add_child(button);
	return button;
}

SpinBox *add_meters(GridContainer *p_grid, const char *p_name, const String &p_label, double p_min, double p_max, double p_default, const String &p_suffix = "m") {
	Label *label = memnew(Label(p_label));
	p_grid->add_child(label);
	SpinBox *value = memnew(SpinBox);
	value->set_name(p_name);
	value->set_min(p_min);
	value->set_max(p_max);
	value->set_step(0.05);
	value->set_custom_arrow_step(0.1);
	value->set_value(p_default);
	value->set_suffix(p_suffix);
	value->set_accessibility_name(p_label);
	value->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	p_grid->add_child(value);
	return value;
}

bool point_fits(const PackedVector3Array &p_points, int p_index, const Vector3 &p_point, bool p_append = false) {
	return p_point.is_finite() &&
			(p_index == 0 || (p_point.distance_to(p_points[p_index - 1]) <= River::MAX_SEGMENT_LENGTH && horizontal(p_point - p_points[p_index - 1]).length() >= MIN_POINT_DISTANCE)) &&
			(p_append || p_index + 1 >= p_points.size() || (p_point.distance_to(p_points[p_index + 1]) <= River::MAX_SEGMENT_LENGTH && horizontal(p_point - p_points[p_index + 1]).length() >= MIN_POINT_DISTANCE));
}

bool project_world(Camera3D *p_camera, const Vector3 &p_world, Vector2 &r_screen) {
	if (p_camera->is_position_behind(p_world)) {
		return false;
	}
	r_screen = p_camera->unproject_position(p_world);
	return r_screen.is_finite();
}

RiverPoint *make_point(const Vector3 &p_position, real_t p_width) {
	RiverPoint *point = memnew(RiverPoint);
	point->set_name("RiverPoint");
	point->set_position(p_position);
	point->set_section_width(p_width);
	return point;
}

Node *get_impact_layout(const River &p_river) {
	return p_river.get_waterfall_effect_layout().is_empty() ? nullptr : p_river.get_node_or_null(p_river.get_waterfall_effect_layout());
}

int get_impact_segment(const River &p_river) {
	Node *layout = get_impact_layout(p_river);
	return layout ? int(layout->get_meta(SNAME("waterfall_segment"), -1)) : -1;
}

} // namespace

CrimsonTerrainRiverEditor::CrimsonTerrainRiverEditor() {
	set_name("TerrainRiverEditor");
	add_theme_constant_override(SNAME("separation"), 8 * EDSCALE);

	Label *title = memnew(Label(TTRC("River")));
	title->set_theme_type_variation(SNAME("HeaderSmall"));
	add_child(title);
	river_filter = memnew(LineEdit);
	river_filter->set_name("RiverSearch");
	river_filter->set_accessibility_name(TTRC("Search Rivers"));
	river_filter->set_placeholder(TTRC("Search rivers"));
	river_filter->set_clear_button_enabled(true);
	river_filter->connect(SNAME("text_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_filter_rivers));
	river_filter->hide();
	add_child(river_filter);
	river_picker = memnew(OptionButton);
	river_picker->set_name("RiverPicker");
	river_picker->set_accessibility_name(TTRC("River"));
	river_picker->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	river_picker->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	river_picker->set_fit_to_longest_item(false);
	river_picker->get_popup()->set_max_size(Vector2i(0, 300 * EDSCALE));
	add_child(river_picker);
	river_picker->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainRiverEditor::_select_picker));

	HBoxContainer *draw_actions = memnew(HBoxContainer);
	add_child(draw_actions);
	draw_button = add_button(draw_actions, "RiverDrawNew", TTRC("Draw New"), TTRC("Click the terrain to place water points in flow order."));
	extend_button = add_button(draw_actions, "RiverExtend", TTRC("Extend"), TTRC("Continue the selected river from its downstream end."));
	extend_button->set_toggle_mode(true);
	draw_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_draw_new));
	extend_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_extend_or_finish));

	status = memnew(Label);
	status->set_name("RiverStatus");
	status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	status->set_theme_type_variation(SNAME("SmallLabel"));
	add_child(status);
	run_scene_note = memnew(Label);
	run_scene_note->set_name("RiverRunSceneNote");
	run_scene_note->set_theme_type_variation(SNAME("SmallLabel"));
	run_scene_note->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	run_scene_note->hide();
	add_child(run_scene_note);

	GridContainer *river_values = memnew(GridContainer);
	river_values->set_columns(2);
	add_child(river_values);
	draw_offset = add_meters(river_values, "RiverDrawOffset", TTRC("Draw Offset"), -8.0, 20.0, 0.15);
	draw_offset->set_tooltip_text(TTRC("Height of new points relative to the clicked terrain."));
	flow_speed = add_meters(river_values, "RiverFlowSpeed", TTRC("Flow Speed"), 0.0, 10.0, 1.4, "m/s");
	flow_speed->set_allow_greater(true);
	flow_speed->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_change_flow));
	river_values->add_child(memnew(Label(TTRC("Water Profile"))));
	water_profile = memnew(EditorResourcePicker);
	water_profile->set_name("RiverWaterProfile");
	water_profile->set_base_type("WaterProfile");
	water_profile->set_accessibility_name(TTRC("Water Profile"));
	water_profile->set_tooltip_text(TTRC("A reusable preset for water color, reflections, refraction, and highlights. An empty slot uses the default appearance."));
	water_profile->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	water_profile->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_change_water_profile));
	water_profile->connect(SNAME("resource_selected"), callable_mp(this, &CrimsonTerrainRiverEditor::_show_water_profile));
	river_values->add_child(water_profile);

	profile_settings = memnew(FoldableContainer(TTRC("Profile Settings")));
	profile_settings->set_name("RiverProfileSettings");
	add_child(profile_settings);
	VBoxContainer *profile_fields = memnew(VBoxContainer);
	profile_settings->add_child(profile_fields);
	create_profile = memnew(Button(TTRC("Create Water Profile")));
	create_profile->set_name("RiverCreateWaterProfile");
	create_profile->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_create_water_profile));
	profile_fields->add_child(create_profile);
	profile_inspector = memnew(EditorInspector);
	profile_inspector->set_name("RiverProfileInspector");
	profile_inspector->set_use_folding(true);
	profile_inspector->set_hide_script(true);
	profile_inspector->set_hide_metadata(true);
	profile_inspector->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	profile_inspector->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	profile_inspector->set_use_wide_editors(false);
	profile_fields->add_child(profile_inspector);
	profile_settings->set_folded(true);

	add_child(memnew(HSeparator));
	edit_points_button = memnew(Button(TTRC("Edit Points")));
	edit_points_button->set_name("RiverEditPoints");
	edit_points_button->set_tooltip_text(TTRC("Make this river's control points selectable in the viewport and Scene tree."));
	edit_points_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_enable_point_nodes));
	edit_points_button->hide();
	add_child(edit_points_button);

	GridContainer *point_values = memnew(GridContainer);
	point_values->set_columns(2);
	add_child(point_values);
	point_width = add_meters(point_values, "RiverPointWidth", TTRC("Width"), MIN_WIDTH, 1000.0, 8.0);
	point_width->set_allow_greater(true);
	point_width->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_change_width));
	point_elevation = add_meters(point_values, "RiverPointElevation", TTRC("Elevation"), -10000.0, 10000.0, 0.0);
	point_elevation->set_allow_lesser(true);
	point_elevation->set_allow_greater(true);
	point_elevation->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_change_elevation));
	fall = memnew(CheckButton);
	fall->set_name("RiverWaterfall");
	fall->set_text(TTRC("Waterfall to Next Point"));
	fall->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainRiverEditor::_change_fall));
	add_child(fall);
	HBoxContainer *point_actions = memnew(HBoxContainer);
	add_child(point_actions);
	insert_button = add_button(point_actions, "RiverInsert", TTRC("Insert After"), TTRC("Insert a point in the selected reach. A waterfall reach stays intact."));
	remove_button = add_button(point_actions, "RiverRemove", TTRC("Remove Point"), TTRC("Remove this point. Waterfall endpoints stay intact."));
	insert_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_insert_point));
	remove_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_remove_point));
	add_child(memnew(HSeparator));

	Label *channel_label = memnew(Label(TTRC("Channel")));
	channel_label->set_theme_type_variation(SNAME("HeaderSmall"));
	add_child(channel_label);
	GridContainer *channel = memnew(GridContainer);
	channel->set_columns(2);
	add_child(channel);
	bed_depth = add_meters(channel, "RiverBedDepth", TTRC("Bed Depth"), 0.1, 30.0, 1.2);
	bank_width = add_meters(channel, "RiverBankWidth", TTRC("Bank Blend"), 0.0, 100.0, 2.0);
	bank_width->set_tooltip_text(TTRC("The distance beyond each river edge over which the cut fades into the terrain."));
	carve_button = memnew(Button(TTRC("Carve Channel")));
	carve_button->set_name("RiverCarveChannel");
	carve_button->set_tooltip_text(TTRC("Lower terrain beneath this river. Undo restores the previous heights."));
	add_child(carve_button);
	carve_button->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_carve_channel));

	_build_water_effect_tools();
	_refresh_controls();
}

void CrimsonTerrainRiverEditor::_build_water_effect_tools() {
	const bool has_waterfall = _has_water_effect(WaterEffect::WATERFALL);
	const bool has_rock_foam = _has_water_effect(WaterEffect::ROCK_FOAM);
	FoldableContainer *effects = memnew(FoldableContainer);
	effects->set_name("TerrainStandaloneWaterEffects");
	effects->set_title(TTRC("Standalone Effects"));
	effects->set_folded(true);
	effects->set_visible(has_waterfall || has_rock_foam);
	add_child(effects);
	VBoxContainer *controls = memnew(VBoxContainer);
	effects->add_child(controls);
	controls->connect(SNAME("visibility_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_on_water_effect_controls_visibility_changed).bind(controls));

	Button *waterfall = add_button(controls, "TerrainPlaceWaterfall", TTRC("Place Waterfall"), TTRC("Click the crest, then the lower end."));
	waterfall->set_visible(has_waterfall);
	waterfall->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_begin_water_effect).bind(int(WaterEffect::WATERFALL)));
	Button *rock_foam = add_button(controls, "TerrainPlaceRockFoam", TTRC("Place Rock Foam"), TTRC("Choose a rock at the waterline. A selected river supplies its surface height and downstream direction."));
	rock_foam->set_visible(has_rock_foam);
	rock_foam->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_begin_water_effect).bind(int(WaterEffect::ROCK_FOAM)));

	water_snap_surface = memnew(CheckButton);
	water_snap_surface->set_name("TerrainWaterSnapSurface");
	water_snap_surface->set_text(TTRC("Snap to Surface"));
	water_snap_surface->set_pressed(true);
	controls->add_child(water_snap_surface);

	GridContainer *height_controls = memnew(GridContainer);
	height_controls->set_columns(2);
	controls->add_child(height_controls);
	water_plane_height = add_meters(height_controls, "TerrainWaterPlaneHeight", TTRC("Plane Y"), -20000.0, 20000.0, 0.0);
	water_plane_height->set_step(0.01);
	water_plane_height->set_editable(false);
	water_snap_surface->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainRiverEditor::_on_water_snap_surface_toggled));
	water_surface_offset = add_meters(height_controls, "TerrainWaterSurfaceOffset", TTRC("Surface Offset"), -20000.0, 20000.0, 0.15);
	water_surface_offset->set_step(0.01);
	water_surface_offset->set_tooltip_text(TTRC("Height above the picked surface for the waterfall endpoints."));

	cancel_water_effect = add_button(controls, "TerrainCancelWaterPlacement", TTRC("Cancel Placement"), TTRC("Esc cancels placement too."));
	cancel_water_effect->set_disabled(true);
	cancel_water_effect->connect(SNAME("pressed"), callable_mp(this, &CrimsonTerrainRiverEditor::_finish_water_effect));
	water_effect_status = memnew(Label);
	water_effect_status->set_name("TerrainWaterPlacementStatus");
	water_effect_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	water_effect_status->hide();
	controls->add_child(water_effect_status);
}

void CrimsonTerrainRiverEditor::_notification(int p_what) {
	EditorUndoRedoManager *manager = EditorUndoRedoManager::get_singleton();
	EditorNode *editor = EditorNode::get_singleton();
	if (!manager || !editor) {
		return;
	}
	EditorSelection *selection = editor->get_editor_selection();
	if (p_what == NOTIFICATION_ENTER_TREE) {
		manager->connect(SNAME("history_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_on_history_changed), CONNECT_DEFERRED);
		selection->connect(SNAME("selection_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_on_editor_selection_changed));
		editor->connect(SNAME("scene_saved"), callable_mp(this, &CrimsonTerrainRiverEditor::_refresh_run_scene_note).unbind(1));
		ProjectSettings::get_singleton()->connect(SNAME("settings_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_refresh_run_scene_note));
	} else if (p_what == NOTIFICATION_EXIT_TREE) {
		manager->disconnect(SNAME("history_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_on_history_changed));
		selection->disconnect(SNAME("selection_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_on_editor_selection_changed));
		editor->disconnect(SNAME("scene_saved"), callable_mp(this, &CrimsonTerrainRiverEditor::_refresh_run_scene_note).unbind(1));
		ProjectSettings::get_singleton()->disconnect(SNAME("settings_changed"), callable_mp(this, &CrimsonTerrainRiverEditor::_refresh_run_scene_note));
	}
}

River *CrimsonTerrainRiverEditor::_river() const {
	River *river = ObjectDB::get_instance<River>(river_id);
	return river && river->is_inside_tree() ? river : nullptr;
}

Terrain *CrimsonTerrainRiverEditor::_terrain() const {
	return ObjectDB::get_instance<Terrain>(terrain_id);
}

Node *CrimsonTerrainRiverEditor::_scene() const {
	return ObjectDB::get_instance<Node>(scene_id);
}

void CrimsonTerrainRiverEditor::set_context(Terrain *p_terrain, Node *p_scene, bool p_active) {
	const ObjectID next_terrain = p_terrain ? p_terrain->get_instance_id() : ObjectID();
	const ObjectID next_scene = p_scene ? p_scene->get_instance_id() : ObjectID();
	const bool changed = next_terrain != terrain_id || next_scene != scene_id;
	if (changed || (active && !p_active)) {
		_finish_water_effect();
		_finish_drawing();
	}
	if (changed) {
		terrain_id = next_terrain;
		scene_id = next_scene;
		river_filter->set_text(String());
		_set_river(ObjectID());
	}
	const bool was_active = active;
	active = p_active;
	if (changed || active != was_active) {
		_refresh_rivers();
		_refresh_controls();
		_redraw();
	}
}

void CrimsonTerrainRiverEditor::_refresh_rivers() {
	river_ids.clear();
	Node *scene = _scene();
	if (Terrain *terrain = _terrain(); terrain && scene) {
		Node *scope = terrain == scene ? scene : terrain->get_parent();
		if (scope) {
			collect_rivers(scope, scene, river_ids);
		}
	}
	const bool draft_new = drawing && !_river();
	if (!draft_new && river_ids.find(river_id) < 0) {
		_set_river(river_ids.is_empty() ? ObjectID() : river_ids[0]);
	}
	const bool search_visible = river_ids.size() >= MIN_RIVERS_FOR_SEARCH && !drawing;
	river_filter->set_visible(search_visible);
	_filter_rivers(search_visible ? river_filter->get_text() : String());
	_refresh_run_scene_note();
}

void CrimsonTerrainRiverEditor::_filter_rivers(const String &p_filter) {
	Node *scene = _scene();
	const String filter = p_filter.strip_edges();
	visible_river_ids.clear();
	river_picker->clear();

	const bool draft_new = drawing && !_river();
	int selected_row = -1;
	String active_label;
	for (const ObjectID id : river_ids) {
		const River *river = ObjectDB::get_instance<River>(id);
		if (!river || !river->is_inside_tree()) {
			continue;
		}
		const String label = scene ? String(scene->get_path_to(river)) : String(river->get_name());
		const bool current = id == river_id;
		if (current) {
			active_label = label;
		}
		if (filter.is_empty() || label.findn(filter) >= 0) {
			if (current) {
				selected_row = visible_river_ids.size();
			}
			visible_river_ids.push_back(id);
			river_picker->add_item(label);
		}
	}

	if (draft_new || river_ids.is_empty()) {
		selected_row = river_picker->get_item_count();
		river_picker->add_item(draft_new ? TTRC("New River") : TTRC("No Rivers"));
	} else if (visible_river_ids.is_empty()) {
		river_picker->add_item(TTRC("No Matching Rivers"));
		river_picker->set_item_disabled(0, true);
	}
	river_picker->set_disabled(drawing || river_ids.is_empty());
	river_picker->select(selected_row);
	if (selected_row < 0) {
		river_picker->set_text(active_label.is_empty() ? TTRC("Select River") : active_label);
	}
	river_picker->set_tooltip_text(active_label);
}

void CrimsonTerrainRiverEditor::_refresh_run_scene_note() {
	const Node *scene = _scene();
	if (!scene || river_ids.is_empty()) {
		run_scene_note->hide();
		return;
	}
	const String scene_path = scene->get_scene_file_path();
	const String main_path = ResourceUID::ensure_path_nocheck(GLOBAL_GET("application/run/main_scene"));
	const bool visible = !scene_path.is_empty() && !main_path.is_empty() && main_path != scene_path;
	run_scene_note->set_visible(visible);
	if (visible) {
		run_scene_note->set_text(vformat(TTR("F5 runs %s. F6 runs this scene."), main_path.get_file()));
		run_scene_note->set_tooltip_text(run_scene_note->get_text());
	}
}

void CrimsonTerrainRiverEditor::_refresh_controls() {
	const River *river = _river();
	const bool editable = _can_edit_course();
	const bool use_point_nodes = editable && river->is_using_point_nodes();
	const RiverProfile profile = river ? _read_profile(*river) : RiverProfile();
	selected_point = profile.points.is_empty() ? -1 : CLAMP(selected_point, -1, profile.points.size() - 1);
	const bool has_point = selected_point >= 0;
	const bool next_point = has_point && selected_point + 1 < profile.points.size();
	const bool is_fall = next_point && profile.falls.has(selected_point);
	const bool down = next_point && profile.points[selected_point].y - profile.points[selected_point + 1].y > MIN_WATERFALL_DROP;

	draw_button->set_disabled(!_terrain() || !_scene() || drawing);
	extend_button->set_disabled(!drawing && (!editable || profile.points.size() >= River::MAX_CONTROL_POINTS));
	extend_button->set_pressed_no_signal(drawing);
	extend_button->set_text(drawing ? TTRC("Finish Drawing") : TTRC("Extend"));
	flow_speed->set_editable(editable && !drawing);
	water_profile->set_editable(river && !drawing);
	edit_points_button->set_visible(editable && !use_point_nodes && !drawing && !profile.points.is_empty());
	const Ref<WaterProfile> profile_resource = river ? river->get_water_profile() : Ref<WaterProfile>();
	profile_settings->set_visible(river && !drawing);
	create_profile->set_visible(profile_resource.is_null());
	profile_inspector->set_visible(profile_resource.is_valid());
	if (profile_inspector->get_edited_object() != profile_resource.ptr()) {
		profile_inspector->edit(profile_resource.ptr());
	}
	if (water_profile->get_edited_resource() != profile_resource) {
		water_profile->set_edited_resource(profile_resource);
	}
	if (river) {
		flow_speed->set_value_no_signal(river->get_flow_speed());
	}
	point_width->set_editable(editable && has_point && !drawing);
	point_elevation->set_editable(editable && has_point && !drawing);
	if (has_point) {
		point_width->set_value_no_signal(profile.widths[selected_point]);
		point_elevation->set_value_no_signal(river->to_global(profile.points[selected_point]).y);
	}
	fall->set_pressed_no_signal(is_fall);
	fall->set_disabled(!editable || drawing || !next_point || (!down && !is_fall) ||
			(river && is_fall && selected_point == get_impact_segment(*river)));
	insert_button->set_disabled(!editable || drawing || !next_point || is_fall || profile.points.size() >= River::MAX_CONTROL_POINTS);
	remove_button->set_disabled(!editable || drawing || !_can_remove_point(profile));
	carve_button->set_disabled(!editable || drawing || profile.points.size() < 2);
	if (drawing) {
		status->set_text(TTRC("Click terrain downstream to add points. Enter or Esc finishes drawing."));
	} else if (river && !editable) {
		status->set_text(TTRC("This river uses an authored water mesh. Draw a new river to edit its course here."));
	} else if (river && use_point_nodes) {
		status->set_text(TTRC("Select a point. Use Move for position and Scale for width."));
	} else if (river) {
		status->set_text(TTRC("Use Edit Points to select this river's control points."));
	} else {
		status->set_text(TTRC("Draw a river by placing its water points on the terrain."));
	}
}

void CrimsonTerrainRiverEditor::_redraw() {
	EditorPlugin *plugin = nullptr;
	for (Node *parent = get_parent(); parent; parent = parent->get_parent()) {
		plugin = Object::cast_to<EditorPlugin>(parent);
		if (plugin) {
			break;
		}
	}
	if (plugin) {
		plugin->update_overlays();
	} else if (Node3DEditor *editor = Node3DEditor::get_singleton()) {
		for (unsigned int i = 0; i < Node3DEditor::VIEWPORTS_COUNT; ++i) {
			editor->get_editor_viewport(i)->get_surface()->queue_redraw();
		}
	}
}

bool CrimsonTerrainRiverEditor::_can_edit_course() const {
	const River *river = _river();
	return river && river->get_authored_water().is_empty();
}

bool CrimsonTerrainRiverEditor::_can_remove_point(const RiverProfile &p_profile) const {
	if (selected_point < 0 || selected_point >= p_profile.points.size() || p_profile.points.size() <= 2 || p_profile.falls.has(selected_point) || p_profile.falls.has(selected_point - 1)) {
		return false;
	}
	if (selected_point == 0 || selected_point + 1 == p_profile.points.size()) {
		return true;
	}
	const Vector3 a = p_profile.points[selected_point - 1];
	const Vector3 b = p_profile.points[selected_point + 1];
	return a.distance_to(b) <= River::MAX_SEGMENT_LENGTH && horizontal(a - b).length() >= MIN_POINT_DISTANCE;
}

void CrimsonTerrainRiverEditor::select_river(River *p_river) {
	if (!p_river || river_id == p_river->get_instance_id()) {
		return;
	}
	if (river_ids.find(p_river->get_instance_id()) < 0) {
		_refresh_rivers();
		if (river_ids.find(p_river->get_instance_id()) < 0) {
			return;
		}
	}
	_finish_drawing();
	_set_river(p_river->get_instance_id());
	_filter_rivers(river_filter->is_visible() ? river_filter->get_text() : String());
	_on_editor_selection_changed();
	_refresh_controls();
	_redraw();
}

void CrimsonTerrainRiverEditor::_select_picker(int p_row) {
	if (p_row >= 0 && p_row < visible_river_ids.size()) {
		select_river(ObjectDB::get_instance<River>(visible_river_ids[p_row]));
	}
}

void CrimsonTerrainRiverEditor::_set_river(ObjectID p_id) {
	if (p_id == river_id) {
		return;
	}
	const Callable changed = callable_mp(this, &CrimsonTerrainRiverEditor::_on_course_changed);
	if (River *previous = ObjectDB::get_instance<River>(river_id)) {
		previous->disconnect(SNAME("course_changed"), changed);
	}
	river_id = p_id;
	selected_point = -1;
	if (River *current = _river()) {
		current->connect(SNAME("course_changed"), changed, CONNECT_DEFERRED);
	}
}

void CrimsonTerrainRiverEditor::_select_point(RiverPoint *p_point) {
	EditorNode *editor = EditorNode::get_singleton();
	EditorSelection *selection = editor->get_editor_selection();
	selection->clear();
	if (p_point) {
		selection->add_node(p_point);
		editor->edit_node(p_point);
	}
	_on_editor_selection_changed();
}

void CrimsonTerrainRiverEditor::_on_editor_selection_changed() {
	if (drawing || !_river()) {
		return;
	}
	const List<Node *> selected = EditorNode::get_singleton()->get_editor_selection()->get_full_selected_node_list();
	int next_point = -1;
	if (selected.size() == 1) {
		const RiverPoint *point = Object::cast_to<RiverPoint>(selected.front()->get());
		if (point && point->get_river() == _river()) {
			next_point = point->get_point_index();
		}
	}
	if (selected_point != next_point) {
		selected_point = next_point;
		_refresh_controls();
		_redraw();
	}
}

void CrimsonTerrainRiverEditor::_on_course_changed() {
	if (!_terrain()) {
		return;
	}
	_on_editor_selection_changed();
	_refresh_controls();
	if (active) {
		_redraw();
	}
}

void CrimsonTerrainRiverEditor::_on_history_changed() {
	if (!_terrain()) {
		return;
	}
	_refresh_rivers();
	_on_course_changed();
}

void CrimsonTerrainRiverEditor::_enable_point_nodes() {
	River *river = _river();
	if (!_can_edit_course() || drawing || river->is_using_point_nodes()) {
		return;
	}
	const RiverProfile profile = _read_profile(*river);
	Node *scene = _scene();
	if (!scene) {
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTRC("Enable River Point Editing"), UndoRedo::MERGE_DISABLE, river);
	undo->add_undo_property(river, SNAME("use_point_nodes"), false);
	for (int i = 0; i < profile.points.size(); ++i) {
		RiverPoint *point = make_point(profile.points[i], profile.widths[i]);
		_add_point_operations(undo, river, point, scene, -1, true);
	}
	undo->add_do_property(river, SNAME("use_point_nodes"), true);
	undo->commit_action();
	_refresh_controls();
	_redraw();
}

void CrimsonTerrainRiverEditor::_draw_new() {
	if (!_terrain() || !_scene()) {
		return;
	}
	_finish_water_effect();
	if (begin_editing.is_valid()) {
		begin_editing.call();
	}
	_set_river(ObjectID());
	draft.clear();
	drawing = true;
	_refresh_rivers();
	_refresh_controls();
	_redraw();
	if (drawing_changed.is_valid()) {
		drawing_changed.call();
	}
}

void CrimsonTerrainRiverEditor::_extend_or_finish() {
	if (drawing) {
		_finish_drawing(true);
		return;
	}
	if (!_can_edit_course()) {
		return;
	}
	_finish_water_effect();
	if (begin_editing.is_valid()) {
		begin_editing.call();
	}
	_enable_point_nodes();
	selected_point = _river()->get_points().size() - 1;
	drawing = true;
	_refresh_rivers();
	_refresh_controls();
	_redraw();
	if (drawing_changed.is_valid()) {
		drawing_changed.call();
	}
}

void CrimsonTerrainRiverEditor::_finish_drawing(bool p_select_point) {
	if (!drawing) {
		return;
	}
	drawing = false;
	draft.clear();
	preview_valid = false;
	_refresh_rivers();
	River *river = _river();
	RiverPoint *point = p_select_point && river ? river->get_point_edit_node(selected_point) : nullptr;
	if (point) {
		_select_point(point);
	} else {
		_on_editor_selection_changed();
	}
	_refresh_controls();
	_redraw();
	if (drawing_changed.is_valid()) {
		drawing_changed.call();
	}
}

CrimsonTerrainRiverEditor::RiverProfile CrimsonTerrainRiverEditor::_read_profile(const River &p_river) {
	RiverProfile profile{ p_river.get_points(), p_river.get_widths(), p_river.get_waterfall_segments() };
	const int old_size = profile.widths.size();
	if (old_size != profile.points.size()) {
		profile.widths.resize(profile.points.size());
		for (int i = old_size; i < profile.points.size(); ++i) {
			profile.widths.set(i, p_river.get_default_width());
		}
	}
	return profile;
}

void CrimsonTerrainRiverEditor::_add_point_operations(EditorUndoRedoManager *p_undo, River *p_river, RiverPoint *p_point, Node *p_owner, int p_child_index, bool p_insert) {
	if (p_insert) {
		p_undo->add_do_method(p_river, SNAME("add_child"), p_point, true);
		p_undo->add_do_method(p_point, SNAME("set_owner"), p_owner);
		if (p_child_index >= 0) {
			p_undo->add_do_method(p_river, SNAME("move_child"), p_point, p_child_index);
		}
		p_undo->add_do_reference(p_point);
		p_undo->add_undo_method(p_river, SNAME("remove_child"), p_point);
	} else {
		p_undo->add_do_method(p_river, SNAME("remove_child"), p_point);
		p_undo->add_undo_method(p_river, SNAME("add_child"), p_point, true);
		p_undo->add_undo_method(p_point, SNAME("set_owner"), p_owner);
		p_undo->add_undo_method(p_river, SNAME("move_child"), p_point, p_child_index);
		p_undo->add_undo_reference(p_point);
	}
}

void CrimsonTerrainRiverEditor::_commit_point_change(const String &p_action, RiverPoint *p_point, int p_child_index, bool p_insert, const PackedInt32Array &p_falls, int p_impact_after) {
	River *river = _river();
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(p_action, UndoRedo::MERGE_DISABLE, river);
	Node *scene_owner = p_insert ? _scene() : p_point->get_owner();
	_add_point_operations(undo, river, p_point, scene_owner, p_child_index, p_insert);
	const PackedInt32Array old_falls = river->get_waterfall_segments();
	if (p_falls != old_falls) {
		undo->add_do_property(river, SNAME("waterfall_segments"), p_falls);
		undo->add_undo_property(river, SNAME("waterfall_segments"), old_falls);
	}
	if (p_impact_after >= 0) {
		if (Node *layout = get_impact_layout(*river)) {
			undo->add_do_method(layout, SNAME("set_meta"), SNAME("waterfall_segment"), p_impact_after);
			undo->add_undo_method(layout, SNAME("set_meta"), SNAME("waterfall_segment"), get_impact_segment(*river));
		}
	}
	undo->commit_action();
	_refresh_controls();
	_redraw();
}

void CrimsonTerrainRiverEditor::_insert_point() {
	River *river = _river();
	if (!_can_edit_course() || drawing || selected_point < 0) {
		return;
	}
	const RiverProfile before = _read_profile(*river);
	const int after_index = selected_point + 1;
	RiverPoint *following = river->get_point_edit_node(after_index);
	if (!following || before.falls.has(selected_point) || before.points.size() >= River::MAX_CONTROL_POINTS) {
		return;
	}
	const Vector3 midpoint = before.points[selected_point].lerp(before.points[after_index], 0.5);
	if (horizontal(before.points[selected_point] - midpoint).length() < MIN_POINT_DISTANCE) {
		return;
	}
	PackedInt32Array falls = before.falls;
	for (int i = 0; i < falls.size(); ++i) {
		if (falls[i] >= after_index) {
			falls.set(i, falls[i] + 1);
		}
	}
	const int impact = get_impact_segment(*river);
	RiverPoint *point = make_point(midpoint, Math::lerp(before.widths[selected_point], before.widths[after_index], 0.5f));
	_commit_point_change(TTRC("Insert River Point"), point, following->get_index(), true, falls, impact >= after_index ? impact + 1 : -1);
	_select_point(point);
}

void CrimsonTerrainRiverEditor::_remove_point() {
	River *river = _river();
	if (!_can_edit_course() || drawing) {
		return;
	}
	const RiverProfile before = _read_profile(*river);
	if (!_can_remove_point(before)) {
		return;
	}
	RiverPoint *point = river->get_point_edit_node(selected_point);
	if (!point) {
		return;
	}
	PackedInt32Array falls = before.falls;
	for (int i = 0; i < falls.size(); ++i) {
		if (falls[i] >= selected_point) {
			falls.set(i, falls[i] - 1);
		}
	}
	const int impact = get_impact_segment(*river);
	const int next_index = MIN(selected_point, before.points.size() - 2);
	_commit_point_change(TTRC("Remove River Point"), point, point->get_index(), false, falls, impact > selected_point ? impact - 1 : -1);
	_select_point(river->get_point_edit_node(next_index));
}

void CrimsonTerrainRiverEditor::_change_width(double p_value) {
	River *river = _river();
	if (!_can_edit_course() || drawing || selected_point < 0 || !Math::is_finite(p_value) || p_value < MIN_WIDTH) {
		return;
	}
	RiverPoint *point = river->get_point_edit_node(selected_point);
	if (!point || Math::is_equal_approx(point->get_section_width(), real_t(p_value))) {
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(vformat(TTR("Set River Point %d Width"), selected_point + 1), UndoRedo::MERGE_ENDS, point);
	undo->add_do_method(point, SNAME("set_section_width"), p_value);
	undo->add_undo_property(point, SNAME("scale"), point->get_scale());
	undo->commit_action();
}

void CrimsonTerrainRiverEditor::_change_elevation(double p_value) {
	River *river = _river();
	if (!_can_edit_course() || drawing || selected_point < 0 || !Math::is_finite(p_value)) {
		return;
	}
	RiverPoint *point = river->get_point_edit_node(selected_point);
	if (!point) {
		return;
	}
	Vector3 world = point->get_global_position();
	world.y = p_value;
	const Vector3 position = river->to_local(world);
	if (!point_fits(river->get_points(), selected_point, position)) {
		_refresh_controls();
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(vformat(TTR("Set River Point %d Elevation"), selected_point + 1), UndoRedo::MERGE_ENDS, point);
	undo->add_do_property(point, SNAME("position"), position);
	undo->add_undo_property(point, SNAME("position"), point->get_position());
	undo->commit_action();
}

void CrimsonTerrainRiverEditor::_change_flow(double p_value) {
	River *river = _river();
	if (!river || !_can_edit_course() || drawing || !Math::is_finite(p_value) || river->get_flow_speed() == p_value) {
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTRC("Set River Flow Speed"), UndoRedo::MERGE_ENDS, river);
	undo->add_do_property(river, SNAME("flow_speed"), p_value);
	undo->add_undo_property(river, SNAME("flow_speed"), river->get_flow_speed());
	undo->commit_action();
}

void CrimsonTerrainRiverEditor::_change_water_profile(const Ref<Resource> &p_resource) {
	River *river = _river();
	const Ref<WaterProfile> profile = p_resource;
	if (!river || drawing || (p_resource.is_valid() && profile.is_null()) || river->get_water_profile() == profile) {
		_refresh_controls();
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTRC("Set River Water Profile"), UndoRedo::MERGE_DISABLE, river);
	undo->add_do_property(river, SNAME("water_profile"), profile);
	undo->add_undo_property(river, SNAME("water_profile"), river->get_water_profile());
	undo->commit_action();
	_refresh_controls();
	if (profile.is_valid()) {
		profile_settings->expand();
	}
}

void CrimsonTerrainRiverEditor::_create_water_profile() {
	if (!_river() || drawing || _river()->get_water_profile().is_valid()) {
		return;
	}
	Ref<WaterProfile> profile;
	profile.instantiate();
	_change_water_profile(profile);
}

void CrimsonTerrainRiverEditor::_show_water_profile(const Ref<Resource> &p_resource, bool) {
	if (p_resource.is_valid() && _river() && !drawing) {
		profile_settings->expand();
	}
}

void CrimsonTerrainRiverEditor::_change_fall(bool p_enabled) {
	River *river = _river();
	if (!_can_edit_course() || drawing || selected_point < 0) {
		return;
	}
	const RiverProfile before = _read_profile(*river);
	if (selected_point + 1 >= before.points.size()) {
		return;
	}
	const int old = before.falls.find(selected_point);
	if (p_enabled == (old >= 0)) {
		return;
	}
	RiverProfile after = before;
	if (p_enabled) {
		if (before.points[selected_point].y - before.points[selected_point + 1].y <= MIN_WATERFALL_DROP) {
			_refresh_controls();
			return;
		}
		after.falls.push_back(selected_point);
		after.falls.sort();
	} else {
		if (selected_point == get_impact_segment(*river)) {
			_refresh_controls();
			return;
		}
		after.falls.remove_at(old);
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(p_enabled ? TTRC("Add River Waterfall") : TTRC("Remove River Waterfall"), UndoRedo::MERGE_DISABLE, river);
	undo->add_do_property(river, SNAME("waterfall_segments"), after.falls);
	undo->add_undo_property(river, SNAME("waterfall_segments"), before.falls);
	undo->commit_action();
	_refresh_controls();
	_redraw();
}

void CrimsonTerrainRiverEditor::_carve_channel() {
	Terrain *terrain = _terrain();
	River *river = _river();
	if (!terrain || !_can_edit_course() || drawing) {
		return;
	}
	terrain->begin_height_stroke();
	const bool changed = terrain->carve_river_channel(river, bed_depth->get_value(), bank_width->get_value());
	Dictionary before;
	Dictionary after;
	terrain->end_height_stroke(before, after);
	if (!changed || after.is_empty()) {
		status->set_text(TTRC("The channel is already clear or outside the editable terrain."));
		return;
	}
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTRC("Carve River Channel"), UndoRedo::MERGE_DISABLE, terrain);
	undo->add_do_method(terrain, SNAME("apply_height_patch"), after);
	undo->add_undo_method(terrain, SNAME("apply_height_patch"), before);
	undo->commit_action(false);
	status->set_text(TTRC("Channel carved. Undo restores the previous terrain."));
}

bool CrimsonTerrainRiverEditor::_terrain_position(Camera3D *p_camera, const Vector2 &p_mouse, Vector3 &r_point) const {
	Terrain *terrain = _terrain();
	if (!terrain || !terrain->raycast_height_editor(p_camera->project_ray_origin(p_mouse), p_camera->project_ray_normal(p_mouse), r_point)) {
		return false;
	}
	r_point.y += draw_offset->get_value();
	return r_point.is_finite();
}

void CrimsonTerrainRiverEditor::_append_position(const Vector3 &p_point) {
	Terrain *terrain = _terrain();
	River *river = _river();
	if (!terrain || !p_point.is_finite()) {
		return;
	}
	if (river) {
		const RiverProfile before = _read_profile(*river);
		const Vector3 local = river->to_local(p_point);
		if (before.points.size() >= River::MAX_CONTROL_POINTS || !point_fits(before.points, before.points.size(), local, true)) {
			return;
		}
		const real_t width = before.widths.is_empty() ? river->get_default_width() : before.widths[before.widths.size() - 1];
		RiverPoint *point = make_point(local, width);
		selected_point = before.points.size();
		_commit_point_change(TTRC("Draw River Point"), point, -1, true, before.falls);
		if (selected_point + 1 == River::MAX_CONTROL_POINTS) {
			_finish_drawing(true);
		}
		return;
	}
	if (!point_fits(draft, draft.size(), p_point, true)) {
		return;
	}
	draft.push_back(p_point);
	if (draft.size() < 2) {
		_redraw();
		return;
	}
	Node *scene = _scene();
	if (!scene) {
		return;
	}
	river = memnew(River);
	river->set_name(TTRC("River"));
	river->set_position(terrain->to_local(draft[0]));
	PackedVector3Array points;
	points.push_back(Vector3());
	points.push_back(terrain->to_local(draft[1]) - river->get_position());
	if (!point_fits(points, 1, points[1])) {
		memdelete(river);
		draft.remove_at(1);
		return;
	}
	for (const Vector3 &position : points) {
		RiverPoint *point = make_point(position, river->get_default_width());
		river->add_child(point, true);
	}
	river->set_use_point_nodes(true);
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTRC("Draw River"), UndoRedo::MERGE_DISABLE, terrain);
	undo->add_do_method(terrain, SNAME("add_child"), river, true);
	undo->add_do_method(river, SNAME("set_owner"), scene);
	for (RiverPoint *point : river->get_point_edit_nodes()) {
		undo->add_do_method(point, SNAME("set_owner"), scene);
	}
	undo->add_do_reference(river);
	undo->add_undo_method(terrain, SNAME("remove_child"), river);
	undo->commit_action();
	_set_river(river->get_instance_id());
	selected_point = 1;
	draft.clear();
	_refresh_rivers();
	_refresh_controls();
	_redraw();
}

EditorPlugin::AfterGUIInput CrimsonTerrainRiverEditor::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	if (!active || !_terrain() || !p_camera) {
		return EditorPlugin::AFTER_GUI_INPUT_PASS;
	}
	if (water_effect != WaterEffect::NONE) {
		return _forward_water_effect_input(p_camera, p_event);
	}
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
		const Key code = key->get_keycode();
		if (drawing && (code == Key::ESCAPE || code == Key::ENTER || code == Key::KP_ENTER)) {
			_finish_drawing(true);
			return EditorPlugin::AFTER_GUI_INPUT_STOP;
		}
		if (!drawing && selected_point >= 0 && _can_edit_course() && code == Key::KEY_DELETE) {
			_remove_point();
			return EditorPlugin::AFTER_GUI_INPUT_STOP;
		}
	}
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	if (motion.is_valid() && drawing) {
		preview_valid = !motion->is_alt_pressed() && !motion->get_button_mask().has_flag(MouseButtonMask::RIGHT) &&
				!motion->get_button_mask().has_flag(MouseButtonMask::MIDDLE) && _terrain_position(p_camera, motion->get_position(), preview_position);
		_redraw();
	}
	if (button.is_null() || !button->is_pressed() || button->get_button_index() != MouseButton::LEFT ||
			button->is_alt_pressed() || button->is_command_or_control_pressed()) {
		return EditorPlugin::AFTER_GUI_INPUT_PASS;
	}
	if (drawing) {
		Vector3 point;
		if (_terrain_position(p_camera, button->get_position(), point)) {
			_append_position(point);
		}
		return EditorPlugin::AFTER_GUI_INPUT_STOP;
	}
	return EditorPlugin::AFTER_GUI_INPUT_PASS;
}

void CrimsonTerrainRiverEditor::draw_viewport(Control *p_overlay) {
	if (!active || !p_overlay) {
		return;
	}
	Node3DEditorViewport *viewport = Object::cast_to<Node3DEditorViewport>(p_overlay->get_parent());
	if (!viewport) {
		return;
	}
	Camera3D *camera = viewport->get_camera_3d();
	if (!camera) {
		return;
	}
	const River *river = _can_edit_course() ? _river() : nullptr;
	const RiverProfile profile = river ? _read_profile(*river) : RiverProfile();
	const int count = river ? profile.points.size() : draft.size();
	Vector2 last;
	bool last_visible = false;
	for (int i = 0; i < count; ++i) {
		const Vector3 world = river ? river->to_global(profile.points[i]) : draft[i];
		Vector2 screen;
		const bool point_visible = project_world(camera, world, screen);
		if (point_visible && last_visible) {
			const Color color = profile.falls.has(i - 1) ? FALL_COLOR : COURSE_COLOR;
			p_overlay->draw_line(last, screen, OUTLINE_COLOR, 5.0 * EDSCALE, true);
			p_overlay->draw_line(last, screen, color, 2.0 * EDSCALE, true);
		}
		last = screen;
		last_visible = point_visible;
	}
	if (drawing && preview_valid) {
		Vector2 screen;
		if (project_world(camera, preview_position, screen)) {
			if (last_visible) {
				p_overlay->draw_line(last, screen, Color(COURSE_COLOR, 0.62), 2.0 * EDSCALE, true);
			}
			p_overlay->draw_circle(screen, 4.0 * EDSCALE, Color(COURSE_COLOR, 0.72), true, -1.0, true);
		}
	}
	for (int i = 0; i < count; ++i) {
		const Vector3 world = river ? river->to_global(profile.points[i]) : draft[i];
		Vector2 center;
		if (!project_world(camera, world, center)) {
			continue;
		}
		const bool selected = i == selected_point || (!river && i == 0);
		const float radius = (selected ? 6.0f : 4.0f) * EDSCALE;
		p_overlay->draw_circle(center, radius + 2.0 * EDSCALE, OUTLINE_COLOR, true, -1.0, true);
		p_overlay->draw_circle(center, radius, selected ? Color(0.85f, 0.98f, 1.0f) : COURSE_COLOR, true, -1.0, true);
	}
}

#endif
