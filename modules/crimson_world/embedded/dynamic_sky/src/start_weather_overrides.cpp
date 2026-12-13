#include "start_weather_overrides.hpp"

#include "weather_resources.hpp"

#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {
namespace {

constexpr const char *OVERRIDE_FIELDS[] = {
	"cloud_coverage", "daylight_cloud_transport", "fog_density", "fog_height_falloff",
	"fog_start_distance", "fog_amount", "rain", "snow", "snow_coverage_limit", "dust",
	"wind", "gustiness", "lightning_rate", "sheet_lightning_rate", "temperature_offset",
	"sky_modifier", "rain_dust_wash",
};
constexpr int OVERRIDE_FIELD_COUNT = sizeof(OVERRIDE_FIELDS) / sizeof(*OVERRIDE_FIELDS);
constexpr const char *OVERRIDE_FLAG_LABELS =
		"Cloud Coverage,Daylight Cloud Transport,Fog Density,Fog Height Falloff,"
		"Fog Start Distance,Fog Amount,Rain,Snow,Snow Coverage Limit,Dust,"
		"Wind,Gustiness,Lightning Rate,Sheet Lightning Rate,Temperature Offset,"
		"Sky Modifier,Rain Dust Wash";

Array get_override_field_names() {
	Array fields;
	fields.resize(OVERRIDE_FIELD_COUNT);
	for (int index = 0; index < OVERRIDE_FIELD_COUNT; ++index) {
		fields[index] = StringName(OVERRIDE_FIELDS[index]);
	}
	return fields;
}

} // namespace

void DynamicSkyStartWeatherOverrides::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_override_fields", "mask"), &DynamicSkyStartWeatherOverrides::set_override_fields);
	ClassDB::bind_method(D_METHOD("get_override_fields"), &DynamicSkyStartWeatherOverrides::get_override_fields);
	ClassDB::bind_method(D_METHOD("initialize_from", "profile"), &DynamicSkyStartWeatherOverrides::initialize_from);
	ClassDB::bind_method(D_METHOD("resolve", "profile"), &DynamicSkyStartWeatherOverrides::resolve);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "override_fields", PROPERTY_HINT_FLAGS, OVERRIDE_FLAG_LABELS),
			"set_override_fields", "get_override_fields");
}

void DynamicSkyStartWeatherOverrides::set_override_fields(int64_t p_mask) {
	override_fields = p_mask;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyStartWeatherOverrides::initialize_from(const Ref<DynamicSkyWeather> &p_profile) {
	SkyWeatherResourcesNative::initialize_weather_overrides(this, p_profile.ptr(), get_override_field_names());
}

Ref<DynamicSkyWeather> DynamicSkyStartWeatherOverrides::resolve(const Ref<DynamicSkyWeather> &p_profile) {
	return SkyWeatherResourcesNative::resolve_weather_overrides(this, p_profile, get_override_field_names(), override_fields);
}

void DynamicSkyStartWeatherOverrides::_validate_property(PropertyInfo &p_property) const {
	if (is_module_property(p_property.name)) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
		return;
	}
	for (int index = 0; index < OVERRIDE_FIELD_COUNT; ++index) {
		if (p_property.name != StringName(OVERRIDE_FIELDS[index])) {
			continue;
		}
		if (uint64_t(override_fields) & (uint64_t(1) << index)) {
			p_property.usage |= PROPERTY_USAGE_EDITOR;
		} else {
			p_property.usage &= ~PROPERTY_USAGE_EDITOR;
		}
		return;
	}
}

void register_start_weather_override_types() {
	ClassDB::register_class<DynamicSkyStartWeatherOverrides>();
}

} // namespace dynamic_sky
