/**************************************************************************/
/*  crimson_weather_effects.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "crimson_weather_effects.h"

#include "core/math/math_funcs.h"
#include "core/object/object.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/audio/audio_stream_player.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/audio/audio_stream_wav.h"
#include "scene/resources/material.h"
#include "scene/resources/multimesh.h"
#include "scene/resources/shader.h"
#include "servers/audio/audio_server.h"

namespace {
constexpr int RAIN_CAPACITY = 3400;
constexpr int SNOW_CAPACITY = 3000;
constexpr int SAMPLE_RATE = 16000;
const Vector3 VOLUME(18.0, 12.0, 18.0);

const char *PRECIPITATION_SHADER = R"WEATHER(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled;

uniform bool snow = false;
uniform vec3 volume = vec3(18.0, 12.0, 18.0);
uniform vec3 center_mod;
uniform vec3 displacement;
uniform vec2 wind;
uniform float strength = 1.0;
uniform float luminance = 1.0;
varying float visibility;
varying float variation;

void vertex() {
	variation = INSTANCE_CUSTOM.w;
	float fall_speed = snow ? 1.8 : 15.0;
	vec3 velocity = vec3(wind.x, -fall_speed, wind.y);
	vec3 drift = displacement;
	if (snow) {
		drift.x += sin(TIME * (1.4 + variation) + variation * 23.0) * 0.25;
		drift.z += cos(TIME * (1.9 - variation) + variation * 17.0) * 0.30;
	}
	vec3 bounded = fract(INSTANCE_CUSTOM.xyz + (drift - center_mod) / volume);
	vec3 center = (bounded - 0.5) * volume;
	float distance_from_eye = length(center);
	vec3 edge = smoothstep(vec3(0.0), vec3(0.09), min(bounded, 1.0 - bounded));
	visibility = edge.x * edge.y * edge.z * smoothstep(0.35, 0.9, distance_from_eye) * (1.0 - smoothstep(6.5, 10.0, distance_from_eye));

	vec3 up = snow ? INV_VIEW_MATRIX[1].xyz : normalize(-velocity);
	vec3 width_axis = snow ? INV_VIEW_MATRIX[0].xyz : normalize(cross(up, -center) + INV_VIEW_MATRIX[0].xyz * 0.00001);
	float width = snow ? mix(0.018, 0.065, variation) : mix(0.013, 0.026, variation);
	float height = snow ? width : mix(0.18, 0.43, variation);
	VERTEX = center + width_axis * VERTEX.x * width + up * VERTEX.y * height;
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float shape;
	if (snow) {
		float angle = atan(p.y, p.x) + variation * 5.0;
		float crystals = 0.66 + 0.18 * cos(6.0 * angle) + 0.09 * cos(3.0 * angle);
		shape = 1.0 - smoothstep(crystals * 0.45, crystals, length(p));
		ALBEDO = vec3(0.77, 0.84, 0.92) * luminance;
	} else {
		shape = exp(-abs(p.x) * 3.6) * smoothstep(-1.0, -0.72, p.y) * (1.0 - smoothstep(0.52, 1.0, p.y));
		ALBEDO = vec3(0.45, 0.53, 0.62) * luminance;
	}
	ALPHA = shape * visibility * min(strength * 2.5, 1.0) * (snow ? 0.88 : 0.46);
}
)WEATHER";

MultiMeshInstance3D *make_particles(Node3D *p_root, bool p_snow, const Ref<Shader> &p_shader) {
	const int capacity = p_snow ? SNOW_CAPACITY : RAIN_CAPACITY;
	Ref<QuadMesh> quad;
	quad.instantiate();
	Ref<MultiMesh> batch;
	batch.instantiate();
	batch->set_transform_format(MultiMesh::TRANSFORM_3D);
	batch->set_use_custom_data(true);
	batch->set_mesh(quad);
	batch->set_instance_count(capacity);
	batch->set_visible_instance_count(0);
	batch->set_custom_aabb(AABB(-VOLUME * 0.5 - Vector3(0.5, 0.5, 0.5), VOLUME + Vector3(1.0, 1.0, 1.0)));

	Vector<float> data;
	data.resize(capacity * 16);
	float *output = data.ptrw();
	RandomPCG random(p_snow ? 481069 : 982897);
	for (int i = 0; i < capacity; ++i) {
		float *instance = output + i * 16;
		for (int j = 0; j < 12; ++j) {
			instance[j] = (j == 0 || j == 5 || j == 10) ? 1.0f : 0.0f;
		}
		for (int j = 12; j < 16; ++j) {
			instance[j] = random.randf();
		}
	}
	batch->set_buffer(data);

	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(p_shader);
	material->set_shader_parameter(SNAME("snow"), p_snow);
	material->set_shader_parameter(SNAME("volume"), VOLUME);

	MultiMeshInstance3D *particles = memnew(MultiMeshInstance3D);
	particles->set_name(p_snow ? SNAME("SnowPrecipitation") : SNAME("RainPrecipitation"));
	particles->set_multimesh(batch);
	particles->set_material_override(material);
	particles->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	p_root->add_child(particles, false, Node::INTERNAL_MODE_BACK);
	return particles;
}

void update_particles(MultiMeshInstance3D *p_particles, real_t p_intensity, const Vector3 &p_center, const Vector3 &p_displacement, const Vector2 &p_wind, real_t p_luminance) {
	const Ref<MultiMesh> mesh = p_particles->get_multimesh();
	mesh->set_visible_instance_count(int(Math::round(p_intensity * mesh->get_instance_count())));
	if (p_intensity <= 0.0) {
		return;
	}
	const Ref<ShaderMaterial> material = p_particles->get_material_override();
	material->set_shader_parameter(SNAME("center_mod"), Vector3(Math::fposmod(p_center.x, VOLUME.x), Math::fposmod(p_center.y, VOLUME.y), Math::fposmod(p_center.z, VOLUME.z)));
	material->set_shader_parameter(SNAME("displacement"), p_displacement);
	material->set_shader_parameter(SNAME("wind"), p_wind);
	material->set_shader_parameter(SNAME("strength"), p_intensity);
	material->set_shader_parameter(SNAME("luminance"), p_luminance);
}

Ref<AudioStreamWAV> make_precipitation_audio(bool p_thunder) {
	// Filtered noise with separate roll and crack envelopes for a distant strike,
	// or a quiet, periodically crossfaded rain bed. These samples are generated.
	const int frame_count = SAMPLE_RATE * (p_thunder ? 5 : 3);
	Vector<float> samples;
	samples.resize(frame_count);
	float *signal = samples.ptrw();
	float fast = 0.0f;
	float slow = 0.0f;
	RandomPCG random(p_thunder ? 271828 : 314159);
	for (int frame = 0; frame < frame_count; ++frame) {
		const float time = float(frame) / SAMPLE_RATE;
		const float noise = random.randf() * 2.0f - 1.0f;
		fast = Math::lerp(fast, noise, p_thunder ? 0.19f : 0.42f);
		slow = Math::lerp(slow, fast, p_thunder ? 0.008f : 0.039f);
		if (p_thunder) {
			const float roll = (0.66f + 0.34f * Math::sin(time * 9.4f)) * Math::exp(-time * 0.63f);
			const float crack = Math::exp(-time * 13.0f);
			const float fade = Math::smoothstep(0.0f, 0.028f, time) * (1.0f - Math::smoothstep(4.0f, 5.0f, time));
			signal[frame] = (slow * 6.0f * roll + fast * crack * 0.58f) * fade;
		} else {
			signal[frame] = fast * 0.30f + slow * 0.28f;
		}
	}
	const int fade_frames = p_thunder ? 0 : SAMPLE_RATE / 10;
	for (int i = 0; i < fade_frames; ++i) {
		const int end = frame_count - fade_frames + i;
		signal[end] = Math::lerp(signal[end], signal[i], float(i) / fade_frames);
	}

	PackedByteArray pcm;
	pcm.resize(frame_count * 2);
	uint8_t *bytes = pcm.ptrw();
	for (int i = 0; i < frame_count; ++i) {
		const int sample = int(CLAMP(signal[i], -0.98f, 0.98f) * 32767.0f);
		bytes[i * 2] = uint8_t(sample & 0xff);
		bytes[i * 2 + 1] = uint8_t((sample >> 8) & 0xff);
	}
	Ref<AudioStreamWAV> stream;
	stream.instantiate();
	stream->set_format(AudioStreamWAV::FORMAT_16_BITS);
	stream->set_mix_rate(SAMPLE_RATE);
	stream->set_data(pcm);
	if (!p_thunder) {
		stream->set_loop_begin(fade_frames);
		stream->set_loop_end(frame_count);
		stream->set_loop_mode(AudioStreamWAV::LOOP_FORWARD);
	}
	return stream;
}
} // namespace

void CrimsonWeatherEffects::_update_lightning(real_t p_thunder, double p_delta) {
	if (p_thunder <= 0.005) {
		next_flash = -1.0;
		flash_age = 2.0;
		lightning_energy = 0.0;
		thunder_delay = -1.0;
		return;
	}
	if (next_flash < 0.0) {
		next_flash = 1.3 + random.randd() * 2.7;
	}
	flash_age += p_delta;
	next_flash -= p_delta;
	if (next_flash <= 0.0) {
		flash_age = 0.0;
		flash_strength = p_thunder * Math::lerp(0.45f, 1.2f, random.randf());
		thunder_delay = Math::lerp(0.38, 2.3, random.randd());
		next_flash = Math::lerp(24.0, 8.0, double(p_thunder)) + random.randd() * 10.0;
	}

	const double primary = MAX(1.0 - flash_age / 0.13, 0.0);
	const double secondary = MAX(1.0 - Math::abs(flash_age - 0.27) / 0.1, 0.0);
	lightning_energy = flash_strength * (primary * primary + 0.32 * secondary * secondary);
}

void CrimsonWeatherEffects::_update_audio(Node3D *p_root, real_t p_rain, bool p_has_audio_output) {
	if (p_rain > 0.01) {
		if (!rain_audio) {
			rain_audio = memnew(AudioStreamPlayer);
			rain_audio->set_name(SNAME("RainAmbience"));
			rain_audio->set_stream(make_precipitation_audio(false));
			p_root->add_child(rain_audio, false, Node::INTERNAL_MODE_BACK);
		}
		const float volume_db = -24.0f + 14.0f * p_rain;
		if (!Math::is_equal_approx(rain_audio->get_volume_db(), volume_db)) {
			rain_audio->set_volume_db(volume_db);
		}
		if (p_has_audio_output && !rain_audio->is_playing()) {
			rain_audio->play();
		}
	} else if (rain_audio && rain_audio->is_playing()) {
		rain_audio->stop();
	}
}

void CrimsonWeatherEffects::update(Node *p_owner, Camera3D *p_camera, real_t p_rain, real_t p_snow, real_t p_thunder, const Vector2 &p_wind, double p_delta, bool p_play_audio, real_t p_luminance) {
	const real_t rain = CLAMP(p_rain, 0.0, 1.0);
	const real_t snow = CLAMP(p_snow, 0.0, 1.0);
	_update_lightning(CLAMP(p_thunder, 0.0, 1.0), p_delta);
	Node3D *root = ObjectDB::get_instance<Node3D>(root_id);
	if ((!p_camera || !p_camera->is_inside_tree()) || (rain <= 0.0 && snow <= 0.0 && p_thunder <= 0.0)) {
		if (root) {
			root->hide();
			if (rain_audio) {
				rain_audio->stop();
			}
		}
		return;
	}
	if (!root) {
		if (!p_owner || !p_owner->is_inside_tree()) {
			return;
		}
		root = memnew(Node3D);
		root->set_name(SNAME("WeatherEffects"));
		root->set_as_top_level(true);
		p_owner->add_child(root, false, Node::INTERNAL_MODE_BACK);
		root_id = root->get_instance_id();
		rain_audio = nullptr;
		thunder_audio = nullptr;
		last_center = p_camera->get_global_position();
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(PRECIPITATION_SHADER);
		rain_mesh = make_particles(root, false, shader);
		snow_mesh = make_particles(root, true, shader);
	}

	const Vector3 center = p_camera->get_global_position();
	const Vector2 wind = p_wind.limit_length(30.0);
	const real_t luminance = CLAMP(p_luminance, 0.12, 1.8);
	const Vector3 reposition = center - last_center;
	last_center = center;
	// Integrate wind rather than multiplying its changing value by elapsed time.
	// Large camera jumps include floating-origin shifts, which move the volume
	// and its anchor together rather than rewrapping every particle.
	if (reposition.length_squared() > VOLUME.length_squared()) {
		horizontal_drift += Vector2(reposition.x, reposition.z);
		rain_fall -= reposition.y;
		snow_fall -= reposition.y;
	}
	horizontal_drift = (horizontal_drift + wind * p_delta).posmod(VOLUME.x);
	rain_fall = Math::fposmod(rain_fall + 15.0 * p_delta, double(VOLUME.y));
	snow_fall = Math::fposmod(snow_fall + 1.8 * p_delta, double(VOLUME.y));
	root->set_global_position(center);
	root->show();
	update_particles(rain_mesh, rain, center, Vector3(horizontal_drift.x, -rain_fall, horizontal_drift.y), wind, luminance);
	update_particles(snow_mesh, snow, center, Vector3(horizontal_drift.x, -snow_fall, horizontal_drift.y), wind, luminance);

	// A headless run can advance and exit before the dummy mixer gets a
	// callback to retire streams. Build the same audio resources without
	// queueing playback when there is no output device.
	const bool has_audio_output = p_play_audio && AudioServer::get_singleton()->get_driver_name() != "Dummy";
	if (p_play_audio) {
		_update_audio(root, rain, has_audio_output);
	} else if (rain_audio && rain_audio->is_playing()) {
		rain_audio->stop();
	}
	if (thunder_delay >= 0.0) {
		thunder_delay -= p_delta;
		if (thunder_delay < 0.0 && p_play_audio) {
			if (!thunder_audio) {
				thunder_audio = memnew(AudioStreamPlayer);
				thunder_audio->set_name(SNAME("Thunder"));
				thunder_audio->set_stream(make_precipitation_audio(true));
				root->add_child(thunder_audio, false, Node::INTERNAL_MODE_BACK);
			}
			thunder_audio->set_volume_db(Math::lerp(-18.0f, -9.0f, CLAMP(float(flash_strength), 0.0f, 1.0f)));
			if (has_audio_output) {
				thunder_audio->play();
			}
		}
	}
}

void CrimsonWeatherEffects::reset(bool p_exiting_tree) {
	if (Node3D *root = ObjectDB::get_instance<Node3D>(root_id)) {
		if (rain_audio) {
			rain_audio->set_stream(Ref<AudioStream>());
		}
		if (thunder_audio) {
			thunder_audio->set_stream(Ref<AudioStream>());
		}
		root->hide();
		if (!p_exiting_tree && root->get_parent()) {
			root->get_parent()->remove_child(root);
		}
		root->queue_free();
	}
	root_id = ObjectID();
	rain_mesh = nullptr;
	snow_mesh = nullptr;
	thunder_audio = nullptr;
	rain_audio = nullptr;
	next_flash = -1.0;
	flash_age = 2.0;
	thunder_delay = -1.0;
	flash_strength = 0.0;
	lightning_energy = 0.0;
	horizontal_drift = Vector2();
	last_center = Vector3();
	rain_fall = 0.0;
	snow_fall = 0.0;
}
