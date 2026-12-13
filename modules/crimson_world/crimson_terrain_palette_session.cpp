#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"

#include "core/io/dir_access.h"
#include "core/io/resource_loader.h"
#include "scene/resources/material.h"

#include <algorithm>
#include <limits>

namespace {
// These scene properties have native setters that reconnect material signals.
// The paint source (including blend groups and component permissions) is stored
// separately in the heightfield, never embedded in the level.
constexpr const char *PALETTE_PROPERTIES[] = {
	"paint_layer_materials", "named_paint_materials", "named_paint_material_order",
	"paint_target_display", "imported_paint_target_keys", "deleted_paint_target_keys",
	"paint_layer_hardness", "named_paint_target_hardness", "paint_target_blend_modes",
	"auto_material_enabled", "auto_rock_material", "auto_mud_material", "auto_ground_cover_material",
	"auto_ground_cover_amount", "auto_pattern_scale", "auto_transition_breakup", "auto_macro_variation",
	"auto_far_blend", "auto_height_blend", "auto_slope_degrees", "auto_rock_elevation_enabled",
	"auto_rock_elevation", "auto_shore_height", "auto_terrain_material",
};

constexpr int ORDER_CUSTOM = 3;

Ref<TerrainAutoMaterial> effective_profile(const Terrain &p_terrain) {
	const Ref<TerrainAutoMaterial> assigned = p_terrain.get_auto_terrain_material();
	return assigned.is_valid() ? assigned : p_terrain.get_world_auto_material();
}

Ref<Material> target_material(const Terrain &p_terrain, const StringName &p_key) {
	if (p_key == SNAME("base")) {
		const Ref<TerrainAutoMaterial> profile = effective_profile(p_terrain);
		if (profile.is_valid() && profile->get_base_material().is_valid()) {
			return profile->get_base_material();
		}
	}
	return p_terrain.get_paint_target_material(p_key);
}

String material_path(const Ref<Material> &p_material) {
	return p_material.is_valid() ? p_material->get_path() : String();
}

bool valid_project_file(const String &p_path) {
	if (!p_path.begins_with("res://") || p_path != p_path.simplify_path() || p_path.contains("\\")) {
		return false;
	}
	const Ref<DirAccess> directory = DirAccess::open("res://");
	if (directory.is_null()) {
		return false;
	}
	String prefix;
	for (const String &part : p_path.trim_prefix("res://").split("/")) {
		prefix = prefix.path_join(part);
		if (!part.is_valid_filename() || part.begins_with(".") || part.ends_with(".") || part.ends_with(" ") || directory->is_link(prefix)) {
			return false;
		}
	}
	return true;
}

Ref<Material> load_kit_material(const String &p_path) {
	const String extension = p_path.get_extension().to_lower();
	if ((extension != "res" && extension != "tres" && extension != "material") ||
			!valid_project_file(p_path) || !ResourceLoader::exists(p_path, "Material")) {
		return Ref<Material>();
	}
	Ref<BaseMaterial3D> material = ResourceLoader::load(p_path, "Material");
	return material;
}

String assign_profile(Terrain &p_terrain, const Variant &p_input) {
	if (p_input.get_type() != Variant::STRING) {
		return "Choose an automatic material or inherit the world default.";
	}
	const String path = p_input;
	Ref<TerrainAutoMaterial> profile;
	if (!path.is_empty()) {
		if (path.get_base_dir() != "res://world/auto_materials" || path.get_extension() != "tres" ||
				!valid_project_file(path) || ResourceLoader::get_resource_type(path) != "TerrainAutoMaterial") {
			return "Choose a saved profile in World > Automatic Materials.";
		}
		profile = ResourceLoader::load(path, "TerrainAutoMaterial");
		if (profile.is_null() || profile->get_base_material().is_null()) {
			return "The automatic material requires a base surface.";
		}
	} else if (p_terrain.get_auto_terrain_material().is_valid() && p_terrain.get_paint_layer_material(0).is_null()) {
		// Keep a local fallback for older terrains created without a direct base.
		p_terrain.set_paint_layer_material(0, p_terrain.get_auto_terrain_material()->get_base_material());
	}
	p_terrain.set_auto_terrain_material(profile);
	return String();
}

PackedStringArray palette_order(const Terrain &p_terrain) {
	PackedStringArray keys = p_terrain.get_paint_targets_in_material_order();
	const Dictionary display = p_terrain.get_paint_target_display();
	const int order = display.get(SNAME("order"), 0);
	if (order == ORDER_CUSTOM) {
		const PackedStringArray custom = display.get(SNAME("custom"), PackedStringArray());
		PackedStringArray result;
		for (const String &key : custom) {
			if (keys.has(key)) {
				result.push_back(key);
			}
		}
		for (const String &key : keys) {
			if (!result.has(key)) {
				result.push_back(key);
			}
		}
		keys = result;
	} else if (order == 1) {
		keys.sort();
	} else if (order == 2 && keys.size() > 1) {
		// Match the Godot editor's blend-method ordering without changing slots.
		String *first = keys.ptrw();
		std::sort(first, first + keys.size(), [&](const String &a, const String &b) {
			const auto defined = [&](const String &key) {
				return target_material(p_terrain, key).is_valid() || p_terrain.has_paint_target_data(key);
			};
			if (defined(a) != defined(b)) {
				return defined(a);
			}
			const int mode = p_terrain.get_paint_target_blend_mode(a);
			if (mode != p_terrain.get_paint_target_blend_mode(b)) {
				return mode > p_terrain.get_paint_target_blend_mode(b);
			}
			if (mode == Terrain::PAINT_BLEND_ADVANCED) {
				const String ga = p_terrain.get_paint_target_blend_group(a);
				const String gb = p_terrain.get_paint_target_blend_group(b);
				if (ga != gb) {
					return ga < gb;
				}
			}
			return a < b;
		});
	}
	if (bool(display.get(SNAME("descending"), false))) {
		keys.reverse();
	}
	return keys;
}

bool number_in_range(const Variant &p_input, double p_min, double p_max) {
	if (!p_input.is_num()) {
		return false;
	}
	const double value = p_input;
	return Math::is_finite(value) && value >= p_min && value <= p_max;
}

bool valid_index(const Variant &p_input, int p_size) {
	return number_in_range(p_input, 0, p_size - 1) && int(p_input) == double(p_input);
}

Dictionary auto_settings(const Terrain &p_terrain) {
	const Ref<TerrainAutoMaterial> assigned = p_terrain.get_auto_terrain_material();
	const Ref<TerrainAutoMaterial> world = p_terrain.get_world_auto_material();
	const Ref<TerrainAutoMaterial> profile = assigned.is_valid() ? assigned : world;
	const bool linked = profile.is_valid();
	const Vector2 far = linked ? profile->get_far_blend() : p_terrain.get_auto_far_blend();
	const Vector2 slope = linked ? profile->get_slope_degrees() : p_terrain.get_auto_slope_degrees();
	const Vector2 elevation = linked ? profile->get_rock_elevation() : p_terrain.get_auto_rock_elevation();
	Dictionary result;
	result["profile"] = assigned.is_valid() ? (assigned->get_path().is_empty() ? String("Embedded profile") : assigned->get_path()) : String();
	result["world_profile"] = world.is_valid() ? world->get_path() : String();
	result["enabled"] = linked || p_terrain.is_auto_material_enabled();
	result["rock"] = linked ? material_path(profile->get_rock_material()) : material_path(p_terrain.get_auto_rock_material());
	result["mud"] = linked ? material_path(profile->get_mud_material()) : material_path(p_terrain.get_auto_mud_material());
	result["ground_cover"] = linked ? material_path(profile->get_ground_cover_material()) : material_path(p_terrain.get_auto_ground_cover_material());
	result["ground_cover_amount"] = linked ? profile->get_ground_cover_amount() : p_terrain.get_auto_ground_cover_amount();
	result["pattern_scale"] = linked ? profile->get_pattern_scale() : p_terrain.get_auto_pattern_scale();
	result["transition_breakup"] = linked ? profile->get_transition_breakup() : p_terrain.get_auto_transition_breakup();
	result["macro_variation"] = linked ? profile->get_macro_variation() : p_terrain.get_auto_macro_variation();
	result["height_blend"] = linked ? profile->get_height_blend() : p_terrain.get_auto_height_blend();
	result["shore_height"] = linked ? profile->get_shore_height() : p_terrain.get_auto_shore_height();
	result["elevation_enabled"] = linked ? profile->is_rock_elevation_enabled() : p_terrain.is_auto_rock_elevation_enabled();
	result["far_start"] = far.x;
	result["far_end"] = far.y;
	result["slope_start"] = slope.x;
	result["slope_end"] = slope.y;
	result["elevation_start"] = elevation.x;
	result["elevation_end"] = elevation.y;
	return result;
}

String edit_auto_settings(Terrain &p_terrain, const Dictionary &p_request) {
	if (effective_profile(p_terrain).is_valid()) {
		return "This terrain uses a shared profile. Edit it in World > Automatic Materials.";
	}
	Dictionary values = auto_settings(p_terrain);
	values.merge(p_request, true);
	for (const char *name : { "ground_cover_amount", "transition_breakup", "macro_variation", "height_blend" }) {
		if (!number_in_range(values[name], 0, 1)) {
			return "Choose amounts between zero and one.";
		}
	}
	constexpr double limit = std::numeric_limits<real_t>::max();
	if (values["enabled"].get_type() != Variant::BOOL || values["elevation_enabled"].get_type() != Variant::BOOL ||
			!number_in_range(values["pattern_scale"], 1, 10000) || !number_in_range(values["shore_height"], 0, limit)) {
		return "Choose a pattern scale of 1 to 10000 m and a nonnegative shore height.";
	}
	const auto range = [&](const char *p_from, const char *p_to, double p_min, double p_max) {
		return number_in_range(values[p_from], p_min, p_max) && number_in_range(values[p_to], double(values[p_from]), p_max);
	};
	if (!range("slope_start", "slope_end", 0, 90) || !range("elevation_start", "elevation_end", -limit, limit) ||
			!range("far_start", "far_end", 0, limit)) {
		return "Choose ordered ranges, slopes from 0 to 90 degrees and nonnegative far distances.";
	}
	// Validate the full request before invoking any material setter.
	Dictionary assignments;
	for (const char *name : { "rock", "mud", "ground_cover" }) {
		if (!p_request.has(name)) {
			continue;
		}
		if (values[name].get_type() != Variant::STRING) {
			return "Choose a project material or clear the assignment.";
		}
		const String path = values[name];
		const Ref<Material> material = path.is_empty() ? Ref<Material>() : load_kit_material(path);
		if (!path.is_empty() && material.is_null()) {
			return "Choose a compatible project material.";
		}
		assignments[String("auto_") + name + "_material"] = material;
	}
	for (const KeyValue<Variant, Variant> &entry : assignments) {
		p_terrain.set(entry.key, entry.value);
	}
	p_terrain.set_auto_ground_cover_amount(values["ground_cover_amount"]);
	p_terrain.set_auto_pattern_scale(values["pattern_scale"]);
	p_terrain.set_auto_transition_breakup(values["transition_breakup"]);
	p_terrain.set_auto_macro_variation(values["macro_variation"]);
	p_terrain.set_auto_height_blend(values["height_blend"]);
	p_terrain.set_auto_shore_height(values["shore_height"]);
	p_terrain.set_auto_slope_degrees(Vector2(values["slope_start"], values["slope_end"]));
	p_terrain.set_auto_rock_elevation(Vector2(values["elevation_start"], values["elevation_end"]));
	p_terrain.set_auto_far_blend(Vector2(values["far_start"], values["far_end"]));
	p_terrain.set_auto_rock_elevation_enabled(values["elevation_enabled"]);
	p_terrain.set_auto_material_enabled(values["enabled"]);
	return String();
}
} // namespace

Dictionary Terrain::capture_kit_palette() const {
	Dictionary result;
	for (const char *property : PALETTE_PROPERTIES) {
		result[property] = get(property);
	}
	// get_paint_weights snapshots sparse block dictionaries. Packed byte arrays
	// are copy-on-write, and material resources keep their original identity.
	result["weights"] = get_paint_weights();
	return result;
}

void Terrain::restore_kit_palette(const Dictionary &p_state) {
	for (const char *property : PALETTE_PROPERTIES) {
		if (p_state.has(property)) {
			set(property, p_state[property]);
		}
	}
	if (p_state.has("weights")) {
		set_paint_weights(p_state["weights"]);
	}
}

Dictionary Terrain::kit_palette_status() const {
	Array targets;
	for (const String &key : palette_order(*this)) {
		const Ref<Material> material = target_material(*this, key);
		const String path = material_path(material);
		String title = material.is_valid() ? material->get_name().strip_edges() : String();
		if (title.is_empty()) {
			title = path.is_empty() ? key.capitalize() : path.get_file().get_basename().capitalize();
		}
		Dictionary row;
		row["key"] = key;
		row["name"] = title;
		row["material"] = path;
		row["hardness"] = get_paint_target_hardness(key);
		row["blend_mode"] = get_paint_target_blend_mode(key);
		row["group"] = String(get_paint_target_blend_group(key));
		targets.push_back(row);
	}
	Dictionary result;
	result["targets"] = targets;
	result["auto"] = auto_settings(*this);
	return result;
}

String Terrain::edit_kit_palette(const Dictionary &p_request) {
	if (!can_edit_paint_targets() || height_stroke_active || editor_paint_stroke_active || foliage_stroke_active ||
			(sculpt_session && sculpt_session->auxiliary_active)) {
		return "Finish the stroke and choose an editable terrain layer before changing its palette.";
	}
	const String op = p_request.get("op", "");
	if (op == "profile") {
		return assign_profile(*this, p_request.get("profile", Variant()));
	}
	if (op == "auto") {
		return edit_auto_settings(*this, p_request);
	}
	PackedStringArray order = palette_order(*this);
	const StringName key = p_request.get("key", StringName());
	if (op != "add" && (key.is_empty() || !order.has(key))) {
		return "The selected target no longer exists. Select a current layer.";
	}
	if (op == "add" || op == "replace") {
		if (op == "replace" && key == SNAME("base") && effective_profile(*this).is_valid()) {
			return "Edit this base surface in World > Automatic Materials.";
		}
		const Variant requested = p_request.get("material", Variant());
		if (requested.get_type() != Variant::STRING || String(requested).is_empty()) {
			return "Choose a project material.";
		}
		const String path = requested;
		for (const String &other : order) {
			if (material_path(target_material(*this, other)) == path) {
				return op == "replace" && String(key) == other ? String() : String("This material is already assigned to the terrain.");
			}
		}
		const Ref<Material> material = load_kit_material(path);
		if (material.is_null()) {
			return "Choose a terrain-compatible material in this project.";
		}
		StringName destination = key;
		if (op == "add") {
			// Material order is a display preference, never a paint sample index.
			// Older targets can still be referenced by other authoring resources.
			int index = 1;
			do {
				destination = StringName("layer_" + itos(index++));
			} while (order.has(destination) || is_deleted_paint_target(destination) || paint_target_maps.has(destination));
		}
		set_paint_target_material(destination, material);
		return String();
	}
	if (op == "move") {
		const Variant requested = p_request.get("index", Variant());
		if (!valid_index(requested, order.size())) {
			return "Choose a valid palette position.";
		}
		const int destination = requested;
		const int current = order.find(key);
		if (current != destination) {
			order.remove_at(current);
			order.insert(destination, key);
			Dictionary display;
			display["order"] = ORDER_CUSTOM;
			display["custom"] = order;
			set_paint_target_display(display);
		}
		return String();
	}
	if (op == "settings") {
		const Variant hardness = p_request.get("hardness", get_paint_target_hardness(key));
		const Variant mode = p_request.get("blend_mode", get_paint_target_blend_mode(key));
		const Variant label = p_request.get("group", String(get_paint_target_blend_group(key)));
		if (!number_in_range(hardness, 0, 1) || !valid_index(mode, PAINT_BLEND_ADVANCED + 1)) {
			return "Choose a hardness between zero and one and a supported blend mode.";
		}
		if (label.get_type() != Variant::STRING || String(label).length() > 128 ||
				String(label).contains("\n") || String(label).contains("\r")) {
			return "Choose a single-line blend group of up to 128 characters.";
		}
		const StringName group = String(label).strip_edges();
		set_paint_target_hardness(key, hardness);
		set_paint_target_blend_group(key, group);
		if (p_request.has("blend_mode") && get_paint_target_blend_mode(key) != int(mode)) {
			set_paint_target_blend_mode(key, mode);
		}
		return String();
	}
	if (op == "allow") {
		const Variant x = p_request.get("x", Variant());
		const Variant z = p_request.get("z", Variant());
		const Variant allowed = p_request.get("allowed", Variant());
		if (!valid_index(x, cell_count.x) || !valid_index(z, cell_count.y) || allowed.get_type() != Variant::BOOL ||
				!has_terrain_component(Vector2i(x, z))) {
			return "Choose an existing terrain cell and whether to allow painting.";
		}
		set_paint_component_allowed(key, Vector2i(x, z), allowed);
		return String();
	}
	if (op != "remove") {
		return "Unknown palette command.";
	}
	if (key == SNAME("base")) {
		return "The base material can be replaced but cannot be removed.";
	}
	if (paint_spline_layer_targets.has(key)) {
		return "Remove this material from the landscape spline before deleting its target.";
	}
	// The editor's delete operation clears the active layer and legacy overrides.
	// Refuse to alter a hidden or locked authoring source behind the user's back.
	for (const Dictionary *sources : { &paint_edit_layer_maps, &paint_edit_layer_absolute }) {
		for (const KeyValue<Variant, Variant> &entry : *sources) {
			if (Dictionary(entry.value).has(key) && !_is_paint_edit_layer_editable(entry.key)) {
				return "Show and unlock the paint layers that contain this target before removing it.";
			}
		}
	}
	if (!delete_paint_target_layer(key)) {
		return "Could not remove the selected terrain layer.";
	}
	// Delete only this key from the other editable layers. Keep zero overrides
	// on a legacy base so old coarse RGB coverage cannot become visible again.
	const bool preserve_legacy = !fine_paint_weights.is_empty() || !legacy_paint_weights.is_empty();
	bool recompose = false;
	for (Dictionary *sources : { &paint_edit_layer_maps, &paint_edit_layer_absolute }) {
		for (const Variant &id : sources->keys()) {
			if (preserve_legacy && sources == &paint_edit_layer_maps && int64_t(id) == paint_edit_layer_base) {
				continue;
			}
			Dictionary layer = (*sources)[id];
			recompose |= layer.erase(key);
		}
	}
	const auto clear_membership = [&](Dictionary &r_members) {
		for (const Variant &id : r_members.keys()) {
			PackedStringArray entries = r_members[id];
			if (!entries.has(key)) {
				continue;
			}
			entries.erase(key);
			if (entries.is_empty()) {
				r_members.erase(id);
			} else {
				r_members[id] = entries;
			}
		}
	};
	clear_membership(paint_component_allow_list);
	clear_membership(paint_edit_layer_subtractive);
	set_paint_target_hardness(key, 0);
	paint_target_groups.erase(key);
	paint_target_blend_modes.erase(key);
	if (recompose) {
		_refresh_paint_edit_layers();
	} else if (!preserve_legacy && paint_edit_layer_base == 0) {
		paint_target_maps.erase(key);
	}
	paint_target_state_dirty = true;
	return String();
}

#endif // TOOLS_ENABLED
