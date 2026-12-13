#pragma once

#include "scene/resources/weather_material_3d.h"

// Keep shared standard material settings intact when making a weather-aware copy.
inline Ref<WeatherMaterial3D> crimson_copy_weather_material(const Ref<BaseMaterial3D> &p_source) {
	const Ref<WeatherMaterial3D> weather = p_source;
	if (weather.is_valid()) {
		return weather->duplicate();
	}

	Ref<WeatherMaterial3D> result;
	result.instantiate();
	if (p_source.is_null()) {
		return result;
	}

	List<PropertyInfo> properties;
	result->get_property_list(&properties);
	for (const PropertyInfo &property : properties) {
		if (!(property.usage & PROPERTY_USAGE_STORAGE) || property.name == SNAME("resource_path") || property.name == SNAME("resource_scene_unique_id")) {
			continue;
		}
		bool available = false;
		const Variant value = p_source->get(property.name, &available);
		if (available) {
			result->set(property.name, value);
		}
	}
	if (Object::cast_to<ORMMaterial3D>(p_source.ptr())) {
		const Ref<Texture2D> orm = p_source->get_texture(BaseMaterial3D::TEXTURE_ORM);
		result->set_texture(BaseMaterial3D::TEXTURE_AMBIENT_OCCLUSION, orm);
		result->set_texture(BaseMaterial3D::TEXTURE_ROUGHNESS, orm);
		result->set_texture(BaseMaterial3D::TEXTURE_METALLIC, orm);
		result->set_ao_texture_channel(BaseMaterial3D::TEXTURE_CHANNEL_RED);
		result->set_roughness_texture_channel(BaseMaterial3D::TEXTURE_CHANNEL_GREEN);
		result->set_metallic_texture_channel(BaseMaterial3D::TEXTURE_CHANNEL_BLUE);
	}
	return result;
}
