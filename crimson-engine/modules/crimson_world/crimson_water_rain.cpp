/**************************************************************************/
/*  crimson_water_rain.cpp                                                    */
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

#include "crimson_water_rain.h"

#include "core/math/math_funcs.h"
#include "scene/gui/color_rect.h"
#include "scene/main/viewport.h"
#include "scene/resources/shader.h"

namespace {

constexpr int FIELD_RESOLUTION = 384;
constexpr real_t TEXEL_SIZE = CrimsonWaterRain::FIELD_SPAN / FIELD_RESOLUTION;
constexpr real_t IMPACT_CELL_SIZE = 0.86;
constexpr double TICK_SECONDS = 0.025;
constexpr int64_t TICK_LIMIT = 1 << 28;

const char *const RAIN_SHADER = R"RAIN(
shader_type canvas_item;
render_mode unshaded, blend_disabled;

uniform ivec2 origin_cell = ivec2(0);
uniform vec2 origin_in_cell = vec2(0.0);
uniform float cell_size = 0.86;
uniform float field_span = 18.0;
uniform int simulation_tick = 96;
uniform float intensity = 0.0;

const int PERIOD = 16;
const int LIFETIME = 30;
const float STEP_SECONDS = 0.025;

uint hash_impulse(ivec2 cell, int epoch) {
	uint h = uint(cell.x) * 0x8da6b343u ^ uint(cell.y) * 0xd8163841u ^ uint(epoch) * 0xcb1ab31fu;
	h ^= h >> 16u;
	h *= 0x7feb352du;
	h ^= h >> 15u;
	h *= 0x846ca68bu;
	return h ^ (h >> 16u);
}

float sample_bits(uint value) {
	return float(value & 255u) / 255.0;
}

vec3 ripple_profile(vec2 point, ivec2 cell, int epoch) {
	uint hash = hash_impulse(cell, epoch);
	// Stable thinning of the impact population while a weather transition changes density.
	float activation = smoothstep(sample_bits(hash) * 0.92, sample_bits(hash) * 0.92 + 0.08, intensity);
	int age_ticks = simulation_tick - epoch * PERIOD - int((hash >> 8u) & 15u);
	if (activation <= 0.0 || age_ticks <= 0 || age_ticks >= LIFETIME) {
		return vec3(0.0);
	}
	vec2 center = vec2(sample_bits(hash >> 16u), sample_bits(hash >> 24u)) * cell_size;
	vec2 offset = point - center;
	float distance_to_impact = length(offset);
	float age = float(age_ticks) * STEP_SECONDS;
	float front = 0.052 + age * 0.69;
	float band_width = 0.067 + age * 0.046;
	float band = (distance_to_impact - front) / band_width;
	if (abs(band) > 2.0 || distance_to_impact < 0.0001) {
		return vec3(0.0);
	}
	float lifetime = float(LIFETIME) * STEP_SECONDS;
	float fade = smoothstep(0.0, 0.09, age) * pow(1.0 - age / lifetime, 1.6);
	float phase = band * 2.05;
	float envelope = exp(-band * band);
	// Negative radial derivative of a damped height impulse, for direct addition to normal.xz.
	float slope = activation * fade * 0.0042 / band_width * envelope *
		(2.0 * band * cos(phase) + 2.05 * sin(phase));
	float crest = (distance_to_impact - front) / (0.030 + age * 0.022);
	return vec3(offset * (slope / distance_to_impact), activation * fade * exp(-crest * crest));
}

void fragment() {
	// Split the authored origin into an integer cell and a small local offset for precision.
	vec2 from_origin = origin_in_cell + UV * field_span;
	ivec2 local_cell = ivec2(floor(from_origin / cell_size));
	vec2 in_cell = from_origin - vec2(local_cell) * cell_size;
	ivec2 cell = origin_cell + local_cell;
	int epoch = simulation_tick / PERIOD;
	vec3 response = vec3(0.0);
	// The maximum active ring radius is smaller than cell_size.
	for (int y = -1; y <= 1; ++y) {
		for (int x = -1; x <= 1; ++x) {
			ivec2 neighbor = ivec2(x, y);
			vec2 point = in_cell - vec2(neighbor) * cell_size;
			for (int previous = 0; previous < 3; ++previous) {
				response += ripple_profile(point, cell + neighbor, epoch - previous);
			}
		}
	}
	// Use RG for signed slope and B for the transient crest's light scattering.
	COLOR = vec4(clamp(vec2(0.5) + response.xy * 5.0, vec2(0.0), vec2(1.0)), min(response.z, 1.0), 1.0);
}
)RAIN";

} // namespace

SubViewport *CrimsonWaterRain::_create_viewport(Node *p_parent) {
	SubViewport *viewport = memnew(SubViewport);
	viewport->set_name(SNAME("WaterRainField"));
	viewport->set_size(Vector2i(FIELD_RESOLUTION, FIELD_RESOLUTION));
	viewport->set_disable_3d(true);
	viewport->set_use_hdr_2d(true);
	viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
	p_parent->add_child(viewport, false, Node::INTERNAL_MODE_BACK);
	viewport_id = viewport->get_instance_id();

	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(RAIN_SHADER);
	material.instantiate();
	material->set_shader(shader);
	material->set_shader_parameter(SNAME("cell_size"), IMPACT_CELL_SIZE);
	material->set_shader_parameter(SNAME("field_span"), FIELD_SPAN);

	ColorRect *surface = memnew(ColorRect);
	surface->set_size(Vector2(FIELD_RESOLUTION, FIELD_RESOLUTION));
	surface->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	surface->set_material(material);
	viewport->add_child(surface, false, Node::INTERNAL_MODE_BACK);
	return viewport;
}

void CrimsonWaterRain::update(Node *p_parent, const Vector2 &p_authored_center, real_t p_intensity, double p_delta) {
	if (!p_parent || !p_parent->is_inside_tree() || !p_authored_center.is_finite() || !Math::is_finite(p_intensity) || p_intensity <= 0.0) {
		stop();
		return;
	}
	SubViewport *viewport = ObjectDB::get_instance<SubViewport>(viewport_id);
	if (!viewport || viewport->get_parent() != p_parent) {
		if (viewport) {
			viewport->queue_free();
		}
		viewport = _create_viewport(p_parent);
		active = false;
	}

	if (Math::is_finite(p_delta) && p_delta > 0.0) {
		tick_remainder += MIN(p_delta, 1.0);
	}
	const int64_t steps = int64_t(tick_remainder / TICK_SECONDS);
	if (active && steps == 0) {
		return;
	}
	tick_remainder -= double(steps) * TICK_SECONDS;
	tick = 96 + (tick - 96 + steps) % (TICK_LIMIT - 96);

	const Vector2 unsnapped = p_authored_center - Vector2(FIELD_SPAN, FIELD_SPAN) * 0.5;
	origin = (unsnapped / TEXEL_SIZE).round() * TEXEL_SIZE;
	const Vector2 cell = (origin / IMPACT_CELL_SIZE).floor();
	material->set_shader_parameter(SNAME("origin_cell"), Vector2i(cell));
	material->set_shader_parameter(SNAME("origin_in_cell"), origin - cell * IMPACT_CELL_SIZE);
	material->set_shader_parameter(SNAME("simulation_tick"), tick);
	material->set_shader_parameter(SNAME("intensity"), CLAMP(p_intensity, 0.0, 1.0));
	// The child viewport renders before the parent that samples it.
	viewport->set_update_mode(SubViewport::UPDATE_ONCE);
	active = true;
}

void CrimsonWaterRain::stop() {
	if (active) {
		if (SubViewport *viewport = ObjectDB::get_instance<SubViewport>(viewport_id)) {
			viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
		}
		active = false;
		tick_remainder = 0.0;
	}
}

Ref<Texture2D> CrimsonWaterRain::get_texture() const {
	const SubViewport *viewport = ObjectDB::get_instance<SubViewport>(viewport_id);
	return viewport ? Ref<Texture2D>(viewport->get_texture()) : Ref<Texture2D>();
}
