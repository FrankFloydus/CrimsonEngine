#pragma once

#include "rendering_helpers.hpp"

#include <godot_cpp/variant/typed_array.hpp>

namespace dynamic_sky {

class DynamicSkyCelestialSettings : public Resource {
	GDCLASS(DynamicSkyCelestialSettings, Resource)

public:
	enum MoonPath { CLOCK, OPPOSITE_SUN, ALIGNED_WITH_SUN, MANUAL };

private:
	bool use_default_moon_texture = true;
	bool uses_star_hemispheres() const;
	bool use_manual_sun_direction = false;
	Vector3 manual_sun_direction = Vector3(0.0, 0.7071068, -0.7071068);
	double sun_path_yaw = 0.0;
	double sun_path_pitch = 0.0;
	double sun_vertical_offset = 0.0;
	bool sun_disk_enabled = true;
	bool sun_light_enabled = true;
	double sun_disk_radius = 0.0;
	double sun_disk_softness = 0.23;
	double sun_glow_strength = 0.0;
	double sun_glow_scale = 1.0;
	Color sun_disk_tint = Color(1, 1, 1, 1);
	Ref<Gradient> sun_disk_color_curve;
	double sun_disk_intensity = 1.0;
	MoonPath moon_path = CLOCK;
	Vector3 manual_moon_direction = Vector3(0.0, 0.7071068, 0.7071068);
	double moon_orbit_offset = 0.0;
	double moon_path_yaw = 0.0;
	double moon_path_pitch = 0.0;
	double moon_vertical_offset = 0.0;
	double moon_clock_vertical_bias = 0.0;
	bool moon_disk_enabled = true;
	bool moon_light_enabled = true;
	double moon_disk_radius = 0.0;
	double moon_disk_softness = 0.04;
	bool use_manual_moon_phase = false;
	double manual_moon_phase = 0.5;
	bool render_moon_phases = true;
	double moon_phase_contrast = 1.6;
	double moon_phase_rotation = 17.0;
	double moon_dark_side_brightness = 0.005;
	double new_moon_light_brightness = 0.015;
	double moon_light_phase_power = 2.6;
	Ref<Texture2D> moon_texture;
	double moon_texture_rotation = 0.0;
	Color moon_disk_tint = Color(1, 1, 1, 1);
	double moon_day_intensity = 1.0;
	double moon_night_intensity = 1.0;
	double moon_glow_strength = 0.009;
	double moon_glow_scale = 1.0;
	double star_brightness_override = -1.0;
	Color star_tint = Color(1, 1, 1, 1);
	double star_size = 1.0;
	double star_density = 1.0;
	Ref<Texture2D> star_texture;
	int64_t star_texture_tiling = 1;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_use_manual_sun_direction(bool p_value);
	bool get_use_manual_sun_direction() const { return use_manual_sun_direction; }
	void set_manual_sun_direction(const Vector3 &p_value);
	Vector3 get_manual_sun_direction() const { return manual_sun_direction; }
	void set_sun_path_yaw(double p_value);
	double get_sun_path_yaw() const { return sun_path_yaw; }
	void set_sun_path_pitch(double p_value);
	double get_sun_path_pitch() const { return sun_path_pitch; }
	void set_sun_vertical_offset(double p_value);
	double get_sun_vertical_offset() const { return sun_vertical_offset; }
	void set_sun_disk_enabled(bool p_value);
	bool get_sun_disk_enabled() const { return sun_disk_enabled; }
	void set_sun_light_enabled(bool p_value);
	bool get_sun_light_enabled() const { return sun_light_enabled; }
	void set_sun_disk_radius(double p_value);
	double get_sun_disk_radius() const { return sun_disk_radius; }
	void set_sun_disk_softness(double p_value);
	double get_sun_disk_softness() const { return sun_disk_softness; }
	void set_sun_glow_strength(double p_value);
	double get_sun_glow_strength() const { return sun_glow_strength; }
	void set_sun_glow_scale(double p_value);
	double get_sun_glow_scale() const { return sun_glow_scale; }
	void set_sun_disk_tint(const Color &p_value);
	Color get_sun_disk_tint() const { return sun_disk_tint; }
	void set_sun_disk_color_curve(const Ref<Gradient> &p_value);
	Ref<Gradient> get_sun_disk_color_curve() const { return sun_disk_color_curve; }
	void set_sun_disk_intensity(double p_value);
	double get_sun_disk_intensity() const { return sun_disk_intensity; }
	void set_moon_path(MoonPath p_value);
	MoonPath get_moon_path() const { return moon_path; }
	void set_manual_moon_direction(const Vector3 &p_value);
	Vector3 get_manual_moon_direction() const { return manual_moon_direction; }
	void set_moon_orbit_offset(double p_value);
	double get_moon_orbit_offset() const { return moon_orbit_offset; }
	void set_moon_path_yaw(double p_value);
	double get_moon_path_yaw() const { return moon_path_yaw; }
	void set_moon_path_pitch(double p_value);
	double get_moon_path_pitch() const { return moon_path_pitch; }
	void set_moon_vertical_offset(double p_value);
	double get_moon_vertical_offset() const { return moon_vertical_offset; }
	void set_moon_clock_vertical_bias(double p_value);
	double get_moon_clock_vertical_bias() const { return moon_clock_vertical_bias; }
	void set_moon_disk_enabled(bool p_value);
	bool get_moon_disk_enabled() const { return moon_disk_enabled; }
	void set_moon_light_enabled(bool p_value);
	bool get_moon_light_enabled() const { return moon_light_enabled; }
	void set_moon_disk_radius(double p_value);
	double get_moon_disk_radius() const { return moon_disk_radius; }
	void set_moon_disk_softness(double p_value);
	double get_moon_disk_softness() const { return moon_disk_softness; }
	void set_use_manual_moon_phase(bool p_value);
	bool get_use_manual_moon_phase() const { return use_manual_moon_phase; }
	void set_manual_moon_phase(double p_value);
	double get_manual_moon_phase() const { return manual_moon_phase; }
	void set_render_moon_phases(bool p_value);
	bool get_render_moon_phases() const { return render_moon_phases; }
	void set_moon_phase_contrast(double p_value);
	double get_moon_phase_contrast() const { return moon_phase_contrast; }
	void set_moon_phase_rotation(double p_value);
	double get_moon_phase_rotation() const { return moon_phase_rotation; }
	void set_moon_dark_side_brightness(double p_value);
	double get_moon_dark_side_brightness() const { return moon_dark_side_brightness; }
	void set_new_moon_light_brightness(double p_value);
	double get_new_moon_light_brightness() const { return new_moon_light_brightness; }
	void set_moon_light_phase_power(double p_value);
	double get_moon_light_phase_power() const { return moon_light_phase_power; }
	void set_moon_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_moon_texture() const { return moon_texture; }
	void set_use_default_moon_texture(bool p_enabled);
	bool get_use_default_moon_texture() const { return use_default_moon_texture; }
	void set_moon_texture_rotation(double p_value);
	double get_moon_texture_rotation() const { return moon_texture_rotation; }
	void set_moon_disk_tint(const Color &p_value);
	Color get_moon_disk_tint() const { return moon_disk_tint; }
	void set_moon_day_intensity(double p_value);
	double get_moon_day_intensity() const { return moon_day_intensity; }
	void set_moon_night_intensity(double p_value);
	double get_moon_night_intensity() const { return moon_night_intensity; }
	void set_moon_glow_strength(double p_value);
	double get_moon_glow_strength() const { return moon_glow_strength; }
	void set_moon_glow_scale(double p_value);
	double get_moon_glow_scale() const { return moon_glow_scale; }
	void set_star_brightness_override(double p_value);
	double get_star_brightness_override() const { return star_brightness_override; }
	void set_star_tint(const Color &p_value);
	Color get_star_tint() const { return star_tint; }
	void set_star_size(double p_value);
	double get_star_size() const { return star_size; }
	void set_star_density(double p_value);
	double get_star_density() const { return star_density; }
	void set_star_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_star_texture() const { return star_texture; }
	void set_star_texture_tiling(int64_t p_value);
	int64_t get_star_texture_tiling() const { return star_texture_tiling; }

	Vector3 resolve_sun_direction(const Vector3 &p_base_sun);
	Vector3 resolve_moon_direction(const Vector3 &p_base_moon, const Vector3 &p_sun_direction, double p_latitude, double p_north_rotation, bool p_simple_orbit);
	double resolve_moon_phase(double p_base_phase);
	double get_moon_light_fraction(double p_illuminated_fraction);
	SkyParameters get_shader_parameters(const Vector3 &p_sun_direction);
};

class DynamicSkyPlanet : public Resource {
	GDCLASS(DynamicSkyPlanet, Resource)

public:
	enum Placement { MANUAL, RELATIVE };
	enum RelativeTarget { PLANET, SUN, MOON };
	static constexpr int MAX_VISIBLE_PLANETS = 4;
	static constexpr int MAX_LIGHT_SOURCES = 4;

private:
	bool enabled = true;
	StringName planet_id;
	Placement placement = MANUAL;
	double azimuth_degrees = 25.0;
	double elevation_degrees = 22.0;
	RelativeTarget relative_target = PLANET;
	StringName relative_to;
	double azimuth_offset_degrees = 15.0;
	double elevation_offset_degrees = 0.0;
	Ref<Texture2D> texture;
	double radius_degrees = 4.0;
	Color color = Color(1, 1, 1, 1);
	double texture_rotation_degrees = 0.0;
	double disk_softness = 0.04;
	double glow_strength = 0.0;
	Color glow_color = Color(1, 1, 1, 1);
	double glow_scale = 1.0;
	bool light_enabled = false;
	Color light_color = Color(1, 1, 1, 1);
	double light_energy = 0.15;
	bool light_shadows_enabled = false;
	double weather_lighting = 1.0;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_enabled(bool p_value);
	bool get_enabled() const { return enabled; }
	void set_planet_id(const StringName &p_value);
	StringName get_planet_id() const { return planet_id; }
	void set_placement(Placement p_value);
	Placement get_placement() const { return placement; }
	void set_azimuth_degrees(double p_value);
	double get_azimuth_degrees() const { return azimuth_degrees; }
	void set_elevation_degrees(double p_value);
	double get_elevation_degrees() const { return elevation_degrees; }
	void set_relative_target(RelativeTarget p_value);
	RelativeTarget get_relative_target() const { return relative_target; }
	void set_relative_to(const StringName &p_value);
	StringName get_relative_to() const { return relative_to; }
	void set_azimuth_offset_degrees(double p_value);
	double get_azimuth_offset_degrees() const { return azimuth_offset_degrees; }
	void set_elevation_offset_degrees(double p_value);
	double get_elevation_offset_degrees() const { return elevation_offset_degrees; }
	void set_texture(const Ref<Texture2D> &p_value);
	Ref<Texture2D> get_texture() const { return texture; }
	void set_radius_degrees(double p_value);
	double get_radius_degrees() const { return radius_degrees; }
	void set_color(const Color &p_value);
	Color get_color() const { return color; }
	void set_texture_rotation_degrees(double p_value);
	double get_texture_rotation_degrees() const { return texture_rotation_degrees; }
	void set_disk_softness(double p_value);
	double get_disk_softness() const { return disk_softness; }
	void set_glow_strength(double p_value);
	double get_glow_strength() const { return glow_strength; }
	void set_glow_color(const Color &p_value);
	Color get_glow_color() const { return glow_color; }
	void set_glow_scale(double p_value);
	double get_glow_scale() const { return glow_scale; }
	void set_light_enabled(bool p_value);
	bool get_light_enabled() const { return light_enabled; }
	void set_light_color(const Color &p_value);
	Color get_light_color() const { return light_color; }
	void set_light_energy(double p_value);
	double get_light_energy() const { return light_energy; }
	void set_light_shadows_enabled(bool p_value);
	bool get_light_shadows_enabled() const { return light_shadows_enabled; }
	void set_weather_lighting(double p_value);
	double get_weather_lighting() const { return weather_lighting; }

	static Dictionary resolve(const TypedArray<DynamicSkyPlanet> &p_planets, const Vector3 &p_sun_direction, const Vector3 &p_moon_direction);
};

} // namespace dynamic_sky

VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyCelestialSettings::MoonPath);
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyPlanet::Placement);
VARIANT_ENUM_CAST(dynamic_sky::DynamicSkyPlanet::RelativeTarget);
