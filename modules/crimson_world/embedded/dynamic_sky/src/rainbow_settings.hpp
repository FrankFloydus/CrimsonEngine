#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/shader_material.hpp>

namespace dynamic_sky {

using namespace godot;

class DynamicSkyRainbowSettings : public Resource {
	GDCLASS(DynamicSkyRainbowSettings, Resource)

	bool enabled = false;
	void set_enabled(bool p_enabled) { enabled = p_enabled; emit_changed(); }
	bool get_enabled() const { return enabled; }

#define RAINBOW_RANGE(m_name, m_initial, m_min, m_max) \
	double m_name = m_initial; \
	void set_##m_name(double p_value) { m_name = CLAMP(p_value, m_min, m_max); emit_changed(); } \
	double get_##m_name() const { return m_name; }
	RAINBOW_RANGE(max_strength, 0.2, 0.0, 1.0)
	RAINBOW_RANGE(strength_from_rain, 0.5, 0.0, 1.0)
	RAINBOW_RANGE(strength_from_fog, 0.5, 0.0, 1.0)
	RAINBOW_RANGE(strength_in_any_weather, 0.0, 0.0, 1.0)
	RAINBOW_RANGE(persistence_seconds, 100.0, 0.0, 500.0)
	RAINBOW_RANGE(primary_angle_degrees, 42.0, 35.0, 48.0)
	RAINBOW_RANGE(primary_width_degrees, 2.0, 0.5, 6.0)
	RAINBOW_RANGE(secondary_strength, 0.28, 0.0, 1.0)
	RAINBOW_RANGE(secondary_angle_degrees, 51.0, 47.0, 60.0)
	RAINBOW_RANGE(secondary_width_degrees, 2.5, 0.5, 8.0)
	RAINBOW_RANGE(mask_above_clouds, 1.0, 0.0, 1.0)
	RAINBOW_RANGE(mask_below_water, 1.0, 0.0, 1.0)
#undef RAINBOW_RANGE

protected:
	static void _bind_methods();

public:
	double weather_target(double p_rain, double p_fog);
	double advance_strength(double p_current, double p_target, double p_delta);
	double cloud_transmission(double p_coverage, bool p_volumetric) const;
	void apply_to(const Ref<ShaderMaterial> &p_material, double p_moisture, double p_sun_ratio = 1.0, double p_cloud_visibility = 1.0,
			double p_above_clouds = 0.0, double p_underwater = 0.0, bool p_space = false);
};

void register_rainbow_settings_types();

} // namespace dynamic_sky
