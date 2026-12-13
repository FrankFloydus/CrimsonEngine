#pragma once

#include "weather_profile.hpp"

namespace dynamic_sky {

class DynamicSkyStartWeatherOverrides : public DynamicSkyWeather {
	GDCLASS(DynamicSkyStartWeatherOverrides, DynamicSkyWeather)

	int64_t override_fields = 0;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_override_fields(int64_t p_mask);
	int64_t get_override_fields() const { return override_fields; }
	void initialize_from(const Ref<DynamicSkyWeather> &p_profile);
	Ref<DynamicSkyWeather> resolve(const Ref<DynamicSkyWeather> &p_profile);
};

void register_start_weather_override_types();

} // namespace dynamic_sky
