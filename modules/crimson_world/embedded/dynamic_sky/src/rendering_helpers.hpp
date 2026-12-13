#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/typed_dictionary.hpp>

namespace dynamic_sky {

using namespace godot;
using SkyParameters = TypedDictionary<StringName, Variant>;

class DynamicSkyCloudShadowSettings : public Resource {
	GDCLASS(DynamicSkyCloudShadowSettings, Resource)

protected:
	static void _bind_methods();

public:
	DynamicSkyCloudShadowSettings();

#define CLOUD_SHADOW_SETTING(m_type, m_name, m_initial) \
	private: \
		m_type m_name = m_initial; \
	public: \
		void set_##m_name(m_type p_value) { \
			if (m_name != p_value) { \
				m_name = p_value; \
				emit_changed(); \
			} \
		} \
		m_type get_##m_name() const { return m_name; }

	CLOUD_SHADOW_SETTING(bool, enabled, false)
	CLOUD_SHADOW_SETTING(double, map_size_meters, 6000.0)
	CLOUD_SHADOW_SETTING(int64_t, resolution, 192)
	CLOUD_SHADOW_SETTING(double, updates_per_second, 10.0)
	CLOUD_SHADOW_SETTING(int64_t, samples_per_ray, 12)
	CLOUD_SHADOW_SETTING(double, shadow_strength, 1.0)

#undef CLOUD_SHADOW_SETTING
};

class DynamicSkyLookSettings : public Resource {
	GDCLASS(DynamicSkyLookSettings, Resource)

	bool override_lower_hemisphere = false;
	Color lower_hemisphere_color{ 0.0, 0.0, 0.0, 1.0 };
	Color night_sky_horizon{ 0.16, 0.24, 0.43, 1.0 };
	Color night_sky_zenith{ 0.115, 0.18, 0.34, 1.0 };
	Ref<Gradient> ambient_fog_tint_by_hour;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_override_lower_hemisphere(bool p_value);
	bool get_override_lower_hemisphere() const { return override_lower_hemisphere; }
	void set_lower_hemisphere_color(const Color &p_value);
	Color get_lower_hemisphere_color() const { return lower_hemisphere_color; }
	void set_night_sky_horizon(const Color &p_value);
	Color get_night_sky_horizon() const { return night_sky_horizon; }
	void set_night_sky_zenith(const Color &p_value);
	Color get_night_sky_zenith() const { return night_sky_zenith; }
	void set_ambient_fog_tint_by_hour(const Ref<Gradient> &p_value);
	Ref<Gradient> get_ambient_fog_tint_by_hour() const { return ambient_fog_tint_by_hour; }

	SkyParameters get_shader_parameters(double p_coverage);
	double get_lighting_brightness(double p_elevation, double p_coverage);
	Color get_lighting_color(const Color &p_color);
	Color adjust_fog_color(const Color &p_color, double p_hour, double p_elevation, double p_coverage, double p_fog = 0.0);

#define SKY_LOOK_SCALAR(m_name, m_initial) \
	private: \
		double m_name = m_initial; \
	public: \
		void set_##m_name(double p_value); \
		double get_##m_name() const { return m_name; }

	SKY_LOOK_SCALAR(sky_intensity, 1.0)
	SKY_LOOK_SCALAR(sky_contrast, 1.0)
	SKY_LOOK_SCALAR(saturation, 1.0)
	SKY_LOOK_SCALAR(skylight_energy, 1.0)
	SKY_LOOK_SCALAR(night_brightness, 1.0)
	SKY_LOOK_SCALAR(night_lighting_scale, 1.0)
	SKY_LOOK_SCALAR(extra_cloudy_night_brightness, 0.0)
	SKY_LOOK_SCALAR(night_sky_glow, 1.0)
	SKY_LOOK_SCALAR(night_sky_glow_lighting, 0.0)
	SKY_LOOK_SCALAR(fog_brightness, 1.0)
	SKY_LOOK_SCALAR(overcast_fog_brightness_day, 1.0)
	SKY_LOOK_SCALAR(overcast_fog_brightness_night, 1.0)
	SKY_LOOK_SCALAR(fog_desaturation, 0.0)
	SKY_LOOK_SCALAR(overcast_fog_desaturation, 0.0)

#undef SKY_LOOK_SCALAR
};

class SkyCloudSettingsNative : public RefCounted {
	GDCLASS(SkyCloudSettingsNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static Vector2 get_motion_wind(const Ref<Resource> &p_settings, const Vector2 &p_wind);
	static Vector3 startup_offsets(const Ref<Resource> &p_settings, bool p_allow_random, int64_t p_seed);
	static Vector2 cloud_offset_at(const Ref<Resource> &p_settings, const Vector3 &p_initial, const Vector2 &p_travel, double p_hours, bool p_wrap);
	static double formation_phase_at(const Ref<Resource> &p_settings, const Vector3 &p_initial, double p_authored, double p_seconds, double p_hours);
	static double static_yaw_at(const Ref<Resource> &p_settings, double p_authored, double p_seconds, double p_hours);
	static SkyParameters get_shader_parameters(const Ref<Resource> &p_settings);
};

class SkyLookNative : public RefCounted {
	GDCLASS(SkyLookNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static SkyParameters get_shader_parameters(const Ref<Resource> &p_settings, double p_coverage);
	static double get_lighting_brightness(const Ref<Resource> &p_settings, double p_elevation, double p_coverage);
	static Color get_lighting_color(const Ref<Resource> &p_settings, const Color &p_color);
	static Color adjust_fog_color(const Ref<Resource> &p_settings, const Color &p_color, double p_hour, double p_elevation, double p_coverage, double p_fog);
};

class SkyRainbowNative : public RefCounted {
	GDCLASS(SkyRainbowNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static double weather_target(const Ref<Resource> &p_settings, double p_rain, double p_fog);
	static double advance_strength(const Ref<Resource> &p_settings, double p_current, double p_target, double p_delta);
	static double cloud_transmission(double p_coverage, bool p_volumetric);
	static void apply_to(const Ref<Resource> &p_settings, const Ref<ShaderMaterial> &p_material, double p_moisture, double p_sun_ratio,
			double p_cloud_visibility, double p_above_clouds, double p_underwater, bool p_space);
};

class SkyCelestialSettingsNative : public RefCounted {
	GDCLASS(SkyCelestialSettingsNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static Vector3 resolve_sun_direction(const Ref<Resource> &p_settings, const Vector3 &p_base_sun);
	static Vector3 resolve_moon_direction(const Ref<Resource> &p_settings, const Vector3 &p_base_moon, const Vector3 &p_sun,
			double p_latitude, double p_north_rotation, bool p_simple_orbit);
	static double resolve_moon_phase(const Ref<Resource> &p_settings, double p_base_phase);
	static double get_moon_light_fraction(const Ref<Resource> &p_settings, double p_illuminated_fraction);
	static SkyParameters get_shader_parameters(const Ref<Resource> &p_settings, const Vector3 &p_sun, const Ref<Texture2D> &p_default_moon);
	static bool uses_star_hemispheres(const Ref<Resource> &p_settings);
};

class SkyPlanetResolverNative : public RefCounted {
	GDCLASS(SkyPlanetResolverNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static Dictionary resolve(const Array &p_planets, const Vector3 &p_sun, const Vector3 &p_moon);
};

class SkyEditorMaterialNative : public RefCounted {
	GDCLASS(SkyEditorMaterialNative, RefCounted)

	Ref<Sky> sky;
	Ref<ShaderMaterial> authored_material;
	Ref<Shader> authored_shader;
	Ref<ShaderMaterial> preview_material;
	SkyParameters authored_values;
	ObjectID rig_id;

	bool matches_authored_material() const;
	void bind_preview_to_renderer();
	SkyParameters read_authored_values() const;

protected:
	static void _bind_methods();

public:
	~SkyEditorMaterialNative() override;
	Ref<ShaderMaterial> bind(const Ref<Sky> &p_sky, const Ref<ShaderMaterial> &p_material, Node *p_rig);
	bool is_bound_to(const Ref<Sky> &p_sky, const Ref<ShaderMaterial> &p_material, Node *p_rig) const;
	SkyParameters refresh();
	void clear();
};

class DynamicSkyCloudShadows : public Node {
	GDCLASS(DynamicSkyCloudShadows, Node)

	bool enabled = false;
	double map_size_meters = 6000.0;
	int resolution = 192;
	double updates_per_second = 10.0;
	int samples_per_ray = 12;
	double shadow_strength = 1.0;

	bool native_support = false;
	bool editor_projection = false;
	Ref<ShaderMaterial> blit_material;
	Ref<Texture2D> texture;
	ObjectID sun_id;
	Ref<Texture2D> previous_texture;
	double previous_size = 0.0;
	Vector3 previous_position;
	Basis drawn_basis;
	Vector3 drawn_center;
	double drawn_size = 0.0;
	int drawn_mode = -1;
	int drawn_radial_count = 0;
	double elapsed = 0.0;

	static bool supports_projector();
	bool prepare_blit_material();
	void apply_editor_projection(DirectionalLight3D *p_sun, const Basis &p_basis, const Vector3 &p_center, double p_size);

protected:
	static void _bind_methods();

public:
	void _ready() override;
	void _exit_tree() override;
	PackedStringArray _get_configuration_warnings() const override;

	void set_enabled(bool p_enabled);
	bool get_enabled() const { return enabled; }
	void set_map_size_meters(double p_size) { map_size_meters = p_size; }
	double get_map_size_meters() const { return map_size_meters; }
	void set_resolution(int p_resolution) { resolution = p_resolution; }
	int get_resolution() const { return resolution; }
	void set_updates_per_second(double p_rate) { updates_per_second = p_rate; }
	double get_updates_per_second() const { return updates_per_second; }
	void set_samples_per_ray(int p_samples) { samples_per_ray = p_samples; }
	int get_samples_per_ray() const { return samples_per_ray; }
	void set_shadow_strength(double p_strength) { shadow_strength = p_strength; }
	double get_shadow_strength() const { return shadow_strength; }
	void request_refresh();
	bool apply_sky(DirectionalLight3D *p_sun, const Ref<ShaderMaterial> &p_material, const Vector3 &p_origin, Camera3D *p_camera, double p_delta);
	void clear_editor_projection();
	void release_projector();
};

void register_rendering_helper_types();

} // namespace dynamic_sky
