#pragma once

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/vector4.hpp>

#include <vector>

namespace dynamic_sky {

class WeatherSoundLayers {
	struct Voice {
		godot::Ref<godot::Resource> layer;
		godot::Ref<godot::Resource> sound;
		double weight = 0.0;
		double level = 0.0;
		double next_event = 0.0;
		int64_t loop_token = 0;
	};

	std::vector<Voice> voices;
	std::vector<int64_t> events;
	double elapsed = 0.0;

public:
	void begin_profiles();
	void add_profile(const godot::TypedArray<godot::Resource> &p_layers, double p_weight);
	bool is_active() const { return !voices.empty() || !events.empty(); }
	void tick(godot::Node &p_manager, godot::RandomNumberGenerator &p_random, const godot::StringName &p_bus,
			const godot::Vector3 &p_listener, const godot::Vector4 &p_conditions, double p_shelter, double p_delta);
	void stop(godot::Node *p_manager);
};

} // namespace dynamic_sky
