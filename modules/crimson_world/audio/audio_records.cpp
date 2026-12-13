#include "audio_records.h"

#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "servers/audio/audio_server.h"

#include <cfloat>

namespace {

template <typename T>
void set_value(Resource &p_owner, T &r_current, const T &p_value) {
	if (r_current != p_value) {
		r_current = p_value;
		p_owner.emit_changed();
	}
}

void set_scalar(Resource &p_owner, float &r_current, float p_value, float p_minimum, float p_maximum) {
	ERR_FAIL_COND(!Math::is_finite(p_value));
	set_value(p_owner, r_current, CLAMP(p_value, p_minimum, p_maximum));
}

constexpr float MINIMUM_GAIN_DB = -80.0f;
constexpr float MAXIMUM_GAIN_DB = 24.0f;

} // namespace

#define BIND_AUDIO_FIELD(m_class, m_property, m_type, m_hint, m_range) \
	ClassDB::bind_method(D_METHOD("set_" #m_property, "value"), &m_class::set_##m_property); \
	ClassDB::bind_method(D_METHOD("get_" #m_property), &m_class::get_##m_property); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_property, m_hint, m_range), "set_" #m_property, "get_" #m_property)

void WorldSoundDescriptor::_bind_methods() {
	BIND_AUDIO_FIELD(WorldSoundDescriptor, stream, OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "AudioStream");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, bus, STRING_NAME, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, gain_db, FLOAT, PROPERTY_HINT_RANGE, "-80,24,0.1,suffix:dB");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, pitch_scale, FLOAT, PROPERTY_HINT_RANGE, "0.01,4,0.01");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, loop, BOOL, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, max_polyphony, INT, PROPERTY_HINT_RANGE, "1,64,1");
	ADD_GROUP("Spatial Attenuation", "");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, unit_size, FLOAT, PROPERTY_HINT_RANGE, "0.01,1000,0.01,or_greater,suffix:m");
	BIND_AUDIO_FIELD(WorldSoundDescriptor, max_distance, FLOAT, PROPERTY_HINT_RANGE, "0,1000,0.1,or_greater,suffix:m");
}

void WorldSoundDescriptor::_validate_property(PropertyInfo &p_property) const {
	const AudioServer *server = AudioServer::get_singleton();
	if (p_property.name != SNAME("bus") || server == nullptr) {
		return;
	}
	PackedStringArray buses;
	for (int index = 0; index < server->get_bus_count(); index++) {
		buses.push_back(server->get_bus_name(index));
	}
	p_property.hint = PROPERTY_HINT_ENUM_SUGGESTION;
	p_property.hint_string = String(",").join(buses);
}

void WorldSoundDescriptor::set_stream(const Ref<AudioStream> &p_value) {
	set_value(*this, stream, p_value);
}

void WorldSoundDescriptor::set_bus(const StringName &p_value) {
	set_value(*this, bus, p_value.is_empty() ? SNAME("Master") : p_value);
}

void WorldSoundDescriptor::set_gain_db(float p_value) {
	set_scalar(*this, gain_db, p_value, MINIMUM_GAIN_DB, MAXIMUM_GAIN_DB);
}

void WorldSoundDescriptor::set_pitch_scale(float p_value) {
	set_scalar(*this, pitch_scale, p_value, 0.01f, 4.0f);
}

void WorldSoundDescriptor::set_unit_size(float p_value) {
	set_scalar(*this, unit_size, p_value, 0.01f, FLT_MAX);
}

void WorldSoundDescriptor::set_max_distance(float p_value) {
	set_scalar(*this, max_distance, p_value, 0.0f, FLT_MAX);
}

void WorldSoundDescriptor::set_max_polyphony(int p_value) {
	set_value(*this, max_polyphony, CLAMP(p_value, 1, 64));
}

void WorldSoundDescriptor::set_loop(bool p_value) {
	set_value(*this, loop, p_value);
}

void WorldReverbProfile::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create_effect"), &WorldReverbProfile::create_effect);
	ADD_GROUP("Predelay", "predelay_");
	BIND_AUDIO_FIELD(WorldReverbProfile, predelay_msec, FLOAT, PROPERTY_HINT_RANGE, "0,500,1,suffix:ms");
	BIND_AUDIO_FIELD(WorldReverbProfile, predelay_feedback, FLOAT, PROPERTY_HINT_RANGE, "0,0.98,0.01");
	ADD_GROUP("Reverb", "");
	BIND_AUDIO_FIELD(WorldReverbProfile, room_size, FLOAT, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_AUDIO_FIELD(WorldReverbProfile, damping, FLOAT, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_AUDIO_FIELD(WorldReverbProfile, spread, FLOAT, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_AUDIO_FIELD(WorldReverbProfile, hipass, FLOAT, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_AUDIO_FIELD(WorldReverbProfile, dry, FLOAT, PROPERTY_HINT_RANGE, "0,1,0.01");
	BIND_AUDIO_FIELD(WorldReverbProfile, wet, FLOAT, PROPERTY_HINT_RANGE, "0,1,0.01");
}

void WorldReverbProfile::set_predelay_msec(float p_value) {
	set_scalar(*this, predelay_msec, p_value, 0.0f, 500.0f);
}

void WorldReverbProfile::set_predelay_feedback(float p_value) {
	set_scalar(*this, predelay_feedback, p_value, 0.0f, 0.98f);
}

void WorldReverbProfile::set_room_size(float p_value) {
	set_scalar(*this, room_size, p_value, 0.0f, 1.0f);
}

void WorldReverbProfile::set_damping(float p_value) {
	set_scalar(*this, damping, p_value, 0.0f, 1.0f);
}

void WorldReverbProfile::set_spread(float p_value) {
	set_scalar(*this, spread, p_value, 0.0f, 1.0f);
}

void WorldReverbProfile::set_hipass(float p_value) {
	set_scalar(*this, hipass, p_value, 0.0f, 1.0f);
}

void WorldReverbProfile::set_dry(float p_value) {
	set_scalar(*this, dry, p_value, 0.0f, 1.0f);
}

void WorldReverbProfile::set_wet(float p_value) {
	set_scalar(*this, wet, p_value, 0.0f, 1.0f);
}

Ref<AudioEffectReverb> WorldReverbProfile::create_effect() const {
	Ref<AudioEffectReverb> effect;
	effect.instantiate();
	effect->set_predelay_msec(predelay_msec);
	effect->set_predelay_feedback(predelay_feedback);
	effect->set_room_size(room_size);
	effect->set_damping(damping);
	effect->set_spread(spread);
	effect->set_hpf(hipass);
	effect->set_dry(dry);
	effect->set_wet(wet);
	return effect;
}

void WorldAcousticSpaceProfile::_bind_methods() {
	BIND_AUDIO_FIELD(WorldAcousticSpaceProfile, reverb, OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "WorldReverbProfile");
	BIND_AUDIO_FIELD(WorldAcousticSpaceProfile, ambience, OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "WorldSoundDescriptor");
}

void WorldAcousticSpaceProfile::set_reverb(const Ref<WorldReverbProfile> &p_value) {
	set_value(*this, reverb, p_value);
}

void WorldAcousticSpaceProfile::set_ambience(const Ref<WorldSoundDescriptor> &p_value) {
	set_value(*this, ambience, p_value);
}

void WorldMusicType::_bind_methods() {
	BIND_AUDIO_FIELD(WorldMusicType, tracks, ARRAY, PROPERTY_HINT_ARRAY_TYPE, "WorldSoundDescriptor");
	BIND_AUDIO_FIELD(WorldMusicType, weights, PACKED_FLOAT32_ARRAY, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_FIELD(WorldMusicType, priority, INT, PROPERTY_HINT_RANGE, "-100,100,1,or_less,or_greater");
	BIND_AUDIO_FIELD(WorldMusicType, one_shot, BOOL, PROPERTY_HINT_NONE, "");
	BIND_AUDIO_FIELD(WorldMusicType, fade_seconds, FLOAT, PROPERTY_HINT_RANGE, "0,30,0.01,or_greater,suffix:s");
	BIND_AUDIO_FIELD(WorldMusicType, duck_db, FLOAT, PROPERTY_HINT_RANGE, "-80,0,0.1,suffix:dB");
	ADD_GROUP("Silence Between Tracks", "silence_");
	BIND_AUDIO_FIELD(WorldMusicType, silence_min_seconds, FLOAT, PROPERTY_HINT_RANGE, "0,600,0.1,or_greater,suffix:s");
	BIND_AUDIO_FIELD(WorldMusicType, silence_max_seconds, FLOAT, PROPERTY_HINT_RANGE, "0,600,0.1,or_greater,suffix:s");
}

void WorldMusicType::set_tracks(const TypedArray<WorldSoundDescriptor> &p_value) {
	set_value(*this, tracks, p_value);
}

void WorldMusicType::set_weights(const PackedFloat32Array &p_value) {
	PackedFloat32Array normalized = p_value;
	for (int index = 0; index < p_value.size(); index++) {
		const float weight = p_value[index];
		if (!Math::is_finite(weight) || weight < 0.0f) {
			normalized.set(index, 0.0f);
		}
	}
	set_value(*this, weights, normalized);
}

void WorldMusicType::set_priority(int p_value) {
	set_value(*this, priority, p_value);
}

void WorldMusicType::set_fade_seconds(float p_value) {
	set_scalar(*this, fade_seconds, p_value, 0.0f, FLT_MAX);
}

void WorldMusicType::set_duck_db(float p_value) {
	set_scalar(*this, duck_db, p_value, MINIMUM_GAIN_DB, 0.0f);
}

void WorldMusicType::set_silence_min_seconds(float p_value) {
	set_scalar(*this, silence_min_seconds, p_value, 0.0f, FLT_MAX);
}

void WorldMusicType::set_silence_max_seconds(float p_value) {
	set_scalar(*this, silence_max_seconds, p_value, 0.0f, FLT_MAX);
}

void WorldMusicType::set_one_shot(bool p_value) {
	set_value(*this, one_shot, p_value);
}

void WorldWeatherSoundLayer::_bind_methods() {
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, sound, OBJECT, PROPERTY_HINT_RESOURCE_TYPE, "WorldSoundDescriptor");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, driver, INT, PROPERTY_HINT_ENUM, "Always,Wind,Rain,Snow,Dust");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, start_at, FLOAT, PROPERTY_HINT_RANGE, "0,30,0.01,or_greater");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, full_at, FLOAT, PROPERTY_HINT_RANGE, "0,30,0.01,or_greater");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, gain_db, FLOAT, PROPERTY_HINT_RANGE, "-80,24,0.1,suffix:dB");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, covered_gain_db, FLOAT, PROPERTY_HINT_RANGE, "-80,24,0.1,suffix:dB");
	ADD_GROUP("One Shots", "");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, interval_min_seconds, FLOAT, PROPERTY_HINT_RANGE, "0.05,300,0.1,or_greater,suffix:s");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, interval_max_seconds, FLOAT, PROPERTY_HINT_RANGE, "0.05,300,0.1,or_greater,suffix:s");
	BIND_AUDIO_FIELD(WorldWeatherSoundLayer, distance_m, FLOAT, PROPERTY_HINT_RANGE, "0,1000,0.1,or_greater,suffix:m");

	BIND_ENUM_CONSTANT(DRIVER_ALWAYS);
	BIND_ENUM_CONSTANT(DRIVER_WIND);
	BIND_ENUM_CONSTANT(DRIVER_RAIN);
	BIND_ENUM_CONSTANT(DRIVER_SNOW);
	BIND_ENUM_CONSTANT(DRIVER_DUST);
}

void WorldWeatherSoundLayer::set_sound(const Ref<WorldSoundDescriptor> &p_value) {
	set_value(*this, sound, p_value);
}

void WorldWeatherSoundLayer::set_driver(Driver p_value) {
	ERR_FAIL_INDEX(int(p_value), int(DRIVER_DUST) + 1);
	set_value(*this, driver, p_value);
}

void WorldWeatherSoundLayer::set_start_at(float p_value) {
	set_scalar(*this, start_at, p_value, 0.0f, FLT_MAX);
}

void WorldWeatherSoundLayer::set_full_at(float p_value) {
	set_scalar(*this, full_at, p_value, 0.0f, FLT_MAX);
}

void WorldWeatherSoundLayer::set_gain_db(float p_value) {
	set_scalar(*this, gain_db, p_value, MINIMUM_GAIN_DB, MAXIMUM_GAIN_DB);
}

void WorldWeatherSoundLayer::set_covered_gain_db(float p_value) {
	set_scalar(*this, covered_gain_db, p_value, MINIMUM_GAIN_DB, MAXIMUM_GAIN_DB);
}

void WorldWeatherSoundLayer::set_interval_min_seconds(float p_value) {
	set_scalar(*this, interval_min_seconds, p_value, 0.05f, FLT_MAX);
}

void WorldWeatherSoundLayer::set_interval_max_seconds(float p_value) {
	set_scalar(*this, interval_max_seconds, p_value, 0.05f, FLT_MAX);
}

void WorldWeatherSoundLayer::set_distance_m(float p_value) {
	set_scalar(*this, distance_m, p_value, 0.0f, FLT_MAX);
}

#undef BIND_AUDIO_FIELD
