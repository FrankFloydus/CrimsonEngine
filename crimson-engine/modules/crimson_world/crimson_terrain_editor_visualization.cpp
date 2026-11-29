#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

#include "core/object/callable_mp.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/resources/material.h"

void CrimsonTerrainEditorPlugin::_build_landscape_visualization_controls() {
	using Mode = CrimsonTerrain::LandscapeVisualizationMode;
	const auto add_picker = [](VBoxContainer *p_parent, const String &p_label, const StringName &p_name) {
		HBoxContainer *row = memnew(HBoxContainer);
		p_parent->add_child(row);
		Label *label = memnew(Label(p_label));
		label->set_custom_minimum_size(Size2(88.0 * EDSCALE, 0));
		row->add_child(label);
		OptionButton *picker = memnew(OptionButton);
		picker->set_name(p_name);
		picker->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		picker->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
		picker->set_accessibility_name(p_label);
		row->add_child(picker);
		return picker;
	};

	landscape_visualization_picker = add_picker(terrain_controls, TTRC("Viewport Display"), SNAME("TerrainVisualizationMode"));
	landscape_visualization_picker->set_tooltip_text(TTRC("Inspect component LOD, paint allocations, selected edit-layer coverage, or triangle edges in the viewport."));
	landscape_visualization_picker->add_item(TTRC("Surface"), int(Mode::SURFACE));
	landscape_visualization_picker->add_item(TTRC("Layer Density"), int(Mode::LAYER_DENSITY));
	landscape_visualization_picker->add_item(TTRC("Layer Debug"), int(Mode::LAYER_DEBUG));
	landscape_visualization_picker->add_item(TTRC("Wireframe on Top"), int(Mode::WIREFRAME));
	landscape_visualization_picker->add_item(TTRC("Layer Usage"), int(Mode::LAYER_USAGE));
	landscape_visualization_picker->add_item(TTRC("LOD"), int(Mode::LOD));
	landscape_visualization_picker->add_item(TTRC("Layer Contribution"), int(Mode::LAYER_CONTRIBUTION));
	landscape_visualization_picker->select(0);
	landscape_visualization_picker->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_change_landscape_visualization_mode));

	landscape_debug_controls = memnew(VBoxContainer);
	landscape_debug_controls->set_name(SNAME("TerrainVisualizationChannels"));
	terrain_controls->add_child(landscape_debug_controls);
	const String labels[] = { TTRC("Red"), TTRC("Green"), TTRC("Blue") };
	for (int channel = 0; channel < 3; ++channel) {
		OptionButton *picker = add_picker(landscape_debug_controls, labels[channel], vformat("TerrainVisualizationChannel%d", channel));
		picker->set_tooltip_text(TTRC("Show the selected paint target's weight in this color channel."));
		picker->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_change_landscape_debug_target).bind(channel));
		landscape_debug_channel_picker[channel] = picker;
	}
	landscape_debug_controls->hide();
}

void CrimsonTerrainEditorPlugin::_change_landscape_visualization_mode(int p_index) {
	using Mode = CrimsonTerrain::LandscapeVisualizationMode;
	ERR_FAIL_INDEX(p_index, landscape_visualization_picker->get_item_count());
	const Mode mode = Mode(landscape_visualization_picker->get_item_id(p_index));
	landscape_debug_controls->set_visible(mode == Mode::LAYER_DEBUG);
	if (CrimsonTerrain *terrain = _get_terrain()) {
		if (mode == Mode::LAYER_CONTRIBUTION) {
			_refresh_landscape_contribution_target();
		}
		terrain->set_landscape_visualization_mode(mode);
	}
}

void CrimsonTerrainEditorPlugin::_refresh_landscape_contribution_target() {
	if (!landscape_visualization_picker || landscape_visualization_picker->get_selected_id() != int(CrimsonTerrain::LandscapeVisualizationMode::LAYER_CONTRIBUTION)) {
		return;
	}
	if (CrimsonTerrain *terrain = _get_terrain()) {
		const bool painting = _is_painting();
		const BrushMode tool = painting ? _paint_viewport_tool() : sculpt_mode;
		terrain->set_landscape_contribution_target(painting ? selected_paint_target : StringName(), tool == BrushMode::VISIBILITY);
	}
}

void CrimsonTerrainEditorPlugin::_change_landscape_debug_target(int p_index, int p_channel) {
	if (CrimsonTerrain *terrain = _get_terrain()) {
		const OptionButton *picker = landscape_debug_channel_picker[p_channel];
		terrain->set_landscape_debug_layer(p_channel, picker->get_item_metadata(p_index));
		_refresh_landscape_debug_targets();
	}
}

void CrimsonTerrainEditorPlugin::_refresh_landscape_debug_targets() {
	const CrimsonTerrain *terrain = _get_terrain();
	const PackedStringArray targets = terrain ? terrain->get_visible_paint_target_keys() : PackedStringArray();
	for (int channel = 0; channel < 3; ++channel) {
		OptionButton *picker = landscape_debug_channel_picker[channel];
		if (!picker) {
			return;
		}
		picker->clear();
		picker->add_item(TTRC("Unassigned"));
		picker->set_item_metadata(0, StringName());
		int selected = 0;
		for (const String &target : targets) {
			const Ref<Material> material = terrain->get_paint_target_material(target);
			const String label = material.is_valid() && !material->get_name().is_empty() ? material->get_name() : target.capitalize();
			picker->add_item(label);
			const int item = picker->get_item_count() - 1;
			picker->set_item_metadata(item, StringName(target));
			if (terrain->get_landscape_debug_layer(channel) == StringName(target)) {
				selected = item;
			}
		}
		picker->select(selected);
	}
}

#endif
