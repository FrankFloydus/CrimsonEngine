#include "streaming_world_cheats.h"

#include "player_character.h"

#include "core/input/input.h"
#include "core/object/callable_mp.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/label.h"
#include "scene/gui/panel_container.h"
#include "scene/gui/slider.h"
#include "scene/main/canvas_layer.h"
#include "scene/resources/style_box_flat.h"

namespace {
const Color PANEL_BACKGROUND(0.053, 0.069, 0.091, 0.96);
const Color PANEL_BORDER(0.30, 0.37, 0.44, 0.72);
const Color TEXT(0.92, 0.94, 0.96);
const Color SECONDARY_TEXT(0.72, 0.78, 0.84);
const Color SPEED_VALUE(0.96, 0.74, 0.38);
constexpr double MIN_SPEED = 0.25;
constexpr double MAX_SPEED = 16.0;

Label *add_label(Control *p_parent, const String &p_text, int p_font_size, const Color &p_color) {
	Label *label = memnew(Label);
	label->set_text(p_text);
	label->add_theme_font_size_override("font_size", p_font_size);
	label->add_theme_color_override("font_color", p_color);
	p_parent->add_child(label);
	return label;
}

String speed_text(double p_speed) {
	return vformat("%sx", String::num(p_speed, 2).trim_suffix(".0"));
}
} // namespace

class StreamingWorldCheats::CheatsPanel : public PanelContainer {
	GDCLASS(CheatsPanel, PanelContainer);

	Control *overlay = nullptr;
	HSlider *speed_slider = nullptr;
	Label *speed_value = nullptr;
	ObjectID player_id;
	Input::MouseMode previous_mouse_mode = Input::MouseMode::MOUSE_MODE_VISIBLE;

	void _speed_changed(double p_speed) {
		if (PlayerCharacter *player = ObjectDB::get_instance<PlayerCharacter>(player_id)) {
			player->set_playtest_speed_scale(real_t(p_speed));
			speed_value->set_text(speed_text(player->get_playtest_speed_scale()));
		}
	}

	void _reset_speed() {
		speed_slider->set_value(1.0);
		speed_slider->grab_focus();
	}

public:
	void initialize(Control *p_overlay) {
		overlay = p_overlay;
		set_name("StreamingWorldCheats");
		set_custom_minimum_size(Size2(288, 0));
		set_mouse_filter(Control::MOUSE_FILTER_STOP);
		set_h_grow_direction(Control::GROW_DIRECTION_BEGIN);

		Ref<StyleBoxFlat> style;
		style.instantiate();
		style->set_bg_color(PANEL_BACKGROUND);
		style->set_border_color(PANEL_BORDER);
		style->set_border_width_all(1);
		style->set_corner_radius_all(6);
		for (int side = SIDE_LEFT; side <= SIDE_BOTTOM; side++) {
			style->set_content_margin(Side(side), 12);
		}
		add_theme_style_override("panel", style);

		VBoxContainer *body = memnew(VBoxContainer);
		body->add_theme_constant_override("separation", 8);
		add_child(body);

		HBoxContainer *header = memnew(HBoxContainer);
		body->add_child(header);
		add_label(header, "Cheats", 16, TEXT)->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		Button *close_button = memnew(Button);
		close_button->set_name("PlaytestCheatsClose");
		close_button->set_text("Close");
		close_button->connect(SceneStringName(pressed), callable_mp(this, &CheatsPanel::close));
		header->add_child(close_button);

		HBoxContainer *speed = memnew(HBoxContainer);
		body->add_child(speed);
		add_label(speed, "Player speed", 14, TEXT)->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		speed_value = add_label(speed, speed_text(1.0), 14, SPEED_VALUE);
		speed_value->set_name("PlaytestSpeedValue");

		speed_slider = memnew(HSlider);
		speed_slider->set_name("PlaytestSpeedSlider");
		speed_slider->set_accessibility_name("Player speed multiplier");
		speed_slider->set_min(MIN_SPEED);
		speed_slider->set_max(MAX_SPEED);
		speed_slider->set_step(0.25);
		speed_slider->set_value_no_signal(1.0);
		speed_slider->set_custom_minimum_size(Size2(0, 24));
		speed_slider->connect(SNAME("value_changed"), callable_mp(this, &CheatsPanel::_speed_changed));
		body->add_child(speed_slider);

		HBoxContainer *range = memnew(HBoxContainer);
		body->add_child(range);
		add_label(range, speed_text(MIN_SPEED), 12, SECONDARY_TEXT)->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		add_label(range, speed_text(MAX_SPEED), 12, SECONDARY_TEXT);

		Button *reset = memnew(Button);
		reset->set_name("PlaytestSpeedReset");
		reset->set_text("Reset to 1x");
		reset->set_h_size_flags(Control::SIZE_SHRINK_END);
		reset->connect(SceneStringName(pressed), callable_mp(this, &CheatsPanel::_reset_speed));
		body->add_child(reset);

		set_anchors_and_offsets_preset(Control::PRESET_TOP_RIGHT, Control::PRESET_MODE_MINSIZE, 14);
	}

	bool is_open() const {
		return overlay->is_visible();
	}

	void open(PlayerCharacter *p_player) {
		player_id = p_player->get_instance_id();
		const real_t speed = p_player->get_playtest_speed_scale();
		speed_slider->set_value_no_signal(speed);
		speed_value->set_text(speed_text(speed));
		p_player->set_playtest_input_blocked(true);

		Input *input = Input::get_singleton();
		previous_mouse_mode = input->get_mouse_mode();
		input->set_mouse_mode(Input::MouseMode::MOUSE_MODE_VISIBLE);
		overlay->show();
		speed_slider->grab_focus();
	}

	void close() {
		if (!is_open()) {
			return;
		}
		const bool restore_pointer = overlay->is_visible_in_tree();
		overlay->hide();
		if (PlayerCharacter *player = ObjectDB::get_instance<PlayerCharacter>(player_id)) {
			player->set_playtest_input_blocked(false);
		}
		player_id = ObjectID();
		if (restore_pointer) {
			Input::get_singleton()->set_mouse_mode(previous_mouse_mode);
		}
	}
};

void StreamingWorldCheats::setup(Node *p_parent) {
	ERR_FAIL_NULL(p_parent);
	ERR_FAIL_COND(panel);

	CanvasLayer *layer = memnew(CanvasLayer);
	layer->set_name("StreamingWorldCheatsLayer");
	layer->set_layer(9);
	p_parent->add_child(layer);

	Control *overlay = memnew(Control);
	overlay->set_name("StreamingWorldCheatsOverlay");
	overlay->set_mouse_filter(Control::MOUSE_FILTER_STOP);
	overlay->hide();
	layer->add_child(overlay);
	overlay->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);

	panel = memnew(CheatsPanel);
	overlay->add_child(panel);
	panel->initialize(overlay);
}

void StreamingWorldCheats::toggle(PlayerCharacter *p_player) {
	if (is_open()) {
		close();
	} else if (panel && p_player) {
		panel->open(p_player);
	}
}

void StreamingWorldCheats::close() {
	if (panel) {
		panel->close();
	}
}

bool StreamingWorldCheats::is_open() const {
	return panel && panel->is_open();
}
