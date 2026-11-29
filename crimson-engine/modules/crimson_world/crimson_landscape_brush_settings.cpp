#include "crimson_landscape_brush_settings.h"

#include "core/config/project_settings.h"
#include "core/math/math_funcs.h"

namespace CrimsonLandscapeBrushSettings {

namespace {
constexpr const char *PAINT_STRENGTH_GAMMA = "crimson/landscape/paint_strength_gamma";
constexpr const char *DISABLE_PAINT_STARTUP_SLOWDOWN = "crimson/landscape/disable_paint_startup_slowdown";
constexpr const char *BRUSH_SIZE_UI_MAX = "crimson/landscape/brush_size_ui_max";
constexpr const char *BRUSH_SIZE_CLAMP_MAX = "crimson/landscape/brush_size_clamp_max";
constexpr double DEFAULT_GAMMA = 2.2;
constexpr double DEFAULT_UI_MAX = 8192.0;
constexpr double DEFAULT_CLAMP_MAX = 65536.0;

double get_finite_number(const char *p_setting, double p_default) {
	const Variant value = GLOBAL_GET(p_setting);
	if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
		return p_default;
	}
	const double number = value;
	return Math::is_finite(number) ? number : p_default;
}
} // namespace

void register_project_settings() {
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::FLOAT, PAINT_STRENGTH_GAMMA, PROPERTY_HINT_RANGE, "0,10,0.01"), DEFAULT_GAMMA);
	GLOBAL_DEF_BASIC(DISABLE_PAINT_STARTUP_SLOWDOWN, true);
	GLOBAL_DEF_RST_BASIC(PropertyInfo(Variant::FLOAT, BRUSH_SIZE_UI_MAX, PROPERTY_HINT_RANGE, "1,65536,1,or_greater"), DEFAULT_UI_MAX);
	GLOBAL_DEF_RST_BASIC(PropertyInfo(Variant::FLOAT, BRUSH_SIZE_CLAMP_MAX, PROPERTY_HINT_RANGE, "1,65536,1,or_greater"), DEFAULT_CLAMP_MAX);
}

real_t get_paint_strength_gamma() {
	return CLAMP(get_finite_number(PAINT_STRENGTH_GAMMA, DEFAULT_GAMMA), 0.0, 10.0);
}

bool is_paint_startup_slowdown_enabled() {
	return !bool(GLOBAL_GET(DISABLE_PAINT_STARTUP_SLOWDOWN));
}

real_t apply_strength_gamma(real_t p_strength) {
	return Math::pow(p_strength, get_paint_strength_gamma());
}

SizeLimits get_size_limits() {
	const double typed_max = MAX(1.0, get_finite_number(BRUSH_SIZE_CLAMP_MAX, DEFAULT_CLAMP_MAX));
	return { CLAMP(get_finite_number(BRUSH_SIZE_UI_MAX, DEFAULT_UI_MAX), 1.0, typed_max), typed_max };
}

} // namespace CrimsonLandscapeBrushSettings
