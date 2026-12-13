#include "precipitation_settings.hpp"

#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

#define BIND_SETTING(m_class, m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &m_class::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &m_class::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)

void DynamicSkyRainLayerSettings::_bind_methods() {
	ADD_GROUP("Emission", "");
	BIND_SETTING(DynamicSkyRainLayerSettings, INT, amount, PROPERTY_HINT_RANGE, "1,100000,1,or_greater");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, lifetime, PROPERTY_HINT_RANGE, "0.05,10.0,0.01,suffix:s");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, vertical_offset, PROPERTY_HINT_RANGE, "-20.0,40.0,0.01,suffix:m");
	BIND_SETTING(DynamicSkyRainLayerSettings, VECTOR2, spawn_radii, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, spawn_half_height, PROPERTY_HINT_RANGE, "0.1,30.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyRainLayerSettings, VECTOR2, fall_speed_range, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainLayerSettings, VECTOR2, drop_scale_range, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainLayerSettings, AABB, visibility_aabb, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Appearance", "");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, sprite_width, PROPERTY_HINT_RANGE, "0.001,0.1,0.001,suffix:m");
	BIND_SETTING(DynamicSkyRainLayerSettings, COLOR, tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainLayerSettings, VECTOR4, view_depth_range, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, surface_fade_distance, PROPERTY_HINT_RANGE, "0.01,2.0,0.01,suffix:m");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, shutter_seconds, PROPERTY_HINT_RANGE, "0.001,0.1,0.001,suffix:s");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, minimum_pixel_width, PROPERTY_HINT_RANGE, "0.5,2.0,0.01,suffix:px");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, refraction_pixels, PROPERTY_HINT_RANGE, "0.0,2.0,0.01,suffix:px");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, transmission_weight, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, storm_opacity_boost, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, storm_shutter_boost, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	ADD_GROUP("Contacts", "");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, contact_chance, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainLayerSettings, FLOAT, contact_surface_offset, PROPERTY_HINT_RANGE, "-0.05,0.05,0.001,suffix:m");
	BIND_SETTING(DynamicSkyRainLayerSettings, BOOL, storm_spray_contact, PROPERTY_HINT_NONE, "");
}

void DynamicSkyRainLayerSettings::set_amount(int64_t p_value) {
	if (amount == p_value) {
		return;
	}
	amount = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_lifetime(double p_value) {
	if (lifetime == p_value) {
		return;
	}
	lifetime = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_vertical_offset(double p_value) {
	if (vertical_offset == p_value) {
		return;
	}
	vertical_offset = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_spawn_radii(const Vector2 &p_value) {
	if (spawn_radii == p_value) {
		return;
	}
	spawn_radii = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_spawn_half_height(double p_value) {
	if (spawn_half_height == p_value) {
		return;
	}
	spawn_half_height = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_fall_speed_range(const Vector2 &p_value) {
	if (fall_speed_range == p_value) {
		return;
	}
	fall_speed_range = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_drop_scale_range(const Vector2 &p_value) {
	if (drop_scale_range == p_value) {
		return;
	}
	drop_scale_range = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_visibility_aabb(const AABB &p_value) {
	if (visibility_aabb == p_value) {
		return;
	}
	visibility_aabb = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_sprite_width(double p_value) {
	if (sprite_width == p_value) {
		return;
	}
	sprite_width = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_tint(const Color &p_value) {
	if (tint == p_value) {
		return;
	}
	tint = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_opacity(double p_value) {
	if (opacity == p_value) {
		return;
	}
	opacity = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_view_depth_range(const Vector4 &p_value) {
	if (view_depth_range == p_value) {
		return;
	}
	view_depth_range = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_surface_fade_distance(double p_value) {
	if (surface_fade_distance == p_value) {
		return;
	}
	surface_fade_distance = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_shutter_seconds(double p_value) {
	if (shutter_seconds == p_value) {
		return;
	}
	shutter_seconds = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_minimum_pixel_width(double p_value) {
	if (minimum_pixel_width == p_value) {
		return;
	}
	minimum_pixel_width = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_refraction_pixels(double p_value) {
	if (refraction_pixels == p_value) {
		return;
	}
	refraction_pixels = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_transmission_weight(double p_value) {
	if (transmission_weight == p_value) {
		return;
	}
	transmission_weight = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_storm_opacity_boost(double p_value) {
	if (storm_opacity_boost == p_value) {
		return;
	}
	storm_opacity_boost = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_storm_shutter_boost(double p_value) {
	if (storm_shutter_boost == p_value) {
		return;
	}
	storm_shutter_boost = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_contact_chance(double p_value) {
	if (contact_chance == p_value) {
		return;
	}
	contact_chance = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_contact_surface_offset(double p_value) {
	if (contact_surface_offset == p_value) {
		return;
	}
	contact_surface_offset = p_value;
	emit_changed();
}

void DynamicSkyRainLayerSettings::set_storm_spray_contact(bool p_value) {
	if (storm_spray_contact == p_value) {
		return;
	}
	storm_spray_contact = p_value;
	emit_changed();
}

DynamicSkyRainSettings::DynamicSkyRainSettings() {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	const auto load_layer = [loader](const char *p_path) -> Ref<DynamicSkyRainLayerSettings> {
		return loader->exists(p_path) ? loader->load(p_path) : Ref<Resource>();
	};
	set_near_layer(load_layer("res://addons/dynamic_sky/precipitation/rain/rain_near.tres"));
	set_middle_layer(load_layer("res://addons/dynamic_sky/precipitation/rain/rain_middle.tres"));
	set_distant_layer(load_layer("res://addons/dynamic_sky/precipitation/rain/rain_distant.tres"));
}

void DynamicSkyRainSettings::_bind_methods() {
	ADD_GROUP("Visibility", "");
	BIND_SETTING(DynamicSkyRainSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, INT, fall_distribution, PROPERTY_HINT_ENUM, "Distance Layers,Camera Biased Volume");
	BIND_SETTING(DynamicSkyRainSettings, OBJECT, near_layer, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRainLayerSettings");
	BIND_SETTING(DynamicSkyRainSettings, OBJECT, middle_layer, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRainLayerSettings");
	BIND_SETTING(DynamicSkyRainSettings, OBJECT, distant_layer, PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRainLayerSettings");
	ADD_GROUP("Movement", "");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, wind_velocity_scale, PROPERTY_HINT_RANGE, "0.0,3.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, velocity_randomization, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, simulation_speed, PROPERTY_HINT_RANGE, "0.01,2.0,0.01,suffix:x");
	ADD_GROUP("Drop Lighting", "");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, extra_ambient_light, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, light_sparkle, PROPERTY_HINT_RANGE, "0.0,10.0,0.01");
	ADD_GROUP("Camera-Biased Fall Volume", "");
	BIND_SETTING(DynamicSkyRainSettings, INT, fall_volume_maximum_rate, PROPERTY_HINT_RANGE, "1,100000,1,suffix:/s");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_lifetime, PROPERTY_HINT_RANGE, "0.05,4.0,0.01,suffix:s");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_radius, PROPERTY_HINT_RANGE, "1.0,60.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_height, PROPERTY_HINT_RANGE, "0.1,30.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_forward_offset, PROPERTY_HINT_RANGE, "0.0,10.0,0.01,suffix:m");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_forward_bias, PROPERTY_HINT_RANGE, "0.0,4.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_radial_distribution, PROPERTY_HINT_RANGE, "0.1,5.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_minimum_view_distance, PROPERTY_HINT_RANGE, "0.05,2.0,0.01,suffix:m");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, fall_volume_sprite_width, PROPERTY_HINT_RANGE, "0.001,0.1,0.001,suffix:m");
	ADD_GROUP("Contact Splashes", "");
	BIND_SETTING(DynamicSkyRainSettings, BOOL, splashes_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, splash_frequency, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, contact_normal_strength, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, INT, splash_collision, PROPERTY_HINT_ENUM, "Heightfield,Trajectory Cache,Falling Drop Contact");
	BIND_SETTING(DynamicSkyRainSettings, INT, splash_amount, PROPERTY_HINT_RANGE, "1,20000,1,or_greater");
	BIND_SETTING(DynamicSkyRainSettings, INT, splash_cached_paths, PROPERTY_HINT_RANGE, "64,16384,1");
	BIND_SETTING(DynamicSkyRainSettings, INT, splash_paths_per_second, PROPERTY_HINT_RANGE, "100,8000,1,suffix:/s");
	BIND_SETTING(DynamicSkyRainSettings, INT, splash_collision_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, splash_ceiling_check, PROPERTY_HINT_RANGE, "0.0,160.0,0.5,suffix:m");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, splash_minimum_facing_normal, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, splash_duplicate_radius, PROPERTY_HINT_RANGE, "0.0,1.0,0.01,suffix:m");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, splash_lifetime, PROPERTY_HINT_RANGE, "0.01,2.0,0.01,suffix:s");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR2, ripple_size, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, COLOR, ripple_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, COLOR, contact_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR2, crown_size, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, COLOR, crown_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, crown_visible_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR2, bounce_size, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, COLOR, bounce_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, bounce_visible_fraction, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR2, bounce_launch_speed_range, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR2, bounce_outward_speed_range, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Storm Spray", "");
	BIND_SETTING(DynamicSkyRainSettings, BOOL, spray_enabled, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, INT, spray_amount, PROPERTY_HINT_RANGE, "1,20000,1,or_greater");
	BIND_SETTING(DynamicSkyRainSettings, FLOAT, spray_lifetime, PROPERTY_HINT_RANGE, "0.01,2.0,0.01,suffix:s");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR2, spray_size, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, COLOR, spray_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, COLOR, spray_droplet_tint, PROPERTY_HINT_NONE, "");
	BIND_SETTING(DynamicSkyRainSettings, VECTOR3, spray_droplet_sizes, PROPERTY_HINT_NONE, "");
	BIND_ENUM_CONSTANT(DISTANCE_LAYERS);
	BIND_ENUM_CONSTANT(CAMERA_BIASED_VOLUME);
	BIND_ENUM_CONSTANT(HEIGHTFIELD);
	BIND_ENUM_CONSTANT(TRAJECTORY_CACHE);
	BIND_ENUM_CONSTANT(FALLING_DROP_CONTACT);
}

void DynamicSkyRainSettings::set_enabled(bool p_value) {
	if (enabled == p_value) {
		return;
	}
	enabled = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_distribution(FallDistribution p_value) {
	if (fall_distribution == p_value) {
		return;
	}
	fall_distribution = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyRainSettings::set_near_layer(const Ref<DynamicSkyRainLayerSettings> &p_value) {
	set_layer(near_layer, p_value);
}

void DynamicSkyRainSettings::set_middle_layer(const Ref<DynamicSkyRainLayerSettings> &p_value) {
	set_layer(middle_layer, p_value);
}

void DynamicSkyRainSettings::set_distant_layer(const Ref<DynamicSkyRainLayerSettings> &p_value) {
	set_layer(distant_layer, p_value);
}

void DynamicSkyRainSettings::set_wind_velocity_scale(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 3.0);
	if (wind_velocity_scale == next) {
		return;
	}
	wind_velocity_scale = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_velocity_randomization(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 2.0);
	if (velocity_randomization == next) {
		return;
	}
	velocity_randomization = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_simulation_speed(double p_value) {
	const double next = Math::clamp(p_value, 0.01, 2.0);
	if (simulation_speed == next) {
		return;
	}
	simulation_speed = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_extra_ambient_light(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 2.0);
	if (extra_ambient_light == next) {
		return;
	}
	extra_ambient_light = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_light_sparkle(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 10.0);
	if (light_sparkle == next) {
		return;
	}
	light_sparkle = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_maximum_rate(int64_t p_value) {
	if (fall_volume_maximum_rate == p_value) {
		return;
	}
	fall_volume_maximum_rate = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_lifetime(double p_value) {
	if (fall_volume_lifetime == p_value) {
		return;
	}
	fall_volume_lifetime = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_radius(double p_value) {
	if (fall_volume_radius == p_value) {
		return;
	}
	fall_volume_radius = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_height(double p_value) {
	if (fall_volume_height == p_value) {
		return;
	}
	fall_volume_height = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_forward_offset(double p_value) {
	if (fall_volume_forward_offset == p_value) {
		return;
	}
	fall_volume_forward_offset = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_forward_bias(double p_value) {
	if (fall_volume_forward_bias == p_value) {
		return;
	}
	fall_volume_forward_bias = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_radial_distribution(double p_value) {
	if (fall_volume_radial_distribution == p_value) {
		return;
	}
	fall_volume_radial_distribution = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_minimum_view_distance(double p_value) {
	if (fall_volume_minimum_view_distance == p_value) {
		return;
	}
	fall_volume_minimum_view_distance = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_fall_volume_sprite_width(double p_value) {
	if (fall_volume_sprite_width == p_value) {
		return;
	}
	fall_volume_sprite_width = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splashes_enabled(bool p_value) {
	if (splashes_enabled == p_value) {
		return;
	}
	splashes_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_frequency(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 1.0);
	if (splash_frequency == next) {
		return;
	}
	splash_frequency = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_contact_normal_strength(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 1.0);
	if (contact_normal_strength == next) {
		return;
	}
	contact_normal_strength = next;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_collision(SplashCollision p_value) {
	if (splash_collision == p_value) {
		return;
	}
	splash_collision = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_amount(int64_t p_value) {
	if (splash_amount == p_value) {
		return;
	}
	splash_amount = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_cached_paths(int64_t p_value) {
	if (splash_cached_paths == p_value) {
		return;
	}
	splash_cached_paths = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_paths_per_second(int64_t p_value) {
	if (splash_paths_per_second == p_value) {
		return;
	}
	splash_paths_per_second = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_collision_mask(int64_t p_value) {
	if (splash_collision_mask == p_value) {
		return;
	}
	splash_collision_mask = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_ceiling_check(double p_value) {
	if (splash_ceiling_check == p_value) {
		return;
	}
	splash_ceiling_check = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_minimum_facing_normal(double p_value) {
	if (splash_minimum_facing_normal == p_value) {
		return;
	}
	splash_minimum_facing_normal = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_duplicate_radius(double p_value) {
	if (splash_duplicate_radius == p_value) {
		return;
	}
	splash_duplicate_radius = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_splash_lifetime(double p_value) {
	if (splash_lifetime == p_value) {
		return;
	}
	splash_lifetime = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_ripple_size(const Vector2 &p_value) {
	if (ripple_size == p_value) {
		return;
	}
	ripple_size = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_ripple_tint(const Color &p_value) {
	if (ripple_tint == p_value) {
		return;
	}
	ripple_tint = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_contact_tint(const Color &p_value) {
	if (contact_tint == p_value) {
		return;
	}
	contact_tint = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_crown_size(const Vector2 &p_value) {
	if (crown_size == p_value) {
		return;
	}
	crown_size = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_crown_tint(const Color &p_value) {
	if (crown_tint == p_value) {
		return;
	}
	crown_tint = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_crown_visible_fraction(double p_value) {
	if (crown_visible_fraction == p_value) {
		return;
	}
	crown_visible_fraction = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_bounce_size(const Vector2 &p_value) {
	if (bounce_size == p_value) {
		return;
	}
	bounce_size = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_bounce_tint(const Color &p_value) {
	if (bounce_tint == p_value) {
		return;
	}
	bounce_tint = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_bounce_visible_fraction(double p_value) {
	if (bounce_visible_fraction == p_value) {
		return;
	}
	bounce_visible_fraction = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_bounce_launch_speed_range(const Vector2 &p_value) {
	if (bounce_launch_speed_range == p_value) {
		return;
	}
	bounce_launch_speed_range = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_bounce_outward_speed_range(const Vector2 &p_value) {
	if (bounce_outward_speed_range == p_value) {
		return;
	}
	bounce_outward_speed_range = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_enabled(bool p_value) {
	if (spray_enabled == p_value) {
		return;
	}
	spray_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_amount(int64_t p_value) {
	if (spray_amount == p_value) {
		return;
	}
	spray_amount = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_lifetime(double p_value) {
	if (spray_lifetime == p_value) {
		return;
	}
	spray_lifetime = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_size(const Vector2 &p_value) {
	if (spray_size == p_value) {
		return;
	}
	spray_size = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_tint(const Color &p_value) {
	if (spray_tint == p_value) {
		return;
	}
	spray_tint = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_droplet_tint(const Color &p_value) {
	if (spray_droplet_tint == p_value) {
		return;
	}
	spray_droplet_tint = p_value;
	emit_changed();
}

void DynamicSkyRainSettings::set_spray_droplet_sizes(const Vector3 &p_value) {
	if (spray_droplet_sizes == p_value) {
		return;
	}
	spray_droplet_sizes = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::_bind_methods() {
	ADD_GROUP("Visibility", "");
	BIND_SETTING(DynamicSkySnowSettings, BOOL, enabled, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Emission", "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, spawn_rate, PROPERTY_HINT_RANGE, "1.0,100000.0,1.0,or_greater,suffix:particles/s");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, maximum_lifetime_seconds, PROPERTY_HINT_RANGE, "0.1,10.0,0.1,suffix:s");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, spawn_radius_meters, PROPERTY_HINT_RANGE, "0.1,100.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, spawn_height_meters, PROPERTY_HINT_RANGE, "0.1,100.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, camera_forward_offset_meters, PROPERTY_HINT_RANGE, "0.0,20.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, forward_bias, PROPERTY_HINT_RANGE, "0.0,10.0,0.05");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, spawn_distribution, PROPERTY_HINT_RANGE, "0.1,10.0,0.05");
	BIND_SETTING(DynamicSkySnowSettings, INT, cached_path_count, PROPERTY_HINT_RANGE, "1,8192,1");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, cached_paths_per_second, PROPERTY_HINT_RANGE, "1.0,10000.0,1.0,suffix:paths/s");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, ceiling_check_meters, PROPERTY_HINT_RANGE, "0.0,200.0,0.1,suffix:m");
	BIND_SETTING(DynamicSkySnowSettings, INT, collision_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	ADD_GROUP("Motion", "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, wind_velocity_scale, PROPERTY_HINT_RANGE, "0.0,100.0,0.1,suffix:m/s");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, velocity_randomization, PROPERTY_HINT_RANGE, "0.0,2.0,0.01");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, simulation_speed, PROPERTY_HINT_RANGE, "0.1,4.0,0.01,suffix:x");
	ADD_GROUP("Appearance", "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, sprite_size_meters, PROPERTY_HINT_RANGE, "0.001,0.2,0.001,suffix:m");
	BIND_SETTING(DynamicSkySnowSettings, COLOR, flake_tint, PROPERTY_HINT_COLOR_NO_ALPHA, "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, flake_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, extra_ambient_light, PROPERTY_HINT_RANGE, "0.0,4.0,0.01");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, maximum_visual_stretch, PROPERTY_HINT_RANGE, "0.0,24.0,0.1,or_greater,suffix:x");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, near_feather_end_meters, PROPERTY_HINT_RANGE, "0.0,5.0,0.05,or_greater,suffix:m");
	ADD_GROUP("Particle Depth of Field", "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, dof_blur_pixels, PROPERTY_HINT_RANGE, "0.0,24.0,0.1,suffix:px");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, dof_focus_distance_meters, PROPERTY_HINT_RANGE, "0.1,100.0,0.1,or_greater,suffix:m");
	BIND_SETTING(DynamicSkySnowSettings, BOOL, render_after_depth_of_field, PROPERTY_HINT_NONE, "");
	ADD_GROUP("Surface Contacts", "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, surface_stick_duration, PROPERTY_HINT_RANGE, "0.01,10.0,0.01,suffix:s");
	ADD_GROUP("Daytime Blizzard Visibility", "");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, blizzard_daytime_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, blizzard_distant_receiver_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_SETTING(DynamicSkySnowSettings, FLOAT, blizzard_near_feather_end_meters, PROPERTY_HINT_RANGE, "0.0,5.0,0.05,or_greater,suffix:m");
}

void DynamicSkySnowSettings::set_enabled(bool p_value) {
	if (enabled == p_value) {
		return;
	}
	enabled = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_spawn_rate(double p_value) {
	if (spawn_rate == p_value) {
		return;
	}
	spawn_rate = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_maximum_lifetime_seconds(double p_value) {
	if (maximum_lifetime_seconds == p_value) {
		return;
	}
	maximum_lifetime_seconds = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_spawn_radius_meters(double p_value) {
	if (spawn_radius_meters == p_value) {
		return;
	}
	spawn_radius_meters = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_spawn_height_meters(double p_value) {
	if (spawn_height_meters == p_value) {
		return;
	}
	spawn_height_meters = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_camera_forward_offset_meters(double p_value) {
	if (camera_forward_offset_meters == p_value) {
		return;
	}
	camera_forward_offset_meters = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_forward_bias(double p_value) {
	if (forward_bias == p_value) {
		return;
	}
	forward_bias = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_spawn_distribution(double p_value) {
	if (spawn_distribution == p_value) {
		return;
	}
	spawn_distribution = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_cached_path_count(int64_t p_value) {
	if (cached_path_count == p_value) {
		return;
	}
	cached_path_count = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_cached_paths_per_second(double p_value) {
	if (cached_paths_per_second == p_value) {
		return;
	}
	cached_paths_per_second = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_ceiling_check_meters(double p_value) {
	if (ceiling_check_meters == p_value) {
		return;
	}
	ceiling_check_meters = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_collision_mask(int64_t p_value) {
	if (collision_mask == p_value) {
		return;
	}
	collision_mask = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_wind_velocity_scale(double p_value) {
	const double next = MAX(p_value, 0.0);
	if (wind_velocity_scale == next) {
		return;
	}
	wind_velocity_scale = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_velocity_randomization(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 2.0);
	if (velocity_randomization == next) {
		return;
	}
	velocity_randomization = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_simulation_speed(double p_value) {
	const double next = Math::clamp(p_value, 0.1, 4.0);
	if (simulation_speed == next) {
		return;
	}
	simulation_speed = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_sprite_size_meters(double p_value) {
	if (sprite_size_meters == p_value) {
		return;
	}
	sprite_size_meters = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_flake_tint(const Color &p_value) {
	if (flake_tint == p_value) {
		return;
	}
	flake_tint = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_flake_opacity(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 1.0);
	if (flake_opacity == next) {
		return;
	}
	flake_opacity = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_extra_ambient_light(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 4.0);
	if (extra_ambient_light == next) {
		return;
	}
	extra_ambient_light = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_maximum_visual_stretch(double p_value) {
	const double next = p_value > 0.0 ? MAX(p_value, 1.0) : 0.0;
	if (maximum_visual_stretch == next) {
		return;
	}
	maximum_visual_stretch = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_near_feather_end_meters(double p_value) {
	const double next = MAX(p_value, 0.0);
	if (near_feather_end_meters == next) {
		return;
	}
	near_feather_end_meters = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_dof_blur_pixels(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 24.0);
	if (dof_blur_pixels == next) {
		return;
	}
	const bool changed_visibility = (dof_blur_pixels > 0.0) != (next > 0.0);
	dof_blur_pixels = next;
	if (changed_visibility) {
		notify_property_list_changed();
	}
	emit_changed();
}

void DynamicSkySnowSettings::set_dof_focus_distance_meters(double p_value) {
	const double next = MAX(p_value, 0.1);
	if (dof_focus_distance_meters == next) {
		return;
	}
	dof_focus_distance_meters = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_render_after_depth_of_field(bool p_value) {
	if (render_after_depth_of_field == p_value) {
		return;
	}
	render_after_depth_of_field = p_value;
	emit_changed();
}

void DynamicSkySnowSettings::set_surface_stick_duration(double p_value) {
	const double next = Math::clamp(p_value, 0.01, 10.0);
	if (surface_stick_duration == next) {
		return;
	}
	surface_stick_duration = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_blizzard_daytime_opacity(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 1.0);
	if (blizzard_daytime_opacity == next) {
		return;
	}
	blizzard_daytime_opacity = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_blizzard_distant_receiver_opacity(double p_value) {
	const double next = Math::clamp(p_value, 0.0, 1.0);
	if (blizzard_distant_receiver_opacity == next) {
		return;
	}
	blizzard_distant_receiver_opacity = next;
	emit_changed();
}

void DynamicSkySnowSettings::set_blizzard_near_feather_end_meters(double p_value) {
	const double next = MAX(p_value, 0.0);
	if (blizzard_near_feather_end_meters == next) {
		return;
	}
	blizzard_near_feather_end_meters = next;
	emit_changed();
}

#undef BIND_SETTING

void DynamicSkyRainSettings::set_layer(Ref<DynamicSkyRainLayerSettings> &r_layer, const Ref<DynamicSkyRainLayerSettings> &p_value) {
	const Ref<DynamicSkyRainLayerSettings> previous = r_layer;
	r_layer = p_value;
	const Callable changed = callable_mp(this, &DynamicSkyRainSettings::layer_changed);
	if (previous.is_valid() && previous != near_layer && previous != middle_layer && previous != distant_layer &&
			previous->is_connected("changed", changed)) {
		previous->disconnect("changed", changed);
	}
	if (r_layer.is_valid() && !r_layer->is_connected("changed", changed)) {
		r_layer->connect("changed", changed);
	}
	emit_changed();
}

void DynamicSkyRainSettings::layer_changed() {
	emit_changed();
}

void DynamicSkyRainSettings::_validate_property(PropertyInfo &p_property) const {
	const String field = p_property.name;
	const bool camera_biased = fall_distribution == CAMERA_BIASED_VOLUME;
	const bool cache_control = field == "splash_cached_paths" || field == "splash_paths_per_second" || field == "splash_collision_mask" ||
			field == "splash_ceiling_check" || field == "splash_minimum_facing_normal" || field == "splash_duplicate_radius";
	const bool splash_appearance = field == "ripple_size" || field == "ripple_tint" || field == "contact_tint" ||
			field == "crown_size" || field == "crown_tint" || field == "crown_visible_fraction" ||
			field == "bounce_size" || field == "bounce_tint" || field == "bounce_visible_fraction" ||
			field == "bounce_launch_speed_range" || field == "bounce_outward_speed_range";
	const bool splash_control = field.begins_with("splash_") || field == "contact_normal_strength" || splash_appearance;
	if ((camera_biased && (field == "distant_layer" || (field == "middle_layer" && !spray_enabled))) ||
			(!camera_biased && field.begins_with("fall_volume_")) ||
			(!splashes_enabled && splash_control) ||
			(splash_collision != TRAJECTORY_CACHE && cache_control) ||
			(field == "contact_normal_strength" && (!camera_biased || splash_collision != FALLING_DROP_CONTACT)) ||
			(!spray_enabled && field.begins_with("spray_") && field != "spray_enabled")) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkySnowSettings::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == StringName("dof_focus_distance_meters") && dof_blur_pixels <= 0.0) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void register_precipitation_settings_types() {
	ClassDB::register_class<DynamicSkyRainLayerSettings>();
	ClassDB::register_class<DynamicSkyRainSettings>();
	ClassDB::register_class<DynamicSkySnowSettings>();
}

} // namespace dynamic_sky
