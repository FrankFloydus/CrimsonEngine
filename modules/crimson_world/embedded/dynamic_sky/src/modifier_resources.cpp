#include "modifier.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

namespace {

constexpr const char *SKY_FLOATS[] = {
	"atmosphere_exposure", "simple_sky_exposure", "simple_moon_strength", "star_brightness",
	"sky_look_intensity", "sky_look_contrast", "sky_look_saturation", "sky_look_night_brightness",
	"sky_look_night_lighting_scale", "sky_look_skylight_energy", "celestial_sun_disk_intensity", "celestial_sun_disk_softness",
	"celestial_sun_glow_strength", "celestial_sun_glow_scale", "celestial_moon_disk_softness",
	"celestial_moon_day_intensity", "celestial_moon_night_intensity", "celestial_moon_glow_strength",
	"celestial_moon_glow_scale", "celestial_moon_phase_contrast", "celestial_moon_dark_side_brightness",
	"sun_angular_radius", "moon_angular_radius", "cloud_coverage", "cloud_base_km",
	"cloud_thickness_km", "cloud_extinction", "low_cloud_scale", "high_cloud_amount",
	"high_cloud_scale", "cloud_formation_texture_scale", "cloud_formation_z_shift", "cloud_erosion_scale",
	"cloud_erosion_intensity", "cloud_high_frequency_amount", "cloud_macro_variation", "cloud_macro_scale",
	"static_cloud_opacity", "static_overcast_strength", "dynamic_2d_opacity", "dynamic_2d_upper_opacity",
	"dynamic_2d_lower_edge_softness", "dynamic_2d_upper_edge_softness", "dynamic_2d_horizon_softness",
	"dynamic_2d_horizon_density", "dynamic_2d_zenith_density", "aurora_intensity",
};
constexpr const char *SKY_COLORS[] = {
	"sky_zenith", "sky_horizon", "sky_ground", "cloud_light", "cloud_shadow",
	"cloud_fill_day", "cloud_fill_twilight", "cloud_fill_night",
	"celestial_sun_disk_tint", "celestial_moon_disk_tint",
	"simple_day_sky_tint", "simple_twilight_sky_tint", "simple_night_sky_tint",
	"simple_dust_tint", "simple_cloud_day_tint", "simple_cloud_twilight_tint",
	"simple_cloud_night_tint", "simple_cloud_day_ambient", "simple_cloud_twilight_ambient",
	"simple_cloud_night_ambient", "aurora_green", "aurora_red", "aurora_violet", "planet_color",
};
constexpr const char *ENVIRONMENT_FLOATS[] = {
	"tonemap_exposure", "tonemap_white", "ambient_light_energy", "ambient_light_sky_contribution",
	"background_energy_multiplier", "fog_density", "fog_light_energy", "fog_sky_affect",
	"fog_aerial_perspective", "fog_aerial_perspective_energy", "fog_sun_scatter",
	"fog_sun_scatter_exponent", "fog_sun_scatter_start_distance", "glow_intensity", "glow_strength", "glow_bloom",
	"adjustment_brightness", "adjustment_contrast", "adjustment_saturation",
};
constexpr const char *ENVIRONMENT_COLORS[] = { "fog_light_color", "ambient_light_color", "background_color" };
constexpr const char *LIGHT_FLOATS[] = { "light_energy", "light_indirect_energy", "light_volumetric_fog_energy", "light_angular_distance" };
constexpr const char *LIGHT_COLORS[] = { "light_color" };

template <size_t N>
PackedStringArray property_choices(const char *const (&p_names)[N]) {
	PackedStringArray result;
	result.resize(N);
	for (size_t index = 0; index < N; ++index) {
		result.set(index, p_names[index]);
	}
	return result;
}

} // namespace

#define BIND_MODIFIER_ACCESSORS(m_class, m_name) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name)

#define BIND_MODIFIER_PROPERTY(m_class, m_type, m_name, m_hint, m_hint_string) \
	BIND_MODIFIER_ACCESSORS(m_class, m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

#define BIND_MODIFIER_ENUM(m_class, m_name, m_enum, m_choices) \
	BIND_MODIFIER_ACCESSORS(m_class, m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::INT, #m_name, PROPERTY_HINT_ENUM, m_choices, \
				 PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_CLASS_IS_ENUM, #m_class "." #m_enum), \
			"set_" #m_name, "get_" #m_name)

void DynamicSkyModifierProperty::_bind_methods() {
	BIND_ENUM_CONSTANT(SKY_SHADER);
	BIND_ENUM_CONSTANT(ENVIRONMENT);
	BIND_ENUM_CONSTANT(SUN_LIGHT);
	BIND_ENUM_CONSTANT(MOON_LIGHT);
	BIND_ENUM_CONSTANT(FLOAT);
	BIND_ENUM_CONSTANT(COLOR);

	BIND_MODIFIER_ENUM(DynamicSkyModifierProperty, target, Target, "Sky Shader,Environment,Sun Light,Moon Light");
	BIND_MODIFIER_ENUM(DynamicSkyModifierProperty, value_type, ValueType, "Float,Color");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifierProperty, STRING_NAME, property_name, PROPERTY_HINT_NONE, "");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifierProperty, FLOAT, float_value, PROPERTY_HINT_NONE, "");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifierProperty, COLOR, color_value, PROPERTY_HINT_NONE, "");

	ClassDB::bind_method(D_METHOD("get_supported_properties"), &DynamicSkyModifierProperty::get_supported_properties);
	ClassDB::bind_method(D_METHOD("blend", "current", "weight"), &DynamicSkyModifierProperty::blend);
}

void DynamicSkyModifierProperty::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == StringName("property_name")) {
		p_property.hint = PROPERTY_HINT_ENUM;
		p_property.hint_string = String(",").join(get_supported_properties());
	}
	if ((p_property.name == StringName("float_value") && value_type != FLOAT) ||
			(p_property.name == StringName("color_value") && value_type != COLOR)) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyModifierProperty::set_target(Target p_value) {
	target = p_value;
	select_valid_property();
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyModifierProperty::set_value_type(ValueType p_value) {
	value_type = p_value;
	select_valid_property();
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyModifierProperty::set_property_name(const StringName &p_value) {
	property_name = p_value;
	emit_changed();
}

void DynamicSkyModifierProperty::set_float_value(double p_value) {
	float_value = p_value;
	emit_changed();
}

void DynamicSkyModifierProperty::set_color_value(const Color &p_value) {
	color_value = p_value;
	emit_changed();
}

void DynamicSkyModifierProperty::select_valid_property() {
	const PackedStringArray choices = get_supported_properties();
	if (!choices.has(String(property_name))) {
		set_property_name(StringName(choices[0]));
	}
}

PackedStringArray DynamicSkyModifierProperty::get_supported_properties() const {
	switch (target) {
		case SKY_SHADER:
			return value_type == FLOAT ? property_choices(SKY_FLOATS) : property_choices(SKY_COLORS);
		case ENVIRONMENT:
			return value_type == FLOAT ? property_choices(ENVIRONMENT_FLOATS) : property_choices(ENVIRONMENT_COLORS);
		default:
			return value_type == FLOAT ? property_choices(LIGHT_FLOATS) : property_choices(LIGHT_COLORS);
	}
}

Variant DynamicSkyModifierProperty::blend(const Variant &p_current, double p_weight) const {
	return SkyModifierMathNative::blend(p_current, p_weight, value_type, float_value, color_value);
}

void DynamicSkyModifier::_bind_methods() {
	BIND_ENUM_CONSTANT(MANUAL);
	BIND_ENUM_CONSTANT(CLOCK_WINDOW);
	BIND_ENUM_CONSTANT(LINEAR);
	BIND_ENUM_CONSTANT(SMOOTHSTEP);
	BIND_ENUM_CONSTANT(EASE_IN);
	BIND_ENUM_CONSTANT(EASE_OUT);
	BIND_ENUM_CONSTANT(EASE_IN_OUT);

	constexpr const char *FRACTION_RANGE = "0,1,0.01";
	constexpr const char *FADE_RANGE = "0,30,0.01,or_greater,suffix:s";
	const String adjustment_type = vformat("%d/%d:DynamicSkyModifierProperty", Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE);

	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_MODIFIER_ENUM(DynamicSkyModifier, weight_mode, WeightMode, "Manual,Clock Window");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, FLOAT, weight, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, FLOAT, fade_in_seconds, PROPERTY_HINT_RANGE, FADE_RANGE);
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, FLOAT, fade_out_seconds, PROPERTY_HINT_RANGE, FADE_RANGE);
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, VECTOR2, clock_fade_in, PROPERTY_HINT_NONE, "");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, VECTOR2, clock_fade_out, PROPERTY_HINT_NONE, "");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, FLOAT, max_alpha, PROPERTY_HINT_RANGE, FRACTION_RANGE);
	BIND_MODIFIER_ENUM(DynamicSkyModifier, easing, Easing, "Linear,Smoothstep,Ease In,Ease Out,Ease In Out");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, FLOAT, blend_exponent, PROPERTY_HINT_RANGE, "0.1,8,0.1,or_greater");
	BIND_MODIFIER_PROPERTY(DynamicSkyModifier, ARRAY, properties, PROPERTY_HINT_ARRAY_TYPE, adjustment_type);

	ClassDB::bind_method(D_METHOD("has_valid_clock_window"), &DynamicSkyModifier::has_valid_clock_window);
	ClassDB::bind_method(D_METHOD("sample_clock", "hour"), &DynamicSkyModifier::sample_clock);
	ClassDB::bind_method(D_METHOD("ease_weight", "raw_weight"), &DynamicSkyModifier::ease_weight);
}

#undef BIND_MODIFIER_ENUM
#undef BIND_MODIFIER_PROPERTY
#undef BIND_MODIFIER_ACCESSORS

void DynamicSkyModifier::_validate_property(PropertyInfo &p_property) const {
	const StringName &name = p_property.name;
	if ((weight_mode != MANUAL && (name == StringName("weight") || name == StringName("fade_in_seconds") || name == StringName("fade_out_seconds"))) ||
			(weight_mode != CLOCK_WINDOW && (name == StringName("clock_fade_in") || name == StringName("clock_fade_out"))) ||
			((easing == LINEAR || easing == SMOOTHSTEP) && name == StringName("blend_exponent"))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyModifier::set_enabled(bool p_value) {
	enabled = p_value;
	emit_changed();
}

void DynamicSkyModifier::set_weight_mode(WeightMode p_value) {
	weight_mode = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyModifier::set_weight(double p_value) {
	weight = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyModifier::set_fade_in_seconds(double p_value) {
	fade_in_seconds = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyModifier::set_fade_out_seconds(double p_value) {
	fade_out_seconds = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyModifier::set_clock_fade_in(const Vector2 &p_value) {
	clock_fade_in = p_value;
	emit_changed();
}

void DynamicSkyModifier::set_clock_fade_out(const Vector2 &p_value) {
	clock_fade_out = p_value;
	emit_changed();
}

void DynamicSkyModifier::set_max_alpha(double p_value) {
	max_alpha = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyModifier::set_easing(Easing p_value) {
	easing = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyModifier::set_blend_exponent(double p_value) {
	blend_exponent = MAX(p_value, 0.1);
	emit_changed();
}

void DynamicSkyModifier::set_properties(const TypedArray<DynamicSkyModifierProperty> &p_value) {
	const Callable changed = callable_mp(this, &DynamicSkyModifier::on_adjustment_changed);
	for (int64_t index = 0; index < properties.size(); ++index) {
		const Ref<DynamicSkyModifierProperty> property = properties[index];
		if (property.is_valid() && property->is_connected("changed", changed)) {
			property->disconnect("changed", changed);
		}
	}
	properties = p_value;
	for (int64_t index = 0; index < properties.size(); ++index) {
		const Ref<DynamicSkyModifierProperty> property = properties[index];
		if (property.is_valid() && !property->is_connected("changed", changed)) {
			property->connect("changed", changed);
		}
	}
	emit_changed();
}

void DynamicSkyModifier::on_adjustment_changed() {
	emit_changed();
}

bool DynamicSkyModifier::has_valid_clock_window() const {
	return SkyModifierMathNative::has_valid_clock_window(clock_fade_in, clock_fade_out);
}

double DynamicSkyModifier::sample_clock(double p_hour) const {
	return SkyModifierMathNative::sample_clock(p_hour, clock_fade_in, clock_fade_out);
}

double DynamicSkyModifier::ease_weight(double p_raw_weight) const {
	return SkyModifierMathNative::ease_weight(p_raw_weight, easing, blend_exponent, max_alpha);
}

} // namespace dynamic_sky
