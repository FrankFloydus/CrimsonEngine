/**************************************************************************/
/*  crimson_terrain_region_mask.h                                         */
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

#pragma once

#include "crimson_terrain_auto_material.h"

#include "core/math/rect2.h"
#include "core/math/vector4.h"
#include "scene/resources/image_texture.h"

struct CrimsonRegionMask {
	Vector<Ref<TerrainAutoMaterial>> profiles;
	Ref<Texture2DArray> weights;
	// Transform partition-local XZ metres to texel centres (scale.xy, offset.zw).
	Vector4 uv;
};

CrimsonRegionMask build_crimson_region_mask(const Array &p_regions, const Rect2 &p_bounds);

// Keep CPU rasterization independent of GPU upload. In particular the dummy
// renderer cannot read back individual layers of a Texture2DArray.
Vector<Ref<Image>> rasterize_crimson_region_weights(const Array &p_regions, const Rect2 &p_bounds, Vector<Ref<TerrainAutoMaterial>> &r_profiles, Vector4 &r_uv);
