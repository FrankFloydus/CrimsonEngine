#include "celestial_resources.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <vector>

namespace dynamic_sky {

namespace {

constexpr int MAX_VISIBLE_PLANETS = 4;
constexpr int MAX_LIGHT_SOURCES = 4;
enum Placement { MANUAL, RELATIVE };
enum RelativeTarget { PLANET, SUN, MOON };

struct VisiblePlanet {
	Ref<Resource> planet;
	Vector2 angles;
	double radius;
};

Vector2 bearing(const Vector3 &p_direction) {
	const Vector2 horizontal(p_direction.x, p_direction.z);
	const double azimuth = horizontal.is_zero_approx() ? 0.0 : Math::rad_to_deg(Math::atan2(p_direction.x, -p_direction.z));
	return Vector2(Math::fposmod(azimuth, 360.0), Math::rad_to_deg(Math::atan2(p_direction.y, horizontal.length())));
}

Vector3 direction(const Vector2 &p_angles) {
	const double azimuth = Math::deg_to_rad(p_angles.x);
	const double elevation = Math::deg_to_rad(p_angles.y);
	const double horizontal = Math::cos(elevation);
	return Vector3(Math::sin(azimuth) * horizontal, Math::sin(elevation), -Math::cos(azimuth) * horizontal);
}

Vector2 manual_angles(const Ref<Resource> &p_planet) {
	return Vector2(p_planet->get("azimuth_degrees"), p_planet->get("elevation_degrees"));
}

Vector2 resolve_angles(const Ref<Resource> &p_planet, const Dictionary &p_anchors, const Vector2 &p_sun_angles,
		const Vector2 &p_moon_angles, PackedStringArray &r_warnings, const String &p_label) {
	Ref<Resource> current = p_planet;
	std::vector<Ref<Resource>> chain;
	while (int(current->get("placement")) == RELATIVE && int(current->get("relative_target")) == PLANET) {
		if (std::find(chain.begin(), chain.end(), current) != chain.end()) {
			r_warnings.append(p_label + String(" has a loop in its Relative planet placement. Using its manual angles."));
			return manual_angles(p_planet);
		}
		chain.push_back(current);
		const Ref<Resource> anchor = p_anchors.get(current->get("relative_to"), Variant());
		if (anchor.is_null()) {
			r_warnings.append(p_label + String(" needs a unique Relative To planet ID. Using its manual angles."));
			return manual_angles(p_planet);
		}
		current = anchor;
	}

	Vector2 angles = manual_angles(current);
	if (int(current->get("placement")) == RELATIVE) {
		angles = int(current->get("relative_target")) == SUN ? p_sun_angles : p_moon_angles;
		chain.push_back(current);
	}
	for (auto entry = chain.rbegin(); entry != chain.rend(); ++entry) {
		const Ref<Resource> &relative = *entry;
		angles.x = Math::fposmod(angles.x + double(relative->get("azimuth_offset_degrees")), 360.0);
		angles.y = Math::clamp(angles.y + double(relative->get("elevation_offset_degrees")), -90.0, 90.0);
	}
	return angles;
}

} // namespace

void DynamicSkyPlanet::_bind_methods() {
	BIND_ENUM_CONSTANT(MANUAL);
	BIND_ENUM_CONSTANT(RELATIVE);
	BIND_ENUM_CONSTANT(PLANET);
	BIND_ENUM_CONSTANT(SUN);
	BIND_ENUM_CONSTANT(MOON);

	ClassDB::bind_method(D_METHOD("set_enabled", "value"), &DynamicSkyPlanet::set_enabled);
	ClassDB::bind_method(D_METHOD("get_enabled"), &DynamicSkyPlanet::get_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled", PROPERTY_HINT_NONE, ""), "set_enabled", "get_enabled");

	ClassDB::bind_method(D_METHOD("set_planet_id", "value"), &DynamicSkyPlanet::set_planet_id);
	ClassDB::bind_method(D_METHOD("get_planet_id"), &DynamicSkyPlanet::get_planet_id);
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "planet_id", PROPERTY_HINT_NONE, ""), "set_planet_id", "get_planet_id");

	ClassDB::bind_method(D_METHOD("set_placement", "value"), &DynamicSkyPlanet::set_placement);
	ClassDB::bind_method(D_METHOD("get_placement"), &DynamicSkyPlanet::get_placement);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "placement", PROPERTY_HINT_ENUM, "Manual,Relative", PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_CLASS_IS_ENUM, "DynamicSkyPlanet.Placement"), "set_placement", "get_placement");

	ClassDB::bind_method(D_METHOD("set_azimuth_degrees", "value"), &DynamicSkyPlanet::set_azimuth_degrees);
	ClassDB::bind_method(D_METHOD("get_azimuth_degrees"), &DynamicSkyPlanet::get_azimuth_degrees);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "azimuth_degrees", PROPERTY_HINT_RANGE, "0.0,360.0,0.1,degrees"), "set_azimuth_degrees", "get_azimuth_degrees");

	ClassDB::bind_method(D_METHOD("set_elevation_degrees", "value"), &DynamicSkyPlanet::set_elevation_degrees);
	ClassDB::bind_method(D_METHOD("get_elevation_degrees"), &DynamicSkyPlanet::get_elevation_degrees);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "elevation_degrees", PROPERTY_HINT_RANGE, "-90.0,90.0,0.1,degrees"), "set_elevation_degrees", "get_elevation_degrees");

	ClassDB::bind_method(D_METHOD("set_relative_target", "value"), &DynamicSkyPlanet::set_relative_target);
	ClassDB::bind_method(D_METHOD("get_relative_target"), &DynamicSkyPlanet::get_relative_target);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "relative_target", PROPERTY_HINT_ENUM, "Planet,Sun,Moon", PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_CLASS_IS_ENUM, "DynamicSkyPlanet.RelativeTarget"), "set_relative_target", "get_relative_target");

	ClassDB::bind_method(D_METHOD("set_relative_to", "value"), &DynamicSkyPlanet::set_relative_to);
	ClassDB::bind_method(D_METHOD("get_relative_to"), &DynamicSkyPlanet::get_relative_to);
	ADD_PROPERTY(PropertyInfo(Variant::STRING_NAME, "relative_to", PROPERTY_HINT_NONE, ""), "set_relative_to", "get_relative_to");

	ClassDB::bind_method(D_METHOD("set_azimuth_offset_degrees", "value"), &DynamicSkyPlanet::set_azimuth_offset_degrees);
	ClassDB::bind_method(D_METHOD("get_azimuth_offset_degrees"), &DynamicSkyPlanet::get_azimuth_offset_degrees);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "azimuth_offset_degrees", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_azimuth_offset_degrees", "get_azimuth_offset_degrees");

	ClassDB::bind_method(D_METHOD("set_elevation_offset_degrees", "value"), &DynamicSkyPlanet::set_elevation_offset_degrees);
	ClassDB::bind_method(D_METHOD("get_elevation_offset_degrees"), &DynamicSkyPlanet::get_elevation_offset_degrees);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "elevation_offset_degrees", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_elevation_offset_degrees", "get_elevation_offset_degrees");

	ADD_GROUP("Appearance", "");
	ClassDB::bind_method(D_METHOD("set_texture", "value"), &DynamicSkyPlanet::set_texture);
	ClassDB::bind_method(D_METHOD("get_texture"), &DynamicSkyPlanet::get_texture);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_texture", "get_texture");

	ClassDB::bind_method(D_METHOD("set_radius_degrees", "value"), &DynamicSkyPlanet::set_radius_degrees);
	ClassDB::bind_method(D_METHOD("get_radius_degrees"), &DynamicSkyPlanet::get_radius_degrees);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "radius_degrees", PROPERTY_HINT_RANGE, "0.0,24.0,0.1,degrees"), "set_radius_degrees", "get_radius_degrees");

	ClassDB::bind_method(D_METHOD("set_color", "value"), &DynamicSkyPlanet::set_color);
	ClassDB::bind_method(D_METHOD("get_color"), &DynamicSkyPlanet::get_color);
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "color", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_color", "get_color");

	ClassDB::bind_method(D_METHOD("set_texture_rotation_degrees", "value"), &DynamicSkyPlanet::set_texture_rotation_degrees);
	ClassDB::bind_method(D_METHOD("get_texture_rotation_degrees"), &DynamicSkyPlanet::get_texture_rotation_degrees);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "texture_rotation_degrees", PROPERTY_HINT_RANGE, "-180.0,180.0,0.1,degrees"), "set_texture_rotation_degrees", "get_texture_rotation_degrees");

	ClassDB::bind_method(D_METHOD("set_disk_softness", "value"), &DynamicSkyPlanet::set_disk_softness);
	ClassDB::bind_method(D_METHOD("get_disk_softness"), &DynamicSkyPlanet::get_disk_softness);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "disk_softness", PROPERTY_HINT_RANGE, "0.0,0.75,0.01"), "set_disk_softness", "get_disk_softness");

	ClassDB::bind_method(D_METHOD("set_glow_strength", "value"), &DynamicSkyPlanet::set_glow_strength);
	ClassDB::bind_method(D_METHOD("get_glow_strength"), &DynamicSkyPlanet::get_glow_strength);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "glow_strength", PROPERTY_HINT_RANGE, "0.0,2.0,0.01,or_greater"), "set_glow_strength", "get_glow_strength");

	ClassDB::bind_method(D_METHOD("set_glow_color", "value"), &DynamicSkyPlanet::set_glow_color);
	ClassDB::bind_method(D_METHOD("get_glow_color"), &DynamicSkyPlanet::get_glow_color);
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "glow_color", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_glow_color", "get_glow_color");

	ClassDB::bind_method(D_METHOD("set_glow_scale", "value"), &DynamicSkyPlanet::set_glow_scale);
	ClassDB::bind_method(D_METHOD("get_glow_scale"), &DynamicSkyPlanet::get_glow_scale);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "glow_scale", PROPERTY_HINT_RANGE, "0.1,8.0,0.01"), "set_glow_scale", "get_glow_scale");

	ADD_GROUP("Lighting", "");
	ClassDB::bind_method(D_METHOD("set_light_enabled", "value"), &DynamicSkyPlanet::set_light_enabled);
	ClassDB::bind_method(D_METHOD("get_light_enabled"), &DynamicSkyPlanet::get_light_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "light_enabled", PROPERTY_HINT_NONE, ""), "set_light_enabled", "get_light_enabled");

	ClassDB::bind_method(D_METHOD("set_light_color", "value"), &DynamicSkyPlanet::set_light_color);
	ClassDB::bind_method(D_METHOD("get_light_color"), &DynamicSkyPlanet::get_light_color);
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "light_color", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_light_color", "get_light_color");

	ClassDB::bind_method(D_METHOD("set_light_energy", "value"), &DynamicSkyPlanet::set_light_energy);
	ClassDB::bind_method(D_METHOD("get_light_energy"), &DynamicSkyPlanet::get_light_energy);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "light_energy", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,or_greater"), "set_light_energy", "get_light_energy");

	ClassDB::bind_method(D_METHOD("set_light_shadows_enabled", "value"), &DynamicSkyPlanet::set_light_shadows_enabled);
	ClassDB::bind_method(D_METHOD("get_light_shadows_enabled"), &DynamicSkyPlanet::get_light_shadows_enabled);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "light_shadows_enabled", PROPERTY_HINT_NONE, ""), "set_light_shadows_enabled", "get_light_shadows_enabled");

	ClassDB::bind_method(D_METHOD("set_weather_lighting", "value"), &DynamicSkyPlanet::set_weather_lighting);
	ClassDB::bind_method(D_METHOD("get_weather_lighting"), &DynamicSkyPlanet::get_weather_lighting);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "weather_lighting", PROPERTY_HINT_RANGE, "0.0,4.0,0.01,or_greater"), "set_weather_lighting", "get_weather_lighting");

	ClassDB::bind_static_method(get_class_static(), D_METHOD("resolve", "planets", "sun_direction", "moon_direction"), &DynamicSkyPlanet::resolve);
	BIND_CONSTANT(MAX_VISIBLE_PLANETS);
	BIND_CONSTANT(MAX_LIGHT_SOURCES);
}

void DynamicSkyPlanet::_validate_property(PropertyInfo &p_property) const {
	const StringName &name = p_property.name;
	if ((placement == MANUAL && (name == StringName("relative_target") || name == StringName("relative_to") ||
				name == StringName("azimuth_offset_degrees") || name == StringName("elevation_offset_degrees"))) ||
			(relative_target != PLANET && name == StringName("relative_to")) ||
			(!enabled && (name == StringName("texture") || name == StringName("radius_degrees") || name == StringName("color") ||
				name == StringName("texture_rotation_degrees") || name == StringName("disk_softness") || name == StringName("glow_strength") ||
				name == StringName("glow_color") || name == StringName("glow_scale"))) ||
			(texture.is_null() && name == StringName("texture_rotation_degrees")) ||
			(glow_strength <= 0.0 && (name == StringName("glow_color") || name == StringName("glow_scale"))) ||
			(!light_enabled && (name == StringName("light_color") || name == StringName("light_energy") ||
				name == StringName("light_shadows_enabled") || name == StringName("weather_lighting")))) {
		p_property.usage &= ~PROPERTY_USAGE_EDITOR;
	}
}

void DynamicSkyPlanet::set_enabled(bool p_value) {
	enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyPlanet::set_planet_id(const StringName &p_value) {
	planet_id = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_placement(Placement p_value) {
	placement = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyPlanet::set_azimuth_degrees(double p_value) {
	azimuth_degrees = Math::fposmod(p_value, 360.0);
	emit_changed();
}

void DynamicSkyPlanet::set_elevation_degrees(double p_value) {
	elevation_degrees = CLAMP(p_value, -90.0, 90.0);
	emit_changed();
}

void DynamicSkyPlanet::set_relative_target(RelativeTarget p_value) {
	relative_target = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyPlanet::set_relative_to(const StringName &p_value) {
	relative_to = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_azimuth_offset_degrees(double p_value) {
	azimuth_offset_degrees = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_elevation_offset_degrees(double p_value) {
	elevation_offset_degrees = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_texture(const Ref<Texture2D> &p_value) {
	texture = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyPlanet::set_radius_degrees(double p_value) {
	radius_degrees = CLAMP(p_value, 0.0, 24.0);
	emit_changed();
}

void DynamicSkyPlanet::set_color(const Color &p_value) {
	color = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_texture_rotation_degrees(double p_value) {
	texture_rotation_degrees = Math::wrapf(p_value, -180.0, 180.0);
	emit_changed();
}

void DynamicSkyPlanet::set_disk_softness(double p_value) {
	disk_softness = CLAMP(p_value, 0.0, 0.75);
	emit_changed();
}

void DynamicSkyPlanet::set_glow_strength(double p_value) {
	glow_strength = MAX(p_value, 0.0);
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyPlanet::set_glow_color(const Color &p_value) {
	glow_color = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_glow_scale(double p_value) {
	glow_scale = CLAMP(p_value, 0.1, 8.0);
	emit_changed();
}

void DynamicSkyPlanet::set_light_enabled(bool p_value) {
	light_enabled = p_value;
	notify_property_list_changed();
	emit_changed();
}

void DynamicSkyPlanet::set_light_color(const Color &p_value) {
	light_color = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_light_energy(double p_value) {
	light_energy = Math::is_finite(p_value) ? MAX(p_value, 0.0) : 0.0;
	emit_changed();
}

void DynamicSkyPlanet::set_light_shadows_enabled(bool p_value) {
	light_shadows_enabled = p_value;
	emit_changed();
}

void DynamicSkyPlanet::set_weather_lighting(double p_value) {
	weather_lighting = Math::is_finite(p_value) ? MAX(p_value, 0.0) : 0.0;
	emit_changed();
}

Dictionary DynamicSkyPlanet::resolve(const TypedArray<DynamicSkyPlanet> &p_planets, const Vector3 &p_sun_direction, const Vector3 &p_moon_direction) {
	return SkyPlanetResolverNative::resolve(p_planets, p_sun_direction, p_moon_direction);
}

void SkyPlanetResolverNative::_bind_methods() {
	ClassDB::bind_static_method("SkyPlanetResolverNative", D_METHOD("resolve", "planets", "sun_direction", "moon_direction"), &SkyPlanetResolverNative::resolve);
}

Dictionary SkyPlanetResolverNative::resolve(const Array &p_planets, const Vector3 &p_sun, const Vector3 &p_moon) {
	PackedStringArray warnings;
	Dictionary anchors;
	for (int index = 0; index < p_planets.size(); ++index) {
		const Ref<Resource> planet = p_planets[index];
		if (planet.is_null()) {
			continue;
		}
		const StringName id = planet->get("planet_id");
		if (id == StringName()) {
			continue;
		}
		if (anchors.has(id)) {
			const Ref<Resource> existing = anchors[id];
			if (existing.is_valid()) {
				warnings.append("Additional Planets has more than one planet with ID '" + String(id) + "'.");
			}
			anchors[id] = Variant();
		} else {
			anchors[id] = planet;
		}
	}

	int visible_count = 0;
	int light_count = 0;
	std::vector<VisiblePlanet> visible;
	TypedArray<Dictionary> lights;
	const Vector2 sun_angles = bearing(p_sun);
	const Vector2 moon_angles = bearing(p_moon);
	for (int index = 0; index < p_planets.size(); ++index) {
		const Ref<Resource> planet = p_planets[index];
		if (planet.is_null()) {
			continue;
		}
		const double radius = planet->get("radius_degrees");
		const bool draw = bool(planet->get("enabled")) && radius > 0.0 && ++visible_count <= MAX_VISIBLE_PLANETS;
		const bool light = bool(planet->get("light_enabled")) && double(planet->get("light_energy")) > 0.0 && ++light_count <= MAX_LIGHT_SOURCES;
		if (!draw && !light) {
			continue;
		}
		const StringName id = planet->get("planet_id");
		const String label = id == StringName() ? String("Planet ") + String::num_int64(index + 1) : String(id);
		const Vector2 angles = resolve_angles(planet, anchors, sun_angles, moon_angles, warnings, label);
		if (draw) {
			visible.push_back({ planet, angles, radius });
		}
		if (light) {
			Dictionary entry;
			entry[StringName("planet")] = planet;
			entry[StringName("direction")] = direction(angles);
			lights.append(entry);
		}
	}
	if (visible_count > MAX_VISIBLE_PLANETS) {
		warnings.append(String("Additional Planets draws the first ") + String::num_int64(MAX_VISIBLE_PLANETS) + " visible entries.");
	}
	if (light_count > MAX_LIGHT_SOURCES) {
		warnings.append(String("Additional Planets casts light from the first ") + String::num_int64(MAX_LIGHT_SOURCES) + " entries with lighting enabled.");
	}

	Dictionary parameters;
	if (!visible.empty()) {
		std::stable_sort(visible.begin(), visible.end(), [](const VisiblePlanet &a, const VisiblePlanet &b) { return a.radius < b.radius; });
		PackedVector4Array shapes;
		PackedVector4Array appearances;
		PackedVector4Array optics;
		PackedVector4Array glow_colors;
		parameters[StringName("additional_planet_count")] = int(visible.size());
		for (int index = 0; index < int(visible.size()); ++index) {
			const VisiblePlanet &entry = visible[index];
			const Ref<Resource> &planet = entry.planet;
			const Vector3 viewer = direction(entry.angles);
			const Color tint = Color(planet->get("color")).srgb_to_linear();
			const Color glow = Color(planet->get("glow_color")).srgb_to_linear();
			shapes.append(Vector4(viewer.x, viewer.y, viewer.z, entry.radius));
			appearances.append(Vector4(tint.r, tint.g, tint.b, Math::deg_to_rad(double(planet->get("texture_rotation_degrees")))));
			optics.append(Vector4(planet->get("disk_softness"), planet->get("glow_strength"), planet->get("glow_scale"), 0.0));
			glow_colors.append(Vector4(glow.r, glow.g, glow.b, 0.0));
			parameters[StringName(String("additional_planet_texture_") + String::num_int64(index))] = planet->get("texture");
		}
		shapes.resize(MAX_VISIBLE_PLANETS);
		appearances.resize(MAX_VISIBLE_PLANETS);
		optics.resize(MAX_VISIBLE_PLANETS);
		glow_colors.resize(MAX_VISIBLE_PLANETS);
		parameters[StringName("additional_planet_shapes")] = shapes;
		parameters[StringName("additional_planet_appearances")] = appearances;
		parameters[StringName("additional_planet_optics")] = optics;
		parameters[StringName("additional_planet_glow_colors")] = glow_colors;
	}

	Dictionary result;
	result[StringName("parameters")] = parameters;
	result[StringName("warnings")] = warnings;
	result[StringName("lights")] = lights;
	return result;
}

} // namespace dynamic_sky
