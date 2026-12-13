#pragma once

#include <godot_cpp/classes/resource.hpp>

namespace dynamic_sky {

using namespace godot;

#define ATMOSPHERE_PROPERTY(m_type, m_name, m_initial, m_expression) \
private: \
	m_type m_name = m_initial; \
public: \
	m_type get_##m_name() const { return m_name; } \
	void set_##m_name(m_type p_value) { \
		const m_type next = m_expression; \
		if (m_name != next) { \
			m_name = next; \
			emit_changed(); \
		} \
	}

class DynamicSkyVolumetricFogSettings : public Resource {
	GDCLASS(DynamicSkyVolumetricFogSettings, Resource)

	ATMOSPHERE_PROPERTY(bool, enabled, false, p_value)
	ATMOSPHERE_PROPERTY(double, distance, 80.0, MAX(p_value, 1.0))
	ATMOSPHERE_PROPERTY(double, minimum_density, 0.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, weather_density_multiplier, 2.5, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, rain_density, 0.002, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, snow_density, 0.002, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, dust_density, 0.006, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(Color, day_albedo, Color(1, 1, 1), p_value)
	ATMOSPHERE_PROPERTY(Color, twilight_albedo, Color(1, 1, 1), p_value)
	ATMOSPHERE_PROPERTY(Color, night_albedo, Color(1, 1, 1), p_value)
	ATMOSPHERE_PROPERTY(double, anisotropy, 0.2, CLAMP(p_value, -0.9, 0.9))
	ATMOSPHERE_PROPERTY(double, sky_affect, 0.0, CLAMP(p_value, 0.0, 1.0))
	ATMOSPHERE_PROPERTY(double, sun_scattering, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, moon_scattering, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, noise_strength, 0.0, CLAMP(p_value, 0.0, 1.0))
	ATMOSPHERE_PROPERTY(double, noise_scale, 20.0, MAX(p_value, 0.1))
	ATMOSPHERE_PROPERTY(double, noise_speed, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, noise_distance, 40.0, MAX(p_value, 1.0))
	ATMOSPHERE_PROPERTY(int, noise_octaves, 3, CLAMP(p_value, 1, 4))
	ATMOSPHERE_PROPERTY(Vector3, noise_offset, Vector3(), p_value)

protected:
	static void _bind_methods();
};

class DynamicSkyInteriorAdjustments : public Resource {
	GDCLASS(DynamicSkyInteriorAdjustments, Resource)

	ATMOSPHERE_PROPERTY(bool, enabled, false, p_value)
	ATMOSPHERE_PROPERTY(uint32_t, collision_mask, 1, p_value)
	ATMOSPHERE_PROPERTY(double, probe_distance, 45.0, MAX(p_value, 1.0))
	ATMOSPHERE_PROPERTY(double, probe_interval, 0.55, MAX(p_value, 0.05))
	ATMOSPHERE_PROPERTY(double, blend_seconds, 0.35, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, fog_start_offset, 0.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, fog_density_multiplier, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, exposure_bias, 0.0, CLAMP(p_value, -12.0, 12.0))
	ATMOSPHERE_PROPERTY(double, ambient_multiplier, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, sun_multiplier, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, moon_multiplier, 1.0, MAX(p_value, 0.0))
	ATMOSPHERE_PROPERTY(double, sun_scattering_offset, 0.0, CLAMP(p_value, -8.0, 8.0))
	ATMOSPHERE_PROPERTY(double, moon_scattering_offset, 0.0, CLAMP(p_value, -8.0, 8.0))

protected:
	static void _bind_methods();
};

#undef ATMOSPHERE_PROPERTY

void register_atmosphere_settings_types();

} // namespace dynamic_sky
