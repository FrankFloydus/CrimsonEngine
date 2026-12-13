#include "rainbow_settings.hpp"
#include "rendering_helpers.hpp"

#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

void DynamicSkyRainbowSettings::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DynamicSkyRainbowSettings::set_enabled);
	ClassDB::bind_method(D_METHOD("get_enabled"), &DynamicSkyRainbowSettings::get_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "get_enabled");
#define BIND_RAINBOW_RANGE(m_name, m_bounds) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyRainbowSettings::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyRainbowSettings::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, #m_name, PROPERTY_HINT_RANGE, m_bounds), "set_" #m_name, "get_" #m_name)
	BIND_RAINBOW_RANGE(max_strength, "0,1,0.01");
	BIND_RAINBOW_RANGE(strength_from_rain, "0,1,0.01");
	BIND_RAINBOW_RANGE(strength_from_fog, "0,1,0.01");
	BIND_RAINBOW_RANGE(strength_in_any_weather, "0,1,0.01");
	BIND_RAINBOW_RANGE(persistence_seconds, "0,500,1,suffix:s");
	BIND_RAINBOW_RANGE(primary_angle_degrees, "35,48,0.1,degrees");
	BIND_RAINBOW_RANGE(primary_width_degrees, "0.5,6,0.1,degrees");
	BIND_RAINBOW_RANGE(secondary_strength, "0,1,0.01");
	BIND_RAINBOW_RANGE(secondary_angle_degrees, "47,60,0.1,degrees");
	BIND_RAINBOW_RANGE(secondary_width_degrees, "0.5,8,0.1,degrees");
	BIND_RAINBOW_RANGE(mask_above_clouds, "0,1,0.01");
	BIND_RAINBOW_RANGE(mask_below_water, "0,1,0.01");
#undef BIND_RAINBOW_RANGE
	ClassDB::bind_method(D_METHOD("weather_target", "rain", "fog_amount"), &DynamicSkyRainbowSettings::weather_target);
	ClassDB::bind_method(D_METHOD("advance_strength", "current", "target", "delta"), &DynamicSkyRainbowSettings::advance_strength);
	ClassDB::bind_method(D_METHOD("cloud_transmission", "cloud_coverage", "volumetric"), &DynamicSkyRainbowSettings::cloud_transmission);
	ClassDB::bind_method(D_METHOD("apply_to", "material", "moisture", "sun_intensity_ratio", "cloud_visibility", "above_clouds", "underwater", "space_mode"),
			&DynamicSkyRainbowSettings::apply_to, DEFVAL(1.0), DEFVAL(1.0), DEFVAL(0.0), DEFVAL(0.0), DEFVAL(false));
}

double DynamicSkyRainbowSettings::weather_target(double p_rain, double p_fog) {
	return SkyRainbowNative::weather_target(Ref<Resource>(this), p_rain, p_fog);
}

double DynamicSkyRainbowSettings::advance_strength(double p_current, double p_target, double p_delta) {
	return SkyRainbowNative::advance_strength(Ref<Resource>(this), p_current, p_target, p_delta);
}

double DynamicSkyRainbowSettings::cloud_transmission(double p_coverage, bool p_volumetric) const {
	return SkyRainbowNative::cloud_transmission(p_coverage, p_volumetric);
}

void DynamicSkyRainbowSettings::apply_to(const Ref<ShaderMaterial> &p_material, double p_moisture, double p_sun_ratio,
		double p_cloud_visibility, double p_above_clouds, double p_underwater, bool p_space) {
	SkyRainbowNative::apply_to(Ref<Resource>(this), p_material, p_moisture, p_sun_ratio, p_cloud_visibility, p_above_clouds, p_underwater, p_space);
}

void register_rainbow_settings_types() {
	ClassDB::register_internal_class<SkyRainbowNative>();
	ClassDB::register_class<DynamicSkyRainbowSettings>();
}

} // namespace dynamic_sky
