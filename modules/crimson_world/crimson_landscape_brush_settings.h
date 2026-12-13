#pragma once

#include "core/math/math_defs.h"

namespace CrimsonLandscapeBrushSettings {

struct SizeLimits {
	double slider_max;
	double typed_max;
};

void register_project_settings();
real_t get_paint_strength_gamma();
bool is_paint_startup_slowdown_enabled();
real_t apply_strength_gamma(real_t p_strength);
SizeLimits get_size_limits();

} // namespace CrimsonLandscapeBrushSettings
