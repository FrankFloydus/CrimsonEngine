#include "weather_resources.hpp"

#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <algorithm>

namespace dynamic_sky {
namespace {

using Resources = SkyWeatherResourcesNative;

struct DepositSlot {
	const char *name;
	const char *material_override;
	const char *script_class;
	const char *default_path;
	const char *solid_prefix;
};

constexpr DepositSlot DEPOSITS[] = {
	{ "snow", "snow_override", "DynamicSkySurfaceDeposit", "res://addons/dynamic_sky/surfaces/deposits/snow_deposit.tres", "deposit_snow" },
	{ "dust", "dust_override", "DynamicSkySurfaceDeposit", "res://addons/dynamic_sky/surfaces/deposits/dust_deposit.tres", "deposit_dust" },
	{ "wet_surface", "wet_surface_override", "DynamicSkyWetSurfaceDeposit", "res://addons/dynamic_sky/surfaces/deposits/wet_surface_deposit.tres", nullptr },
	{ "puddles", "puddles_override", "DynamicSkyPuddleDeposit", "res://addons/dynamic_sky/surfaces/deposits/puddle_deposit.tres", nullptr },
};

constexpr const char *PROFILE_FIELDS[] = {
	"cloud_coverage", "daylight_cloud_transport", "fog_density", "fog_height_falloff", "fog_start_distance", "fog_amount",
	"rain", "snow", "snow_coverage_limit", "dust", "wind", "gustiness", "lightning_rate", "sheet_lightning_rate",
	"temperature_offset", "rain_dust_wash",
};

constexpr const char *CONFIGURATION_FIELDS[] = {
	"time_of_day", "day_length_seconds", "use_system_time", "latitude", "north_rotation", "cloud_drift_scale",
	"volumetric_quality", "cloud_mode", "color_mode", "day_temperature", "night_temperature", "sun_energy", "moon_energy",
	"daylight_color", "moon_light_color", "sunset_light_color", "drive_height_fog_from_weather", "day_fog_color",
	"night_fog_color", "overcast_fog_color", "dust_fog_color", "lightning_energy", "lightning_duration",
	"precipitation_surface_collision", "snow_contact_enabled", "wind_shake_enabled",
};

template <size_t N>
Dictionary pack_fields(Resource *p_resource, const char *const (&p_names)[N]) {
	Dictionary fields;
	if (p_resource) {
		for (const char *name : p_names) {
			const StringName property(name);
			fields[property] = p_resource->get(property);
		}
	}
	return fields;
}

Ref<Resource> match_script_type(const Ref<Resource> &p_resource, const StringName &p_class) {
	if (p_resource.is_valid()) {
		if (p_resource->is_class(p_class)) {
			return p_resource;
		}
		for (Ref<Script> script = p_resource->get_script(); script.is_valid(); script = script->get_base_script()) {
			if (script->get_global_name() == p_class) {
				return p_resource;
			}
		}
	}
	return Ref<Resource>();
}

bool assigned(const Variant &p_resource) {
	return Ref<Resource>(p_resource).is_valid();
}

void copy_weather_fields(Resource *p_target, Resource *p_source, const Array &p_fields, uint64_t p_mask) {
	for (int index = 0; index < p_fields.size() && index < 64; ++index) {
		if (!(p_mask & (uint64_t(1) << index))) {
			continue;
		}
		const StringName field = p_fields[index];
		Variant value = p_source->get(field);
		if (value.get_type() == Variant::OBJECT) {
			const Ref<Resource> modifier = match_script_type(value, "DynamicSkyModifier");
			if (modifier.is_valid()) {
				// Modifiers also own targets that may be shared with a saved preset.
				value = modifier->duplicate_deep(Resource::DEEP_DUPLICATE_ALL);
			}
		}
		p_target->set(field, value);
	}
}

} // namespace

void Resources::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("solid_deposit", "layer", "prefix"), &Resources::solid_deposit);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("wet_deposit", "layer"), &Resources::wet_deposit);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("puddle_deposit", "layer"), &Resources::puddle_deposit);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("deposit_catalog", "catalog", "snow", "dust", "wet", "puddles"), &Resources::deposit_catalog);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("time_band_contains", "hour", "start", "end"), &Resources::time_band_contains);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("dust_fog_radiance", "lighting", "sun_elevation", "moon_elevation", "sun_energy", "moon_energy", "dust_tint"),
			&Resources::dust_fog_radiance);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("configuration_scalars", "configuration"), &Resources::configuration_scalars);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("duplicate_factory_profile", "factory"), &Resources::duplicate_factory_profile);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("particle_distance_range", "distance", "fade"), &Resources::particle_distance_range);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("weather_profile_channels", "profile"), &Resources::weather_profile_channels);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("set_weather_profile_module_field", "profile", "slot", "field", "module_script", "value", "fallback"),
			&Resources::set_weather_profile_module_field);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("initialize_weather_overrides", "overrides", "profile", "fields"), &Resources::initialize_weather_overrides);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("resolve_weather_overrides", "overrides", "profile", "fields", "mask"), &Resources::resolve_weather_overrides);
}

Dictionary Resources::solid_deposit(Resource *p_layer, const String &p_prefix) {
	Dictionary values;
	if (!p_layer) {
		return values;
	}
	const Variant albedo = p_layer->get("albedo_texture");
	const Variant normal = p_layer->get("normal_texture");
	const Variant orm = p_layer->get("orm_texture");
	const Variant height = p_layer->get("height_texture");
	values[StringName(p_prefix + String("_albedo"))] = albedo;
	values[StringName(p_prefix + String("_normal"))] = normal;
	values[StringName(p_prefix + String("_orm"))] = orm;
	values[StringName(p_prefix + String("_height"))] = height;
	values[StringName(p_prefix + String("_has_maps"))] = assigned(albedo) || assigned(normal) || assigned(orm);
	values[StringName(p_prefix + String("_tint"))] = p_layer->get("tint");
	values[StringName(p_prefix + String("_optics"))] = Vector4(p_layer->get("roughness"), p_layer->get("metallic"), p_layer->get("specular"), p_layer->get("occlusion_strength"));
	values[StringName(p_prefix + String("_geometry"))] = Vector4(p_layer->get("texture_scale"), p_layer->get("normal_strength"), p_layer->get("pattern_scale"), p_layer->get("coverage_scale"));
	values[StringName(p_prefix + String("_height_influence"))] = assigned(height) ? p_layer->get("height_influence") : Variant(0.0);
	return values;
}

Dictionary Resources::wet_deposit(Resource *p_layer) {
	Dictionary values;
	if (!p_layer) {
		return values;
	}
	const Variant albedo = p_layer->get("albedo_texture");
	const Variant normal = p_layer->get("normal_texture");
	const Variant orm = p_layer->get("orm_texture");
	values[StringName("deposit_wet_albedo")] = albedo;
	values[StringName("deposit_wet_normal")] = normal;
	values[StringName("deposit_wet_orm")] = orm;
	values[StringName("deposit_wet_has_maps")] = assigned(albedo) || assigned(normal) || assigned(orm);
	values[StringName("deposit_wet_tint")] = p_layer->get("tint");
	values[StringName("deposit_wet_optics")] = Vector4(p_layer->get("roughness"), p_layer->get("metallic_scale"), p_layer->get("specular_scale"), p_layer->get("occlusion_strength"));
	values[StringName("deposit_wet_geometry")] = Vector4(p_layer->get("texture_scale"), p_layer->get("normal_strength"), p_layer->get("coverage_scale"), p_layer->get("wall_coverage"));
	values[StringName("deposit_wet_finish")] = Vector2(p_layer->get("clearcoat"), p_layer->get("ripple_strength"));
	values[StringName("deposit_dust_water_absorption")] = p_layer->get("dust_water_absorption");
	return values;
}

Dictionary Resources::puddle_deposit(Resource *p_layer) {
	Dictionary values;
	if (!p_layer) {
		return values;
	}
	const Variant coverage = p_layer->get("coverage_texture");
	const Variant normal = p_layer->get("normal_texture");
	values[StringName("deposit_puddle_coverage")] = coverage;
	values[StringName("deposit_puddle_normal")] = normal;
	values[StringName("deposit_puddle_has_coverage")] = assigned(coverage);
	values[StringName("deposit_puddle_has_normal")] = assigned(normal);
	values[StringName("deposit_puddle_tint")] = p_layer->get("tint");
	values[StringName("deposit_puddle_optics")] = Vector4(p_layer->get("roughness"), p_layer->get("specular"), p_layer->get("normal_strength"), p_layer->get("normal_scale"));
	values[StringName("deposit_puddle_placement")] = Vector4(p_layer->get("pattern_scale"), p_layer->get("coverage_threshold"), p_layer->get("cavity_bias"), p_layer->get("coverage_scale"));
	values[StringName("deposit_puddle_ripples")] = Vector2(p_layer->get("ripple_strength"), p_layer->get("ripple_scale"));
	return values;
}

Dictionary Resources::deposit_catalog(Resource *p_catalog, const Ref<Resource> &p_snow,
		const Ref<Resource> &p_dust, const Ref<Resource> &p_wet, const Ref<Resource> &p_puddles) {
	const Ref<Resource> overrides[] = { p_snow, p_dust, p_wet, p_puddles };
	Dictionary values;
	for (size_t index = 0; index < std::size(DEPOSITS); ++index) {
		const DepositSlot &slot = DEPOSITS[index];
		Ref<Resource> layer = match_script_type(overrides[index], slot.script_class);
		if (layer.is_null() && p_catalog) {
			layer = p_catalog->get(slot.name);
		}
		if (layer.is_null()) {
			layer = ResourceLoader::get_singleton()->load(slot.default_path);
		}
		if (layer.is_valid()) {
			const Dictionary uniforms = slot.solid_prefix ? layer->call("get_shader_parameters", slot.solid_prefix) : layer->call("get_shader_parameters");
			values.merge(uniforms);
		}
	}
	return values;
}

Dictionary Resources::apply_deposit_catalog(const Ref<Resource> &p_catalog, const Ref<Resource> &p_source) {
	if (p_catalog.is_null()) {
		return Dictionary();
	}
	Ref<Resource> overrides[std::size(DEPOSITS)];
	if (p_source.is_valid() && p_source->is_class("WeatherMaterial3D")) {
		for (size_t index = 0; index < std::size(DEPOSITS); ++index) {
			const DepositSlot &slot = DEPOSITS[index];
			overrides[index] = match_script_type(p_source->get(slot.material_override), slot.script_class);
		}
	}
	Dictionary result = p_catalog->call("get_shader_parameters", overrides[0], overrides[1], overrides[2], overrides[3]);
	if (p_source.is_valid()) {
		result[StringName("dread_deposit_response")] = Vector4(
				p_source->get_meta("dread_snow_response", 1.0), p_source->get_meta("dread_dust_response", 1.0),
				p_source->get_meta("dread_snow_max_slope", 55.0), p_source->get_meta("dread_dust_max_slope", 35.0));
	}
	return result;
}

bool Resources::time_band_contains(double p_hour, double p_start, double p_end) {
	if (p_start <= p_end) {
		return p_hour >= p_start && p_hour < p_end;
	}
	return p_hour >= p_start || p_hour < p_end;
}

Color Resources::dust_fog_radiance(Resource *p_lighting, double p_sun_elevation, double p_moon_elevation,
		double p_sun_energy, double p_moon_energy, const Color &p_dust_tint) {
	if (!p_lighting) {
		return Color(0.0, 0.0, 0.0, 1.0);
	}
	constexpr float REFERENCE_SUN_ENERGY = 1.25f;
	constexpr float REFERENCE_MOON_ENERGY = 0.0485f;
	const Color reference = Color(0.62f, 0.53f, 0.43f).srgb_to_linear();
	const double night = 1.0 - Math::smoothstep(-0.15, 0.0, p_sun_elevation);
	Color radiance = Color(p_lighting->get("night_ambient")).srgb_to_linear() * night;
	const Ref<Gradient> solar = p_lighting->get("solar_scattering");
	if (solar.is_valid()) {
		radiance += solar->sample(std::clamp(0.5 + 0.5 * p_sun_elevation, 0.0, 1.0)).srgb_to_linear() * (p_sun_energy / REFERENCE_SUN_ENERGY);
	}
	const Ref<Gradient> lunar = p_lighting->get("lunar_scattering");
	if (lunar.is_valid() && night > 0.0 && p_moon_elevation > 0.0) {
		radiance += lunar->sample(std::min(p_moon_elevation, 1.0)).srgb_to_linear() * (night * p_moon_energy / REFERENCE_MOON_ENERGY);
	}
	radiance *= p_dust_tint.srgb_to_linear() / reference;
	radiance.a = 1.0f;
	return radiance;
}

Dictionary Resources::configuration_scalars(Resource *p_config) {
	return pack_fields(p_config, CONFIGURATION_FIELDS);
}

Ref<Resource> Resources::duplicate_factory_profile(const Ref<Resource> &p_factory) {
	return p_factory.is_valid() ? p_factory->duplicate(true) : Ref<Resource>();
}

Vector2 Resources::particle_distance_range(double p_distance, double p_fade) {
	return Vector2(std::max(p_distance - p_fade, 0.0), p_distance);
}

Dictionary Resources::weather_profile_channels(Resource *p_profile) {
	return pack_fields(p_profile, PROFILE_FIELDS);
}

void Resources::set_weather_profile_module_field(Resource *p_profile, const StringName &p_slot, const StringName &p_field,
		const Ref<Script> &p_script, const Variant &p_value, const Variant &p_fallback) {
	if (!p_profile) {
		return;
	}
	Ref<Resource> module = p_profile->get(p_slot);
	if (module.is_valid()) {
		module->set(p_field, p_value);
		return;
	}
	if (p_script.is_valid() && p_value != p_fallback) {
		module = p_script->call("new");
		if (module.is_valid()) {
			module->set(p_field, p_value);
			if (module->get(p_field) != p_fallback) {
				if (p_slot == StringName("snow_module")) {
					module->set("snow_coverage_limit", p_profile->get("snow_coverage_without_module"));
				}
				p_profile->set(p_slot, module);
				return;
			}
		}
	}
	p_profile->emit_changed();
}

void Resources::initialize_weather_overrides(Resource *p_overrides, Resource *p_profile, const Array &p_fields) {
	if (p_overrides && p_profile) {
		copy_weather_fields(p_overrides, p_profile, p_fields, UINT64_MAX);
	}
}

Ref<Resource> Resources::resolve_weather_overrides(Resource *p_overrides, const Ref<Resource> &p_profile, const Array &p_fields, int64_t p_mask) {
	if (p_mask == 0 || !p_overrides || p_profile.is_null()) {
		return p_profile;
	}
	const Ref<Resource> resolved = p_profile->duplicate();
	if (resolved.is_valid()) {
		copy_weather_fields(resolved.ptr(), p_overrides, p_fields, uint64_t(p_mask));
	}
	return resolved;
}

void register_weather_resource_types() {
	ClassDB::register_class<SkyWeatherResourcesNative>();
}

} // namespace dynamic_sky
