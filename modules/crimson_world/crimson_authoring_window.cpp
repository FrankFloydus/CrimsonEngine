#include "crimson_authoring_window.h"

#ifdef TOOLS_ENABLED

#include "crimson_mountain_generator.h"
#include "core/math/math_funcs.h"
#include "core/math/random_pcg.h"
#include "core/object/callable_mp.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_spin_slider.h"
#include "editor/themes/editor_scale.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/foldable_container.h"
#include "scene/gui/grid_container.h"
#include "scene/gui/label.h"
#include "scene/gui/slider.h"
#include "scene/main/window.h"

#ifdef WINDOWS_ENABLED
#include "servers/display/display_server.h"

#include <windows.h>
#endif

namespace {

class AuthoringSlider : public HSlider {
	Label *readout = nullptr;
	String suffix;

	void _value_changed(double p_value) override {
		readout->set_text(String::num(p_value, Math::range_step_decimals(get_step())) + suffix);
	}

public:
	void set_readout(Label *p_readout, const String &p_suffix) {
		readout = p_readout;
		suffix = p_suffix.is_empty() ? String() : " " + p_suffix;
		_value_changed(get_value());
	}
};

struct RandomizerRow {
	const char *name;
	const char *keys[2];
	int axis;
};

constexpr RandomizerRow RANDOMIZER_ROWS[] = {
	{ "SizeX", { "min_size", "max_size" }, 0 },
	{ "SizeY", { "min_size", "max_size" }, 1 },
	{ "SizeZ", { "min_size", "max_size" }, 2 },
	{ "RotationX", { "min_rotation", "max_rotation" }, 0 },
	{ "RotationY", { "min_rotation", "max_rotation" }, 1 },
	{ "RotationZ", { "min_rotation", "max_rotation" }, 2 },
	{ "Resolution", { "min_resolution", "max_resolution" }, -1 },
};
constexpr int RANDOMIZER_ROW_COUNT = sizeof(RANDOMIZER_ROWS) / sizeof(RANDOMIZER_ROWS[0]);

Vector<String> numeric_range(const PropertyInfo &p_property) {
	return p_property.hint_string.split(",", false, 2);
}

Vector3 roll_vector(RandomPCG &p_random, const Vector3 &p_min, const Vector3 &p_max) {
	Vector3 result;
	for (int axis = 0; axis < 3; ++axis) {
		result[axis] = p_random.random(p_min[axis], p_max[axis]);
	}
	return result;
}

class FormationRandomizer : public FoldableContainer {
	const ObjectID formation_id;
	EditorSpinSlider *fields[RANDOMIZER_ROW_COUNT][2] = {};
	int min_resolution = 16;
	int max_resolution = 384;

	Dictionary _defaults(const RockFormation &p_formation) const {
		const Vector3 size = p_formation.get_size();
		const Vector3 rotation = p_formation.get_rotation_degrees();
		const int resolution = p_formation.get_formation_settings()["resolution"];
		Dictionary ranges;
		ranges["min_size"] = (size * 0.8).clampf(0.05, 20000.0);
		ranges["max_size"] = (size * 1.2).clampf(0.05, 20000.0);
		ranges["min_rotation"] = Vector3(rotation.x, -180, rotation.z);
		ranges["max_rotation"] = Vector3(rotation.x, 180, rotation.z);
		ranges["min_resolution"] = CLAMP(int(Math::round(resolution * 0.8)), min_resolution, max_resolution);
		ranges["max_resolution"] = CLAMP(int(Math::round(resolution * 1.2)), min_resolution, max_resolution);
		return ranges;
	}

	void _restore_ranges() {
		const RockFormation *formation = ObjectDB::get_instance<RockFormation>(formation_id);
		if (!formation) {
			return;
		}
		Dictionary ranges = _defaults(*formation);
		const Variant saved = formation->get_meta(SNAME("_crimson_formation_randomizer"), Dictionary());
		if (saved.get_type() == Variant::DICTIONARY) {
			ranges.merge(saved, true);
		}
		for (int row = 0; row < RANDOMIZER_ROW_COUNT; ++row) {
			const RandomizerRow &entry = RANDOMIZER_ROWS[row];
			for (int endpoint = 0; endpoint < 2; ++endpoint) {
				const Variant value = ranges[entry.keys[endpoint]];
				const double number = entry.axis < 0 ? double(value) : double(Vector3(value)[entry.axis]);
				if (Math::is_finite(number)) {
					fields[row][endpoint]->set_value_no_signal(number);
				}
			}
		}
	}

	Dictionary _read_ranges() const {
		Dictionary ranges;
		for (int row = 0; row < RANDOMIZER_ROW_COUNT; ++row) {
			const RandomizerRow &entry = RANDOMIZER_ROWS[row];
			for (int endpoint = 0; endpoint < 2; ++endpoint) {
				const double value = fields[row][endpoint]->get_value();
				if (entry.axis < 0) {
					ranges[entry.keys[endpoint]] = int(value);
				} else {
					Vector3 vector = ranges.get(entry.keys[endpoint], Vector3());
					vector[entry.axis] = value;
					ranges[entry.keys[endpoint]] = vector;
				}
			}
		}
		return ranges;
	}

	void _change_bound(double p_value, int p_row, int p_endpoint) {
		RockFormation *formation = ObjectDB::get_instance<RockFormation>(formation_id);
		if (!formation) {
			return;
		}
		EditorSpinSlider *opposite = fields[p_row][1 - p_endpoint];
		if ((p_endpoint == 0 && p_value > opposite->get_value()) || (p_endpoint == 1 && p_value < opposite->get_value())) {
			opposite->set_value_no_signal(p_value);
		}
		const StringName ranges_key = SNAME("_crimson_formation_randomizer");
		const Variant previous = formation->has_meta(ranges_key) ? formation->get_meta(ranges_key) : Variant();
		const Dictionary ranges = _read_ranges();
		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		undo_redo->create_action(TTR("Change Formation Randomizer Range"), UndoRedo::MERGE_DISABLE, formation);
		undo_redo->add_do_method(formation, SNAME("set_meta"), ranges_key, ranges);
		undo_redo->add_undo_method(formation, SNAME("set_meta"), ranges_key, previous);
		undo_redo->commit_action();
	}

	void _randomize() {
		RockFormation *formation = ObjectDB::get_instance<RockFormation>(formation_id);
		if (!formation) {
			return;
		}
		RandomPCG random(Math::rand());
		const Dictionary ranges = _read_ranges();
		const Vector3 min_size = ranges["min_size"];
		const Vector3 max_size = ranges["max_size"];
		const Vector3 size = roll_vector(random, min_size.min(max_size), min_size.max(max_size));
		const Vector3 min_rotation = ranges["min_rotation"];
		const Vector3 max_rotation = ranges["max_rotation"];
		const Vector3 rotation = roll_vector(random, min_rotation.min(max_rotation), min_rotation.max(max_rotation));
		const int low_resolution = ranges["min_resolution"];
		const int high_resolution = ranges["max_resolution"];
		const Dictionary before = formation->get_formation_settings();
		Dictionary next = before.duplicate();
		next["size"] = size;
		next["resolution"] = random.random(MIN(low_resolution, high_resolution), MAX(low_resolution, high_resolution));
		const int64_t previous_seed = before["seed"];
		const int64_t new_seed = random.random(1, INT32_MAX - 1);
		next["seed"] = new_seed < previous_seed ? new_seed : new_seed + 1;

		const Dictionary presets = MountainGenerator::get_presets();
		const Dictionary defaults = presets[formation->get_preset()];
		const Vector3 preset_size = defaults["size"];
		const double footprint_ratio = MAX(size.x, size.z) / MAX(preset_size.x, preset_size.z);
		List<PropertyInfo> property_list;
		formation->get_property_list(&property_list);
		for (const PropertyInfo &property : property_list) {
			if (property.hint != PROPERTY_HINT_RANGE || !defaults.has(property.name) || property.name == SNAME("seed") || property.name == SNAME("resolution")) {
				continue;
			}
			const Vector<String> range = numeric_range(property);
			if (range.size() < 2) {
				continue;
			}
			const double minimum = range[0].to_float();
			const double maximum = range[1].to_float();
			const double preset_value = defaults[property.name];
			// Keep the shape characteristic of its preset. Scatter measurements grow with the clump footprint.
			const bool metres = property.hint_string.contains("suffix:m");
			const double centre = metres ? preset_value * footprint_ratio : preset_value;
			const double spread = (metres ? centre : maximum - minimum) * 0.25;
			const double low = CLAMP(centre - spread, minimum, maximum);
			const double high = CLAMP(centre + spread, minimum, maximum);
			next[property.name] = property.type == Variant::INT
					? Variant(random.random(int(Math::ceil(low)), int(Math::floor(high))))
					: Variant(random.random(low, high));
		}
		const char *ordered_pairs[][2] = {
			{ "boulder_min_scale", "boulder_max_scale" },
			{ "scatter_min_size", "scatter_max_size" },
			{ "scatter_min_distance", "scatter_max_distance" },
		};
		for (const auto &pair : ordered_pairs) {
			if (next.has(pair[0]) && double(next[pair[0]]) > double(next[pair[1]])) {
				const Variant low = next[pair[1]];
				next[pair[1]] = next[pair[0]];
				next[pair[0]] = low;
			}
		}

		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		undo_redo->create_action(TTR("Randomize Formation"), UndoRedo::MERGE_DISABLE, formation);
		const StringName ranges_key = SNAME("_crimson_formation_randomizer");
		if (!formation->has_meta(ranges_key)) {
			undo_redo->add_do_method(formation, SNAME("set_meta"), ranges_key, ranges);
			undo_redo->add_undo_method(formation, SNAME("remove_meta"), ranges_key);
		}
		undo_redo->add_do_method(formation, SNAME("set_formation_settings"), next);
		undo_redo->add_undo_method(formation, SNAME("set_formation_settings"), before);
		undo_redo->add_do_property(formation, SNAME("rotation_degrees"), rotation);
		undo_redo->add_undo_property(formation, SNAME("transform"), formation->get_transform());
		undo_redo->add_do_method(formation, SNAME("refresh_mesh"));
		undo_redo->add_undo_method(formation, SNAME("refresh_mesh"));
		undo_redo->commit_action();
	}

public:
	FormationRandomizer(RockFormation *p_formation) :
			FoldableContainer(TTRC("Randomizer")), formation_id(p_formation->get_instance_id()) {
		set_name("RockFormationRandomizer");
		List<PropertyInfo> property_list;
		p_formation->get_property_list(&property_list);
		for (const PropertyInfo &property : property_list) {
			if (property.name == SNAME("resolution") && property.hint == PROPERTY_HINT_RANGE) {
				const Vector<String> range = numeric_range(property);
				if (range.size() >= 2) {
					min_resolution = range[0].to_int();
					max_resolution = range[1].to_int();
				}
				break;
			}
		}
		Button *roll = memnew(Button(TTRC("Randomize")));
		roll->set_name("RockFormationRandomize");
		roll->set_tooltip_text(TTRC("Roll a new variation of the current preset inside these bounds."));
		roll->connect(SNAME("pressed"), callable_mp(this, &FormationRandomizer::_randomize));
		add_title_bar_control(roll);

		GridContainer *grid = memnew(GridContainer);
		grid->set_columns(3);
		grid->add_theme_constant_override(SNAME("h_separation"), 6 * EDSCALE);
		grid->add_child(memnew(Label));
		grid->add_child(memnew(Label(TTRC("Min"))));
		grid->add_child(memnew(Label(TTRC("Max"))));
		add_child(grid);
		const String labels[RANDOMIZER_ROW_COUNT] = { TTRC("Size X"), TTRC("Size Y"), TTRC("Size Z"), TTRC("Rotation X"), TTRC("Rotation Y"), TTRC("Rotation Z"), TTRC("Resolution") };
		for (int row = 0; row < RANDOMIZER_ROW_COUNT; ++row) {
			const bool is_size = row < 3;
			const bool is_resolution = RANDOMIZER_ROWS[row].axis < 0;
			grid->add_child(memnew(Label(labels[row])));
			for (int endpoint = 0; endpoint < 2; ++endpoint) {
				EditorSpinSlider *input = memnew(EditorSpinSlider);
				input->set_name(vformat("Randomizer%s%s", endpoint == 0 ? "Min" : "Max", RANDOMIZER_ROWS[row].name));
				input->set_h_size_flags(SIZE_EXPAND_FILL);
				input->set_custom_minimum_size(Size2(66 * EDSCALE, 0));
				input->set_control_state(EditorSpinSlider::CONTROL_STATE_HIDE);
				input->set_deferred_drag_mode_enabled(true);
				input->set_min(is_size ? 0.05 : is_resolution ? min_resolution : -360.0);
				input->set_max(is_size ? 20000.0 : is_resolution ? max_resolution : 360.0);
				input->set_step(is_size ? 0.01 : is_resolution ? 1.0 : 0.1);
				input->set_editing_integer(is_resolution);
				input->set_suffix(is_size ? "m" : is_resolution ? String() : String::chr(0x00b0));
				grid->add_child(input);
				input->connect(SNAME("value_changed"), callable_mp(this, &FormationRandomizer::_change_bound).bind(row, endpoint));
				fields[row][endpoint] = input;
			}
		}
		_restore_ranges();
		set_folded(true);
		EditorUndoRedoManager::get_singleton()->connect(SNAME("version_changed"), callable_mp(this, &FormationRandomizer::_restore_ranges));
	}
};

} // namespace

HSlider *add_crimson_authoring_slider(VBoxContainer *p_parent, const StringName &p_name, const String &p_label, double p_min, double p_max, double p_step, double p_value, const String &p_suffix) {
	VBoxContainer *row = memnew(VBoxContainer);
	row->add_theme_constant_override(SNAME("separation"), 1 * EDSCALE);
	p_parent->add_child(row);

	HBoxContainer *caption = memnew(HBoxContainer);
	row->add_child(caption);
	Label *label = memnew(Label(p_label));
	label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	caption->add_child(label);
	Label *readout = memnew(Label);
	caption->add_child(readout);

	AuthoringSlider *slider = memnew(AuthoringSlider);
	slider->set_name(p_name);
	slider->set_min(p_min);
	slider->set_max(p_max);
	slider->set_step(p_step);
	slider->set_value_no_signal(p_value);
	slider->set_scrollable(false);
	slider->set_accessibility_name(p_label);
	slider->set_readout(readout, p_suffix);
	row->add_child(slider);
	return slider;
}

VBoxContainer *add_crimson_authoring_section(VBoxContainer *p_parent, const StringName &p_name, const String &p_title, bool p_folded) {
	FoldableContainer *section = memnew(FoldableContainer(p_title));
	section->set_name(p_name);
	p_parent->add_child(section);
	VBoxContainer *fields = memnew(VBoxContainer);
	fields->add_theme_constant_override(SNAME("separation"), 7 * EDSCALE);
	section->add_child(fields);
	section->set_folded(p_folded);
	return fields;
}

Control *make_crimson_formation_randomizer(RockFormation *p_formation) {
	return memnew(FormationRandomizer(p_formation));
}

void show_crimson_authoring_window(Window *p_window, const Size2i &p_size) {
	if (p_window->is_visible()) {
		p_window->grab_focus();
		return;
	}
	p_window->popup_centered_clamped(p_size);

#ifdef WINDOWS_ENABLED
	if (p_window->is_embedded()) {
		return;
	}
	// Windows assigns a native owner to Godot's transient dialogs only
	// when they are exclusive. These tools need to stay over their editor
	// while the editor's FileSystem dock continues to accept input.
	DisplayServer *display = DisplayServer::get_singleton();
	const HWND tool = reinterpret_cast<HWND>(uintptr_t(display->window_get_native_handle(DisplayServerEnums::WINDOW_HANDLE, p_window->get_window_id())));
	const HWND editor = reinterpret_cast<HWND>(uintptr_t(display->window_get_native_handle(DisplayServerEnums::WINDOW_HANDLE, DisplayServerEnums::MAIN_WINDOW_ID)));
	if (!tool || !editor || tool == editor || GetWindow(tool, GW_OWNER) == editor) {
		return;
	}
	SetLastError(ERROR_SUCCESS);
	const LONG_PTR previous_owner = SetWindowLongPtrW(tool, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(editor));
	ERR_FAIL_COND_MSG(previous_owner == 0 && GetLastError() != ERROR_SUCCESS, "Could not associate the authoring window with the editor window.");
#endif
}

#endif
