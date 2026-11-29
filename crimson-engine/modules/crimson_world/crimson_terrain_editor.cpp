#include "crimson_terrain_editor.h"
#include "crimson_landscape_spline_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_landscape_brush_settings.h"
#include "crimson_river.h"
#include "crimson_river_gizmo_plugin.h"
#include "crimson_terrain.h"
#include "crimson_terrain_auto_material.h"
#include "crimson_terrain_cave_editor.h"
#include "crimson_terrain_river_editor.h"
#include "crimson_terrain_ground_material.h"

#include "scene/resources/3d/legacy_specular_material_3d.h"
#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/io/resource_loader.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/os/os.h"
#include "editor/docks/editor_dock.h"
#include "editor/docks/editor_dock_manager.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_string_names.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/inspector/editor_resource_picker.h"
#include "editor/inspector/editor_resource_preview.h"
#include "editor/plugins/editor_plugin_list.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/check_box.h"
#include "scene/gui/color_rect.h"
#include "scene/gui/dialogs.h"
#include "scene/gui/flow_container.h"
#include "scene/gui/foldable_container.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/line_edit.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/separator.h"
#include "scene/gui/slider.h"
#include "scene/gui/spin_box.h"
#include "scene/gui/tab_container.h"
#include "scene/gui/texture_rect.h"
#include "scene/main/viewport.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "scene/resources/style_box_flat.h"
#include "scene/resources/texture.h"

namespace {
constexpr int MAX_STROKE_STAMPS = 16;
constexpr int BRUSH_RING_SEGMENTS = 48;
constexpr double BRUSH_WHEEL_STEP = 0.1;
constexpr real_t LANDSCAPE_UNIT_METRES = real_t(0.01);
constexpr double LANDSCAPE_UNITS_PER_METRE = 100.0;
constexpr double FLATTEN_SLIDER_EXPONENT = 5.0;
constexpr double LANDSCAPE_BRUSH_SIZE_DEFAULT = 2048.0;
constexpr real_t LANDSCAPE_STATIONARY_DELAY = real_t(0.25);
constexpr real_t FOLIAGE_SINGLE_PREVIEW_RADIUS = 0.45;
constexpr int PAINT_TOOL_VISIBILITY = 4;
constexpr int PAINT_TOOL_REGION_SELECTION = 5;

Color terrain_editor_color(const StringName &p_name) {
	return EditorNode::get_singleton()->get_editor_theme()->get_color(p_name, EditorStringName(Editor));
}

Ref<Texture2D> terrain_editor_icon(const StringName &p_name) {
	return EditorNode::get_singleton()->get_editor_theme()->get_icon(p_name, EditorStringName(EditorIcons));
}

Ref<StyleBoxFlat> terrain_panel_style(const Color &p_background, const Color &p_border, float p_margin) {
	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(p_background);
	style->set_border_width_all(MAX(1, Math::round(EDSCALE)));
	style->set_border_color(p_border);
	style->set_corner_radius_all(Math::round(5 * EDSCALE));
	style->set_content_margin_all(Math::round(p_margin * EDSCALE));
	return style;
}

void style_terrain_toggle(Button *p_button, const Color &p_accent, bool p_style_idle = false) {
	const Color base = terrain_editor_color(SNAME("dark_color_2"));
	const Color border = terrain_editor_color(SNAME("contrast_color_1"));
	const Ref<StyleBoxFlat> pressed = terrain_panel_style(p_accent, p_accent, 4.0f);
	const Color hover_color = p_accent.lerp(Color(1, 1, 1), 0.12f);
	const Ref<StyleBoxFlat> hover_pressed = terrain_panel_style(hover_color, hover_color, 4.0f);
	const auto text_on = [](const Color &p_background) {
		return p_background.srgb_to_linear().get_luminance() >= 0.179f ? Color(0, 0, 0) : Color(1, 1, 1);
	};
	p_button->add_theme_style_override(SNAME("pressed"), pressed);
	p_button->add_theme_style_override(SNAME("pressed_mirrored"), pressed);
	p_button->add_theme_style_override(SNAME("hover_pressed"), hover_pressed);
	p_button->add_theme_style_override(SNAME("hover_pressed_mirrored"), hover_pressed);
	p_button->add_theme_color_override(SNAME("font_pressed_color"), text_on(p_accent));
	p_button->add_theme_color_override(SNAME("font_hover_pressed_color"), text_on(hover_color));
	p_button->add_theme_color_override(SNAME("icon_pressed_color"), text_on(p_accent));
	p_button->add_theme_color_override(SNAME("icon_hover_pressed_color"), text_on(hover_color));
	if (p_style_idle) {
		const Ref<StyleBoxFlat> normal = terrain_panel_style(base, border, 4.0f);
		const Ref<StyleBoxFlat> hover = terrain_panel_style(base.lerp(p_accent, 0.14f), border, 4.0f);
		p_button->add_theme_style_override(SNAME("normal"), normal);
		p_button->add_theme_style_override(SNAME("normal_mirrored"), normal);
		p_button->add_theme_style_override(SNAME("hover"), hover);
		p_button->add_theme_style_override(SNAME("hover_mirrored"), hover);
	}
}

void add_section_title(VBoxContainer *p_parent, const String &p_title) {
	Label *title = memnew(Label);
	title->set_text(p_title);
	title->set_theme_type_variation(SNAME("HeaderSmall"));
	p_parent->add_child(title);
}

VBoxContainer *add_terrain_section(VBoxContainer *p_parent, const String &p_title) {
	PanelContainer *panel = memnew(PanelContainer);
	panel->add_theme_style_override(SNAME("panel"), terrain_panel_style(terrain_editor_color(SNAME("dark_color_2")), terrain_editor_color(SNAME("contrast_color_1")), 8.0f));
	p_parent->add_child(panel);

	VBoxContainer *section = memnew(VBoxContainer);
	section->add_theme_constant_override(SNAME("separation"), Math::round(6 * EDSCALE));
	panel->add_child(section);
	add_section_title(section, p_title);
	return section;
}

VBoxContainer *add_terrain_foldout(VBoxContainer *p_parent, const StringName &p_name, const String &p_title) {
	FoldableContainer *foldout = memnew(FoldableContainer);
	foldout->set_name(p_name);
	foldout->set_title(p_title);
	foldout->set_title_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	foldout->set_folded(true);
	p_parent->add_child(foldout);

	VBoxContainer *content = memnew(VBoxContainer);
	content->add_theme_constant_override(SNAME("separation"), Math::round(6 * EDSCALE));
	foldout->add_child(content);
	return content;
}

VBoxContainer *add_scroll_tab(TabContainer *p_tabs, const StringName &p_name, const String &p_title) {
	ScrollContainer *scroll = memnew(ScrollContainer);
	scroll->set_name(p_name);
	scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	scroll->set_follow_focus(true);
	p_tabs->add_child(scroll);
	p_tabs->set_tab_title(p_tabs->get_tab_count() - 1, p_title);

	MarginContainer *inset = memnew(MarginContainer);
	inset->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	for (const StringName &margin : { SNAME("margin_left"), SNAME("margin_top"), SNAME("margin_right"), SNAME("margin_bottom") }) {
		inset->add_theme_constant_override(margin, Math::round(8 * EDSCALE));
	}
	scroll->add_child(inset);
	VBoxContainer *content = memnew(VBoxContainer);
	content->add_theme_constant_override(SNAME("separation"), Math::round(8 * EDSCALE));
	inset->add_child(content);
	return content;
}

void add_field_label(GridContainer *p_grid, const String &p_label) {
	Label *label = memnew(Label(p_label));
	label->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	label->set_tooltip_text(p_label);
	label->set_custom_minimum_size(Vector2(92 * EDSCALE, 0));
	p_grid->add_child(label);
}

SpinBox *make_terrain_number(const String &p_label, const StringName &p_name, double p_min, double p_max, double p_step, double p_value) {
	SpinBox *number = memnew(SpinBox);
	number->set_name(p_name);
	number->set_min(p_min);
	number->set_max(p_max);
	number->set_step(p_step);
	number->set_value(p_value);
	number->set_accessibility_name(p_label);
	number->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	return number;
}

SpinBox *add_terrain_control(GridContainer *p_grid, const String &p_label, const StringName &p_name, double p_min, double p_max, double p_step, double p_value) {
	add_field_label(p_grid, p_label);
	SpinBox *number = make_terrain_number(p_label, p_name, p_min, p_max, p_step, p_value);
	p_grid->add_child(number);
	return number;
}

void sync_landscape_slider(double p_value, HSlider *p_slider, double p_min, double p_max, double p_exponent) {
	const double fraction = p_max > p_min ? CLAMP(Math::inverse_lerp(p_min, p_max, p_value), 0.0, 1.0) : 0.0;
	p_slider->set_value_no_signal(1.0 - Math::pow(1.0 - fraction, p_exponent));
}

void set_landscape_slider_value(double p_fraction, SpinBox *p_number, double p_min, double p_max, double p_exponent) {
	const double fraction = 1.0 - Math::pow(1.0 - p_fraction, 1.0 / p_exponent);
	p_number->set_value(Math::lerp(p_min, p_max, fraction));
}

Pair<SpinBox *, HSlider *> make_landscape_numeric_control(GridContainer *p_grid, const String &p_label, const StringName &p_name,
		double p_min, double p_max, double p_value, double p_step) {
	add_field_label(p_grid, p_label);
	HBoxContainer *field = memnew(HBoxContainer);
	field->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	p_grid->add_child(field);

	SpinBox *number = make_terrain_number(p_label, p_name, p_min, p_max, p_step, p_value);
	number->set_h_size_flags(Control::SIZE_FILL);
	number->set_custom_minimum_size(Vector2(92 * EDSCALE, 0));
	field->add_child(number);

	HSlider *slider = memnew(HSlider);
	slider->set_name(StringName(String(p_name) + "Slider"));
	slider->set_accessibility_name(p_label);
	slider->set_min(0.0);
	slider->set_max(1.0);
	slider->set_step(0.001);
	slider->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	field->add_child(slider);
	return { number, slider };
}

SpinBox *add_landscape_numeric_control(GridContainer *p_grid, const String &p_label, const StringName &p_name, double p_min, double p_typed_max, double p_slider_max, double p_value, double p_exponent = 1.0,
		double p_slider_min = -Math::INF, double p_step = 0.01) {
	const auto [number, slider] = make_landscape_numeric_control(p_grid, p_label, p_name, p_min, p_typed_max, p_value, p_step);
	const double slider_min = MAX(p_min, p_slider_min);
	sync_landscape_slider(p_value, slider, slider_min, p_slider_max, p_exponent);
	number->connect(SNAME("value_changed"), callable_mp_static(&sync_landscape_slider).bind(slider, slider_min, p_slider_max, p_exponent));
	slider->connect(SNAME("value_changed"), callable_mp_static(&set_landscape_slider_value).bind(number, slider_min, p_slider_max, p_exponent));
	return number;
}

struct FlattenSliderRange {
	double minimum;
	double maximum;
	double neutral_fraction = -1.0;

	double curve(double p_fraction, double p_exponent) const {
		if (neutral_fraction > 0.0 && neutral_fraction < 1.0) {
			if (p_fraction <= neutral_fraction) {
				return neutral_fraction * Math::pow(p_fraction / neutral_fraction, p_exponent);
			}
			const double right_fraction = (p_fraction - neutral_fraction) / (1.0 - neutral_fraction);
			return 1.0 - (1.0 - neutral_fraction) * Math::pow(1.0 - right_fraction, p_exponent);
		}
		return 1.0 - Math::pow(1.0 - p_fraction, p_exponent);
	}
};

FlattenSliderRange get_flatten_slider_range(const CrimsonTerrain *p_terrain, bool p_interval) {
	const Transform3D world = p_terrain && p_terrain->is_inside_tree() ? p_terrain->get_global_transform() : Transform3D();
	const double endpoint_a = double(world.xform(Vector3(0.0, -256.0, 0.0)).y) * LANDSCAPE_UNITS_PER_METRE;
	const double endpoint_b = double(world.xform(Vector3(0.0, 255.9921875, 0.0)).y) * LANDSCAPE_UNITS_PER_METRE;
	const double minimum = MIN(endpoint_a, endpoint_b);
	const double maximum = MAX(endpoint_a, endpoint_b);
	if (p_interval) {
		return { 1.0, MAX(maximum - minimum, 1.0) };
	}
	const double neutral = double(world.origin.y) * LANDSCAPE_UNITS_PER_METRE;
	return { minimum, maximum, maximum > minimum ? Math::inverse_lerp(minimum, maximum, neutral) : -1.0 };
}

SpinBox *add_landscape_brush_size(GridContainer *p_grid, const StringName &p_name) {
	const CrimsonLandscapeBrushSettings::SizeLimits limits = CrimsonLandscapeBrushSettings::get_size_limits();
	SpinBox *number = add_landscape_numeric_control(p_grid, TTRC("Brush Size"), p_name, 1.0, limits.typed_max,
			limits.slider_max, LANDSCAPE_BRUSH_SIZE_DEFAULT, 3.0);
	number->set_meta(SNAME("landscape_brush_slider_max"), limits.slider_max);
	number->set_custom_arrow_step(1.0);
	const String help = vformat(TTRC("Radius of the brush. A size of 100 covers a one-metre radius. The slider goes up to %s, and you can type a size up to %s."),
			String::num(limits.slider_max), String::num(limits.typed_max));
	number->set_tooltip_text(help);
	Object::cast_to<Control>(number->get_parent())->set_tooltip_text(help);
	return number;
}

void change_landscape_brush_setting(SpinBox *p_number, bool p_increase, double p_minimum_step, double p_min, double p_max, double p_steps = 1.0) {
	const double value = p_number->get_value();
	const double step = MAX(value * 0.05, p_minimum_step) * p_steps;
	p_number->set_value(CLAMP(value + (p_increase ? step : -step), p_min, p_max));
}

void change_landscape_brush_size(SpinBox *p_number, bool p_increase) {
	const double slider_max = p_number->get_meta(SNAME("landscape_brush_slider_max"), p_number->get_max());
	change_landscape_brush_setting(p_number, p_increase, 1.0, MIN(10.0, slider_max), slider_max);
}

OptionButton *add_terrain_option(GridContainer *p_parent, const String &p_label, const StringName &p_name, const Vector<String> &p_choices) {
	add_field_label(p_parent, p_label);
	OptionButton *control = memnew(OptionButton);
	control->set_name(p_name);
	control->set_fit_to_longest_item(false);
	control->set_clip_text(true);
	control->set_accessibility_name(p_label);
	control->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	for (const String &choice : p_choices) {
		control->add_item(choice);
	}
	p_parent->add_child(control);
	return control;
}

CheckBox *add_terrain_checkbox(GridContainer *p_parent, const String &p_label, const StringName &p_name, const String &p_help, bool p_default = false) {
	add_field_label(p_parent, p_label);
	CheckBox *checkbox = memnew(CheckBox);
	checkbox->set_name(p_name);
	checkbox->set_accessibility_name(p_label);
	checkbox->set_tooltip_text(p_help);
	checkbox->set_pressed_no_signal(p_default);
	p_parent->add_child(checkbox);
	return checkbox;
}

// A selected cave or river can be a sibling of an existing terrain under the world.
CrimsonTerrain *find_editable_terrain(Node *p_branch) {
	if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(p_branch)) {
		return terrain;
	}
	if (StreamingWorld *world = Object::cast_to<StreamingWorld>(p_branch)) {
		if (CrimsonTerrain *terrain = world->get_heightfield_terrain()) {
			return terrain;
		}
	}
	for (int i = 0; i < p_branch->get_child_count(); i++) {
		if (CrimsonTerrain *terrain = find_editable_terrain(p_branch->get_child(i))) {
			return terrain;
		}
	}
	return nullptr;
}

void show_terrain_control(Control *p_control, bool p_visible) {
	Control *label = Object::cast_to<Control>(p_control->get_parent()->get_child(p_control->get_index() - 1));
	if (label) {
		label->set_visible(p_visible);
	}
	p_control->set_visible(p_visible);
}

void show_landscape_numeric_control(SpinBox *p_control, bool p_visible) {
	show_terrain_control(Object::cast_to<Control>(p_control->get_parent()), p_visible);
}

void set_landscape_numeric_editable(SpinBox *p_control, bool p_editable) {
	p_control->set_editable(p_editable);
	if (HSlider *slider = Object::cast_to<HSlider>(p_control->get_parent()->get_child(1))) {
		slider->set_editable(p_editable);
	}
}
} // namespace

void CrimsonTerrainEditorPlugin::_build_create_controls(Control *p_parent) {
	create_controls = memnew(VBoxContainer);
	create_controls->add_theme_constant_override(SNAME("separation"), Math::round(8 * EDSCALE));
	p_parent->add_child(create_controls);
	add_section_title(create_controls, TTRC("New Landscape"));
	_build_new_landscape_import(create_controls);

	GridContainer *dimensions = memnew(GridContainer);
	dimensions->set_columns(2);
	create_controls->add_child(dimensions);
	new_section_quads = add_terrain_option(dimensions, TTRC("Quads"), SNAME("TerrainSectionSize"), {});
	for (int size : { 7, 15, 31, 63, 127, 255 }) {
		new_section_quads->add_item(vformat(TTR("%d x %d Quads"), size, size), size);
	}
	new_section_quads->select(new_section_quads->get_item_index(63));
	new_section_quads->set_tooltip_text(TTR("Number of quads along each side of a section."));
	new_sections_per_component = add_terrain_option(dimensions, TTRC("Sections"), SNAME("TerrainSectionsPerComponent"), {});
	new_sections_per_component->add_item(TTR("1 Section"), 1);
	new_sections_per_component->add_item(TTR("2 x 2 Sections"), 2);
	new_sections_per_component->set_tooltip_text(TTR("Sections subdivide a component for landscape LOD."));
	cells_x = add_terrain_control(dimensions, TTRC("Count X"), SNAME("TerrainCellsX"), 1, CrimsonTerrain::MAX_CELLS_PER_AXIS, 1, 8);
	cells_x->set_tooltip_text(TTR("Number of landscape components along the X axis."));
	cells_z = add_terrain_control(dimensions, TTRC("Count Z"), SNAME("TerrainCellsZ"), 1, CrimsonTerrain::MAX_CELLS_PER_AXIS, 1, 8);
	cells_z->set_tooltip_text(TTR("Number of landscape components along the Z axis."));
	new_horizontal_scale = add_terrain_control(dimensions, TTRC("Scale X"), SNAME("TerrainHorizontalScale"), 0.1, 1000, 0.01, 100);
	new_horizontal_scale->set_tooltip_text(TTR("A scale of 100 gives one metre between samples. Streaming components use this scale on both horizontal axes."));
	new_horizontal_scale_z = add_terrain_control(dimensions, TTRC("Scale Z"), SNAME("TerrainHorizontalScaleZ"), 0.1, 1000, 0.01, 100);
	new_horizontal_scale_z->set_tooltip_text(TTR("Sample spacing along Z for a standalone landscape when horizontal axes are unlinked."));
	new_link_horizontal_scale = add_terrain_checkbox(dimensions, TTRC("Link X/Z"), SNAME("TerrainLinkHorizontalScale"), TTRC("Use the X scale for both horizontal axes."));
	new_link_horizontal_scale->set_pressed_no_signal(true);
	new_elevation_scale = add_terrain_control(dimensions, TTRC("Scale Y"), SNAME("TerrainElevationScale"), 0.1, 1000, 0.01, 100);
	new_elevation_scale->set_tooltip_text(TTR("Vertical scale relative to the stock value of 100."));
	new_match_world = add_terrain_checkbox(dimensions, TTRC("Match Grid"), SNAME("TerrainMatchStreamingGrid"), TTRC("Align components to the existing streaming world grid and keep its cell size."));
	const Callable refresh = callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_new_terrain_fields).unbind(1);
	new_section_quads->connect(SNAME("item_selected"), refresh);
	new_sections_per_component->connect(SNAME("item_selected"), refresh);
	cells_x->connect(SNAME("value_changed"), refresh);
	cells_z->connect(SNAME("value_changed"), refresh);
	new_horizontal_scale->connect(SNAME("value_changed"), refresh);
	new_horizontal_scale_z->connect(SNAME("value_changed"), refresh);
	new_link_horizontal_scale->connect(SNAME("toggled"), refresh);
	new_elevation_scale->connect(SNAME("value_changed"), refresh);
	new_match_world->connect(SNAME("toggled"), refresh);
	water_level = add_terrain_control(dimensions, TTRC("Water Level"), SNAME("TerrainWaterLevel"), -10000, 10000, 0.1, -1.0);
	water_level->set_suffix("m");
	water_level->set_tooltip_text(TTRC("Water surface elevation. Flat ground starts at Y = 0 m."));

	world_size_button = memnew(Button);
	world_size_button->set_name("TerrainWorldSize");
	world_size_button->set_text(TTRC("Use World Size"));
	world_size_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_use_world_size));
	create_controls->add_child(world_size_button);

	create_button = memnew(Button);
	create_button->set_name("CreateTerrain");
	create_button->set_text(TTRC("Create Terrain"));
	create_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_create_terrain));
	create_controls->add_child(create_button);

	create_status = memnew(Label);
	create_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	create_status->set_modulate(Color(1, 1, 1, 0.7));
	create_controls->add_child(create_status);
}

void CrimsonTerrainEditorPlugin::_build_sculpt_tab(VBoxContainer *p_parent) {
	VBoxContainer *tool_palette = add_terrain_section(p_parent, TTRC("Sculpt Tools"));
	Button *script_brush = memnew(Button(TTR("Add Script Brush")));
	script_brush->set_name("TerrainAddScriptBrush");
	script_brush->set_tooltip_text(TTR("Add an editable procedural brush node to the landscape. Attach a tool script to generate a height layer."));
	script_brush->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_add_landscape_script_brush));
	p_parent->add_child(script_brush);
	HFlowContainer *tools = memnew(HFlowContainer);
	tools->set_name("TerrainSculptTools");
	tool_palette->add_child(tools);

	Ref<ButtonGroup> tool_group;
	tool_group.instantiate();
	const auto add_tool = [&](BrushMode p_mode, const String &p_text, const StringName &p_icon, const String &p_description) {
		Button *tool = memnew(Button);
		tool->set_text(p_text);
		tool->set_button_icon(terrain_editor_icon(p_icon));
		tool->set_tooltip_text(p_description);
		tool->set_toggle_mode(true);
		tool->set_button_group(tool_group);
		tool->set_pressed_no_signal(p_mode == sculpt_mode);
		tool->set_custom_minimum_size(Size2(62, 30) * EDSCALE);
		tool->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		style_terrain_toggle(tool, terrain_editor_color(SNAME("accent_color")));
		tool->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_tool_changed).bind(int(p_mode)));
		tools->add_child(tool);
		sculpt_primary_tools.insert(int(p_mode), tool);
	};
	add_tool(BrushMode::RAISE, TTRC("Raise"), SNAME("ArrowUp"), TTRC("Lift the surface under the brush. Hold Shift to lower it."));
	add_tool(BrushMode::SMOOTH, TTRC("Smooth"), SNAME("CurveInOut"), TTRC("Soften height differences in the brush area."));
	add_tool(BrushMode::FLATTEN, TTRC("Flatten"), SNAME("CurveConstant"), TTRC("Level the surface to a sampled or fixed elevation."));
	add_tool(BrushMode::RAMP, TTRC("Ramp"), SNAME("CurveLinear"), TTRC("Choose two terrain points, then apply an even grade between them."));
	add_tool(BrushMode::EROSION, TTRC("Erosion"), SNAME("TerrainPath"), TTRC("Move material downhill using thermal erosion."));
	add_tool(BrushMode::HYDRO_EROSION, TTRC("Hydro Erosion"), SNAME("GPUParticles3D"), TTRC("Use simulated rainfall to carry sediment downhill."));
	add_tool(BrushMode::NOISE, TTRC("Noise"), SNAME("RandomNumberGenerator"), TTRC("Add or remove height in a consistent noise pattern."));
	add_tool(BrushMode::VISIBILITY, TTRC("Visibility"), SNAME("GuiVisibilityVisible"), TTRC("Cut and restore holes in the terrain."));
	add_tool(BrushMode::REGION_MASK, TTRC("Region Selection"), SNAME("RegionEdit"), TTRC("Paint a terrain selection. Hold Shift to remove from the selection."));
	sculpt_more_tools = memnew(OptionButton);
	sculpt_more_tools->set_name("TerrainMoreSculptTools");
	sculpt_more_tools->set_fit_to_longest_item(false);
	sculpt_more_tools->set_clip_text(true);
	sculpt_more_tools->set_custom_minimum_size(Vector2(114, 30) * EDSCALE);
	sculpt_more_tools->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	sculpt_more_tools->add_item(TTRC("More Tools"));
	sculpt_more_tools->add_item(TTRC("Lower"), int(BrushMode::LOWER));
	sculpt_more_tools->add_item(TTRC("Ridge"), int(BrushMode::MOUNTAIN));
	sculpt_more_tools->add_item(TTRC("Erase"), int(BrushMode::ERASE));
	sculpt_more_tools->add_separator();
	sculpt_more_tools->add_item(TTRC("Copy / Paste"), int(BrushMode::REGION_COPY_PASTE));
	sculpt_more_tools->add_item(TTRC("Mirror"), int(BrushMode::REGION_MIRROR));
	sculpt_more_tools->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_more_tool_selected));
	tools->add_child(sculpt_more_tools);
	sculpt_help = memnew(Label);
	sculpt_help->set_name("TerrainSculptHelp");
	sculpt_help->set_modulate(Color(1, 1, 1, 0.82));
	sculpt_help->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	tool_palette->add_child(sculpt_help);

	VBoxContainer *tool_section = add_terrain_section(p_parent, TTRC("Tool Settings"));
	// Keep the grid paired with its labels when individual tool settings are hidden.
	GridContainer *tool_settings = memnew(GridContainer);
	tool_settings->set_columns(2);
	tool_section->add_child(tool_settings);
	strength = add_landscape_numeric_control(tool_settings, TTRC("Tool Strength"), SNAME("TerrainBrushStrength"), 0.0, 10.0, 1.0, 0.3, 1.0, 0.0, 0.0);
	strength->set_custom_arrow_step(BRUSH_WHEEL_STEP);
	sculpt_region_strength = add_landscape_numeric_control(tool_settings, TTRC("Tool Strength"), SNAME("TerrainSculptRegionStrength"), 0.0, 10.0, 1.0, 0.3);
	sculpt_region_strength->set_custom_arrow_step(BRUSH_WHEEL_STEP);
	sculpt_region_strength->set_tooltip_text(TTRC("Controls how quickly the brush adds or removes terrain selection."));
	sculpt_combined_layers = add_terrain_checkbox(tool_settings, TTRC("Combined Layers Operation"), SNAME("TerrainEditLayersCombined"),
			TTRC("Use the active layer and the layers below it as input. Turn this off to use only the active layer. Both modes write the result to the active layer."), true);
	sculpt_combined_layers->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_finish_stroke).unbind(1));
	smooth_filter_radius = add_landscape_numeric_control(tool_settings, TTRC("Filter Kernel Radius"), SNAME("TerrainSmoothFilterRadius"), 1, 31, 7, 4, 1, 1, 1);
	smooth_detail_enabled = add_terrain_checkbox(tool_settings, TTRC("Detail Smooth"), SNAME("TerrainSmoothDetailEnabled"), TTRC("Use the detail filter to preserve the broader features of the surface."));
	smooth_detail_enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	smooth_preserve_detail = add_landscape_numeric_control(tool_settings, TTRC("Detail Scale"), SNAME("TerrainSmoothDetail"), 0, 0.99, 0.99, 0.3, 1, 0, 0);
	flatten_direction = add_terrain_option(tool_settings, TTRC("Flatten Mode"), SNAME("TerrainFlattenMode"),
			{ TTRC("Both"), TTRC("Raise"), TTRC("Lower"), TTRC("Interval"), TTRC("Terrace") });
	// Keep authored preferences and stroke dispatch on Crimson's existing IDs.
	flatten_direction->set_item_id(3, 4);
	flatten_direction->set_item_id(4, 3);
	flatten_reference = add_terrain_option(tool_settings, TTRC("Target"), SNAME("TerrainFlattenReference"), { TTRC("Sample Stroke Start"), TTRC("Fixed Elevation") });
	const auto [target_field, target_slider] = make_landscape_numeric_control(tool_settings, TTRC("Flatten Target"), SNAME("TerrainFlattenTarget"), -32768, 32768, 0, 0);
	flatten_target = target_field;
	flatten_target_slider = target_slider;
	flatten_target->set_tooltip_text(TTRC("World elevation to flatten toward. A value of 100 equals one metre."));
	flatten_target->set_custom_arrow_step(1.0);
	flatten_target->set_allow_greater(true);
	flatten_target->set_allow_lesser(true);
	tool_settings->add_child(memnew(Control));
	flatten_pick_target = memnew(Button(TTRC("Pick Elevation in Viewport")));
	flatten_pick_target->set_name("TerrainFlattenPickTarget");
	flatten_pick_target->set_toggle_mode(true);
	flatten_pick_target->set_tooltip_text(TTRC("Click a point on the terrain to set the fixed elevation. Esc cancels."));
	flatten_pick_target->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_flatten_target_pick_toggled));
	tool_settings->add_child(flatten_pick_target);
	flatten_show_target = add_terrain_checkbox(tool_settings, TTRC("Show Target Plane"), SNAME("TerrainFlattenTargetPreview"),
			TTRC("Preview the fixed elevation on the terrain's height grid."), true);
	flatten_show_target->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	flatten_target->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_flatten_target_preview).unbind(1));
	flatten_match_slope = add_terrain_checkbox(tool_settings, TTRC("Match Slope"), SNAME("TerrainFlattenMatchSlope"), TTRC("Flatten to the angle of the terrain at the reference point."));
	flatten_pick_each_apply = add_terrain_checkbox(tool_settings, TTRC("Sample Each Apply"), SNAME("TerrainFlattenPickEachApply"), TTRC("Resample the reference height and slope on each application. Combined Layers uses the latest published heightmap."));
	const auto [interval_field, interval_slider] = make_landscape_numeric_control(tool_settings, TTRC("Terrace Interval"), SNAME("TerrainTerraceInterval"), 1, 32768, 1, 0);
	terrace_interval = interval_field;
	terrace_interval_slider = interval_slider;
	terrace_interval->set_tooltip_text(TTRC("Height between steps. A value of 100 equals one metre."));
	terrace_interval->set_custom_arrow_step(1.0);
	terrace_interval->set_allow_greater(true);
	terrace_smoothness = add_landscape_numeric_control(tool_settings, TTRC("Terrace Smoothing"), SNAME("TerrainTerraceSmoothness"), 0.0001, 1.0, 1.0, 0.0001, 1.0, 0.0001, 0);
	terrace_smoothness->set_tooltip_text(TTRC("Controls the curvature between terrace steps. Low values make transitions steeper."));
	terrace_smoothness->set_custom_arrow_step(0.0001);
	terrace_smoothness->set_allow_greater(true);
	terrace_smoothness->set_allow_lesser(true);
	for (const bool is_interval : { false, true }) {
		SpinBox *number = is_interval ? terrace_interval : flatten_target;
		HSlider *slider = is_interval ? terrace_interval_slider : flatten_target_slider;
		slider->set_tooltip_text(number->get_tooltip_text());
		number->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_flatten_numeric_sliders).unbind(1));
		slider->connect(SNAME("mouse_entered"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_flatten_numeric_sliders));
		slider->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_flatten_numeric_slider).bind(is_interval));
	}
	flatten_direction->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	flatten_reference->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	mountain_width = add_terrain_control(tool_settings, TTRC("Width"), SNAME("TerrainMountainWidth"), 0, 1000, 0, 360);
	mountain_width->set_suffix("m");
	mountain_width->set_allow_greater(true);
	mountain_width->set_custom_arrow_step(BRUSH_WHEEL_STEP);
	mountain_rise = add_terrain_control(tool_settings, TTRC("Rise"), SNAME("TerrainMountainRise"), 0, 500, 0, 130);
	mountain_rise->set_suffix("m");
	mountain_rise->set_allow_greater(true);
	mountain_rise->set_custom_arrow_step(BRUSH_WHEEL_STEP);
	ramp_width = add_landscape_numeric_control(tool_settings, TTRC("Width"), SNAME("TerrainRampWidth"), 1.0, 8192.0, 8192.0, 2000.0, 3.0, 1.0, 0.0);
	ramp_width->set_allow_greater(true);
	ramp_width->set_custom_arrow_step(1.0);
	ramp_width->set_tooltip_text(TTRC("The total ramp width. 100 landscape units cover one metre. Use [ and ] in the viewport to adjust it."));
	ramp_side_falloff = add_landscape_numeric_control(tool_settings, TTRC("Side Falloff"), SNAME("TerrainRampFalloff"), 0.0, 1.0, 1.0, 0.4, 1.0, 0.0, 0.0);
	ramp_side_falloff->set_tooltip_text(TTRC("The fraction of the half-width that blends into the existing terrain on each side."));
	ramp_side_falloff->set_custom_arrow_step(BRUSH_WHEEL_STEP);
	ramp_width->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_ramp_settings_changed));
	ramp_side_falloff->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_ramp_settings_changed));
	erosion_talus_angle = add_landscape_numeric_control(tool_settings, TTRC("Threshold"), SNAME("TerrainErosionThreshold"), 0, 256, 128, 64, 1, 0, 1);
	erosion_talus_angle->set_tooltip_text(TTRC("Minimum difference between neighboring height samples for material to move downhill. 128 height units equal one metre."));
	erosion_surface_thickness = add_landscape_numeric_control(tool_settings, TTRC("Surface Thickness"), SNAME("TerrainErosionSurfaceThickness"), 128, 1024, 512, 256, 1, 128, 1);
	erosion_surface_thickness->set_tooltip_text(TTRC("Surface depth for paint transfer in weightmap erosion. The active erosion target is terrain height."));
	erosion_iterations = add_landscape_numeric_control(tool_settings, TTRC("Iterations"), SNAME("TerrainErosionIterations"), 1, 300, 150, 28, 1, 1, 1);
	erosion_noise_direction = add_terrain_option(tool_settings, TTRC("Noise Mode"), SNAME("TerrainErosionNoiseDirection"), { TTRC("Both"), TTRC("Raise"), TTRC("Lower") });
	erosion_noise_direction->select(2);
	erosion_noise_direction->set_tooltip_text(TTRC("Whether the noise applied after thermal transport raises, lowers, or does both."));
	erosion_noise_scale = add_landscape_numeric_control(tool_settings, TTRC("Noise Scale"), SNAME("TerrainErosionNoiseScale"), 1, 512, 256, 60, 1, 1.1, 0);
	erosion_noise_scale->set_custom_arrow_step(0.1);
	erosion_noise_scale->set_suffix(TTRC("samples"));
	erosion_use_layer_hardness = add_terrain_checkbox(tool_settings, TTRC("Use Layer Hardness"), SNAME("TerrainErosionUseLayerHardness"), TTRC("Reduce downhill transport according to the painted target layers' hardness. Change each layer's hardness in Paint."));
	hydro_rainfall = add_landscape_numeric_control(tool_settings, TTRC("Rain Amount"), SNAME("TerrainHydroRainfall"), 1, 512, 256, 128, 1, 1, 1);
	hydro_rainfall->set_tooltip_text(TTRC("Simulated rainfall in height units. 128 height units equal one metre."));
	hydro_sediment_capacity = add_landscape_numeric_control(tool_settings, TTRC("Sediment Capacity"), SNAME("TerrainHydroSedimentCapacity"), 0.1, 1, 1, 0.3, 1, 0.1, 0);
	hydro_sediment_capacity->set_custom_arrow_step(0.01);
	hydro_iterations = add_landscape_numeric_control(tool_settings, TTRC("Iterations"), SNAME("TerrainHydroIterations"), 1, 300, 150, 75, 1, 1, 1);
	hydro_rain_direction = add_terrain_option(tool_settings, TTRC("Initial Rain Distribution"), SNAME("TerrainHydroRainDirection"), { TTRC("Both"), TTRC("Positive") });
	hydro_rain_direction->set_tooltip_text(TTRC("Both seeds rain where the noise is positive. Positive shifts the noise so rain covers the brush interior."));
	hydro_rain_wavelength = add_landscape_numeric_control(tool_settings, TTRC("Rain Distribution Scale"), SNAME("TerrainHydroRainWavelength"), 1, 512, 256, 60, 1, 1.1, 0);
	hydro_rain_wavelength->set_custom_arrow_step(0.1);
	hydro_rain_wavelength->set_suffix(TTRC("samples"));
	hydro_rain_wavelength->set_tooltip_text(TTRC("Size of rainfall variation, measured in height samples."));
	hydro_detail_smoothing = add_terrain_checkbox(tool_settings, TTRC("Detail Smooth"), SNAME("TerrainHydroDetailSmoothing"), TTRC("Smooth the fine height detail after the rainfall simulation."), true);
	hydro_detail_smoothing->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	hydro_detail_scale = add_landscape_numeric_control(tool_settings, TTRC("Detail Scale"), SNAME("TerrainHydroDetailScaleNormalized"), 0, 0.99, 0.99, 0.01, 1, 0, 0);
	hydro_detail_scale->set_custom_arrow_step(0.01);
	noise_direction = add_terrain_option(tool_settings, TTRC("Noise Mode"), SNAME("TerrainNoiseDirection"), { TTRC("Both"), TTRC("Add"), TTRC("Sub") });
	noise_wavelength = add_landscape_numeric_control(tool_settings, TTRC("Noise Scale"), SNAME("TerrainNoiseWavelength"), 1, 512, 256, 128, 1, 1.1, 0.0);
	height_visibility_mode = add_terrain_option(tool_settings, TTRC("Visibility"), SNAME("TerrainVisibilityMode"), { TTRC("Cut Holes"), TTRC("Restore Terrain") });
	sculpt_visibility_restriction = add_terrain_option(tool_settings, TTRC("Painting Restriction"), SNAME("TerrainSculptVisibilityRestriction"),
			{ TTRC("None"), TTRC("Limit Layer Count"), TTRC("Existing Layers Only"), TTRC("Component Allow List") });
	sculpt_visibility_restriction->set_tooltip_text(TTRC("Limit where the Visibility brush can cut or restore terrain."));
	sculpt_visibility_max_layers = add_terrain_control(tool_settings, TTRC("Maximum Layers per Component"), SNAME("TerrainSculptVisibilityMaxLayers"), 0, 64, 1, 0);
	sculpt_visibility_max_layers->set_tooltip_text(TTRC("Zero allows any number of painted targets."));
	sculpt_clear_visibility_target = _build_clear_visibility_target(SNAME("TerrainSculptClearVisibilityLayer"));
	tool_section->add_child(sculpt_clear_visibility_target);
	region_mirror_direction = add_terrain_option(tool_settings, TTRC("Direction"), SNAME("TerrainMirrorDirection"), {
		TTRC("Negative X to Positive X"),
		TTRC("Positive X to Negative X"),
		TTRC("Negative Z to Positive Z"),
		TTRC("Positive Z to Negative Z"),
		TTRC("Negative X to Positive X (Rotate)"),
		TTRC("Positive X to Negative X (Rotate)"),
		TTRC("Negative Z to Positive Z (Rotate)"),
		TTRC("Positive Z to Negative Z (Rotate)"),
	});
	region_mirror_smoothing = add_terrain_control(tool_settings, TTRC("Seam Width"), SNAME("TerrainMirrorSeamWidth"), 0, 32768, 1, 0);
	region_mirror_direction->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_region_settings_changed));
	region_mirror_smoothing->set_suffix(TTRC("samples"));
	region_mirror_smoothing->set_tooltip_text(TTRC("Width of the transition around the mirror axis. Zero leaves the seam unblended."));
	region_apply_to_all_targets = add_terrain_checkbox(tool_settings, TTRC("All Targets"), SNAME("TerrainApplyRegionToAllTargets"), TTRC("Include material weights and terrain visibility when copying or pasting heights."), true);
	region_paste_mode = add_terrain_option(tool_settings, TTRC("Paste Mode"), SNAME("TerrainPasteMode"), { TTRC("Raise and Lower"), TTRC("Raise Only"), TTRC("Lower Only") });
	region_gizmo_operation = add_terrain_option(tool_settings, TTRC("Gizmo"), SNAME("TerrainRegionGizmoOperation"), { TTRC("Move"), TTRC("Rotate"), TTRC("Scale") });
	region_gizmo_operation->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_region_settings_changed));
	region_gizmo_snap = add_terrain_option(tool_settings, TTRC("Gizmo Snap"), SNAME("TerrainRegionGizmoSnap"), { TTRC("None"), TTRC("Texel"), TTRC("Component") });
	region_gizmo_snap->set_tooltip_text(TTRC("Snap the gizmo to terrain samples or component edges. Both modes snap rotation to 90 degrees."));
	region_gizmo_snap->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_region_settings_changed));
	region_paste_rotation = add_terrain_control(tool_settings, TTRC("Rotation"), SNAME("TerrainPasteRotation"), -180, 180, 1, 0);
	region_paste_rotation->set_suffix(String::chr(0x00b0));
	region_paste_rotation->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_region_settings_changed));
	region_gizmo_scale[0] = add_terrain_control(tool_settings, TTRC("Scale X"), SNAME("TerrainRegionScaleX"), -32.0, 32.0, 0.01, 1.0);
	region_gizmo_scale[1] = add_terrain_control(tool_settings, TTRC("Scale Height"), SNAME("TerrainRegionScaleY"), 0.01, 32.0, 0.01, 1.0);
	region_gizmo_scale[2] = add_terrain_control(tool_settings, TTRC("Scale Z"), SNAME("TerrainRegionScaleZ"), -32.0, 32.0, 0.01, 1.0);
	for (SpinBox *field : region_gizmo_scale) {
		field->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_region_settings_changed));
	}
	region_smooth_gizmo = add_terrain_checkbox(tool_settings, TTRC("Smooth Gizmo Brush"), SNAME("TerrainRegionSmoothGizmo"), TTRC("Feather the pasted terrain toward the outside of the gizmo."), true);
	region_smooth_gizmo->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	region_paste_feather = add_terrain_control(tool_settings, TTRC("Edge Falloff"), SNAME("TerrainPasteFeather"), 0.0, 1.0, 0.01, 0.5);

	ramp_actions = memnew(HBoxContainer);
	tool_section->add_child(ramp_actions);
	apply_ramp_button = memnew(Button(TTRC("Apply Ramp")));
	apply_ramp_button->set_name("TerrainApplyRamp");
	apply_ramp_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	apply_ramp_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_ramp));
	ramp_actions->add_child(apply_ramp_button);
	cancel_ramp_button = memnew(Button(TTRC("Reset Ramp")));
	cancel_ramp_button->set_name("TerrainCancelRamp");
	cancel_ramp_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_cancel_ramp));
	ramp_actions->add_child(cancel_ramp_button);
	region_actions = memnew(HBoxContainer);
	tool_section->add_child(region_actions);
	region_copy_button = memnew(Button(TTRC("Copy to Gizmo")));
	region_copy_button->set_name("TerrainCopyRegion");
	region_copy_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_copy_button->set_tooltip_text(TTRC("Copy within the current gizmo bounds. Ctrl+C first fits the gizmo to the selection."));
	region_copy_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_copy_sculpt_region).bind(false));
	region_actions->add_child(region_copy_button);
	region_apply_button = memnew(Button);
	region_apply_button->set_name("TerrainApplyRegion");
	region_apply_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_apply_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_sculpt_region));
	region_actions->add_child(region_apply_button);
	region_cancel_button = memnew(Button(TTRC("Cancel")));
	region_cancel_button->set_name("TerrainCancelRegion");
	region_cancel_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_reset_sculpt_region_action));
	region_actions->add_child(region_cancel_button);
	HBoxContainer *region_bounds_actions = memnew(HBoxContainer);
	tool_section->add_child(region_bounds_actions);
	region_draw_button = memnew(Button(TTRC("Draw Bounds")));
	region_draw_button->set_name("TerrainRegionDrawBounds");
	region_draw_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_draw_button->set_toggle_mode(true);
	region_draw_button->set_tooltip_text(TTRC("Draw a new rectangle in the 3D viewport with the left mouse button."));
	region_bounds_actions->add_child(region_draw_button);
	region_fit_selection = memnew(Button(TTRC("Fit to Selection")));
	region_fit_selection->set_name("TerrainRegionFitSelection");
	region_fit_selection->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_fit_region_gizmo_to_selection));
	region_fit_selection->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_bounds_actions->add_child(region_fit_selection);
	HBoxContainer *region_data_actions = memnew(HBoxContainer);
	tool_section->add_child(region_data_actions);
	region_fit_heights = memnew(Button(TTRC("Fit Heights")));
	region_fit_heights->set_name("TerrainRegionFitHeights");
	region_fit_heights->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_fit_region_gizmo_heights));
	region_fit_heights->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_data_actions->add_child(region_fit_heights);
	region_clear_data_button = memnew(Button(TTRC("Clear Gizmo Data")));
	region_clear_data_button->set_name("TerrainRegionClearData");
	region_clear_data_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	region_clear_data_button->set_tooltip_text(TTRC("Clear the copied samples and keep the gizmo bounds."));
	region_clear_data_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_clear_sculpt_region_data));
	region_data_actions->add_child(region_clear_data_button);
	_build_region_gizmo_files(tool_section);
	region_clear_mask_button = memnew(Button(TTRC("Clear Active Region Mask")));
	region_clear_mask_button->set_name("TerrainClearRegionMask");
	region_clear_mask_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_clear_sculpt_region_mask));
	tool_section->add_child(region_clear_mask_button);

	sculpt_brush_section = add_terrain_section(p_parent, TTRC("Brush Settings"));
	GridContainer *brush_profile = memnew(GridContainer);
	brush_profile->set_columns(2);
	sculpt_brush_section->add_child(brush_profile);
	radius = add_landscape_brush_size(brush_profile, SNAME("TerrainBrushRadius"));
	sculpt_falloff = add_landscape_numeric_control(brush_profile, TTRC("Brush Falloff"), SNAME("TerrainSculptFalloff"), 0.0, 1.0, 1.0, 0.5, 1.0, 0.0, 0.0);
	sculpt_falloff->set_custom_arrow_step(0.01);
	sculpt_falloff->set_tooltip_text(TTRC("Portion of the brush radius that feathers toward the edge."));
	sculpt_region_radius = add_landscape_brush_size(brush_profile, SNAME("TerrainSculptRegionRadius"));
	sculpt_region_falloff = add_landscape_numeric_control(brush_profile, TTRC("Brush Falloff"), SNAME("TerrainSculptRegionFalloff"), 0.0, 1.0, 1.0, 0.5);
	sculpt_region_falloff->set_tooltip_text(TTRC("Portion of the brush radius that feathers toward the edge."));
	sculpt_clay = add_terrain_checkbox(brush_profile, TTRC("Clay"), SNAME("TerrainSculptClay"), TTRC("Raise and lower toward a local reference plane with a softer edge."));
	sculpt_apply_without_moving = add_terrain_checkbox(brush_profile, TTRC("Apply While Held"), SNAME("TerrainSculptApplyWithoutMoving"), TTRC("Keep applying the brush while the mouse button is held in one place."), true);
	_build_brush_profile(brush_profile, sculpt_brush_profile, "TerrainSculpt", callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls));

	_sculpt_tool_changed(int(sculpt_mode));
}

void CrimsonTerrainEditorPlugin::_build_surface_tab(VBoxContainer *p_parent) {
	VBoxContainer *tool_section = add_terrain_section(p_parent, TTRC("Tool Settings"));
	GridContainer *paint_tool_settings = memnew(GridContainer);
	paint_tool_settings->set_columns(2);
	tool_section->add_child(paint_tool_settings);
	paint_operation = add_terrain_option(paint_tool_settings, TTRC("Tool"), SNAME("TerrainPaintTool"), { TTRC("Paint"), TTRC("Smooth"), TTRC("Flatten"), TTRC("Noise"), TTRC("Visibility"), TTRC("Region Selection") });
	paint_operation->set_item_tooltip(PAINT_TOOL_VISIBILITY, TTRC("Cut holes in the terrain. Hold Shift to restore the surface."));
	paint_operation->set_item_tooltip(PAINT_TOOL_REGION_SELECTION, TTRC("Paint the shared region mask. Hold Shift to remove selection."));
	paint_strength = add_landscape_numeric_control(paint_tool_settings, TTRC("Tool Strength"), SNAME("TerrainPaintStrength"), 0.0, 10.0, 1.0, 0.3);
	paint_strength->set_custom_arrow_step(BRUSH_WHEEL_STEP);
	paint_strength->set_tooltip_text(TTRC("How quickly each application builds or removes the selected layer."));
	paint_use_target_value = add_terrain_checkbox(paint_tool_settings, TTRC("Use Target Weight"), SNAME("TerrainPaintUseTargetValue"), TTRC("Blend toward a specific surface layer weight."));
	paint_opacity = add_landscape_numeric_control(paint_tool_settings, TTRC("Target Weight"), SNAME("TerrainPaintOpacity"), 0, 1000, 100, 100);
	paint_opacity->set_suffix("%");
	paint_opacity->set_custom_arrow_step(1.0);
	paint_opacity->set_tooltip_text(TTRC("Coverage the brush approaches when Use Target Weight is enabled."));
	paint_use_target_value->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_target_visible));
	paint_flatten_direction = add_terrain_option(paint_tool_settings, TTRC("Flatten Mode"), SNAME("TerrainPaintFlattenMode"),
			{ TTRC("Both"), TTRC("Raise"), TTRC("Lower"), TTRC("Interval"), TTRC("Terrace") });
	paint_flatten_direction->set_item_id(3, flatten_direction->get_item_id(3));
	paint_flatten_direction->set_item_id(4, flatten_direction->get_item_id(4));
	paint_flatten_direction->get_popup()->set_item_tooltip(3, TTRC("Interval applies to terrain height in Sculpt."));
	paint_flatten_direction->get_popup()->set_item_tooltip(4, TTRC("Terrace applies to terrain height in Sculpt."));
	paint_noise_direction = add_terrain_option(paint_tool_settings, TTRC("Noise Mode"), SNAME("TerrainPaintNoiseDirection"),
			{ TTRC("Both"), TTRC("Add"), TTRC("Sub") });
	paint_noise_wavelength = add_landscape_numeric_control(paint_tool_settings, TTRC("Noise Scale"), SNAME("TerrainPaintNoiseWavelength"), 1, 512, 256, 128, 1, 1.1, 0.0);
	paint_filter_radius = add_landscape_numeric_control(paint_tool_settings, TTRC("Filter Kernel Radius"), SNAME("TerrainPaintFilterKernel"), 1, 31, 7, 4, 1, 1, 1);
	paint_detail_smoothing = add_terrain_checkbox(paint_tool_settings, TTRC("Detail Smooth"), SNAME("TerrainPaintDetailSmoothing"), TTRC("Use the detail filter to preserve the broader features of the selected layer."));
	paint_detail_scale = add_landscape_numeric_control(paint_tool_settings, TTRC("Detail Scale"), SNAME("TerrainPaintDetailScale"), 0, 0.99, 0.99, 0.3, 1, 0, 0);
	paint_restriction = add_terrain_option(paint_tool_settings, TTRC("Painting Restriction"), SNAME("TerrainPaintRestriction"),
			{ TTRC("None"), TTRC("Limit Layer Count"), TTRC("Existing Layers Only"), TTRC("Component Allow List") });
	paint_restriction->set_tooltip_text(TTRC("For Component Allow List, hold = while painting to allow this target on the touched components. Hold - to remove it."));
	paint_max_layers = add_terrain_control(paint_tool_settings, TTRC("Maximum Layers per Component"), SNAME("TerrainPaintMaxLayers"), 0, 64, 1, 0);
	paint_max_layers->set_tooltip_text(TTRC("Zero allows any number of painted targets."));
	paint_exclusive_mode = add_terrain_option(paint_tool_settings, TTRC("Weight-Blended Painting"), SNAME("TerrainPaintExclusiveMode"),
			{ TTRC("Hold Ctrl"), TTRC("Don't Hold Ctrl"), TTRC("Exclusive"), TTRC("Non-Exclusive") });
	paint_exclusive_mode->select(1);
	paint_operation->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_operation_controls).unbind(1));
	paint_restriction->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_landscape_paint_restriction));
	sculpt_visibility_restriction->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_landscape_paint_restriction));
	paint_max_layers->connect(SNAME("value_changed"), callable_mp(static_cast<Range *>(sculpt_visibility_max_layers), &Range::set_value_no_signal));
	sculpt_visibility_max_layers->connect(SNAME("value_changed"), callable_mp(static_cast<Range *>(paint_max_layers), &Range::set_value_no_signal));
	paint_detail_smoothing->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_operation_controls).unbind(1));

	VBoxContainer *layer_section = add_terrain_section(p_parent, TTRC("Target Layers"));
	paint_target_section = Object::cast_to<Control>(layer_section->get_parent());
	_build_paint_target_list(layer_section);

	restore_auto_button = memnew(Button);
	restore_auto_button->set_name("RestoreAutoTerrainMaterial");
	restore_auto_button->set_toggle_mode(true);
	restore_auto_button->set_text(TTRC("Paint Automatic Surface"));
	restore_auto_button->set_tooltip_text(TTRC("Paint the automatic terrain surface back over existing layer coverage."));
	restore_auto_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_select_paint_layer).bind(0));
	layer_section->add_child(restore_auto_button);

	VBoxContainer *layer_options = add_terrain_foldout(layer_section, SNAME("TerrainPaintLayerOptions"), TTRC("Layer Settings"));
	_build_paint_target_order_controls(layer_options);

	GridContainer *layer_properties = memnew(GridContainer);
	layer_properties->set_columns(2);
	layer_options->add_child(layer_properties);
	paint_blend_mode = add_terrain_option(layer_properties, TTRC("Blend Method"), SNAME("TerrainPaintBlendMethod"),
			{ TTRC("No Weight Blending"), TTRC("Weight Blending (Legacy)"), TTRC("Advanced Weight Blending") });
	paint_blend_mode->set_tooltip_text(TTRC("Legacy targets share one blend group. Advanced targets blend with other targets in the same named group across terrain edit layers."));
	paint_blend_mode->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_blend_mode));
	add_field_label(layer_properties, TTRC("Blend Group"));
	paint_blend_group = memnew(LineEdit);
	paint_blend_group->set_name("TerrainPaintBlendGroup");
	paint_blend_group->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	paint_blend_group->set_placeholder(TTRC("Unassigned"));
	paint_blend_group->set_tooltip_text(TTRC("Targets with the same group are mutually affected during exclusive painting. Press Enter to apply."));
	paint_blend_group->connect(SNAME("text_submitted"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_blend_group));
	layer_properties->add_child(paint_blend_group);
	paint_subtractive = add_terrain_checkbox(layer_properties, TTRC("Subtractive Blend"), SNAME("TerrainPaintSubtractiveBlend"),
			TTRC("Use this edit layer's weights to reduce the same target's weight from layers below."));
	paint_subtractive->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_subtractive));
	show_terrain_control(paint_subtractive, false);
	paint_layer_hardness_control = add_terrain_control(layer_properties, TTRC("Layer Hardness"), SNAME("TerrainPaintLayerHardness"), 0, 1, 0.01, 0);
	paint_layer_hardness_control->set_tooltip_text(TTRC("Thermal erosion resistance for the selected paint target. Zero allows full transport. One fully resists transport wherever the target covers the ground."));
	paint_layer_hardness_control->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_paint_layer_hardness));

	paint_clear_visibility_target = _build_clear_visibility_target(SNAME("TerrainPaintClearVisibilityLayer"));
	p_parent->add_child(paint_clear_visibility_target);
	_refresh_paint_operation_controls();

	VBoxContainer *brush_section = add_terrain_section(p_parent, TTRC("Brush Settings"));
	GridContainer *paint_brush = memnew(GridContainer);
	paint_brush->set_columns(2);
	brush_section->add_child(paint_brush);
	paint_radius = add_landscape_brush_size(paint_brush, SNAME("TerrainPaintRadius"));
	paint_falloff = add_landscape_numeric_control(paint_brush, TTRC("Brush Falloff"), SNAME("TerrainPaintFalloff"), 0.0, 1.0, 1.0, 0.5);
	paint_falloff->set_tooltip_text(TTRC("Portion of the brush radius that feathers toward the edge."));
	paint_apply_without_moving = add_terrain_checkbox(paint_brush, TTRC("Apply While Held"), SNAME("TerrainPaintApplyWithoutMoving"), TTRC("Keep applying the brush while the mouse button is held in one place."));
	// Visibility targets use the height brush settings in both modes.
	paint_visibility_radius = add_landscape_brush_size(paint_brush, SNAME("TerrainPaintVisibilityRadius"));
	radius->share(paint_visibility_radius);
	paint_visibility_falloff = add_landscape_numeric_control(paint_brush, TTRC("Brush Falloff"), SNAME("TerrainPaintVisibilityFalloff"), 0.0, 1.0, 1.0, 0.5);
	sculpt_falloff->share(paint_visibility_falloff);
	paint_mask_apply_without_moving = add_terrain_checkbox(paint_brush, TTRC("Apply While Held"), SNAME("TerrainPaintMaskApplyWithoutMoving"),
			TTRC("Keep applying the shared region selection brush while held in one place."), sculpt_apply_without_moving->is_pressed());
	paint_mask_apply_without_moving->connect(SNAME("toggled"), callable_mp(static_cast<BaseButton *>(sculpt_apply_without_moving), &BaseButton::set_pressed));
	sculpt_apply_without_moving->connect(SNAME("toggled"), callable_mp(static_cast<BaseButton *>(paint_mask_apply_without_moving), &BaseButton::set_pressed_no_signal));
	_build_brush_profile(paint_brush, paint_brush_profile, "TerrainPaint", callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_brush_controls));
	_refresh_paint_brush_controls();

	_build_auto_material_section(p_parent);

	material_dialog = memnew(EditorFileDialog);
	material_dialog->set_name("TerrainMaterialFileDialog");
	material_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	material_dialog->set_file_mode(EditorFileDialog::FILE_MODE_OPEN_FILE);
	material_dialog->add_filter("*.tres,*.res,*.material", TTRC("Terrain Materials"));
	material_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_paint_material_selected));
	dock->add_child(material_dialog);

}

void CrimsonTerrainEditorPlugin::_build_auto_material_section(VBoxContainer *p_parent) {
	VBoxContainer *section = add_terrain_foldout(p_parent, SNAME("TerrainAutoMaterialFoldout"), TTRC("Auto Terrain Material"));
	section->set_name("TerrainAutoMaterialSection");

	HBoxContainer *material_row = memnew(HBoxContainer);
	section->add_child(material_row);
	auto_terrain_material_picker = memnew(EditorResourcePicker);
	auto_terrain_material_picker->set_name("TerrainAutoTerrainMaterial");
	auto_terrain_material_picker->set_base_type("CrimsonTerrainAutoMaterial");
	auto_terrain_material_picker->set_accessibility_name(TTRC("Auto Terrain Material"));
	auto_terrain_material_picker->set_tooltip_text(TTRC("Choose or create a reusable resource for automatic surface placement."));
	auto_terrain_material_picker->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	auto_terrain_material_picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_terrain_material));
	auto_terrain_material_picker->connect(SNAME("resource_selected"), callable_mp(get_editor_interface(), &EditorInterface::edit_resource).unbind(1));
	material_row->add_child(auto_terrain_material_picker);

	edit_auto_terrain_material_button = memnew(Button(TTRC("Edit")));
	edit_auto_terrain_material_button->set_name("EditAutoTerrainMaterial");
	edit_auto_terrain_material_button->set_accessibility_name(TTRC("Edit Auto Terrain Material"));
	edit_auto_terrain_material_button->set_tooltip_text(TTRC("Open the assigned material in the Inspector. Changes affect every terrain using this resource."));
	edit_auto_terrain_material_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_inspect_auto_terrain_material));
	material_row->add_child(edit_auto_terrain_material_button);
	edit_auto_terrain_material_button->hide();

	auto_terrain_material_status = memnew(Label);
	auto_terrain_material_status->set_name("TerrainAutoMaterialStatus");
	auto_terrain_material_status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	section->add_child(auto_terrain_material_status);

	FoldableContainer *legacy = memnew(FoldableContainer);
	legacy->set_name("TerrainExistingAutoRules");
	legacy->set_title(TTRC("Existing Terrain Rules"));
	legacy->set_title_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	legacy->set_folded(true);
	section->add_child(legacy);
	legacy_auto_section = legacy;

	VBoxContainer *legacy_content = memnew(VBoxContainer);
	legacy_content->add_theme_constant_override(SNAME("separation"), Math::round(8 * EDSCALE));
	legacy->add_child(legacy_content);
	_build_legacy_auto_rules(legacy_content);
}

void CrimsonTerrainEditorPlugin::_build_settings_tab(VBoxContainer *p_parent) {
	_build_heightmap_io(add_terrain_section(p_parent, TTRC("Import / Export")));
	_build_landscape_resize(add_terrain_section(p_parent, TTRC("Resize Landscape")));
	_build_component_tools(p_parent);
	VBoxContainer *heightfield_section = add_terrain_section(p_parent, TTRC("Heightfield"));
	GridContainer *grid_settings = memnew(GridContainer);
	grid_settings->set_columns(2);
	heightfield_section->add_child(grid_settings);
	add_field_label(grid_settings, TTRC("Resolution"));
	sculpt_resolution_option = memnew(OptionButton);
	sculpt_resolution_option->set_name("TerrainSculptResolution");
	sculpt_resolution_option->set_fit_to_longest_item(false);
	sculpt_resolution_option->set_clip_text(true);
	sculpt_resolution_option->set_accessibility_name(TTRC("Sculpt Resolution"));
	sculpt_resolution_option->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	sculpt_resolution_option->add_item(TTRC("Standard (64 per cell)"), CrimsonTerrain::SEGMENTS_PER_CELL);
	sculpt_resolution_option->add_item(TTRC("Fine (128 per cell)"), CrimsonTerrain::SEGMENTS_PER_CELL * 2);
	sculpt_resolution_option->add_item(TTRC("High Detail (256 per cell)"), CrimsonTerrain::LEGACY_MAX_HEIGHT_SEGMENTS_PER_CELL);
	sculpt_resolution_option->set_tooltip_text(TTRC("Increases height resolution on the next sculpt edit. High Detail doubles the samples along each side of a Fine cell and uses four times the heightfield memory."));
	sculpt_resolution_option->set_item_tooltip(2, TTRC("Opt in for tighter sculpting. On a 125 m tile, height samples are approximately 0.49 m apart."));
	sculpt_resolution_option->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_sculpt_resolution_selected));
	grid_settings->add_child(sculpt_resolution_option);
	sculpt_spacing = memnew(Label);
	sculpt_spacing->set_modulate(Color(1, 1, 1, 0.7));
	heightfield_section->add_child(sculpt_spacing);

	VBoxContainer *water_section = add_terrain_section(p_parent, TTRC("Standing Water"));
	edit_water_enabled = memnew(CheckBox);
	edit_water_enabled->set_name("TerrainWaterEnabled");
	edit_water_enabled->set_text(TTRC("Enable water"));
	edit_water_enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_water_enabled));
	water_section->add_child(edit_water_enabled);

	GridContainer *water_settings = memnew(GridContainer);
	water_settings->set_columns(2);
	water_section->add_child(water_settings);
	edit_water_level = add_terrain_control(water_settings, TTRC("Elevation"), SNAME("EditTerrainWaterLevel"), -1000, 1000, 0.1, -1.0);
	edit_water_level->set_allow_lesser(true);
	edit_water_level->set_allow_greater(true);
	edit_water_level->set_suffix("m");
	edit_water_level->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_water_level));
}

void CrimsonTerrainEditorPlugin::_build_legacy_auto_rules(VBoxContainer *p_parent) {
	auto_enabled = memnew(CheckBox);
	auto_enabled->set_name("TerrainAutoMaterialEnabled");
	auto_enabled->set_text(TTRC("Use existing terrain rules"));
	auto_enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_enabled));
	p_parent->add_child(auto_enabled);

	auto_settings = memnew(VBoxContainer);
	auto_settings->add_theme_constant_override(SNAME("separation"), Math::round(6 * EDSCALE));
	p_parent->add_child(auto_settings);
	add_section_title(auto_settings, TTRC("Surface Materials"));
	GridContainer *material_grid = memnew(GridContainer);
	material_grid->set_columns(2);
	auto_settings->add_child(material_grid);
	const auto add_material_picker = [&](const String &p_label, const StringName &p_name, const StringName &p_property) {
		add_field_label(material_grid, p_label);
		EditorResourcePicker *picker = memnew(EditorResourcePicker);
		picker->set_name(p_name);
		picker->set_base_type("LegacySpecularMaterial3D");
		picker->set_accessibility_name(p_label);
		picker->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_material).bind(p_property));
		picker->connect(SNAME("resource_selected"), callable_mp(get_editor_interface(), &EditorInterface::edit_resource).unbind(1));
		material_grid->add_child(picker);
		return picker;
	};
	auto_rock = add_material_picker(TTRC("Cliff Rock"), SNAME("TerrainAutoRock"), SNAME("auto_rock_material"));
	auto_mud = add_material_picker(TTRC("Shore Mud"), SNAME("TerrainAutoMud"), SNAME("auto_mud_material"));
	auto_cover = add_material_picker(TTRC("Ground Cover"), SNAME("TerrainAutoCover"), SNAME("auto_ground_cover_material"));
	auto_rock->set_tooltip_text(TTRC("Material placed on steep slopes and, when enabled, high terrain."));
	auto_mud->set_tooltip_text(TTRC("Material placed on gentle ground near the water level."));
	auto_cover->set_tooltip_text(TTRC("Material used for patches of grass, leaf litter, or similar ground cover."));

	add_section_title(auto_settings, TTRC("Placement"));
	GridContainer *placement_grid = memnew(GridContainer);
	placement_grid->set_columns(2);
	auto_settings->add_child(placement_grid);
	rock_start_slope = add_terrain_control(placement_grid, TTRC("Rock Start Slope"), SNAME("TerrainRockStartSlope"), 0, 90, 0.1, 30);
	rock_full_slope = add_terrain_control(placement_grid, TTRC("Rock Full Slope"), SNAME("TerrainRockFullSlope"), 0, 90, 0.1, 45);
	rock_start_slope->set_suffix(String::chr(0xb0));
	rock_full_slope->set_suffix(String::chr(0xb0));
	rock_start_slope->set_tooltip_text(TTRC("Slope angle where cliff rock starts to appear."));
	rock_full_slope->set_tooltip_text(TTRC("Slope angle where cliff rock reaches full coverage."));
	rock_start_slope->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_rock_range).bind(true, false));
	rock_full_slope->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_rock_range).bind(false, false));
	rock_elevation_enabled = add_terrain_checkbox(placement_grid, TTRC("Rock by Elevation"), SNAME("TerrainRockElevationEnabled"), TTRC("Add rock at high elevations, including on flat mountain shelves."));
	rock_elevation_enabled->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_rock_elevation_enabled));
	rock_start_elevation = add_terrain_control(placement_grid, TTRC("Rock Start Height"), SNAME("TerrainRockStartElevation"), -10000, 10000, 0.1, 14);
	rock_full_elevation = add_terrain_control(placement_grid, TTRC("Rock Full Height"), SNAME("TerrainRockFullElevation"), -10000, 10000, 0.1, 18);
	for (SpinBox *height : { rock_start_elevation, rock_full_elevation }) {
		height->set_suffix("m");
		height->set_allow_lesser(true);
		height->set_allow_greater(true);
		height->set_tooltip_text(TTRC("Elevation in metres relative to the terrain's zero height."));
	}
	rock_start_elevation->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_rock_range).bind(true, true));
	rock_full_elevation->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_rock_range).bind(false, true));
	shore_height = add_terrain_control(placement_grid, TTRC("Mud Above Water"), SNAME("TerrainAutoShoreHeight"), 0, 50, 0.1, 1.5);
	shore_height->set_allow_greater(true);
	shore_height->set_suffix("m");
	shore_height->set_tooltip_text(TTRC("How far above the water level shore mud can appear."));
	shore_height->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_shore_height));
	auto_cover_amount = add_terrain_control(placement_grid, TTRC("Cover Amount"), SNAME("TerrainAutoCoverAmount"), 0, 100, 1, 45);
	auto_cover_amount->set_suffix("%");
	auto_cover_amount->set_tooltip_text(TTRC("How much suitable ground receives cover patches."));
	auto_cover_amount->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_pattern_value).bind(SNAME("auto_ground_cover_amount"), 0.01));

	add_section_title(auto_settings, TTRC("Blending"));
	GridContainer *pattern_grid = memnew(GridContainer);
	pattern_grid->set_columns(2);
	auto_settings->add_child(pattern_grid);
	auto_pattern_scale = add_terrain_control(pattern_grid, TTRC("Patch Size"), SNAME("TerrainAutoPatternScale"), 1, 1000, 1, 85);
	auto_pattern_scale->set_allow_greater(true);
	auto_pattern_scale->set_suffix("m");
	auto_pattern_scale->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_pattern_value).bind(SNAME("auto_pattern_scale"), 1.0));
	auto_transition_breakup = add_terrain_control(pattern_grid, TTRC("Edge Breakup"), SNAME("TerrainAutoTransitionBreakup"), 0, 100, 1, 55);
	auto_transition_breakup->set_suffix("%");
	auto_transition_breakup->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_pattern_value).bind(SNAME("auto_transition_breakup"), 0.01));
	auto_macro_variation = add_terrain_control(pattern_grid, TTRC("Color Variation"), SNAME("TerrainAutoMacroVariation"), 0, 100, 1, 28);
	auto_macro_variation->set_suffix("%");
	auto_macro_variation->connect(SNAME("value_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_auto_pattern_value).bind(SNAME("auto_macro_variation"), 0.01));

	Button *coastal_auto = memnew(Button(TTRC("Apply Coastal Profile")));
	coastal_auto->set_name("TerrainCoastalAutoProfile");
	coastal_auto->set_tooltip_text(TTRC("Set cliff, shore, and ground-cover ranges around the water elevation. This keeps your hand-painted coverage and can be undone in one step."));
	coastal_auto->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_apply_coastal_auto_material));
	p_parent->add_child(coastal_auto);

	generate_rock_paint_button = memnew(Button);
	generate_rock_paint_button->set_name("GenerateTerrainRockPaint");
	generate_rock_paint_button->set_text(TTRC("Bake Rock Paint"));
	generate_rock_paint_button->set_tooltip_text(TTRC("Write rock to an editable paint layer and turn off live Cliff Rock placement."));
	generate_rock_paint_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_show_generate_rock_paint_dialog));
	p_parent->add_child(generate_rock_paint_button);

	generate_rock_paint_dialog = memnew(ConfirmationDialog);
	generate_rock_paint_dialog->set_name("GenerateTerrainRockPaintDialog");
	generate_rock_paint_dialog->set_title(TTRC("Bake Rock Paint"));
	generate_rock_paint_dialog->set_ok_button_text(TTRC("Generate"));
	generate_rock_paint_dialog->connect(SNAME("confirmed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_generate_rock_paint));
	dock->add_child(generate_rock_paint_dialog);

	VBoxContainer *generate_rock_content = memnew(VBoxContainer);
	generate_rock_paint_dialog->add_child(generate_rock_content);
	Label *generate_rock_description = memnew(Label);
	generate_rock_description->set_text(TTRC("Paint rock on steep slopes and high terrain, then clear the live Cliff Rock assignment. Use Save Terrain to keep the generated paint."));
	generate_rock_description->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	generate_rock_content->add_child(generate_rock_description);
	GridContainer *generate_rock_grid = memnew(GridContainer);
	generate_rock_grid->set_columns(2);
	generate_rock_content->add_child(generate_rock_grid);
	generate_rock_slope = add_terrain_control(generate_rock_grid, TTRC("Minimum Cliff Slope"), SNAME("TerrainRockPaintSlope"), 0, 90, 0.1, 30);
	generate_rock_slope->set_suffix(String::chr(0xb0));
	generate_rock_height = add_terrain_control(generate_rock_grid, TTRC("Minimum Mountain Elevation"), SNAME("TerrainRockPaintElevation"), -10000, 10000, 0.1, 14);
	generate_rock_height->set_suffix("m");
	generate_rock_height->set_tooltip_text(TTRC("Terrain elevation in metres from the terrain's zero height."));
	generate_rock_opacity = add_terrain_control(generate_rock_grid, TTRC("Opacity"), SNAME("TerrainRockPaintOpacity"), 1, 100, 1, 100);
	generate_rock_opacity->set_suffix("%");

}

void CrimsonTerrainEditorPlugin::_build_dock() {
	dock = memnew(EditorDock);
	dock->set_name("TerrainAuthoringDock");
	dock->set_title(TTRC("Terrain"));
	dock->set_layout_key("CrimsonTerrain");
	dock->set_icon_name(SNAME("GridMap"));
	dock->set_default_slot(EditorDock::DOCK_SLOT_LEFT_BR);
	dock->set_available_layouts(EditorDock::DOCK_LAYOUT_ALL);
	dock->set_transient(true);

	MarginContainer *inset = memnew(MarginContainer);
	for (const StringName &margin : { SNAME("margin_left"), SNAME("margin_top"), SNAME("margin_right"), SNAME("margin_bottom") }) {
		inset->add_theme_constant_override(margin, Math::round(6 * EDSCALE));
	}
	dock->add_child(inset);
	VBoxContainer *content = memnew(VBoxContainer);
	content->add_theme_constant_override(SNAME("separation"), Math::round(6 * EDSCALE));
	inset->add_child(content);
	_build_create_controls(content);

	terrain_controls = memnew(VBoxContainer);
	terrain_controls->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	terrain_controls->add_theme_constant_override(SNAME("separation"), Math::round(6 * EDSCALE));
	content->add_child(terrain_controls);

	const Color surface = terrain_editor_color(SNAME("dark_color_1"));
	const Color panel_border = terrain_editor_color(SNAME("contrast_color_1"));
	const Color navigation_accent = terrain_editor_color(SNAME("accent_color"));
	const Color edit_accent = Color(0.39, 0.81, 0.66);
	PanelContainer *header_panel = memnew(PanelContainer);
	header_panel->set_name("TerrainHeader");
	header_panel->add_theme_style_override(SNAME("panel"), terrain_panel_style(surface, panel_border, 8.0f));
	terrain_controls->add_child(header_panel);
	VBoxContainer *header = memnew(VBoxContainer);
	header->add_theme_constant_override(SNAME("separation"), Math::round(2 * EDSCALE));
	header_panel->add_child(header);
	terrain_name = memnew(Label);
	terrain_name->set_name("TerrainContext");
	terrain_name->set_theme_type_variation(SNAME("HeaderSmall"));
	terrain_name->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	header->add_child(terrain_name);
	status = memnew(Label);
	status->set_name("TerrainStatus");
	status->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	status->set_modulate(Color(1, 1, 1, 0.75));
	header->add_child(status);

	HBoxContainer *landscape_modes = memnew(HBoxContainer);
	landscape_modes->set_name("TerrainModes");
	terrain_controls->add_child(landscape_modes);
	HBoxContainer *world_modes = memnew(HBoxContainer);
	world_modes->set_name("TerrainWorldModes");
	terrain_controls->add_child(world_modes);
	Ref<ButtonGroup> mode_group;
	mode_group.instantiate();
	const auto add_mode = [&](HBoxContainer *p_modes, TerrainTab p_tab, const String &p_label, const StringName &p_icon, const String &p_help, const StringName &p_name) {
		Button *mode = memnew(Button(p_label));
		mode->set_name(p_name);
		mode->set_button_icon(terrain_editor_icon(p_icon));
		mode->set_tooltip_text(p_help);
		mode->set_toggle_mode(true);
		mode->set_button_group(mode_group);
		mode->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
		mode->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		mode->set_custom_minimum_size(Vector2(0, 29 * EDSCALE));
		style_terrain_toggle(mode, navigation_accent, p_modes == landscape_modes);
		mode->set_pressed_no_signal(p_tab == TAB_SCULPT);
		mode->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_open_tab).bind(int(p_tab)));
		mode_buttons[p_tab] = mode;
		p_modes->add_child(mode);
	};
	add_mode(landscape_modes, TAB_SETTINGS, TTRC("Manage"), SNAME("Tools"), TTRC("Set the heightfield and standing water."), SNAME("TerrainModeSettings"));
	add_mode(landscape_modes, TAB_SCULPT, TTRC("Sculpt"), SNAME("CurveEdit"), TTRC("Shape terrain heights and slopes."), SNAME("TerrainModeSculpt"));
	add_mode(landscape_modes, TAB_PAINT, TTRC("Paint"), SNAME("Paint"), TTRC("Assign automatic surfaces and paint terrain material layers."), SNAME("TerrainModePaint"));
	add_mode(world_modes, TAB_FOLIAGE, TTRC("Foliage"), SNAME("MultiMeshInstance3D"), TTRC("Place and edit vegetation and props."), SNAME("TerrainModeFoliage"));
	add_mode(world_modes, TAB_RIVERS, TTRC("Rivers"), SNAME("Path3D"), TTRC("Draw river points, edit banks, and shape channels."), SNAME("TerrainModeRivers"));
	add_mode(world_modes, TAB_CAVES, TTRC("Caves"), SNAME("ConcavePolygonShape3D"), TTRC("Build and edit cave networks and chambers."), SNAME("TerrainModeCaves"));

	HBoxContainer *actions = memnew(HBoxContainer);
	actions->set_name("TerrainEditActions");
	terrain_controls->add_child(actions);
	edit_button = memnew(Button);
	edit_button->set_name("EditTerrain");
	edit_button->set_button_icon(terrain_editor_icon(SNAME("Edit")));
	edit_button->set_toggle_mode(true);
	edit_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	edit_button->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	edit_button->set_tooltip_text(TTRC("Enable this tool in the 3D viewport. Press Escape to finish editing."));
	style_terrain_toggle(edit_button, edit_accent);
	edit_button->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_editing));
	actions->add_child(edit_button);

	save_button = memnew(Button);
	save_button->set_name("SaveTerrain");
	save_button->set_text(TTRC("Save"));
	save_button->set_button_icon(terrain_editor_icon(SNAME("Save")));
	save_button->set_tooltip_text(TTRC("Save the current scene and its terrain data."));
	save_button->set_accessibility_name(TTRC("Save Terrain Scene"));
	save_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_save_terrain));
	actions->add_child(save_button);

	PanelContainer *edit_state = memnew(PanelContainer);
	edit_state->set_name("TerrainViewportState");
	edit_state->add_theme_style_override(SNAME("idle"), terrain_panel_style(surface, panel_border, 6.0f));
	edit_state->add_theme_style_override(SNAME("editing"), terrain_panel_style(surface.lerp(edit_accent, 0.13f), edit_accent, 6.0f));
	terrain_controls->add_child(edit_state);
	edit_status = memnew(Label);
	edit_status->set_name("TerrainEditStatus");
	edit_status->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	edit_state->add_child(edit_status);

	_build_landscape_visualization_controls();

	region_selection_controls = memnew(HBoxContainer);
	region_selection_controls->set_name("TerrainRegionSelectionControls");
	terrain_controls->add_child(region_selection_controls);
	region_use_selection = memnew(CheckBox);
	region_use_selection->set_name("TerrainUseRegionSelection");
	region_use_selection->set_text(TTRC("Use Selection"));
	region_use_selection->set_tooltip_text(TTRC("Limit sculpting and material painting using the painted selection."));
	region_use_selection->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_region_selection_usage));
	region_selection_controls->add_child(region_use_selection);
	region_invert_selection = memnew(CheckBox);
	region_invert_selection->set_name("TerrainInvertRegionSelection");
	region_invert_selection->set_text(TTRC("Invert"));
	region_invert_selection->set_tooltip_text(TTRC("Protect the highlighted area and edit outside it. Partially selected samples receive a proportionally weaker edit."));
	region_invert_selection->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_region_selection_inversion));
	region_selection_controls->add_child(region_invert_selection);
	region_selection_controls->hide();

	done_button = memnew(Button(TTRC("Done Editing Terrain")));
	done_button->set_name("DoneEditingTerrain");
	done_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_editing).bind(false));
	done_button->hide();
	add_control_to_container(CONTAINER_SPATIAL_EDITOR_MENU, done_button);

	tabs = memnew(TabContainer);
	tabs->set_name("TerrainAuthoringTabs");
	tabs->set_tabs_visible(false);
	tabs->set_use_hidden_tabs_for_min_size(false);
	tabs->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	tabs->add_theme_style_override(SNAME("panel"), terrain_panel_style(surface, panel_border, 0.0f));
	terrain_controls->add_child(tabs);
	edit_layers_sculpt_page = add_scroll_tab(tabs, "Sculpt", TTRC("Sculpt"));
	_build_edit_layers_panel(edit_layers_sculpt_page);
	_build_sculpt_tab(edit_layers_sculpt_page);
	edit_layers_paint_page = add_scroll_tab(tabs, "Surface", TTRC("Paint"));
	_build_surface_tab(edit_layers_paint_page);
	sculpt_brush_profile.falloff_curve->connect(SNAME("item_selected"), callable_mp(paint_brush_profile.falloff_curve, &OptionButton::select));
	paint_brush_profile.falloff_curve->connect(SNAME("item_selected"), callable_mp(sculpt_brush_profile.falloff_curve, &OptionButton::select));
	paint_radius->share(sculpt_region_radius);
	paint_strength->share(sculpt_region_strength);
	paint_falloff->share(sculpt_region_falloff);
	smooth_filter_radius->share(paint_filter_radius);
	smooth_preserve_detail->share(paint_detail_scale);
	smooth_detail_enabled->connect(SNAME("toggled"), callable_mp(static_cast<BaseButton *>(paint_detail_smoothing), &BaseButton::set_pressed));
	paint_detail_smoothing->connect(SNAME("toggled"), callable_mp(static_cast<BaseButton *>(smooth_detail_enabled), &BaseButton::set_pressed));
	for (SpinBox *kernel : { smooth_filter_radius, paint_filter_radius }) {
		kernel->set_suffix(TTRC("samples"));
		kernel->set_tooltip_text(TTRC("Radius of the averaging filter in terrain samples. Sculpt and Paint share this setting."));
	}
	for (SpinBox *scale : { smooth_preserve_detail, paint_detail_scale }) {
		scale->set_custom_arrow_step(0.01);
		scale->set_tooltip_text(TTRC("Controls the scale of detail filtered while smoothing. Sculpt and Paint share this setting."));
	}
	flatten_direction->connect(SNAME("item_selected"), callable_mp(paint_flatten_direction, &OptionButton::select));
	paint_flatten_direction->connect(SNAME("item_selected"), callable_mp(flatten_direction, &OptionButton::select));
	paint_flatten_direction->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_sculpt_controls).unbind(1));
	noise_wavelength->share(paint_noise_wavelength);
	noise_direction->connect(SNAME("item_selected"), callable_mp(paint_noise_direction, &OptionButton::select));
	paint_noise_direction->connect(SNAME("item_selected"), callable_mp(noise_direction, &OptionButton::select));
	for (SpinBox *scale : { noise_wavelength, paint_noise_wavelength }) {
		scale->set_suffix(TTRC("samples"));
		scale->set_custom_arrow_step(0.1);
		scale->set_tooltip_text(TTRC("Controls the size of the noise pattern in terrain samples. Sculpt and Paint share this setting."));
	}
	// Alpha stamps and Patterns use the same mask and transform in both authoring modes.
	const Pair<SpinBox *, SpinBox *> shared_texture_ranges[] = {
		{ sculpt_brush_profile.rotation, paint_brush_profile.rotation },
		{ sculpt_brush_profile.scale, paint_brush_profile.scale },
		{ sculpt_brush_profile.pan_u, paint_brush_profile.pan_u },
		{ sculpt_brush_profile.pan_v, paint_brush_profile.pan_v },
		{ sculpt_brush_profile.origin_x, paint_brush_profile.origin_x },
		{ sculpt_brush_profile.origin_z, paint_brush_profile.origin_z },
		{ sculpt_brush_profile.world_rotation, paint_brush_profile.world_rotation },
		{ sculpt_brush_profile.repeat_size, paint_brush_profile.repeat_size },
	};
	for (const auto &field : shared_texture_ranges) {
		field.first->share(field.second);
	}
	const Pair<CheckBox *, CheckBox *> shared_texture_toggles[] = {
		{ sculpt_brush_profile.auto_rotate, paint_brush_profile.auto_rotate },
		{ sculpt_brush_profile.world_space, paint_brush_profile.world_space },
		{ sculpt_brush_profile.center_on_origin, paint_brush_profile.center_on_origin },
	};
	for (const auto &field : shared_texture_toggles) {
		field.first->connect(SNAME("toggled"), callable_mp(static_cast<BaseButton *>(field.second), &BaseButton::set_pressed_no_signal));
		field.second->connect(SNAME("toggled"), callable_mp(static_cast<BaseButton *>(field.first), &BaseButton::set_pressed_no_signal));
	}
	sculpt_brush_profile.channel->connect(SNAME("item_selected"), callable_mp(paint_brush_profile.channel, &OptionButton::select));
	paint_brush_profile.channel->connect(SNAME("item_selected"), callable_mp(sculpt_brush_profile.channel, &OptionButton::select));
	sculpt_brush_profile.texture->connect(SNAME("resource_changed"), callable_mp(paint_brush_profile.texture, &EditorResourcePicker::set_edited_resource));
	paint_brush_profile.texture->connect(SNAME("resource_changed"), callable_mp(sculpt_brush_profile.texture, &EditorResourcePicker::set_edited_resource));
	tabs->add_child(_build_foliage_tab());
	tabs->set_tab_title(TAB_FOLIAGE, TTRC("Foliage"));
	foliage_tool->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_edit_status).unbind(1));
	_build_settings_tab(add_scroll_tab(tabs, "Settings", TTRC("Manage")));
	component_brush_size->share(sculpt_brush_profile.component_size);
	component_brush_size->share(paint_brush_profile.component_size);
	VBoxContainer *rivers = add_scroll_tab(tabs, "Rivers", TTRC("Rivers"));
	river_editor = memnew(CrimsonTerrainRiverEditor);
	river_editor->set_begin_editing(callable_mp(this, &CrimsonTerrainEditorPlugin::_set_editing).bind(true));
	river_editor->set_drawing_changed(callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_edit_status));
	rivers->add_child(river_editor);
	cave_editor = memnew(CrimsonTerrainCaveEditor);
	cave_editor->build(add_scroll_tab(tabs, "Caves", TTRC("Caves")));
	tabs->connect(SNAME("tab_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_tab_changed));
	_refresh_edit_status();

}

CrimsonTerrainEditorPlugin *CrimsonTerrainEditorPlugin::instance = nullptr;

void CrimsonTerrainEditorPlugin::end_editing_for(const CrimsonTerrain *p_terrain) {
	if (instance && instance->editing && instance->_get_terrain() == p_terrain) {
		instance->_set_editing(false);
	}
}

void CrimsonTerrainEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			instance = this;
			_build_dock();
			add_dock(dock);
			_load_landscape_preferences();
			if (Node3DEditor *editor = Node3DEditor::get_singleton()) {
				Ref<CrimsonRiverGizmoPlugin> gizmo;
				gizmo.instantiate();
				river_gizmo = gizmo;
				editor->add_gizmo_plugin(river_gizmo);
			}
			EditorDockManager::get_singleton()->set_dock_enabled(dock, false);
			set_input_event_forwarding_always_enabled();
			set_force_draw_over_forwarding_enabled();
			EditorNode::get_singleton()->get_editor_selection()->connect(SNAME("selection_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_update_selection));
			EditorNode::get_singleton()->connect(SNAME("scene_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_update_selection));
			_update_selection();
		} break;
		case NOTIFICATION_EXIT_TREE: {
			instance = nullptr;
			if (river_gizmo.is_valid() && Node3DEditor::get_singleton()) {
				Node3DEditor::get_singleton()->remove_gizmo_plugin(river_gizmo);
			}
			river_gizmo.unref();
			_finish_stroke();
			_finish_component_stroke();
			_save_landscape_preferences();
			_clear_foliage_selection();
			EditorNode::get_singleton()->get_editor_plugins_force_input_forwarding()->remove_plugin(this);
			EditorNode::get_singleton()->get_editor_plugins_force_over()->remove_plugin(this);
			EditorNode::get_singleton()->get_editor_selection()->disconnect(SNAME("selection_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_update_selection));
			EditorNode::get_singleton()->disconnect(SNAME("scene_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_update_selection));
			if (CrimsonTerrain *terrain = _get_terrain()) {
				terrain->disconnect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
				terrain->disconnect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
				terrain->disconnect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
				terrain->disconnect(SNAME("terrain_component_residency_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_filtered_paint_target_refresh));
				terrain->disconnect(SNAME("paint_layer_hardness_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layer_hardness));
				terrain->disconnect(SNAME("foliage_types_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_palette));
				terrain->disconnect(SNAME("water_settings_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
				terrain->disconnect(SNAME("height_region_mask_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_region_selection_preview));
			}
			_remove_region_selection_preview();
			_remove_brush_ring();
			remove_control_from_container(CONTAINER_SPATIAL_EDITOR_MENU, done_button);
			memdelete(done_button);
			done_button = nullptr;
			_dispose_foliage_tab();
			river_editor->set_context(nullptr, nullptr, false);
			cave_editor->set_active(false);
			cave_editor->set_terrain(nullptr);
			memdelete(cave_editor);
			cave_editor = nullptr;
			river_editor = nullptr;
			remove_dock(dock);
			memdelete(dock);
			dock = nullptr;
			paint_target_list = nullptr;
			remove_material_button = nullptr;
			paint_target_refresh_pending = false;
		} break;
		case NOTIFICATION_APPLICATION_FOCUS_OUT: {
			_finish_new_landscape_resize(true);
			_finish_component_stroke();
			if (landscape_stroke_camera_id.is_valid()) {
				_finish_stroke();
			}
			_save_landscape_preferences();
		} break;
		case NOTIFICATION_PROCESS: {
			if (landscape_stroke_camera_id.is_valid()) {
				_process_landscape_stroke();
			} else if (foliage_stroke_camera_id.is_valid()) {
				_process_foliage_stroke();
			}
			if (paint_hover_terrain.is_valid()) {
				_update_landscape_paint_hover();
			}
		} break;
	}
}

CrimsonTerrain *CrimsonTerrainEditorPlugin::_get_terrain() const {
	return terrain_id.is_valid() ? ObjectDB::get_instance<CrimsonTerrain>(terrain_id) : nullptr;
}

void CrimsonTerrainEditorPlugin::_update_selection() {
	Node *root = get_editor_interface()->get_edited_scene_root();
	const List<Node *> nodes = EditorNode::get_singleton()->get_editor_selection()->get_full_selected_node_list();
	Node *selected = nodes.size() == 1 ? nodes.front()->get() : nullptr;
	CrimsonTerrain *next = nullptr;
	CrimsonRiver *selected_river = nullptr;
	bool selected_cave = false;
	if (root && selected && (root == selected || root->is_ancestor_of(selected))) {
		for (Node *node = selected; node; node = node->get_parent()) {
			if (!selected_river) {
				selected_river = Object::cast_to<CrimsonRiver>(node);
			}
			selected_cave = selected_cave || node->is_class(SNAME("Cave")) || node->is_class(SNAME("CaveWorkshop"));
			if (CrimsonTerrain *terrain = Object::cast_to<CrimsonTerrain>(node)) {
				if (node == selected || selected_river || selected_cave) {
					next = terrain;
				}
				break;
			}
			if (selected_river || selected_cave) {
				if (StreamingWorld *world = Object::cast_to<StreamingWorld>(node)) {
					next = world->get_heightfield_terrain();
					break;
				}
			}
			if (node == root) {
				break;
			}
		}
	}
	CrimsonTerrain *previous_terrain = _get_terrain();
	if (!next && root && previous_terrain && (root == previous_terrain || root->is_ancestor_of(previous_terrain))) {
		next = previous_terrain;
	}
	if (!next && root && (selected_river || selected_cave)) {
		next = find_editable_terrain(root);
	}

	const ObjectID next_id = next ? next->get_instance_id() : ObjectID();
	const bool changed_terrain = terrain_id != next_id;
	if (changed_terrain || (previous_terrain && !nodes.find(previous_terrain))) {
		_finish_new_landscape_resize(true);
	}
	if (editing && (changed_terrain || !root || root->get_instance_id() != locked_scene_id)) {
		_set_editing(false);
	}
	if (changed_terrain) {
		_finish_stroke();
		_clear_foliage_selection();
		if (CrimsonTerrain *previous = _get_terrain()) {
			previous->set_landscape_visualization_mode(CrimsonTerrain::LandscapeVisualizationMode::SURFACE);
			previous->disconnect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			previous->disconnect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			previous->disconnect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
			previous->disconnect(SNAME("terrain_component_residency_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_filtered_paint_target_refresh));
			previous->disconnect(SNAME("paint_layer_hardness_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layer_hardness));
			previous->disconnect(SNAME("foliage_types_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_palette));
			previous->disconnect(SNAME("water_settings_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			previous->disconnect(SNAME("height_region_mask_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_region_selection_preview));
		}
		_remove_region_selection_preview();
		_remove_brush_ring();
		terrain_id = next_id;
		selected_foliage_type = -1;
		inactive_foliage_types.clear();
		EditorDockManager::get_singleton()->set_dock_enabled(dock, next != nullptr);
		if (next) {
			const TypedArray<CrimsonFoliageType> types = next->get_foliage_types();
			for (int i = 0; i < types.size(); ++i) {
				if (Ref<CrimsonFoliageType>(types[i]).is_valid()) {
					if (selected_foliage_type < 0) {
						selected_foliage_type = i;
					} else {
						inactive_foliage_types.insert(i);
					}
				}
			}
			water_level->set_value_no_signal(next->get_water_level());
			next->connect(SNAME("terrain_cells_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			next->connect(SNAME("terrain_edited"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			next->connect(SNAME("paint_layers_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layers));
			next->connect(SNAME("terrain_component_residency_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_filtered_paint_target_refresh));
			next->connect(SNAME("paint_layer_hardness_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_paint_layer_hardness));
			next->connect(SNAME("foliage_types_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh_foliage_palette));
			next->connect(SNAME("water_settings_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_refresh));
			next->connect(SNAME("height_region_mask_changed"), callable_mp(this, &CrimsonTerrainEditorPlugin::_queue_region_selection_preview));
			dock->make_visible();
		}
		_refresh_paint_layers();
		_change_landscape_visualization_mode(landscape_visualization_picker->get_selected());
		_refresh_foliage_palette();
		_refresh();
	} else {
		_refresh_landscape_resize();
		_refresh_terrain_map_scope();
		_refresh_component_move_tools();
	}
	if (next && (selected_river || selected_cave)) {
		_open_tab(selected_cave ? TAB_CAVES : TAB_RIVERS);
		dock->make_visible();
	}
	_update_authoring_tools();
	if (selected_river && next) {
		river_editor->select_river(selected_river);
	}
	cave_editor->selection_changed();
}

void CrimsonTerrainEditorPlugin::_refresh() {
	_refresh_flatten_numeric_sliders();
	_queue_edit_layers_refresh();
	_queue_filtered_paint_target_refresh();
	_refresh_clear_visibility_targets();
	_refresh_paint_subtractive();
	_queue_region_selection_preview();
	_refresh_landscape_resize();
	_refresh_terrain_map_scope();
	_refresh_component_move_tools();
	CrimsonTerrain *terrain = _get_terrain();
	if (sculpt_mode == BrushMode::RAMP) {
		apply_ramp_button->set_disabled(!_can_apply_ramp(terrain));
	}
	if (!terrain) {
		terrain_name->set_text(String());
		status->set_text(String());
		return;
	}
	terrain_name->set_text(terrain->get_name());
	terrain_name->set_tooltip_text(String(terrain->get_path()));
	const bool has_terrain = terrain->has_terrain();
	if (has_terrain && create_controls->is_visible()) {
		update_overlays();
	}
	create_controls->set_visible(!has_terrain);
	terrain_controls->set_visible(has_terrain);

	if (!has_terrain) {
		if (editing) {
			_set_editing(false);
		}
		_refresh_new_terrain_fields();
		return;
	}

	_refresh_landscape_contribution_target();
	edit_water_level->set_value_no_signal(terrain->get_water_level());
	edit_water_enabled->set_pressed_no_signal(terrain->get_water_enabled());
	edit_water_level->set_editable(terrain->get_water_enabled());
	const int active_resolution = terrain->get_height_segments_per_cell();
	if (sculpt_resolution_option->get_item_count() == 0 || sculpt_resolution_option->get_item_id(0) != active_resolution) {
		sculpt_resolution_option->clear();
		for (int factor : { 1, 2, 4 }) {
			const int candidate = active_resolution * factor;
			if (CrimsonTerrain::can_refine_height_resolution(active_resolution, candidate)) {
				sculpt_resolution_option->add_item(vformat(TTR("%d Quads per Component"), candidate), candidate);
			}
		}
	}
	sculpt_resolution_option->select(sculpt_resolution_option->get_item_index(terrain->get_sculpt_resolution()));
	const String spacing = String::num(real_t(terrain->get_cell_size()) / active_resolution, 2);
	if (terrain->get_sculpt_resolution() > active_resolution) {
		const String pending_spacing = String::num(real_t(terrain->get_cell_size()) / terrain->get_sculpt_resolution(), 2);
		sculpt_spacing->set_text(vformat(TTR("Height samples: %s m apart. Next sculpt: %s m."), spacing, pending_spacing));
	} else {
		sculpt_spacing->set_text(vformat(TTR("Height samples: %s m apart"), spacing));
	}
	region_clear_mask_button->set_visible(terrain->has_height_region_mask());
	const Vector2i count = terrain->get_cell_count();
	const bool dirty = terrain->has_unsaved_changes();
	const Vector2i size = count * terrain->get_cell_size();
	status->set_text(vformat(TTR("%d x %d m"), size.x, size.y));
	status->set_tooltip_text(vformat(TTR("%d x %d streamed cells in %s"), count.x, count.y, terrain->get_storage_path()));
	if (dirty != save_button->has_theme_color_override(SNAME("font_color"))) {
		save_button->set_text(dirty ? TTR("Save *") : TTR("Save"));
		save_button->set_tooltip_text(dirty ? TTR("Save unsaved terrain changes and the current scene.") : TTR("Save the current scene and its terrain data."));
		save_button->set_accessibility_name(dirty ? TTR("Save Unsaved Terrain Changes") : TTR("Save Terrain Scene"));
		if (dirty) {
			const Color base = terrain_editor_color(SNAME("dark_color_2"));
			const Color dirty_color = base.get_luminance() < 0.5f ? Color(1.0, 0.78, 0.40) : Color(0.40, 0.20, 0.03);
			save_button->add_theme_color_override(SNAME("font_color"), dirty_color);
			save_button->add_theme_color_override(SNAME("font_hover_color"), dirty_color);
		} else {
			save_button->remove_theme_color_override(SNAME("font_color"));
			save_button->remove_theme_color_override(SNAME("font_hover_color"));
		}
	}
}

void CrimsonTerrainEditorPlugin::_use_world_size() {
	new_match_world->set_pressed_no_signal(true);
	_refresh_new_terrain_fields();
	cells_x->set_value(cells_x->get_max());
	cells_z->set_value(cells_z->get_max());
}

void CrimsonTerrainEditorPlugin::_refresh_new_terrain_fields() {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	const StreamingWorld *world = Object::cast_to<StreamingWorld>(terrain->get_parent());
	const bool matched = world && new_match_world->is_pressed();
	const int quads = matched ? terrain->get_sculpt_resolution() : new_section_quads->get_selected_id() * new_sections_per_component->get_selected_id();
	const int max_axis = MIN(CrimsonTerrain::MAX_CELLS_PER_AXIS, 8191 / quads);
	const Vector2 scale = _get_new_landscape_horizontal_scale(world != nullptr);
	const real_t requested_width = quads * scale.x;
	const int width = matched ? world->get_cell_size() : MAX(1, int(Math::round(requested_width)));
	const Vector2i extent_limit(max_axis, max_axis);
	const Vector2i maximum = world ? extent_limit.min(world->get_world_size() / width) : extent_limit;
	cells_x->set_max(MAX(maximum.x, 1));
	cells_z->set_max(MAX(maximum.y, 1));
	show_terrain_control(new_match_world, world != nullptr);
	for (Control *control : { static_cast<Control *>(new_section_quads), static_cast<Control *>(new_sections_per_component), static_cast<Control *>(new_horizontal_scale) }) {
		show_terrain_control(control, !matched);
	}
	show_terrain_control(new_horizontal_scale_z, !world);
	show_terrain_control(new_link_horizontal_scale, !world);
	new_horizontal_scale_z->set_editable(!new_link_horizontal_scale->is_pressed());
	if (new_link_horizontal_scale->is_pressed()) {
		new_horizontal_scale_z->set_value_no_signal(new_horizontal_scale->get_value());
	}
	show_terrain_control(new_elevation_scale, true);
	show_terrain_control(water_level, matched);
	world_size_button->set_visible(world != nullptr);
	if (world) {
		const Vector2i grid_count = world->get_world_size() / world->get_cell_size();
		world_size_button->set_disabled(grid_count.x < 1 || grid_count.y < 1 || grid_count.x > CrimsonTerrain::MAX_CELLS_PER_AXIS || grid_count.y > CrimsonTerrain::MAX_CELLS_PER_AXIS || grid_count * world->get_cell_size() != world->get_world_size());
	}
	const bool blocked_by_authored_grid = world && !matched && width != world->get_cell_size() &&
			(world->get_child_count() > 1 || !world->get_test_cells().is_empty());
	const bool fractional_world_width = world && !matched && (!Math::is_equal_approx(requested_width, real_t(width)) || width < 8 || width > 2048);
	const bool importing = _uses_new_landscape_import();
	create_button->set_text(importing ? TTR("Import Terrain") : TTR("Create Terrain"));
	create_button->set_disabled(maximum.x < 1 || maximum.y < 1 || blocked_by_authored_grid || fractional_world_width || (importing && !_new_landscape_import_ready()));
	if (blocked_by_authored_grid) {
		create_status->set_text(TTR("Match the streaming grid to preserve the world's authored content."));
	} else if (fractional_world_width) {
		create_status->set_text(TTR("Streaming components must cover a whole number of metres from 8 to 2048."));
	} else if (importing && create_button->is_disabled() && !_new_landscape_import_ready()) {
		create_status->set_text(_new_landscape_import_issue());
	} else {
		const Vector2i samples = Vector2i(cells_x->get_value(), cells_z->get_value()) * quads + Vector2i(1, 1);
		if (world || Math::is_equal_approx(scale.x, scale.y)) {
			const real_t spacing = matched ? real_t(width) / quads : scale.x;
			create_status->set_text(vformat(TTR("%d x %d vertices at %s m spacing"), samples.x, samples.y, String::num(spacing, 3)));
		} else {
			create_status->set_text(vformat(TTR("%d x %d vertices at %s x %s m spacing"), samples.x, samples.y,
					String::num(scale.x, 3), String::num(scale.y, 3)));
		}
	}
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_create_terrain() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain->has_terrain()) {
		return;
	}
	StreamingWorld *world = Object::cast_to<StreamingWorld>(terrain->get_parent());
	const Vector2i count(int(cells_x->get_value()), int(cells_z->get_value()));
	const bool matched_grid = world && new_match_world->is_pressed();
	const int section_size = new_section_quads->get_selected_id();
	const int sections = new_sections_per_component->get_selected_id();
	const int quads = matched_grid ? terrain->get_sculpt_resolution() : section_size * sections;
	const Vector2 scale_xz = _get_new_landscape_horizontal_scale(world != nullptr);
	const real_t scale_y = new_elevation_scale->get_value() / 100.0;
	const int tile_width = matched_grid ? world->get_cell_size() : (world ? int(Math::round(quads * scale_xz.x)) : quads);
	if (create_button->is_disabled()) {
		return;
	}
	const int previous_world_cell_size = world ? world->get_cell_size() : 0;
	const Transform3D original_transform = terrain->get_transform();
	const real_t original_water_level = terrain->get_water_level();
	const bool original_water_enabled = terrain->get_water_enabled();
	PackedFloat32Array imported_heights;
	Dictionary imported_weights, imported_materials, imported_modes;
	const bool importing = _uses_new_landscape_import();
	const Vector2i import_size = count * quads + Vector2i(1, 1);
	if (importing) {
		const Error import_error = _get_new_landscape_import_heights(import_size, imported_heights);
		if (import_error != OK) {
			create_status->set_text(vformat(TTR("Could not import the heightmap (error %d)."), import_error));
			return;
		}
		const Error weights_error = _get_new_landscape_import_weights(import_size, imported_weights, imported_materials, imported_modes);
		if (weights_error != OK) {
			create_status->set_text(vformat(TTR("Could not prepare the weight maps (error %d)."), weights_error));
			return;
		}
	}
	if (terrain->create_landscape_from_data(count, tile_width, quads, imported_heights, imported_weights, true)) {
		const Dictionary original_modes = terrain->get(SNAME("paint_target_blend_modes"));
		Dictionary next_modes = original_modes.duplicate();
		Dictionary original_materials;
		for (const KeyValue<Variant, Variant> &entry : imported_modes) {
			if (terrain->get_paint_target_blend_mode(entry.key) != int(entry.value)) {
				next_modes[entry.key] = entry.value;
			}
		}
		if (next_modes != original_modes) {
			terrain->set(SNAME("paint_target_blend_modes"), next_modes);
		}
		for (const KeyValue<Variant, Variant> &entry : imported_materials) {
			original_materials[entry.key] = terrain->get_paint_target_material(entry.key);
			terrain->set_paint_target_material(entry.key, entry.value);
		}
		if (world && !matched_grid) {
			world->set_cell_size(tile_width);
		}
		const Vector2 horizontal_node_scale = world ? Vector2(1, 1) : scale_xz;
		terrain->set_scale(terrain->get_scale() * Vector3(horizontal_node_scale.x, scale_y, horizontal_node_scale.y));
		if (!world) {
			const Vector3 center = terrain->get_position();
			const Vector3 half_extent(count.x * tile_width * 0.5, 0, count.y * tile_width * 0.5);
			terrain->set_position(center - terrain->get_basis().xform(half_extent));
		}
		terrain->set_meta(SNAME("landscape_quads_per_section"), matched_grid ? quads : section_size);
		terrain->set_meta(SNAME("landscape_sections_per_component_axis"), matched_grid ? 1 : sections);
		// The streaming sea level is a world height. The stored plane uses terrain-local Y.
		terrain->set_water_level(world ? water_level->get_value() / scale_y : water_level->get_value());
		terrain->set_water_enabled(matched_grid);
		EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
		undo->create_action(importing ? TTR("Import Landscape") : TTR("Create Landscape"), UndoRedo::MERGE_DISABLE, terrain);
		undo->add_do_method(terrain, SNAME("_create_landscape_from_data"), count, tile_width, quads, imported_heights, imported_weights, true);
		if (next_modes != original_modes) {
			undo->add_do_property(terrain, SNAME("paint_target_blend_modes"), next_modes);
		}
		for (const KeyValue<Variant, Variant> &entry : imported_materials) {
			undo->add_do_method(terrain, SNAME("set_paint_target_material"), entry.key, entry.value);
		}
		undo->add_do_property(terrain, SNAME("transform"), terrain->get_transform());
		undo->add_do_method(terrain, SNAME("set_meta"), SNAME("landscape_quads_per_section"), matched_grid ? quads : section_size);
		undo->add_do_method(terrain, SNAME("set_meta"), SNAME("landscape_sections_per_component_axis"), matched_grid ? 1 : sections);
		undo->add_do_method(terrain, SNAME("set_water_level"), terrain->get_water_level());
		undo->add_do_method(terrain, SNAME("set_water_enabled"), matched_grid);
		undo->add_undo_method(terrain, SNAME("_undo_create_landscape"));
		if (next_modes != original_modes) {
			undo->add_undo_property(terrain, SNAME("paint_target_blend_modes"), original_modes);
		}
		for (const KeyValue<Variant, Variant> &entry : original_materials) {
			undo->add_undo_method(terrain, SNAME("set_paint_target_material"), entry.key, entry.value);
		}
		undo->add_undo_property(terrain, SNAME("transform"), original_transform);
		undo->add_undo_method(terrain, SNAME("set_water_level"), original_water_level);
		undo->add_undo_method(terrain, SNAME("set_water_enabled"), original_water_enabled);
		if (world && !matched_grid) {
			undo->add_do_method(world, SNAME("set_cell_size"), tile_width);
			undo->add_undo_method(world, SNAME("set_cell_size"), previous_world_cell_size);
		}
		UndoRedo *history = undo->get_history_for_object(terrain).undo_redo;
		history->add_do_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_activate_new_landscape_sculpt).bind(terrain));
		undo->commit_action(false);
		_refresh();
		_activate_new_landscape_sculpt(terrain);
	} else {
		create_status->set_text(TTR("Could not initialize the landscape from the selected sources."));
	}
}

void CrimsonTerrainEditorPlugin::_activate_new_landscape_sculpt(CrimsonTerrain *p_terrain) {
	if (!p_terrain || p_terrain != _get_terrain() || !p_terrain->has_terrain()) {
		return;
	}
	_open_tab(TAB_SCULPT);
	_sculpt_tool_changed(int(BrushMode::RAISE));
	_set_editing(true);
}

void CrimsonTerrainEditorPlugin::_save_terrain() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	_finish_stroke();
	const Node *root = get_editor_interface()->get_edited_scene_root();
	if (!root || root->get_scene_file_path().is_empty()) {
		EditorNode::get_singleton()->show_warning(TTR("Save the scene before saving its terrain."));
		return;
	}
	const Error err = terrain->save_terrain();
	if (err != OK) {
		EditorNode::get_singleton()->show_warning(vformat(TTR("Could not save terrain at %s."), terrain->get_storage_path()));
		return;
	}
	get_editor_interface()->save_scene();
	EditorFileSystem::get_singleton()->scan();
	_refresh();
}

bool CrimsonTerrainEditorPlugin::_is_painting() const {
	return tabs->get_current_tab() == TAB_PAINT;
}

bool CrimsonTerrainEditorPlugin::_is_foliage_tab() const {
	return tabs->get_current_tab() == TAB_FOLIAGE;
}

void CrimsonTerrainEditorPlugin::_set_editing(bool p_enabled) {
	const Node *root = get_editor_interface()->get_edited_scene_root();
	const CrimsonTerrain *terrain = _get_terrain();
	const int tab = tabs->get_current_tab();
	const bool allows_editing = tab != TAB_CAVES;
	p_enabled = p_enabled && allows_editing && terrain && terrain->has_terrain() && root && (root == terrain || root->is_ancestor_of(terrain));
	if (p_enabled) {
		CrimsonLandscapeSplineEditorPlugin::end_editing_for(terrain);
	}
	if (editing != p_enabled) {
		_finish_stroke();
		_finish_component_stroke();
		component_hover = Rect2i();
		_cancel_ramp();
		_cancel_sculpt_region();
		editing = p_enabled;
		locked_scene_id = p_enabled ? root->get_instance_id() : ObjectID();
		_hide_brush_ring();
		if (!editing) {
			_clear_foliage_selection();
		}
	}
	_refresh_edit_status();
	_update_authoring_tools();
}

void CrimsonTerrainEditorPlugin::_open_tab(int p_tab) {
	tabs->set_current_tab(p_tab);
}

void CrimsonTerrainEditorPlugin::_refresh_edit_status() {
	_queue_edit_layers_refresh();
	_refresh_component_move_tools();
	const int tab = tabs->get_current_tab();
	if (tab < 0 || tab >= TAB_COUNT) {
		return;
	}
	_refresh_landscape_contribution_target();
	for (int index = 0; index < TAB_COUNT; index++) {
		mode_buttons[index]->set_pressed_no_signal(index == tab);
	}
	const bool allows_editing = tab != TAB_CAVES;
	edit_button->set_visible(allows_editing);
	edit_button->set_pressed_no_signal(editing);
	edit_button->set_text(editing ? TTR("Done Editing") : TTR("Edit in Viewport"));
	done_button->set_visible(editing);
	PanelContainer *state = Object::cast_to<PanelContainer>(edit_status->get_parent());
	state->set_visible(allows_editing);
	const Ref<StyleBox> style = state->get_theme_stylebox(editing ? SNAME("editing") : SNAME("idle"));
	if (state->get_theme_stylebox(SNAME("panel")) != style) {
		state->add_theme_style_override(SNAME("panel"), style);
	}

	String tool_name = mode_buttons[tab]->get_text();
	if (tab == TAB_SCULPT) {
		Button *const *primary = sculpt_primary_tools.getptr(int(sculpt_mode));
		tool_name = primary ? (*primary)->get_text() : sculpt_more_tools->get_text();
	} else if (tab == TAB_FOLIAGE && foliage_tool) {
		tool_name = vformat(TTR("Foliage / %s"), foliage_tool->get_text());
	} else if (tab == TAB_PAINT && paint_operation) {
		tool_name = paint_operation->get_text();
	} else if (tab == TAB_SETTINGS && component_tool_picker) {
		tool_name = component_tool_picker->get_text();
	}
	String state_text;
	if (tab == TAB_RIVERS && editing && river_editor && river_editor->is_drawing()) {
		state_text = TTR("Drawing River Points");
	} else {
		state_text = editing ? vformat(TTR("Editing: %s"), tool_name) : vformat(TTR("Ready: %s"), tool_name);
	}
	edit_status->set_text(state_text);
	state->set_tooltip_text(editing ? TTR("This tool is active in the 3D viewport. Press Escape to finish the current operation.") : TTR("Select Edit in Viewport to use this tool in the 3D view."));
	_refresh_flatten_target_preview();
	_queue_region_selection_preview();
}

void CrimsonTerrainEditorPlugin::_update_authoring_tools() {
	CrimsonTerrain *terrain = _get_terrain();
	Node *root = get_editor_interface()->get_edited_scene_root();
	const int tab = tabs->get_current_tab();
	river_editor->set_context(terrain, root, editing && tab == TAB_RIVERS);
	cave_editor->set_terrain(terrain);
	cave_editor->set_active(terrain && tab == TAB_CAVES);
}

void CrimsonTerrainEditorPlugin::_tab_changed(int p_tab) {
	_finish_stroke();
	_finish_component_stroke();
	component_hover = Rect2i();
	_cancel_ramp();
	_cancel_sculpt_region();
	_hide_brush_ring();
	if (p_tab == TAB_SCULPT) {
		_refresh_sculpt_controls();
	} else if (p_tab == TAB_PAINT) {
		_refresh_paint_brush_controls();
	}
	if (!_is_foliage_tab()) {
		_clear_foliage_selection();
	}
	if (editing && (p_tab == TAB_SETTINGS || p_tab == TAB_CAVES)) {
		_set_editing(false);
	} else {
		_refresh_edit_status();
		_update_authoring_tools();
	}
}

void CrimsonTerrainEditorPlugin::_set_paint_target_visible(bool p_visible) {
	const int operation = paint_operation->get_selected_id();
	show_landscape_numeric_control(paint_opacity, p_visible && (operation == 0 || operation == 3));
}

CrimsonTerrainEditorPlugin::BrushMode CrimsonTerrainEditorPlugin::_paint_viewport_tool() const {
	switch (paint_operation->get_selected_id()) {
		case PAINT_TOOL_VISIBILITY:
			return BrushMode::VISIBILITY;
		case PAINT_TOOL_REGION_SELECTION:
			return BrushMode::REGION_MASK;
		default:
			return BrushMode::PAINT;
	}
}

void CrimsonTerrainEditorPlugin::_refresh_paint_operation_controls() {
	_finish_stroke();
	const int operation = paint_operation->get_selected_id();
	const bool smooth = operation == 1;
	const bool noise = operation == 3;
	const bool weight_tool = _paint_viewport_tool() == BrushMode::PAINT;
	const bool visibility = operation == PAINT_TOOL_VISIBILITY;
	if (!weight_tool) {
		paint_allow_list_modifier = 0;
	}
	show_landscape_numeric_control(paint_strength, operation != PAINT_TOOL_VISIBILITY);
	show_terrain_control(paint_use_target_value, operation == 0 || noise);
	_set_paint_target_visible(paint_use_target_value->is_pressed());
	show_terrain_control(paint_flatten_direction, operation == 2);
	show_terrain_control(paint_noise_direction, noise);
	show_landscape_numeric_control(paint_noise_wavelength, noise);
	show_landscape_numeric_control(paint_filter_radius, smooth);
	show_terrain_control(paint_detail_smoothing, smooth);
	show_landscape_numeric_control(paint_detail_scale, smooth);
	set_landscape_numeric_editable(paint_detail_scale, paint_detail_smoothing->is_pressed());
	show_terrain_control(paint_exclusive_mode, operation == 0);
	show_terrain_control(paint_restriction, weight_tool || visibility);
	show_terrain_control(paint_max_layers, (weight_tool || visibility) && paint_restriction->get_selected_id() == 1);
	if (paint_target_section) {
		paint_target_section->set_visible(weight_tool);
	}
	if (paint_clear_visibility_target) {
		paint_clear_visibility_target->set_visible(visibility);
	}
	if (paint_brush_profile.shape) {
		_refresh_paint_brush_controls();
	}
	if (region_selection_controls) {
		_queue_region_selection_preview();
	}
	if (edit_button && _is_painting()) {
		_refresh_edit_status();
	}
}

void CrimsonTerrainEditorPlugin::_set_landscape_paint_restriction(int p_index) {
	paint_restriction->select(p_index);
	sculpt_visibility_restriction->select(p_index);
	show_terrain_control(sculpt_visibility_max_layers, sculpt_mode == BrushMode::VISIBILITY && p_index == 1);
	_refresh_paint_operation_controls();
}

void CrimsonTerrainEditorPlugin::_set_paint_blend_group(const String &p_group) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	const StringName target = selected_paint_target;
	const StringName group = p_group.strip_edges();
	const StringName previous = terrain->get_paint_target_blend_group(target);
	if (previous == group) {
		return;
	}
	EditorUndoRedoManager *undo_redo = get_undo_redo();
	undo_redo->create_action(TTR("Set Paint Blend Group"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_target_blend_group"), target, group);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_target_blend_group"), target, previous);
	undo_redo->commit_action();
}

void CrimsonTerrainEditorPlugin::_set_paint_blend_mode(int p_index) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || selected_paint_target.is_empty()) {
		return;
	}
	const int mode = paint_blend_mode->get_item_id(p_index);
	const int previous = terrain->get_paint_target_blend_mode(selected_paint_target);
	if (mode == previous) {
		return;
	}
	EditorUndoRedoManager *undo_redo = get_undo_redo();
	undo_redo->create_action(TTR("Set Paint Blend Method"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_target_blend_mode"), selected_paint_target, mode);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_target_blend_mode"), selected_paint_target, previous);
	undo_redo->commit_action();
}

void CrimsonTerrainEditorPlugin::_refresh_paint_subtractive() {
	if (!paint_subtractive) {
		return;
	}
	const CrimsonTerrain *terrain = _get_terrain();
	const int64_t layer = terrain ? terrain->get_active_height_edit_layer() : 0;
	const bool available = layer > 0 && terrain->get_paint_target_material(selected_paint_target).is_valid();
	show_terrain_control(paint_subtractive, available);
	paint_subtractive->set_pressed_no_signal(available && terrain->is_paint_edit_layer_subtractive(layer, selected_paint_target));
}

void CrimsonTerrainEditorPlugin::_set_paint_subtractive(bool p_enabled) {
	CrimsonTerrain *terrain = _get_terrain();
	const int64_t layer = terrain ? terrain->get_active_height_edit_layer() : 0;
	if (layer <= 0 || selected_paint_target.is_empty() || terrain->is_paint_edit_layer_subtractive(layer, selected_paint_target) == p_enabled) {
		return;
	}
	EditorUndoRedoManager *undo_redo = get_undo_redo();
	undo_redo->create_action(TTR("Set Subtractive Blend"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_edit_layer_subtractive"), layer, selected_paint_target, p_enabled);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_edit_layer_subtractive"), layer, selected_paint_target, !p_enabled);
	undo_redo->commit_action();
	_refresh_paint_subtractive();
}

void CrimsonTerrainEditorPlugin::_build_brush_profile(GridContainer *p_parent, BrushProfileWidgets &r_profile, const String &p_name, const Callable &p_refresh) {
	r_profile.shape = add_terrain_option(p_parent, TTRC("Brush Shape"), StringName(p_name + "BrushShape"), { TTRC("Circle"), TTRC("Alpha Stamp"), TTRC("Tiled Pattern"), TTRC("Component") });
	r_profile.shape->set_item_icon(0, terrain_editor_icon(SNAME("SphereShape3D")));
	r_profile.shape->set_item_icon(1, terrain_editor_icon(SNAME("ImageTexture")));
	r_profile.shape->set_item_icon(2, terrain_editor_icon(SNAME("GuiMiniCheckerboard")));
	r_profile.shape->set_item_icon(3, terrain_editor_icon(SNAME("MeshInstance3D")));
	r_profile.shape->connect(SNAME("item_selected"), p_refresh.unbind(1));
	r_profile.component_size = add_landscape_numeric_control(p_parent, TTRC("Brush Size"), StringName(p_name + "ComponentBrushSize"), 1, 128, 64, 1, 3, 1, 1);
	r_profile.component_size->set_tooltip_text(TTRC("Number of terrain components covered along each axis."));
	r_profile.component_include_border = add_terrain_checkbox(p_parent, TTRC("Include Border"), StringName(p_name + "ComponentIncludeBorder"),
			TTRC("Edit the outside vertex row shared with adjacent components. Internal seams stay covered."), true);
	r_profile.component_include_border->connect(SNAME("toggled"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_component_brush_border));
	r_profile.falloff_curve = add_terrain_option(p_parent, TTRC("Falloff Curve"), StringName(p_name + "FalloffCurve"), { TTRC("Smooth"), TTRC("Linear"), TTRC("Spherical"), TTRC("Tip") });
	r_profile.falloff_curve->set_item_icon(0, terrain_editor_icon(SNAME("CurveInOut")));
	r_profile.falloff_curve->set_item_icon(1, terrain_editor_icon(SNAME("CurveLinear")));
	r_profile.falloff_curve->set_item_icon(2, terrain_editor_icon(SNAME("CurveOut")));
	r_profile.falloff_curve->set_item_icon(3, terrain_editor_icon(SNAME("CurveIn")));
	r_profile.falloff_curve->set_tooltip_text(TTRC("Shape of the brush transition between the center and the edge."));

	add_field_label(p_parent, TTRC("Brush Texture"));
	r_profile.texture = memnew(EditorResourcePicker);
	r_profile.texture->set_name(p_name + "BrushTexture");
	r_profile.texture->set_base_type("Texture2D");
	r_profile.texture->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	r_profile.texture->set_tooltip_text(TTRC("Choose a mask texture and the channel that controls brush strength. An empty slot uses Crimson's built-in soft stamp."));
	p_parent->add_child(r_profile.texture);
	r_profile.channel = add_terrain_option(p_parent, TTRC("Texture Channel"), StringName(p_name + "BrushTextureChannel"), { TTRC("Red"), TTRC("Green"), TTRC("Blue"), TTRC("Alpha") });
	r_profile.auto_rotate = add_terrain_checkbox(p_parent, TTRC("Auto-Rotate"), StringName(p_name + "BrushAutoRotate"), TTRC("Turn the stamp to follow the direction of the stroke."), true);
	r_profile.auto_rotate->connect(SNAME("toggled"), p_refresh.unbind(1));
	r_profile.rotation = add_landscape_numeric_control(p_parent, TTRC("Texture Rotation"), StringName(p_name + "BrushRotation"), -360.0, 360.0, 180.0, 0.0, 1.0, -180.0, 0.0);
	r_profile.rotation->set_custom_arrow_step(1.0);
	r_profile.rotation->set_suffix(String::chr(0x00b0));
	r_profile.world_space = add_terrain_checkbox(p_parent, TTRC("Use World Space"), StringName(p_name + "BrushUseWorldSpace"), TTRC("Anchor the pattern to a fixed position and repeat size in world coordinates."));
	r_profile.world_space->connect(SNAME("toggled"), p_refresh.unbind(1));
	r_profile.scale = add_landscape_numeric_control(p_parent, TTRC("Texture Scale"), StringName(p_name + "BrushPatternScale"), 0.005, 5.0, 5.0, 0.5, 3.0, 0.005, 0.0);
	r_profile.scale->set_custom_arrow_step(0.005);
	r_profile.pan_u = add_landscape_numeric_control(p_parent, TTRC("Texture Pan U"), StringName(p_name + "BrushPanU"), 0.0, 1.0, 1.0, 0.5, 1.0, 0.0, 0.0);
	r_profile.pan_v = add_landscape_numeric_control(p_parent, TTRC("Texture Pan V"), StringName(p_name + "BrushPanV"), 0.0, 1.0, 1.0, 0.5, 1.0, 0.0, 0.0);
	r_profile.pan_u->set_custom_arrow_step(0.01);
	r_profile.pan_v->set_custom_arrow_step(0.01);
	r_profile.origin_x = add_terrain_control(p_parent, TTRC("World Origin X"), StringName(p_name + "BrushOriginX"), -10000, 10000, 0.01, 0);
	r_profile.origin_z = add_terrain_control(p_parent, TTRC("World Origin Z"), StringName(p_name + "BrushOriginZ"), -10000, 10000, 0.01, 0);
	for (SpinBox *origin : { r_profile.origin_x, r_profile.origin_z }) {
		origin->set_suffix("m");
		origin->set_allow_lesser(true);
		origin->set_allow_greater(true);
	}
	r_profile.world_rotation = add_terrain_control(p_parent, TTRC("World Rotation"), StringName(p_name + "BrushWorldRotation"), -360, 360, 1, 0);
	r_profile.world_rotation->set_suffix(String::chr(0x00b0));
	r_profile.center_on_origin = add_terrain_checkbox(p_parent, TTRC("Center on Origin"), StringName(p_name + "BrushCentered"), TTRC("Align the center of a pattern tile to the world origin."));
	r_profile.repeat_size = add_terrain_control(p_parent, TTRC("Repeat Size"), StringName(p_name + "BrushPatternSize"), 0.01, 4096, 0.01, 32);
	r_profile.repeat_size->set_suffix("m");
}

void CrimsonTerrainEditorPlugin::_restore_tool_brush_family(BrushProfileWidgets &r_profile, const Vector2i &p_tool) {
	OptionButton *shapes = r_profile.shape;
	const int circle = CrimsonTerrain::SCULPT_BRUSH_CIRCLE;
	const int outgoing_family = shapes->get_selected_id();
	const bool switching_tools = r_profile.current_tool != p_tool;
	if (switching_tools && r_profile.current_tool.x >= 0 && outgoing_family >= 0) {
		landscape_tool_brush_families.insert(r_profile.current_tool, outgoing_family);
	}
	const bool supports_component = p_tool == Vector2i(TAB_SCULPT, int(BrushMode::RAISE)) || p_tool == Vector2i(TAB_PAINT, 0);
	shapes->set_item_disabled(shapes->get_item_index(CrimsonTerrain::SCULPT_BRUSH_COMPONENT), !supports_component);
	const bool supports_gizmo = p_tool == Vector2i(TAB_SCULPT, int(BrushMode::REGION_COPY_PASTE));
	const int gizmo_item = shapes->get_item_index(REGION_GIZMO_BRUSH);
	if (supports_gizmo && gizmo_item < 0) {
		shapes->add_item(TTRC("Gizmo"), REGION_GIZMO_BRUSH);
	} else if (!supports_gizmo && gizmo_item >= 0) {
		shapes->remove_item(gizmo_item);
	}
	const int *saved = landscape_tool_brush_families.getptr(p_tool);
	const int remembered = switching_tools ? (saved ? *saved : circle) : outgoing_family;
	const int remembered_item = shapes->get_item_index(remembered);
	const bool circle_only = p_tool == Vector2i(TAB_SCULPT, int(BrushMode::ERASE));
	const bool valid = !circle_only && remembered_item >= 0 && !shapes->is_item_disabled(remembered_item);
	const int family = valid ? remembered : circle;
	shapes->select(valid ? remembered_item : shapes->get_item_index(circle));
	r_profile.current_tool = p_tool;
	landscape_tool_brush_families.insert(p_tool, family);

	BrushProfileWidgets &other = &r_profile == &sculpt_brush_profile ? paint_brush_profile : sculpt_brush_profile;
	if (other.shape && other.current_tool == p_tool) {
		other.shape->select(other.shape->get_item_index(family));
	}
}

void CrimsonTerrainEditorPlugin::_set_component_brush_border(bool p_include) {
	sculpt_brush_profile.component_include_border->set_pressed_no_signal(p_include);
	paint_brush_profile.component_include_border->set_pressed_no_signal(p_include);
}

void CrimsonTerrainEditorPlugin::_refresh_brush_profile(const BrushProfileWidgets &p_profile, bool p_visible, bool p_circle_only) {
	const int shape = p_circle_only ? CrimsonTerrain::SCULPT_BRUSH_CIRCLE : p_profile.shape->get_selected_id();
	const bool alpha_stamp = p_visible && shape == CrimsonTerrain::SCULPT_BRUSH_ALPHA;
	const bool pattern = p_visible && shape == CrimsonTerrain::SCULPT_BRUSH_PATTERN;
	const bool component = p_visible && shape == CrimsonTerrain::SCULPT_BRUSH_COMPONENT;
	const bool world_space = pattern && p_profile.world_space->is_pressed();
	const bool local_pattern = pattern && !world_space;
	show_terrain_control(p_profile.shape, p_visible && !p_circle_only);
	show_landscape_numeric_control(p_profile.component_size, component);
	show_terrain_control(p_profile.component_include_border, component);
	show_terrain_control(p_profile.falloff_curve, p_visible && shape == CrimsonTerrain::SCULPT_BRUSH_CIRCLE);
	show_terrain_control(p_profile.texture, alpha_stamp || pattern);
	show_terrain_control(p_profile.channel, alpha_stamp || pattern);
	show_terrain_control(p_profile.auto_rotate, alpha_stamp);
	show_landscape_numeric_control(p_profile.rotation, local_pattern || (alpha_stamp && !p_profile.auto_rotate->is_pressed()));
	show_terrain_control(p_profile.world_space, pattern);
	for (SpinBox *local : { p_profile.scale, p_profile.pan_u, p_profile.pan_v }) {
		show_landscape_numeric_control(local, local_pattern);
	}
	for (SpinBox *world : { p_profile.origin_x, p_profile.origin_z, p_profile.world_rotation, p_profile.repeat_size }) {
		show_terrain_control(world, world_space);
	}
	show_terrain_control(p_profile.center_on_origin, world_space);
}

void CrimsonTerrainEditorPlugin::_refresh_paint_brush_controls() {
	const BrushMode tool = _paint_viewport_tool();
	const Vector2i key = tool == BrushMode::PAINT ? Vector2i(TAB_PAINT, paint_operation->get_selected_id()) : Vector2i(TAB_SCULPT, int(tool));
	_restore_tool_brush_family(paint_brush_profile, key);
	_refresh_brush_profile(paint_brush_profile, true);
	const int shape = paint_brush_profile.shape->get_selected_id();
	const bool visibility = tool == BrushMode::VISIBILITY;
	const bool show_falloff = shape == CrimsonTerrain::SCULPT_BRUSH_CIRCLE || shape == CrimsonTerrain::SCULPT_BRUSH_PATTERN;
	show_landscape_numeric_control(paint_radius, !visibility && shape != CrimsonTerrain::SCULPT_BRUSH_COMPONENT);
	show_landscape_numeric_control(paint_falloff, !visibility && show_falloff);
	show_landscape_numeric_control(paint_visibility_radius, visibility);
	show_landscape_numeric_control(paint_visibility_falloff, visibility && show_falloff);
	show_terrain_control(paint_apply_without_moving, tool == BrushMode::PAINT);
	show_terrain_control(paint_mask_apply_without_moving, tool == BrushMode::REGION_MASK);
}

void CrimsonTerrainEditorPlugin::_sync_landscape_brush_settings(CrimsonTerrain *p_terrain, bool p_painting) {
	const BrushProfileWidgets &profile = p_painting ? paint_brush_profile : sculpt_brush_profile;
	CrimsonTerrain::LandscapeEditorBrushSettings settings;
	settings.shape = !p_painting && sculpt_mode == BrushMode::ERASE ? CrimsonTerrain::SCULPT_BRUSH_CIRCLE : profile.shape->get_selected_id();
	settings.falloff_curve = settings.shape == CrimsonTerrain::SCULPT_BRUSH_CIRCLE ? profile.falloff_curve->get_selected_id() : CrimsonTerrain::SCULPT_FALLOFF_SMOOTH;
	settings.texture = profile.texture->get_edited_resource();
	settings.texture_channel = profile.channel->get_selected_id();
	settings.auto_rotate = profile.auto_rotate->is_pressed();
	settings.rotation_degrees = profile.rotation->get_value();
	settings.pattern_scale = profile.scale->get_value();
	settings.pattern_pan = Vector2(profile.pan_u->get_value(), profile.pan_v->get_value());
	settings.pattern_world_space = profile.world_space->is_pressed();
	settings.pattern_world_origin = Vector2(profile.origin_x->get_value(), profile.origin_z->get_value());
	settings.pattern_world_rotation_degrees = profile.world_rotation->get_value();
	settings.pattern_world_centered = profile.center_on_origin->is_pressed();
	settings.pattern_world_repeat_m = profile.repeat_size->get_value();
	settings.component_size = int(profile.component_size->get_value());
	settings.component_include_border = profile.component_include_border->is_pressed();
	p_terrain->set_landscape_editor_brush_settings(settings);
}

void CrimsonTerrainEditorPlugin::_sculpt_tool_changed(int p_mode) {
	_finish_stroke();
	_cancel_ramp();
	_cancel_sculpt_region();
	_hide_brush_ring();
	sculpt_mode = BrushMode(p_mode);
	if (sculpt_mode == BrushMode::REGION_COPY_PASTE) {
		_ensure_region_gizmo(_get_terrain());
	}
	for (const KeyValue<int, Button *> &entry : sculpt_primary_tools) {
		entry.value->set_pressed_no_signal(entry.key == p_mode);
	}
	const int tool_index = sculpt_more_tools->get_item_index(p_mode);
	sculpt_more_tools->select(sculpt_primary_tools.has(p_mode) || tool_index < 0 ? 0 : tool_index);
	_refresh_sculpt_controls();
	_refresh_edit_status();
}

void CrimsonTerrainEditorPlugin::_sculpt_more_tool_selected(int p_index) {
	_sculpt_tool_changed(p_index == 0 ? int(BrushMode::RAISE) : sculpt_more_tools->get_item_id(p_index));
}

void CrimsonTerrainEditorPlugin::_sculpt_resolution_selected(int p_index) {
	_finish_stroke();
	_set_terrain_property(SNAME("sculpt_resolution"), sculpt_resolution_option->get_item_id(p_index));
}

bool CrimsonTerrainEditorPlugin::_uses_landscape_paint_values(BrushMode p_mode) {
	return p_mode == BrushMode::PAINT || p_mode == BrushMode::REGION_MASK;
}

void CrimsonTerrainEditorPlugin::_refresh_sculpt_controls() {
	const bool ridge = sculpt_mode == BrushMode::MOUNTAIN;
	const bool ramp = sculpt_mode == BrushMode::RAMP;
	const bool flatten = sculpt_mode == BrushMode::FLATTEN;
	const bool smooth = sculpt_mode == BrushMode::SMOOTH;
	const bool erosion = sculpt_mode == BrushMode::EROSION;
	const bool hydro = sculpt_mode == BrushMode::HYDRO_EROSION;
	const bool noise = sculpt_mode == BrushMode::NOISE;
	const bool erase = sculpt_mode == BrushMode::ERASE;
	const bool visibility = sculpt_mode == BrushMode::VISIBILITY;
	const bool region_selection = sculpt_mode == BrushMode::REGION_MASK;
	const bool region_tool = _is_sculpt_region_tool(sculpt_mode);
	const bool transfer = sculpt_mode == BrushMode::REGION_COPY_PASTE;
	const bool is_brush = !ridge && !ramp && (!region_tool || transfer);
	const bool has_brush_profile = is_brush;
	const bool height_sculpt = sculpt_mode == BrushMode::RAISE || sculpt_mode == BrushMode::LOWER;
	const BrushMode brush_tool = height_sculpt ? BrushMode::RAISE : sculpt_mode;
	_restore_tool_brush_family(sculpt_brush_profile, Vector2i(TAB_SCULPT, int(brush_tool)));
	const int brush_shape = erase ? CrimsonTerrain::SCULPT_BRUSH_CIRCLE : sculpt_brush_profile.shape->get_selected_id();
	const bool gizmo_brush = brush_shape == REGION_GIZMO_BRUSH;
	const bool fixed_flatten = flatten && flatten_reference->get_selected_id() == 1;
	if (flatten) {
		strength->set_tooltip_text(TTRC("Controls how quickly heights approach the reference height during a stroke."));
	} else if (erase) {
		strength->set_tooltip_text(TTRC("Controls how quickly heights on the active layer return to zero."));
	} else if (transfer) {
		strength->set_tooltip_text(TTRC("Controls how much copied terrain the viewport brush applies on each tick."));
	} else {
		strength->set_tooltip_text(TTRC("Controls the amount of height changed per brush application."));
	}
	const bool show_size = is_brush && !gizmo_brush && brush_shape != CrimsonTerrain::SCULPT_BRUSH_COMPONENT;
	const bool show_falloff = has_brush_profile && (brush_shape == CrimsonTerrain::SCULPT_BRUSH_CIRCLE || brush_shape == CrimsonTerrain::SCULPT_BRUSH_PATTERN);
	show_landscape_numeric_control(radius, show_size && !region_selection);
	show_landscape_numeric_control(strength, is_brush && !gizmo_brush && !visibility && !region_selection);
	show_landscape_numeric_control(sculpt_falloff, show_falloff && !region_selection);
	show_landscape_numeric_control(sculpt_region_radius, show_size && region_selection);
	show_landscape_numeric_control(sculpt_region_strength, region_selection);
	show_landscape_numeric_control(sculpt_region_falloff, show_falloff && region_selection);
	_refresh_brush_profile(sculpt_brush_profile, has_brush_profile, erase);
	Object::cast_to<PanelContainer>(sculpt_brush_section->get_parent())->set_visible(is_brush);
	show_terrain_control(sculpt_clay, height_sculpt);
	show_terrain_control(sculpt_apply_without_moving, is_brush);
	show_terrain_control(sculpt_combined_layers, flatten || smooth || erosion || hydro || ramp);
	show_landscape_numeric_control(smooth_filter_radius, smooth);
	show_terrain_control(smooth_detail_enabled, smooth);
	show_landscape_numeric_control(smooth_preserve_detail, smooth);
	set_landscape_numeric_editable(smooth_preserve_detail, smooth_detail_enabled->is_pressed());
	show_terrain_control(flatten_direction, flatten);
	show_terrain_control(flatten_reference, flatten);
	show_landscape_numeric_control(flatten_target, fixed_flatten);
	show_terrain_control(flatten_pick_target, fixed_flatten);
	show_terrain_control(flatten_show_target, fixed_flatten);
	show_terrain_control(flatten_match_slope, flatten);
	show_terrain_control(flatten_pick_each_apply, flatten);
	if (!fixed_flatten) {
		flatten_pick_target->set_pressed(false);
	}
	_refresh_flatten_target_preview();
	show_landscape_numeric_control(terrace_interval, flatten);
	show_landscape_numeric_control(terrace_smoothness, flatten);
	if (flatten) {
		_refresh_flatten_numeric_sliders();
	}
	show_terrain_control(mountain_width, ridge);
	show_terrain_control(mountain_rise, ridge);
	for (SpinBox *control : { ramp_width, ramp_side_falloff }) {
		show_terrain_control(control, ramp);
	}
	show_landscape_numeric_control(erosion_iterations, erosion);
	show_landscape_numeric_control(erosion_talus_angle, erosion);
	show_landscape_numeric_control(erosion_surface_thickness, erosion);
	show_terrain_control(erosion_noise_direction, erosion);
	show_landscape_numeric_control(erosion_noise_scale, erosion);
	show_terrain_control(erosion_use_layer_hardness, erosion);
	for (SpinBox *control : { hydro_iterations, hydro_rainfall, hydro_sediment_capacity, hydro_rain_wavelength }) {
		show_landscape_numeric_control(control, hydro);
	}
	show_terrain_control(hydro_rain_direction, hydro);
	show_terrain_control(hydro_detail_smoothing, hydro);
	show_landscape_numeric_control(hydro_detail_scale, hydro);
	set_landscape_numeric_editable(hydro_detail_scale, hydro_detail_smoothing->is_pressed());
	show_terrain_control(noise_direction, noise);
	show_landscape_numeric_control(noise_wavelength, noise);
	show_terrain_control(height_visibility_mode, visibility);
	show_terrain_control(sculpt_visibility_restriction, visibility);
	show_terrain_control(sculpt_visibility_max_layers, visibility && paint_restriction && paint_restriction->get_selected_id() == 1);
	sculpt_clear_visibility_target->set_visible(visibility);
	show_terrain_control(region_mirror_direction, sculpt_mode == BrushMode::REGION_MIRROR);
	show_terrain_control(region_mirror_smoothing, sculpt_mode == BrushMode::REGION_MIRROR);
	show_terrain_control(region_apply_to_all_targets, transfer);
	show_terrain_control(region_paste_mode, transfer);
	show_terrain_control(region_gizmo_operation, transfer);
	show_terrain_control(region_gizmo_snap, transfer);
	show_terrain_control(region_paste_rotation, transfer);
	for (SpinBox *field : region_gizmo_scale) {
		show_terrain_control(field, transfer);
	}
	show_terrain_control(region_smooth_gizmo, transfer);
	show_terrain_control(region_paste_feather, transfer && region_smooth_gizmo->is_pressed());
	ramp_actions->set_visible(ramp);
	const CrimsonTerrain *terrain = _get_terrain();
	apply_ramp_button->set_disabled(!_can_apply_ramp(terrain));
	cancel_ramp_button->set_disabled(ramp_points.is_empty());
	const bool mirror = sculpt_mode == BrushMode::REGION_MIRROR;
	region_actions->set_visible(region_tool);
	const bool has_bounds = _has_region_gizmo(terrain);
	const bool has_data = !sculpt_height_clipboard.is_empty();
	region_copy_button->set_visible(transfer);
	region_copy_button->set_disabled(!has_bounds);
	region_apply_button->set_disabled(transfer && (!has_bounds || !has_data));
	region_cancel_button->set_disabled(transfer && !has_bounds);
	region_cancel_button->set_text(mirror ? TTRC("Center Mirror") : TTRC("Reset Transform"));
	region_draw_button->get_parent_control()->set_visible(transfer);
	region_fit_selection->set_disabled(!terrain || (!terrain->has_height_region_mask() && terrain->get_selected_terrain_components().is_empty()));
	region_fit_heights->get_parent_control()->set_visible(transfer);
	region_fit_heights->set_disabled(!has_data);
	region_clear_data_button->set_disabled(!has_data);
	_refresh_region_gizmo_files();
	region_clear_mask_button->set_visible(terrain && terrain->has_height_region_mask());
	sculpt_help->set_tooltip_text(String());
	if (ramp) {
		const String help = ramp_points.size() < 2 ? TTRC("Click twice or drag to place both endpoints.") : TTRC("Select an endpoint to move it. End snaps it to the terrain. Enter applies the ramp.");
		sculpt_help->set_text(help);
	} else if (ridge) {
		sculpt_help->set_text(TTRC("Drag to draw a ridge. Release to apply it."));
	} else if (noise) {
		sculpt_help->set_text(TTRC("Drag to apply noise. Noise Scale controls the largest features."));
	} else if (erosion || hydro) {
		sculpt_help->set_text(TTRC("Drag across existing slopes to erode the surface. Iterations controls each pass."));
	} else if (erase) {
		sculpt_help->set_text(TTRC("Restore edited heights toward the last saved terrain."));
	} else if (visibility) {
		sculpt_help->set_text(TTRC("Drag to cut or restore terrain. Hold Shift to reverse the current action."));
	} else if (region_selection) {
		sculpt_help->set_text(TTRC("Drag to paint the selection. Hold Shift to remove from the selection."));
	} else if (mirror) {
		region_apply_button->set_text(TTRC("Apply Mirror"));
		sculpt_help->set_text(TTRC("Move the mirror axis in the viewport, then apply it to the terrain."));
	} else if (transfer) {
		region_apply_button->set_text(TTRC("Paste from Gizmo"));
		sculpt_help->set_text(sculpt_height_clipboard.is_empty() ? TTRC("Move the gizmo, draw bounds, or fit it to a selection before copying.") : TTRC("Drag inside the gizmo to paste with the brush. Enter pastes the whole region. Ctrl+C fits and copies."));
	} else {
		sculpt_help->set_text(TTRC("Brackets resize the brush. Ctrl + Alt + right-drag adjusts size or falloff."));
		sculpt_help->set_tooltip_text(TTRC("Hold Shift while sculpting to lower the terrain."));
	}
}

void CrimsonTerrainEditorPlugin::_set_terrain_property(const StringName &p_property, const Variant &p_value, bool p_merge_changes) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	const Variant previous = terrain->get(p_property);
	if (previous == p_value) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(vformat(TTR("Change Terrain %s"), String(p_property).capitalize()), p_merge_changes ? UndoRedo::MERGE_ENDS : UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_property(terrain, p_property, p_value);
	undo_redo->add_undo_property(terrain, p_property, previous);
	undo_redo->commit_action();
}

void CrimsonTerrainEditorPlugin::_set_water_level(double p_value) {
	_set_terrain_property(SNAME("water_level"), p_value);
}

void CrimsonTerrainEditorPlugin::_set_water_enabled(bool p_enabled) {
	_set_terrain_property(SNAME("water_enabled"), p_enabled);
}

void CrimsonTerrainEditorPlugin::_set_auto_enabled(bool p_enabled) {
	_set_terrain_property(SNAME("auto_material_enabled"), p_enabled);
}

void CrimsonTerrainEditorPlugin::_set_auto_terrain_material(const Ref<Resource> &p_resource) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain()) {
		return;
	}
	const Ref<CrimsonTerrainAutoMaterial> material = p_resource;
	if (p_resource.is_valid() && material.is_null()) {
		_refresh_auto_settings();
		return;
	}
	_finish_stroke();
	_set_terrain_property(SNAME("auto_terrain_material"), material, false);
}

void CrimsonTerrainEditorPlugin::_inspect_auto_terrain_material() {
	const CrimsonTerrain *terrain = _get_terrain();
	if (terrain && terrain->get_auto_terrain_material().is_valid()) {
		get_editor_interface()->edit_resource(terrain->get_auto_terrain_material());
	}
}

void CrimsonTerrainEditorPlugin::_set_auto_material(const Ref<Resource> &p_resource, const StringName &p_property) {
	const Ref<Material> material = p_resource;
	if (p_resource.is_valid() && !Object::cast_to<LegacySpecularMaterial3D>(p_resource.ptr())) {
		_refresh_auto_settings();
		EditorNode::get_singleton()->show_warning(TTR("Select a LegacySpecularMaterial3D terrain layer."));
		return;
	}
	_set_terrain_property(p_property, material);
}

void CrimsonTerrainEditorPlugin::_set_auto_pattern_value(double p_value, const StringName &p_property, double p_scale) {
	_set_terrain_property(p_property, p_value * p_scale);
}

void CrimsonTerrainEditorPlugin::_apply_coastal_auto_material() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	const real_t water = terrain->get_water_level();
	Dictionary profile;
	profile[SNAME("auto_material_enabled")] = true;
	profile[SNAME("auto_slope_degrees")] = Vector2(23, 49);
	profile[SNAME("auto_rock_elevation_enabled")] = true;
	profile[SNAME("auto_rock_elevation")] = Vector2(water + 30, water + 54);
	profile[SNAME("auto_shore_height")] = 3.5;
	profile[SNAME("auto_ground_cover_amount")] = real_t(0.56);
	profile[SNAME("auto_pattern_scale")] = 78.0;
	profile[SNAME("auto_transition_breakup")] = real_t(0.64);
	profile[SNAME("auto_macro_variation")] = real_t(0.34);
	profile[SNAME("auto_far_blend")] = Vector2(42, 180);
	const auto use_project_material = [&](const StringName &p_property, const String &p_path) {
		if (Ref<Material>(terrain->get(p_property)).is_null() && ResourceLoader::exists(p_path)) {
			const Ref<Material> material = ResourceLoader::load(p_path, "Material");
			if (Object::cast_to<LegacySpecularMaterial3D>(material.ptr())) {
				profile[p_property] = material;
			}
		}
	};
	use_project_material(SNAME("auto_rock_material"), "res://rock.tres");
	use_project_material(SNAME("auto_mud_material"), "res://ground.tres");
	use_project_material(SNAME("auto_ground_cover_material"), "res://world/materials/forest_leaves.tres");

	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	bool changed = false;
	for (const KeyValue<Variant, Variant> &item : profile) {
		const StringName property = item.key;
		const Variant previous = terrain->get(property);
		if (previous != item.value) {
			if (!changed) {
				undo_redo->create_action(TTR("Apply Coastal Auto Material Profile"), UndoRedo::MERGE_DISABLE, terrain);
				changed = true;
			}
			undo_redo->add_do_property(terrain, property, item.value);
			undo_redo->add_undo_property(terrain, property, previous);
		}
	}
	if (changed) {
		undo_redo->commit_action();
	}
}

void CrimsonTerrainEditorPlugin::_set_auto_rock_range(double p_value, bool p_start, bool p_elevation) {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	Vector2 range = p_elevation ? terrain->get_auto_rock_elevation() : terrain->get_auto_slope_degrees();
	if (p_start) {
		range.x = p_value;
		range.y = MAX(range.x, range.y);
	} else {
		range.y = p_value;
		range.x = MIN(range.x, range.y);
	}
	const StringName property = p_elevation ? SNAME("auto_rock_elevation") : SNAME("auto_slope_degrees");
	_set_terrain_property(property, range);
}

void CrimsonTerrainEditorPlugin::_set_auto_rock_elevation_enabled(bool p_enabled) {
	_set_terrain_property(SNAME("auto_rock_elevation_enabled"), p_enabled);
}

void CrimsonTerrainEditorPlugin::_set_shore_height(double p_value) {
	_set_terrain_property(SNAME("auto_shore_height"), p_value);
}

void CrimsonTerrainEditorPlugin::_show_generate_rock_paint_dialog() {
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || !terrain->has_terrain() || terrain->get_auto_rock_material().is_null()) {
		return;
	}
	_finish_stroke();
	generate_rock_terrain_id = terrain_id;
	generate_rock_slope->set_value_no_signal(terrain->get_auto_slope_degrees().x);
	generate_rock_paint_dialog->popup_centered(Size2i(440 * EDSCALE, 0));
}

void CrimsonTerrainEditorPlugin::_generate_rock_paint() {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain_id != generate_rock_terrain_id || !terrain->has_terrain()) {
		return;
	}
	const Ref<Material> rock = terrain->get_auto_rock_material();
	if (rock.is_null()) {
		return;
	}
	int layer = -1;
	int free_layer = -1;
	for (int candidate = 1; candidate < CrimsonTerrain::PAINT_LAYER_COUNT; ++candidate) {
		const Ref<Material> material = terrain->get_paint_layer_material(candidate);
		if (material == rock) {
			layer = candidate;
			break;
		}
		if (free_layer < 0 && material.is_null()) {
			free_layer = candidate;
		}
	}
	if (layer < 0) {
		layer = free_layer;
	}
	if (layer < 0) {
		EditorNode::get_singleton()->show_warning(TTR("Free a terrain paint layer or assign Cliff Rock to an existing paint layer before generating rock paint."));
		return;
	}

	constexpr real_t unbounded_height = 1e9;
	const double opacity = generate_rock_opacity->get_value() * 0.01;
	Dictionary cliff_rule;
	cliff_rule[SNAME("slope")] = Vector2(generate_rock_slope->get_value(), 90.0);
	cliff_rule[SNAME("height")] = Vector2(-unbounded_height, unbounded_height);
	cliff_rule[SNAME("opacity")] = opacity;
	Dictionary mountain_rule;
	mountain_rule[SNAME("slope")] = Vector2(0.0, 90.0);
	mountain_rule[SNAME("height")] = Vector2(generate_rock_height->get_value(), unbounded_height);
	mountain_rule[SNAME("opacity")] = opacity;
	TypedArray<Dictionary> rules;
	rules.push_back(cliff_rule);
	rules.push_back(mountain_rule);
	const Dictionary previous_weights = terrain->get_paint_weights();
	const Dictionary next_weights = terrain->build_region_paint(layer, rules);
	if (next_weights.is_empty() || previous_weights == next_weights) {
		EditorNode::get_singleton()->show_warning(TTR("The rules produced no changes to terrain paint."));
		return;
	}

	const Ref<Material> previous_material = terrain->get_paint_layer_material(layer);
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(TTR("Generate Rock Paint"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_layer_material"), layer, rock);
	undo_redo->add_do_method(terrain, SNAME("set_paint_weights"), next_weights);
	undo_redo->add_do_property(terrain, SNAME("auto_rock_material"), Ref<Material>());
	undo_redo->add_undo_property(terrain, SNAME("auto_rock_material"), rock);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_weights"), previous_weights);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_layer_material"), layer, previous_material);
	undo_redo->commit_action();
	_select_paint_layer(layer);
}

void CrimsonTerrainEditorPlugin::_refresh_auto_settings() {
	const CrimsonTerrain *terrain = _get_terrain();
	const Ref<CrimsonTerrainAutoMaterial> automatic_material = terrain ? terrain->get_auto_terrain_material() : Ref<CrimsonTerrainAutoMaterial>();
	const bool available = terrain && terrain->has_terrain();
	const bool show_legacy = available && !terrain->is_using_unassigned_ground_grid() && automatic_material.is_null();
	const bool enabled = show_legacy && terrain->is_auto_material_enabled();
	if (auto_terrain_material_picker->get_edited_resource() != automatic_material) {
		auto_terrain_material_picker->set_edited_resource(automatic_material);
	}
	auto_terrain_material_picker->set_editable(available);
	edit_auto_terrain_material_button->set_visible(available && automatic_material.is_valid());
	auto_terrain_material_status->set_visible(available && automatic_material.is_null());
	auto_terrain_material_status->set_text(enabled ? TTRC("Using existing terrain rules. Assign a resource to override them.") : TTRC("Choose or create a material to place surfaces automatically."));
	legacy_auto_section->set_visible(show_legacy);
	auto_enabled->set_pressed_no_signal(enabled);
	auto_settings->set_visible(enabled);
	generate_rock_paint_button->set_visible(enabled);
	restore_auto_button->set_visible(enabled || automatic_material.is_valid());
	if (show_legacy) {
		// Display existing layers during migration. New selections are restricted to the native material.
		auto_rock->set_edited_resource_no_check(terrain->get_auto_rock_material());
		auto_mud->set_edited_resource_no_check(terrain->get_auto_mud_material());
		auto_cover->set_edited_resource_no_check(terrain->get_auto_ground_cover_material());
		auto_cover_amount->set_value_no_signal(terrain->get_auto_ground_cover_amount() * 100.0);
		auto_pattern_scale->set_value_no_signal(terrain->get_auto_pattern_scale());
		auto_transition_breakup->set_value_no_signal(terrain->get_auto_transition_breakup() * 100.0);
		auto_macro_variation->set_value_no_signal(terrain->get_auto_macro_variation() * 100.0);
		const bool has_rock = terrain->get_auto_rock_material().is_valid();
		generate_rock_paint_button->set_disabled(!has_rock);
		const Vector2 slope = terrain->get_auto_slope_degrees();
		rock_start_slope->set_value_no_signal(slope.x);
		rock_full_slope->set_value_no_signal(slope.y);
		rock_start_slope->set_editable(has_rock);
		rock_full_slope->set_editable(has_rock);
		const bool elevation_enabled = terrain->is_auto_rock_elevation_enabled();
		rock_elevation_enabled->set_pressed_no_signal(elevation_enabled);
		rock_elevation_enabled->set_disabled(!has_rock);
		const Vector2 elevation = terrain->get_auto_rock_elevation();
		rock_start_elevation->set_value_no_signal(elevation.x);
		rock_full_elevation->set_value_no_signal(elevation.y);
		rock_start_elevation->set_editable(has_rock && elevation_enabled);
		rock_full_elevation->set_editable(has_rock && elevation_enabled);
		shore_height->set_value_no_signal(terrain->get_auto_shore_height());
	}
}

void CrimsonTerrainEditorPlugin::_refresh_paint_layers() {
	const CrimsonTerrain *terrain = _get_terrain();
	add_material_button->set_disabled(!terrain);
	const PackedStringArray targets = terrain ? terrain->get_visible_paint_target_keys() : PackedStringArray();
	_fill_paint_target_list();
	_refresh_terrain_map_targets();
	_select_paint_layer(terrain && terrain->is_deleted_paint_target(selected_paint_target) ? 0 : MAX(0, targets.find(selected_paint_target)));
	_refresh_auto_settings();
	_refresh_landscape_debug_targets();
}

void CrimsonTerrainEditorPlugin::_select_paint_layer(int p_layer) {
	const CrimsonTerrain *terrain = _get_terrain();
	const PackedStringArray keys = terrain ? terrain->get_visible_paint_target_keys() : PackedStringArray();
	const StringName key = p_layer >= 0 && p_layer < keys.size() ? StringName(keys[p_layer]) : SNAME("base");
	if (p_layer != selected_paint_layer || key != selected_paint_target) {
		_finish_stroke();
		selected_paint_layer = p_layer;
		selected_paint_target = key;
	}
	_sync_paint_target_selection();
	replace_material_button->set_disabled(!terrain);
	inspect_material_button->set_disabled(!terrain || terrain->get_paint_target_material(selected_paint_target).is_null());
	restore_auto_button->set_pressed_no_signal(p_layer == 0);
	const int blend_mode = terrain ? terrain->get_paint_target_blend_mode(selected_paint_target) : 0;
	paint_blend_mode->select(blend_mode);
	paint_blend_mode->set_disabled(!terrain);
	show_terrain_control(paint_blend_group, terrain && blend_mode == CrimsonTerrain::PAINT_BLEND_ADVANCED);
	paint_blend_group->set_text(terrain ? String(terrain->get_paint_target_blend_group(selected_paint_target)) : String());
	_refresh_paint_subtractive();
	_refresh_paint_layer_hardness();
	_refresh_landscape_contribution_target();
}

void CrimsonTerrainEditorPlugin::_refresh_paint_layer_hardness() {
	const CrimsonTerrain *terrain = _get_terrain();
	const bool editable = terrain && !selected_paint_target.is_empty();
	paint_layer_hardness_control->set_editable(editable);
	paint_layer_hardness_control->set_value_no_signal(editable ? terrain->get_paint_target_hardness(selected_paint_target) : 0.0);
}

void CrimsonTerrainEditorPlugin::_set_paint_layer_hardness(double p_value) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || selected_paint_target.is_empty()) {
		return;
	}
	const real_t previous = terrain->get_paint_target_hardness(selected_paint_target);
	if (Math::is_equal_approx(previous, real_t(p_value))) {
		return;
	}
	EditorUndoRedoManager *undo_redo = get_undo_redo();
	undo_redo->create_action(TTR("Set Paint Layer Hardness"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_target_hardness"), selected_paint_target, p_value);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_target_hardness"), selected_paint_target, previous);
	undo_redo->commit_action();
}

void CrimsonTerrainEditorPlugin::_choose_paint_material(bool p_replace) {
	_finish_stroke();
	const CrimsonTerrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	StringName target = selected_paint_target;
	if (!p_replace) {
		int layer = 1;
		while (layer < CrimsonTerrain::PAINT_LAYER_COUNT && terrain->get_paint_layer_material(layer).is_valid()) {
			++layer;
		}
		target = terrain->get_paint_target_key(layer);
	}
	material_dialog_terrain_id = terrain_id;
	material_dialog_paint_target = target;
	material_dialog_replacing_paint_target = p_replace;
	material_dialog->set_title(p_replace ? TTR("Replace Terrain Material") : TTR("Add Terrain Material"));
	material_dialog->popup_file_dialog();
}

void CrimsonTerrainEditorPlugin::_paint_material_selected(const String &p_path) {
	CrimsonTerrain *terrain = _get_terrain();
	if (!terrain || terrain_id != material_dialog_terrain_id || !terrain->has_terrain()) {
		return;
	}
	const Ref<LegacySpecularMaterial3D> material = ResourceLoader::load(p_path, "Material");
	if (material.is_null()) {
		EditorNode::get_singleton()->show_warning(TTR("Select a LegacySpecularMaterial3D terrain layer."));
		return;
	}
	StringName target = material_dialog_paint_target;
	String new_name = p_path.get_file().get_basename().to_snake_case().left(100);
	// An empty snow target should only enable snow shading where the designer paints it.
	// Explicit replacement still preserves the existing target key and its paint.
	if (!material_dialog_replacing_paint_target && material->is_snow_surface()) {
		target = StringName();
	}
	if (!material_dialog_replacing_paint_target && terrain->is_deleted_paint_target(StringName(new_name))) {
		target = StringName(new_name);
	}
	if (target.is_empty()) {
		if (new_name.is_empty()) {
			new_name = "paint_target";
		}
		const PackedStringArray existing = terrain->get_paint_target_keys();
		target = new_name;
		for (int suffix = 2; existing.has(target); ++suffix) {
			target = vformat("%s_%d", new_name, suffix);
		}
	}
	const Ref<Material> previous = terrain->get_paint_target_material(target);
	if (material == previous) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(previous.is_valid() || target == SNAME("base") ? TTR("Replace Terrain Material") : TTR("Add Terrain Material"), UndoRedo::MERGE_DISABLE, terrain);
	undo_redo->add_do_method(terrain, SNAME("set_paint_target_material"), target, material);
	undo_redo->add_undo_method(terrain, SNAME("set_paint_target_material"), target, previous);
	if (terrain->is_deleted_paint_target(target)) {
		undo_redo->add_undo_property(terrain, SNAME("deleted_paint_target_keys"), terrain->get(SNAME("deleted_paint_target_keys")));
	}
	undo_redo->commit_action();
	_select_paint_layer(terrain->get_visible_paint_target_keys().find(target));
}

void CrimsonTerrainEditorPlugin::_inspect_paint_material() {
	const CrimsonTerrain *terrain = _get_terrain();
	if (terrain) {
		const Ref<Material> material = terrain->get_paint_target_material(selected_paint_target);
		if (material.is_valid()) {
			get_editor_interface()->edit_resource(material);
		}
	}
}

void CrimsonTerrainEditorPlugin::_show_brush_projection(CrimsonTerrain *p_terrain, const Vector3 &p_at, real_t p_radius, real_t p_falloff) {
	MeshInstance3D *projection = ObjectDB::get_instance<MeshInstance3D>(brush_projection_id);
	if (!projection) {
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(R"(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never;

uniform sampler2D mask_texture : filter_nearest, repeat_disable;
uniform vec2 brush_center;
uniform float brush_radius;
uniform float brush_falloff;
uniform bool alpha_stamp;
uniform vec2 mask_rotation;
uniform vec2 mask_scale;
uniform vec2 mask_bias;

void fragment() {
	vec2 offset = UV - brush_center;
	vec2 lookup = (alpha_stamp ? offset : UV) * mask_scale;
	if (!alpha_stamp) {
		lookup += mask_bias;
	}
	lookup = vec2(lookup.x * mask_rotation.x - lookup.y * mask_rotation.y,
			lookup.x * mask_rotation.y + lookup.y * mask_rotation.x);
	ivec2 size = textureSize(mask_texture, 0);
	if (alpha_stamp) {
		lookup += mask_bias;
		if (any(lessThan(lookup, vec2(0.0))) || any(greaterThan(lookup, vec2(size - ivec2(1))))) {
			discard;
		}
	} else {
		lookup = mod(lookup, vec2(size));
	}
	ivec2 texel = ivec2(floor(lookup));
	ivec2 next_texel = (texel + ivec2(1)) % size;
	vec2 ratio = fract(lookup);
	float left = mix(texelFetch(mask_texture, texel, 0).r, texelFetch(mask_texture, ivec2(texel.x, next_texel.y), 0).r, ratio.x);
	float right = mix(texelFetch(mask_texture, ivec2(next_texel.x, texel.y), 0).r, texelFetch(mask_texture, next_texel, 0).r, ratio.x);
	float opacity = mix(left, right, ratio.y);
	if (!alpha_stamp) {
		float distance_from_cursor = length(offset);
		float feather = brush_radius * brush_falloff;
		float inner = brush_radius - feather;
		float weight = feather > 0.0 ? 1.0 - smoothstep(inner, brush_radius, distance_from_cursor) : float(distance_from_cursor < brush_radius);
		opacity *= weight;
	}
	ALBEDO = vec3(0.26, 0.74, 0.91);
	ALPHA = opacity * 0.45;
}
)");
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(shader);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		projection = memnew(MeshInstance3D);
		projection->set_name(SNAME("TerrainBrushProjection"));
		projection->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		projection->set_mesh(mesh);
		projection->set_material_override(material);
		p_terrain->add_child(projection, false, Node::INTERNAL_MODE_BACK);
		brush_projection_id = projection->get_instance_id();
	}

	const Ref<ShaderMaterial> material = projection->get_material_override();
	Rect2 bounds;
	if (!p_terrain->configure_landscape_editor_brush_preview(*material.ptr(), p_at, p_radius, p_falloff, bounds)) {
		projection->hide();
		return;
	}
	const int columns = CLAMP(int(Math::ceil(bounds.size.x)), 2, 32);
	const int rows = CLAMP(int(Math::ceil(bounds.size.y)), 2, 32);
	const int stride = columns + 1;
	const real_t pitch = real_t(p_terrain->get_cell_size()) / p_terrain->get_height_segments_per_cell();
	struct Vertex {
		Vector3 position;
		Vector2 sample;
		bool valid = false;
	};
	Vector<Vertex> vertices;
	ERR_FAIL_COND(vertices.resize(stride * (rows + 1)) != OK);
	Vertex *grid = vertices.ptrw();
	for (int z = 0; z <= rows; ++z) {
		for (int x = 0; x <= columns; ++x) {
			Vertex &vertex = grid[z * stride + x];
			vertex.sample = bounds.position + bounds.size * Vector2(real_t(x) / columns, real_t(z) / rows);
			Vector3 normal;
			vertex.valid = p_terrain->sample_foliage_surface(vertex.sample * pitch, vertex.position, normal);
			vertex.position.y += 0.025;
		}
	}

	const Ref<ImmediateMesh> mesh = projection->get_mesh();
	mesh->clear_surfaces();
	bool started = false;
	const auto add_triangle = [&](const Vertex &p_a, const Vertex &p_b, const Vertex &p_c) {
		if (!p_a.valid || !p_b.valid || !p_c.valid) {
			return;
		}
		if (!started) {
			mesh->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
			started = true;
		}
		for (const Vertex *vertex : { &p_a, &p_b, &p_c }) {
			mesh->surface_set_uv(vertex->sample);
			mesh->surface_add_vertex(vertex->position);
		}
	};
	for (int z = 0; z < rows; ++z) {
		for (int x = 0; x < columns; ++x) {
			const Vertex *quad = grid + z * stride + x;
			add_triangle(quad[0], quad[1], quad[stride + 1]);
			add_triangle(quad[0], quad[stride + 1], quad[stride]);
		}
	}
	if (started) {
		mesh->surface_end();
	}
	projection->set_visible(started);
}

void CrimsonTerrainEditorPlugin::_show_component_brush_preview(CrimsonTerrain *p_terrain, MeshInstance3D *p_preview, const Vector3 &p_at, int p_size) {
	const Rect2i rect = p_terrain->get_landscape_component_brush_rectangle(p_at, p_size).intersection(Rect2i(Vector2i(), p_terrain->get_cell_count()));
	const Ref<ImmediateMesh> mesh = p_preview->get_mesh();
	mesh->clear_surfaces();
	const Ref<StandardMaterial3D> material = p_preview->get_material_override();
	material->set_albedo(Color(0.98, 0.96, 0.68));
	const real_t cell_size = p_terrain->get_cell_size();
	const Vector2i end = rect.get_end();
	bool has_lines = false;
	for (int z = rect.position.y; z < end.y; ++z) {
		for (int x = rect.position.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (!p_terrain->is_editor_terrain_component_loaded(cell)) {
				continue;
			}
			const Vector2 top_left = Vector2(cell) * cell_size;
			const Vector2 corners[] = { top_left, top_left + Vector2(cell_size, 0), top_left + Vector2(cell_size, cell_size), top_left + Vector2(0, cell_size) };
			const Vector2i adjacent[] = { Vector2i(0, -1), Vector2i(1, 0), Vector2i(0, 1), Vector2i(-1, 0) };
			for (int edge = 0; edge < 4; ++edge) {
				const Vector2i neighbor = cell + adjacent[edge];
				if (rect.has_point(neighbor) && p_terrain->is_editor_terrain_component_loaded(neighbor)) {
					continue;
				}
				const Vector2 from = corners[edge];
				const Vector2 to = corners[(edge + 1) % 4];
				Vector3 previous;
				bool previous_valid = false;
				constexpr int edge_subdivisions = 16;
				for (int segment = 0; segment <= edge_subdivisions; ++segment) {
					Vector3 point;
					Vector3 normal;
					const bool valid = p_terrain->sample_foliage_surface(from.lerp(to, real_t(segment) / edge_subdivisions), point, normal);
					if (valid && previous_valid) {
						if (!has_lines) {
							mesh->surface_begin(Mesh::PRIMITIVE_LINES);
							has_lines = true;
						}
						mesh->surface_add_vertex(previous + Vector3(0, 0.08, 0));
						mesh->surface_add_vertex(point + Vector3(0, 0.08, 0));
					}
					previous = point;
					previous_valid = valid;
				}
			}
		}
	}
	if (has_lines) {
		mesh->surface_end();
	}
	ring_radius = 0.0;
	ring_inner_radius = 0.0;
	ring_follows_terrain = true;
	ring_foliage_center = p_at;
	p_preview->set_transform(Transform3D());
	p_preview->set_visible(has_lines);
	if (MeshInstance3D *projection = ObjectDB::get_instance<MeshInstance3D>(brush_projection_id)) {
		projection->hide();
	}
}

void CrimsonTerrainEditorPlugin::_show_brush_ring(CrimsonTerrain *p_terrain, const Vector3 &p_at, BrushMode p_mode, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	if (p_mode == BrushMode::REGION_COPY_PASTE && sculpt_brush_profile.shape->get_selected_id() == REGION_GIZMO_BRUSH) {
		_hide_brush_ring();
		return;
	}
	_update_flatten_target_preview(p_terrain, p_at, p_mode);
	MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id);
	if (!ring) {
		ring = memnew(MeshInstance3D);
		ring->set_name(SNAME("TerrainBrushPreview"));
		ring->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);

		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		material->set_albedo(Color(0.98, 0.96, 0.68));
		ring->set_material_override(material);

		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		ring->set_mesh(mesh);
		p_terrain->add_child(ring, false, Node::INTERNAL_MODE_BACK);
		brush_ring_id = ring->get_instance_id();
		ring_radius = 0.0;
	}

	const bool foliage = _is_foliage_mode(p_mode);
	const bool painting = p_mode == BrushMode::PAINT ||
			(_is_painting() && (p_mode == BrushMode::VISIBILITY || p_mode == BrushMode::REGION_MASK));
	const bool mountain = p_mode == BrushMode::MOUNTAIN;
	const bool ramp = p_mode == BrushMode::RAMP;
	const bool region = _is_sculpt_region_tool(p_mode) && p_mode != BrushMode::REGION_COPY_PASTE;
	const bool visibility = p_mode == BrushMode::VISIBILITY;
	const BrushProfileWidgets &profile = painting ? paint_brush_profile : sculpt_brush_profile;
	const int shape = p_mode == BrushMode::ERASE ? CrimsonTerrain::SCULPT_BRUSH_CIRCLE : profile.shape->get_selected_id();
	const bool terrain_brush = !foliage && !mountain && !ramp && !region;
	if (terrain_brush && shape == CrimsonTerrain::SCULPT_BRUSH_COMPONENT) {
		_show_component_brush_preview(p_terrain, ring, p_at, int(profile.component_size->get_value()));
		return;
	}
	const bool drape = foliage || (!painting && !mountain && !ramp && !region && !visibility);
	const bool single = p_mode == BrushMode::FOLIAGE_SINGLE;
	const bool reapply = p_mode == BrushMode::FOLIAGE_REAPPLY;
	const bool fill = p_mode == BrushMode::FOLIAGE_FILL;
	const bool selecting = _is_foliage_selection_mode(p_mode);
	real_t brush_radius = radius->get_value() * LANDSCAPE_UNIT_METRES;
	real_t falloff = sculpt_falloff->get_value();
	if (foliage) {
		brush_radius = foliage_radius->get_value();
		if (single) {
			brush_radius = FOLIAGE_SINGLE_PREVIEW_RADIUS;
		} else if (p_mode == BrushMode::FOLIAGE_SELECT) {
			brush_radius = FOLIAGE_SELECT_RADIUS;
		}
		falloff = foliage_falloff->get_value() * 0.01;
	} else if (_uses_landscape_paint_values(p_mode)) {
		brush_radius = paint_radius->get_value() * LANDSCAPE_UNIT_METRES;
		falloff = paint_falloff->get_value();
	} else if (mountain) {
		brush_radius = mountain_width->get_value() * 0.5;
	} else if (ramp) {
		brush_radius = ramp_width->get_value() * LANDSCAPE_UNIT_METRES * 0.5;
	} else if (region) {
		brush_radius = FOLIAGE_SINGLE_PREVIEW_RADIUS;
	}
	const real_t ring_lift = foliage ? real_t(0.15) : CLAMP(brush_radius * real_t(0.08), real_t(0.005), real_t(0.15));
	const real_t inner_radius = mountain || ramp || region || visibility || single || fill || selecting || (terrain_brush && shape == CrimsonTerrain::SCULPT_BRUSH_ALPHA) ? 0.0 : brush_radius * (1.0 - falloff);
	const bool blocked = terrain_brush && p_terrain->is_landscape_editor_brush_blocked(Span<Vector3>(&p_at, 1), brush_radius, true);
	Color ring_color(0.98, 0.96, 0.68);
	if (blocked) {
		ring_color = Color(0.96, 0.26, 0.22);
	} else if (p_mode == BrushMode::FOLIAGE_ERASE || p_mode == BrushMode::ERASE || visibility) {
		ring_color = Color(0.99, 0.49, 0.39);
	} else if (reapply || selecting || ramp || region) {
		ring_color = Color(0.43, 0.86, 1.0);
	} else if (foliage) {
		ring_color = Color(0.56, 0.99, 0.62);
	}
	const Ref<StandardMaterial3D> material = ring->get_material_override();
	if (material->get_albedo() != ring_color) {
		material->set_albedo(ring_color);
	}
	const ObjectID receiver = p_mesh_hit ? p_mesh_hit->receiver : ObjectID();
	const Vector3 receiver_normal = p_mesh_hit ? p_mesh_hit->normal : Vector3();
	if (brush_radius != ring_radius || inner_radius != ring_inner_radius || drape != ring_follows_terrain ||
			(drape && (p_at != ring_foliage_center || receiver != ring_foliage_receiver || receiver_normal != ring_foliage_normal))) {
		Ref<ImmediateMesh> mesh = ring->get_mesh();
		mesh->clear_surfaces();
		Vector3 tangent;
		Vector3 bitangent;
		if (p_mesh_hit) {
			const Vector3 axis = Math::abs(receiver_normal.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
			tangent = receiver_normal.cross(axis).normalized();
			bitangent = receiver_normal.cross(tangent);
			const Vector3 center = p_at + receiver_normal * 0.06;
			const real_t marker = MIN(brush_radius * 0.3, real_t(0.4));
			mesh->surface_begin(Mesh::PRIMITIVE_LINES);
			mesh->surface_add_vertex(p_terrain->to_local(center - tangent * marker));
			mesh->surface_add_vertex(p_terrain->to_local(center + tangent * marker));
			mesh->surface_add_vertex(p_terrain->to_local(center - bitangent * marker));
			mesh->surface_add_vertex(p_terrain->to_local(center + bitangent * marker));
			mesh->surface_end();
		}
		const auto add_ring = [&](real_t p_ring_radius) {
			if (p_mesh_hit) {
				const real_t depth = MAX(real_t(0.12), p_ring_radius * 0.4);
				Vector3 previous;
				bool previous_valid = false;
				bool started = false;
				for (int i = 0; i <= BRUSH_RING_SEGMENTS; ++i) {
					const real_t angle = real_t(Math::TAU) * i / BRUSH_RING_SEGMENTS;
					const Vector3 sample = p_at + (tangent * Math::cos(angle) + bitangent * Math::sin(angle)) * p_ring_radius;
					CrimsonFoliageMeshQuery::Hit projected;
					const bool valid = foliage_mesh_query.raycast(sample + receiver_normal * depth, -receiver_normal, depth * 2.0, projected, receiver);
					if (valid) {
						const Vector3 point = p_terrain->to_local(projected.position + projected.normal * 0.06);
						if (previous_valid) {
							if (!started) {
								mesh->surface_begin(Mesh::PRIMITIVE_LINES);
								started = true;
							}
							mesh->surface_add_vertex(previous);
							mesh->surface_add_vertex(point);
						}
						previous = point;
					}
					previous_valid = valid;
				}
				if (started) {
					mesh->surface_end();
				}
				return;
			}
			if (drape) {
				const Vector3 center = p_terrain->to_local(p_at);
				Vector3 previous;
				bool started = false;
				bool previous_valid = false;
				for (int i = 0; i <= BRUSH_RING_SEGMENTS; ++i) {
					const real_t angle = real_t(Math::TAU) * i / BRUSH_RING_SEGMENTS;
					const Vector2 local_offset(Math::cos(angle) * p_ring_radius, Math::sin(angle) * p_ring_radius);
					Vector3 point;
					Vector3 normal;
					const bool valid = p_terrain->sample_foliage_surface(Vector2(center.x, center.z) + local_offset, point, normal);
					if (valid && previous_valid) {
						if (!started) {
							mesh->surface_begin(Mesh::PRIMITIVE_LINES);
							started = true;
						}
						mesh->surface_add_vertex(previous + Vector3(0, ring_lift, 0));
						mesh->surface_add_vertex(point + Vector3(0, ring_lift, 0));
					}
					previous = point;
					previous_valid = valid;
				}
				if (started) {
					mesh->surface_end();
				}
				return;
			}
			mesh->surface_begin(Mesh::PRIMITIVE_LINE_STRIP);
			for (int i = 0; i <= BRUSH_RING_SEGMENTS; i++) {
				const real_t angle = real_t(Math::TAU) * i / BRUSH_RING_SEGMENTS;
				mesh->surface_add_vertex(Vector3(Math::cos(angle) * p_ring_radius, 0.0, Math::sin(angle) * p_ring_radius));
			}
			mesh->surface_end();
		};
		add_ring(brush_radius);
		if (inner_radius > 0.0 && inner_radius < brush_radius) {
			add_ring(inner_radius);
		}
		ring_radius = brush_radius;
		ring_inner_radius = inner_radius;
		ring_follows_terrain = drape;
		ring_foliage_center = p_at;
		ring_foliage_receiver = receiver;
		ring_foliage_normal = receiver_normal;
	}
	if (drape) {
		ring->set_transform(Transform3D());
	} else {
		ring->set_global_transform(Transform3D(Basis(), p_at + Vector3(0, 0.15, 0)));
	}
	ring->show();
	if (!blocked && terrain_brush && shape != CrimsonTerrain::SCULPT_BRUSH_CIRCLE) {
		_show_brush_projection(p_terrain, p_at, brush_radius, falloff);
	} else if (MeshInstance3D *projection = ObjectDB::get_instance<MeshInstance3D>(brush_projection_id)) {
		projection->hide();
	}
}

MeshInstance3D *CrimsonTerrainEditorPlugin::_get_sculpt_path_preview(CrimsonTerrain *p_terrain, const Color &p_color) {
	MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(mountain_preview_id);
	if (!preview) {
		preview = memnew(MeshInstance3D);
		preview->set_name(SNAME("TerrainSculptPathPreview"));
		preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		preview->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		preview->set_mesh(mesh);
		p_terrain->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		mountain_preview_id = preview->get_instance_id();
	}
	const Ref<StandardMaterial3D> material = preview->get_material_override();
	if (material->get_albedo() != p_color) {
		material->set_albedo(p_color);
	}
	return preview;
}

void CrimsonTerrainEditorPlugin::_show_mountain_preview(CrimsonTerrain *p_terrain) {
	MeshInstance3D *preview = _get_sculpt_path_preview(p_terrain, Color(0.98, 0.72, 0.38));
	const Vector3 center = mountain_points[0];
	const real_t rise = mountain_rise->get_value();
	const real_t half_width = mountain_width->get_value() * 0.5;
	const Vector3 up = Vector3(0, 0.2, 0);
	Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	mesh->surface_begin(Mesh::PRIMITIVE_LINES);
	if (mountain_points.size() == 1) {
		mesh->surface_add_vertex(up);
		mesh->surface_add_vertex(up + Vector3(0, rise, 0));
	} else {
		for (int i = 1; i < mountain_points.size(); ++i) {
			const Vector3 previous = mountain_points[i - 1] - center + up;
			const Vector3 current = mountain_points[i] - center + up;
			const Vector3 crest(0, rise, 0);
			const Vector3 offset = Vector3(current.z - previous.z, 0.0, previous.x - current.x).normalized() * half_width;
			mesh->surface_add_vertex(previous + crest);
			mesh->surface_add_vertex(current + crest);
			mesh->surface_add_vertex(previous + offset);
			mesh->surface_add_vertex(current + offset);
			mesh->surface_add_vertex(previous - offset);
			mesh->surface_add_vertex(current - offset);
		}
	}
	mesh->surface_end();
	preview->set_global_transform(Transform3D(Basis(), center));
	preview->show();
}

void CrimsonTerrainEditorPlugin::_hide_brush_ring() {
	landscape_brush_dragging = false;
	if (MeshInstance3D *projection = ObjectDB::get_instance<MeshInstance3D>(brush_projection_id)) {
		projection->hide();
	}
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(mountain_preview_id)) {
		preview->hide();
	}
	if (MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id)) {
		ring->hide();
	}
}

void CrimsonTerrainEditorPlugin::_remove_brush_ring() {
	if (MeshInstance3D *projection = ObjectDB::get_instance<MeshInstance3D>(brush_projection_id)) {
		projection->hide();
		projection->queue_free();
	}
	brush_projection_id = ObjectID();
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(flatten_preview_id)) {
		preview->hide();
		preview->queue_free();
	}
	flatten_preview_id = ObjectID();
	flatten_preview_local_hit = Vector3();
	flatten_preview_has_pick = false;
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(mountain_preview_id)) {
		preview->hide();
		preview->queue_free();
	}
	mountain_preview_id = ObjectID();
	if (MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id)) {
		ring->hide();
		ring->queue_free();
	}
	brush_ring_id = ObjectID();
}

void CrimsonTerrainEditorPlugin::_update_flatten_target_preview(CrimsonTerrain *p_terrain, const Vector3 &p_hit, BrushMode p_mode) {
	if (p_mode != BrushMode::FLATTEN) {
		return;
	}
	flatten_preview_local_hit = p_terrain->to_local(p_hit);
	flatten_preview_has_pick = flatten_pick_target->is_pressed();
	if (flatten_preview_has_pick) {
		flatten_preview_pick_elevation = p_terrain->get_landscape_flatten_hit_elevation(flatten_preview_local_hit);
		_display_flatten_pick_elevation(flatten_preview_pick_elevation * LANDSCAPE_UNITS_PER_METRE);
	}
	_refresh_flatten_target_preview();
}

void CrimsonTerrainEditorPlugin::_flatten_target_pick_toggled(bool p_enabled) {
	flatten_preview_has_pick = false;
	set_process_input(p_enabled);
	if (p_enabled) {
		_finish_stroke();
		_hide_brush_ring();
	}
	_display_flatten_pick_elevation(flatten_target->get_value());
	_refresh_flatten_target_preview();
}

void CrimsonTerrainEditorPlugin::_display_flatten_pick_elevation(double p_elevation) {
	// Only the displayed number changes while picking. The resource preference
	// and the Range's stored value remain the confirmed target.
	flatten_target->get_line_edit()->set_text(String::num(p_elevation));
}

void CrimsonTerrainEditorPlugin::_complete_flatten_target_pick(bool p_accept) {
	const bool picked = p_accept && flatten_preview_has_pick && _get_terrain();
	const double elevation = flatten_preview_pick_elevation * LANDSCAPE_UNITS_PER_METRE;
	flatten_pick_target->set_pressed(false);
	if (picked) {
		flatten_target->set_value(elevation);
		_display_flatten_pick_elevation(flatten_target->get_value());
	}
}

void CrimsonTerrainEditorPlugin::input(const Ref<InputEvent> &p_event) {
	if (!flatten_pick_target || !flatten_pick_target->is_pressed()) {
		return;
	}
	Viewport *viewport = get_viewport();
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && !key->is_echo() && key->get_keycode() == Key::ESCAPE) {
		_complete_flatten_target_pick(false);
		viewport->set_input_as_handled();
		return;
	}
	const Ref<InputEventMouseButton> button = p_event;
	if (button.is_valid() && button->is_pressed() && button->get_button_index() == MouseButton::LEFT) {
		Control *clicked = viewport->gui_find_control(button->get_position());
		if (clicked == flatten_pick_target) {
			return;
		}
		Node3DEditorViewport *view = clicked ? Object::cast_to<Node3DEditorViewport>(clicked->get_parent()) : nullptr;
		if (!view || view->get_surface() != clicked) {
			_complete_flatten_target_pick(false);
		}
	}
}

void CrimsonTerrainEditorPlugin::_refresh_flatten_target_preview() {
	MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(flatten_preview_id);
	const bool active = editing && tabs->get_current_tab() == TAB_SCULPT && sculpt_mode == BrushMode::FLATTEN;
	if (!active) {
		flatten_preview_local_hit = Vector3();
		flatten_preview_has_pick = false;
		if (flatten_pick_target->is_pressed()) {
			flatten_pick_target->set_pressed_no_signal(false);
			set_process_input(false);
			_display_flatten_pick_elevation(flatten_target->get_value());
		}
	}
	CrimsonTerrain *terrain = _get_terrain();
	if (!active || !terrain || !terrain->has_terrain() ||
			flatten_reference->get_selected_id() != 1 || !flatten_show_target->is_pressed()) {
		if (preview) {
			preview->hide();
		}
		return;
	}

	const real_t sample_spacing = real_t(terrain->get_cell_size()) / terrain->get_height_segments_per_cell();
	const real_t horizontal_scale = terrain->get_global_transform().basis.get_column(0).length();
	if (horizontal_scale == 0.0 || sample_spacing <= 0.0) {
		if (preview) {
			preview->hide();
		}
		return;
	}
	if (!preview) {
		preview = memnew(MeshInstance3D);
		preview->set_name(SNAME("TerrainFlattenTargetPlane"));
		preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		material->set_albedo(Color(0.38, 0.78, 1.0, 0.57));
		preview->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		preview->set_mesh(mesh);
		terrain->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		flatten_preview_id = preview->get_instance_id();
		flatten_preview_radius = 0.0;
	}

	const real_t preview_radius = radius->get_value() * LANDSCAPE_UNIT_METRES / horizontal_scale;
	if (!Math::is_equal_approx(flatten_preview_radius, preview_radius)) {
		const Ref<ImmediateMesh> mesh = preview->get_mesh();
		mesh->clear_surfaces();
		mesh->surface_begin(Mesh::PRIMITIVE_LINES);
		constexpr int divisions = 8;
		for (int row = 0; row <= divisions; ++row) {
			const real_t offset = Math::lerp(-preview_radius, preview_radius, real_t(row) / divisions);
			mesh->surface_add_vertex(Vector3(-preview_radius, 0, offset));
			mesh->surface_add_vertex(Vector3(preview_radius, 0, offset));
			mesh->surface_add_vertex(Vector3(offset, 0, -preview_radius));
			mesh->surface_add_vertex(Vector3(offset, 0, preview_radius));
		}
		mesh->surface_end();
		flatten_preview_radius = preview_radius;
	}
	const real_t elevation = flatten_pick_target->is_pressed() && flatten_preview_has_pick
			? flatten_preview_pick_elevation
			: flatten_target->get_value() / LANDSCAPE_UNITS_PER_METRE;
	const real_t x = Math::floor(flatten_preview_local_hit.x / sample_spacing + 0.5) * sample_spacing;
	const real_t z = Math::floor(flatten_preview_local_hit.z / sample_spacing + 0.5) * sample_spacing;
	preview->set_position(Vector3(x, terrain->get_landscape_flatten_local_height(elevation), z));
	preview->show();
}

void CrimsonTerrainEditorPlugin::_refresh_flatten_numeric_sliders() {
	if (!flatten_target_slider || !terrace_interval_slider) {
		return;
	}
	const CrimsonTerrain *terrain = _get_terrain();
	for (const bool is_interval : { false, true }) {
		const FlattenSliderRange range = get_flatten_slider_range(terrain, is_interval);
		const SpinBox *number = is_interval ? terrace_interval : flatten_target;
		HSlider *slider = is_interval ? terrace_interval_slider : flatten_target_slider;
		const double fraction = range.maximum > range.minimum
				? CLAMP(Math::inverse_lerp(range.minimum, range.maximum, number->get_value()), 0.0, 1.0)
				: 0.0;
		slider->set_value_no_signal(range.curve(fraction, FLATTEN_SLIDER_EXPONENT));
	}
}

void CrimsonTerrainEditorPlugin::_set_flatten_numeric_slider(double p_fraction, bool p_interval) {
	const FlattenSliderRange range = get_flatten_slider_range(_get_terrain(), p_interval);
	const double fraction = range.curve(p_fraction, 1.0 / FLATTEN_SLIDER_EXPONENT);
	SpinBox *number = p_interval ? terrace_interval : flatten_target;
	number->set_value(Math::lerp(range.minimum, range.maximum, fraction));
}

void CrimsonTerrainEditorPlugin::_sample_landscape_flatten_anchor(CrimsonTerrain *p_terrain, const Vector3 &p_hit, bool p_repick) {
	flatten_anchor = p_hit;
	flatten_normal = Vector3();
	if (!p_repick && flatten_reference->get_selected_id() == 1) {
		Vector3 local = p_terrain->to_local(p_hit);
		local.y = p_terrain->get_landscape_flatten_local_height(flatten_target->get_value() / LANDSCAPE_UNITS_PER_METRE);
		flatten_anchor = p_terrain->to_global(local);
		flatten_anchor_valid = true;
		return;
	}
	const bool use_slope = flatten_reference->get_selected_id() == 0 && flatten_match_slope->is_pressed();
	flatten_anchor_valid = p_terrain->sample_landscape_flatten_target(p_hit, use_slope, sculpt_combined_layers->is_pressed(), flatten_anchor, flatten_normal);
}

bool CrimsonTerrainEditorPlugin::_is_landscape_paint_hover_allowed(CrimsonTerrain *p_terrain, const Vector3 &p_hit, bool p_composed, bool p_visibility) const {
	const real_t brush_radius = (p_visibility ? radius : paint_radius)->get_value() * LANDSCAPE_UNIT_METRES;
	return p_terrain->can_apply_editor_paint_at_hover(p_hit, brush_radius, selected_paint_layer, paint_restriction->get_selected_id(),
			int(paint_max_layers->get_value()), p_composed, p_visibility);
}

void CrimsonTerrainEditorPlugin::_update_landscape_paint_hover() {
	CrimsonTerrain *terrain = _get_terrain();
	const int tab = tabs->get_current_tab();
	const BrushMode tool = tab == TAB_PAINT ? _paint_viewport_tool() : sculpt_mode;
	const bool visibility = (tab == TAB_PAINT || tab == TAB_SCULPT) && tool == BrushMode::VISIBILITY;
	if (!editing || (!visibility && (tab != TAB_PAINT || tool != BrushMode::PAINT)) || !terrain ||
			terrain->get_instance_id() != paint_hover_terrain) {
		paint_hover_terrain = ObjectID();
		paint_hover_sampled = false;
		if (!landscape_stroke_camera_id.is_valid() && !foliage_stroke_camera_id.is_valid()) {
			set_process(false);
		}
		return;
	}
	// Unreal updates the brush's eligibility after applying the tool for this frame.
	const bool active_paint = landscape_stroke_camera_id.is_valid() && (brush_mode == BrushMode::PAINT || brush_mode == BrushMode::VISIBILITY);
	paint_hover_allowed = _is_landscape_paint_hover_allowed(terrain, paint_hover_hit, !active_paint, visibility);
	paint_hover_sampled = true;
	paint_hover_visibility = visibility;
}

void CrimsonTerrainEditorPlugin::_apply_landscape_brush_tick(CrimsonTerrain *p_terrain, real_t p_delta, bool p_promote_detail, bool p_first_tick) {
	if (landscape_stroke_points.is_empty()) {
		return;
	}
	const real_t pressure = landscape_stroke_pressure;
	const bool flatten = brush_mode == BrushMode::FLATTEN;
	const bool flat_interval = flatten && flatten_direction->get_selected_id() == 4 &&
			(flatten_reference->get_selected_id() != 0 || !flatten_match_slope->is_pressed());
	const bool painting = brush_mode == BrushMode::PAINT;
	const bool editing_allow_list = painting && selected_paint_layer > 0 && paint_operation->get_selected_id() == 0 &&
			paint_restriction->get_selected_id() == 3 && paint_stroke_allow_list != 0;
	const bool picking_paint_reference = painting && paint_operation->get_selected_id() == 2 && paint_flatten_anchor_pending;
	const bool erosion_post_effect = brush_mode == BrushMode::EROSION || (brush_mode == BrushMode::HYDRO_EROSION && hydro_detail_smoothing->is_pressed());
	const bool skip_zero_pressure = pressure == 0.0 && brush_mode != BrushMode::VISIBILITY && !flatten &&
			!picking_paint_reference && !erosion_post_effect && !editing_allow_list;
	const Vector3 last_hit = landscape_stroke_points[landscape_stroke_points.size() - 1];
	const bool paint_values = _uses_landscape_paint_values(brush_mode);
	const real_t brush_radius = (paint_values ? paint_radius : radius)->get_value() * LANDSCAPE_UNIT_METRES;
	const bool gizmo = brush_mode == BrushMode::REGION_COPY_PASTE && sculpt_brush_profile.shape->get_selected_id() == REGION_GIZMO_BRUSH;
	// The first brush application establishes the Alpha direction origin even at zero pressure.
	if ((!gizmo && !editing_allow_list && p_terrain->is_landscape_editor_brush_blocked(landscape_stroke_points.span(), brush_radius)) ||
			!p_terrain->prepare_landscape_editor_brush_tick(last_hit, OS::get_singleton()->get_ticks_usec()) || skip_zero_pressure) {
		landscape_stroke_points.clear();
		return;
	}
	if (flatten && !flat_interval && (pressure == 0.0 || strength->get_value() == 0.0)) {
		const bool repick = flatten_pick_each_apply->is_pressed();
		if (p_terrain->can_edit_active_height_edit_layer() && (repick || !flatten_anchor_valid)) {
			// Sampling the first valid dab does not require opening a write stroke.
			_sample_landscape_flatten_anchor(p_terrain, landscape_stroke_points[0], repick);
		}
		landscape_stroke_points.clear();
		return;
	}
	const real_t amount = (paint_values ? paint_strength : strength)->get_value();
	if (tabs->get_current_tab() == TAB_SCULPT && !gizmo && brush_mode != BrushMode::VISIBILITY && amount == 0.0 &&
			!flat_interval && !(brush_mode == BrushMode::HYDRO_EROSION && hydro_detail_smoothing->is_pressed())) {
		// Keep the cursor and gesture active without allocating a height write at zero strength.
		landscape_stroke_points.clear();
		return;
	}
	if (landscape_height_stroke_pending) {
		p_terrain->begin_landscape_height_stroke(sculpt_combined_layers->is_pressed());
		landscape_height_stroke_pending = false;
	}
	if (p_promote_detail) {
		const int count = landscape_stroke_points.size();
		const int visible_positions = MIN(count, 10);
		for (int i = 0; i < visible_positions; i++) {
			const int index = count <= visible_positions ? i : i * (count - 1) / (visible_positions - 1);
			p_terrain->ensure_editor_brush_detail(landscape_stroke_points[index], brush_radius);
		}
	}
	if (painting) {
		const real_t rolloff = paint_falloff->get_value();
		const real_t target_weight = paint_opacity->get_value() * 0.01;
		const bool use_target = paint_use_target_value->is_pressed();
		const int restriction = paint_restriction->get_selected_id();
		const int max_layers = int(paint_max_layers->get_value());
		const bool restore_automatic = paint_operation->get_selected_id() == 0 && selected_paint_layer == 0 && restore_auto_button->is_visible() && restore_auto_button->is_pressed();
		if (!restore_automatic && !editing_allow_list && paint_brush_profile.shape->get_selected_id() != CrimsonTerrain::SCULPT_BRUSH_COMPONENT &&
				(restriction == 3 || ((restriction == 1 || restriction == 2) && max_layers > 0))) {
			const bool allowed = paint_hover_sampled && !paint_hover_visibility ? paint_hover_allowed : _is_landscape_paint_hover_allowed(p_terrain, last_hit, p_first_tick);
			if (!allowed) {
				landscape_stroke_points.clear();
				return;
			}
		}
		switch (paint_operation->get_selected_id()) {
			case 1:
				p_terrain->smooth_editor_paint_target(landscape_stroke_points, brush_radius, rolloff, selected_paint_layer, amount, pressure,
						int(paint_filter_radius->get_value()), paint_detail_smoothing->is_pressed(), paint_detail_scale->get_value(), restriction, max_layers);
				break;
			case 2:
				if (paint_flatten_anchor_pending) {
					if (!p_terrain->sample_editor_paint_target(landscape_stroke_points[0], selected_paint_layer, paint_flatten_anchor)) {
						break;
					}
					paint_flatten_anchor_pending = false;
				}
				p_terrain->flatten_editor_paint_target(landscape_stroke_points, brush_radius, rolloff, selected_paint_layer, amount, pressure,
						paint_flatten_anchor, paint_flatten_direction->get_selected_id(), restriction, max_layers);
				break;
			case 3:
				p_terrain->paint_landscape_noise(landscape_stroke_points, brush_radius, amount, pressure, rolloff, selected_paint_layer,
						paint_noise_wavelength->get_value(), paint_noise_direction->get_selected_id(), use_target, target_weight, restriction, max_layers);
				break;
			default: {
				p_terrain->apply_editor_paint_tick(landscape_stroke_points, brush_radius, amount, rolloff, restore_automatic ? -1 : selected_paint_layer, landscape_pending_shift,
						use_target, target_weight, pressure, paint_stroke_control, paint_exclusive_mode->get_selected_id(), restriction, max_layers, paint_stroke_allow_list);
			} break;
		}
		landscape_stroke_points.clear();
		return;
	}

	const real_t falloff = (paint_values ? paint_falloff : sculpt_falloff)->get_value();

	// Both Raw and Combined height writes can change the final surface that
	// a subsequent Combined Flatten anchor samples after publication.
	p_terrain->begin_landscape_height_publication();
	switch (brush_mode) {
		case BrushMode::FLATTEN: {
			const bool repick = flatten_pick_each_apply->is_pressed();
			if (repick) {
				_sample_landscape_flatten_anchor(p_terrain, landscape_stroke_points[0], true);
			} else if (!flatten_anchor_valid) {
				_sample_landscape_flatten_anchor(p_terrain, landscape_stroke_points[0]);
			}
			if (flatten_anchor_valid) {
				p_terrain->flatten_landscape_editor_brush(landscape_stroke_points, brush_radius, falloff, amount * pressure,
						flatten_anchor, flatten_direction->get_selected_id(), flatten_normal,
						terrace_interval->get_value(), terrace_smoothness->get_value());
			}
		} break;
		case BrushMode::SMOOTH: {
			p_terrain->smooth_landscape_editor_brush(landscape_stroke_points, brush_radius, falloff, amount * pressure,
					int(smooth_filter_radius->get_value()), smooth_detail_enabled->is_pressed(), smooth_preserve_detail->get_value());
		} break;
		case BrushMode::EROSION: {
			p_terrain->sculpt_landscape_erosion(landscape_stroke_points, brush_radius, amount, pressure, falloff,
					int(erosion_talus_angle->get_value()), int(erosion_iterations->get_value()), erosion_noise_scale->get_value(),
					erosion_noise_direction->get_selected_id(), erosion_use_layer_hardness->is_pressed());
		} break;
		case BrushMode::HYDRO_EROSION: {
			p_terrain->sculpt_landscape_hydro(landscape_stroke_points, brush_radius, amount, pressure, falloff,
					int(hydro_rainfall->get_value()), hydro_sediment_capacity->get_value(), int(hydro_iterations->get_value()),
					hydro_rain_wavelength->get_value(), hydro_rain_direction->get_selected_id(),
					hydro_detail_smoothing->is_pressed(), hydro_detail_scale->get_value());
		} break;
		case BrushMode::NOISE: {
			p_terrain->sculpt_landscape_noise(landscape_stroke_points, brush_radius, amount, pressure, falloff, noise_wavelength->get_value(),
					noise_direction->get_selected_id());
		} break;
		case BrushMode::ERASE: {
			p_terrain->erase_landscape_editor_brush(landscape_stroke_points, brush_radius, falloff, amount * pressure);
		} break;
		case BrushMode::VISIBILITY: {
			const bool hide = (_is_painting() || height_visibility_mode->get_selected_id() == 0) != landscape_pending_shift;
			const int restriction = paint_restriction->get_selected_id();
			const int max_layers = int(paint_max_layers->get_value());
			const bool restricted = restriction == 3 || ((restriction == 1 || restriction == 2) && max_layers > 0);
			const bool allowed = !restricted || (paint_hover_sampled && paint_hover_visibility ? paint_hover_allowed :
					_is_landscape_paint_hover_allowed(p_terrain, last_hit, p_first_tick, true));
			if (allowed) {
				p_terrain->apply_editor_visibility_tick(landscape_stroke_points, brush_radius, hide, falloff);
			}
		} break;
		case BrushMode::REGION_MASK: {
			p_terrain->apply_height_region_mask_tick(landscape_stroke_points, brush_radius, amount, falloff, landscape_pending_shift, pressure);
		} break;
		case BrushMode::REGION_COPY_PASTE: {
			if (!sculpt_height_clipboard.is_empty() && sculpt_gizmo_terrain == p_terrain->get_instance_id()) {
				const Vector3 scale = _region_gizmo_paste_scale();
				const Vector3 center = p_terrain->to_global(sculpt_gizmo_center);
				const real_t rotation = region_paste_rotation->get_value();
				const int mode = region_paste_mode->get_selected_id();
				const bool all_targets = region_apply_to_all_targets->is_pressed();
				if (sculpt_brush_profile.shape->get_selected_id() == REGION_GIZMO_BRUSH) {
					const real_t feather = region_smooth_gizmo->is_pressed() ? region_paste_feather->get_value() : 0.0;
					p_terrain->paste_landscape_editor_region(center, sculpt_height_clipboard, scale, rotation, feather, mode, all_targets);
				} else {
					p_terrain->paste_landscape_editor_brush(landscape_stroke_points, brush_radius, falloff, amount, pressure,
							center, sculpt_height_clipboard, scale, rotation, mode, all_targets);
				}
			}
		} break;
		case BrushMode::RAISE:
		case BrushMode::LOWER: {
			const real_t frame_seconds = p_delta > 0.0 ? MIN(p_delta, real_t(0.1)) : real_t(1.0 / 60.0);
			const real_t distance = amount * brush_radius * pressure * frame_seconds * 3.0;
			const bool lower = brush_mode == BrushMode::LOWER || landscape_pending_shift;
			p_terrain->apply_landscape_editor_sculpt(landscape_stroke_points, brush_radius, lower ? -distance : distance, falloff, sculpt_clay->is_pressed());
		} break;
		default:
			break;
	}
	p_terrain->end_landscape_height_publication();
	landscape_stroke_points.clear();
}

void CrimsonTerrainEditorPlugin::_process_landscape_stroke() {
	if (!landscape_stroke_camera_id.is_valid()) {
		return;
	}
	CrimsonTerrain *terrain = _get_terrain();
	const Control *stroke_surface = ObjectDB::get_instance<Control>(landscape_stroke_focus_surface_id);
	const bool lost_focus = landscape_stroke_focus_surface_id.is_valid() && (!stroke_surface || !stroke_surface->has_focus());
	if (!terrain || !ObjectDB::get_instance<Camera3D>(landscape_stroke_camera_id) || lost_focus) {
		if (lost_focus) {
			landscape_brush_dragging = false;
		}
		_finish_stroke();
		return;
	}
	const real_t delta = get_process_delta_time();
	const bool moved = !landscape_stroke_points.is_empty();
	if (!moved && landscape_stroke_contact && landscape_stroke_stationary && landscape_stroke_idle >= LANDSCAPE_STATIONARY_DELAY) {
		landscape_stroke_points.push_back(landscape_stroke_hit);
		landscape_pending_shift = landscape_stroke_shift;
	}
	const bool applied = !landscape_stroke_points.is_empty();
	_apply_landscape_brush_tick(terrain, delta, moved);
	if (applied && landscape_stroke_contact && brush_mode != BrushMode::PAINT && brush_mode != BrushMode::REGION_MASK && brush_mode != BrushMode::VISIBILITY) {
		const Vector3 local_hit = terrain->to_local(landscape_stroke_hit);
		Vector3 point;
		Vector3 normal;
		if (terrain->sample_foliage_surface(Vector2(local_hit.x, local_hit.z), point, normal)) {
			_show_brush_ring(terrain, terrain->to_global(point), brush_mode, nullptr);
		}
	}
	landscape_stroke_idle += delta;
}

void CrimsonTerrainEditorPlugin::_commit_height_stroke(CrimsonTerrain *p_terrain, const String &p_action) {
	Dictionary before;
	Dictionary after;
	p_terrain->end_height_stroke(before, after);
	if (after.is_empty()) {
		return;
	}
	EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
	undo_redo->create_action(p_action, UndoRedo::MERGE_DISABLE, p_terrain);
	undo_redo->add_do_method(p_terrain, SNAME("apply_height_patch"), after);
	undo_redo->add_undo_method(p_terrain, SNAME("apply_height_patch"), before);
	undo_redo->commit_action(false);
}

void CrimsonTerrainEditorPlugin::_finish_stroke() {
	if (!stroke_active) {
		return;
	}
	if (landscape_stroke_camera_id.is_valid()) {
		if (CrimsonTerrain *terrain = _get_terrain()) {
			_apply_landscape_brush_tick(terrain, get_process_delta_time(), true);
		}
		landscape_stroke_points.clear();
		landscape_stroke_camera_id = ObjectID();
		landscape_stroke_focus_surface_id = ObjectID();
		landscape_stroke_contact = false;
		landscape_stroke_pressure = 1.0;
		landscape_stroke_pen = false;
		set_process(paint_hover_terrain.is_valid());
	}
	stroke_active = false;
	has_last_stamp = false;
	if (_is_foliage_mode(brush_mode)) {
		_finish_foliage_stroke(_get_terrain());
		_hide_brush_ring();
		return;
	}
	if (CrimsonTerrain *terrain = _get_terrain()) {
		if (brush_mode == BrushMode::MOUNTAIN && !mountain_points.is_empty()) {
			terrain->apply_mountain_ridge(mountain_points, mountain_width->get_value(), mountain_rise->get_value());
		}
		if (brush_mode == BrushMode::PAINT) {
			terrain->end_editor_paint_stroke();
			const Dictionary after = terrain->get_paint_weights();
			if (paint_before_stroke != after) {
				EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
				undo_redo->create_action(TTR("Paint Terrain"), UndoRedo::MERGE_DISABLE, terrain);
				undo_redo->add_do_method(terrain, SNAME("set_paint_weights"), after);
				undo_redo->add_undo_method(terrain, SNAME("set_paint_weights"), paint_before_stroke);
				undo_redo->commit_action(false);
			}
		} else if (brush_mode == BrushMode::VISIBILITY) {
			_commit_height_visibility_stroke(terrain);
		} else if (brush_mode == BrushMode::REGION_MASK) {
			const Dictionary after = terrain->get_height_region_mask_state();
			if (region_mask_before_stroke != after) {
				EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
				undo_redo->create_action(TTR("Paint Terrain Region Selection"), UndoRedo::MERGE_DISABLE, terrain);
				undo_redo->add_do_method(terrain, SNAME("set_height_region_mask_state"), after);
				undo_redo->add_undo_method(terrain, SNAME("set_height_region_mask_state"), region_mask_before_stroke);
				undo_redo->commit_action(false);
			}
			region_mask_before_stroke = Dictionary();
		} else if (brush_mode == BrushMode::REGION_COPY_PASTE) {
			const Dictionary visibility = height_visibility_before_stroke.get(SNAME("vertices"), Dictionary());
			_commit_terrain_region(terrain, TTR("Brush Paste Terrain Region"), paint_before_stroke, &visibility);
			height_visibility_before_stroke = Dictionary();
		} else {
			String action = TTR("Sculpt Terrain");
			switch (brush_mode) {
				case BrushMode::FLATTEN: action = TTR("Flatten Terrain"); break;
				case BrushMode::SMOOTH: action = TTR("Smooth Terrain"); break;
				case BrushMode::EROSION: action = TTR("Erode Terrain"); break;
				case BrushMode::HYDRO_EROSION: action = TTR("Hydro Erode Terrain"); break;
				case BrushMode::NOISE: action = TTR("Add Terrain Noise"); break;
				case BrushMode::ERASE: action = TTR("Erase Landscape Heights"); break;
				case BrushMode::MOUNTAIN: action = TTR("Draw Terrain Ridge"); break;
				default: break;
			}
			if (!landscape_height_stroke_pending) {
				_commit_height_stroke(terrain, action);
			}
		}
	}
	paint_before_stroke = Dictionary();
	landscape_height_stroke_pending = false;
	mountain_points.clear();
	_hide_brush_ring();
}

void CrimsonTerrainEditorPlugin::forward_3d_force_draw_over_viewport(Control *p_overlay) {
	if (_draw_new_landscape_preview(p_overlay)) {
		return;
	}
	if (river_editor && editing && tabs->get_current_tab() == TAB_RIVERS) {
		river_editor->draw_viewport(p_overlay);
	} else if (editing && tabs->get_current_tab() == TAB_SETTINGS) {
		_draw_component_tools(p_overlay);
	} else if (editing && tabs->get_current_tab() == TAB_SCULPT && sculpt_mode == BrushMode::RAMP) {
		_draw_ramp_gizmo(p_overlay);
	} else if (editing && tabs->get_current_tab() == TAB_SCULPT && _is_sculpt_region_tool(sculpt_mode)) {
		_draw_sculpt_region_gizmo(p_overlay);
	}
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	// The embedded Water Effects tool owns viewport input until placement ends.
	if (river_editor && river_editor->is_visible_in_tree() && bool(river_editor->get_meta(SNAME("standalone_water_placement"), false))) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!editing) {
		const EditorPlugin::AfterGUIInput preview = _forward_new_landscape_preview(p_camera, p_event);
		if (preview != AFTER_GUI_INPUT_PASS) {
			return preview;
		}
		if (next_foliage_mesh_refresh_time != 0) {
			foliage_mesh_query.clear();
			next_foliage_mesh_refresh_time = 0;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	CrimsonTerrain *terrain = _get_terrain();
	Node *root = get_editor_interface()->get_edited_scene_root();
	if (!terrain || !terrain->has_terrain() || !root || root->get_instance_id() != locked_scene_id || (root != terrain && !root->is_ancestor_of(terrain))) {
		_set_editing(false);
		return AFTER_GUI_INPUT_PASS;
	}
	if (CrimsonLandscapeSplineEditorPlugin::is_editing(terrain)) {
		_set_editing(false);
		return AFTER_GUI_INPUT_PASS;
	}

	const Ref<InputEventKey> key = p_event;
	const int tab = tabs->get_current_tab();
	if ((tab == TAB_SCULPT || tab == TAB_PAINT) && key.is_valid() && key->is_pressed() && !key->is_echo() &&
			(key->get_keycode() == Key::COMMA || key->get_keycode() == Key::PERIOD)) {
		if (stroke_active || landscape_brush_dragging || ramp_drag_camera.is_valid() || sculpt_region_drag_camera.is_valid()) {
			return AFTER_GUI_INPUT_STOP;
		}
		const int direction = key->get_keycode() == Key::PERIOD ? 1 : -1;
		if (tab == TAB_SCULPT) {
			// Landscape's viewport shortcuts follow mode order, independent of the palette layout.
			static constexpr BrushMode tool_order[] = {
				BrushMode::RAISE, BrushMode::ERASE, BrushMode::SMOOTH, BrushMode::FLATTEN,
				BrushMode::RAMP, BrushMode::NOISE, BrushMode::EROSION, BrushMode::HYDRO_EROSION,
				BrushMode::VISIBILITY, BrushMode::REGION_MASK, BrushMode::REGION_COPY_PASTE, BrushMode::REGION_MIRROR,
			};
			constexpr int tool_count = sizeof(tool_order) / sizeof(tool_order[0]);
			const BrushMode current_tool = sculpt_mode == BrushMode::LOWER ? BrushMode::RAISE : sculpt_mode;
			int index = -1;
			for (int i = 0; i < tool_count; i++) {
				if (tool_order[i] == current_tool) {
					index = i;
					break;
				}
			}
			_sculpt_tool_changed(int(tool_order[CLAMP(index + direction, 0, tool_count - 1)]));
		} else {
			// The brush selector in Paint already follows Landscape's tool order.
			paint_operation->select(CLAMP(paint_operation->get_selected() + direction, 0, paint_operation->get_item_count() - 1));
			_refresh_paint_operation_controls();
		}
		update_overlays();
		return AFTER_GUI_INPUT_STOP;
	}
	if (key.is_valid() && key->is_pressed() && !key->is_echo() && key->is_command_or_control_pressed() &&
			!key->is_shift_pressed() && !key->is_alt_pressed() && (key->get_keycode() == Key::C || key->get_keycode() == Key::V) &&
			(tab == TAB_SCULPT || tab == TAB_PAINT || tab == TAB_SETTINGS)) {
		const Control *focus = EditorNode::get_singleton()->get_viewport()->gui_get_focus_owner();
		if (focus && focus->is_text_field()) {
			return AFTER_GUI_INPUT_PASS;
		}
		_finish_stroke();
		if (key->get_keycode() == Key::C) {
			_copy_sculpt_region(true);
		} else {
			_ensure_region_gizmo(terrain);
			_paste_sculpt_region(terrain);
		}
		if (tab != TAB_SCULPT) {
			_open_tab(TAB_SCULPT);
		}
		_sculpt_tool_changed(int(BrushMode::REGION_COPY_PASTE));
		update_overlays();
		return AFTER_GUI_INPUT_STOP;
	}
	if (tab == TAB_RIVERS) {
		return river_editor->forward_3d_gui_input(p_camera, p_event);
	}
	if (tab == TAB_SETTINGS) {
		return _forward_component_tools(terrain, p_camera, p_event);
	}
	if (tab == TAB_CAVES) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (tab == TAB_SCULPT && sculpt_mode == BrushMode::RAMP) {
		return _forward_ramp_input(terrain, p_camera, p_event);
	}
	if (tab == TAB_SCULPT && sculpt_mode == BrushMode::REGION_MIRROR) {
		return _forward_mirror_input(terrain, p_camera, p_event);
	}
	if (tab == TAB_SCULPT && _is_sculpt_region_tool(sculpt_mode)) {
		const AfterGUIInput handled = _forward_region_gizmo_input(terrain, p_camera, p_event);
		if (handled != AFTER_GUI_INPUT_PASS || sculpt_mode != BrushMode::REGION_COPY_PASTE || sculpt_height_clipboard.is_empty()) {
			return handled;
		}
	}
	const bool foliage_selection_tool = _is_foliage_tab() && _is_foliage_selection_mode(BrushMode(foliage_tool->get_selected_id()));
	if (foliage_selection_tool && key.is_valid() && key->is_pressed() && !key->is_echo() && key->get_keycode() == Key::KEY_DELETE) {
		_delete_selected_foliage();
		return AFTER_GUI_INPUT_STOP;
	}
	if (key.is_valid() && key->is_pressed() && !key->is_echo() && key->get_keycode() == Key::ESCAPE) {
		if (tab == TAB_SCULPT && sculpt_mode == BrushMode::FLATTEN && flatten_pick_target->is_pressed()) {
			_complete_flatten_target_pick(false);
			return AFTER_GUI_INPUT_STOP;
		}
		mountain_points.clear();
		_set_editing(false);
		return AFTER_GUI_INPUT_STOP;
	}
	if (tab == TAB_SCULPT && sculpt_mode == BrushMode::FLATTEN && flatten_pick_target->is_pressed()) {
		const Ref<InputEventMouseButton> button = p_event;
		const Ref<InputEventMouseMotion> motion = p_event;
		const bool confirm = button.is_valid() && button->get_button_index() == MouseButton::LEFT && button->is_pressed();
		// Confirm the last elevation the viewport showed. A direct click can
		// still pick when a viewport automation sends no prior mouse motion.
		if (motion.is_valid() || (confirm && !flatten_preview_has_pick)) {
			const Vector2 pixel = confirm ? button->get_position() : motion->get_position();
			const Vector3 origin = p_camera->project_ray_origin(pixel);
			const Vector3 direction = p_camera->project_ray_normal(pixel);
			Vector3 hit;
			if (terrain->raycast_height_editor(origin, direction, hit, false)) {
				_update_flatten_target_preview(terrain, hit, BrushMode::FLATTEN);
			}
		}
		if (confirm) {
			_complete_flatten_target_pick(true);
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	if (key.is_valid() && key->is_pressed() && key->is_command_or_control_pressed() && (key->get_keycode() == Key::Z || key->get_keycode() == Key::Y)) {
		if (stroke_active) {
			_finish_stroke();
		}
		if (foliage_selection_tool) {
			_clear_foliage_selection();
		}
	}

	if (landscape_stroke_camera_id.is_valid() && key.is_valid() &&
			(key->get_keycode() == Key::SHIFT || key->get_physical_keycode() == Key::SHIFT)) {
		landscape_stroke_shift = key->is_pressed();
	}
	const BrushMode paint_tool = tab == TAB_PAINT ? _paint_viewport_tool() : BrushMode::PAINT;
	if (tab == TAB_PAINT && paint_tool == BrushMode::PAINT && key.is_valid()) {
		const Key action = key->get_keycode();
		if (action == Key::CTRL && landscape_stroke_camera_id.is_valid()) {
			paint_stroke_control = key->is_pressed();
		}
		if (action == Key::EQUAL || action == Key::MINUS) {
			paint_allow_list_modifier = key->is_pressed() ? (action == Key::EQUAL ? 1 : -1) : 0;
			if (paint_restriction->get_selected_id() == 3) {
				return AFTER_GUI_INPUT_STOP;
			}
		}
	}

	const bool region_gizmo_brush = tab == TAB_SCULPT && sculpt_mode == BrushMode::REGION_COPY_PASTE &&
			sculpt_brush_profile.shape->get_selected_id() == REGION_GIZMO_BRUSH;
	const bool paint_values = _uses_landscape_paint_values(tab == TAB_PAINT ? paint_tool : sculpt_mode);
	const bool landscape_brush = tab == TAB_PAINT ||
			(tab == TAB_SCULPT && sculpt_mode != BrushMode::MOUNTAIN && sculpt_mode != BrushMode::RAMP &&
					(!_is_sculpt_region_tool(sculpt_mode) || (sculpt_mode == BrushMode::REGION_COPY_PASTE && !region_gizmo_brush)));
	if (landscape_brush && key.is_valid() && key->is_pressed() && !key->is_alt_pressed() && !key->is_meta_pressed() &&
			(key->get_keycode() == Key::BRACKETLEFT || key->get_keycode() == Key::BRACKETRIGHT)) {
		const bool paint_brush = tab == TAB_PAINT;
		const BrushProfileWidgets &profile = paint_brush ? paint_brush_profile : sculpt_brush_profile;
		const bool increase = key->get_keycode() == Key::BRACKETRIGHT;
		if (key->is_ctrl_pressed() && key->is_shift_pressed()) {
			change_landscape_brush_setting(paint_values ? paint_falloff : sculpt_falloff, increase, 0.05, 0.0, 1.0);
		} else if (key->is_ctrl_pressed()) {
			if (paint_brush && paint_tool == BrushMode::VISIBILITY) {
				return AFTER_GUI_INPUT_PASS;
			}
			SpinBox *tool_strength = paint_values ? paint_strength : strength;
			change_landscape_brush_setting(tool_strength, increase, 0.05, 0.01, tool_strength->get_max());
		} else if (!key->is_shift_pressed()) {
			if (profile.shape->get_selected_id() == CrimsonTerrain::SCULPT_BRUSH_COMPONENT) {
				profile.component_size->set_value(CLAMP(int(profile.component_size->get_value()) + (increase ? 1 : -1), 1, 64));
			} else {
				change_landscape_brush_size(paint_values ? paint_radius : radius, increase);
			}
		} else {
			return AFTER_GUI_INPUT_PASS;
		}
		if (const MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id); ring && ring->is_visible()) {
			const Vector3 hit = ring_follows_terrain ? ring_foliage_center : ring->get_global_position() - Vector3(0, 0.15, 0);
			_show_brush_ring(terrain, hit, paint_brush ? paint_tool : sculpt_mode, nullptr);
		}
		return AFTER_GUI_INPUT_STOP;
	}

	const Ref<InputEventMouse> mouse = p_event;
	if (mouse.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const MouseButton button_index = button.is_valid() ? button->get_button_index() : MouseButton::NONE;
	const bool left_button = button_index == MouseButton::LEFT;
	const real_t pen_pressure = mouse->get_pen_pressure();
	const bool pen_event = pen_pressure >= 0.0;
	if (landscape_stroke_camera_id.is_valid() && pen_event != landscape_stroke_pen) {
		// The device that began this stroke owns its motion, modifiers and release.
		return landscape_stroke_camera_id == p_camera->get_instance_id() ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}
	if (left_button && !button->is_pressed() && stroke_active) {
		const bool keep_preview = landscape_stroke_camera_id == p_camera->get_instance_id() && landscape_stroke_contact;
		const Vector3 last_hit = landscape_stroke_hit;
		const BrushMode applied_tool = brush_mode;
		_finish_stroke();
		if (keep_preview) {
			const Vector3 local_hit = terrain->to_local(last_hit);
			Vector3 surface;
			Vector3 normal;
			if (terrain->sample_foliage_surface(Vector2(local_hit.x, local_hit.z), surface, normal)) {
				_show_brush_ring(terrain, terrain->to_global(surface), applied_tool, nullptr);
			}
		}
		return AFTER_GUI_INPUT_STOP;
	}

	// The active Landscape viewport retains its stroke while the initiating pointer is held.
	const bool captured_landscape_input = landscape_stroke_camera_id == p_camera->get_instance_id() &&
			(mouse->get_button_mask().has_flag(MouseButtonMask::LEFT) || (landscape_stroke_pen && pen_event));
	const bool brush_drag_chord = landscape_brush && mouse->is_ctrl_pressed() && mouse->is_alt_pressed() && !mouse->is_shift_pressed() && !mouse->is_meta_pressed();
	if (button_index == MouseButton::RIGHT && (brush_drag_chord || landscape_brush_dragging)) {
		if (button->is_pressed() && brush_drag_chord) {
			if (!captured_landscape_input) {
				_finish_stroke();
			}
			landscape_brush_dragging = true;
		} else {
			landscape_brush_dragging = false;
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (motion.is_valid() && landscape_brush_dragging) {
		if (brush_drag_chord && motion->get_button_mask().has_flag(MouseButtonMask::RIGHT)) {
			const Vector2 relative = motion->get_relative();
			const bool paint_brush = tab == TAB_PAINT;
			const BrushProfileWidgets &profile = paint_brush ? paint_brush_profile : sculpt_brush_profile;
			if (!relative.is_zero_approx()) {
				if (Math::abs(relative.x) >= Math::abs(relative.y)) {
					if (profile.shape->get_selected_id() == CrimsonTerrain::SCULPT_BRUSH_COMPONENT) {
						profile.component_size->set_value(CLAMP(int(profile.component_size->get_value()) + (relative.x > 0.0 ? 1 : -1), 1, 64));
					} else {
						change_landscape_brush_size(paint_values ? paint_radius : radius, relative.x > 0.0);
					}
				} else {
					change_landscape_brush_setting(paint_values ? paint_falloff : sculpt_falloff, relative.y < 0.0, 0.05, 0.0, 1.0);
				}
				if (const MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id); ring && ring->is_visible()) {
					const Vector3 hit = ring_follows_terrain ? ring_foliage_center : ring->get_global_position() - Vector3(0, 0.15, 0);
					_show_brush_ring(terrain, hit, paint_brush ? paint_tool : sculpt_mode, nullptr);
				}
			}
			return AFTER_GUI_INPUT_STOP;
		}
		landscape_brush_dragging = false;
	}

	const bool wheel_up = button_index == MouseButton::WHEEL_UP;
	const bool wheel_down = button_index == MouseButton::WHEEL_DOWN;
	const bool paint_tab = tab == TAB_PAINT;
	const bool sculpt_brush = tab == TAB_SCULPT && landscape_brush;
	const bool wheel_control = mouse->is_command_or_control_pressed();
	const bool resize_brush = (paint_tab || sculpt_brush) && mouse->is_shift_pressed() && !wheel_control;
	const bool adjust_strength = sculpt_brush && wheel_control && sculpt_mode != BrushMode::VISIBILITY;
	if ((wheel_up || wheel_down) && (resize_brush || adjust_strength) && !mouse->is_alt_pressed() && !mouse->is_meta_pressed() &&
			(!landscape_stroke_camera_id.is_valid() || captured_landscape_input) &&
			!mouse->get_button_mask().has_flag(MouseButtonMask::MIDDLE) && !mouse->get_button_mask().has_flag(MouseButtonMask::RIGHT)) {
		// Adjust settings without interrupting a live stroke or zooming the viewport.
		if (button->is_pressed()) {
			const double steps = MAX(1.0, Math::round(double(button->get_factor())));
			const BrushProfileWidgets &profile = paint_tab ? paint_brush_profile : sculpt_brush_profile;
			if (adjust_strength) {
				SpinBox *tool_strength = paint_values ? paint_strength : strength;
				tool_strength->set_value(tool_strength->get_value() + (wheel_up ? steps : -steps) * BRUSH_WHEEL_STEP);
			} else if (profile.shape->get_selected_id() == CrimsonTerrain::SCULPT_BRUSH_COMPONENT) {
				SpinBox *component_size = profile.component_size;
				component_size->set_value(component_size->get_value() + (wheel_up ? steps : -steps));
				_sync_landscape_brush_settings(terrain, paint_tab);
			} else {
				SpinBox *size = paint_values ? paint_radius : radius;
				change_landscape_brush_setting(size, wheel_up, 1.0, size->get_min(), size->get_max(), steps);
			}
			if (const MeshInstance3D *ring = ObjectDB::get_instance<MeshInstance3D>(brush_ring_id); ring && ring->is_visible()) {
				const Vector3 hit = ring_follows_terrain ? ring_foliage_center : ring->get_global_position() - Vector3(0, 0.15, 0);
				_show_brush_ring(terrain, hit, paint_tab ? paint_tool : sculpt_mode, nullptr);
			}
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (captured_landscape_input && (wheel_up || wheel_down || button_index == MouseButton::RIGHT || button_index == MouseButton::MIDDLE)) {
		return AFTER_GUI_INPUT_STOP;
	}
	const bool navigating = mouse->is_alt_pressed() || (motion.is_valid() &&
			(motion->get_button_mask().has_flag(MouseButtonMask::MIDDLE) || motion->get_button_mask().has_flag(MouseButtonMask::RIGHT)));
	const bool starting_pen = landscape_brush && left_button && button->is_pressed() && pen_pressure > 0.0;
	if (navigating && !captured_landscape_input && !starting_pen) {
		landscape_stroke_contact = false;
		foliage_cursor_valid = false;
		paint_hover_terrain = ObjectID();
		paint_hover_sampled = false;
		if (!landscape_stroke_camera_id.is_valid() && !foliage_stroke_camera_id.is_valid()) {
			set_process(false);
		}
		_hide_brush_ring();
		return AFTER_GUI_INPUT_PASS;
	}
	if (motion.is_valid() && stroke_active && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT) &&
			!(landscape_stroke_pen && pen_event)) {
		_finish_stroke();
	}

	if (landscape_stroke_camera_id.is_valid() && landscape_stroke_camera_id != p_camera->get_instance_id()) {
		return AFTER_GUI_INPUT_PASS;
	}

	const bool painting = _is_painting();
	const bool foliage = _is_foliage_tab();
	const bool shift = mouse->is_shift_pressed();
	bool pressure_changed = false;
	if (landscape_stroke_camera_id.is_valid()) {
		if (motion.is_valid() && pen_event) {
			pressure_changed = landscape_stroke_pressure != pen_pressure;
			landscape_stroke_pressure = pen_pressure;
		}
#ifndef WINDOWS_ENABLED
		else if (motion.is_valid() && !landscape_stroke_pen) {
			// Other windowing backends can still provide motion-only pressure.
			landscape_stroke_pressure = motion->get_pressure() > 0.0 ? motion->get_pressure() : 1.0;
		}
#endif
		landscape_stroke_shift = shift;
	}
	const bool control = mouse->is_command_or_control_pressed();
	if (painting) {
		paint_stroke_control = control;
	}
	BrushMode mode;
	if (foliage) {
		mode = BrushMode(foliage_tool->get_selected_id());
		if (stroke_active && _is_foliage_mode(brush_mode)) {
			mode = brush_mode;
		} else if (shift && mode == BrushMode::FOLIAGE_PAINT) {
			mode = BrushMode::FOLIAGE_ERASE;
		}
	} else if (painting) {
		mode = paint_tool;
	} else if (stroke_active) {
		mode = brush_mode;
	} else {
		mode = sculpt_mode;
	}
	const bool mountain = mode == BrushMode::MOUNTAIN;
	const bool visibility = mode == BrushMode::VISIBILITY;
	const bool foliage_single = mode == BrushMode::FOLIAGE_SINGLE;
	const bool foliage_select = mode == BrushMode::FOLIAGE_SELECT;
	SpinBox *active_size;
	SpinBox *active_strength;
	if (foliage) {
		active_size = foliage_single || foliage_select ? nullptr : foliage_radius;
		active_strength = nullptr;
		if (mode == BrushMode::FOLIAGE_ERASE) {
			active_strength = foliage_erase_strength;
		} else if (mode == BrushMode::FOLIAGE_PAINT) {
			active_strength = foliage_strength;
		}
	} else if (_uses_landscape_paint_values(mode)) {
		active_size = paint_radius;
		active_strength = paint_strength;
	} else if (mountain) {
		active_size = mountain_width;
		active_strength = mountain ? mountain_rise : nullptr;
	} else {
		active_size = radius;
		active_strength = (visibility || region_gizmo_brush) ? nullptr : strength;
	}
	SpinBox *wheel_setting = (foliage || mountain) ? (control ? active_strength : (shift ? active_size : nullptr)) : nullptr;
	const bool adjust_brush = (wheel_up || wheel_down) && wheel_setting;
	if (adjust_brush && button->is_pressed()) {
		const double steps = MAX(1.0, Math::round(double(button->get_factor())));
		wheel_setting->set_value(wheel_setting->get_value() + (wheel_up ? steps : -steps) * BRUSH_WHEEL_STEP);
	}
	const bool start_stroke = left_button && button->is_pressed() && (landscape_brush || region_gizmo_brush || !control || foliage_selection_tool);
	if (start_stroke && (mode == BrushMode::PAINT || mode == BrushMode::VISIBILITY) && !terrain->can_edit_paint_targets()) {
		return AFTER_GUI_INPUT_STOP;
	}
	if (!start_stroke && motion.is_null() && !adjust_brush) {
		return left_button ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	const real_t size_to_radius = active_size == radius || active_size == paint_radius ? LANDSCAPE_UNIT_METRES : (mountain ? 0.5 : 1.0);
	const real_t brush_radius = active_size ? active_size->get_value() * size_to_radius : (foliage_select ? FOLIAGE_SELECT_RADIUS : FOLIAGE_SINGLE_PREVIEW_RADIUS);
	const real_t brush_strength = active_strength ? active_strength->get_value() : 100.0;
	const bool flatten_interval = mode == BrushMode::FLATTEN && flatten_direction->get_selected_id() == 4;
	const bool hydro_detail_pass = mode == BrushMode::HYDRO_EROSION && hydro_detail_smoothing->is_pressed();
	const bool allows_zero_strength = (tab == TAB_SCULPT && landscape_brush) || mode == BrushMode::PAINT || hydro_detail_pass;
	if (brush_radius <= 0.0 || brush_strength < 0.0 || (!allows_zero_strength && brush_strength == 0.0) || !Math::is_finite(brush_radius) || !Math::is_finite(brush_strength)) {
		_finish_stroke();
		_hide_brush_ring();
		return adjust_brush || left_button ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	const Vector2 pixel = mouse->get_position();
	const Vector3 origin = p_camera->project_ray_origin(pixel);
	const Vector3 direction = p_camera->project_ray_normal(pixel);
	Vector3 hit;
	const int receiver_filter = foliage ? foliage_receiver_filter->get_selected_id() : 1;
	const bool sculpting = !foliage && mode != BrushMode::PAINT;
	const bool standard_landscape_trace = !foliage && !mountain && !region_gizmo_brush;
	const bool terrain_hit = receiver_filter != 2 && (standard_landscape_trace ? terrain->raycast_landscape_editor_brush(origin, direction, brush_radius, hit, true) :
			(sculpting ? terrain->raycast_height_editor(origin, direction, hit, visibility) : terrain->raycast_editor(origin, direction, hit)));
	CrimsonFoliageMeshQuery::Hit mesh_hit;
	const CrimsonFoliageMeshQuery::Hit *mesh = nullptr;
	if (receiver_filter != 1) {
		const uint64_t now = OS::get_singleton()->get_ticks_msec();
		if (start_stroke || (!stroke_active && now >= next_foliage_mesh_refresh_time)) {
			foliage_mesh_query.refresh(root);
			next_foliage_mesh_refresh_time = now + 125;
		}
		const real_t max_distance = terrain_hit ? origin.distance_to(hit) : p_camera->get_far();
		if (foliage_mesh_query.raycast(origin, direction, max_distance, mesh_hit)) {
			mesh = &mesh_hit;
			hit = mesh_hit.position;
		}
	}
	if (!mesh && !terrain_hit) {
		if (landscape_stroke_contact && landscape_stroke_camera_id == p_camera->get_instance_id()) {
			// A trace miss leaves the active brush at its last valid hit. The
			// current stroke's idle timer and normal release path still apply.
			return AFTER_GUI_INPUT_STOP;
		}
		has_last_stamp = false;
		landscape_stroke_contact = false;
		foliage_cursor_valid = false;
		paint_hover_terrain = ObjectID();
		paint_hover_sampled = false;
		if (!landscape_stroke_camera_id.is_valid() && !foliage_stroke_camera_id.is_valid()) {
			set_process(false);
		}
		_hide_brush_ring();
		return adjust_brush || left_button || stroke_active ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	if (!stroke_active && !foliage && !mountain) {
		_sync_landscape_brush_settings(terrain, painting);
	}
	const bool blocked = start_stroke && !foliage && !mountain && !region_gizmo_brush &&
			terrain->is_landscape_editor_brush_blocked(Span<Vector3>(&hit, 1), brush_radius);
	const bool erosion_post_effect = mode == BrushMode::EROSION || hydro_detail_pass;
	const bool zero_sculpt_strength = tab == TAB_SCULPT && landscape_brush && brush_strength == 0.0 && !flatten_interval && !hydro_detail_pass;
	const bool delay_height_stroke = start_stroke && ((pen_event && pen_pressure == 0.0 && !erosion_post_effect) || zero_sculpt_strength || blocked) &&
			sculpting && !mountain && !visibility && mode != BrushMode::REGION_MASK;
	if (start_stroke && sculpting && !delay_height_stroke) {
		terrain->prepare_height_edit();
	}
	if (start_stroke && !blocked && !delay_height_stroke && !mesh && terrain->ensure_editor_brush_detail(hit, brush_radius)) {
		Vector3 detailed_hit;
		const bool detail_hit = sculpting ? terrain->raycast_height_editor(origin, direction, detailed_hit, visibility) : terrain->raycast_editor(origin, direction, detailed_hit);
		if (detail_hit && hit.distance_squared_to(detailed_hit) <= brush_radius * brush_radius) {
			hit = detailed_hit;
		}
	}
	if ((start_stroke || motion.is_valid()) && !foliage && !mountain) {
		if (!start_stroke && !adjust_brush) {
			terrain->move_landscape_editor_brush(hit, OS::get_singleton()->get_ticks_usec());
		}
	}
	if ((mode == BrushMode::PAINT || mode == BrushMode::VISIBILITY) && !adjust_brush) {
		if (paint_hover_terrain != terrain->get_instance_id()) {
			paint_hover_sampled = false;
		}
		paint_hover_terrain = terrain->get_instance_id();
		paint_hover_hit = hit;
		set_process(true);
	}
	_show_brush_ring(terrain, hit, mode, mesh);
	if (adjust_brush) {
		if (stroke_active && brush_mode == BrushMode::MOUNTAIN) {
			_show_mountain_preview(terrain);
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (start_stroke) {
		_finish_stroke();
		if (foliage_selection_tool) {
			subtract_foliage_selection = control;
			if (!shift && !control) {
				_clear_foliage_selection();
			}
		}
		if (foliage && !_begin_foliage_stroke(terrain, p_camera, mode)) {
			return AFTER_GUI_INPUT_STOP;
		}
		stroke_active = true;
		brush_mode = mode;
		if (!foliage && !mountain) {
			_sync_landscape_brush_settings(terrain, painting);
		}
		if (mode == BrushMode::PAINT) {
			terrain->begin_editor_paint_stroke();
			paint_before_stroke = terrain->get_paint_weights();
			paint_stroke_allow_list = paint_allow_list_modifier;
			paint_flatten_anchor_pending = paint_operation->get_selected_id() == 2;
		} else if (!foliage) {
			if (visibility) {
				height_visibility_before_stroke[SNAME("legacy")] = terrain->get_height_visibility();
				height_visibility_before_stroke[SNAME("vertices")] = terrain->get_visibility_edit_layer_state();
			} else if (mode == BrushMode::REGION_MASK) {
				region_mask_before_stroke = terrain->get_height_region_mask_state();
			} else {
				landscape_height_stroke_pending = delay_height_stroke;
				if (!delay_height_stroke) {
					terrain->begin_landscape_height_stroke(sculpt_combined_layers->is_pressed());
				}
				if (mode == BrushMode::REGION_COPY_PASTE) {
					paint_before_stroke = terrain->get_paint_weights();
					height_visibility_before_stroke[SNAME("vertices")] = terrain->get_visibility_edit_layer_state();
				}
			}
			if (mode == BrushMode::FLATTEN) {
				flatten_anchor_valid = false;
			}
		}
		if (!foliage && !mountain) {
			landscape_stroke_camera_id = p_camera->get_instance_id();
			Control *focus = get_viewport()->gui_get_focus_owner();
			Node3DEditorViewport *editor_view = focus ? Object::cast_to<Node3DEditorViewport>(focus->get_parent()) : nullptr;
			if (editor_view && editor_view->get_surface() == focus && editor_view->get_camera_3d() == p_camera) {
				landscape_stroke_focus_surface_id = focus->get_instance_id();
			}
			landscape_stroke_pen = pen_event;
			landscape_stroke_pressure = pen_event ? pen_pressure : 1.0;
			landscape_stroke_hit = hit;
			landscape_stroke_pixel = pixel;
			landscape_stroke_contact = true;
			landscape_stroke_stationary = (mode == BrushMode::PAINT ? paint_apply_without_moving : sculpt_apply_without_moving)->is_pressed();
			landscape_stroke_shift = shift;
			landscape_pending_shift = shift;
			landscape_stroke_idle = 0.0;
			landscape_stroke_points.push_back(hit);
			set_process(true);
			_apply_landscape_brush_tick(terrain, get_process_delta_time(), false, true);
			return AFTER_GUI_INPUT_STOP;
		}
	}
	if (!stroke_active) {
		return AFTER_GUI_INPUT_PASS;
	}
	const auto apply_foliage = [this, terrain](const Vector3 &p_point, const CrimsonFoliageMeshQuery::Hit *p_surface) {
		if (_is_foliage_selection_mode(brush_mode)) {
			_select_foliage_in_brush(terrain, p_point, p_surface);
		} else {
			_apply_foliage_stamp(terrain, p_point, p_surface);
		}
	};
	if (foliage) {
		if (p_camera->get_instance_id() != foliage_stroke_camera_id) {
			foliage_cursor_valid = false;
			return AFTER_GUI_INPUT_STOP;
		}
		foliage_cursor_valid = true;
		foliage_cursor_hit = hit;
		foliage_cursor_mesh_hit = mesh ? *mesh : CrimsonFoliageMeshQuery::Hit();
		if (_is_foliage_click_mode(brush_mode)) {
			apply_foliage(hit, mesh);
			_finish_stroke();
			return AFTER_GUI_INPUT_STOP;
		}
	} else if (landscape_stroke_camera_id.is_valid()) {
		if (motion.is_valid() && (!landscape_stroke_contact || pressure_changed || landscape_stroke_pixel != pixel || !motion->get_relative().is_zero_approx())) {
			if (brush_mode == BrushMode::PAINT && landscape_stroke_contact && landscape_stroke_points.is_empty() &&
					paint_brush_profile.shape->get_selected_id() == CrimsonTerrain::SCULPT_BRUSH_CIRCLE &&
					landscape_stroke_hit != hit) {
				const Vector3 contacts[] = { landscape_stroke_hit, hit };
				// A rejected sweep must not block the next valid dab in the same gesture.
				if (!terrain->is_landscape_editor_brush_blocked(Span<Vector3>(contacts, 2), brush_radius)) {
					landscape_stroke_points.push_back(landscape_stroke_hit);
				}
			}
			landscape_stroke_contact = true;
			landscape_stroke_hit = hit;
			landscape_stroke_pixel = pixel;
			landscape_stroke_idle = 0.0;
			if (landscape_stroke_points.is_empty() || landscape_stroke_points[landscape_stroke_points.size() - 1] != hit) {
				landscape_stroke_points.push_back(hit);
				landscape_pending_shift = shift;
			}
		}
		return AFTER_GUI_INPUT_STOP;
	}
	const int segments = terrain->get_height_segments_per_cell();
	const real_t sample_spacing = real_t(terrain->get_cell_size()) / segments;
	if (brush_mode == BrushMode::MOUNTAIN) {
		const real_t spacing = MAX(sample_spacing, mountain_width->get_value() * 0.025);
		if (mountain_points.is_empty() || mountain_points[mountain_points.size() - 1].distance_squared_to(hit) >= spacing * spacing) {
			mountain_points.push_back(hit);
		}
		_show_mountain_preview(terrain);
		return AFTER_GUI_INPUT_STOP;
	}
	const ObjectID receiver = mesh ? mesh->receiver : ObjectID();
	if (!has_last_stamp || receiver != foliage_last_stamp_mesh_hit.receiver) {
		apply_foliage(hit, mesh);
		last_stamp = hit;
		foliage_last_stamp_mesh_hit = mesh ? *mesh : CrimsonFoliageMeshQuery::Hit();
		has_last_stamp = true;
		return AFTER_GUI_INPUT_STOP;
	}

	const Vector2 travel(hit.x - last_stamp.x, hit.z - last_stamp.z);
	const real_t spacing = brush_radius * 0.25;
	const real_t distance = mesh ? last_stamp.distance_to(hit) : travel.length();
	if (distance >= spacing) {
		const int stamps = int(MIN(distance / spacing, real_t(MAX_STROKE_STAMPS)));
		for (int i = 1; i <= stamps; i++) {
			const real_t t = real_t(i) / stamps;
			const Vector3 point = last_stamp.lerp(hit, t);
			if (!mesh || i == stamps) {
				apply_foliage(point, mesh);
				continue;
			}
			const Vector3 normal = foliage_last_stamp_mesh_hit.normal.lerp(mesh->normal, t).normalized();
			const real_t depth = MAX(real_t(0.12), brush_radius * 0.4);
			CrimsonFoliageMeshQuery::Hit projected;
			if (!normal.is_zero_approx() && foliage_mesh_query.raycast(point + normal * depth, -normal, depth * 2.0, projected, receiver)) {
				apply_foliage(projected.position, &projected);
			}
		}
		last_stamp = hit;
		foliage_last_stamp_mesh_hit = mesh ? *mesh : CrimsonFoliageMeshQuery::Hit();
	}
	return AFTER_GUI_INPUT_STOP;
}

#endif // TOOLS_ENABLED
