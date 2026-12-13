#include "modifier.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr int MANUAL = 0;
constexpr int CLOCK_WINDOW = 1;
constexpr int SKY_SHADER = 0;
constexpr int FLOAT_VALUE = 0;

bool finite_value(const Variant &p_value) {
	if (p_value.get_type() == Variant::COLOR) {
		const Color color = p_value;
		return std::isfinite(color.r) && std::isfinite(color.g) && std::isfinite(color.b) && std::isfinite(color.a);
	}
	return std::isfinite(double(p_value));
}

bool has_compatible_property(const Array &p_properties, const StringName &p_name, Variant::Type p_type) {
	for (int64_t index = 0; index < p_properties.size(); ++index) {
		const Dictionary property = p_properties[index];
		if (StringName(property["name"]) == p_name) {
			return int(property["type"]) == p_type;
		}
	}
	return false;
}

double raw_weight(const Ref<Resource> &p_modifier, double p_hour) {
	return int(p_modifier->get("weight_mode")) == CLOCK_WINDOW
			? double(p_modifier->call("sample_clock", p_hour))
			: double(p_modifier->get("weight"));
}

} // namespace

void DynamicSkyModifierStack::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DynamicSkyModifierStack::set_enabled);
	ClassDB::bind_method(D_METHOD("set_preview_in_editor", "enabled"), &DynamicSkyModifierStack::set_preview_in_editor);
	ClassDB::bind_method(D_METHOD("set_layers", "layers"), &DynamicSkyModifierStack::set_layers);
	ClassDB::bind_method(D_METHOD("get_layers"), &DynamicSkyModifierStack::get_layers);
	ClassDB::bind_method(D_METHOD("_configuration_changed"), &DynamicSkyModifierStack::configuration_changed);
	ClassDB::bind_method(D_METHOD("restore_base"), &DynamicSkyModifierStack::restore_base);
	ClassDB::bind_method(D_METHOD("apply_outputs", "hour", "sky_material", "environment", "sun", "moon", "weather_weights"), &DynamicSkyModifierStack::apply_outputs, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("advance", "delta"), &DynamicSkyModifierStack::advance);
	ClassDB::bind_method(D_METHOD("add_modifier", "modifier", "fade_seconds"), &DynamicSkyModifierStack::add_modifier, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("remove_modifier", "modifier", "fade_seconds"), &DynamicSkyModifierStack::remove_modifier, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_modifier_weight", "modifier", "alpha", "fade_seconds"), &DynamicSkyModifierStack::set_modifier_weight, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("clear_modifiers"), &DynamicSkyModifierStack::clear_modifiers);
	ClassDB::bind_method(D_METHOD("get_modifier_weight", "modifier", "hour"), &DynamicSkyModifierStack::get_modifier_weight, DEFVAL(0.0));
	ADD_SIGNAL(MethodInfo("changed"));
	ClassDB::bind_method(D_METHOD("get_enabled"), &DynamicSkyModifierStack::get_enabled);
	ClassDB::bind_method(D_METHOD("get_preview_in_editor"), &DynamicSkyModifierStack::get_preview_in_editor);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "preview_in_editor"), "set_preview_in_editor", "get_preview_in_editor");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "layers", PROPERTY_HINT_ARRAY_TYPE, "DynamicSkyModifier"), "set_layers", "get_layers");
}

void DynamicSkyModifierStack::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	configuration_changed();
}

void DynamicSkyModifierStack::set_preview_in_editor(bool p_enabled) {
	preview_in_editor = p_enabled;
	configuration_changed();
}

void DynamicSkyModifierStack::set_layers(const TypedArray<DynamicSkyModifier> &p_layers) {
	layers = p_layers;
	configuration_changed();
}

void DynamicSkyModifierStack::_enter_tree() {
	sync_layers();
}

void DynamicSkyModifierStack::_exit_tree() {
	restore_base();
	const Callable on_change(this, "_configuration_changed");
	for (const auto &entry : states) {
		entry.second.modifier->disconnect("changed", on_change);
	}
	states.clear();
}

void DynamicSkyModifierStack::_process(double p_delta) {
	advance(p_delta);
}

void DynamicSkyModifierStack::restore_base() {
	for (const Field &field : base_fields) {
		Object *target = ObjectDB::get_instance(field.target);
		if (target == nullptr) {
			continue;
		}
		if (field.shader.is_valid()) {
			ShaderMaterial *material = Object::cast_to<ShaderMaterial>(target);
			const Ref<Shader> shader = material->get_shader();
			if (shader.is_valid() && shader->get_instance_id() == uint64_t(field.shader)) {
				material->set_shader_parameter(field.name, field.original_value);
			}
		} else {
			target->set(field.name, field.original_value);
		}
	}
	base_fields.clear();
}

void DynamicSkyModifierStack::apply_outputs(double p_hour, const Ref<ShaderMaterial> &p_material, const Ref<Environment> &p_environment,
		DirectionalLight3D *p_sun, DirectionalLight3D *p_moon, const Dictionary &p_weather_weights) {
	restore_base();
	sync_layers();
	if (!enabled || (Engine::get_singleton()->is_editor_hint() && !preview_in_editor)) {
		return;
	}
	const Targets targets{ p_material.ptr(), p_environment.ptr(), p_sun, p_moon };
	if (!p_weather_weights.is_empty()) {
		apply_weather_modifiers(p_hour, targets, p_weather_weights);
	}
	for (int64_t index = 0; index < layers.size(); ++index) {
		const Ref<Resource> modifier = layers[index];
		if (modifier.is_null() || !bool(modifier->get("enabled"))) {
			continue;
		}
		if (int(modifier->get("weight_mode")) == CLOCK_WINDOW && !bool(modifier->call("has_valid_clock_window"))) {
			warn_once(String("clock:") + String::num_int64(modifier->get_instance_id()),
					"A modifier clock window has overlapping or reversed fade ranges. Set each end at or after its start, with distinct fade-in and fade-out intervals.");
			continue;
		}
		const double weight = get_modifier_weight(modifier, p_hour);
		if (weight <= 0.0) {
			continue;
		}
		const Array properties = modifier->get("properties");
		for (int64_t property_index = 0; property_index < properties.size(); ++property_index) {
			const Ref<Resource> adjustment = properties[property_index];
			const Field field = read_field(adjustment, targets);
			if (field.target.is_null()) {
				continue;
			}
			const Variant output = adjustment->call("blend", field.base_value, weight);
			if (finite_value(output)) {
				write_field(field, output);
			} else {
				warn_adjustment(adjustment);
			}
		}
	}
}

void DynamicSkyModifierStack::advance(double p_delta) {
	sync_layers();
	if (Engine::get_singleton()->is_editor_hint() || !std::isfinite(p_delta) || p_delta <= 0.0) {
		return;
	}
	const Array snapshot = layers.duplicate();
	for (int64_t index = 0; index < snapshot.size(); ++index) {
		const Ref<Resource> modifier = snapshot[index];
		if (modifier.is_null() || int(modifier->get("weight_mode")) != MANUAL) {
			continue;
		}
		auto found = states.find(modifier->get_instance_id());
		if (found == states.end()) {
			continue;
		}
		ManualState &state = found->second;
		state.alpha = state.duration > 0.0 ? Math::move_toward(state.alpha, state.target, p_delta / state.duration) : state.target;
		if (state.remove && Math::is_zero_approx(state.alpha)) {
			erase_layer(modifier);
		}
	}
	sync_layers();
}

void DynamicSkyModifierStack::add_modifier(const Ref<Resource> &p_modifier, double p_seconds) {
	if (!can_control_manually(p_modifier)) {
		return;
	}
	const bool already_present = layers.has(p_modifier);
	insert_layer(p_modifier);
	auto found = states.find(p_modifier->get_instance_id());
	if (found != states.end() && !already_present && p_seconds > 0.0) {
		found->second.alpha = 0.0;
	}
	set_runtime_target(p_modifier, 1.0, p_seconds, false);
}

void DynamicSkyModifierStack::remove_modifier(const Ref<Resource> &p_modifier, double p_seconds) {
	if (!layers.has(p_modifier) || !can_control_manually(p_modifier)) {
		return;
	}
	sync_layers();
	const auto found = states.find(p_modifier->get_instance_id());
	if (found == states.end()) {
		return;
	}
	if (p_seconds <= 0.0 || Math::is_zero_approx(found->second.alpha)) {
		erase_layer(p_modifier);
	} else {
		set_runtime_target(p_modifier, 0.0, p_seconds, true);
	}
}

void DynamicSkyModifierStack::set_modifier_weight(const Ref<Resource> &p_modifier, double p_alpha, double p_seconds) {
	if (!can_control_manually(p_modifier) || !std::isfinite(p_alpha)) {
		return;
	}
	insert_layer(p_modifier);
	set_runtime_target(p_modifier, std::clamp(p_alpha, 0.0, 1.0), p_seconds, false);
}

void DynamicSkyModifierStack::clear_modifiers() {
	Array empty_layers = layers.duplicate();
	empty_layers.clear();
	set_layers(empty_layers);
}

double DynamicSkyModifierStack::get_modifier_weight(const Ref<Resource> &p_modifier, double p_hour) const {
	if (p_modifier.is_null() || !enabled || !bool(p_modifier->get("enabled"))) {
		return 0.0;
	}
	double raw = raw_weight(p_modifier, p_hour);
	const auto found = states.find(p_modifier->get_instance_id());
	if (found != states.end() && int(p_modifier->get("weight_mode")) == MANUAL && !Engine::get_singleton()->is_editor_hint()) {
		raw = found->second.alpha;
	}
	return p_modifier->call("ease_weight", raw);
}

void DynamicSkyModifierStack::configuration_changed() {
	restore_base();
	sync_layers();
	emit_signal("changed");
}

void DynamicSkyModifierStack::sync_layers() {
	const Callable on_change(this, "_configuration_changed");
	for (auto iterator = states.begin(); iterator != states.end();) {
		const Ref<Resource> &modifier = iterator->second.modifier;
		if (!layers.has(modifier)) {
			modifier->disconnect("changed", on_change);
			iterator = states.erase(iterator);
		} else {
			++iterator;
		}
	}
	const bool editor = Engine::get_singleton()->is_editor_hint();
	bool fading = false;
	for (int64_t index = 0; index < layers.size(); ++index) {
		const Ref<Resource> modifier = layers[index];
		if (modifier.is_null()) {
			continue;
		}
		const double weight = modifier->get("weight");
		const double fade_in = modifier->get("fade_in_seconds");
		auto found = states.find(modifier->get_instance_id());
		if (found == states.end()) {
			modifier->connect("changed", on_change);
			const double initial = fade_in > 0.0 && !editor ? 0.0 : weight;
			found = states.emplace(modifier->get_instance_id(), ManualState{ modifier, initial, weight, weight, fade_in, false }).first;
		}
		ManualState &state = found->second;
		if (state.authored != weight) {
			state.authored = weight;
			state.target = weight;
			state.duration = weight > state.alpha ? fade_in : double(modifier->get("fade_out_seconds"));
			state.remove = false;
		}
		if (state.duration <= 0.0 || editor) {
			state.alpha = state.target;
		}
		fading = fading || (int(modifier->get("weight_mode")) == MANUAL && !Math::is_equal_approx(state.alpha, state.target));
	}
	set_process(fading && !editor);
}

void DynamicSkyModifierStack::insert_layer(const Ref<Resource> &p_modifier) {
	if (layers.has(p_modifier)) {
		sync_layers();
		return;
	}
	TypedArray<DynamicSkyModifier> next = layers.duplicate();
	next.append(p_modifier);
	set_layers(next);
}

void DynamicSkyModifierStack::set_runtime_target(const Ref<Resource> &p_modifier, double p_alpha, double p_seconds, bool p_remove) {
	auto found = states.find(p_modifier->get_instance_id());
	if (found == states.end()) {
		return;
	}
	ManualState &state = found->second;
	state.target = p_alpha;
	state.duration = std::isfinite(p_seconds) ? std::max(p_seconds, 0.0) : 0.0;
	state.remove = p_remove;
	configuration_changed();
}

void DynamicSkyModifierStack::erase_layer(const Ref<Resource> &p_modifier) {
	TypedArray<DynamicSkyModifier> next = layers.duplicate();
	next.erase(p_modifier);
	set_layers(next);
}

bool DynamicSkyModifierStack::can_control_manually(const Ref<Resource> &p_modifier) {
	if (p_modifier.is_null()) {
		return false;
	}
	if (int(p_modifier->get("weight_mode")) == CLOCK_WINDOW) {
		warn_once(String("manual:") + String::num_int64(p_modifier->get_instance_id()),
				"A clock-window modifier is controlled by its hour ranges. Use a manual modifier for the runtime alpha and fade API.");
		return false;
	}
	return true;
}

void DynamicSkyModifierStack::apply_weather_modifiers(double p_hour, const Targets &p_targets, const Dictionary &p_weights) {
	struct Contribution {
		Field field;
		double scalar_delta = 0.0;
		Color color_delta{ 0.0, 0.0, 0.0, 0.0 };
	};
	const auto find_field = [](std::vector<Contribution> &p_contributions, const Field &p_field) {
		return std::find_if(p_contributions.begin(), p_contributions.end(), [&](const Contribution &p_entry) {
			return p_entry.field.target == p_field.target && p_entry.field.name == p_field.name;
		});
	};
	std::vector<Contribution> mixed;
	const Array modifiers = p_weights.keys();
	for (int64_t index = 0; index < modifiers.size(); ++index) {
		const Ref<Resource> modifier = modifiers[index];
		if (modifier.is_null() || !bool(modifier->get("enabled"))) {
			continue;
		}
		const double weight = double(p_weights[modifiers[index]]) * double(modifier->call("ease_weight", raw_weight(modifier, p_hour)));
		if (weight <= 0.0 || !std::isfinite(weight)) {
			continue;
		}
		std::vector<Contribution> preset;
		const Array properties = modifier->get("properties");
		for (int64_t property_index = 0; property_index < properties.size(); ++property_index) {
			const Ref<Resource> adjustment = properties[property_index];
			const Field field = read_field(adjustment, p_targets);
			if (field.target.is_null()) {
				continue;
			}
			const Variant output = adjustment->call("blend", field.base_value, 1.0);
			if (!finite_value(output)) {
				warn_adjustment(adjustment);
				continue;
			}
			Contribution next{ field };
			if (output.get_type() == Variant::COLOR) {
				next.color_delta = (Color(output) - Color(field.base_value)) * weight;
			} else {
				next.scalar_delta = (double(output) - double(field.base_value)) * weight;
			}
			// The last adjustment to a field defines its target within this preset.
			auto same_field = find_field(preset, field);
			if (same_field == preset.end()) {
				preset.push_back(next);
			} else {
				*same_field = next;
			}
		}
		for (const Contribution &entry : preset) {
			auto same_field = find_field(mixed, entry.field);
			if (same_field == mixed.end()) {
				mixed.push_back(entry);
			} else {
				same_field->scalar_delta += entry.scalar_delta;
				same_field->color_delta += entry.color_delta;
			}
		}
	}
	for (const Contribution &entry : mixed) {
		const Variant &base = entry.field.base_value;
		const Variant output = base.get_type() == Variant::COLOR
				? Variant(Color(base) + entry.color_delta)
				: Variant(double(base) + entry.scalar_delta);
		if (finite_value(output)) {
			write_field(entry.field, output);
		}
	}
}

DynamicSkyModifierStack::Field DynamicSkyModifierStack::read_field(const Ref<Resource> &p_adjustment, const Targets &p_targets) {
	if (p_adjustment.is_null()) {
		return {};
	}
	const int index = p_adjustment->get("target");
	if (index < 0 || index >= int(p_targets.size())) {
		warn_adjustment(p_adjustment);
		return {};
	}
	Object *target = p_targets[index];
	if (target == nullptr) {
		return {};
	}
	const StringName property = p_adjustment->get("property_name");
	const PackedStringArray supported = p_adjustment->call("get_supported_properties");
	if (!supported.has(String(property))) {
		warn_adjustment(p_adjustment);
		return {};
	}
	const bool scalar = int(p_adjustment->get("value_type")) == FLOAT_VALUE;
	const Variant::Type required_type = scalar ? Variant::FLOAT : Variant::COLOR;
	Field field;
	field.name = property;
	field.target = ObjectID(target->get_instance_id());
	if (index == SKY_SHADER) {
		ShaderMaterial *material = Object::cast_to<ShaderMaterial>(target);
		const Ref<Shader> shader = material->get_shader();
		if (shader.is_null()) {
			return {};
		}
		const Array declared = shader->get_shader_uniform_list();
		if (!declared.is_empty() && !has_compatible_property(declared, property, required_type)) {
			warn_adjustment(p_adjustment);
			return {};
		}
		field.shader = shader->get_instance_id();
		field.original_value = material->get_shader_parameter(property);
		field.base_value = field.original_value;
		if (field.base_value.get_type() == Variant::NIL) {
			field.base_value = RenderingServer::get_singleton()->shader_get_parameter_default(shader->get_rid(), property);
		}
		if (!scalar && field.base_value.get_type() == Variant::VECTOR3) {
			const Vector3 value = field.base_value;
			field.base_value = Color(value.x, value.y, value.z);
		}
	} else {
		if (!has_compatible_property(target->get_property_list(), property, required_type)) {
			warn_adjustment(p_adjustment);
			return {};
		}
		field.original_value = target->get(property);
		field.base_value = field.original_value;
	}
	const Variant::Type actual_type = field.base_value.get_type();
	if (actual_type != required_type && !(scalar && actual_type == Variant::INT)) {
		warn_adjustment(p_adjustment);
		return {};
	}
	return field;
}

void DynamicSkyModifierStack::write_field(const Field &p_field, const Variant &p_value) {
	Object *target = ObjectDB::get_instance(p_field.target);
	if (target == nullptr) {
		return;
	}
	const auto matches_field = [&](const Field &p_base) {
		return p_base.target == p_field.target && p_base.name == p_field.name;
	};
	if (std::none_of(base_fields.begin(), base_fields.end(), matches_field)) {
		base_fields.push_back(p_field);
	}
	if (p_field.shader.is_valid()) {
		Object::cast_to<ShaderMaterial>(target)->set_shader_parameter(p_field.name, p_value);
	} else {
		target->set(p_field.name, p_value);
	}
}

void DynamicSkyModifierStack::warn_adjustment(const Ref<Resource> &p_adjustment) {
	const String name = p_adjustment->get("property_name");
	const String key = String("field:%s/%s/%s") % Array::make(p_adjustment->get("target"), p_adjustment->get("value_type"), name);
	warn_once(key, String("Skipped sky modifier field '%s'. Select a supported property with a matching float or color type on the current target.") % name);
}

void DynamicSkyModifierStack::warn_once(const String &p_key, const String &p_message) {
	if (!warnings.has(p_key)) {
		warnings[p_key] = true;
		UtilityFunctions::push_warning(p_message);
	}
}

void register_modifier_types() {
	ClassDB::register_class<DynamicSkyModifierProperty>();
	ClassDB::register_class<DynamicSkyModifier>();
	ClassDB::register_class<SkyModifierMathNative>();
	ClassDB::register_class<DynamicSkyModifierStack>();
}

} // namespace dynamic_sky
