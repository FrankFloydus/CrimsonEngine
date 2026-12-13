#pragma once

#ifdef TOOLS_ENABLED

#include "core/math/vector2i.h"
#include "core/string/string_name.h"

class Control;
class RockFormation;
class HSlider;
class VBoxContainer;
class Window;

void show_crimson_authoring_window(Window *p_window, const Size2i &p_size);
HSlider *add_crimson_authoring_slider(VBoxContainer *p_parent, const StringName &p_name, const String &p_label, double p_min, double p_max, double p_step, double p_value, const String &p_suffix = String());
VBoxContainer *add_crimson_authoring_section(VBoxContainer *p_parent, const StringName &p_name, const String &p_title, bool p_folded = false);
Control *make_crimson_formation_randomizer(RockFormation *p_formation);

#endif
