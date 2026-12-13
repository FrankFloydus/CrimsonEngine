#include "audio.hpp"
#include "audio_settings.hpp"

#include <cmath>

#include <godot_cpp/classes/audio_listener3d.hpp>
#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>

namespace dynamic_sky {
using namespace godot;

namespace {
constexpr const char *layer_labels[] = { "Rain", "Snow", "Wind", "Dust", "Whistle", "Thunder" };
constexpr const char *directions[] = { "East", "West", "South", "North" };
constexpr double full_turn = 6.283185307179586;

StringName add_bus(AudioServer *server, const String &label, const StringName &send) {
	const int index = server->get_bus_count();
	server->add_bus();
	server->set_bus_name(index, label);
	server->set_bus_send(index, send);
	return StringName(label);
}

void remove_bus(AudioServer *server, const StringName &label) {
	const int index = server->get_bus_index(label);
	if (index > 0) {
		server->remove_bus(index);
	}
}

double close_rain_gain(double rain) {
	return 0.09 * Math::min(rain / 0.4, 1.0);
}

double rain_without_close(double rain, double close) {
	return std::sqrt(Math::max(rain * rain - close * close, 0.0));
}
} // namespace

void register_audio_types() {
	ClassDB::register_class<DynamicSkyWeatherAudioClips>();
	ClassDB::register_class<DynamicSkyWeatherAudioSettings>();
	ClassDB::register_class<SkyWeatherAudioNative>();
	ClassDB::register_class<SkyCardinalWeatherBedsNative>();
	ClassDB::register_class<SkyRadialThunderNative>();
	ClassDB::register_class<DynamicSkyWeatherAudioPortal>();
}

void WeatherAudioBuses::create(uint64_t rig_id) {
	AudioServer *server = AudioServer::get_singleton();
	const String name = String("Dynamic Sky ") + String::num_int64(rig_id);
	const StringName weather_bus("Weather");
	master = add_bus(server, name, server->get_bus_index(weather_bus) >= 0 ? weather_bus : StringName("Master"));
	for (size_t layer = 0; layer < layer_count; ++layer) {
		const String label = name + String(" ") + String(layer_labels[layer]);
		outdoor[layer] = add_bus(server, label, master);
		sheltered[layer] = add_bus(server, label + String(" Sheltered"), outdoor[layer]);
	}
}

void WeatherAudioBuses::set_overlay_cutoff(double p_cutoff) {
	AudioServer *server = AudioServer::get_singleton();
	if (overlays == StringName()) {
		overlays = add_bus(server, String(master) + " Layers", master);
		overlay_filter.instantiate();
		server->add_bus_effect(server->get_bus_index(overlays), overlay_filter);
	}
	const double current = overlay_filter->get_cutoff();
	if (Math::abs(current - p_cutoff) > 5.0 || (p_cutoff == filter_bypass_hz && current != p_cutoff)) {
		overlay_filter->set_cutoff(p_cutoff);
	}
	const int index = server->get_bus_index(overlays);
	const bool enabled = p_cutoff < filter_bypass_hz - 10.0;
	if (server->is_bus_effect_enabled(index, 0) != enabled) {
		server->set_bus_effect_enabled(index, 0, enabled);
	}
}

StringName WeatherAudioBuses::route(AudioLayer layer, bool sheltered_voice) const {
	if (!is_active()) {
		return StringName("Master");
	}
	return sheltered_voice ? sheltered[size_t(layer)] : outdoor[size_t(layer)];
}

void WeatherAudioBuses::set_enabled(bool value) {
	AudioServer *server = AudioServer::get_singleton();
	server->set_bus_mute(server->get_bus_index(master), !value);
}

void WeatherAudioBuses::set_master_gain(double value) {
	AudioServer *server = AudioServer::get_singleton();
	server->set_bus_volume_db(server->get_bus_index(master), value);
}

void WeatherAudioBuses::set_layer_gain(AudioLayer layer, double value) {
	AudioServer *server = AudioServer::get_singleton();
	server->set_bus_volume_db(server->get_bus_index(outdoor[size_t(layer)]), value);
}

void WeatherAudioBuses::set_indoor_mix(double gain_db, double cutoff_hz) {
	AudioServer *server = AudioServer::get_singleton();
	const bool filter_enabled = cutoff_hz < filter_bypass_hz;
	for (size_t layer = 0; layer < layer_count; ++layer) {
		const int index = server->get_bus_index(sheltered[layer]);
		server->set_bus_volume_db(index, gain_db);
		if (filter_enabled) {
			if (filters[layer].is_null()) {
				filters[layer].instantiate();
				server->add_bus_effect(index, filters[layer]);
			}
			filters[layer]->set_cutoff(cutoff_hz);
		}
		if (filters[layer].is_valid()) {
			server->set_bus_effect_enabled(index, 0, filter_enabled);
		}
	}
}

void WeatherAudioBuses::release() {
	if (!is_active()) {
		return;
	}
	AudioServer *server = AudioServer::get_singleton();
	remove_bus(server, overlays);
	overlays = StringName();
	overlay_filter.unref();
	for (size_t index = layer_count; index > 0; --index) {
		const size_t layer = index - 1;
		remove_bus(server, sheltered[layer]);
		remove_bus(server, outdoor[layer]);
		filters[layer].unref();
	}
	remove_bus(server, master);
	master = StringName();
}

double AudioOpenness::in_direction(const Vector3 &heading) const {
	const Vector2 weights(std::abs(heading.x), std::abs(heading.z));
	const double total = weights.x + weights.y;
	if (total <= 0.0001) {
		return global;
	}
	const Vector2 along(heading.x >= 0.0 ? cardinal.x : cardinal.y, heading.z >= 0.0 ? cardinal.z : cardinal.w);
	return along.dot(weights) / total;
}

CardinalAudioOcclusion::CardinalAudioOcclusion() {
	constexpr int azimuth_steps = 12;
	constexpr int elevation_steps = 4;
	const double cone_cosine = std::cos(Math::deg_to_rad(5.0));
	const Vector3 up(0, 1, 0);
	Ref<RandomNumberGenerator> random;
	random.instantiate();
	random->set_seed(955223);
	query.instantiate();
	query->set_hit_from_inside(true);
	for (int bearing = 0; bearing < azimuth_steps; ++bearing) {
		for (int elevation = 0; elevation < elevation_steps; ++elevation) {
			const double azimuth = full_turn * (bearing + 0.35 * elevation) / azimuth_steps;
			const Vector3 horizontal(std::sin(azimuth), 0.0, -std::cos(azimuth));
			const Vector3 direction = horizontal.lerp(up, elevation / (elevation_steps - 0.5)).normalized();
			const double cosine = random->randf_range(cone_cosine, 1.0);
			const double sine = std::sqrt(Math::max(1.0 - cosine * cosine, 0.0));
			const Vector3 tangent = up.cross(direction).normalized();
			const Vector3 bitangent = direction.cross(tangent);
			const double angle = random->randf_range(0.0, full_turn);
			Vector3 jittered = direction * cosine + (tangent * std::cos(angle) + bitangent * std::sin(angle)) * sine;
			jittered.y = Math::max(jittered.y, real_t(0.0));
			const Vector3 offset = jittered.normalized() * trace_distance * random->randf_range(0.9, 1.1);
			offsets[bearing * elevation_steps + elevation] = offset;
			positive_total += offset.max(Vector3());
			negative_total += (-offset).max(Vector3());
		}
	}
}

AudioOpenness CardinalAudioOcclusion::sample(PhysicsDirectSpaceState3D *space, const Vector3 &origin, uint32_t mask,
		const TypedArray<RID> &exclude, double distance) {
	AudioOpenness openness;
	if (!space || mask == 0) {
		return openness;
	}
	query->set_collision_mask(mask);
	query->set_exclude(exclude);
	query->set_from(origin);
	const double distance_scale = distance / trace_distance;
	int hits = 0;
	Vector3 positive_hit;
	Vector3 negative_hit;
	for (const Vector3 &offset : offsets) {
		query->set_to(origin + offset * distance_scale);
		const Dictionary hit = space->intersect_ray(query);
		if (hit.is_empty()) {
			continue;
		}
		const Vector3 normal = hit["normal"];
		// Shallow hits on rising ground should leave the listener outside.
		if (normal.y >= 0.5 && offset.y < offset.length() * 0.65) {
			continue;
		}
		++hits;
		positive_hit += offset.max(Vector3());
		negative_hit += (-offset).max(Vector3());
	}
	const double hit_fraction = double(hits) / offsets.size();
	openness.global = 1.0 - Math::clamp(Math::inverse_lerp(0.20, 0.90, hit_fraction), 0.0, 1.0);
	const Vector3 positive = Vector3(1, 1, 1) - positive_hit / positive_total;
	const Vector3 negative = Vector3(1, 1, 1) - negative_hit / negative_total.max(Vector3(0.0001, 0.0001, 0.0001));
	openness.upward = Math::clamp(double(positive.y), 0.0, 1.0);
	openness.cardinal = Vector4(positive.x, negative.x, positive.z, negative.z).clamp(Vector4(), Vector4(1, 1, 1, 1));
	return openness;
}

Ref<AudioStream> audio_stream_with_loop(const Ref<AudioStream> &stream, bool loop) {
	Ref<AudioStreamWAV> wave = stream;
	if (wave.is_valid()) {
		if ((wave->get_loop_mode() != AudioStreamWAV::LOOP_DISABLED) != loop) {
			wave = wave->duplicate();
			wave->set_loop_mode(loop ? AudioStreamWAV::LOOP_FORWARD : AudioStreamWAV::LOOP_DISABLED);
			if (loop) {
				wave->set_loop_begin(0);
				wave->set_loop_end(std::lround(wave->get_length() * wave->get_mix_rate()));
			}
		}
		return wave;
	}
	if (stream.is_valid()) {
		const Variant authored_loop = stream->get("loop");
		if (authored_loop.get_type() != Variant::NIL && bool(authored_loop) != loop) {
			Ref<AudioStream> copy = stream->duplicate();
			copy->set("loop", loop);
			return copy;
		}
	}
	return stream;
}

Node3D *audio_listener(Node3D *context, Node3D *requested) {
	if (requested && requested->is_inside_tree() && requested->get_world_3d() == context->get_world_3d()) {
		return requested;
	}
	Viewport *viewport = context->get_viewport();
	if (!viewport) {
		return nullptr;
	}
	if (AudioListener3D *listener = viewport->get_audio_listener_3d()) {
		return listener;
	}
	return viewport->get_camera_3d();
}

void SkyCardinalWeatherBedsNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_rain_start_phases", "phases"), &SkyCardinalWeatherBedsNative::set_rain_start_phases);
	ClassDB::bind_method(D_METHOD("get_rain_start_phases"), &SkyCardinalWeatherBedsNative::get_rain_start_phases);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "rain_start_phases"), "set_rain_start_phases", "get_rain_start_phases");
	ClassDB::bind_method(D_METHOD("set_wind_start_phases", "phases"), &SkyCardinalWeatherBedsNative::set_wind_start_phases);
	ClassDB::bind_method(D_METHOD("get_wind_start_phases"), &SkyCardinalWeatherBedsNative::get_wind_start_phases);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "wind_start_phases"), "set_wind_start_phases", "get_wind_start_phases");
}

void SkyCardinalWeatherBedsNative::_ready() {
	if (Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	whistle_random.instantiate();
	close_rain.bind(get_node_or_null(NodePath("CloseRain")), 0.0);
	whistle.bind(get_node_or_null(NodePath("WindWhistle")), 0.0);
	for (size_t index = 0; index < rain.size(); ++index) {
		rain[index].bind(get_node_or_null(NodePath(String("Rain") + String(directions[index]))), rain_start_phases[index]);
		wind[index].bind(get_node_or_null(NodePath(String("Wind") + String(directions[index]))), wind_start_phases[index]);
	}
}

void SkyCardinalWeatherBedsNative::route_buses(WeatherAudioBuses &buses) {
	close_rain.route(buses, AudioLayer::rain);
	whistle.route(buses, AudioLayer::whistle);
	for (size_t index = 0; index < rain.size(); ++index) {
		rain[index].route(buses, AudioLayer::rain);
		wind[index].route(buses, AudioLayer::wind);
	}
}

void SkyCardinalWeatherBedsNative::set_clips(const Dictionary &streams, bool configured) {
	const auto assign = [&streams, configured](auto &r_pair, const StringName &p_open, const StringName &p_sheltered) {
		r_pair.set_clips(streams.get(p_open, Variant()), streams.get(p_sheltered, Variant()),
				configured || streams.has(p_open) || streams.has(p_sheltered));
	};
	assign(close_rain, "close_rain", "close_rain_sheltered");
	assign(whistle, "whistle", "whistle_sheltered");
	for (size_t index = 0; index < rain.size(); ++index) {
		assign(rain[index], "rain", "rain_sheltered");
		assign(wind[index], "wind", "wind_sheltered");
	}
}

void SkyCardinalWeatherBedsNative::set_baked_indoor_gain(double gain) {
	close_rain.indoor_gain = gain;
	whistle.indoor_gain = gain;
	for (size_t index = 0; index < rain.size(); ++index) {
		rain[index].indoor_gain = gain;
		wind[index].indoor_gain = gain;
	}
}

void SkyCardinalWeatherBedsNative::advance_fades(double p_delta, double p_duration) {
	close_rain.advance_fade(p_delta, p_duration);
	whistle.advance_fade(p_delta, p_duration);
	for (size_t index = 0; index < rain.size(); ++index) {
		rain[index].advance_fade(p_delta, p_duration);
		wind[index].advance_fade(p_delta, p_duration);
	}
}

double SkyCardinalWeatherBedsNative::apply_basic_center_mix(double rain_level, Vector2 cover, bool rain_enabled, bool whistle_enabled, double strength, double gust) {
	stop_directional_beds();
	const double close_level = rain_enabled ? close_rain_gain(rain_level) : 0.0;
	close_rain.update(close_level, cover.x);
	update_whistle(strength, gust, cover.y, whistle_enabled);
	return rain_without_close(rain_level, close_level);
}

void SkyCardinalWeatherBedsNative::apply_mix(double rain_level, double wind_level, Vector4 rain_cover, Vector4 wind_cover, double close_cover,
		Vector2 wind_velocity, bool centered_enabled, double strength, double gust) {
	const double close_level = close_rain_gain(rain_level);
	close_rain.update(centered_enabled ? close_level : 0.0, close_cover);
	update_whistle(strength, gust, close_cover, centered_enabled);
	const double directional_rain = rain_without_close(rain_level, close_level);
	const Vector2 lean = -wind_velocity.normalized() * (strength / 25.0);
	const Vector4 weights = Vector4(1 + lean.x, 1 - lean.x, 1 + lean.y, 1 - lean.y).normalized();
	for (size_t index = 0; index < rain.size(); ++index) {
		rain[index].update(directional_rain * 0.5, rain_cover[index]);
		wind[index].update(wind_level * weights[index], wind_cover[index]);
	}
}

void SkyCardinalWeatherBedsNative::update_whistle(double wind_strength, double gust, double cover, bool enabled) {
	const double strength = Math::clamp(Math::inverse_lerp(6.0, 10.0, wind_strength), 0.0, 1.0);
	const double level = 0.7 * strength * strength * gust;
	if (!enabled || level <= 0.0 || Math::is_equal_approx(wind_strength, 6.0)) {
		whistle.stop();
		return;
	}
	AudioStreamPlayer *open = whistle.outdoor();
	AudioStreamPlayer *sheltered = whistle.sheltered();
	if (!open || !sheltered) {
		return;
	}
	if (!open->is_playing() && !sheltered->is_playing() && open->get_stream().is_valid()) {
		const double duration = open->get_stream()->get_length();
		if (duration > 0.0) {
			whistle.phase = whistle_random->randf_range(0.0, Math::min(15.0, duration * 0.99)) / duration;
		}
	}
	const double pitch = std::pow(2.0, gust - 1.0 - 2.0 / 12.0);
	whistle.set_pitch(pitch);
	whistle.update(level, cover, 0.0, 0.0000001);
}

void SkyCardinalWeatherBedsNative::stop_beds() {
	close_rain.stop();
	whistle.stop();
	stop_directional_beds();
}

void SkyCardinalWeatherBedsNative::stop_directional_beds() {
	for (size_t index = 0; index < rain.size(); ++index) {
		rain[index].stop();
		wind[index].stop();
	}
}

void DynamicSkyWeatherAudioPortal::_bind_methods() {
	ClassDB::bind_method(D_METHOD("openness_at", "distance"), &DynamicSkyWeatherAudioPortal::openness_at);
#define BIND_PORTAL_FIELD(m_type, m_name, m_hint, m_hint_string) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyWeatherAudioPortal::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyWeatherAudioPortal::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_hint_string), "set_" #m_name, "get_" #m_name)
	BIND_PORTAL_FIELD(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_PORTAL_FIELD(FLOAT, sample_range, PROPERTY_HINT_RANGE, "0,100,0.25,or_greater,suffix:m");
	BIND_PORTAL_FIELD(FLOAT, distance_falloff_exponent, PROPERTY_HINT_RANGE, "0,8,0.05,or_greater");
	BIND_PORTAL_FIELD(FLOAT, global_openness, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_PORTAL_FIELD(FLOAT, directional_openness, PROPERTY_HINT_RANGE, "0,1,0.01");
#undef BIND_PORTAL_FIELD
}

void DynamicSkyWeatherAudioPortal::_enter_tree() {
	if (!Engine::get_singleton()->is_editor_hint()) {
		add_to_group(StringName("dynamic_sky_weather_audio_portals"));
	}
}

Vector2 DynamicSkyWeatherAudioPortal::openness_at(double distance) const {
	if (!enabled || sample_range <= 0.0 || distance >= sample_range) {
		return Vector2();
	}
	const double attenuation = std::pow(1.0 - distance / sample_range, distance_falloff_exponent);
	return Vector2(global_openness, directional_openness) * attenuation;
}

} // namespace dynamic_sky
