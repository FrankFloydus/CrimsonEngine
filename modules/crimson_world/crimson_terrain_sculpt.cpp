/**************************************************************************/
/*  crimson_terrain_sculpt.cpp                                             */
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

#include "crimson_terrain.h"

#include "core/templates/hashfuncs.h"
#ifdef TOOLS_ENABLED
#include "core/io/image.h"
#include "scene/resources/image_texture.h"

#include <array>
#endif

namespace {
real_t noise_corner(Vector2i p_corner) {
	const uint32_t hash = hash_fmix32(uint32_t(p_corner.x) * 0xa78832f3U ^ uint32_t(p_corner.y) * 0x81f31d6bU);
	return real_t(hash & 0xffffU) * (real_t(2.0) / 65535.0) - real_t(1.0);
}

real_t ridge_noise(const Vector2 &p_location) {
	const Vector2 corner = p_location.floor();
	const Vector2 fraction = p_location - corner;
	const Vector2 blend = fraction * fraction * (Vector2(3, 3) - fraction * 2.0);
	const Vector2i grid(corner);
	const real_t top = Math::lerp(noise_corner(grid), noise_corner(grid + Vector2i(1, 0)), blend.x);
	const real_t bottom = Math::lerp(noise_corner(grid + Vector2i(0, 1)), noise_corner(grid + Vector2i(1, 1)), blend.x);
	return Math::lerp(top, bottom, blend.y);
}

struct RidgePoint {
	Vector2 position;
	real_t distance = 0.0;
	real_t crest = 1.0;
};

#ifdef TOOLS_ENABLED
constexpr int MAX_LANDSCAPE_CURSOR_POSITIONS = 10;
constexpr real_t LANDSCAPE_HEIGHT_UNIT = real_t(1.0 / 128.0);
constexpr real_t LANDSCAPE_MIN_HEIGHT = -32768 * LANDSCAPE_HEIGHT_UNIT;
constexpr real_t LANDSCAPE_MAX_HEIGHT = 32767 * LANDSCAPE_HEIGHT_UNIT;

real_t landscape_sculpt_height(real_t p_height, real_t p_delta) {
	const real_t target = p_height + p_delta;
	// An Unreal heightmap has a 16-bit range. Leave the extended range available
	// for older Crimson heightfields authored beyond those limits.
	return p_height >= LANDSCAPE_MIN_HEIGHT && p_height <= LANDSCAPE_MAX_HEIGHT ? CLAMP(target, LANDSCAPE_MIN_HEIGHT, LANDSCAPE_MAX_HEIGHT) : target;
}

float landscape_circle_weight(float p_distance, float p_radius, float p_falloff, int p_curve) {
	const float inner = (1.0f - p_falloff) * p_radius;
	const float feather = p_falloff * p_radius;
	if (p_curve == Terrain::SCULPT_FALLOFF_SPHERICAL || p_curve == Terrain::SCULPT_FALLOFF_TIP) {
		if (p_distance <= inner) {
			return 1.0f;
		}
		if (p_distance > inner + feather || feather <= 0.0f) {
			return 0.0f;
		}
		const float ratio = CLAMP((p_distance - inner) / feather, 0.0f, 1.0f);
		if (p_curve == Terrain::SCULPT_FALLOFF_SPHERICAL) {
			return Math::sqrt(1.0f - ratio * ratio);
		}
		const float tip = CLAMP((feather + inner - p_distance) / feather, 0.0f, 1.0f);
		return 1.0f - Math::sqrt(1.0f - tip * tip);
	}
	const float linear = p_distance < inner ? 1.0f : (feather > 0.0f ? MAX(0.0f, 1.0f - (p_distance - inner) / feather) : 0.0f);
	return p_curve == Terrain::SCULPT_FALLOFF_LINEAR ? linear : linear * linear * (3.0f - 2.0f * linear);
}

int landscape_cursor_index(int p_position, int p_position_count) {
	return p_position_count <= MAX_LANDSCAPE_CURSOR_POSITIONS ? p_position : p_position * (p_position_count - 1) / (MAX_LANDSCAPE_CURSOR_POSITIONS - 1);
}

Rect2i landscape_brush_disk_bounds(const Vector2 &p_center, real_t p_radius, const Vector2 &p_limits) {
	if (!p_center.is_finite() || p_center.x + p_radius < 0.0 || p_center.y + p_radius < 0.0 ||
			p_center.x - p_radius > p_limits.x || p_center.y - p_radius > p_limits.y) {
		return Rect2i();
	}
	const Vector2 padding(p_radius, p_radius);
	const Vector2i first((p_center - padding).floor().clamp(Vector2(), p_limits));
	const Vector2i last((p_center + padding).ceil().clamp(Vector2(), p_limits));
	return Rect2i(first, last - first + Vector2i(1, 1));
}

int landscape_mask_channel(Image::Format p_format, int p_channel) {
	switch (p_format) {
		case Image::FORMAT_L8:
		case Image::FORMAT_R8:
		case Image::FORMAT_RF:
		case Image::FORMAT_RH:
		case Image::FORMAT_R16:
		case Image::FORMAT_R16I:
			return 0;
		case Image::FORMAT_LA8:
			return p_channel == 3 ? 3 : 0;
		case Image::FORMAT_RG8:
		case Image::FORMAT_RGF:
		case Image::FORMAT_RGH:
		case Image::FORMAT_RG16:
		case Image::FORMAT_RG16I:
			return p_channel < 2 ? p_channel : 0;
		case Image::FORMAT_RGB8:
		case Image::FORMAT_RGB565:
		case Image::FORMAT_RGBF:
		case Image::FORMAT_RGBH:
		case Image::FORMAT_RGBE9995:
		case Image::FORMAT_RGB16:
		case Image::FORMAT_RGB16I:
			return p_channel == 3 ? 0 : p_channel;
		default:
			return p_channel;
	}
}

const std::array<uint8_t, 256> &landscape_linear_color_bytes() {
	static const std::array<uint8_t, 256> table = [] {
		std::array<uint8_t, 256> result;
		for (int encoded = 0; encoded < 256; ++encoded) {
			const float value = float(encoded) / 255.0f;
			const float linear = Color(value, value, value).srgb_to_linear().r;
			result[encoded] = uint8_t(Math::round(linear * 255.0f));
		}
		return result;
	}();
	return table;
}

Ref<Image> landscape_default_brush_mask() {
	constexpr int side = 64;
	PackedByteArray data;
	ERR_FAIL_COND_V(data.resize(side * side) != OK, Ref<Image>());
	uint8_t *output = data.ptrw();
	for (int y = 0; y < side; ++y) {
		for (int x = 0; x < side; ++x) {
			const Vector2 position = (Vector2(x, y) + Vector2(0.5, 0.5)) * (2.0 / side) - Vector2(1.0, 1.0);
			const real_t distance = (position / Vector2(0.91, 0.72)).length();
			*output++ = uint8_t(Math::round((1.0 - Math::smoothstep(real_t(0.25), real_t(1.0), distance)) * 255.0));
		}
	}
	return Image::create_from_data(side, side, false, Image::FORMAT_R8, data);
}
#endif
} // namespace

real_t Terrain::_height_brush_falloff(real_t p_distance, real_t p_falloff) {
	if (p_distance >= 1.0) {
		return 0.0;
	}
	return p_falloff <= 0.0 ? real_t(1.0) : Math::smoothstep(real_t(0.0), p_falloff, real_t(1.0) - p_distance);
}

#ifdef TOOLS_ENABLED
real_t Terrain::get_editor_circular_sculpt_support_radius(real_t p_radius) const {
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t radius_in_samples = p_radius / step;
	const real_t filter = real_t(1.0) - Math::smoothstep(real_t(0.0), real_t(3.0), radius_in_samples);
	return filter > 0.0 ? Math::sqrt(p_radius * p_radius + real_t(2.4) * step * step * filter) : p_radius;
}

void Terrain::_update_landscape_editor_brush_texture() {
	landscape_editor_brush_texels.clear();
	landscape_editor_brush_texel_size = Vector2i();
	landscape_editor_preview_texture.unref();
	Ref<Image> image = landscape_editor_brush.texture.is_valid() ? landscape_editor_brush.texture->get_image() : Ref<Image>();
	if (image.is_valid() && image->is_compressed()) {
		image = image->duplicate();
		if (image->decompress() != OK) {
			image.unref();
		}
	}
	if (image.is_null() || image->is_empty()) {
		image = landscape_default_brush_mask();
		if (image.is_valid()) {
			landscape_editor_brush_texel_size = image->get_size();
			landscape_editor_brush_texels = image->get_data();
		}
		return;
	}
	const Vector2i dimensions = image->get_size();
	const int64_t pixels = int64_t(dimensions.x) * dimensions.y;
	ERR_FAIL_COND(landscape_editor_brush_texels.resize(pixels) != OK);
	const Image::Format format = image->get_format();
	const int channel = landscape_mask_channel(format, CLAMP(landscape_editor_brush.texture_channel, 0, 3));
	uint8_t *texels = landscape_editor_brush_texels.ptrw();
	if (format == Image::FORMAT_RGB8 || format == Image::FORMAT_RGBA8) {
		// Color channels in ordinary 8-bit color images are sRGB. The alpha
		// channel stores coverage directly and stays linear.
		const int stride = format == Image::FORMAT_RGB8 ? 3 : 4;
		const PackedByteArray data = image->get_data();
		ERR_FAIL_COND(data.size() < pixels * stride);
		const uint8_t *source = data.ptr() + channel;
		if (channel < 3) {
			const std::array<uint8_t, 256> &linearize = landscape_linear_color_bytes();
			for (int64_t i = 0; i < pixels; ++i) {
				texels[i] = linearize[source[i * stride]];
			}
		} else {
			for (int64_t i = 0; i < pixels; ++i) {
				texels[i] = source[i * stride];
			}
		}
	} else {
		for (int y = 0; y < dimensions.y; ++y) {
			for (int x = 0; x < dimensions.x; ++x) {
				const float value = CLAMP(image->get_pixel(x, y)[channel], 0.0f, 1.0f);
				*texels++ = uint8_t(Math::round(value * 255.0f));
			}
		}
	}
	landscape_editor_brush_texel_size = dimensions;
}

void Terrain::set_landscape_editor_brush_settings(const LandscapeEditorBrushSettings &p_settings) {
	const bool new_texture = landscape_editor_brush.texture != p_settings.texture || landscape_editor_brush.texture_channel != p_settings.texture_channel;
	landscape_editor_brush = p_settings;
	set_sculpt_falloff_curve(p_settings.falloff_curve);
	const bool textured = p_settings.shape == SCULPT_BRUSH_ALPHA || p_settings.shape == SCULPT_BRUSH_PATTERN;
	if (new_texture || (textured && landscape_editor_brush_texels.is_empty())) {
		_update_landscape_editor_brush_texture();
	}

	const bool world_pattern = p_settings.shape == SCULPT_BRUSH_PATTERN && p_settings.pattern_world_space;
	const real_t angle = Math::deg_to_rad(world_pattern ? -p_settings.pattern_world_rotation_degrees : p_settings.rotation_degrees);
	landscape_editor_texture_rotation = Vector2(Math::cos(angle), Math::sin(angle));
	if (p_settings.shape != SCULPT_BRUSH_PATTERN || landscape_editor_brush_texels.is_empty()) {
		return;
	}
	const Vector2 texel_size(landscape_editor_brush_texel_size);
	if (world_pattern) {
		const Vector2 origin = p_settings.pattern_world_origin;
		const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
		const Vector3 local_origin = world.affine_inverse().xform(Vector3(origin.x, 0.0, origin.y));
		const real_t step = real_t(cell_size) / height_segments_per_cell;
		const real_t repeat = MAX(p_settings.pattern_world_repeat_m, real_t(0.005));
		const real_t scale = step * world.basis.get_column(0).length() / repeat;
		const Vector2 local_scale(scale * texel_size.y / texel_size.x, scale);
		Vector2 bias = -Vector2(local_origin.x, local_origin.z) / step * local_scale;
		if (p_settings.pattern_world_centered) {
			bias += Vector2(0.5, 0.5).rotated(-angle);
		}
		landscape_editor_pattern_scale = texel_size * local_scale;
		landscape_editor_pattern_bias = texel_size * bias;
	} else {
		const real_t scale = real_t(1.0) / CLAMP(p_settings.pattern_scale, real_t(0.005), real_t(5.0));
		landscape_editor_pattern_scale = Vector2(scale, scale);
		landscape_editor_pattern_bias = p_settings.pattern_pan * texel_size;
	}
}

void Terrain::move_landscape_editor_brush(const Vector3 &p_world_hit, uint64_t p_time_usec) {
	if (landscape_editor_brush.shape != SCULPT_BRUSH_ALPHA || !landscape_editor_brush.auto_rotate || !p_world_hit.is_finite()) {
		return;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector3 local = to_local(p_world_hit);
	const Vector2 position(local.x, local.z);
	const Vector2 delta = position - landscape_editor_alpha_position;
	// Track local positions across height refinement. Rotate after moving half a sample at the current spacing.
	if (delta.length_squared() < step * step * real_t(0.25)) {
		return;
	}
	const uint64_t elapsed_usec = p_time_usec >= landscape_editor_alpha_time_usec ? p_time_usec - landscape_editor_alpha_time_usec : 0;
	const real_t blend = MIN(real_t(elapsed_usec) / real_t(100000), real_t(1.0));
	landscape_editor_alpha_angle = Math::lerp(landscape_editor_alpha_angle, Math::atan2(-delta.y, delta.x), blend);
	landscape_editor_alpha_rotation = Vector2(Math::cos(landscape_editor_alpha_angle), Math::sin(landscape_editor_alpha_angle));
	landscape_editor_alpha_position = position;
	landscape_editor_alpha_time_usec = p_time_usec;
}

bool Terrain::prepare_landscape_editor_brush_tick(const Vector3 &p_world_hit, uint64_t p_time_usec) {
	if (landscape_editor_brush.shape != SCULPT_BRUSH_ALPHA || !landscape_editor_brush.auto_rotate || landscape_editor_alpha_position != Vector2()) {
		return true;
	}
	const Vector3 local = to_local(p_world_hit);
	landscape_editor_alpha_position = Vector2(local.x, local.z);
	landscape_editor_alpha_time_usec = p_time_usec;
	landscape_editor_alpha_angle = 0.0;
	landscape_editor_alpha_rotation = Vector2(1.0, 0.0);
	// The first apply without a tracked cursor establishes the direction origin.
	return false;
}

bool Terrain::is_editor_terrain_component_loaded(Vector2i p_cell) const {
	if (!has_terrain_component(p_cell) || hidden_overview_cells.has(p_cell)) {
		return false;
	}
	const NodePath owner = landscape_component_levels.get(p_cell, NodePath());
	if (owner.is_empty()) {
		return true;
	}
	const Node3D *level = Object::cast_to<Node3D>(get_node_or_null(owner));
	return level && level->is_visible_in_tree();
}

bool Terrain::is_landscape_editor_brush_blocked(Span<Vector3> p_world_points, real_t p_radius, bool p_preview) const {
	if (hidden_overview_cells.is_empty() || p_world_points.is_empty() || landscape_editor_brush.shape == SCULPT_BRUSH_COMPONENT) {
		return false;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t radius = _landscape_editor_local_radius(p_radius) / step;
	if (!Math::is_finite(radius) || radius <= 0.0) {
		return false;
	}
	const bool hover_bounds = p_preview || _landscape_editor_uses_single_stamp();
	const int input_count = int(p_world_points.size());
	const int count = hover_bounds ? 1 : MIN(input_count, MAX_LANDSCAPE_CURSOR_POSITIONS);
	const Vector2 limit(_sample_width() - 1, _sample_depth() - 1);
	Rect2i bounds;
	for (int index = 0; index < count; ++index) {
		const int input = hover_bounds ? input_count - 1 : landscape_cursor_index(index, input_count);
		const Vector3 local = to_local(p_world_points[input]);
		const Rect2i spot = landscape_brush_disk_bounds(Vector2(local.x, local.z) / step, radius, limit);
		if (spot.has_area()) {
			bounds = bounds.has_area() ? bounds.merge(spot) : spot;
		}
	}
	if (!bounds.has_area()) {
		return false;
	}
	// Shared edge vertices belong to both components. Circle applies use the
	// exclusive positive bound for the unload check, two samples beyond hover.
	const Vector2i first = (bounds.position - Vector2i(1, 1)).max(Vector2i()) / height_segments_per_cell;
	const Vector2i last = (bounds.get_end() - (hover_bounds ? Vector2i(2, 2) : Vector2i())) / height_segments_per_cell;
	const Rect2i affected(first, last - first + Vector2i(1, 1));
	for (const Vector2i &cell : hidden_overview_cells) {
		if (affected.has_point(cell) && has_terrain_component(cell)) {
			return true;
		}
	}
	return false;
}

bool Terrain::configure_landscape_editor_brush_preview(ShaderMaterial &p_material, const Vector3 &p_world_hit, real_t p_radius, real_t p_falloff, Rect2 &r_bounds) {
	const bool textured = landscape_editor_brush.shape == SCULPT_BRUSH_ALPHA || landscape_editor_brush.shape == SCULPT_BRUSH_PATTERN;
	if (!textured || landscape_editor_brush_texels.is_empty()) {
		return false;
	}
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t radius = _landscape_editor_local_radius(p_radius) / step;
	if (radius <= 0.0 || !Math::is_finite(radius)) {
		return false;
	}
	if (landscape_editor_preview_texture.is_null()) {
		const Vector2i size = landscape_editor_brush_texel_size;
		landscape_editor_preview_texture = ImageTexture::create_from_image(Image::create_from_data(size.x, size.y, false, Image::FORMAT_R8, landscape_editor_brush_texels));
	}
	const bool stamp = landscape_editor_brush.shape == SCULPT_BRUSH_ALPHA;
	const Vector3 local = to_local(p_world_hit);
	const Vector2 center = Vector2(local.x, local.z) / step;
	const Vector2 radius_xy(radius, radius);
	r_bounds = Rect2(center - radius_xy, radius_xy * 2.0).intersection(Rect2(Vector2(), Vector2(_sample_width() - 1, _sample_depth() - 1)));
	if (!r_bounds.has_area()) {
		return false;
	}
	const Vector2 texel_size(landscape_editor_brush_texel_size);
	const real_t stamp_scale = MAX(texel_size.x, texel_size.y) / (radius * real_t(Math::SQRT2));
	p_material.set_shader_parameter(SNAME("mask_texture"), landscape_editor_preview_texture);
	p_material.set_shader_parameter(SNAME("brush_center"), center);
	p_material.set_shader_parameter(SNAME("brush_radius"), radius);
	p_material.set_shader_parameter(SNAME("brush_falloff"), p_falloff);
	p_material.set_shader_parameter(SNAME("alpha_stamp"), stamp);
	p_material.set_shader_parameter(SNAME("mask_rotation"), stamp && landscape_editor_brush.auto_rotate ? landscape_editor_alpha_rotation : landscape_editor_texture_rotation);
	p_material.set_shader_parameter(SNAME("mask_scale"), stamp ? Vector2(stamp_scale, stamp_scale) : landscape_editor_pattern_scale);
	p_material.set_shader_parameter(SNAME("mask_bias"), stamp ? texel_size * 0.5 : landscape_editor_pattern_bias);
	return true;
}

bool Terrain::_landscape_editor_uses_single_stamp() const {
	return landscape_editor_brush.shape != SCULPT_BRUSH_CIRCLE;
}

real_t Terrain::_landscape_editor_local_radius(real_t p_world_radius) const {
	const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
	const real_t x_scale = world.basis.get_column(0).length();
	return Math::is_finite(x_scale) && x_scale > 0.0 ? p_world_radius / x_scale : real_t(0.0);
}

real_t Terrain::_landscape_editor_stamp_weight(const Vector2 &p_sample, const Vector2 &p_center, real_t p_sample_radius, real_t p_falloff) const {
	const bool stamp_alpha = landscape_editor_brush.shape == SCULPT_BRUSH_ALPHA;
	const bool pattern = landscape_editor_brush.shape == SCULPT_BRUSH_PATTERN;
	const Vector2 offset = p_sample - p_center;
	if (!stamp_alpha && !pattern) {
		return landscape_circle_weight(offset.length(), p_sample_radius, p_falloff, landscape_editor_brush.falloff_curve);
	}
	const real_t weight = pattern ? landscape_circle_weight(offset.length(), p_sample_radius, p_falloff, SCULPT_FALLOFF_SMOOTH) : real_t(1.0);
	if (weight <= 0.0 || landscape_editor_brush_texels.is_empty()) {
		return 0.0;
	}
	const Vector2i last = landscape_editor_brush_texel_size - Vector2i(1, 1);
	const Vector2 size(landscape_editor_brush_texel_size);
	Vector2 alpha;
	if (stamp_alpha) {
		const real_t scale = real_t(MAX(size.x, size.y)) / (p_sample_radius * real_t(Math::SQRT2));
		const Vector2 rotation = landscape_editor_brush.auto_rotate ? landscape_editor_alpha_rotation : landscape_editor_texture_rotation;
		alpha = Vector2(offset.x * rotation.x - offset.y * rotation.y, offset.x * rotation.y + offset.y * rotation.x) * scale + size * 0.5;
		if (alpha.x < 0.0 || alpha.y < 0.0 || alpha.x > last.x || alpha.y > last.y) {
			return 0.0;
		}
	} else {
		const Vector2 position = p_sample * landscape_editor_pattern_scale + landscape_editor_pattern_bias;
		const Vector2 rotation = landscape_editor_texture_rotation;
		alpha = Vector2(Math::fposmod(position.x * rotation.x - position.y * rotation.y, size.x),
				Math::fposmod(position.x * rotation.y + position.y * rotation.x, size.y));
	}
	const Vector2i base = Vector2i(alpha.floor()).min(last);
	const Vector2i next = (base + Vector2i(1, 1)) % landscape_editor_brush_texel_size;
	const Vector2 ratio = alpha - Vector2(base);
	const uint8_t *texels = landscape_editor_brush_texels.ptr();
	const int width = landscape_editor_brush_texel_size.x;
	// The sampled axes use the same interpolation order as Landscape.
	const float left = Math::lerp(float(texels[base.y * width + base.x]) / 255.0f, float(texels[next.y * width + base.x]) / 255.0f, float(ratio.x));
	const float right = Math::lerp(float(texels[base.y * width + next.x]) / 255.0f, float(texels[next.y * width + next.x]) / 255.0f, float(ratio.x));
	return weight * Math::lerp(left, right, float(ratio.y));
}

Rect2i Terrain::get_landscape_component_brush_rectangle(const Vector3 &p_world_position, int p_size) const {
	if (!p_world_position.is_finite() || cell_size <= 0) {
		return Rect2i();
	}
	const int size = CLAMP(p_size, 1, 128);
	const Vector3 local = to_local(p_world_position) / real_t(cell_size);
	const real_t offset = (size - 1) * 0.5;
	const Vector2i first(Math::floor(local.x - offset), Math::floor(local.z - offset));
	return Rect2i(first, Vector2i(size, size));
}

bool Terrain::_build_landscape_component_brush(const Vector3 &p_world_position, Rect2i &r_bounds, Vector<float> &r_weights, bool p_apply_region_mask, int p_segments) const {
	const Rect2i intended = get_landscape_component_brush_rectangle(p_world_position, landscape_editor_brush.component_size);
	const Rect2i candidates = intended.intersection(Rect2i(Vector2i(), cell_count));
	Rect2i components;
	Vector<Vector2i> loaded;
	const Vector2i end = candidates.get_end();
	for (int z = candidates.position.y; z < end.y; ++z) {
		for (int x = candidates.position.x; x < end.x; ++x) {
			const Vector2i cell(x, z);
			if (is_editor_terrain_component_loaded(cell)) {
				loaded.push_back(cell);
				const Rect2i component(cell, Vector2i(1, 1));
				components = components.has_area() ? components.merge(component) : component;
			}
		}
	}
	if (!components.has_area()) {
		return false;
	}
	const Vector2i one(1, 1);
	const int stride = p_segments;
	r_bounds = Rect2i(components.position * stride, components.size * stride + one);
	if (!landscape_editor_brush.component_include_border) {
		// The outer border belongs to the full requested square. Seams between selected components stay covered.
		r_bounds = r_bounds.intersection(Rect2i(intended.position * stride + one, intended.size * stride - one));
	}
	if (!r_bounds.has_area() || int64_t(r_bounds.size.x) * r_bounds.size.y > INT32_MAX || r_weights.resize(r_bounds.size.x * r_bounds.size.y) != OK) {
		return false;
	}
	r_weights.fill(0.0f);
	float *weights = r_weights.ptrw();
	bool covered = false;
	for (const Vector2i &cell : loaded) {
		const Rect2i samples = Rect2i(cell * stride, Vector2i(stride, stride) + one).intersection(r_bounds);
		const Vector2i last = samples.get_end();
		for (int z = samples.position.y; z < last.y; ++z) {
			const int row = (z - r_bounds.position.y) * r_bounds.size.x - r_bounds.position.x;
			for (int x = samples.position.x; x < last.x; ++x) {
				const real_t mask = !p_apply_region_mask ? real_t(1.0) :
						(stride == height_segments_per_cell ? _height_region_sample_weight(Vector2i(x, z)) : _height_region_position_weight(Vector2(x, z) * (real_t(cell_size) / stride)));
				weights[row + x] = mask;
				covered = covered || mask > 0.0;
			}
		}
	}
	return covered;
}

bool Terrain::_build_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, Rect2i &r_bounds, Vector<float> &r_weights, bool p_apply_region_mask, bool p_sweep_circle, int p_segments) const {
	r_bounds = Rect2i();
	r_weights.clear();
	if (!_has_height_data() || p_world_points.is_empty() || !Math::is_finite(p_radius) || p_radius <= 0.0 || !Math::is_finite(p_falloff)) {
		return false;
	}
	// Paint and height share the world-space stamp and selection, each rasterized on its own lattice.
	const int segments = p_segments > 0 ? p_segments : height_segments_per_cell;
	if (landscape_editor_brush.shape == SCULPT_BRUSH_COMPONENT) {
		return _build_landscape_component_brush(p_world_points[p_world_points.size() - 1], r_bounds, r_weights, p_apply_region_mask, segments);
	}

	const real_t step = real_t(cell_size) / segments;
	const real_t stamp_scale = real_t(height_segments_per_cell) / segments;
	const real_t radius = _landscape_editor_local_radius(p_radius) / step;
	if (!Math::is_finite(radius) || radius <= 0.0) {
		return false;
	}
	const real_t falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));
	const Vector2 limit(cell_count * segments);
	const bool textured = _landscape_editor_uses_single_stamp();
	if (textured && landscape_editor_brush_texels.is_empty()) {
		return false;
	}
	const int center_count = textured ? 1 : MIN(p_world_points.size(), MAX_LANDSCAPE_CURSOR_POSITIONS);
	Vector2 centers[MAX_LANDSCAPE_CURSOR_POSITIONS];
	Rect2i spots[MAX_LANDSCAPE_CURSOR_POSITIONS];
	Vector2 sweep_deltas[MAX_LANDSCAPE_CURSOR_POSITIONS];
	real_t sweep_inverse_length_squared[MAX_LANDSCAPE_CURSOR_POSITIONS] = {};
	Rect2i previous_spot;
	for (int index = 0; index < center_count; ++index) {
		const int input_index = textured ? p_world_points.size() - 1 : landscape_cursor_index(index, p_world_points.size());
		const Vector3 local = to_local(p_world_points[input_index]);
		centers[index] = Vector2(local.x, local.z) / step;
		const Rect2i point_spot = landscape_brush_disk_bounds(centers[index], radius, limit);
		spots[index] = point_spot;
		if (p_sweep_circle && !textured && index > 0 && previous_spot.has_area() && point_spot.has_area()) {
			const Vector2 delta = centers[index - 1] - centers[index];
			const real_t length_squared = delta.length_squared();
			// Bridge ordinary cursor movement but leave gaps across long jumps.
			if (length_squared > 0.0 && length_squared <= 16.0 * radius * radius) {
				sweep_deltas[index] = delta;
				sweep_inverse_length_squared[index] = 1.0 / length_squared;
				spots[index] = point_spot.merge(previous_spot);
			}
		}
		previous_spot = point_spot;
		if (spots[index].has_area()) {
			r_bounds = r_bounds.has_area() ? r_bounds.merge(spots[index]) : spots[index];
		}
	}
	if (!r_bounds.has_area() || int64_t(r_bounds.size.x) * r_bounds.size.y > INT32_MAX || r_weights.resize(r_bounds.size.x * r_bounds.size.y) != OK) {
		return false;
	}
	r_weights.fill(0.0f);
	float *weights = r_weights.ptrw();
	bool has_weight = false;

	for (int index = 0; index < center_count; ++index) {
		const Rect2i &spot = spots[index];
		const Vector2i end = spot.get_end();
		const real_t inverse_length_squared = sweep_inverse_length_squared[index];
		const Vector2 delta = sweep_deltas[index];
		for (int z = spot.position.y; z < end.y; ++z) {
			const int row = (z - r_bounds.position.y) * r_bounds.size.x - r_bounds.position.x;
			for (int x = spot.position.x; x < end.x; ++x) {
				const Vector2i cell(x, z);
				const real_t mask = !p_apply_region_mask ? real_t(1.0) :
						(segments == height_segments_per_cell ? _height_region_sample_weight(cell) : _height_region_position_weight(Vector2(cell) * step));
				if (mask <= weights[row + x] || !_has_component_at_sample(cell, segments)) {
					continue;
				}
				const Vector2 sample(cell);
				Vector2 center = centers[index];
				if (inverse_length_squared > 0.0) {
					const real_t along = (sample - center).dot(delta) * inverse_length_squared;
					center += delta * CLAMP(along, real_t(0.0), real_t(1.0));
				}
				const real_t value = _landscape_editor_stamp_weight(sample * stamp_scale, center * stamp_scale, radius * stamp_scale, falloff);
				if (value > 0.0) {
					weights[row + x] = MAX(weights[row + x], float(value * mask));
					has_weight = true;
				}
			}
		}
	}
	return has_weight;
}

void Terrain::apply_landscape_editor_sculpt(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_amount, real_t p_falloff, bool p_clay) {
	if (!height_stroke_active || !_has_height_data() || p_world_points.is_empty() ||
			!Math::is_finite(p_radius) || p_radius <= 0.0 || !Math::is_finite(p_amount) || p_amount == 0.0 || !Math::is_finite(p_falloff)) {
		return;
	}

	// Sample raw brush circles on the authored grid. A vertex under multiple
	// cursor positions gets the strongest contribution from this tick.
	const int width = _sample_width();
	const Vector2i sample_size(width, _sample_depth());
	const Vector2 limit(sample_size - Vector2i(1, 1));
	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t local_radius = _landscape_editor_local_radius(p_radius);
	const Transform3D world = is_inside_tree() ? get_global_transform() : get_transform();
	const Vector3 scale(world.basis.get_column(0).length(), world.basis.get_column(1).length(), world.basis.get_column(2).length());
	if (!world.is_finite() || world.basis.determinant() == 0.0 || !scale.is_finite() || scale.y <= 0.0 || scale.z <= 0.0 || !Math::is_finite(local_radius) || local_radius <= 0.0) {
		return;
	}
	const real_t amount_in_units = MAX(real_t(1.0), Math::abs(p_amount) / (scale.y * LANDSCAPE_HEIGHT_UNIT));
	const real_t signed_unit = p_amount < 0.0 ? -LANDSCAPE_HEIGHT_UNIT : LANDSCAPE_HEIGHT_UNIT;
	const bool layered = height_edit_layers.is_enabled();
	if (layered && !can_edit_active_height_edit_layer()) {
		return;
	}
	if (p_clay || layered || _landscape_editor_uses_single_stamp()) {
		Rect2i bounds;
		Vector<float> values;
		if (!_build_landscape_editor_brush(p_world_points, p_radius, p_falloff, bounds, values)) {
			return;
		}
		const Vector2i end = bounds.get_end();
		const float *samples = heights.ptr();
		const Rect2i source_bounds = (p_clay ? bounds.grow(1) : bounds).intersection(Rect2i(Vector2i(), sample_size));
		const PackedFloat32Array raw = layered ? _read_height_layer_tool_samples(source_bounds, true) : PackedFloat32Array();
		if (layered && raw.size() != source_bounds.get_area()) {
			return;
		}
		const auto sample_height = [&](int p_x, int p_z) -> float {
			return layered ? raw[(p_z - source_bounds.position.y) * source_bounds.size.x + p_x - source_bounds.position.x] : samples[p_z * width + p_x];
		};
		float *targets = values.ptrw();
		Vector3 clay_point;
		Vector3 clay_normal;
		const real_t step_x = step * scale.x;
		const real_t step_z = step * scale.z;
		bool packed_clay = p_clay;
		const Vector2i source_end = source_bounds.get_end();
		for (int z = source_bounds.position.y; packed_clay && z < source_end.y; ++z) {
			for (int x = source_bounds.position.x; x < source_end.x; ++x) {
				const float height = sample_height(x, z);
				const float units = height * 128.0f;
				if (height < LANDSCAPE_MIN_HEIGHT || height > LANDSCAPE_MAX_HEIGHT || units != Math::floor(units)) {
					// Extended and fractional heights use the original metre-space brush.
					packed_clay = false;
					break;
				}
			}
		}
		const double pitch_x_cm = double(step_x) * 100.0;
		const double pitch_z_cm = double(step_z) * 100.0;
		const double unit_height_cm = double(scale.y) * (100.0 / 128.0);
		double plane_normal_x = 0.0;
		double plane_normal_up = 0.0;
		double plane_intercept = 0.0;
		const auto packed_height = [&](int p_x, int p_z) {
			return int(sample_height(p_x, p_z) * 128.0f) + 32768;
		};
		if (packed_clay) {
			// Landscape's Clay uses float products and a float weight sum, but
			// accumulates the absolute packed positions and normals in doubles.
			double weighted_sample_x = 0.0;
			double weighted_packed_height = 0.0;
			float weight_sum = 0.0f;
			const double horizontal_face_area = pitch_x_cm * pitch_z_cm;
			for (int z = bounds.position.y; z < end.y; ++z) {
				const int row = (z - bounds.position.y) * bounds.size.x - bounds.position.x;
				for (int x = bounds.position.x; x < end.x; ++x) {
					const float weight = targets[row + x];
					if (weight <= 0.0f) {
						continue;
					}
					weighted_sample_x += float(x) * weight;
					weighted_packed_height += float(packed_height(x, z)) * weight;
					weight_sum += weight;

					double vertex_normal_x = 0.0;
					double vertex_normal_up = 0.0;
					// Both faces use the quad's upper row, so their normals have
					// no component along Z. A diagonal corner shares both faces.
					for (int dz = -1; dz <= 0; ++dz) {
						for (int dx = -1; dx <= 0; ++dx) {
							const Vector2i corner(x + dx, z + dz);
							if (corner.x < 0 || corner.y < 0 || corner.x >= sample_size.x - 1 || corner.y >= sample_size.y - 1) {
								continue;
							}
							const double slope = (packed_height(corner.x, corner.y) - packed_height(corner.x + 1, corner.y)) * unit_height_cm;
							const double vertical_face_area = slope * pitch_z_cm;
							const double length = Math::sqrt(vertical_face_area * vertical_face_area + horizontal_face_area * horizontal_face_area);
							const double face_count = dx == dz ? 2.0 : 1.0;
							const double face_normal_scale = face_count / length;
							vertex_normal_x += vertical_face_area * face_normal_scale;
							vertex_normal_up += horizontal_face_area * face_normal_scale;
						}
					}
					const double vertex_normal_length = Math::sqrt(vertex_normal_x * vertex_normal_x + vertex_normal_up * vertex_normal_up);
					if (vertex_normal_length > 0.0) {
						const double vertex_weight = weight / vertex_normal_length;
						plane_normal_x += vertex_normal_x * vertex_weight;
						plane_normal_up += vertex_normal_up * vertex_weight;
					}
				}
			}
			const double normal_length = Math::sqrt(plane_normal_x * plane_normal_x + plane_normal_up * plane_normal_up);
			if (weight_sum <= 0.0f || normal_length <= 0.0) {
				return;
			}
			plane_normal_x /= normal_length;
			plane_normal_up /= normal_length;
			if (plane_normal_up <= CMP_EPSILON) {
				return;
			}
			const double push_cm = double(p_amount) * 100.0;
			const double centre_x = weighted_sample_x / weight_sum * pitch_x_cm + plane_normal_x * push_cm;
			const double centre_up = (weighted_packed_height / weight_sum - 32768.0) * unit_height_cm + plane_normal_up * push_cm;
			plane_intercept = centre_x * plane_normal_x + centre_up * plane_normal_up;
		} else if (p_clay) {
			real_t total_weight = 0.0;
			for (int z = bounds.position.y; z < end.y; ++z) {
				const int row = (z - bounds.position.y) * bounds.size.x - bounds.position.x;
				for (int x = bounds.position.x; x < end.x; ++x) {
					const real_t weight = targets[row + x];
					if (weight <= 0.0) {
						continue;
					}
					clay_point += Vector3(x * step_x, sample_height(x, z) * scale.y, z * step_z) * weight;
					total_weight += weight;

					// Clay's face-normal stencil uses the upper height row for both
					// horizontal edges of each quad. The diagonal corners get both faces.
					Vector3 normal;
					for (int dz = -1; dz <= 0; ++dz) {
						for (int dx = -1; dx <= 0; ++dx) {
							const Vector2i corner(x + dx, z + dz);
							if (corner.x < 0 || corner.y < 0 || corner.x >= sample_size.x - 1 || corner.y >= sample_size.y - 1) {
								continue;
							}
							const real_t slope = (sample_height(corner.x, corner.y) - sample_height(corner.x + 1, corner.y)) * scale.y;
							normal += Vector3(slope, step_x, 0.0).normalized() * (dx == dz ? 2.0 : 1.0);
						}
					}
					clay_normal += normal.normalized() * weight;
				}
			}
			clay_normal.normalize();
			if (total_weight <= 0.0 || clay_normal.y <= CMP_EPSILON) {
				return;
			}
			clay_point = clay_point / total_weight + clay_normal * p_amount;
		}
		for (int z = bounds.position.y; z < end.y; ++z) {
			const int row = (z - bounds.position.y) * bounds.size.x - bounds.position.x;
			for (int x = bounds.position.x; x < end.x; ++x) {
				const real_t previous = sample_height(x, z);
				const real_t weight = targets[row + x];
				if (!p_clay) {
					targets[row + x] = landscape_sculpt_height(previous, Math::round(amount_in_units * weight) * signed_unit);
					continue;
				}
				if (packed_clay) {
					const int previous_packed = packed_height(x, z);
					const double world_height = (plane_intercept - plane_normal_x * (x * pitch_x_cm)) / plane_normal_up;
					const float plane_packed = float(world_height / unit_height_cm + 32768.0);
					// The blend rounds after converting the absolute height to a
					// float. Blending the signed delta changes packed half-steps.
					const float blended = Math::lerp(float(previous_packed), plane_packed, float(weight));
					const int next = int(CLAMP(Math::floor(blended + 0.5f), 0.0f, 65535.0f));
					const int monotone = p_amount < 0.0 ? MIN(next, previous_packed) : MAX(next, previous_packed);
					targets[row + x] = (monotone - 32768) * LANDSCAPE_HEIGHT_UNIT;
					continue;
				}
				const real_t plane_height = (clay_point.y - (clay_normal.x * (x * step_x - clay_point.x) + clay_normal.z * (z * step_z - clay_point.z)) / clay_normal.y) / scale.y;
				const real_t delta = Math::floor((plane_height - previous) * weight / LANDSCAPE_HEIGHT_UNIT + 0.5) * LANDSCAPE_HEIGHT_UNIT;
				targets[row + x] = landscape_sculpt_height(previous, p_amount < 0.0 ? MIN(delta, real_t(0.0)) : MAX(delta, real_t(0.0)));
			}
		}
		if (layered) {
			_apply_height_layer_tool_samples(bounds, values, true, true);
		} else {
			_apply_advanced_sculpt_samples(bounds, values);
		}
		return;
	}

	const real_t radius = local_radius / step;
	const real_t radius_squared = radius * radius;
	const real_t falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));
	const real_t flat_radius = (real_t(1.0) - falloff) * radius;
	const real_t flat_radius_squared = flat_radius * flat_radius;

	// Large jumps can leave an empty gap between circles. Tracking only blocks
	// that overlap a circle avoids allocating a height mask for that gap.
	Vector2 centers[MAX_LANDSCAPE_CURSOR_POSITIONS];
	HashMap<Vector2i, uint16_t> affected_blocks;
	const int input_count = p_world_points.size();
	const int center_count = MIN(input_count, MAX_LANDSCAPE_CURSOR_POSITIONS);
	for (int index = 0; index < center_count; ++index) {
		const int input_index = landscape_cursor_index(index, input_count);
		const Vector3 local = to_local(p_world_points[input_index]);
		const Vector2 center(local.x / step, local.z / step);
		centers[index] = center;
		const Rect2i bounds = landscape_brush_disk_bounds(center, radius, limit);
		if (!bounds.has_area()) {
			continue;
		}
		const Vector2i first = bounds.position / HEIGHT_UNDO_BLOCK;
		const Vector2i last = (bounds.get_end() - Vector2i(1, 1)) / HEIGHT_UNDO_BLOCK;
		const uint16_t flag = uint16_t(1) << index;
		for (int z = first.y; z <= last.y; ++z) {
			for (int x = first.x; x <= last.x; ++x) {
				affected_blocks[Vector2i(x, z)] |= flag;
			}
		}
	}
	if (affected_blocks.is_empty()) {
		return;
	}

	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
	float *samples = heights.ptrw();
	for (const KeyValue<Vector2i, uint16_t> &entry : affected_blocks) {
		const Vector2i first = entry.key * HEIGHT_UNDO_BLOCK;
		const Vector2i end = (first + Vector2i(HEIGHT_UNDO_BLOCK, HEIGHT_UNDO_BLOCK)).min(sample_size);
		bool block_changed = false;
		for (int z = first.y; z < end.y; ++z) {
			for (int x = first.x; x < end.x; ++x) {
				const Vector2i sample(x, z);
				const real_t mask = _height_region_sample_weight(sample);
				if (mask <= 0.0 || !_has_component_at_sample(sample)) {
					continue;
				}
				real_t nearest_squared = Math::INF;
				for (int index = 0; index < center_count; ++index) {
					if ((entry.value & (uint16_t(1) << index)) != 0) {
						nearest_squared = MIN(nearest_squared, centers[index].distance_squared_to(Vector2(sample)));
						if (nearest_squared <= flat_radius_squared) {
							break;
						}
					}
				}
				if (nearest_squared > radius_squared) {
					continue;
				}
				const real_t weight = landscape_circle_weight(Math::sqrt(nearest_squared), radius, falloff, landscape_editor_brush.falloff_curve) * mask;
				float &height = samples[z * width + x];
				const float target = landscape_sculpt_height(height, Math::round(amount_in_units * weight) * signed_unit);
				if (!Math::is_finite(target) || target == height) {
					continue;
				}
				if (!block_changed) {
					_capture_height_patch(Rect2i(first, end - first));
					block_changed = true;
					changed = true;
				}
				height = target;
				_mark_height_sample_cells(sample, changed_cells);
			}
		}
	}
	if (changed) {
		_update_changed_height_cells(changed_cells);
	}
}
#endif

void Terrain::smooth_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff) {
	if (!_has_height_data() || !p_global_hit.is_finite() || !Math::is_finite(p_radius) || p_radius <= 0.0 ||
			!Math::is_finite(p_strength) || p_strength <= 0.0 || !Math::is_finite(p_falloff)) {
		return;
	}

	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const Vector3 local_hit = to_local(p_global_hit);
	const Vector2 center(local_hit.x / step, local_hit.z / step);
	const real_t sample_radius = p_radius / step;
	if (!center.is_finite() || sample_radius <= 0.0) {
		return;
	}

	bool single_sample = false;
	const Rect2i bounds = _get_brush_samples(center, sample_radius, single_sample);
	const Vector2i end = bounds.get_end();
	const int width = _sample_width();
	const int depth = _sample_depth();
	const int neighborhood = MAX(1, int(MIN(sample_radius * real_t(0.12), real_t(MIN(width, depth) / 8))));
	const real_t strength = MIN(p_strength, real_t(1.0));
	const real_t falloff = CLAMP(p_falloff, real_t(0.0), real_t(1.0));

	// Compute every average from the pre-dab surface. Buffer only the affected rectangle.
	Vector<float> smoothed;
	ERR_FAIL_COND(smoothed.resize(bounds.size.x * bounds.size.y) != OK);
	float *result = smoothed.ptrw();
	const float *samples = heights.ptr();
	Vector2i first(width, depth);
	Vector2i last(-1, -1);
	for (int z = bounds.position.y; z < end.y; ++z) {
		const int up = MAX(0, z - neighborhood) * width;
		const int middle = z * width;
		const int down = MIN(depth - 1, z + neighborhood) * width;
		for (int x = bounds.position.x; x < end.x; ++x) {
			const int target = (z - bounds.position.y) * bounds.size.x + x - bounds.position.x;
			const float original = samples[middle + x];
			const Vector2i sample(x, z);
			const Vector2 offset = single_sample ? Vector2() : Vector2(sample) - center;
			const real_t weight = _sculpt_brush_sample_weight(offset, sample, sample_radius, falloff);
			result[target] = original;
			if (weight <= 0 || !_is_height_sculpt_sample_allowed(Vector2i(x, z))) {
				continue;
			}

			const int left = MAX(0, x - neighborhood);
			const int right = MIN(width - 1, x + neighborhood);
			const real_t corners = (real_t(samples[up + left]) + samples[up + right] + samples[down + left] + samples[down + right]) * real_t(0.0625);
			const real_t sides = (real_t(samples[up + x]) + samples[middle + left] + samples[middle + right] + samples[down + x]) * real_t(0.125);
			const real_t average = corners + sides + real_t(original) * real_t(0.25);
			const float height = Math::lerp(real_t(original), average, strength * weight);
			if (Math::is_finite(height) && height != original) {
				result[target] = height;
				first = first.min(Vector2i(x, z));
				last = last.max(Vector2i(x, z));
			}
		}
	}
	if (last.x < 0) {
		return;
	}

	_capture_height_patch(Rect2i(first, last - first + Vector2i(1, 1)));
	float *destination = heights.ptrw();
	for (int z = first.y; z <= last.y; ++z) {
		const int source_row = (z - bounds.position.y) * bounds.size.x - bounds.position.x;
		for (int x = first.x; x <= last.x; ++x) {
			destination[z * width + x] = result[source_row + x];
		}
	}
	_update_changed_samples(first, last);
}

Vector2i Terrain::_partition_sample_offset(int p_pitch) const {
	const Node *world = get_parent();
	if (!world || !world->has_meta(SNAME("cell_offset")) || !get_owner() || !get_owner()->has_meta(SNAME("worldspace_name"))) {
		return Vector2i();
	}
	return Vector2i(world->get_meta(SNAME("cell_offset"))) * p_pitch;
}

void Terrain::apply_mountain_ridge(const Vector<Vector3> &p_global_points, real_t p_width, real_t p_rise) {
	if (!_has_height_data() || p_global_points.is_empty() || !Math::is_finite(p_width) || p_width <= 0.0 ||
			!Math::is_finite(p_rise) || p_rise <= 0.0) {
		return;
	}

	const real_t step = real_t(cell_size) / height_segments_per_cell;
	const real_t radius = p_width * real_t(0.5) / step;
	if (radius <= 0.0 || !Math::is_finite(radius)) {
		return;
	}

	const real_t noise_scale = real_t(1.0) / MAX(radius, real_t(4.0));
	const Vector2 noise_origin = _partition_sample_offset(height_segments_per_cell);
	const real_t spacing = MAX(real_t(0.5), radius * real_t(0.04));
	const real_t spacing_squared = spacing * spacing;
	Vector<RidgePoint> points;
	Vector2 path_min;
	Vector2 path_max;
	for (const Vector3 &world_point : p_global_points) {
		const Vector3 local = to_local(world_point);
		const Vector2 position(local.x / step, local.z / step);
		if (!position.is_finite()) {
			return;
		}
		if (points.is_empty()) {
			points.push_back({ position, 0.0, 1.0 });
			path_min = position;
			path_max = position;
			continue;
		}

		const RidgePoint &previous = points[points.size() - 1];
		const real_t distance_squared = position.distance_squared_to(previous.position);
		if (distance_squared <= spacing_squared) {
			continue;
		}
		const real_t distance = previous.distance + Math::sqrt(distance_squared);
		const real_t crest = real_t(0.91) + real_t(0.09) * ridge_noise((position + noise_origin) * (noise_scale * 1.7));
		points.push_back({ position, distance, crest });
		path_min = path_min.min(position);
		path_max = path_max.max(position);
	}

	const int width = _sample_width();
	const int depth = _sample_depth();
	const Vector2 limit(width - 1, depth - 1);
	const Vector2 peak = points[0].position;
	const Vector2 nearest = peak.round();
	if (!height_stroke_editor_brush && points.size() == 1 && peak == peak.clamp(Vector2(), limit) && peak.distance_to(nearest) >= radius) {
		const Vector2i sample(nearest);
		const int index = sample.y * width + sample.x;
		const float new_height = real_t(heights[index]) + p_rise;
		if (_is_height_sculpt_sample_allowed(sample) && Math::is_finite(new_height) && new_height != heights[index]) {
			_capture_height_patch(Rect2i(sample, Vector2i(1, 1)));
			heights.write[index] = new_height;
			_update_changed_samples(sample, sample);
		}
		return;
	}

	const Vector2 padding(radius, radius);
	const Vector2i bounds_start((path_min - padding).floor().clamp(Vector2(), limit));
	const Vector2i bounds_end((path_max + padding).ceil().clamp(Vector2(), limit));
	const int row_width = bounds_end.x - bounds_start.x + 1;
	const int rows = bounds_end.y - bounds_start.y + 1;
	Vector<float> profile;
	ERR_FAIL_COND(profile.resize(row_width * rows) != OK);
	profile.fill(0.0);
	float *profile_data = profile.ptrw();

	const real_t length = points[points.size() - 1].distance;
	const real_t tip_length = MIN(radius, length / real_t(3.0));
	const bool elongated = length > radius;
	const real_t radius_squared = radius * radius;
	const int segments = MAX(1, points.size() - 1);
	for (int index = 0; index < segments; ++index) {
		const RidgePoint &from = points[index];
		const RidgePoint &to = points[MIN(index + 1, points.size() - 1)];
		const Vector2 delta = to.position - from.position;
		const real_t squared_length = delta.length_squared();
		const real_t inverse_squared_length = squared_length > 0.0 ? real_t(1.0) / squared_length : real_t(0.0);
		const Vector2i start((from.position.min(to.position) - padding).floor().clamp(Vector2(), limit));
		const Vector2i end((from.position.max(to.position) + padding).ceil().clamp(Vector2(), limit));
		for (int z = start.y; z <= end.y; ++z) {
			const int row = (z - bounds_start.y) * row_width - bounds_start.x;
			for (int x = start.x; x <= end.x; ++x) {
				const Vector2 offset = Vector2(x, z) - from.position;
				const real_t along = CLAMP(offset.dot(delta) * inverse_squared_length, real_t(0.0), real_t(1.0));
				const real_t across_squared = (offset - delta * along).length_squared();
				if (across_squared >= radius_squared) {
					continue;
				}

				const real_t distance = Math::lerp(from.distance, to.distance, along);
				const real_t tip = elongated ? Math::smoothstep(real_t(0.0), tip_length, MIN(distance, length - distance)) : real_t(1.0);
				const real_t local_radius = radius * (real_t(0.72) + real_t(0.28) * tip);
				const real_t remaining = real_t(1.0) - Math::sqrt(across_squared) / local_radius;
				if (remaining <= 0.0) {
					continue;
				}

				// Square the falloff for a sharp crest and a gentle toe at the footprint edge.
				const real_t shape = remaining * remaining * (real_t(1.65) - real_t(0.65) * remaining);
				const real_t crest = Math::lerp(from.crest, to.crest, along) * (real_t(0.55) + real_t(0.45) * tip);
				profile_data[row + x] = MAX(profile_data[row + x], float(shape * crest));
			}
		}
	}

	_capture_height_patch(Rect2i(bounds_start, bounds_end - bounds_start + Vector2i(1, 1)));
	float *samples = heights.ptrw();
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	bool changed = false;
	for (int z = bounds_start.y; z <= bounds_end.y; ++z) {
		const int row = (z - bounds_start.y) * row_width - bounds_start.x;
		for (int x = bounds_start.x; x <= bounds_end.x; ++x) {
			const real_t shape = profile_data[row + x];
			if (shape <= 0.0 || !_is_height_sculpt_sample_allowed(Vector2i(x, z))) {
				continue;
			}

			const Vector2 at = (Vector2(x, z) + noise_origin) * noise_scale;
			const real_t slope = (real_t(1.0) - shape) * Math::smoothstep(real_t(0.0), real_t(0.3), shape);
			const real_t gullies = real_t(1.0) - Math::smoothstep(real_t(0.0), real_t(0.32), Math::abs(ridge_noise(at * 5.5 + Vector2(11, 19))));
			const real_t ledges = ridge_noise(at * 2.1 + Vector2(31, 13));
			const real_t detail = real_t(1.0) + slope * (real_t(0.20) * ledges - real_t(0.34) * gullies);
			const int index = z * width + x;
			const float height = real_t(samples[index]) + p_rise * shape * detail;
			if (Math::is_finite(height) && height != samples[index]) {
				samples[index] = height;
				_mark_height_sample_cells(Vector2i(x, z), changed_cells);
				changed = true;
			}
		}
	}
	if (changed) {
		_update_changed_height_cells(changed_cells);
	}
}
