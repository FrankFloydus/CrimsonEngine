#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

namespace {
// The JSON bridge reads numbers as doubles. Never truncate a fractional layer ID.
int64_t layer_integer(const Variant &p_input) {
	if (p_input.get_type() == Variant::INT) {
		return p_input;
	}
	if (p_input.get_type() == Variant::FLOAT) {
		const double value = p_input;
		if (Math::is_finite(value) && value >= 0.0 && value <= 9007199254740991.0 && Math::floor(value) == value) {
			return int64_t(value);
		}
	}
	return -1;
}
} // namespace

Dictionary Terrain::kit_layers_status() const {
	Array rows = get_height_edit_layers();
	for (const Variant &entry : rows) {
		Dictionary row = entry;
		const int64_t id = row[SNAME("id")];
		row[SNAME("paint_alpha")] = get_paint_edit_layer_alpha(id);
		row[SNAME("subtractive")] = paint_edit_layer_subtractive.get(id, PackedStringArray());
	}
	Dictionary status;
	status[SNAME("enabled")] = height_edit_layers.is_enabled();
	status[SNAME("active")] = get_active_height_edit_layer();
	status[SNAME("combined")] = get_height_edit_layers_combined();
	status[SNAME("layers")] = rows;
	return status;
}

Dictionary Terrain::capture_kit_layers() const {
	// Native serialization shares untouched packed blocks with the live stack.
	// Keep the unlayered source as well when enabling layers on an older world.
	Dictionary state = get_height_edit_layer_state();
	if (state.is_empty()) {
		state[SNAME("unlayered_heights")] = heights;
		state[SNAME("unlayered_paint")] = get_paint_weights();
		state[SNAME("unlayered_visibility")] = get_visibility_edit_layer_state();
	}
	return state;
}

void Terrain::restore_kit_layers(const Dictionary &p_state) {
	ERR_FAIL_COND(p_state.is_empty());
	if (p_state.has(SNAME("unlayered_heights"))) {
		ERR_FAIL_COND(!set_height_edit_layer_state(Dictionary()));
		set_heights(p_state[SNAME("unlayered_heights")]);
		set_paint_weights(p_state[SNAME("unlayered_paint")]);
		set_visibility_edit_layer_state(p_state[SNAME("unlayered_visibility")]);
		return;
	}
	ERR_FAIL_COND(!set_height_edit_layer_state(p_state));
}

String Terrain::edit_kit_layers(const Dictionary &p_request) {
	if (!sculpt_session || !_can_change_height_edit_layers() || editor_paint_stroke_active || foliage_stroke_active || sculpt_session->auxiliary_active) {
		return "Open a terrain session and finish the current stroke before editing layers.";
	}
	const String op = p_request.get(SNAME("op"), String());
	const Variant value = p_request.get(SNAME("value"), Variant());
	const int64_t id = layer_integer(p_request.get(SNAME("layer_id"), p_request.get(SNAME("id"), Variant())));
	if (op == "enable") {
		return enable_height_edit_layers() ? String() : String("Could not enable edit layers for this terrain.");
	}
	if (op == "create" || op == "rename") {
		const Variant name_field = p_request.get(SNAME("name"), String());
		if (name_field.get_type() != Variant::STRING) {
			return "Enter a layer name.";
		}
		const String name = String(name_field).strip_edges();
		if (name.length() > 128 || name.contains("\n") || name.contains("\r")) {
			return "Use a single line of up to 128 characters for the layer name.";
		}
		if (op == "create") {
			return add_height_edit_layer(name) > 0 ? String() : String("Could not create an edit layer.");
		}
		for (const Variant &item : get_height_edit_layers()) {
			const Dictionary row = item;
			if (int64_t(row[SNAME("id")]) == id && String(row[SNAME("name")]) == name) {
				return String();
			}
		}
		return rename_height_edit_layer(id, name) ? String() : String("Use a unique, nonempty name for an unlocked layer.");
	}
	if (!height_edit_layers.is_enabled()) {
		return "Enable edit layers before changing the stack.";
	}
	if (op == "combined") {
		if (value.get_type() != Variant::BOOL) {
			return "Choose whether to use the combined height of the layers.";
		}
		set_height_edit_layers_combined(value);
		return String();
	}

	const Array layers = get_height_edit_layers();
	if (op == "collapse") {
		if (layers.size() < 2) {
			return "At least two layers are required to collapse the stack.";
		}
		for (const Variant &item : layers) {
			const Dictionary row = item;
			if (bool(row[SNAME("locked")]) || !bool(row[SNAME("visible")]) || int(row[SNAME("blend")]) != CrimsonTerrainHeightLayers::ADDITIVE) {
				return "Only visible, unlocked additive layers can be collapsed.";
			}
		}
		if (paint_spline_layer_id != 0 || !visibility_script_deltas.is_empty() || !paint_edit_layer_absolute.is_empty()) {
			return "Keep procedural layer inputs separate. This stack cannot be collapsed.";
		}

		// Retain the bottom layer's identity and the next free ID. Fold the
		// composed samples, masks and holes into it with unit influence.
		const Dictionary previous = get_height_edit_layer_state();
		Dictionary collapsed = previous.duplicate();
		Dictionary bottom = layers[0];
		const int64_t base = bottom[SNAME("id")];
		bottom[SNAME("alpha")] = 1.0;
		bottom[SNAME("imported")] = heights;
		Array single;
		single.push_back(bottom);
		collapsed[SNAME("layers")] = single;
		collapsed[SNAME("selected")] = base;

		const Dictionary coverage = paint_target_maps.duplicate();
		Dictionary paint;
		if (paint_edit_layer_base != 0) {
			Dictionary maps;
			maps[base] = coverage;
			paint[SNAME("maps")] = maps;
			paint[SNAME("base")] = base;
			paint[SNAME("segments")] = paint_target_segments;
		}
		collapsed[SNAME("paint_edit_layers")] = paint;
		Dictionary visibility = Dictionary(previous[SNAME("visibility_edit_layers")]).duplicate();
		if (!visibility.is_empty()) {
			Dictionary holes;
			holes[base] = _compose_visibility_vertices();
			visibility[SNAME("base")] = Dictionary();
			visibility[SNAME("layers")] = holes;
			collapsed[SNAME("visibility_edit_layers")] = visibility;
		}
		// Advanced blend groups can normalize coverage when recomposed. Refuse
		// that conversion if it changes any previously published mask.
		if (!set_height_edit_layer_state(collapsed) || paint_target_maps != coverage) {
			ERR_FAIL_COND_V(!set_height_edit_layer_state(previous), "Could not restore the layer stack.");
			return "This stack cannot be collapsed without changing paint coverage.";
		}
		return String();
	}

	int index = 0;
	for (; index < layers.size(); ++index) {
		const Dictionary row = layers[index];
		if (int64_t(row[SNAME("id")]) == id) {
			break;
		}
	}
	if (index == layers.size()) {
		return "Choose an existing terrain edit layer.";
	}
	const Dictionary row = layers[index];
	if (op == "select") {
		if (get_active_height_edit_layer() != id && !select_height_edit_layer(id)) {
			return "Could not select the edit layer.";
		}
		return String();
	}
	if (op == "visible" || op == "locked" || op == "subtractive") {
		if (value.get_type() != Variant::BOOL) {
			return "Choose an on or off state for this option.";
		}
		if (op == "visible") {
			if (bool(row[SNAME("visible")]) != bool(value) && !set_height_edit_layer_visible(id, value)) {
				return "Could not change edit layer visibility.";
			}
			return String();
		}
		if (op == "locked") {
			if (bool(row[SNAME("locked")]) != bool(value) && !set_height_edit_layer_locked(id, value)) {
				return "Could not change the edit layer lock.";
			}
			return String();
		}
		const String target = p_request.get(SNAME("target"), String());
		if (!get_visible_paint_target_keys().has(target) || get_paint_target_material(target).is_null()) {
			return "Select a material assigned to this terrain.";
		}
		if (is_paint_edit_layer_subtractive(id, target) != bool(value) && !set_paint_edit_layer_subtractive(id, target, value)) {
			return "Paint blending needs a visible, unlocked paint layer.";
		}
		return String();
	}
	if (bool(row[SNAME("locked")])) {
		return "Unlock this layer before editing it.";
	}
	if (op == "delete") {
		return remove_height_edit_layer(id) ? String() : String("Keep at least one layer in the stack.");
	}
	if (op == "move") {
		const int64_t destination = layer_integer(p_request.get(SNAME("index"), Variant()));
		if (destination < 0 || destination >= layers.size() || (destination != index && !move_height_edit_layer(id, int(destination)))) {
			return "Choose an existing position in the edit layer stack.";
		}
		return String();
	}
	if (op == "alpha" || op == "paint_alpha") {
		if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
			return "Enter a numeric layer influence.";
		}
		const bool paint = op == "paint_alpha";
		const double amount = value;
		if (!Math::is_finite(amount) || amount > 1.0 || amount < (paint ? 0.0 : -1.0)) {
			return paint ? "Paint alpha must be between 0 and 1." : "Height alpha must be between -1 and 1.";
		}
		if (paint) {
			if (get_paint_edit_layer_alpha(id) != float(amount) && !set_paint_edit_layer_alpha(id, float(amount))) {
				return "Paint alpha needs a visible, unlocked paint layer.";
			}
		} else if (float(row[SNAME("alpha")]) != float(amount) && !set_height_edit_layer_alpha(id, float(amount))) {
			return "This layer does not support height alpha.";
		}
		return String();
	}
	return "Unknown terrain edit layer command.";
}

#endif // TOOLS_ENABLED
