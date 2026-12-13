#include "weather_sound_layers.hpp"

#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr double update_interval = 0.10;
constexpr double silent_level = 0.002;

double interval(const Ref<Resource> &p_layer, RandomNumberGenerator &p_random) {
	const double lower = p_layer->get("interval_min_seconds");
	const double upper = p_layer->get("interval_max_seconds");
	return p_random.randf_range(Math::max(lower, 0.2), Math::max(Math::max(lower, upper), 0.2));
}
} // namespace

void WeatherSoundLayers::begin_profiles() {
	for (Voice &voice : voices) {
		voice.weight = 0.0;
	}
}

void WeatherSoundLayers::add_profile(const TypedArray<Resource> &p_layers, double p_weight) {
	for (int64_t index = 0; index < p_layers.size(); ++index) {
		const Ref<Resource> layer = p_layers[index];
		const Ref<Resource> sound = layer.is_valid() ? Ref<Resource>(layer->get("sound")) : Ref<Resource>();
		if (sound.is_null()) {
			continue;
		}
		auto same_layer = std::find_if(voices.begin(), voices.end(), [&](const Voice &p_voice) {
			return p_voice.layer == layer && p_voice.sound == sound;
		});
		if (same_layer == voices.end()) {
			voices.push_back({ layer, sound, p_weight });
		} else {
			same_layer->weight = Math::min(same_layer->weight + p_weight, 1.0);
		}
	}
}

void WeatherSoundLayers::tick(Node &p_manager, RandomNumberGenerator &p_random, const StringName &p_bus,
		const Vector3 &p_listener, const Vector4 &p_conditions, double p_shelter, double p_delta) {
	elapsed += p_delta;
	if (elapsed < update_interval) {
		return;
	}
	const double step = elapsed;
	elapsed = 0.0;
	for (Voice &voice : voices) {
		const int driver = voice.layer->get("driver");
		double strength = 1.0;
		if (driver > 0 && driver <= 4) {
			const double start = voice.layer->get("start_at");
			const double full = voice.layer->get("full_at");
			const double value = p_conditions[driver - 1];
			strength = full > start ? Math::smoothstep(start, full, value) : double(value > start);
		}
		const double target = voice.weight * strength;
		voice.level = Math::lerp(voice.level, target, 1.0 - std::exp(-step / 0.30));
		const bool loops = voice.sound->get("loop");
		if (voice.level < silent_level) {
			voice.next_event = 0.0;
			if (voice.loop_token) {
				p_manager.call("stop_sound", voice.loop_token, 0.20);
				voice.loop_token = 0;
			}
			continue;
		}
		const double gain = Math::linear_to_db(voice.level) + double(voice.layer->get("gain_db")) +
				p_shelter * double(voice.layer->get("covered_gain_db"));
		if (loops) {
			if (voice.loop_token && bool(p_manager.call("is_sound_active", voice.loop_token))) {
				p_manager.call("set_sound_gain", voice.loop_token, gain);
			} else if (target >= silent_level) {
				voice.loop_token = p_manager.call("play_sound", voice.sound, p_bus, gain);
			}
			continue;
		}
		if (target < silent_level) {
			continue;
		}
		if (voice.next_event <= 0.0) {
			voice.next_event = interval(voice.layer, p_random);
		}
		voice.next_event -= step * target;
		if (voice.next_event > 0.0) {
			continue;
		}
		voice.next_event = interval(voice.layer, p_random);
		const double distance = voice.layer->get("distance_m");
		int64_t token;
		if (distance > 0.0) {
			const double angle = p_random.randf_range(0.0, Math::TAU);
			const Vector3 location = p_listener + Vector3(std::cos(angle) * distance, 0.0, std::sin(angle) * distance);
			token = p_manager.call("play_sound_at", voice.sound, location, p_bus, gain);
		} else {
			token = p_manager.call("play_sound", voice.sound, p_bus, gain);
		}
		if (token > 0) {
			events.push_back(token);
		}
	}
	voices.erase(std::remove_if(voices.begin(), voices.end(), [](const Voice &p_voice) {
		return p_voice.weight == 0.0 && p_voice.level < silent_level;
	}), voices.end());
	events.erase(std::remove_if(events.begin(), events.end(), [&](int64_t p_token) {
		return !bool(p_manager.call("is_sound_active", p_token));
	}), events.end());
}

void WeatherSoundLayers::stop(Node *p_manager) {
	if (p_manager) {
		for (Voice &voice : voices) {
			if (voice.loop_token) {
				p_manager->call("stop_sound", voice.loop_token);
			}
		}
		for (int64_t token : events) {
			p_manager->call("stop_sound", token);
		}
	}
	voices.clear();
	events.clear();
	elapsed = 0.0;
}

} // namespace dynamic_sky
