#pragma once

#include "surface_resources.hpp"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/shader_material.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyWeatherMaterialBridgeNative : public RefCounted {
	GDCLASS(SkyWeatherMaterialBridgeNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static bool is_bridge_supported(const Ref<Material> &p_source);
	static bool needs_render_material(const Ref<Material> &p_source);
	static bool has_foliage_wind(const Ref<Material> &p_source);
	static bool has_authored_snow(const Ref<Material> &p_source);
	static bool needs_weather_slot(const Ref<Material> &p_source, bool p_allow_weather);
	static Ref<ShaderMaterial> create_render_material(const Ref<Material> &p_source, const Ref<Resource> &p_catalog = Ref<Resource>());
	static bool sync_render_material(const Ref<Material> &p_source, const Ref<ShaderMaterial> &p_render_material, const Ref<Resource> &p_catalog = Ref<Resource>());
	static void set_parameter(const Ref<ShaderMaterial> &p_material, const StringName &p_parameter, const Variant &p_value);
};

class DynamicSkyMaterialTimeStyle : public Resource {
	GDCLASS(DynamicSkyMaterialTimeStyle, Resource)

	bool enabled = true;
	TypedArray<DynamicSkyMaterialTimeBand> bands;
	void set_enabled(bool p_enabled);
	bool get_enabled() const { return enabled; }
	void set_bands(const TypedArray<DynamicSkyMaterialTimeBand> &p_bands);
	TypedArray<DynamicSkyMaterialTimeBand> get_bands() const { return bands; }

protected:
	static void _bind_methods();

public:
	Ref<DynamicSkyMaterialTimeBand> band_at(double p_hour) const;
	static void apply_to(const Ref<Material> &p_source, const Ref<ShaderMaterial> &p_render_material, double p_hour);
};

void register_material_bridge_types();
void clear_material_shader_cache();

} // namespace dynamic_sky
