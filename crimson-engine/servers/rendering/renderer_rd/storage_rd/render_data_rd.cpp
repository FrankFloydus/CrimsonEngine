/**************************************************************************/
/*  render_data_rd.cpp                                                    */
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
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY    */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,    */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE       */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "render_data_rd.h"

#include "core/variant/typed_array.h"
#include "servers/rendering/rendering_device.h"

Dictionary RenderDataRD::get_directional_shadow_data(const Vector3 &p_view_direction) const {
	if (directional_shadow_data.is_empty() || !p_view_direction.is_finite() || p_view_direction.is_zero_approx()) {
		return Dictionary();
	}
	RD *rd = RD::get_singleton();
	if (!rd || !directional_shadow_texture.is_valid() || !rd->texture_is_valid(directional_shadow_texture)) {
		return Dictionary();
	}

	const Vector3 direction = p_view_direction.normalized();
	const DirectionalShadowData *selected = nullptr;
	real_t best_alignment = 0.0;
	for (const DirectionalShadowData &light : directional_shadow_data) {
		const real_t alignment = light.view_direction.dot(direction);
		if (alignment > best_alignment) {
			best_alignment = alignment;
			selected = &light;
		}
	}
	if (!selected) {
		return Dictionary();
	}

	TypedArray<Projection> matrices;
	TypedArray<Rect2> atlas_rects;
	for (int i = 0; i < selected->cascade_count; i++) {
		matrices.push_back(selected->matrices[i]);
		atlas_rects.push_back(selected->atlas_rects[i]);
	}

	Dictionary data;
	data["texture"] = directional_shadow_texture;
	data["matrices"] = matrices;
	data["atlas_rects"] = atlas_rects;
	data["splits"] = selected->splits;
	data["z_range"] = selected->z_range;
	data["fade"] = selected->fade;
	data["opacity"] = selected->opacity;
	return data;
}
