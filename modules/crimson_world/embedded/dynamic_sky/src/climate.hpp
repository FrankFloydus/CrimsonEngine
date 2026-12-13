#pragma once

#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/resource.hpp>

namespace dynamic_sky {

using namespace godot;

class SkyClimateNative : public RefCounted {
	GDCLASS(SkyClimateNative, RefCounted)

protected:
	static void _bind_methods();

public:
	static double weather_probability_weight(const Vector4 &p_weights, int64_t p_season);
	static double sample_interval(double p_minimum, double p_maximum, const Ref<RandomNumberGenerator> &p_random);
	static Vector4 get_season_weights(int p_mode, int p_season, double p_manual_blend, const Dictionary &p_date, double p_hour, double p_latitude);
	static double get_temperature_offset(const Vector4 &p_offsets, const Vector4 &p_weights);
	static Ref<Resource> sample_weather(int64_t p_season, const Array &p_probabilities, const Ref<RandomNumberGenerator> &p_random);
	static Ref<Resource> sample_weather_blended(const Vector4 &p_weights, const Array &p_probabilities, const Ref<RandomNumberGenerator> &p_random);
};

void register_climate_types();

} // namespace dynamic_sky
