#include "modifier.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr double HOURS_PER_DAY = 24.0;

enum Easing {
	LINEAR,
	SMOOTHSTEP,
	EASE_IN,
	EASE_OUT,
	EASE_IN_OUT,
};

} // namespace

void SkyModifierMathNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("has_valid_clock_window", "fade_in", "fade_out"), &SkyModifierMathNative::has_valid_clock_window);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("sample_clock", "hour", "fade_in", "fade_out"), &SkyModifierMathNative::sample_clock);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("ease_weight", "raw_weight", "easing", "exponent", "max_alpha"), &SkyModifierMathNative::ease_weight);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("blend", "current", "weight", "value_type", "float_value", "color_value"), &SkyModifierMathNative::blend);
}

bool SkyModifierMathNative::has_valid_clock_window(const Vector2 &p_fade_in, const Vector2 &p_fade_out) {
	if (!p_fade_in.is_finite() || !p_fade_out.is_finite()) {
		return false;
	}
	if (p_fade_in.x < 0.0 || p_fade_in.y > HOURS_PER_DAY || p_fade_in.y < p_fade_in.x) {
		return false;
	}
	if (p_fade_out.x < 0.0 || p_fade_out.y > HOURS_PER_DAY || p_fade_out.y < p_fade_out.x) {
		return false;
	}
	const double fade_out_start = Math::fposmod(double(p_fade_out.x) - p_fade_in.x, HOURS_PER_DAY);
	return fade_out_start > 0.0 && double(p_fade_in.y) - p_fade_in.x <= fade_out_start &&
			fade_out_start + p_fade_out.y - p_fade_out.x <= HOURS_PER_DAY;
}

double SkyModifierMathNative::sample_clock(double p_hour, const Vector2 &p_fade_in, const Vector2 &p_fade_out) {
	if (!has_valid_clock_window(p_fade_in, p_fade_out) || !std::isfinite(p_hour)) {
		return 0.0;
	}
	const double clock = Math::fposmod(p_hour - p_fade_in.x, HOURS_PER_DAY);
	const double fade_in_duration = double(p_fade_in.y) - p_fade_in.x;
	const double fade_out_start = Math::fposmod(double(p_fade_out.x) - p_fade_in.x, HOURS_PER_DAY);
	const double fade_out_end = fade_out_start + p_fade_out.y - p_fade_out.x;
	const double increasing = fade_in_duration > 0.0 ? std::clamp(clock / fade_in_duration, 0.0, 1.0) : 1.0;
	double decreasing = clock < fade_out_start ? 1.0 : 0.0;
	if (fade_out_end > fade_out_start) {
		decreasing = 1.0 - std::clamp((clock - fade_out_start) / (fade_out_end - fade_out_start), 0.0, 1.0);
	}
	return increasing * decreasing;
}

double SkyModifierMathNative::ease_weight(double p_raw_weight, int p_easing, double p_exponent, double p_max_alpha) {
	double alpha = std::clamp(p_raw_weight, 0.0, 1.0);
	switch (p_easing) {
		case SMOOTHSTEP:
			alpha = Math::smoothstep(0.0, 1.0, alpha);
			break;
		case EASE_IN:
			alpha = std::pow(alpha, p_exponent);
			break;
		case EASE_OUT:
			alpha = 1.0 - std::pow(1.0 - alpha, p_exponent);
			break;
		case EASE_IN_OUT:
			alpha = alpha < 0.5 ? std::pow(alpha * 2.0, p_exponent) * 0.5 : 1.0 - std::pow((1.0 - alpha) * 2.0, p_exponent) * 0.5;
			break;
		default:
			break;
	}
	return alpha * p_max_alpha;
}

Variant SkyModifierMathNative::blend(const Variant &p_current, double p_weight, int p_type, double p_float, const Color &p_color) {
	if (p_type == 0) {
		return Math::lerp(double(p_current), p_float, p_weight);
	}
	return Color(p_current).lerp(p_color, p_weight);
}

} // namespace dynamic_sky
