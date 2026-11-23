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
#include "core/object/callable_mp.h"
#include "core/object/object.h"
#include "core/os/os.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/gpu_particles_collision_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "scene/audio/audio_stream_player.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/audio/audio_stream_wav.h"
#include "scene/resources/material.h"
#include "scene/resources/multimesh.h"
#include "scene/resources/shader.h"
#include "servers/audio/audio_server.h"
#include "servers/rendering/rendering_server.h"

#ifdef RD_ENABLED
#include "scene/resources/texture_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/particles_storage.h"
#endif

namespace {
constexpr int RAIN_CAPACITY = 4700;
constexpr int SNOW_CAPACITY = 4200;
constexpr int RAIN_DISTANCE_CAPACITY = 7700;
constexpr int SNOW_DISTANCE_CAPACITY = 9200;
constexpr int PARTICLES_PER_PASS = 1000;
constexpr int SAMPLE_RATE = 16000;
const Vector3 NEAR_VOLUME(18.0, 12.0, 18.0);
const Vector3 FAR_VOLUME(54.0, 24.0, 54.0);
const Vector3 SHELTER_VOLUME(88.0, 104.0, 88.0);
constexpr real_t SHELTER_SNAP = 4.0;
constexpr real_t SHELTER_KEEP_DIRECTION_DOT = 0.99985; // About one degree.
constexpr uint64_t SHELTER_REFRESH_MSEC = 500;

#ifdef RD_ENABLED
void bind_shelter_depth(RID p_collider, Ref<Texture2DRD> p_texture) {
	const RendererRD::ParticlesStorage *storage = RendererRD::ParticlesStorage::get_singleton();
	if (storage) {
		const RID depth = storage->particles_collision_get_heightfield_texture(p_collider);
		if (depth.is_valid()) {
			p_texture->set_texture_rd_rid(depth);
		}
	}
}
#endif

const char *PRECIPITATION_SHADER = R"WEATHER(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, shadows_disabled;

uniform bool snow = false;
uniform bool far_layer = false;
uniform vec3 volume = vec3(18.0, 12.0, 18.0);
uniform vec3 center_mod;
uniform vec3 displacement;
uniform vec2 wind;
uniform float fall_speed = 13.4;
uniform int opaque_particle_count;
uniform float partial_pass_opacity = 1.0;
uniform float luminance = 1.0;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform bool shelter_enabled = false;
uniform sampler2D shelter_depth : hint_default_black, repeat_disable, filter_nearest;
uniform vec3 shelter_origin;
uniform mat3 world_to_shelter;
uniform vec3 shelter_volume;
varying float visibility;
varying flat float variation;
varying flat float rotation;

float depth_softness(vec2 screen_uv, float view_z, mat4 inverse_projection) {
	float depth = textureLod(scene_depth, screen_uv, 0.0).r;
	if (depth < 0.000001) {
		return 1.0;
	}
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	vec3 ndc = vec3(screen_uv, depth) * 2.0 - 1.0;
#else
	vec3 ndc = vec3(screen_uv * 2.0 - 1.0, depth);
#endif
	vec4 scene = inverse_projection * vec4(ndc, 1.0);
	float gap = view_z - scene.z / max(scene.w, 0.000001);
	return smoothstep(0.01, snow ? 0.22 : 0.17, gap);
}

float outdoor_visibility(vec3 particle_world) {
	if (!shelter_enabled) {
		return 1.0;
	}
	vec3 uvw = (world_to_shelter * (particle_world - shelter_origin)) / shelter_volume + 0.5;
	if (any(lessThan(uvw, vec3(0.0))) || any(greaterThanEqual(uvw, vec3(1.0)))) {
		return 1.0;
	}
	// The heightfield looks down the precipitation path. Nearer geometry has larger depth.
	float roof_height = textureLod(shelter_depth, uvw.xz, 0.0).r;
	return 1.0 - smoothstep(0.04, 0.26, (roof_height - uvw.y) * shelter_volume.y);
}

void vertex() {
	variation = INSTANCE_CUSTOM.w;
	vec3 velocity = vec3(wind.x, -fall_speed, wind.y);
	vec3 drift = displacement;
	float gust = smoothstep(0.75, 3.4, length(wind) / fall_speed);
	rotation = variation * TAU;
	if (snow) {
		float phase = variation * 23.0 + INSTANCE_CUSTOM.z * 5.0;
		float flutter = mix(0.22, 0.41, gust);
		drift.x += sin(TIME * (0.9 + variation) + phase) * flutter;
		drift.z += cos(TIME * (1.6 - variation * 0.5) + phase) * flutter;
		rotation += sin(TIME * (1.3 + variation) + phase) * 1.2;
	}
	vec3 bounded = fract(INSTANCE_CUSTOM.xyz + (drift - center_mod) / volume);
	vec3 center = (bounded - 0.5) * volume;
	float distance_from_eye = length(center);
	vec3 edge = smoothstep(vec3(0.0), vec3(0.09), min(bounded, 1.0 - bounded));
	float distance_weight = far_layer
		? smoothstep(5.2, 11.0, distance_from_eye) * (1.0 - smoothstep(17.5, 25.0, distance_from_eye))
		: smoothstep(snow ? 0.50 : 0.55, snow ? 1.55 : 1.35, distance_from_eye) * (1.0 - smoothstep(6.5, 10.5, distance_from_eye));
	visibility = edge.x * edge.y * edge.z * distance_weight;
	visibility *= outdoor_visibility((MODEL_MATRIX * vec4(center, 1.0)).xyz);
	visibility *= INSTANCE_ID >= opaque_particle_count ? partial_pass_opacity : 1.0;

	vec3 view_center = (MODELVIEW_MATRIX * vec4(center, 1.0)).xyz;
	float view_depth = max(-view_center.z, 0.10);
	vec3 face = -center / max(distance_from_eye, 0.001);
	vec3 up = normalize(-velocity);
	vec3 width_axis;
	float streak_speed = 0.0;
	if (snow) {
		vec3 camera_up = INV_VIEW_MATRIX[1].xyz;
		up = normalize(mix(camera_up, up, gust * mix(0.48, 0.83, variation)));
		vec3 side = cross(up, face);
		width_axis = length(side) > 0.001 ? normalize(side) : INV_VIEW_MATRIX[0].xyz;
		// Keep the flake surface facing the camera when it stretches in gusts.
		up = normalize(cross(face, width_axis));
	} else {
		// Differentiate the homogeneous divide so the streak follows the
		// projected drop, including in an orthographic editor viewport.
		vec3 view_velocity = mat3(VIEW_MATRIX) * velocity;
		float clip_w = PROJECTION_MATRIX[2].w * view_center.z + PROJECTION_MATRIX[3].w;
		float clip_w_velocity = PROJECTION_MATRIX[2].w * view_velocity.z;
		vec2 projected = -(view_velocity.xy - view_center.xy * (clip_w_velocity / max(clip_w, 0.10)));
		streak_speed = length(projected);
		vec2 axis = streak_speed > 0.001 ? projected / streak_speed : vec2(0.0, 1.0);
		vec3 camera_right = INV_VIEW_MATRIX[0].xyz;
		vec3 camera_up = INV_VIEW_MATRIX[1].xyz;
		up = camera_right * axis.x + camera_up * axis.y;
		width_axis = camera_right * axis.y - camera_up * axis.x;
	}
	float size_seed = variation * variation;
	float width = snow ? mix(0.010, 0.039, size_seed) : mix(0.0085, 0.018, size_seed);
	float focal_pixels = abs(PROJECTION_MATRIX[1][1]) * VIEWPORT_SIZE.y * 0.5;
	float pixel_width = width * focal_pixels / view_depth;
	float support = clamp((snow ? 1.10 : 1.28) / max(pixel_width, 0.001), 1.0, 3.2);
	visibility /= sqrt(support);
	float height = snow
		? width * mix(0.84, 1.2, variation) * (1.0 + gust * mix(0.32, 1.25, variation))
		: streak_speed * mix(0.013, 0.026, variation) + width * 2.0;
	// Keep foreground rain from drawing long diagonals across the image.
	// Centers and streak axes still follow the projected drop trajectory.
	height = min(height, view_depth * (snow ? 0.045 : 0.060));
	float height_support = snow ? min(support, 1.65) : 1.0;
	VERTEX = center + width_axis * VERTEX.x * width * support + up * VERTEX.y * height * height_support;
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float shape;
	if (snow) {
		float c = cos(rotation);
		float s = sin(rotation);
		vec2 q = vec2(p.x * c - p.y * s, p.x * s + p.y * c);
		q *= vec2(1.0, mix(1.0, 1.42, variation));
		float irregularity = sin(q.x * 10.0 + variation * 23.0) * cos(q.y * 8.0 - variation * 11.0);
		float radius = length(q) + irregularity * 0.07;
		shape = exp(-2.65 * radius * radius) * (1.0 - smoothstep(0.62, 0.96, radius));
		ALBEDO = mix(vec3(0.63, 0.70, 0.77), vec3(0.91, 0.94, 0.96), variation) * luminance;
	} else {
		float trail = UV.y;
		float shaft_width = mix(0.13, 0.30, trail);
		float filter_width = clamp(fwidth(p.x) * 0.29, 0.0, 0.42);
		float spread = sqrt(shaft_width * shaft_width + filter_width * filter_width);
		float transverse = p.x / spread;
		float taper = smoothstep(0.0, 0.22, trail) * (1.0 - smoothstep(0.66, 1.0, trail));
		shape = exp(-transverse * transverse) * shaft_width / spread * taper;
		ALBEDO = mix(vec3(0.42, 0.50, 0.59), vec3(0.65, 0.73, 0.79), variation) * luminance;
	}
	float opacity = snow ? (far_layer ? 0.52 : 0.72) : (far_layer ? 0.35 : 0.43);
	ALPHA = shape * visibility * opacity
		* mix(0.64, 1.15, variation) * depth_softness(SCREEN_UV, VERTEX.z, INV_PROJECTION_MATRIX);
}
)WEATHER";

MultiMeshInstance3D *make_particles(Node3D *p_root, bool p_snow, bool p_far_layer, const Ref<Shader> &p_shader) {
	const int capacity = p_far_layer ? (p_snow ? SNOW_DISTANCE_CAPACITY : RAIN_DISTANCE_CAPACITY) : (p_snow ? SNOW_CAPACITY : RAIN_CAPACITY);
	const Vector3 &volume = p_far_layer ? FAR_VOLUME : NEAR_VOLUME;
	Ref<QuadMesh> quad;
	quad.instantiate();
	Ref<MultiMesh> batch;
	batch.instantiate();
	batch->set_transform_format(MultiMesh::TRANSFORM_3D);
	batch->set_use_custom_data(true);
	batch->set_mesh(quad);
	batch->set_instance_count(capacity);
	batch->set_visible_instance_count(0);
	batch->set_custom_aabb(AABB(-volume * 0.5 - Vector3(0.5, 0.5, 0.5), volume + Vector3(1.0, 1.0, 1.0)));

	Vector<float> data;
	data.resize(capacity * 16);
	float *output = data.ptrw();
	RandomPCG random((p_snow ? 481069 : 982897) + (p_far_layer ? 125829 : 0));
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
	material->set_shader_parameter(SNAME("far_layer"), p_far_layer);
	material->set_shader_parameter(SNAME("volume"), volume);

	MultiMeshInstance3D *particles = memnew(MultiMeshInstance3D);
	if (p_far_layer) {
		particles->set_name(p_snow ? SNAME("DistantSnow") : SNAME("DistantRain"));
	} else {
		particles->set_name(p_snow ? SNAME("SnowPrecipitation") : SNAME("RainPrecipitation"));
	}
	particles->set_multimesh(batch);
	particles->set_material_override(material);
	particles->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	p_root->add_child(particles, false, Node::INTERNAL_MODE_BACK);
	return particles;
}

void update_particles(MultiMeshInstance3D *p_particles, real_t p_intensity, const Vector3 &p_volume, const Vector3 &p_center, const Vector3 &p_displacement, const Vector2 &p_wind, real_t p_fall_speed, real_t p_luminance) {
	const Ref<MultiMesh> mesh = p_particles->get_multimesh();
	const int capacity = mesh->get_instance_count();
	const real_t particle_count = p_intensity * capacity;
	const int visible = MIN(int(Math::ceil(particle_count / PARTICLES_PER_PASS)) * PARTICLES_PER_PASS, capacity);
	if (mesh->get_visible_instance_count() != visible) {
		mesh->set_visible_instance_count(visible);
	}
	if (visible == 0) {
		return;
	}
	const Ref<ShaderMaterial> material = p_particles->get_material_override();
	material->set_shader_parameter(SNAME("center_mod"), p_center.posmodv(p_volume));
	material->set_shader_parameter(SNAME("displacement"), p_displacement.posmodv(p_volume));
	material->set_shader_parameter(SNAME("wind"), p_wind);
	material->set_shader_parameter(SNAME("fall_speed"), p_fall_speed);
	// Keep completed passes visible and fade just the last pass, including a
	// smaller final pass when the batch capacity isn't a multiple of 1,000.
	const int opaque_count = ((visible - 1) / PARTICLES_PER_PASS) * PARTICLES_PER_PASS;
	material->set_shader_parameter(SNAME("opaque_particle_count"), opaque_count);
	material->set_shader_parameter(SNAME("partial_pass_opacity"), (particle_count - opaque_count) / (visible - opaque_count));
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

void CrimsonWeatherEffects::_update_shelter(Node3D *p_root, const Vector3 &p_center, const Vector2 &p_wind, real_t p_fall_speed) {
#ifdef RD_ENABLED
	RenderingServer *renderer = RenderingServer::get_singleton();
	if (!shelter_field && !renderer->get_rendering_device()) {
		return;
	}

	// Aim the shared capture along the active weather's precipitation path.
	const Vector3 upstream = Vector3(-p_wind.x, p_fall_speed, -p_wind.y).normalized();
	const Vector3 anchor = (p_center + upstream * 8.0).snappedf(SHELTER_SNAP);
	const uint64_t now = OS::get_singleton()->get_ticks_msec();
	if (shelter_field && shelter_next_update > now) {
		const Transform3D &captured = shelter_field->get_global_transform();
		if (captured.origin == anchor && captured.basis.get_column(Vector3::AXIS_Y).dot(upstream) >= SHELTER_KEEP_DIRECTION_DOT) {
			return;
		}
	}
	if (!shelter_field) {
		shelter_field = memnew(GPUParticlesCollisionHeightField3D);
		shelter_field->set_name(SNAME("PrecipitationShelter"));
		shelter_field->set_as_top_level(true);
		shelter_field->set_physics_interpolation_mode(Node::PHYSICS_INTERPOLATION_MODE_OFF);
		shelter_field->set_size(SHELTER_VOLUME);
		shelter_field->set_resolution(GPUParticlesCollisionHeightField3D::RESOLUTION_512);
		shelter_field->set_cull_mask(0);
		// The highest user render layer is reserved by the terrain water probe.
		shelter_field->set_heightfield_mask((1u << 19) - 1u);
		p_root->add_child(shelter_field, false, Node::INTERNAL_MODE_BACK);

		Ref<Texture2DRD> depth;
		depth.instantiate();
		depth->get_rid(); // Create its stable shader handle on the main thread.
		renderer->call_on_render_thread(callable_mp_static(&bind_shelter_depth).bind(shelter_field->get_base(), depth));
		for (MultiMeshInstance3D *particles : { rain_mesh, snow_mesh, rain_distance_mesh, snow_distance_mesh }) {
			const Ref<ShaderMaterial> material = particles->get_material_override();
			material->set_shader_parameter(SNAME("shelter_enabled"), true);
			material->set_shader_parameter(SNAME("shelter_depth"), depth);
			material->set_shader_parameter(SNAME("shelter_volume"), SHELTER_VOLUME);
		}
	}
	const Basis capture_basis(Quaternion(Vector3(0.0, 1.0, 0.0), upstream));
	const Transform3D capture_transform(capture_basis, anchor);
	shelter_field->set_global_transform(capture_transform);
	// Move the renderer instance before this frame samples the matching depth map.
	renderer->instance_set_transform(shelter_field->get_instance(), capture_transform);
	renderer->particles_collision_height_field_update(shelter_field->get_base());
	for (MultiMeshInstance3D *particles : { rain_mesh, snow_mesh, rain_distance_mesh, snow_distance_mesh }) {
		const Ref<ShaderMaterial> material = particles->get_material_override();
		material->set_shader_parameter(SNAME("shelter_origin"), anchor);
		material->set_shader_parameter(SNAME("world_to_shelter"), capture_basis.transposed());
	}
	shelter_next_update = now + SHELTER_REFRESH_MSEC;
#endif
}

void CrimsonWeatherEffects::update(Node *p_owner, Camera3D *p_camera, real_t p_rain, real_t p_snow, real_t p_thunder, const Vector2 &p_wind, real_t p_rain_fall_speed, real_t p_snow_fall_speed, real_t p_shelter_fall_speed, double p_delta, bool p_play_audio, real_t p_luminance) {
	const real_t rain = CLAMP(p_rain, 0.0, 1.0);
	const real_t snow = CLAMP(p_snow, 0.0, 1.0);
	_update_lightning(CLAMP(p_thunder, 0.0, 1.0), p_delta);
	Node3D *root = ObjectDB::get_instance<Node3D>(root_id);
	if ((!p_camera || !p_camera->is_inside_tree()) || (rain <= 0.0 && snow <= 0.0 && p_thunder <= 0.0)) {
		shelter_next_update = 0;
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
		rain_mesh = make_particles(root, false, false, shader);
		snow_mesh = make_particles(root, true, false, shader);
		rain_distance_mesh = make_particles(root, false, true, shader);
		snow_distance_mesh = make_particles(root, true, true, shader);
	}

	const Vector3 center = p_camera->get_global_position();
	const Vector2 wind = p_wind.limit_length(30.0);
	const real_t luminance = CLAMP(p_luminance, 0.12, 1.8);
	const Vector3 reposition = center - last_center;
	last_center = center;
	// Integrate wind rather than multiplying its changing value by elapsed time.
	// Large camera jumps include floating-origin shifts, which move the volume
	// and its anchor together rather than rewrapping every particle.
	if (reposition.length_squared() > NEAR_VOLUME.length_squared()) {
		horizontal_drift += Vector2(reposition.x, reposition.z);
		rain_fall -= reposition.y;
		snow_fall -= reposition.y;
	}
	horizontal_drift = (horizontal_drift + wind * p_delta).posmod(FAR_VOLUME.x);
	rain_fall = Math::fposmod(rain_fall + p_rain_fall_speed * p_delta, double(FAR_VOLUME.y));
	snow_fall = Math::fposmod(snow_fall + p_snow_fall_speed * p_delta, double(FAR_VOLUME.y));
	root->set_global_position(center);
	root->show();
	if (rain > 0.0 || snow > 0.0) {
		_update_shelter(root, center, wind, p_shelter_fall_speed);
	}
	const Vector3 rain_displacement(horizontal_drift.x, -rain_fall, horizontal_drift.y);
	const Vector3 snow_displacement(horizontal_drift.x, -snow_fall, horizontal_drift.y);
	const real_t storm = Math::smoothstep(real_t(0.65), real_t(0.96), rain);
	const real_t blizzard = Math::smoothstep(real_t(0.66), real_t(1.0), snow) * Math::smoothstep(real_t(1.25), real_t(3.3), wind.length() / p_snow_fall_speed);
	update_particles(rain_mesh, rain, NEAR_VOLUME, center, rain_displacement, wind, p_rain_fall_speed, luminance);
	update_particles(snow_mesh, snow, NEAR_VOLUME, center, snow_displacement, wind, p_snow_fall_speed, luminance);
	update_particles(rain_distance_mesh, rain * Math::lerp(real_t(0.44), real_t(0.92), storm), FAR_VOLUME, center, rain_displacement, wind, p_rain_fall_speed, luminance);
	update_particles(snow_distance_mesh, snow * Math::lerp(real_t(0.31), real_t(1.0), blizzard), FAR_VOLUME, center, snow_displacement, wind, p_snow_fall_speed, luminance);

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
		if (shelter_field) {
			// Release the shader bindings before the collider frees its depth texture.
			for (MultiMeshInstance3D *particles : { rain_mesh, snow_mesh, rain_distance_mesh, snow_distance_mesh }) {
				const Ref<ShaderMaterial> material = particles->get_material_override();
				material->set_shader_parameter(SNAME("shelter_depth"), Variant());
			}
		}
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
	rain_distance_mesh = nullptr;
	snow_distance_mesh = nullptr;
	thunder_audio = nullptr;
	rain_audio = nullptr;
	shelter_field = nullptr;
	shelter_next_update = 0;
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
