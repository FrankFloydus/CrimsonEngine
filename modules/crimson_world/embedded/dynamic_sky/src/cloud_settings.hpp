#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture3d.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

namespace dynamic_sky {

using namespace godot;

#define SKY_CLOUD_VALUE(m_type, m_name, m_default, m_set_value) \
	m_type m_name = m_default; \
	void set_##m_name(m_type p_value) { m_name = m_set_value; emit_changed(); } \
	m_type get_##m_name() const { return m_name; }

class DynamicSkyVolumetricCloudLayer : public Resource {
	GDCLASS(DynamicSkyVolumetricCloudLayer, Resource)

	SKY_CLOUD_VALUE(bool, enabled, true, p_value)
	SKY_CLOUD_VALUE(double, base_km, 2.0, MAX(p_value, 0.1))
	SKY_CLOUD_VALUE(double, thickness_km, 0.55, MAX(p_value, 0.1))
	SKY_CLOUD_VALUE(double, formation_scale, 1.15, MAX(p_value, 0.1))
	SKY_CLOUD_VALUE(double, extinction_scale, 0.60, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, formation_phase_offset, 0.28, Math::fposmod(p_value, 1.0))
	SKY_CLOUD_VALUE(bool, inherit_weather_coverage, true, p_value)
	SKY_CLOUD_VALUE(double, coverage, 0.55, CLAMP(p_value, 0.0, 1.0))

protected:
	static void _bind_methods();
};

class DynamicSkyCloudSettings : public Resource {
	GDCLASS(DynamicSkyCloudSettings, Resource)

public:
	enum MotionSource { WEATHER_WIND, MANUAL_HEADING };
	static constexpr int MAX_EXTRA_LAYERS = 4;

private:

	SKY_CLOUD_VALUE(int64_t, motion_source, WEATHER_WIND, p_value)
	SKY_CLOUD_VALUE(double, cloud_speed_scale, 1.0, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, manual_speed_mps, 4.0, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, manual_heading_degrees, 0.0, Math::fposmod(p_value, 360.0))
	SKY_CLOUD_VALUE(Vector2, starting_cloud_offset, Vector2(), p_value.is_finite() ? p_value : Vector2())
	SKY_CLOUD_VALUE(double, formation_start_phase, 0.0, Math::fposmod(p_value, 1.0))
	SKY_CLOUD_VALUE(double, formation_cycles_per_second, 0.0, p_value)
	SKY_CLOUD_VALUE(bool, randomize_starting_formation, false, p_value)
	SKY_CLOUD_VALUE(int64_t, formation_seed, 0, p_value)
	SKY_CLOUD_VALUE(bool, preview_cloud_movement, false, p_value)
	SKY_CLOUD_VALUE(Vector2, clock_drift_per_hour, Vector2(), p_value.is_finite() ? p_value : Vector2())
	SKY_CLOUD_VALUE(double, formation_cycles_per_hour, 0.0, p_value)
	SKY_CLOUD_VALUE(double, static_rotation_degrees_per_second, 0.0, p_value)
	SKY_CLOUD_VALUE(double, static_rotation_degrees_per_hour, 0.0, p_value)

	SKY_CLOUD_VALUE(bool, override_volume_shape, false, p_value)
	SKY_CLOUD_VALUE(double, cloud_base_km, 0.60, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, cloud_thickness_km, 0.70, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, cloud_extinction, 10.0, MAX(p_value, 0.0001))
	SKY_CLOUD_VALUE(Ref<Texture3D>, cloud_formation, Ref<Texture3D>(), p_value)
	SKY_CLOUD_VALUE(Ref<Texture2D>, cloud_profile, Ref<Texture2D>(), p_value)
	SKY_CLOUD_VALUE(double, cloud_formation_texture_scale, 0.75, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, cloud_formation_z_shift, 0.0, p_value)
	SKY_CLOUD_VALUE(Ref<Texture3D>, cloud_erosion_volume, Ref<Texture3D>(), p_value)
	SKY_CLOUD_VALUE(double, cloud_erosion_scale, 0.90, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, cloud_erosion_intensity, 1.20, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, cloud_high_frequency_amount, 0.24, CLAMP(p_value, 0.0, 1.0))
	SKY_CLOUD_VALUE(double, cloud_macro_variation, 0.16, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, cloud_macro_scale, 1.30, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, cloud_clear_base_variation, 0.10, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, cloud_overcast_base_variation, 0.80, MAX(p_value, 0.0))

	SKY_CLOUD_VALUE(bool, override_2d_shape, false, p_value)
	SKY_CLOUD_VALUE(Ref<Texture2D>, dynamic_2d_cloud_map, Ref<Texture2D>(), p_value)
	SKY_CLOUD_VALUE(double, dynamic_2d_base_km, 1.25, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, dynamic_2d_scale, 1.25, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(Vector2, dynamic_2d_pattern_phase, Vector2(0.12, 0.756), p_value)
	SKY_CLOUD_VALUE(double, dynamic_2d_opacity, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_CLOUD_VALUE(double, dynamic_2d_upper_separation_km, 1.60, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, dynamic_2d_upper_opacity, 0.24, CLAMP(p_value, 0.0, 1.0))
	SKY_CLOUD_VALUE(double, dynamic_2d_lower_edge_softness, 1.0, MAX(p_value, 0.05))
	SKY_CLOUD_VALUE(double, dynamic_2d_upper_edge_softness, 1.0, MAX(p_value, 0.05))
	SKY_CLOUD_VALUE(double, dynamic_2d_horizon_softness, 1.0, MAX(p_value, 0.05))
	SKY_CLOUD_VALUE(double, dynamic_2d_horizon_density, 1.0, MAX(p_value, 0.0))
	SKY_CLOUD_VALUE(double, dynamic_2d_zenith_density, 1.0, MAX(p_value, 0.0))

	SKY_CLOUD_VALUE(bool, override_static_shape, false, p_value)
	SKY_CLOUD_VALUE(Ref<Texture2D>, static_cloud_dome_map, Ref<Texture2D>(), p_value)
	SKY_CLOUD_VALUE(double, static_cloud_yaw_degrees, 0.0, p_value)
	SKY_CLOUD_VALUE(double, static_cloud_altitude_km, 1.25, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, static_cloud_scale, 1.0, MAX(p_value, 0.01))
	SKY_CLOUD_VALUE(double, static_cloud_opacity, 1.0, CLAMP(p_value, 0.0, 1.0))
	SKY_CLOUD_VALUE(Ref<Texture2D>, static_overcast_texture, Ref<Texture2D>(), p_value)
	SKY_CLOUD_VALUE(double, static_overcast_strength, 1.0, CLAMP(p_value, 0.0, 1.0))

	SKY_CLOUD_VALUE(bool, override_wisps, false, p_value)
	SKY_CLOUD_VALUE(Ref<Texture2D>, clear_wisp_texture, Ref<Texture2D>(), p_value)
	SKY_CLOUD_VALUE(Ref<Texture2D>, dynamic_2d_wisp_texture, Ref<Texture2D>(), p_value)
	SKY_CLOUD_VALUE(double, clear_wisp_amount, 0.22, CLAMP(p_value, 0.0, 0.5))

	SKY_CLOUD_VALUE(bool, override_cloud_tints, false, p_value)
	SKY_CLOUD_VALUE(Color, cloud_light, Color(0.93, 0.95, 0.98), p_value)
	SKY_CLOUD_VALUE(Color, cloud_shadow, Color(0.34, 0.40, 0.48), p_value)
	SKY_CLOUD_VALUE(bool, override_cloud_fill, false, p_value)
	SKY_CLOUD_VALUE(Color, cloud_fill_day, Color(1, 1, 1, 1), p_value)
	SKY_CLOUD_VALUE(Color, cloud_fill_twilight, Color(1, 1, 1, 1), p_value)
	SKY_CLOUD_VALUE(Color, cloud_fill_night, Color(1, 1, 1, 1), p_value)

	TypedArray<DynamicSkyVolumetricCloudLayer> additional_layers;
	void set_additional_layers(const TypedArray<DynamicSkyVolumetricCloudLayer> &p_layers);
	TypedArray<DynamicSkyVolumetricCloudLayer> get_additional_layers() const { return additional_layers; }

protected:
	static void _bind_methods();

public:
	Vector2 get_motion_wind(const Vector2 &p_wind);
	Vector3 startup_offsets(bool p_allow_random = true, int64_t p_seed = 0);
	Vector2 cloud_offset_at(const Vector3 &p_initial, const Vector2 &p_travel, double p_hours, bool p_wrap = true);
	double formation_phase_at(const Vector3 &p_initial, double p_authored, double p_seconds, double p_hours);
	double static_yaw_at(double p_authored, double p_seconds, double p_hours);
	TypedDictionary<StringName, Variant> get_shader_parameters();
};

#undef SKY_CLOUD_VALUE

void register_cloud_settings_types();

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyCloudSettings::MotionSource);
