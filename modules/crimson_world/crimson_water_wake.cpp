/**************************************************************************/
/*  crimson_water_wake.cpp                                                    */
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

#include "crimson_water_wake.h"

#ifdef RD_ENABLED
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/templates/safe_refcount.h"
#include "scene/resources/texture_rd.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

namespace {

constexpr int RESOLUTION = 512;
constexpr int WORKGROUP_SIZE = 8;
constexpr int MAX_CATCH_UP_STEPS = 4;
constexpr double TICK_SECONDS = 0.025;
constexpr double INACTIVE_SECONDS = 10.0;
constexpr real_t TEXEL_SIZE = CrimsonWaterWake::FIELD_SPAN / RESOLUTION;
constexpr float WAVE_SPEED = 1.45f;
constexpr float COURANT = float(WAVE_SPEED * TICK_SECONDS / TEXEL_SIZE);
static_assert(COURANT * COURANT < 0.48f);

const char *const WAKE_SHADER = R"WAKE(
#version 450

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0, rg16f) uniform readonly image2D wave_in;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2D wave_out;
layout(set = 0, binding = 2, rgba16f) uniform writeonly image2D surface_normals;

layout(push_constant, std430) uniform Params {
	ivec2 shift;
	uint write_normals;
	uint unused;
	vec4 segment;
	vec4 wave; // source radius in texels, strength, inverse texel size, squared Courant number
} params;

vec2 wave_at(ivec2 pixel, ivec2 size) {
	if (any(lessThan(pixel, ivec2(0))) || any(greaterThanEqual(pixel, size))) {
		return vec2(0.0);
	}
	return imageLoad(wave_in, pixel).rg;
}

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(wave_in);
	if (any(greaterThanEqual(pixel, size))) {
		return;
	}
	ivec2 sample_pixel = pixel + params.shift;
	vec2 height_history = wave_at(sample_pixel, size);
	float left = wave_at(sample_pixel + ivec2(-1, 0), size).r;
	float right = wave_at(sample_pixel + ivec2(1, 0), size).r;
	float near_height = wave_at(sample_pixel + ivec2(0, -1), size).r;
	float far_height = wave_at(sample_pixel + ivec2(0, 1), size).r;
	if (params.write_normals != 0u) {
		vec2 gradient = vec2(left - right, near_height - far_height) * (params.wave.z * 0.5);
		vec2 encoded = clamp(vec2(0.5) + gradient / 0.32, vec2(0.0), vec2(1.0));
		float crest = max(smoothstep(0.00025, 0.010, height_history.r), 0.65 * smoothstep(0.004, 0.105, length(gradient)));
		imageStore(surface_normals, pixel, vec4(encoded, crest, 1.0));
		return;
	}

	// Damped leapfrog integration of the five-point Laplacian.
	ivec2 edge = min(pixel, size - ivec2(1) - pixel);
	float interior = smoothstep(0.0, 20.0, float(min(edge.x, edge.y)));
	float velocity = (height_history.r - height_history.g) * mix(0.49, 0.944, interior);
	float laplacian = left + right + near_height + far_height - 4.0 * height_history.r;
	float height = height_history.r + velocity + params.wave.w * laplacian;

	if (params.wave.y > 0.0) {
		vec2 segment = params.segment.zw - params.segment.xy;
		vec2 from_start = vec2(pixel) + vec2(0.5) - params.segment.xy;
		float along = clamp(dot(from_start, segment) / max(dot(segment, segment), 0.0001), 0.0, 1.0);
		float radius = length(from_start - along * segment) / params.wave.x;
		float pressure = exp(-3.0 * radius * radius) * (1.0 - smoothstep(0.72, 1.0, radius));
		// A submerged leg displaces water down at the contact and raises the rim.
		float rim = exp(-24.0 * (radius - 0.83) * (radius - 0.83)) * (1.0 - smoothstep(0.92, 1.20, radius));
		height += (0.0045 * rim - 0.014 * pressure) * params.wave.y * interior;
	}

	float attenuation = mix(0.80, 1.0, interior) * (params.wave.y > 0.0 ? 0.998 : 0.982);
	height = clamp(height * attenuation, -0.10, 0.10);
	imageStore(wave_out, pixel, vec4(height, height_history.r * attenuation, 0.0, 0.0));
}
)WAKE";

struct WakePushConstants {
	int32_t shift[2] = {};
	uint32_t write_normals = 0;
	uint32_t unused = 0;
	float segment[4] = {};
	float wave[4] = { 1.0f, 0.0f, float(1.0 / TEXEL_SIZE), COURANT * COURANT };
};
static_assert(sizeof(WakePushConstants) == 48);

class WakeRenderState : public RefCounted {
	RID shader;
	RID pipeline;
	RID fields[2];
	RID uniform_sets[2];
	RID normals;
	int current_field = 0;
	bool initialization_attempted = false;
	SafeFlag ready;
	SafeFlag failed;

	static void _free_resources(RID p_shader, RID p_first_field, RID p_second_field, RID p_normals) {
		if (RD *rd = RD::get_singleton()) {
			// Freeing the shader also releases its pipeline and uniform sets.
			for (const RID &rid : { p_shader, p_first_field, p_second_field, p_normals }) {
				if (rid.is_valid()) {
					rd->free_rid(rid);
				}
			}
		}
	}

	bool _initialize(RD &p_rd, const Ref<Texture2D> &p_texture) {
		initialization_attempted = true;
		RD::TextureFormat state_format;
		state_format.format = RD::DATA_FORMAT_R16G16_SFLOAT;
		state_format.width = RESOLUTION;
		state_format.height = RESOLUTION;
		state_format.usage_bits = RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;

		String shader_source = WAKE_SHADER;
		if (!p_rd.texture_is_format_supported_for_usage(state_format.format, state_format.usage_bits)) {
			state_format.format = RD::DATA_FORMAT_R32G32_SFLOAT;
			shader_source = shader_source.replace("rg16f", "rg32f");
		}
		RD::TextureFormat normal_format = state_format;
		normal_format.format = RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
		normal_format.usage_bits |= RD::TEXTURE_USAGE_SAMPLING_BIT;
		if (!p_rd.texture_is_format_supported_for_usage(state_format.format, state_format.usage_bits) ||
				!p_rd.texture_is_format_supported_for_usage(normal_format.format, normal_format.usage_bits)) {
			return false;
		}

		RD::ShaderStageSPIRVData stage;
		stage.shader_stage = RD::SHADER_STAGE_COMPUTE;
		String error;
		stage.spirv = p_rd.shader_compile_spirv_from_source(stage.shader_stage, shader_source, RD::SHADER_LANGUAGE_GLSL, &error);
		ERR_FAIL_COND_V_MSG(stage.spirv.is_empty(), false, vformat("Could not compile the water wake compute shader: %s", error));
		shader = p_rd.shader_create_from_spirv(Vector<RD::ShaderStageSPIRVData>{ stage }, "Crimson Water Wake");
		ERR_FAIL_COND_V(shader.is_null(), false);
		pipeline = p_rd.compute_pipeline_create(shader);
		fields[0] = p_rd.texture_create(state_format, RD::TextureView());
		fields[1] = p_rd.texture_create(state_format, RD::TextureView());
		normals = p_rd.texture_create(normal_format, RD::TextureView());
		ERR_FAIL_COND_V(pipeline.is_null() || fields[0].is_null() || fields[1].is_null() || normals.is_null(), false);
		for (int i = 0; i < 2; ++i) {
			Vector<RD::Uniform> uniforms = {
				RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 0, fields[i]),
				RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 1, fields[1 - i]),
				RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 2, normals),
			};
			uniform_sets[i] = p_rd.uniform_set_create(uniforms, shader, 0);
			ERR_FAIL_COND_V(uniform_sets[i].is_null(), false);
		}
		static_cast<Texture2DRD *>(p_texture.ptr())->set_texture_rd_rid(normals);
		return true;
	}

	void _dispatch(RD &p_rd, const WakePushConstants &p_params) {
		const RD::ComputeListID list = p_rd.compute_list_begin();
		p_rd.compute_list_bind_compute_pipeline(list, pipeline);
		p_rd.compute_list_bind_uniform_set(list, uniform_sets[current_field], 0);
		p_rd.compute_list_set_push_constant(list, &p_params, sizeof(p_params));
		p_rd.compute_list_dispatch(list, RESOLUTION / WORKGROUP_SIZE, RESOLUTION / WORKGROUP_SIZE, 1);
		p_rd.compute_list_end();
	}

	void _advance(const Ref<Texture2D> &p_texture, Vector2i p_shift, const Vector2 &p_contact_from, const Vector2 &p_contact_to, const Vector2 &p_source, int p_steps, bool p_reset) {
		RD *rd = RD::get_singleton();
		if (!rd || failed.is_set()) {
			return;
		}
		if (!initialization_attempted) {
			if (!_initialize(*rd, p_texture)) {
				failed.set();
				return;
			}
			p_reset = true;
		}
		if (p_reset) {
			for (const RID &field : fields) {
				rd->texture_clear(field, Color(0, 0, 0, 0), 0, 1, 0, 1);
			}
			current_field = 0;
			p_shift = Vector2i();
		}

		WakePushConstants params;
		params.wave[0] = MAX(float(p_source.x / TEXEL_SIZE), 1.0f);
		params.wave[1] = float(p_source.y);
		for (int i = 0; i < p_steps; ++i) {
			const Vector2 start = p_contact_from.lerp(p_contact_to, real_t(i) / p_steps);
			const Vector2 end = p_contact_from.lerp(p_contact_to, real_t(i + 1) / p_steps);
			params.shift[0] = i == 0 ? p_shift.x : 0;
			params.shift[1] = i == 0 ? p_shift.y : 0;
			params.segment[0] = float(start.x);
			params.segment[1] = float(start.y);
			params.segment[2] = float(end.x);
			params.segment[3] = float(end.y);
			_dispatch(*rd, params);
			current_field = 1 - current_field;
		}
		params.shift[0] = 0;
		params.shift[1] = 0;
		params.write_normals = 1;
		_dispatch(*rd, params);
		ready.set();
	}

public:
	bool is_ready() const { return ready.is_set(); }
	bool has_failed() const { return failed.is_set(); }

	static void advance(const Ref<RefCounted> &p_state, const Ref<Texture2D> &p_texture, Vector2i p_shift, const Vector2 &p_contact_from, const Vector2 &p_contact_to, const Vector2 &p_source, int p_steps, bool p_reset) {
		static_cast<WakeRenderState *>(p_state.ptr())->_advance(p_texture, p_shift, p_contact_from, p_contact_to, p_source, p_steps, p_reset);
	}

	~WakeRenderState() {
		if (RenderingServer *rs = RenderingServer::get_singleton(); rs && (shader.is_valid() || fields[0].is_valid() || fields[1].is_valid() || normals.is_valid())) {
			if (rs->is_on_render_thread()) {
				_free_resources(shader, fields[0], fields[1], normals);
			} else {
				rs->call_on_render_thread(callable_mp_static(&_free_resources).bind(shader, fields[0], fields[1], normals));
			}
		}
	}
};

} // namespace
#endif // RD_ENABLED

void CrimsonWaterWake::update(const Vector2 &p_center, const Vector2 &p_contact_from, const Vector2 &p_contact_to, real_t p_radius, real_t p_strength, double p_delta) {
#ifdef RD_ENABLED
	RenderingServer *rs = RenderingServer::get_singleton();
	if (!rs || rs->get_current_rendering_method() != "forward_plus" || !rs->get_rendering_device() || !p_center.is_finite() ||
			(render_state.is_valid() && static_cast<WakeRenderState *>(render_state.ptr())->has_failed())) {
		stop();
		return;
	}
	const double delta = Math::is_finite(p_delta) ? CLAMP(p_delta, 0.0, 1.0) : 0.0;
	const bool pulse = Math::is_finite(p_strength) && p_strength > 0.001 && Math::is_finite(p_radius) && p_radius > 0.0 &&
			p_contact_from.is_finite() && p_contact_to.is_finite();
	if (pulse) {
		if (pending_strength <= 0.0) {
			pending_from = p_contact_from.distance_to(p_contact_to) < FIELD_SPAN * 0.5 ? p_contact_from : p_contact_to;
		}
		pending_to = p_contact_to;
		pending_radius = CLAMP(p_radius, TEXEL_SIZE, FIELD_SPAN * 0.125);
		pending_strength = MAX(pending_strength, MIN(p_strength, real_t(1.0)));
		idle_seconds = 0.0;
	} else if (!active) {
		return;
	} else {
		idle_seconds += delta;
		if (idle_seconds >= INACTIVE_SECONDS) {
			stop();
			return;
		}
	}

	tick_remainder += delta;
	const int elapsed_steps = int(tick_remainder / TICK_SECONDS);
	if (active && elapsed_steps == 0) {
		return;
	}
	tick_remainder -= elapsed_steps * TICK_SECONDS;
	const int steps = CLAMP(elapsed_steps, 1, MAX_CATCH_UP_STEPS);
	const Vector2 anchor_position = ((p_center - Vector2(FIELD_SPAN, FIELD_SPAN) * 0.5) / TEXEL_SIZE).round();
	// Leave room for signed differences even when the caller teleports a great distance.
	constexpr real_t anchor_limit = real_t(1 << 29);
	if (Math::abs(anchor_position.x) > anchor_limit || Math::abs(anchor_position.y) > anchor_limit) {
		stop();
		return;
	}
	const Vector2i new_anchor = Vector2i(anchor_position);
	const Vector2i shift = new_anchor - anchor;
	const bool reset = !active || Math::abs(shift.x) >= RESOLUTION || Math::abs(shift.y) >= RESOLUTION;
	anchor = new_anchor;
	origin = Vector2(anchor) * TEXEL_SIZE;

	if (render_state.is_null()) {
		render_state = memnew(WakeRenderState);
		Ref<Texture2DRD> new_texture;
		new_texture.instantiate();
		// Materials can retain the texture independently of the simulation helper.
		// Keep its backing RenderingDevice image valid for that same lifetime.
		new_texture->set_meta(SNAME("_crimson_wake_resources"), render_state);
		texture = new_texture;
	}
	const Vector2 from_texel = (pending_from - origin) / TEXEL_SIZE;
	const Vector2 to_texel = (pending_to - origin) / TEXEL_SIZE;
	const Vector2 source(pending_radius, pending_strength);
	rs->call_on_render_thread(callable_mp_static(&WakeRenderState::advance).bind(render_state, texture, shift, from_texel, to_texel, source, steps, reset));
	pending_strength = 0.0;
	active = true;
#endif // RD_ENABLED
}

void CrimsonWaterWake::stop() {
	active = false;
	pending_strength = 0.0;
	tick_remainder = 0.0;
	idle_seconds = 0.0;
}

Ref<Texture2D> CrimsonWaterWake::get_texture() const {
#ifdef RD_ENABLED
	if (active && render_state.is_valid() && static_cast<const WakeRenderState *>(render_state.ptr())->is_ready()) {
		return texture;
	}
#endif
	return Ref<Texture2D>();
}
