#include "sky_configuration.hpp"

#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

namespace {

constexpr const char *SCALAR_FIELDS[] = {
	"time_of_day", "day_length_seconds", "use_system_time", "latitude", "north_rotation", "cloud_drift_scale",
	"volumetric_quality", "cloud_mode", "color_mode", "day_temperature", "night_temperature", "sun_energy", "moon_energy",
	"daylight_color", "moon_light_color", "sunset_light_color", "drive_height_fog_from_weather", "day_fog_color",
	"night_fog_color", "overcast_fog_color", "dust_fog_color", "lightning_energy", "lightning_duration",
	"precipitation_surface_collision", "snow_contact_enabled", "wind_shake_enabled",
};

bool uses_split_clock(const Resource *p_configuration) {
	const Ref<Resource> astronomy = p_configuration->get("astronomy");
	const Ref<Resource> clock = p_configuration->get("clock_settings");
	if (astronomy.is_valid() || clock.is_null() || !bool(clock->get("enabled"))) {
		return false;
	}
	const double day_hours = Math::fposmod(double(clock->get("dusk_hour")) - double(clock->get("dawn_hour")), 24.0);
	return !Math::is_zero_approx(day_hours);
}

} // namespace

void SkyConfigurationNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("get_scalar_values", "configuration"), &SkyConfigurationNative::get_scalar_values);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("initialize", "configuration", "factory_weather"), &SkyConfigurationNative::initialize);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("validate_property", "configuration", "property"), &SkyConfigurationNative::validate_property);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("watch_resource", "previous", "next", "child_changed"), &SkyConfigurationNative::watch_resource);
}

TypedDictionary<StringName, Variant> SkyConfigurationNative::get_scalar_values(const Ref<Resource> &p_configuration) {
	TypedDictionary<StringName, Variant> values;
	if (p_configuration.is_valid()) {
		for (const char *name : SCALAR_FIELDS) {
			const StringName key(name);
			values[key] = p_configuration->get(key);
		}
	}
	return values;
}

void SkyConfigurationNative::initialize(const Ref<Resource> &p_configuration, const Ref<Resource> &p_factory_weather) {
	if (p_configuration.is_valid() && p_factory_weather.is_valid()) {
		p_configuration->set("start_weather", p_factory_weather->duplicate(true));
	}
}

void SkyConfigurationNative::validate_property(const Ref<Resource> &p_configuration, Dictionary p_property) {
	if (p_configuration.is_null()) {
		return;
	}
	const StringName field = p_property.get("name", StringName());
	if (should_hide_property(p_configuration.ptr(), field)) {
		p_property["usage"] = int64_t(p_property.get("usage", 0)) & ~int64_t(PROPERTY_USAGE_EDITOR);
	}
}

bool SkyConfigurationNative::should_hide_property(const Resource *p_configuration, const StringName &p_field) {
	if (p_field == StringName("time_of_day")) {
		return p_configuration->get("use_system_time");
	}
	if (p_field == StringName("day_length_seconds")) {
		return bool(p_configuration->get("use_system_time")) || uses_split_clock(p_configuration);
	}
	return p_field == StringName("start_weather_overrides") && !bool(p_configuration->get("override_start_weather"));
}

void SkyConfigurationNative::watch_resource(const Ref<Resource> &p_previous, const Ref<Resource> &p_next, const Callable &p_child_changed) {
	if (p_previous.is_valid() && p_previous->is_connected("changed", p_child_changed)) {
		p_previous->disconnect("changed", p_child_changed);
	}
	if (p_next.is_valid() && !p_next->is_connected("changed", p_child_changed)) {
		p_next->connect("changed", p_child_changed);
	}
}

void register_sky_configuration_types() {
	ClassDB::register_class<SkyConfigurationNative>();
}

} // namespace dynamic_sky
