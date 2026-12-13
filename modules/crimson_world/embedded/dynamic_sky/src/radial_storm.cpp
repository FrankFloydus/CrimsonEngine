#include "spatial_weather.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {

void SkyRadialStormNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("update_processing", "storm"), &SkyRadialStormNative::update_processing);
	ClassDB::bind_method(D_METHOD("advance", "storm", "delta"), &SkyRadialStormNative::advance);
	ClassDB::bind_method(D_METHOD("fade_in", "storm", "seconds"), &SkyRadialStormNative::fade_in);
	ClassDB::bind_method(D_METHOD("fade_out", "storm", "seconds"), &SkyRadialStormNative::fade_out);
	ClassDB::bind_method(D_METHOD("move_over_time", "storm", "world_target", "seconds", "fade_out_seconds"), &SkyRadialStormNative::move_over_time);
	ClassDB::bind_method(D_METHOD("cancel", "storm"), &SkyRadialStormNative::cancel);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_material_state", "weather", "use_custom", "custom"), &SkyRadialStormNative::get_material_state);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_full_weather_radius", "radius", "inner_fraction"), &SkyRadialStormNative::get_full_weather_radius);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_effective_alpha", "storm", "enabled", "weather", "radius", "alpha"), &SkyRadialStormNative::get_effective_alpha);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_weather_weight", "center", "world_position", "radius", "inner_fraction", "alpha"), &SkyRadialStormNative::get_weather_weight);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_precipitation_weight", "weight", "from", "target"), &SkyRadialStormNative::get_precipitation_weight);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_visual_alpha", "alpha"), &SkyRadialStormNative::get_visual_alpha);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_thunder_strength", "weather"), &SkyRadialStormNative::get_thunder_strength);
}

Vector3 SkyRadialStormNative::get_material_state(const Ref<Resource> &weather, bool use_custom, const Vector3 &custom) {
	if (use_custom) {
		return custom;
	}
	if (weather.is_null()) {
		return Vector3();
	}
	const Variant source = weather->get_meta("source_material_state", false);
	if (source.get_type() == Variant::VECTOR3) {
		const Vector3 source_state = source;
		if (source_state.is_finite()) {
			return source_state.clamp(Vector3(), Vector3(1, 1, 1));
		}
	}
	return Vector3(weather->get("rain"), MIN(double(weather->get("snow")), double(weather->get("snow_coverage_limit"))), weather->get("dust"));
}

double SkyRadialStormNative::get_full_weather_radius(double radius, double inner_fraction) {
	return radius * Math::lerp(1.0, inner_fraction, 0.8);
}

double SkyRadialStormNative::get_effective_alpha(Node3D *storm, bool enabled, const Ref<Resource> &weather, double radius, double alpha) {
	if (!storm || !storm->is_inside_tree() || storm->is_queued_for_deletion() || !enabled || weather.is_null()) {
		return 0.0;
	}
	return std::isfinite(radius) && radius > 0.0 ? alpha : 0.0;
}

double SkyRadialStormNative::get_weather_weight(const Vector3 &center, const Vector3 &world_position, double radius, double inner_fraction, double alpha) {
	const Vector3 offset = world_position - center;
	const double distance = Vector2(offset.x, offset.z).length();
	if (alpha == 0.0 || !std::isfinite(distance) || distance >= radius) {
		return 0.0;
	}
	const double full_radius = get_full_weather_radius(radius, inner_fraction);
	const double edge = distance <= full_radius ? 1.0 : (radius - distance) / (radius - full_radius);
	return alpha * std::pow(edge, 1.4);
}

double SkyRadialStormNative::get_precipitation_weight(double weight, const Dictionary &from, const Dictionary &target) {
	const double previous = MAX(double(from.get("rain", 0.0)), double(from.get("snow", 0.0)));
	const double next = MAX(double(target.get("rain", 0.0)), double(target.get("snow", 0.0)));
	const double clouds = MIN(double(from.get("cloud_coverage", 0.0)), double(target.get("cloud_coverage", 0.0)));
	const double contrast = std::clamp(std::abs(next - previous) / 0.3, 0.0, 1.0);
	const double exponent = Math::lerp(1.0, Math::lerp(8.0, 1.0, clouds), contrast);
	return previous < next ? std::pow(weight, exponent) : 1.0 - std::pow(1.0 - weight, exponent);
}

double SkyRadialStormNative::get_thunder_strength(const Ref<Resource> &weather) {
	if (weather.is_null()) {
		return 0.0;
	}
	if (weather->has_meta("source_thunder_lightning")) {
		return std::clamp(double(weather->get_meta("source_thunder_lightning")) / 10.0, 0.0, 1.0);
	}
	const double lightning = double(weather->get("lightning_rate")) / 11.0;
	const double sheet = double(weather->get("sheet_lightning_rate")) / 3.5;
	return std::clamp(MAX(lightning, sheet), 0.0, 1.0);
}

double SkyRadialStormNative::get_visual_alpha(double alpha) {
	return MAX(2.0 * alpha - 1.0, 0.0);
}

void SkyRadialStormNative::update_processing(Node3D *storm) const {
	if (storm) {
		storm->set_process(!Engine::get_singleton()->is_editor_hint() && !storm->is_queued_for_deletion() &&
				(fade_speed != 0.0 || move_seconds > 0.0 || scheduled_fade_out >= 0.0));
	}
}

void SkyRadialStormNative::fade_in(Node3D *storm, double seconds) {
	if (!storm || !std::isfinite(seconds)) {
		return;
	}
	storm->set("storm_alpha", seconds <= 0.0 ? 1.0 : 0.0);
	fade_speed = seconds <= 0.0 ? 0.0 : 1.0 / seconds;
	update_processing(storm);
}

void SkyRadialStormNative::fade_out(Node3D *storm, double seconds) {
	if (!storm || !std::isfinite(seconds)) {
		return;
	}
	scheduled_fade_out = -1.0;
	begin_fade_out(storm, seconds);
	update_processing(storm);
}

void SkyRadialStormNative::move_over_time(Node3D *storm, const Vector3 &world_target, double seconds, double fade_out_seconds) {
	if (!storm || !world_target.is_finite() || !std::isfinite(seconds) || !std::isfinite(fade_out_seconds)) {
		return;
	}
	move_start = storm->get_global_position();
	move_end = Vector3(world_target.x, move_start.y, world_target.z);
	move_elapsed = 0.0;
	move_seconds = MAX(seconds, 0.0);
	scheduled_fade_out = fade_out_seconds;
	if (move_seconds == 0.0) {
		storm->set_global_position(move_end);
		if (fade_out_seconds >= 0.0) {
			fade_out(storm, fade_out_seconds);
		}
	} else {
		fade_out_delay = MAX(1.0, move_seconds - MAX(fade_out_seconds, 0.0));
	}
	update_processing(storm);
}

void SkyRadialStormNative::cancel(Node3D *storm) {
	move_seconds = 0.0;
	fade_speed = 0.0;
	scheduled_fade_out = -1.0;
	update_processing(storm);
}

void SkyRadialStormNative::advance(Node3D *storm, double delta) {
	if (!storm) {
		return;
	}
	if (move_seconds > 0.0) {
		move_elapsed = MIN(move_elapsed + delta, move_seconds);
		storm->set_global_position(move_start.lerp(move_end, move_elapsed / move_seconds));
		if (move_elapsed >= move_seconds) {
			move_seconds = 0.0;
		}
	}
	if (scheduled_fade_out >= 0.0) {
		const double before_fade = MIN(delta, fade_out_delay);
		advance_fade(storm, before_fade);
		fade_out_delay -= before_fade;
		if (fade_out_delay <= 0.0) {
			begin_fade_out(storm, scheduled_fade_out);
			scheduled_fade_out = -1.0;
			advance_fade(storm, delta - before_fade);
		}
	} else {
		advance_fade(storm, delta);
	}
	update_processing(storm);
}

void SkyRadialStormNative::begin_fade_out(Node3D *storm, double seconds) {
	if (seconds <= 0.0) {
		storm->set("storm_alpha", 0.0);
		fade_speed = 0.0;
		storm->queue_free();
	} else {
		fade_speed = -1.0 / seconds;
	}
}

void SkyRadialStormNative::advance_fade(Node3D *storm, double delta) {
	if (fade_speed == 0.0) {
		return;
	}
	const double alpha = std::clamp(double(storm->get("storm_alpha")) + delta * fade_speed, 0.0, 1.0);
	storm->set("storm_alpha", alpha);
	if (fade_speed < 0.0 && alpha == 0.0) {
		fade_speed = 0.0;
		storm->queue_free();
	} else if (fade_speed > 0.0 && alpha == 1.0) {
		fade_speed = 0.0;
	}
}

DynamicSkyRadialStorm::DynamicSkyRadialStorm() {
	animation.instantiate();
}

void DynamicSkyRadialStorm::_bind_methods() {
#define BIND_STORM_PROPERTY(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyRadialStorm::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyRadialStorm::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

	BIND_STORM_PROPERTY(FLOAT, outer_radius, PROPERTY_HINT_RANGE, "0.01,40000.0,1.0,or_greater,suffix:m");
	BIND_STORM_PROPERTY(FLOAT, inner_radius_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_STORM_PROPERTY(FLOAT, storm_alpha, PROPERTY_HINT_RANGE, "0.0,1.0,0.001");

	ADD_GROUP("Distant Visuals", "");
	BIND_STORM_PROPERTY(BOOL, distant_visuals_enabled, PROPERTY_HINT_NONE, "");
	BIND_STORM_PROPERTY(FLOAT, distant_fog_strength, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_STORM_PROPERTY(FLOAT, distant_fade_range, PROPERTY_HINT_RANGE, "100.0,40000.0,10.0,or_greater,suffix:m");
	BIND_STORM_PROPERTY(FLOAT, distant_fog_scale, PROPERTY_HINT_RANGE, "0.1,3.0,0.01");
	BIND_STORM_PROPERTY(FLOAT, distant_fog_motion, PROPERTY_HINT_RANGE, "0.0,5.0,0.01");
	BIND_STORM_PROPERTY(FLOAT, obscured_lightning_rate, PROPERTY_HINT_RANGE, "0.0,4.0,0.01,suffix:events/s");
	BIND_STORM_PROPERTY(FLOAT, obscured_lightning_intensity, PROPERTY_HINT_RANGE, "0.0,3.0,0.01");

	ADD_GROUP("Distant Thunder", "");
	BIND_STORM_PROPERTY(BOOL, thunder_enabled, PROPERTY_HINT_NONE, "");
	BIND_STORM_PROPERTY(OBJECT, thunder_stream, PROPERTY_HINT_RESOURCE_TYPE, "AudioStream");
	BIND_STORM_PROPERTY(FLOAT, thunder_range, PROPERTY_HINT_RANGE, "100.0,40000.0,10.0,or_greater,suffix:m");
	BIND_STORM_PROPERTY(FLOAT, thunder_gain, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");

	ADD_GROUP("Material State", "");
	BIND_STORM_PROPERTY(BOOL, apply_material_state, PROPERTY_HINT_NONE, "");
	BIND_STORM_PROPERTY(BOOL, use_custom_material_state, PROPERTY_HINT_NONE, "");
	ClassDB::bind_method(D_METHOD("set_material_state", "value"), &DynamicSkyRadialStorm::set_material_state);
	ClassDB::bind_method(D_METHOD("get_authored_material_state"), &DynamicSkyRadialStorm::get_authored_material_state);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "material_state"), "set_material_state", "get_authored_material_state");

#undef BIND_STORM_PROPERTY

	ClassDB::bind_method(D_METHOD("get_material_state"), &DynamicSkyRadialStorm::get_material_state);
	ClassDB::bind_method(D_METHOD("get_full_weather_radius"), &DynamicSkyRadialStorm::get_full_weather_radius);
	ClassDB::bind_method(D_METHOD("get_effective_alpha"), &DynamicSkyRadialStorm::get_effective_alpha);
	ClassDB::bind_method(D_METHOD("get_precipitation_weight", "weight", "from", "target"), &DynamicSkyRadialStorm::get_precipitation_weight);
	ClassDB::bind_method(D_METHOD("get_visual_alpha"), &DynamicSkyRadialStorm::get_visual_alpha);
	ClassDB::bind_method(D_METHOD("get_thunder_strength"), &DynamicSkyRadialStorm::get_thunder_strength);
	ClassDB::bind_method(D_METHOD("trigger_obscured_flash_at", "world_position", "strength"), &DynamicSkyRadialStorm::trigger_obscured_flash_at, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("fade_in", "seconds"), &DynamicSkyRadialStorm::fade_in);
	ClassDB::bind_method(D_METHOD("fade_out", "seconds"), &DynamicSkyRadialStorm::fade_out);
	ClassDB::bind_method(D_METHOD("move_over_time", "world_target", "seconds", "fade_out_seconds"), &DynamicSkyRadialStorm::move_over_time, DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("cancel_animation"), &DynamicSkyRadialStorm::cancel_animation);
}

void DynamicSkyRadialStorm::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY:
			animation->update_processing(this);
			break;
		case NOTIFICATION_PROCESS:
			animation->advance(this, get_process_delta_time());
			break;
	}
}

void DynamicSkyRadialStorm::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == StringName("region_mode") || p_property.name == StringName("region") ||
			p_property.name == StringName("spline_path") || p_property.name == StringName("spline_height_range") ||
			p_property.name == StringName("falloff") ||
			(p_property.name == StringName("material_state") && !use_custom_material_state)) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

PackedStringArray DynamicSkyRadialStorm::_get_configuration_warnings() const {
	PackedStringArray warnings;
	if (get_weather().is_null()) {
		warnings.push_back("Assign a weather profile to the radial storm.");
	}
	if (!std::isfinite(outer_radius) || outer_radius <= 0.0) {
		warnings.push_back("Set the storm outer radius above zero.");
	}
	return warnings;
}

void DynamicSkyRadialStorm::set_outer_radius(double p_value) {
	outer_radius = p_value;
	update_configuration_warnings();
}

void DynamicSkyRadialStorm::set_inner_radius_fraction(double p_value) {
	inner_radius_fraction = std::isfinite(p_value) ? std::clamp(p_value, 0.0, 1.0) : 0.4;
}

void DynamicSkyRadialStorm::set_storm_alpha(double p_value) {
	storm_alpha = std::isfinite(p_value) ? std::clamp(p_value, 0.0, 1.0) : 0.0;
}

void DynamicSkyRadialStorm::set_use_custom_material_state(bool p_value) {
	use_custom_material_state = p_value;
	notify_property_list_changed();
}

void DynamicSkyRadialStorm::set_material_state(const Vector3 &p_value) {
	material_state = p_value.is_finite() ? p_value.clamp(Vector3(), Vector3(1, 1, 1)) : Vector3();
}

Vector3 DynamicSkyRadialStorm::get_material_state() const {
	return SkyRadialStormNative::get_material_state(get_weather(), use_custom_material_state, material_state);
}

double DynamicSkyRadialStorm::get_full_weather_radius() const {
	return SkyRadialStormNative::get_full_weather_radius(outer_radius, inner_radius_fraction);
}

double DynamicSkyRadialStorm::get_effective_alpha() const {
	return SkyRadialStormNative::get_effective_alpha(const_cast<DynamicSkyRadialStorm *>(this), get_enabled(), get_weather(), outer_radius, storm_alpha);
}

double DynamicSkyRadialStorm::get_weather_weight(const Vector3 &p_world_position) const {
	const double alpha = get_effective_alpha();
	return alpha == 0.0 ? 0.0 : SkyRadialStormNative::get_weather_weight(get_global_position(), p_world_position, outer_radius, inner_radius_fraction, alpha);
}

double DynamicSkyRadialStorm::get_precipitation_weight(double p_weight, const Dictionary &p_from, const Dictionary &p_target) const {
	return SkyRadialStormNative::get_precipitation_weight(p_weight, p_from, p_target);
}

double DynamicSkyRadialStorm::get_visual_alpha() const {
	return SkyRadialStormNative::get_visual_alpha(get_effective_alpha());
}

double DynamicSkyRadialStorm::get_thunder_strength() const {
	return SkyRadialStormNative::get_thunder_strength(get_weather());
}

bool DynamicSkyRadialStorm::trigger_obscured_flash_at(const Vector3 &p_world_position, double p_strength) {
	Node *visual = get_node_or_null(NodePath("DistantVisual"));
	return visual && bool(visual->call("flash_at", p_world_position, p_strength));
}

void DynamicSkyRadialStorm::fade_in(double p_seconds) {
	animation->fade_in(this, p_seconds);
}

void DynamicSkyRadialStorm::fade_out(double p_seconds) {
	animation->fade_out(this, p_seconds);
}

void DynamicSkyRadialStorm::move_over_time(const Vector3 &p_target, double p_seconds, double p_fade_out_seconds) {
	animation->move_over_time(this, p_target, p_seconds, p_fade_out_seconds);
}

void DynamicSkyRadialStorm::cancel_animation() {
	animation->cancel(this);
}

} // namespace dynamic_sky
