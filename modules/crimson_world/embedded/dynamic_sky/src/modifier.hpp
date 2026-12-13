#pragma once

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <array>
#include <unordered_map>
#include <vector>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyModifierProperty : public Resource {
	GDCLASS(DynamicSkyModifierProperty, Resource)

public:
	enum Target { SKY_SHADER, ENVIRONMENT, SUN_LIGHT, MOON_LIGHT };
	enum ValueType { FLOAT, COLOR };

private:
	Target target = SKY_SHADER;
	ValueType value_type = FLOAT;
	StringName property_name = "atmosphere_exposure";
	double float_value = 1.0;
	Color color_value{ 1, 1, 1, 1 };

	void select_valid_property();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_target(Target p_value);
	Target get_target() const { return target; }
	void set_value_type(ValueType p_value);
	ValueType get_value_type() const { return value_type; }
	void set_property_name(const StringName &p_value);
	StringName get_property_name() const { return property_name; }
	void set_float_value(double p_value);
	double get_float_value() const { return float_value; }
	void set_color_value(const Color &p_value);
	Color get_color_value() const { return color_value; }

	PackedStringArray get_supported_properties() const;
	Variant blend(const Variant &p_current, double p_weight) const;
};

class DynamicSkyModifier : public Resource {
	GDCLASS(DynamicSkyModifier, Resource)

public:
	enum WeightMode { MANUAL, CLOCK_WINDOW };
	enum Easing { LINEAR, SMOOTHSTEP, EASE_IN, EASE_OUT, EASE_IN_OUT };

private:
	bool enabled = true;
	WeightMode weight_mode = MANUAL;
	double weight = 1.0;
	double fade_in_seconds = 0.0;
	double fade_out_seconds = 0.0;
	Vector2 clock_fade_in{ 17.0, 19.0 };
	Vector2 clock_fade_out{ 5.0, 7.0 };
	double max_alpha = 1.0;
	Easing easing = LINEAR;
	double blend_exponent = 2.0;
	TypedArray<DynamicSkyModifierProperty> properties;

	void on_adjustment_changed();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_weight_mode(WeightMode p_value);
	WeightMode get_weight_mode() const { return weight_mode; }
	void set_weight(double p_value);
	double get_weight() const { return weight; }
	void set_fade_in_seconds(double p_value);
	double get_fade_in_seconds() const { return fade_in_seconds; }
	void set_fade_out_seconds(double p_value);
	double get_fade_out_seconds() const { return fade_out_seconds; }
	void set_clock_fade_in(const Vector2 &p_value);
	Vector2 get_clock_fade_in() const { return clock_fade_in; }
	void set_clock_fade_out(const Vector2 &p_value);
	Vector2 get_clock_fade_out() const { return clock_fade_out; }
	void set_max_alpha(double p_value);
	double get_max_alpha() const { return max_alpha; }
	void set_easing(Easing p_value);
	Easing get_easing() const { return easing; }
	void set_blend_exponent(double p_value);
	double get_blend_exponent() const { return blend_exponent; }
	void set_properties(const TypedArray<DynamicSkyModifierProperty> &p_value);
	TypedArray<DynamicSkyModifierProperty> get_properties() const { return properties; }

	bool has_valid_clock_window() const;
	double sample_clock(double p_hour) const;
	double ease_weight(double p_raw_weight) const;
};

class SkyModifierMathNative : public RefCounted {
	GDCLASS(SkyModifierMathNative, RefCounted)
protected:
	static void _bind_methods();
public:
	static bool has_valid_clock_window(const Vector2 &p_fade_in, const Vector2 &p_fade_out);
	static double sample_clock(double p_hour, const Vector2 &p_fade_in, const Vector2 &p_fade_out);
	static double ease_weight(double p_raw_weight, int p_easing, double p_exponent, double p_max_alpha);
	static Variant blend(const Variant &p_current, double p_weight, int p_type, double p_float, const Color &p_color);
};

class DynamicSkyModifierStack : public Node {
	GDCLASS(DynamicSkyModifierStack, Node)

	struct ManualState {
		Ref<Resource> modifier;
		double alpha = 0.0;
		double target = 0.0;
		double authored = 0.0;
		double duration = 0.0;
		bool remove = false;
	};

	struct Field {
		ObjectID target;
		ObjectID shader;
		StringName name;
		Variant base_value;
		Variant original_value;
	};

	using Targets = std::array<Object *, 4>;

	bool enabled = true;
	bool preview_in_editor = true;
	TypedArray<DynamicSkyModifier> layers;
	std::unordered_map<uint64_t, ManualState> states;
	std::vector<Field> base_fields;
	Dictionary warnings;

	void sync_layers();
	void configuration_changed();
	void insert_layer(const Ref<Resource> &p_modifier);
	void set_runtime_target(const Ref<Resource> &p_modifier, double p_alpha, double p_seconds, bool p_remove);
	void erase_layer(const Ref<Resource> &p_modifier);
	bool can_control_manually(const Ref<Resource> &p_modifier);
	void apply_weather_modifiers(double p_hour, const Targets &p_targets, const Dictionary &p_weights);
	Field read_field(const Ref<Resource> &p_adjustment, const Targets &p_targets);
	void write_field(const Field &p_field, const Variant &p_value);
	void warn_adjustment(const Ref<Resource> &p_adjustment);
	void warn_once(const String &p_key, const String &p_message);

protected:
	static void _bind_methods();

public:
	void set_enabled(bool p_enabled);
	void set_preview_in_editor(bool p_enabled);
	bool get_enabled() const { return enabled; }
	bool get_preview_in_editor() const { return preview_in_editor; }
	void set_layers(const TypedArray<DynamicSkyModifier> &p_layers);
	TypedArray<DynamicSkyModifier> get_layers() const { return layers; }
	void _enter_tree() override;
	void _exit_tree() override;
	void _process(double p_delta) override;
	void restore_base();
	void apply_outputs(double p_hour, const Ref<ShaderMaterial> &p_material, const Ref<Environment> &p_environment, DirectionalLight3D *p_sun, DirectionalLight3D *p_moon, const Dictionary &p_weather_weights);
	void advance(double p_delta);
	void add_modifier(const Ref<Resource> &p_modifier, double p_seconds);
	void remove_modifier(const Ref<Resource> &p_modifier, double p_seconds);
	void set_modifier_weight(const Ref<Resource> &p_modifier, double p_alpha, double p_seconds);
	void clear_modifiers();
	double get_modifier_weight(const Ref<Resource> &p_modifier, double p_hour) const;
};

void register_modifier_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyModifierProperty::Target);
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyModifierProperty::ValueType);
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyModifier::WeightMode);
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyModifier::Easing);
