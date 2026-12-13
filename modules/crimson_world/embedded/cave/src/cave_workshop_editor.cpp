#include "cave_workshop_editor.h"

#include "cave_editor_ui.h"
#include "cave_workshop.h"
#include "cave_workshop_brush.h"
#include "cave_workshop_gizmos.h"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/base_button.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/h_flow_container.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/margin_container.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/shortcut.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/v_separator.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <algorithm>
#include <cmath>

namespace godot {
namespace {

const Vector3 UP(0, 1, 0);
const Vector3 BRUSH_SIZE(2.4, 2.4, 2.4);
constexpr float WAYPOINT_LIFT = 0.10f;
constexpr char SELECT_HINT[] = "Select a point or brush to edit.";

bool navigation(const InputEventMouse &event) {
	const auto buttons = event.get_button_mask();
	return event.is_alt_pressed() || event.is_ctrl_pressed() || event.is_meta_pressed() ||
			event.is_shift_pressed() || buttons.has_flag(MOUSE_BUTTON_MASK_RIGHT) ||
			buttons.has_flag(MOUSE_BUTTON_MASK_MIDDLE);
}

bool top_view(const Camera3D &camera) {
	return camera.get_projection() == Camera3D::PROJECTION_ORTHOGONAL &&
			camera.get_camera_transform().basis.get_column(2).dot(UP) > 0.94f;
}

Button *button(Container *row, const char *name, const char *label, const char *hint, bool toggle = false) {
	auto *result = memnew(Button);
	result->set_name(name);
	result->set_text(label);
	result->set_tooltip_text(hint);
	result->set_focus_mode(Control::FOCUS_NONE);
	result->set_flat(true);
	result->set_toggle_mode(toggle);
	row->add_child(result);
	return result;
}

struct StockTools {
	BaseButton *select = nullptr;
	BaseButton *transform = nullptr;
};

StockTools get_stock_tools() {
	auto *editor = EditorInterface::get_singleton();
	SubViewport *viewport = editor ? editor->get_editor_viewport_3d(0) : nullptr;
	Node *spatial = viewport;
	while (spatial && !spatial->is_class("Node3DEditor")) {
		spatial = spatial->get_parent();
	}
	if (!spatial) {
		return {};
	}
	const auto settings = editor->get_editor_settings();
	if (settings.is_null()) {
		return {};
	}
	const Ref<Shortcut> select = settings->call("get_shortcut", "spatial_editor/tool_select");
	const std::array<Ref<Shortcut>, 4> transforms = {
		settings->call("get_shortcut", "spatial_editor/tool_move"),
		settings->call("get_shortcut", "spatial_editor/tool_rotate"),
		settings->call("get_shortcut", "spatial_editor/tool_scale"),
		settings->call("get_shortcut", "spatial_editor/tool_transform"),
	};
	StockTools result;
	const TypedArray<Node> buttons = spatial->find_children("*", "BaseButton", true, false);
	for (int i = 0; i < buttons.size(); ++i) {
		auto *candidate = Object::cast_to<BaseButton>(buttons[i]);
		if (!candidate || candidate->get_shortcut().is_null()) {
			continue;
		}
		const auto shortcut = candidate->get_shortcut();
		if (shortcut == select) {
			result.select = candidate;
		} else if (candidate->is_pressed() && std::find(transforms.begin(), transforms.end(), shortcut) != transforms.end()) {
			result.transform = candidate;
		}
	}
	return result;
}

MeshInstance3D *lines_for(CaveWorkshop &cave, uint64_t &id, const char *name) {
	if (auto *existing = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(id))) {
		return existing;
	}
	Ref<ImmediateMesh> mesh;
	mesh.instantiate();
	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	auto *instance = memnew(MeshInstance3D);
	instance->set_name(name);
	instance->set_mesh(mesh);
	instance->set_material_override(material);
	instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	cave.add_child(instance, false, Node::INTERNAL_MODE_BACK);
	id = instance->get_instance_id();
	return instance;
}

void hide_cursor(uint64_t id) {
	if (auto *cursor = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(id))) {
		cursor->hide();
	}
}

void clear_guide(uint64_t &id) {
	if (auto *guide = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(id))) {
		guide->hide();
		if (Node *parent = guide->get_parent()) {
			parent->remove_child(guide);
		}
		guide->queue_free();
	}
	id = 0;
}

void line(ImmediateMesh &mesh, const Vector3 &a, const Vector3 &b) {
	mesh.surface_add_vertex(a);
	mesh.surface_add_vertex(b);
}

void primitive_guide(ImmediateMesh &mesh, int shape) {
	const Vector3 half = BRUSH_SIZE * 0.5f;
	if (shape == CaveWorkshopBrush::BOX) {
		for (int corner = 0; corner < 8; ++corner) {
			const Vector3 a = half * Vector3((corner & 1) ? 1 : -1, (corner & 2) ? 1 : -1, (corner & 4) ? 1 : -1);
			for (int axis = 0; axis < 3; ++axis) {
				if (!(corner & (1 << axis))) {
					Vector3 b = a;
					b[axis] = half[axis];
					line(mesh, a, b);
				}
			}
		}
		return;
	}
	constexpr int STEPS = 32;
	const auto ring = [&](int axis, real_t offset) {
		for (int i = 0; i < STEPS; ++i) {
			const auto at = [&](int segment) {
				const real_t angle = segment * Math::TAU / STEPS;
				Vector3 p;
				p[axis] = offset;
				p[(axis + 1) % 3] = half[(axis + 1) % 3] * std::cos(angle);
				p[(axis + 2) % 3] = half[(axis + 2) % 3] * std::sin(angle);
				return p;
			};
			line(mesh, at(i), at(i + 1));
		}
	};
	if (shape == CaveWorkshopBrush::CYLINDER) {
		ring(1, -half.y);
		ring(1, half.y);
		for (const Vector3 &p : {Vector3(half.x, -half.y, 0), Vector3(-half.x, -half.y, 0),
					Vector3(0, -half.y, half.z), Vector3(0, -half.y, -half.z)}) {
			line(mesh, p, p + UP * BRUSH_SIZE.y);
		}
	} else {
		for (int axis = 0; axis < 3; ++axis) {
			ring(axis, 0);
		}
	}
}

} // namespace

CaveWorkshopEditor::~CaveWorkshopEditor() = default;

void CaveWorkshopEditor::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		setup();
	} else if (what == NOTIFICATION_EXIT_TREE) {
		teardown();
	} else if (what == NOTIFICATION_PROCESS && workshop_id != 0) {
		if (brush_edit != TRANSFORM) {
			auto *select = Object::cast_to<BaseButton>(ObjectDB::get_instance(native_select_id));
			if (select && !select->is_pressed()) {
				// A native transform command supersedes brush editing immediately.
				leave_brush_edit(false);
				refresh_toolbar();
			}
		}
		path_refresh -= get_process_delta_time();
		if (path_refresh <= 0.0) {
			update_path();
			path_refresh = 1.0 / 25.0;
		}
	}
}

void CaveWorkshopEditor::setup() {
	auto *editor = EditorInterface::get_singleton();
	if (!editor) {
		return;
	}
	set_input_event_forwarding_always_enabled();
	set_process_shortcut_input(true);
	gizmos.instantiate();
	add_node_3d_gizmo_plugin(gizmos);

	auto *bar = memnew(VBoxContainer);
	bar->set_name("CaveWorkshopToolbar");
	bar->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	bar->hide();
	auto *views = memnew(HFlowContainer);
	bar->add_child(views);
	full_cave = button(views, "WorkshopFullCave", "Full Cave", "Show the whole textured cave, including walls and roof.", true);
	full_cave->connect("pressed", callable_mp(this, &CaveWorkshopEditor::set_view).bind(false));
	cutaway = button(views, "WorkshopCutaway", "Roof Cutaway", "Open the roof to work on the cave from above.", true);
	cutaway->connect("pressed", callable_mp(this, &CaveWorkshopEditor::set_view).bind(true));
	auto *row = memnew(HFlowContainer);
	row->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	bar->add_child(row);
	tools[SELECT] = button(row, "WorkshopSelect", "Select", SELECT_HINT, true);
	tools[DRAW] = button(row, "WorkshopDraw", "Draw", "Draw a passage or branch from a point. Esc finishes.", true);
	tools[CUTTER] = button(row, "WorkshopCutter", "Cutter", "Place a volume that removes rock. Esc finishes.", true);
	tools[ADDER] = button(row, "WorkshopAdder", "Adder", "Place a volume that adds rock. Esc finishes.", true);
	for (int i = 0; i < int(tools.size()); ++i) {
		tools[i]->connect("pressed", callable_mp(this, &CaveWorkshopEditor::request_tool).bind(i));
	}
	auto *geometry = memnew(HFlowContainer);
	bar->add_child(geometry);
	shapes[CaveWorkshopBrush::SPHERE] = button(geometry, "WorkshopSphere", "Sphere", "Use a spherical brush.", true);
	shapes[CaveWorkshopBrush::BOX] = button(geometry, "WorkshopBox", "Box", "Use a box brush.", true);
	shapes[CaveWorkshopBrush::CYLINDER] = button(geometry, "WorkshopCylinder", "Cylinder", "Use a cylindrical brush.", true);
	for (int i = 0; i < int(shapes.size()); ++i) {
		shapes[i]->connect("pressed", callable_mp(this, &CaveWorkshopEditor::choose_shape).bind(i));
	}
	size_edit = button(geometry, "WorkshopEditSize", "Size", "Orange is width, gold is height, and blue is depth. Esc finishes.", true);
	size_edit->connect("pressed", callable_mp(this, &CaveWorkshopEditor::request_brush_edit).bind(int(SIZE)));
	profile_edit = button(geometry, "WorkshopEditProfile", "Profile", "Pick a section dot. Orange widens, blue deepens, and green shifts the ring.", true);
	profile_edit->connect("pressed", callable_mp(this, &CaveWorkshopEditor::request_brush_edit).bind(int(PROFILE)));
	add_section = button(geometry, "WorkshopAddSection", "+ Section", "Insert a draggable profile station in the selected brush.");
	add_section->connect("pressed", callable_mp(this, &CaveWorkshopEditor::add_profile_section));
	status = memnew(Label);
	status->set_name("WorkshopStatus");
	status->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	bar->add_child(status);
	toolbar = bar;
	toolbar_id = uint64_t(toolbar->get_instance_id());
	if (Control *host = cave_workspace_tools(this)) {
		host->add_child(toolbar);
		host->connect("visibility_changed", callable_mp(this, &CaveWorkshopEditor::selection_changed), CONNECT_DEFERRED);
	} else {
		add_control_to_container(CONTAINER_SPATIAL_EDITOR_MENU, toolbar);
		toolbar_menu_registered = true;
		const Node *holder = toolbar->get_parent();
		const auto *panel = holder ? Object::cast_to<PanelContainer>(holder->get_parent()) : nullptr;
		const auto *flow = panel ? Object::cast_to<HFlowContainer>(panel->get_parent()) : nullptr;
		const auto *stock_band = flow ? Object::cast_to<MarginContainer>(flow->get_parent()) : nullptr;
		auto *spatial = stock_band ? Object::cast_to<VBoxContainer>(stock_band->get_parent()) : nullptr;
		if (spatial && spatial->is_class("Node3DEditor")) {
			// The stock extension slot can shrink to zero when the built-in tools fill their row.
			remove_control_from_container(CONTAINER_SPATIAL_EDITOR_MENU, toolbar);
			toolbar_menu_registered = false;
			toolbar_band = memnew(MarginContainer);
			toolbar_band->set_name("CaveWorkshopToolbarBand");
			toolbar_band->set_theme_type_variation("MainToolBarMargin");
			toolbar_band->hide();
			spatial->add_child(toolbar_band);
			spatial->move_child(toolbar_band, stock_band->get_index() + 1);
			toolbar_band->add_child(toolbar);
		}
	}
	editor->get_selection()->connect("selection_changed", callable_mp(this, &CaveWorkshopEditor::selection_changed));
	connect("scene_changed", callable_mp(this, &CaveWorkshopEditor::scene_changed));
	callable_mp(this, &CaveWorkshopEditor::selection_changed).call_deferred();
}

void CaveWorkshopEditor::teardown() {
	if (!toolbar_id) {
		return;
	}
	if (auto *editor = EditorInterface::get_singleton()) {
		editor->get_selection()->disconnect("selection_changed", callable_mp(this, &CaveWorkshopEditor::selection_changed));
	}
	if (Control *host = cave_workspace_tools(this)) {
		host->disconnect("visibility_changed", callable_mp(this, &CaveWorkshopEditor::selection_changed));
	}
	disconnect("scene_changed", callable_mp(this, &CaveWorkshopEditor::scene_changed));
	if (auto *active = workshop()) {
		active->disconnect("preview_finished", callable_mp(this, &CaveWorkshopEditor::preview_finished));
		active->disconnect("preview_view_changed", callable_mp(this, &CaveWorkshopEditor::refresh_toolbar));
	}
	leave_brush_edit(true);
	clear_guide(path_id);
	clear_guide(cursor_id);
	toolbar = Object::cast_to<Control>(ObjectDB::get_instance(toolbar_id));
	if (toolbar) {
		if (toolbar_menu_registered) {
			remove_control_from_container(CONTAINER_SPATIAL_EDITOR_MENU, toolbar);
		}
		toolbar->queue_free();
	}
	toolbar = nullptr;
	toolbar_id = 0;
	if (toolbar_band) {
		toolbar_band->queue_free();
		toolbar_band = nullptr;
	}
	remove_node_3d_gizmo_plugin(gizmos);
	gizmos.unref();
}

CaveWorkshop *CaveWorkshopEditor::workshop_for(Object *object) {
	for (auto *node = Object::cast_to<Node>(object); node; node = node->get_parent()) {
		if (auto *active = Object::cast_to<CaveWorkshop>(node)) {
			return active;
		}
	}
	return nullptr;
}

CaveWorkshop *CaveWorkshopEditor::workshop() const {
	return Object::cast_to<CaveWorkshop>(ObjectDB::get_instance(workshop_id));
}

Node3D *CaveWorkshopEditor::selected() const {
	auto *node = Object::cast_to<Node3D>(ObjectDB::get_instance(selected_id));
	return node && node->is_inside_tree() && workshop_for(node) == workshop() ? node : nullptr;
}

CaveWorkshopPoint *CaveWorkshopEditor::anchor() const {
	auto *point = Object::cast_to<CaveWorkshopPoint>(ObjectDB::get_instance(anchor_id));
	return point && point->is_inside_tree() && workshop_for(point) == workshop() ? point : nullptr;
}

bool CaveWorkshopEditor::_handles(Object *object) const {
	return Object::cast_to<CaveWorkshop>(object) || Object::cast_to<CaveWorkshopPoint>(object) ||
			Object::cast_to<CaveWorkshopBrush>(object);
}

void CaveWorkshopEditor::_edit(Object *) {
	callable_mp(this, &CaveWorkshopEditor::selection_changed).call_deferred();
}

void CaveWorkshopEditor::_make_visible(bool) {
	callable_mp(this, &CaveWorkshopEditor::selection_changed).call_deferred();
}

void CaveWorkshopEditor::scene_changed(Node *) {
	selection_changed();
}

void CaveWorkshopEditor::selection_changed() {
	auto *editor = EditorInterface::get_singleton();
	if (!editor || !toolbar) {
		return;
	}
	Node *root = editor->get_edited_scene_root();
	const TypedArray<Node> selection = editor->get_selection()->get_selected_nodes();
	Node *target = selection.size() == 1 ? Object::cast_to<Node>(selection[0]) : nullptr;
	auto *active = workshop_for(target);
	const Control *host = cave_workspace_tools(this);
	if (!active || !root || (active != root && !root->is_ancestor_of(active))) {
		active = Object::cast_to<CaveWorkshop>(host ? cave_workspace_selected_cave(host) : root);
		target = nullptr;
	}
	if ((host && !host->is_visible()) || !root || (active && active != root && !root->is_ancestor_of(active))) {
		active = nullptr;
		target = nullptr;
	}
	const uint64_t next = active ? active->get_instance_id() : 0;
	const uint64_t next_selection = target ? target->get_instance_id() : 0;
	if (next != workshop_id || next_selection != selected_id) {
		gizmos->end_handle_gesture();
		leave_brush_edit(true);
	}
	if (next != workshop_id) {
		if (auto *previous = workshop()) {
			previous->disconnect("preview_finished", callable_mp(this, &CaveWorkshopEditor::preview_finished));
			previous->disconnect("preview_view_changed", callable_mp(this, &CaveWorkshopEditor::refresh_toolbar));
		}
		clear_guide(path_id);
		clear_guide(cursor_id);
		workshop_id = next;
		anchor_id = 0;
		tool = SELECT;
		message = String();
		if (active) {
			active->connect("preview_finished", callable_mp(this, &CaveWorkshopEditor::preview_finished));
			active->connect("preview_view_changed", callable_mp(this, &CaveWorkshopEditor::refresh_toolbar));
		}
	}
	selected_id = next_selection;
	gizmos->set_authoring_target(Object::cast_to<Node3D>(target));
	set_process(active != nullptr);
	update_path();
	refresh_toolbar();
}

void CaveWorkshopEditor::refresh_toolbar() {
	auto *active = workshop();
	toolbar = Object::cast_to<Control>(ObjectDB::get_instance(toolbar_id));
	if (!toolbar) {
		return;
	}
	if (toolbar_band) {
		toolbar_band->set_visible(active != nullptr && toolbar->get_parent() == toolbar_band);
	}
	toolbar->set_visible(active != nullptr);
	if (!active) {
		return;
	}
	for (int i = 0; i < int(tools.size()); ++i) {
		tools[i]->set_pressed_no_signal(i == tool);
	}
	const auto *brush = Object::cast_to<CaveWorkshopBrush>(selected());
	const bool placing = tool == CUTTER || tool == ADDER;
	const bool editing_selection = tool == SELECT && brush;
	for (int i = 0; i < int(shapes.size()); ++i) {
		shapes[i]->set_visible(placing || editing_selection);
		shapes[i]->set_pressed_no_signal(i == (placing ? placement_shape : (brush ? brush->get_shape() : -1)));
	}
	size_edit->set_visible(editing_selection);
	size_edit->set_pressed_no_signal(brush_edit == SIZE);
	profile_edit->set_visible(editing_selection);
	profile_edit->set_pressed_no_signal(brush_edit == PROFILE);
	add_section->set_visible(editing_selection && brush_edit == PROFILE);
	add_section->set_disabled(!brush || brush->get_sections().size() >= 12);
	full_cave->set_pressed_no_signal(!active->get_cutaway());
	cutaway->set_pressed_no_signal(active->get_cutaway());
	String text = message;
	if (text.is_empty()) {
		if (tool == DRAW) {
			text = anchor() ? String("Drawing from ") + String(anchor()->get_name()) + ". Esc to finish." :
					String("Click a point or the floor. Esc to finish.");
		} else if (placing) {
			text = "Click to place. Esc to edit.";
		} else if (brush_edit == SIZE) {
			text = "Drag the width, height, or depth grip. Esc to finish.";
		} else if (brush_edit == PROFILE) {
			text = "Pick a section dot, then drag its ring grips. Esc to finish.";
		} else if (brush) {
			text = "Move the brush, or choose Size or Profile.";
		} else if (Object::cast_to<CaveWorkshopPoint>(selected())) {
			text = "Drag the width and height grips.";
		} else {
			text = active->get_full_mesh().is_null() ? "Choose Draw to place your first passage point." : SELECT_HINT;
		}
	}
	status->set_text(text);
	status->set_tooltip_text(text);
}

void CaveWorkshopEditor::preview_finished(bool ok, const String &detail) {
	message = ok ? String() : detail;
	refresh_toolbar();
}

void CaveWorkshopEditor::request_tool(int next) {
	if (!workshop() || next < SELECT || next > ADDER) {
		return;
	}
	if (tool == SELECT) {
		if (next != SELECT) {
			leave_brush_edit(true);
		}
		tool = static_cast<Tool>(next);
		auto *point = Object::cast_to<CaveWorkshopPoint>(selected());
		anchor_id = point && tool == DRAW ? uint64_t(point->get_instance_id()) : 0;
		message = String();
	}
	refresh_toolbar();
}

void CaveWorkshopEditor::finish_tool() {
	leave_brush_edit(true);
	tool = SELECT;
	anchor_id = 0;
	message = String();
	hide_cursor(cursor_id);
	refresh_toolbar();
}

void CaveWorkshopEditor::choose_shape(int shape) {
	if (tool == CUTTER || tool == ADDER) {
		placement_shape = shape;
	} else if (auto *brush = Object::cast_to<CaveWorkshopBrush>(selected()); tool == SELECT && brush && shape != brush->get_shape()) {
		auto *undo = get_undo_redo();
		undo->create_action("Change Cave Brush Shape", UndoRedo::MERGE_DISABLE, brush);
		undo->add_do_property(brush, "shape", shape);
		undo->add_undo_property(brush, "shape", brush->get_shape());
		undo->commit_action();
	}
	refresh_toolbar();
}

void CaveWorkshopEditor::request_brush_edit(int editing) {
	auto *brush = Object::cast_to<CaveWorkshopBrush>(selected());
	if (!brush || tool != SELECT || (editing != SIZE && editing != PROFILE)) {
		refresh_toolbar();
		return;
	}
	if (brush_edit == editing) {
		leave_brush_edit(true);
	} else {
		if (brush_edit == TRANSFORM) {
			const StockTools stock = get_stock_tools();
			native_select_id = stock.select ? uint64_t(stock.select->get_instance_id()) : 0;
			previous_transform_id = stock.transform ? uint64_t(stock.transform->get_instance_id()) : 0;
			if (stock.select && !stock.select->is_pressed()) {
				stock.select->emit_signal("pressed");
			}
		}
		brush_edit = static_cast<BrushEdit>(editing);
		gizmos->set_brush_mode(brush, brush_edit == SIZE ? CaveWorkshopGizmos::SIZE : CaveWorkshopGizmos::PROFILE);
	}
	refresh_toolbar();
}

void CaveWorkshopEditor::leave_brush_edit(bool restore_tool) {
	if (brush_edit == TRANSFORM) {
		return;
	}
	brush_edit = TRANSFORM;
	gizmos->set_brush_mode(nullptr, CaveWorkshopGizmos::TRANSFORM);
	auto *select = Object::cast_to<BaseButton>(ObjectDB::get_instance(native_select_id));
	auto *previous = Object::cast_to<BaseButton>(ObjectDB::get_instance(previous_transform_id));
	if (restore_tool && select && select->is_pressed() && previous) {
		previous->emit_signal("pressed");
	}
	native_select_id = 0;
	previous_transform_id = 0;
}

void CaveWorkshopEditor::add_profile_section() {
	auto *brush = Object::cast_to<CaveWorkshopBrush>(selected());
	if (!brush || tool != SELECT || brush_edit != PROFILE) {
		return;
	}
	const auto original = brush->get_sections();
	const auto original_centers = brush->get_centers();
	if (original.size() >= 12) {
		return;
	}
	// Insert midway through the largest gap and interpolate its old profile.
	int insert_at = 0;
	real_t maximum = 0;
	real_t station = 0.5f;
	real_t from = 0;
	for (int i = 0; i <= original.size(); ++i) {
		const real_t end = i == original.size() ? 1.0 : original[i].x;
		if (end - from > maximum) {
			maximum = end - from;
			station = (from + end) * 0.5;
			insert_at = i;
		}
		from = end;
	}
	Vector2 scales(1, 1), center;
	if (!original.is_empty()) {
		const int previous = std::max(0, insert_at - 1);
		const int next = std::min(insert_at, int(original.size()) - 1);
		const Vector3 a = original[previous];
		const Vector3 b = original[next];
		const real_t weight = previous == next ? 0 : (station - a.x) / (b.x - a.x);
		scales = Vector2(a.y, a.z).lerp(Vector2(b.y, b.z), weight);
		if (original_centers.size() == original.size()) {
			center = original_centers[previous].lerp(original_centers[next], weight);
		}
	}
	PackedVector3Array sections = original;
	PackedVector2Array centers = original_centers;
	centers.resize(original.size());
	sections.insert(insert_at, Vector3(station, scales.x, scales.y));
	centers.insert(insert_at, center);
	auto *undo = get_undo_redo();
	undo->create_action("Insert Cave Brush Section", UndoRedo::MERGE_DISABLE, brush);
	undo->add_do_method(brush, "set_profile", sections, centers);
	undo->add_undo_method(brush, "set_profile", original, original_centers);
	undo->commit_action();
	gizmos->set_brush_mode(brush, CaveWorkshopGizmos::PROFILE, insert_at);
	refresh_toolbar();
}

void CaveWorkshopEditor::set_view(bool roof_cutaway) {
	if (auto *active = workshop()) {
		active->set_cutaway(roof_cutaway);
	}
	refresh_toolbar();
}

void CaveWorkshopEditor::select_node(Node3D *item) {
	auto *editor = EditorInterface::get_singleton();
	auto *selection = editor->get_selection();
	selection->clear();
	selection->add_node(item);
	editor->edit_node(item);
	selection_changed();
}

void CaveWorkshopEditor::update_path() {
	auto *active = workshop();
	if (!active || !active->is_inside_tree()) {
		return;
	}
	auto *guide = lines_for(*active, path_id, "_CaveWorkshopPath");
	const Ref<ImmediateMesh> mesh = guide->get_mesh();
	mesh->clear_surfaces();
	bool have_segment = false;
	for (int i = 0; i < active->get_child_count(); ++i) {
		auto *point = Object::cast_to<CaveWorkshopPoint>(active->get_child(i));
		if (!point || point->get_previous().is_empty()) {
			continue;
		}
		auto *previous = Object::cast_to<CaveWorkshopPoint>(point->get_node_or_null(point->get_previous()));
		if (!previous || previous == point || workshop_for(previous) != active) {
			continue;
		}
		if (!have_segment) {
			mesh->surface_begin(Mesh::PRIMITIVE_LINES);
			have_segment = true;
		}
		mesh->surface_set_color(previous == anchor() || point == selected() ? Color(1.0, 0.57, 0.20, 0.8) :
				Color(0.64, 0.83, 0.87, 0.49));
		line(*mesh.ptr(), active->to_local(previous->get_global_position()) + UP * WAYPOINT_LIFT,
				active->to_local(point->get_global_position()) + UP * WAYPOINT_LIFT);
	}
	if (have_segment) {
		mesh->surface_end();
	}
}

bool CaveWorkshopEditor::placement_at(Camera3D &camera, const Vector2 &screen, Vector3 &position) const {
	auto *active = workshop();
	if (!active) {
		return false;
	}
	const Transform3D inverse = active->get_global_transform().affine_inverse();
	const Vector3 origin = inverse.xform(camera.project_ray_origin(screen));
	const Vector3 direction = inverse.basis.xform(camera.project_ray_normal(screen)).normalized();
	const bool placing_brush = tool == CUTTER || tool == ADDER;
	if (!top_view(camera)) {
		const Dictionary hit = active->pick_surface(origin, direction);
		if (!hit.is_empty()) {
			const Vector3 normal = hit.get("normal", UP);
			if (placing_brush || normal.dot(UP) > 0.26f) {
				position = hit["position"];
				if (placing_brush && tool == ADDER) {
					position += normal * (BRUSH_SIZE.y * 0.22f);
				}
				return true;
			}
		}
	}
	auto *floor_point = anchor() ? anchor() : Object::cast_to<CaveWorkshopPoint>(selected());
	if (!floor_point && tool == DRAW) {
		// Start a new passage at the painted landscape when the cave has no floor to pick yet.
		Node *parent = active->get_parent();
		if (parent) {
			for (int i = 0; i < parent->get_child_count(); i++) {
				Node *terrain = parent->get_child(i);
				if (!terrain->has_method("pick_surface")) {
					continue;
				}
				const Variant hit = terrain->call("pick_surface", camera.project_ray_origin(screen), camera.project_ray_normal(screen));
				if (hit.get_type() == Variant::VECTOR3) {
					position = inverse.xform(Vector3(hit));
					return position.is_finite();
				}
			}
		}
	}
	const real_t elevation = (floor_point ? active->to_local(floor_point->get_global_position()).y : 0.0) +
			(placing_brush ? BRUSH_SIZE.y * 0.5 : 0.0);
	if (std::abs(direction.y) < 0.00001) {
		return false;
	}
	const real_t distance = (elevation - origin.y) / direction.y;
	position = origin + direction * distance;
	return distance >= 0 && position.is_finite();
}

CaveWorkshopPoint *CaveWorkshopEditor::pick_point(Camera3D &camera, const Vector2 &screen) const {
	auto *active = workshop();
	CaveWorkshopPoint *best = nullptr;
	real_t best_distance = 12 * 12;
	const auto *from = anchor();
	for (int i = 0; i < active->get_child_count(); ++i) {
		auto *point = Object::cast_to<CaveWorkshopPoint>(active->get_child(i));
		if (!point || (from && top_view(camera) && std::abs(point->get_position().y - from->get_position().y) > 0.7)) {
			continue;
		}
		const Vector3 world = point->get_global_position() + UP * WAYPOINT_LIFT;
		if (camera.is_position_behind(world)) {
			continue;
		}
		const real_t distance = camera.unproject_position(world).distance_squared_to(screen);
		if (distance < best_distance) {
			best = point;
			best_distance = distance;
		}
	}
	return best;
}

void CaveWorkshopEditor::update_cursor(Camera3D *camera, const Vector2 &screen) {
	auto *active = workshop();
	Vector3 at;
	if ((tool != ADDER && tool != CUTTER && tool != DRAW) || !active || !camera || !placement_at(*camera, screen, at)) {
		hide_cursor(cursor_id);
		return;
	}
	auto *guide = lines_for(*active, cursor_id, "_CaveWorkshopPlacement");
	const Ref<ImmediateMesh> mesh = guide->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES);
	if (tool == DRAW) {
		mesh->surface_set_color(Color(1.0, 0.63, 0.26, 0.65));
		if (auto *from = anchor()) {
			line(*mesh.ptr(), active->to_local(from->get_global_position()) - at + UP * WAYPOINT_LIFT, UP * WAYPOINT_LIFT);
		}
		line(*mesh.ptr(), Vector3(-.23, WAYPOINT_LIFT, 0), Vector3(.23, WAYPOINT_LIFT, 0));
		line(*mesh.ptr(), Vector3(0, WAYPOINT_LIFT, -.23), Vector3(0, WAYPOINT_LIFT, .23));
	} else {
		mesh->surface_set_color(tool == ADDER ? Color(.53, .87, .71, .7) : Color(.62, .78, 1.0, .7));
		primitive_guide(*mesh.ptr(), placement_shape);
	}
	mesh->surface_end();
	guide->set_position(at);
	guide->show();
}

void CaveWorkshopEditor::add_node(Node3D *node, const String &action) {
	auto *active = workshop();
	Node *owner = EditorInterface::get_singleton()->get_edited_scene_root();
	auto *undo = get_undo_redo();
	undo->create_action(action, UndoRedo::MERGE_DISABLE, active);
	undo->add_do_method(active, "add_child", node, true);
	undo->add_do_method(node, "set_owner", owner);
	undo->add_do_reference(node);
	undo->add_undo_method(active, "remove_child", node);
	undo->commit_action();
	select_node(node);
}

void CaveWorkshopEditor::draw_at(Camera3D &camera, const Vector2 &screen) {
	if (auto *existing = pick_point(camera, screen)) {
		anchor_id = existing->get_instance_id();
		message = String();
		select_node(existing);
		return;
	}
	Vector3 at;
	if (!placement_at(camera, screen, at)) {
		message = "Click the floor, or draw from Top view.";
		refresh_toolbar();
		return;
	}
	auto *from = anchor();
	if (from) {
		const Vector3 delta = at - workshop()->to_local(from->get_global_position());
		if (Vector2(delta.x, delta.z).length_squared() < 0.45f * 0.45f) {
			return;
		}
	}
	auto *point = memnew(CaveWorkshopPoint);
	point->set_name("Point");
	point->set_position(at);
	if (from) {
		point->set_previous(NodePath(String("../") + String(from->get_name())));
		point->set_width(from->get_width());
		point->set_height(from->get_height());
	}
	anchor_id = point->get_instance_id();
	message = String();
	add_node(point, "Draw Cave Workshop Point");
}

void CaveWorkshopEditor::place_brush(Camera3D &camera, const Vector2 &screen) {
	Vector3 at;
	if (!placement_at(camera, screen, at)) {
		message = "Click the cave surface, or place the brush from Top view.";
		refresh_toolbar();
		return;
	}
	auto *brush = tool == CUTTER ? static_cast<CaveWorkshopBrush *>(memnew(CaveCutter)) :
			static_cast<CaveWorkshopBrush *>(memnew(CaveAdder));
	brush->set_name(tool == CUTTER ? "Cutter" : "Adder");
	brush->set_position(at);
	brush->set_shape(placement_shape);
	brush->set_size(BRUSH_SIZE);
	message = String();
	add_node(brush, tool == CUTTER ? "Place Cave Cutter" : "Place Cave Adder");
}

void CaveWorkshopEditor::_shortcut_input(const Ref<InputEvent> &event) {
	const Control *host = cave_workspace_tools(this);
	if (host && !host->is_visible()) {
		return;
	}
	const Ref<InputEventKey> key = event;
	if ((tool != SELECT || brush_edit != TRANSFORM) && !gizmos->is_drag_active() && key.is_valid() &&
			key->is_pressed() && !key->is_echo() && key->get_keycode() == KEY_ESCAPE) {
		finish_tool();
		get_viewport()->set_input_as_handled();
	}
}

int32_t CaveWorkshopEditor::_forward_3d_gui_input(Camera3D *camera, const Ref<InputEvent> &event) {
	const Control *host = cave_workspace_tools(this);
	if (host && !host->is_visible()) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (const Ref<InputEventKey> key = event; (tool != SELECT || brush_edit != TRANSFORM) &&
			!gizmos->is_drag_active() && key.is_valid() && key->is_pressed() && !key->is_echo() &&
			key->get_keycode() == KEY_ESCAPE) {
		finish_tool();
		return AFTER_GUI_INPUT_STOP;
	}
	// Native Godot selection and transform handle dispatch own Select entirely.
	if (tool == SELECT || !camera || !workshop()) {
		if (const Ref<InputEventMouseButton> release = event; gizmos.is_valid() && release.is_valid() &&
				!release->is_pressed() && release->get_button_index() == MOUSE_BUTTON_LEFT) {
			gizmos->end_handle_gesture();
		}
		return AFTER_GUI_INPUT_PASS;
	}
	if (const Ref<InputEventMouseMotion> motion = event; motion.is_valid()) {
		if (!navigation(*motion.ptr()) && motion->get_button_mask() == 0) {
			update_cursor(camera, motion->get_position());
		}
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> mouse = event;
	if (mouse.is_null() || mouse->get_button_index() != MOUSE_BUTTON_LEFT || navigation(*mouse.ptr())) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (mouse->is_pressed()) {
		if (tool == DRAW) {
			draw_at(*camera, mouse->get_position());
		} else {
			place_brush(*camera, mouse->get_position());
		}
	}
	return AFTER_GUI_INPUT_STOP;
}

} // namespace godot
