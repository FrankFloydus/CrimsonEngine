#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/script.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyWeatherResourcesNative : public RefCounted {
	GDCLASS(SkyWeatherResourcesNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static Dictionary solid_deposit(Resource *p_layer, const String &p_prefix);
	static Dictionary wet_deposit(Resource *p_layer);
	static Dictionary puddle_deposit(Resource *p_layer);
	static Dictionary deposit_catalog(Resource *p_catalog, const Ref<Resource> &p_snow,
			const Ref<Resource> &p_dust, const Ref<Resource> &p_wet, const Ref<Resource> &p_puddles);
	static Dictionary apply_deposit_catalog(const Ref<Resource> &p_catalog, const Ref<Resource> &p_source);
	static bool time_band_contains(double p_hour, double p_start, double p_end);
	static Color dust_fog_radiance(Resource *p_lighting, double p_sun_elevation, double p_moon_elevation,
			double p_sun_energy, double p_moon_energy, const Color &p_dust_tint);
	static Dictionary configuration_scalars(Resource *p_config);
	static Ref<Resource> duplicate_factory_profile(const Ref<Resource> &p_factory);
	static Vector2 particle_distance_range(double p_distance, double p_fade);
	static Dictionary weather_profile_channels(Resource *p_profile);
	static void set_weather_profile_module_field(Resource *p_profile, const StringName &p_slot, const StringName &p_field,
			const Ref<Script> &p_script, const Variant &p_value, const Variant &p_fallback);
	static void initialize_weather_overrides(Resource *p_overrides, Resource *p_profile, const Array &p_fields);
	static Ref<Resource> resolve_weather_overrides(Resource *p_overrides, const Ref<Resource> &p_profile,
			const Array &p_fields, int64_t p_mask);
};

void register_weather_resource_types();

} // namespace dynamic_sky
