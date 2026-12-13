#include "cave_editor_ui.h"
#include "cave_sculpt.h"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/h_flow_container.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/margin_container.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/v_separator.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace godot {

namespace {

struct ToolPresentation {
	const char *label;
	const char *icon;
	const char *hint;
};

constexpr ToolPresentation TOOL_UI[] = {
	{ "Select", "ToolSelect", "Select a cave point or shape" },
	{ "Draw", "CurveCreate", "Click a point or the draw plane. Esc finishes." },
	{ "Insert", "EditorHandleAdd", "Click a passage segment to insert a point." },
	{ "Carve", "Remove", "Click the cave shell to carve." },
	{ "Add Rock", "Add", "Click the cave shell to add rock." },
	{ "Pillar", "CylinderMesh", "Click the cave floor to place a pillar." },
	{ "Boulder", "SphereMesh", "Click a surface or empty space to place a boulder." },
	{ "Doorway", "NavigationLink3D", "Click the cave wall to place a doorway." },
	{ "Clearance", "Ruler", "Hover over the floor to measure headroom and cross-section width." },
};

struct ActionPresentation {
	const char *label;
	const char *icon;
	const char *hint;
	const char *unavailable_hint;
};

constexpr ActionPresentation ACTION_UI[] = {
	{ "Rock Shelf", "CSGPolygon3D", "Place a sculptable rock shelf in the cave.", "Select the Cave or one of its nodes." },
	{ "Edit Section", "CurveEdit", "Place a section in a cave passage, then drag its grips.", "Select a passage or waypoint." },
	{ "Walk the Route", "PlayTravel", "Pick two waypoints to check walkability.", "Select a passage or waypoint." },
	{ "Local Cutaway", "ActionCut", "Slide a cut plane into the selected passage.", "Select a passage or waypoint." },
	{ "Fit Cave to Scene", "CenterView", "Clear room for the selected scene asset.", "Select a scene asset under the Cave." },
	{ "Bake to Scene", "Bake", "Create a scene from the generated cave.", "Select the Cave root." },
	{ "Volume Display", "Tools", "Adjust how cave edit volumes appear in the 3D viewport.", "Select the Cave or one of its nodes." },
};

constexpr const char *ACTION_NAMES[] = { "CaveRockShelf", "CaveEditSection", "CaveWalkRoute", "CaveLocalCutaway",
	"CaveFitScene", "CaveBakeScene", "CaveVolumeDisplay" };

constexpr const char *LOCAL_CUTAWAY_HINT = "Local Cutaway depth. Slide the cut plane deeper into the selected passage.";

bool toggle_action(int action) {
	return action >= CaveEditorUI::ROCK_SHELF && action <= CaveEditorUI::LOCAL_CUTAWAY;
}

Button *append_button(Control *p_parent, const String &p_label, const String &p_tooltip, bool p_toggle = false) {
	Button *button = memnew(Button);
	button->set_text(p_label);
	button->set_tooltip_text(p_tooltip);
	button->set_flat(true);
	button->set_toggle_mode(p_toggle);
	p_parent->add_child(button);
	return button;
}

void set_compact_icon(Button *p_button, const Ref<Theme> &p_editor_theme, const StringName &p_icon,
		const String &p_label) {
	Ref<Texture2D> icon;
	if (p_editor_theme.is_valid() && p_editor_theme->has_icon(p_icon, "EditorIcons")) {
		icon = p_editor_theme->get_icon(p_icon, "EditorIcons");
	} else if (p_button->has_theme_icon(p_icon, "EditorIcons")) {
		icon = p_button->get_theme_icon(p_icon, "EditorIcons");
	}
	p_button->set_button_icon(icon);
	p_button->set_text(icon.is_valid() ? String() : p_label);
}

SpinBox *append_profile_field(Control *p_parent, double p_min, double p_max, double p_step, const String &p_tooltip) {
	SpinBox *field = memnew(SpinBox);
	field->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	field->set_min(p_min);
	field->set_max(p_max);
	field->set_step(p_step);
	field->set_tooltip_text(p_tooltip);
	p_parent->add_child(field);
	return field;
}

} // namespace

Control *cave_workspace_tools(const EditorPlugin *p_plugin) {
	SceneTree *tree = p_plugin->is_inside_tree() ? p_plugin->get_tree() : nullptr;
	return tree ? Object::cast_to<Control>(tree->get_first_node_in_group("crimson_terrain_cave_workshop_toolbar")) : nullptr;
}

Node *cave_workspace_selected_cave(const Control *p_host) {
	const uint64_t id = p_host->get_meta("crimson_current_cave", 0);
	return id ? Object::cast_to<Node>(ObjectDB::get_instance(id)) : nullptr;
}

void CaveEditorUI::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_context", "has_cave", "is_sculpt", "active_tool"), &CaveEditorUI::set_context);
	ClassDB::bind_method(D_METHOD("set_active_action", "action"), &CaveEditorUI::set_active_action);
	ClassDB::bind_method(D_METHOD("set_status", "status"), &CaveEditorUI::set_status);
	ClassDB::bind_method(D_METHOD("set_live_preview", "enabled"), &CaveEditorUI::set_live_preview);
	ClassDB::bind_method(D_METHOD("set_cutaway", "enabled"), &CaveEditorUI::set_cutaway);
	ClassDB::bind_method(D_METHOD("set_cutaway_available", "available"), &CaveEditorUI::set_cutaway_available);
	ClassDB::bind_method(D_METHOD("set_actions_context", "available", "local_cutaway_active", "local_cutaway_distance"),
			&CaveEditorUI::set_actions_context, DEFVAL(false), DEFVAL(2.0));
	ADD_SIGNAL(MethodInfo("tool_requested", PropertyInfo(Variant::INT, "tool")));
	ADD_SIGNAL(MethodInfo("generate_requested"));
	ADD_SIGNAL(MethodInfo("live_changed", PropertyInfo(Variant::BOOL, "enabled")));
	ADD_SIGNAL(MethodInfo("cutaway_changed", PropertyInfo(Variant::BOOL, "enabled")));
	ADD_SIGNAL(MethodInfo("action_requested", PropertyInfo(Variant::INT, "action")));
	ADD_SIGNAL(MethodInfo("local_cutaway_distance_changed", PropertyInfo(Variant::FLOAT, "distance")));
}

void CaveEditorUI::_ready() {
	set_name("CaveViewportTools");
	set_h_size_flags(SIZE_EXPAND_FILL);
	HBoxContainer *row = nullptr;
	if (!in_workspace_dock) {
		auto *scroll = memnew(ScrollContainer);
		scroll->set_name("CaveToolbarScroll");
		scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_AUTO);
		scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
		scroll->set_follow_focus(true);
		add_child(scroll);
		row = memnew(HBoxContainer);
		row->set_name("CaveToolbarRow");
		row->set_h_size_flags(SIZE_EXPAND_FILL);
		scroll->add_child(row);
	}
	const auto add_group = [this, row]() -> Control * {
		if (in_workspace_dock) {
			auto *group = memnew(HFlowContainer);
			add_child(group);
			return group;
		}
		if (row->get_child_count() > 0) {
			row->add_child(memnew(VSeparator));
		}
		auto *group = memnew(HBoxContainer);
		row->add_child(group);
		return group;
	};
	Control *route_row = add_group();
	Control *shape_row = add_group();
	Control *section_row = add_group();
	Control *scene_row = add_group();
	Control *preview_row = add_group();
	preview_row->set_h_size_flags(SIZE_EXPAND_FILL);

	const auto add_tool = [this](Control *p_row, Tool p_tool) {
		const ToolPresentation &item = TOOL_UI[p_tool];
		Button *button = append_button(p_row, item.label, String(item.label) + "\n" + item.hint, true);
		button->set_name(item.label);
		button->set("accessibility_name", item.label);
		button->connect("pressed", callable_mp(this, &CaveEditorUI::select_tool).bind(int(p_tool)));
		tool_buttons[p_tool] = button;
	};
	for (const Tool tool : { SELECT, DRAW, INSERT, CARVE, ADD_ROCK, CLEARANCE }) {
		if (!in_workspace_dock && (tool == CARVE || tool == CLEARANCE)) {
			route_row->add_child(memnew(VSeparator));
		}
		add_tool(route_row, tool);
	}
	for (const Tool tool : { PILLAR, DOORWAY, BOULDER }) {
		add_tool(shape_row, tool);
	}
	const auto add_action = [this](Control *p_row, Action p_action) {
		const ActionPresentation &item = ACTION_UI[p_action];
		auto *button = append_button(p_row, item.label, item.hint, toggle_action(p_action));
		button->set_name(ACTION_NAMES[p_action]);
		button->set("accessibility_name", item.label);
		button->connect("pressed", callable_mp(this, &CaveEditorUI::request_action).bind(int(p_action)));
		action_buttons[p_action] = button;
	};
	add_action(shape_row, ROCK_SHELF);
	for (const Action action : { EDIT_SECTION, WALK_ROUTE, LOCAL_CUTAWAY }) {
		add_action(section_row, action);
	}
	for (const Action action : { FIT_TO_SCENE, BAKE_TO_SCENE }) {
		add_action(scene_row, action);
	}

	live_button = memnew(CheckBox);
	live_button->set_name("Live");
	live_button->set_text("Live");
	live_button->set_tooltip_text("Rebuild the cave automatically after edits.");
	preview_row->add_child(live_button);
	live_button->connect("toggled", callable_mp(this, &CaveEditorUI::toggle_live));

	rebuild_button = append_button(preview_row, "Rebuild", "Rebuild\nRegenerate the cave preview from the current edits.");
	rebuild_button->set_name("Rebuild");
	rebuild_button->set("accessibility_name", "Rebuild");
	rebuild_button->connect("pressed", callable_mp(this, &CaveEditorUI::request_rebuild));
	cutaway_button = append_button(preview_row, "Cutaway", "Roof Cutaway\nHide the roof to inspect the cave interior.", true);
	cutaway_button->set_name("Cutaway");
	cutaway_button->set("accessibility_name", "Roof Cutaway");
	cutaway_button->connect("toggled", callable_mp(this, &CaveEditorUI::toggle_cutaway));

	add_action(preview_row, VOLUME_DISPLAY);

	hint = memnew(Label);
	hint->set_name("CaveToolStatus");
	hint->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	hint->set_mouse_filter(Control::MOUSE_FILTER_PASS);
	if (in_workspace_dock) {
		hint->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
		add_child(hint);
	} else {
		hint->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
		preview_row->add_child(hint);
	}

	local_cutaway_controls = memnew(HBoxContainer);
	local_cutaway_controls->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	preview_row->add_child(local_cutaway_controls);
	local_cutaway_slider = memnew(HSlider);
	local_cutaway_slider->set_name("LocalCutawayDepth");
	local_cutaway_slider->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	local_cutaway_slider->set_min(0.0);
	local_cutaway_slider->set_max(32.0);
	local_cutaway_slider->set_step(0.1);
	local_cutaway_slider->set_tooltip_text(LOCAL_CUTAWAY_HINT);
	local_cutaway_slider->set("accessibility_name", "Local Cutaway depth in metres");
	local_cutaway_controls->add_child(local_cutaway_slider);
	local_cutaway_slider->connect("value_changed", callable_mp(this, &CaveEditorUI::change_local_cutaway_distance));
	local_cutaway_value = memnew(Label);
	local_cutaway_value->set_name("LocalCutawayDepthValue");
	local_cutaway_value->set_tooltip_text(LOCAL_CUTAWAY_HINT);
	local_cutaway_value->set_mouse_filter(Control::MOUSE_FILTER_PASS);
	local_cutaway_controls->add_child(local_cutaway_value);

	sync_theme();
	sync_controls();
	sync_actions();
}

void CaveEditorUI::_notification(int p_what) {
	if (p_what == NOTIFICATION_THEME_CHANGED && local_cutaway_slider != nullptr) {
		sync_theme();
	}
}

void CaveEditorUI::attach_to_editor(EditorPlugin *p_plugin) {
	if (Control *host = cave_workspace_tools(p_plugin)) {
		in_workspace_dock = true;
		host->add_child(this);
		return;
	}
	p_plugin->add_control_to_container(EditorPlugin::CONTAINER_SPATIAL_EDITOR_MENU, this);
	const Node *holder = get_parent();
	const auto *panel = holder != nullptr ? Object::cast_to<PanelContainer>(holder->get_parent()) : nullptr;
	const auto *flow = panel != nullptr ? Object::cast_to<HFlowContainer>(panel->get_parent()) : nullptr;
	const auto *stock_band = flow != nullptr ? Object::cast_to<MarginContainer>(flow->get_parent()) : nullptr;
	auto *spatial = stock_band != nullptr ? Object::cast_to<VBoxContainer>(stock_band->get_parent()) : nullptr;
	if (spatial == nullptr || !spatial->is_class("Node3DEditor")) {
		return;
	}
	// Remove the context-menu registration before moving into a full-width band under the stock toolbar.
	p_plugin->remove_control_from_container(EditorPlugin::CONTAINER_SPATIAL_EDITOR_MENU, this);
	toolbar_band = memnew(MarginContainer);
	toolbar_band->set_name("CaveToolbarBand");
	toolbar_band->set_theme_type_variation("MainToolBarMargin");
	toolbar_band->set_visible(has_cave);
	spatial->add_child(toolbar_band);
	spatial->move_child(toolbar_band, stock_band->get_index() + 1);
	toolbar_band->add_child(this);
}

void CaveEditorUI::detach_from_editor(EditorPlugin *p_plugin) {
	if (in_workspace_dock) {
		if (Node *host = get_parent()) {
			host->remove_child(this);
		}
	} else if (toolbar_band != nullptr) {
		toolbar_band->remove_child(this);
		toolbar_band->queue_free();
		toolbar_band = nullptr;
	} else {
		p_plugin->remove_control_from_container(EditorPlugin::CONTAINER_SPATIAL_EDITOR_MENU, this);
	}
}

void CaveEditorUI::set_context(bool p_has_cave, bool p_is_sculpt, int p_active_tool) {
	const bool cave_changed = has_cave != p_has_cave;
	has_cave = p_has_cave;
	is_sculpt = p_is_sculpt;
	active_tool = p_active_tool >= SELECT && p_active_tool <= CLEARANCE ? p_active_tool : SELECT;
	sync_controls();
	if (cave_changed) {
		sync_actions();
	}
}

void CaveEditorUI::set_active_action(int p_action) {
	active_action = p_action >= ROCK_SHELF && p_action <= WALK_ROUTE ? p_action : -1;
	for (int action = ROCK_SHELF; action <= WALK_ROUTE; ++action) {
		if (action_buttons[action] != nullptr) {
			action_buttons[action]->set_pressed_no_signal(action == active_action);
		}
	}
}

void CaveEditorUI::set_status(const String &p_status) {
	if (status != p_status) {
		status = p_status;
		sync_controls();
	}
}

void CaveEditorUI::set_live_preview(bool p_enabled) {
	live_preview = p_enabled;
	sync_controls();
}

void CaveEditorUI::set_cutaway(bool p_enabled) {
	cutaway = p_enabled;
	sync_controls();
}

void CaveEditorUI::set_cutaway_available(bool p_available) {
	cutaway_available = p_available;
	sync_controls();
}

void CaveEditorUI::set_actions_context(int p_available, bool p_local_cutaway_active, double p_local_cutaway_distance) {
	if (available_actions == p_available && local_cutaway_active == p_local_cutaway_active &&
			local_cutaway_distance == p_local_cutaway_distance) {
		return;
	}
	available_actions = p_available;
	local_cutaway_active = p_local_cutaway_active;
	local_cutaway_distance = p_local_cutaway_distance;
	sync_actions();
}

void CaveEditorUI::sync_controls() {
	if (toolbar_band != nullptr) {
		toolbar_band->set_visible(has_cave);
	}
	set_visible(has_cave);
	if (hint == nullptr) {
		return;
	}
	for (int tool = SELECT; tool <= CLEARANCE; ++tool) {
		tool_buttons[tool]->set_pressed_no_signal(tool == active_tool);
	}
	tool_buttons[DRAW]->set_disabled(is_sculpt);
	tool_buttons[INSERT]->set_disabled(is_sculpt);
	live_button->set_pressed_no_signal(live_preview);
	cutaway_button->set_visible(cutaway_available);
	cutaway_button->set_pressed_no_signal(cutaway);
	const String message = !status.is_empty() ? status
			: (is_sculpt && active_tool == SELECT ? String("Use the transform gizmo to edit the selected shape")
													 : String(TOOL_UI[active_tool].hint));
	hint->set_text(message);
	hint->set_tooltip_text(message);
}

void CaveEditorUI::sync_theme() {
	const EditorInterface *editor = EditorInterface::get_singleton();
	const Ref<Theme> theme = editor == nullptr ? Ref<Theme>() : editor->get_editor_theme();
	for (int tool = SELECT; tool <= CLEARANCE; ++tool) {
		const ToolPresentation &item = TOOL_UI[tool];
		set_compact_icon(tool_buttons[tool], theme, item.icon, item.label);
	}
	set_compact_icon(rebuild_button, theme, "Reload", "Rebuild");
	set_compact_icon(cutaway_button, theme, "GuiVisibilityXray", "Cutaway");
	for (int action = ROCK_SHELF; action <= VOLUME_DISPLAY; ++action) {
		const auto &item = ACTION_UI[action];
		set_compact_icon(action_buttons[action], theme, item.icon, item.label);
	}
	const float scale = get_theme_default_base_scale();
	local_cutaway_slider->set_custom_minimum_size(Vector2(36.0f * scale, 0.0f));
}

void CaveEditorUI::sync_actions() {
	if (local_cutaway_controls == nullptr) {
		return;
	}
	for (int action = ROCK_SHELF; action <= VOLUME_DISPLAY; ++action) {
		const auto &item = ACTION_UI[action];
		const bool enabled = is_action_enabled(action);
		action_buttons[action]->set_disabled(!enabled);
		action_buttons[action]->set_tooltip_text(String(item.label) + "\n" + (enabled ? item.hint : item.unavailable_hint));
	}
	set_active_action(active_action);
	action_buttons[LOCAL_CUTAWAY]->set_pressed_no_signal(local_cutaway_active);
	local_cutaway_controls->set_visible(local_cutaway_active);
	hint->set_visible(!local_cutaway_active);
	local_cutaway_slider->set_value_no_signal(local_cutaway_distance);
	local_cutaway_value->set_text(String::num(local_cutaway_slider->get_value(), 1) + " m");
}

bool CaveEditorUI::is_action_enabled(int p_action) const {
	if (p_action < ROCK_SHELF || p_action > VOLUME_DISPLAY) {
		return false;
	}
	if (p_action == VOLUME_DISPLAY) {
		return has_cave;
	}
	return (available_actions & (1 << p_action)) != 0 || (p_action == LOCAL_CUTAWAY && local_cutaway_active);
}

void CaveEditorUI::request_action(int p_action) {
	if (toggle_action(p_action)) {
		action_buttons[p_action]->set_pressed_no_signal(p_action == active_action ||
				(p_action == LOCAL_CUTAWAY && local_cutaway_active));
	}
	if (is_action_enabled(p_action)) {
		emit_signal("action_requested", p_action);
	}
}

void CaveEditorUI::change_local_cutaway_distance(double p_distance) {
	local_cutaway_distance = p_distance;
	local_cutaway_value->set_text(String::num(p_distance, 1) + " m");
	emit_signal("local_cutaway_distance_changed", p_distance);
}

void CaveEditorUI::select_tool(int p_tool) {
	active_tool = p_tool == active_tool ? SELECT : p_tool;
	sync_controls();
	emit_signal("tool_requested", active_tool);
}

void CaveEditorUI::toggle_live(bool p_enabled) {
	live_preview = p_enabled;
	emit_signal("live_changed", p_enabled);
}

void CaveEditorUI::toggle_cutaway(bool p_enabled) {
	cutaway = p_enabled;
	emit_signal("cutaway_changed", p_enabled);
}

void CaveEditorUI::request_rebuild() {
	emit_signal("generate_requested");
}

CavePillarProfileEditor::CavePillarProfileEditor() {
	VBoxContainer *body = memnew(VBoxContainer);
	add_child(body);
	set_bottom_editor(body);

	rows_container = memnew(VBoxContainer);
	body->add_child(rows_container);
	add = append_button(body, "Create Profile", "Start from the default waist or add a point between existing heights.");
	add->connect("pressed", callable_mp(this, &CavePillarProfileEditor::add_point));
	add_focusable(add);
}

PackedVector2Array CavePillarProfileEditor::read_profile() {
	Object *object = get_edited_object();
	return object != nullptr ? PackedVector2Array(object->get(get_edited_property())) : PackedVector2Array();
}

void CavePillarProfileEditor::_update_property() {
	const PackedVector2Array profile = read_profile();
	if (profile.size() != int64_t(rows.size())) {
		rebuild_rows(int(profile.size()));
	}
	for (int index = 0; index < profile.size(); ++index) {
		const Vector2 point = profile[index];
		rows[index].height->set_value_no_signal(point.x * 100.0);
		rows[index].radius->set_value_no_signal(point.y);
	}
	add->set_text(profile.is_empty() ? "Create Profile" : "Add Point");
	_set_read_only(is_read_only());
}

void CavePillarProfileEditor::_set_read_only(bool p_read_only) {
	add->set_disabled(p_read_only);
	for (const Row &row : rows) {
		row.height->set_editable(!p_read_only);
		row.radius->set_editable(!p_read_only);
		row.remove->set_disabled(p_read_only);
	}
}

void CavePillarProfileEditor::rebuild_rows(int p_count) {
	while (rows_container->get_child_count() > 0) {
		Node *child = rows_container->get_child(0);
		rows_container->remove_child(child);
		child->queue_free();
	}
	rows.clear();
	if (p_count == 0) {
		return;
	}

	HBoxContainer *headings = memnew(HBoxContainer);
	rows_container->add_child(headings);
	for (const char *heading : { "Height (%)", "Radius scale" }) {
		Label *label = memnew(Label);
		label->set_text(heading);
		label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		headings->add_child(label);
	}
	Control *spacer = memnew(Control);
	spacer->set_custom_minimum_size(Vector2(24, 0));
	headings->add_child(spacer);

	for (int index = 0; index < p_count; ++index) {
		HBoxContainer *line = memnew(HBoxContainer);
		rows_container->add_child(line);
		SpinBox *height = append_profile_field(line, 0.0, 100.0, 0.1, "Height from the base (0%) to the top (100%).");
		SpinBox *radius = append_profile_field(line, 0.05, 2.5, 0.01, "Multiplier on the pillar's base radius.");
		Button *remove = append_button(line, "-", "Remove this profile point.");
		remove->set_custom_minimum_size(Vector2(24, 0));
		height->connect("value_changed", callable_mp(this, &CavePillarProfileEditor::edit_point).bind(index, true));
		radius->connect("value_changed", callable_mp(this, &CavePillarProfileEditor::edit_point).bind(index, false));
		remove->connect("pressed", callable_mp(this, &CavePillarProfileEditor::remove_point).bind(index));
		rows.push_back({ height, radius, remove });
	}
}

void CavePillarProfileEditor::edit_point(double p_value, int p_index, bool p_height) {
	PackedVector2Array profile = read_profile();
	if (p_index < 0 || p_index >= profile.size()) {
		return;
	}
	Vector2 point = profile[p_index];
	if (p_height) {
		point.x = real_t(p_value / 100.0);
	} else {
		point.y = real_t(p_value);
	}
	profile.set(p_index, point);
	emit_changed(get_edited_property(), profile);
}

void CavePillarProfileEditor::remove_point(int p_index) {
	PackedVector2Array profile = read_profile();
	if (p_index >= 0 && p_index < profile.size()) {
		profile.remove_at(p_index);
		emit_changed(get_edited_property(), profile);
	}
}

void CavePillarProfileEditor::add_point() {
	const CaveSculpt *sculpt = Object::cast_to<CaveSculpt>(get_edited_object());
	if (sculpt == nullptr) {
		return;
	}
	PackedVector2Array profile = sculpt->get_pillar_profile();
	std::vector<Vector2> ordered = sculpt->get_rock_edit(Transform3D()).profile;
	if (ordered.empty()) {
		profile = PackedVector2Array();
		profile.append(Vector2(0.0, 1.0));
		profile.append(Vector2(0.5, sculpt->get_waist()));
		profile.append(Vector2(1.0, 1.0));
	} else {
		// Split the largest interval without changing the interpolated radius.
		Vector2 best_point(0.5, ordered.front().y);
		real_t widest = 0.0;
		Vector2 previous(0.0, ordered.front().y);
		ordered.push_back(Vector2(1.0, ordered.back().y));
		for (const Vector2 &point : ordered) {
			const real_t gap = point.x - previous.x;
			if (gap > widest) {
				widest = gap;
				best_point = (previous + point) * real_t(0.5);
			}
			previous = point;
		}
		int64_t index = 0;
		while (index < profile.size() && profile[index].x <= best_point.x) {
			++index;
		}
		profile.insert(index, best_point);
	}
	emit_changed(get_edited_property(), profile);
}

bool CaveSculptInspector::_can_handle(Object *p_object) const {
	return Object::cast_to<CaveSculpt>(p_object) != nullptr;
}

bool CaveSculptInspector::_parse_property(
		Object *, Variant::Type p_type, const String &p_name,
		PropertyHint, const String &, BitField<PropertyUsageFlags>, bool) {
	if (p_name == "pillar_profile" && p_type == Variant::PACKED_VECTOR2_ARRAY) {
		add_property_editor(p_name, memnew(CavePillarProfileEditor), false, "Height Profile");
		return true;
	}
	return false;
}

} // namespace godot
