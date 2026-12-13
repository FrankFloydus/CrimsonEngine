#include "celestial_resources.hpp"

#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

namespace {

constexpr const char *DEFAULT_MOON_TEXTURE_PATH = "res://addons/dynamic_sky/rendering/moon_A.png";

Ref<Texture2D> default_moon_texture() {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (!loader || !loader->exists(DEFAULT_MOON_TEXTURE_PATH, "Texture2D")) {
		return {};
	}
	return loader->load(DEFAULT_MOON_TEXTURE_PATH, "Texture2D");
}

enum MoonPath { CLOCK, OPPOSITE_SUN, ALIGNED_WITH_SUN, MANUAL };
const Vector3 UP(0.0, 1.0, 0.0);
const Vector3 RIGHT(1.0, 0.0, 0.0);
const Vector3 FORWARD(0.0, 0.0, -1.0);

Vector3 manual_direction(const Vector3 &p_direction, const Vector3 &p_fallback) {
	return p_direction.is_finite() && !p_direction.is_zero_approx() ? p_direction.normalized() : p_fallback;
}

Vector3 adjust_path(Vector3 p_direction, double p_yaw, double p_pitch, double p_vertical_offset) {
	if (!Math::is_zero_approx(p_pitch)) {
		p_direction = p_direction.rotated(RIGHT, Math::deg_to_rad(p_pitch));
	}
	if (!Math::is_zero_approx(p_yaw)) {
		p_direction = p_direction.rotated(UP, Math::deg_to_rad(p_yaw));
	}
	if (Math::is_zero_approx(p_vertical_offset)) {
		return p_direction;
	}
	const double elevation = Math::clamp(Math::asin(Math::clamp(double(p_direction.y), -1.0, 1.0)) +
			Math::deg_to_rad(p_vertical_offset), -0.5 * Math::PI, 0.5 * Math::PI);
	Vector3 bearing = Vector3(p_direction.x, 0.0, p_direction.z).normalized();
	if (bearing.is_zero_approx()) {
		bearing = FORWARD.rotated(UP, Math::deg_to_rad(p_yaw));
	}
	return bearing * Math::cos(elevation) + UP * Math::sin(elevation);
}

} // namespace

void DynamicSkyCelestialSettings::_bind_methods() {
	BIND_ENUM_CONSTANT(CLOCK);
	BIND_ENUM_CONSTANT(OPPOSITE_SUN);
	BIND_ENUM_CONSTANT(ALIGNED_WITH_SUN);
	BIND_ENUM_CONSTANT(MANUAL);

	ADD_GROUP("Sun Path", "");
	ClassDB::bind_method(D_METHOD("set_use_manual_sun_direction", "value"), &DynamicSkyCelestialSettings::set_use_manual_sun_direction);
	ClassDB::bind_method(D_METHOD("get_use_manual_sun_direction"), &DynamicSkyCelestialSettings::get_use_manual_sun_direction);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_manual_sun_direction", PROPERTY_HINT_NONE, ""), "set_use_manual_sun_direction", "get_use_manual_sun_direction");

	ClassDB::bind_method(D_METHOD("set_manual_sun_direction", "value"), &DynamicSkyCelestialSettings::set_manual_sun_direction);
	ClassDB::bind_method(D_METHOD("get_manual_sun_direction"), &DynamicSkyCelestialSettings::get_manual_sun_direction);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "manual_sun_direction", PROPERTY_HINT_NONE, ""), "set_manual_sun_direction", "get_manual_sun_direction");

	ClassDB::bind_method(D_METHOD("set_sun_path_yaw", "value"), &DynamicSkyCelestialSettings::set_sun_path_yaw);
	ClassDB::bind_method(D_METHOD("get_sun_path_yaw"), &DynamicSkyCelestialSettings::get_sun_path_yaw);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_path_yaw", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_sun_path_yaw", "get_sun_path_yaw");

	ClassDB::bind_method(D_METHOD("set_sun_path_pitch", "value"), &DynamicSkyCelestialSettings::set_sun_path_pitch);
	ClassDB::bind_method(D_METHOD("get_sun_path_pitch"), &DynamicSkyCelestialSettings::get_sun_path_pitch);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_path_pitch", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_sun_path_pitch", "get_sun_path_pitch");

	ClassDB::bind_method(D_METHOD("set_sun_vertical_offset", "value"), &DynamicSkyCelestialSettings::set_sun_vertical_offset);
	ClassDB::bind_method(D_METHOD("get_sun_vertical_offset"), &DynamicSkyCelestialSettings::get_sun_vertical_offset);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_vertical_offset", PROPERTY_HINT_RANGE, "-90.0,90.0,0.1,degrees"), "set_sun_vertical_offset", "get_sun_vertical_offset");

	ADD_GROUP("Sun Appearance", "");
	ClassDB::bind_method(D_METHOD("set_sun_disk_enabled", "value"), &DynamicSkyCelestialSettings::set_sun_disk_enabled);
	ClassDB::bind_method(D_METHOD("get_sun_disk_enabled"), &DynamicSkyCelestialSettings::get_sun_disk_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "sun_disk_enabled", PROPERTY_HINT_NONE, ""), "set_sun_disk_enabled", "get_sun_disk_enabled");

	ClassDB::bind_method(D_METHOD("set_sun_light_enabled", "value"), &DynamicSkyCelestialSettings::set_sun_light_enabled);
	ClassDB::bind_method(D_METHOD("get_sun_light_enabled"), &DynamicSkyCelestialSettings::get_sun_light_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "sun_light_enabled", PROPERTY_HINT_NONE, ""), "set_sun_light_enabled", "get_sun_light_enabled");

	ClassDB::bind_method(D_METHOD("set_sun_disk_radius", "value"), &DynamicSkyCelestialSettings::set_sun_disk_radius);
	ClassDB::bind_method(D_METHOD("get_sun_disk_radius"), &DynamicSkyCelestialSettings::get_sun_disk_radius);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_disk_radius", PROPERTY_HINT_RANGE, "0.0,12.0,0.01,degrees"), "set_sun_disk_radius", "get_sun_disk_radius");

	ClassDB::bind_method(D_METHOD("set_sun_disk_softness", "value"), &DynamicSkyCelestialSettings::set_sun_disk_softness);
	ClassDB::bind_method(D_METHOD("get_sun_disk_softness"), &DynamicSkyCelestialSettings::get_sun_disk_softness);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_disk_softness", PROPERTY_HINT_RANGE, "0.0,0.75,0.01"), "set_sun_disk_softness", "get_sun_disk_softness");

	ClassDB::bind_method(D_METHOD("set_sun_glow_strength", "value"), &DynamicSkyCelestialSettings::set_sun_glow_strength);
	ClassDB::bind_method(D_METHOD("get_sun_glow_strength"), &DynamicSkyCelestialSettings::get_sun_glow_strength);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_glow_strength", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,or_greater"), "set_sun_glow_strength", "get_sun_glow_strength");

	ClassDB::bind_method(D_METHOD("set_sun_glow_scale", "value"), &DynamicSkyCelestialSettings::set_sun_glow_scale);
	ClassDB::bind_method(D_METHOD("get_sun_glow_scale"), &DynamicSkyCelestialSettings::get_sun_glow_scale);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_glow_scale", PROPERTY_HINT_RANGE, "0.1,8.0,0.01"), "set_sun_glow_scale", "get_sun_glow_scale");

	ClassDB::bind_method(D_METHOD("set_sun_disk_tint", "value"), &DynamicSkyCelestialSettings::set_sun_disk_tint);
	ClassDB::bind_method(D_METHOD("get_sun_disk_tint"), &DynamicSkyCelestialSettings::get_sun_disk_tint);
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "sun_disk_tint", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_sun_disk_tint", "get_sun_disk_tint");

	ClassDB::bind_method(D_METHOD("set_sun_disk_color_curve", "value"), &DynamicSkyCelestialSettings::set_sun_disk_color_curve);
	ClassDB::bind_method(D_METHOD("get_sun_disk_color_curve"), &DynamicSkyCelestialSettings::get_sun_disk_color_curve);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sun_disk_color_curve", PROPERTY_HINT_RESOURCE_TYPE, "Gradient"), "set_sun_disk_color_curve", "get_sun_disk_color_curve");

	ClassDB::bind_method(D_METHOD("set_sun_disk_intensity", "value"), &DynamicSkyCelestialSettings::set_sun_disk_intensity);
	ClassDB::bind_method(D_METHOD("get_sun_disk_intensity"), &DynamicSkyCelestialSettings::get_sun_disk_intensity);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_disk_intensity", PROPERTY_HINT_RANGE, "0.0,8.0,0.01,or_greater"), "set_sun_disk_intensity", "get_sun_disk_intensity");

	ADD_GROUP("Moon Path", "");
	ClassDB::bind_method(D_METHOD("set_moon_path", "value"), &DynamicSkyCelestialSettings::set_moon_path);
	ClassDB::bind_method(D_METHOD("get_moon_path"), &DynamicSkyCelestialSettings::get_moon_path);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "moon_path", PROPERTY_HINT_ENUM, "Clock,Opposite Sun,Aligned With Sun,Manual", PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_CLASS_IS_ENUM, "DynamicSkyCelestialSettings.MoonPath"), "set_moon_path", "get_moon_path");

	ClassDB::bind_method(D_METHOD("set_manual_moon_direction", "value"), &DynamicSkyCelestialSettings::set_manual_moon_direction);
	ClassDB::bind_method(D_METHOD("get_manual_moon_direction"), &DynamicSkyCelestialSettings::get_manual_moon_direction);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "manual_moon_direction", PROPERTY_HINT_NONE, ""), "set_manual_moon_direction", "get_manual_moon_direction");

	ClassDB::bind_method(D_METHOD("set_moon_orbit_offset", "value"), &DynamicSkyCelestialSettings::set_moon_orbit_offset);
	ClassDB::bind_method(D_METHOD("get_moon_orbit_offset"), &DynamicSkyCelestialSettings::get_moon_orbit_offset);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_orbit_offset", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_moon_orbit_offset", "get_moon_orbit_offset");

	ClassDB::bind_method(D_METHOD("set_moon_path_yaw", "value"), &DynamicSkyCelestialSettings::set_moon_path_yaw);
	ClassDB::bind_method(D_METHOD("get_moon_path_yaw"), &DynamicSkyCelestialSettings::get_moon_path_yaw);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_path_yaw", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_moon_path_yaw", "get_moon_path_yaw");

	ClassDB::bind_method(D_METHOD("set_moon_path_pitch", "value"), &DynamicSkyCelestialSettings::set_moon_path_pitch);
	ClassDB::bind_method(D_METHOD("get_moon_path_pitch"), &DynamicSkyCelestialSettings::get_moon_path_pitch);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_path_pitch", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_moon_path_pitch", "get_moon_path_pitch");

	ClassDB::bind_method(D_METHOD("set_moon_vertical_offset", "value"), &DynamicSkyCelestialSettings::set_moon_vertical_offset);
	ClassDB::bind_method(D_METHOD("get_moon_vertical_offset"), &DynamicSkyCelestialSettings::get_moon_vertical_offset);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_vertical_offset", PROPERTY_HINT_RANGE, "-90.0,90.0,0.1,degrees"), "set_moon_vertical_offset", "get_moon_vertical_offset");

	ClassDB::bind_method(D_METHOD("set_moon_clock_vertical_bias", "value"), &DynamicSkyCelestialSettings::set_moon_clock_vertical_bias);
	ClassDB::bind_method(D_METHOD("get_moon_clock_vertical_bias"), &DynamicSkyCelestialSettings::get_moon_clock_vertical_bias);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_clock_vertical_bias", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE), "set_moon_clock_vertical_bias", "get_moon_clock_vertical_bias");

	ADD_GROUP("Moon Appearance", "");
	ClassDB::bind_method(D_METHOD("set_moon_disk_enabled", "value"), &DynamicSkyCelestialSettings::set_moon_disk_enabled);
	ClassDB::bind_method(D_METHOD("get_moon_disk_enabled"), &DynamicSkyCelestialSettings::get_moon_disk_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "moon_disk_enabled", PROPERTY_HINT_NONE, ""), "set_moon_disk_enabled", "get_moon_disk_enabled");

	ClassDB::bind_method(D_METHOD("set_moon_light_enabled", "value"), &DynamicSkyCelestialSettings::set_moon_light_enabled);
	ClassDB::bind_method(D_METHOD("get_moon_light_enabled"), &DynamicSkyCelestialSettings::get_moon_light_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "moon_light_enabled", PROPERTY_HINT_NONE, ""), "set_moon_light_enabled", "get_moon_light_enabled");

	ClassDB::bind_method(D_METHOD("set_moon_disk_radius", "value"), &DynamicSkyCelestialSettings::set_moon_disk_radius);
	ClassDB::bind_method(D_METHOD("get_moon_disk_radius"), &DynamicSkyCelestialSettings::get_moon_disk_radius);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_disk_radius", PROPERTY_HINT_RANGE, "0.0,12.0,0.01,degrees"), "set_moon_disk_radius", "get_moon_disk_radius");

	ClassDB::bind_method(D_METHOD("set_moon_disk_softness", "value"), &DynamicSkyCelestialSettings::set_moon_disk_softness);
	ClassDB::bind_method(D_METHOD("get_moon_disk_softness"), &DynamicSkyCelestialSettings::get_moon_disk_softness);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_disk_softness", PROPERTY_HINT_RANGE, "0.0,0.75,0.01"), "set_moon_disk_softness", "get_moon_disk_softness");

	ClassDB::bind_method(D_METHOD("set_use_manual_moon_phase", "value"), &DynamicSkyCelestialSettings::set_use_manual_moon_phase);
	ClassDB::bind_method(D_METHOD("get_use_manual_moon_phase"), &DynamicSkyCelestialSettings::get_use_manual_moon_phase);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_manual_moon_phase", PROPERTY_HINT_NONE, ""), "set_use_manual_moon_phase", "get_use_manual_moon_phase");

	ClassDB::bind_method(D_METHOD("set_manual_moon_phase", "value"), &DynamicSkyCelestialSettings::set_manual_moon_phase);
	ClassDB::bind_method(D_METHOD("get_manual_moon_phase"), &DynamicSkyCelestialSettings::get_manual_moon_phase);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "manual_moon_phase", PROPERTY_HINT_RANGE, "0.0,1.0,0.01"), "set_manual_moon_phase", "get_manual_moon_phase");

	ClassDB::bind_method(D_METHOD("set_render_moon_phases", "value"), &DynamicSkyCelestialSettings::set_render_moon_phases);
	ClassDB::bind_method(D_METHOD("get_render_moon_phases"), &DynamicSkyCelestialSettings::get_render_moon_phases);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "render_moon_phases", PROPERTY_HINT_NONE, ""), "set_render_moon_phases", "get_render_moon_phases");

	ClassDB::bind_method(D_METHOD("set_moon_phase_contrast", "value"), &DynamicSkyCelestialSettings::set_moon_phase_contrast);
	ClassDB::bind_method(D_METHOD("get_moon_phase_contrast"), &DynamicSkyCelestialSettings::get_moon_phase_contrast);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_phase_contrast", PROPERTY_HINT_RANGE, "0.1,8.0,0.01"), "set_moon_phase_contrast", "get_moon_phase_contrast");

	ClassDB::bind_method(D_METHOD("set_moon_phase_rotation", "value"), &DynamicSkyCelestialSettings::set_moon_phase_rotation);
	ClassDB::bind_method(D_METHOD("get_moon_phase_rotation"), &DynamicSkyCelestialSettings::get_moon_phase_rotation);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_phase_rotation", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_moon_phase_rotation", "get_moon_phase_rotation");

	ClassDB::bind_method(D_METHOD("set_moon_dark_side_brightness", "value"), &DynamicSkyCelestialSettings::set_moon_dark_side_brightness);
	ClassDB::bind_method(D_METHOD("get_moon_dark_side_brightness"), &DynamicSkyCelestialSettings::get_moon_dark_side_brightness);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_dark_side_brightness", PROPERTY_HINT_RANGE, "0.0,1.0,0.001"), "set_moon_dark_side_brightness", "get_moon_dark_side_brightness");

	ClassDB::bind_method(D_METHOD("set_new_moon_light_brightness", "value"), &DynamicSkyCelestialSettings::set_new_moon_light_brightness);
	ClassDB::bind_method(D_METHOD("get_new_moon_light_brightness"), &DynamicSkyCelestialSettings::get_new_moon_light_brightness);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "new_moon_light_brightness", PROPERTY_HINT_RANGE, "0.0,1.0,0.001"), "set_new_moon_light_brightness", "get_new_moon_light_brightness");

	ClassDB::bind_method(D_METHOD("set_moon_light_phase_power", "value"), &DynamicSkyCelestialSettings::set_moon_light_phase_power);
	ClassDB::bind_method(D_METHOD("get_moon_light_phase_power"), &DynamicSkyCelestialSettings::get_moon_light_phase_power);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_light_phase_power", PROPERTY_HINT_RANGE, "0.1,8.0,0.01"), "set_moon_light_phase_power", "get_moon_light_phase_power");

	ClassDB::bind_method(D_METHOD("set_moon_texture", "value"), &DynamicSkyCelestialSettings::set_moon_texture);
	ClassDB::bind_method(D_METHOD("get_moon_texture"), &DynamicSkyCelestialSettings::get_moon_texture);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "moon_texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_moon_texture", "get_moon_texture");
	ClassDB::bind_method(D_METHOD("set_use_default_moon_texture", "enabled"), &DynamicSkyCelestialSettings::set_use_default_moon_texture);
	ClassDB::bind_method(D_METHOD("get_use_default_moon_texture"), &DynamicSkyCelestialSettings::get_use_default_moon_texture);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_default_moon_texture", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE),
			"set_use_default_moon_texture", "get_use_default_moon_texture");

	ClassDB::bind_method(D_METHOD("set_moon_texture_rotation", "value"), &DynamicSkyCelestialSettings::set_moon_texture_rotation);
	ClassDB::bind_method(D_METHOD("get_moon_texture_rotation"), &DynamicSkyCelestialSettings::get_moon_texture_rotation);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_texture_rotation", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_moon_texture_rotation", "get_moon_texture_rotation");

	ClassDB::bind_method(D_METHOD("set_moon_disk_tint", "value"), &DynamicSkyCelestialSettings::set_moon_disk_tint);
	ClassDB::bind_method(D_METHOD("get_moon_disk_tint"), &DynamicSkyCelestialSettings::get_moon_disk_tint);
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "moon_disk_tint", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_moon_disk_tint", "get_moon_disk_tint");

	ClassDB::bind_method(D_METHOD("set_moon_day_intensity", "value"), &DynamicSkyCelestialSettings::set_moon_day_intensity);
	ClassDB::bind_method(D_METHOD("get_moon_day_intensity"), &DynamicSkyCelestialSettings::get_moon_day_intensity);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_day_intensity", PROPERTY_HINT_RANGE, "0.0,8.0,0.01,or_greater"), "set_moon_day_intensity", "get_moon_day_intensity");

	ClassDB::bind_method(D_METHOD("set_moon_night_intensity", "value"), &DynamicSkyCelestialSettings::set_moon_night_intensity);
	ClassDB::bind_method(D_METHOD("get_moon_night_intensity"), &DynamicSkyCelestialSettings::get_moon_night_intensity);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_night_intensity", PROPERTY_HINT_RANGE, "0.0,8.0,0.01,or_greater"), "set_moon_night_intensity", "get_moon_night_intensity");

	ClassDB::bind_method(D_METHOD("set_moon_glow_strength", "value"), &DynamicSkyCelestialSettings::set_moon_glow_strength);
	ClassDB::bind_method(D_METHOD("get_moon_glow_strength"), &DynamicSkyCelestialSettings::get_moon_glow_strength);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_glow_strength", PROPERTY_HINT_RANGE, "0.0,1.0,0.001,or_greater"), "set_moon_glow_strength", "get_moon_glow_strength");

	ClassDB::bind_method(D_METHOD("set_moon_glow_scale", "value"), &DynamicSkyCelestialSettings::set_moon_glow_scale);
	ClassDB::bind_method(D_METHOD("get_moon_glow_scale"), &DynamicSkyCelestialSettings::get_moon_glow_scale);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moon_glow_scale", PROPERTY_HINT_RANGE, "0.1,8.0,0.01"), "set_moon_glow_scale", "get_moon_glow_scale");

	ADD_GROUP("Stars", "");
	ClassDB::bind_method(D_METHOD("set_star_brightness_override", "value"), &DynamicSkyCelestialSettings::set_star_brightness_override);
	ClassDB::bind_method(D_METHOD("get_star_brightness_override"), &DynamicSkyCelestialSettings::get_star_brightness_override);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "star_brightness_override", PROPERTY_HINT_RANGE, "-1.0,4.0,0.05,or_greater"), "set_star_brightness_override", "get_star_brightness_override");

	ClassDB::bind_method(D_METHOD("set_star_tint", "value"), &DynamicSkyCelestialSettings::set_star_tint);
	ClassDB::bind_method(D_METHOD("get_star_tint"), &DynamicSkyCelestialSettings::get_star_tint);
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "star_tint", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_star_tint", "get_star_tint");

	ClassDB::bind_method(D_METHOD("set_star_size", "value"), &DynamicSkyCelestialSettings::set_star_size);
	ClassDB::bind_method(D_METHOD("get_star_size"), &DynamicSkyCelestialSettings::get_star_size);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "star_size", PROPERTY_HINT_RANGE, "0.1,2.0,0.01"), "set_star_size", "get_star_size");

	ClassDB::bind_method(D_METHOD("set_star_density", "value"), &DynamicSkyCelestialSettings::set_star_density);
	ClassDB::bind_method(D_METHOD("get_star_density"), &DynamicSkyCelestialSettings::get_star_density);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "star_density", PROPERTY_HINT_RANGE, "0.0,6.0,0.05"), "set_star_density", "get_star_density");

	ClassDB::bind_method(D_METHOD("set_star_texture", "value"), &DynamicSkyCelestialSettings::set_star_texture);
	ClassDB::bind_method(D_METHOD("get_star_texture"), &DynamicSkyCelestialSettings::get_star_texture);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "star_texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_star_texture", "get_star_texture");

	ClassDB::bind_method(D_METHOD("set_star_texture_tiling", "value"), &DynamicSkyCelestialSettings::set_star_texture_tiling);
	ClassDB::bind_method(D_METHOD("get_star_texture_tiling"), &DynamicSkyCelestialSettings::get_star_texture_tiling);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "star_texture_tiling", PROPERTY_HINT_RANGE, "1,8,1"), "set_star_texture_tiling", "get_star_texture_tiling");

	ClassDB::bind_method(D_METHOD("resolve_sun_direction", "base_sun"), &DynamicSkyCelestialSettings::resolve_sun_direction);
	ClassDB::bind_method(D_METHOD("resolve_moon_direction", "base_moon", "sun_direction", "latitude", "north_rotation", "simple_orbit"), &DynamicSkyCelestialSettings::resolve_moon_direction);
	ClassDB::bind_method(D_METHOD("resolve_moon_phase", "base_phase"), &DynamicSkyCelestialSettings::resolve_moon_phase);
	ClassDB::bind_method(D_METHOD("get_moon_light_fraction", "illuminated_fraction"), &DynamicSkyCelestialSettings::get_moon_light_fraction);
	ClassDB::bind_method(D_METHOD("get_shader_parameters", "sun_direction"), &DynamicSkyCelestialSettings::get_shader_parameters);
}

void DynamicSkyCelestialSettings::_validate_property(PropertyInfo &p_property) const {
	const StringName &name = p_property.name;
	if ((!use_manual_sun_direction && name == StringName("manual_sun_direction")) ||
			(moon_path != MANUAL && name == StringName("manual_moon_direction")) ||
			(!use_manual_moon_phase && name == StringName("manual_moon_phase")) ||
			(star_texture.is_valid() && (name == StringName("star_size") || name == StringName("star_density"))) ||
			(name == StringName("star_texture_tiling") && (star_texture.is_null() || uses_star_hemispheres()))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

bool DynamicSkyCelestialSettings::uses_star_hemispheres() const {
	return star_texture.is_valid() &&
			StringName(star_texture->get_meta("dynamic_sky_star_projection", StringName())) == StringName("hemispheres_equal_area");
}

void DynamicSkyCelestialSettings::set_use_manual_sun_direction(bool p_value) {
	use_manual_sun_direction = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyCelestialSettings::set_manual_sun_direction(const Vector3 &p_value) {
	manual_sun_direction = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_path_yaw(double p_value) {
	sun_path_yaw = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_path_pitch(double p_value) {
	sun_path_pitch = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_vertical_offset(double p_value) {
	sun_vertical_offset = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_disk_enabled(bool p_value) {
	sun_disk_enabled = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_light_enabled(bool p_value) {
	sun_light_enabled = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_disk_radius(double p_value) {
	sun_disk_radius = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_disk_softness(double p_value) {
	sun_disk_softness = CLAMP(p_value, 0.0, 0.75);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_glow_strength(double p_value) {
	sun_glow_strength = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_glow_scale(double p_value) {
	sun_glow_scale = CLAMP(p_value, 0.1, 8.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_disk_tint(const Color &p_value) {
	sun_disk_tint = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_disk_intensity(double p_value) {
	sun_disk_intensity = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_path(MoonPath p_value) {
	moon_path = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyCelestialSettings::set_manual_moon_direction(const Vector3 &p_value) {
	manual_moon_direction = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_orbit_offset(double p_value) {
	moon_orbit_offset = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_path_yaw(double p_value) {
	moon_path_yaw = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_path_pitch(double p_value) {
	moon_path_pitch = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_vertical_offset(double p_value) {
	moon_vertical_offset = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_clock_vertical_bias(double p_value) {
	moon_clock_vertical_bias = p_value;
}

void DynamicSkyCelestialSettings::set_moon_disk_enabled(bool p_value) {
	moon_disk_enabled = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_light_enabled(bool p_value) {
	moon_light_enabled = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_disk_radius(double p_value) {
	moon_disk_radius = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_disk_softness(double p_value) {
	moon_disk_softness = CLAMP(p_value, 0.0, 0.75);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_use_manual_moon_phase(bool p_value) {
	use_manual_moon_phase = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyCelestialSettings::set_manual_moon_phase(double p_value) {
	manual_moon_phase = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_render_moon_phases(bool p_value) {
	render_moon_phases = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_phase_contrast(double p_value) {
	moon_phase_contrast = CLAMP(p_value, 0.1, 8.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_phase_rotation(double p_value) {
	moon_phase_rotation = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_dark_side_brightness(double p_value) {
	moon_dark_side_brightness = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_new_moon_light_brightness(double p_value) {
	new_moon_light_brightness = CLAMP(p_value, 0.0, 1.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_light_phase_power(double p_value) {
	moon_light_phase_power = CLAMP(p_value, 0.1, 8.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_texture_rotation(double p_value) {
	moon_texture_rotation = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_disk_tint(const Color &p_value) {
	moon_disk_tint = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_day_intensity(double p_value) {
	moon_day_intensity = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_night_intensity(double p_value) {
	moon_night_intensity = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_glow_strength(double p_value) {
	moon_glow_strength = MAX(p_value, 0.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_moon_glow_scale(double p_value) {
	moon_glow_scale = CLAMP(p_value, 0.1, 8.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_star_brightness_override(double p_value) {
	star_brightness_override = MAX(p_value, -1.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_star_tint(const Color &p_value) {
	star_tint = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_star_size(double p_value) {
	star_size = CLAMP(p_value, 0.1, 2.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_star_density(double p_value) {
	star_density = CLAMP(p_value, 0.0, 6.0);
	emit_changed();
}

void DynamicSkyCelestialSettings::set_star_texture(const Ref<Texture2D> &p_value) {
	star_texture = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyCelestialSettings::set_star_texture_tiling(int64_t p_value) {
	star_texture_tiling = CLAMP(p_value, int64_t(1), int64_t(8));
	emit_changed();
}

Vector3 DynamicSkyCelestialSettings::resolve_sun_direction(const Vector3 &p_base_sun) {
	return SkyCelestialSettingsNative::resolve_sun_direction(Ref<Resource>(this), p_base_sun);
}

Vector3 DynamicSkyCelestialSettings::resolve_moon_direction(const Vector3 &p_base_moon, const Vector3 &p_sun_direction, double p_latitude, double p_north_rotation, bool p_simple_orbit) {
	return SkyCelestialSettingsNative::resolve_moon_direction(Ref<Resource>(this), p_base_moon, p_sun_direction, p_latitude, p_north_rotation, p_simple_orbit);
}

double DynamicSkyCelestialSettings::resolve_moon_phase(double p_base_phase) {
	return SkyCelestialSettingsNative::resolve_moon_phase(Ref<Resource>(this), p_base_phase);
}

double DynamicSkyCelestialSettings::get_moon_light_fraction(double p_illuminated_fraction) {
	return SkyCelestialSettingsNative::get_moon_light_fraction(Ref<Resource>(this), p_illuminated_fraction);
}

SkyParameters DynamicSkyCelestialSettings::get_shader_parameters(const Vector3 &p_sun_direction) {
	return SkyCelestialSettingsNative::get_shader_parameters(Ref<Resource>(this), p_sun_direction, default_moon_texture());
}

void DynamicSkyCelestialSettings::set_moon_texture(const Ref<Texture2D> &p_value) {
	use_default_moon_texture = false;
	moon_texture = p_value;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_use_default_moon_texture(bool p_enabled) {
	use_default_moon_texture = p_enabled;
	emit_changed();
}

void DynamicSkyCelestialSettings::set_sun_disk_color_curve(const Ref<Gradient> &p_value) {
	if (sun_disk_color_curve == p_value) {
		return;
	}
	const Callable on_change(this, "emit_changed");
	if (sun_disk_color_curve.is_valid()) {
		sun_disk_color_curve->disconnect("changed", on_change);
	}
	sun_disk_color_curve = p_value;
	if (sun_disk_color_curve.is_valid()) {
		sun_disk_color_curve->connect("changed", on_change);
	}
	emit_changed();
}
void SkyCelestialSettingsNative::_bind_methods() {
	ClassDB::bind_static_method("SkyCelestialSettingsNative", D_METHOD("resolve_sun_direction", "settings", "base_sun"), &SkyCelestialSettingsNative::resolve_sun_direction);
	ClassDB::bind_static_method("SkyCelestialSettingsNative", D_METHOD("resolve_moon_direction", "settings", "base_moon", "sun_direction", "latitude", "north_rotation", "simple_orbit"), &SkyCelestialSettingsNative::resolve_moon_direction);
	ClassDB::bind_static_method("SkyCelestialSettingsNative", D_METHOD("resolve_moon_phase", "settings", "base_phase"), &SkyCelestialSettingsNative::resolve_moon_phase);
	ClassDB::bind_static_method("SkyCelestialSettingsNative", D_METHOD("get_moon_light_fraction", "settings", "illuminated_fraction"), &SkyCelestialSettingsNative::get_moon_light_fraction);
	ClassDB::bind_static_method("SkyCelestialSettingsNative", D_METHOD("get_shader_parameters", "settings", "sun_direction", "default_moon"), &SkyCelestialSettingsNative::get_shader_parameters);
	ClassDB::bind_static_method("SkyCelestialSettingsNative", D_METHOD("uses_star_hemispheres", "settings"), &SkyCelestialSettingsNative::uses_star_hemispheres);
}

Vector3 SkyCelestialSettingsNative::resolve_sun_direction(const Ref<Resource> &p_settings, const Vector3 &p_base_sun) {
	const Vector3 direction = bool(p_settings->get("use_manual_sun_direction")) ?
			manual_direction(p_settings->get("manual_sun_direction"), p_base_sun) : p_base_sun;
	return adjust_path(direction, p_settings->get("sun_path_yaw"), p_settings->get("sun_path_pitch"),
			p_settings->get("sun_vertical_offset"));
}

Vector3 SkyCelestialSettingsNative::resolve_moon_direction(const Ref<Resource> &p_settings, const Vector3 &p_base_moon,
		const Vector3 &p_sun, double p_latitude, double p_north_rotation, bool p_simple_orbit) {
	Vector3 direction = p_base_moon;
	const int path = p_settings->get("moon_path");
	switch (path) {
		case OPPOSITE_SUN:
			direction = -p_sun;
			break;
		case ALIGNED_WITH_SUN:
			direction = p_sun;
			break;
		case MANUAL:
			direction = manual_direction(p_settings->get("manual_moon_direction"), direction);
			break;
	}
	const double orbit_offset = p_settings->get("moon_orbit_offset");
	if (!Math::is_zero_approx(orbit_offset)) {
		const double latitude_radians = Math::deg_to_rad(p_latitude);
		const Vector3 pole = Vector3(0.0, Math::sin(latitude_radians), -Math::cos(latitude_radians))
				.rotated(UP, Math::deg_to_rad(p_north_rotation)).normalized();
		direction = direction.rotated(pole, Math::deg_to_rad(-orbit_offset));
	}
	direction = adjust_path(direction, p_settings->get("moon_path_yaw"), p_settings->get("moon_path_pitch"),
			p_settings->get("moon_vertical_offset"));
	const double vertical_bias = p_settings->get("moon_clock_vertical_bias");
	if (p_simple_orbit && path == CLOCK && !Math::is_zero_approx(vertical_bias)) {
		direction = (direction + UP * vertical_bias).normalized();
	}
	return direction;
}

double SkyCelestialSettingsNative::resolve_moon_phase(const Ref<Resource> &p_settings, double p_base_phase) {
	return bool(p_settings->get("use_manual_moon_phase")) ? double(p_settings->get("manual_moon_phase")) : p_base_phase;
}

double SkyCelestialSettingsNative::get_moon_light_fraction(const Ref<Resource> &p_settings, double p_illuminated_fraction) {
	if (!bool(p_settings->get("render_moon_phases"))) {
		return 1.0;
	}
	return Math::lerp(double(p_settings->get("new_moon_light_brightness")), 1.0,
			Math::pow(Math::clamp(p_illuminated_fraction, 0.0, 1.0), double(p_settings->get("moon_light_phase_power"))));
}

SkyParameters SkyCelestialSettingsNative::get_shader_parameters(const Ref<Resource> &p_settings, const Vector3 &p_sun,
		const Ref<Texture2D> &p_default_moon) {
	Color curve_color(1.0, 1.0, 1.0);
	const Ref<Gradient> sun_curve = p_settings->get("sun_disk_color_curve");
	if (sun_curve.is_valid()) {
		const double zenith = Math::acos(Math::clamp(double(p_sun.y), 0.0, 1.0)) / (0.5 * Math::PI);
		curve_color = sun_curve->sample(zenith);
	}
	Ref<Texture2D> moon = p_settings->get("moon_texture");
	const auto *native_settings = Object::cast_to<DynamicSkyCelestialSettings>(p_settings.ptr());
	if (moon.is_null() && native_settings && native_settings->get_use_default_moon_texture()) {
		moon = p_default_moon;
	}
	const Ref<Texture2D> stars = p_settings->get("star_texture");
	SkyParameters parameters;
	const auto copy = [&](const char *uniform, const char *property) {
		parameters[StringName(uniform)] = p_settings->get(property);
	};
	copy("celestial_sun_disk_enabled", "sun_disk_enabled");
	copy("celestial_sun_radius_override", "sun_disk_radius");
	copy("celestial_sun_disk_softness", "sun_disk_softness");
	copy("celestial_sun_glow_strength", "sun_glow_strength");
	copy("celestial_sun_glow_scale", "sun_glow_scale");
	copy("celestial_sun_disk_tint", "sun_disk_tint");
	parameters[StringName("celestial_sun_disk_curve_color")] = curve_color;
	copy("celestial_sun_disk_intensity", "sun_disk_intensity");
	copy("celestial_moon_disk_enabled", "moon_disk_enabled");
	copy("celestial_moon_light_enabled", "moon_light_enabled");
	copy("celestial_moon_radius_override", "moon_disk_radius");
	copy("celestial_moon_disk_softness", "moon_disk_softness");
	copy("celestial_render_moon_phases", "render_moon_phases");
	copy("celestial_moon_phase_contrast", "moon_phase_contrast");
	parameters[StringName("celestial_moon_phase_rotation")] = Math::deg_to_rad(double(p_settings->get("moon_phase_rotation")));
	copy("celestial_moon_dark_side_brightness", "moon_dark_side_brightness");
	parameters[StringName("celestial_has_moon_texture")] = moon.is_valid();
	parameters[StringName("celestial_moon_texture")] = moon;
	parameters[StringName("celestial_moon_texture_region")] = moon == p_default_moon ? Vector3(0.498, 0.495, 0.950) : Vector3(0.5, 0.5, 1.0);
	parameters[StringName("celestial_moon_texture_rotation")] = Math::deg_to_rad(double(p_settings->get("moon_texture_rotation")));
	copy("celestial_moon_disk_tint", "moon_disk_tint");
	copy("celestial_moon_day_intensity", "moon_day_intensity");
	copy("celestial_moon_night_intensity", "moon_night_intensity");
	copy("celestial_moon_glow_strength", "moon_glow_strength");
	copy("celestial_moon_glow_scale", "moon_glow_scale");
	copy("star_size", "star_size");
	copy("star_density", "star_density");
	parameters[StringName("star_has_texture")] = stars.is_valid();
	parameters[StringName("star_texture")] = p_settings->get("star_texture");
	parameters[StringName("star_texture_uses_hemispheres")] = uses_star_hemispheres(p_settings);
	copy("star_texture_tiling", "star_texture_tiling");
	copy("star_tint", "star_tint");
	const double brightness = p_settings->get("star_brightness_override");
	if (brightness >= 0.0) {
		parameters[StringName("star_brightness")] = brightness;
	}
	return parameters;
}

bool SkyCelestialSettingsNative::uses_star_hemispheres(const Ref<Resource> &p_settings) {
	const Ref<Texture2D> texture = p_settings->get("star_texture");
	return texture.is_valid() && StringName(texture->get_meta("dynamic_sky_star_projection", StringName())) == StringName("hemispheres_equal_area");
}

} // namespace dynamic_sky
