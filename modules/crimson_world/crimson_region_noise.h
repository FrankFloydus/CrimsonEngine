/**************************************************************************/
/*  crimson_region_noise.h                                              */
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

#include "core/math/math_funcs.h"
#include "core/templates/hashfuncs.h"

namespace CrimsonRegionNoise {
// The same integer lattice is sampled on both sides of a partition. No RNG
// state depends on traversal order, polygon clipping or output dimensions.
inline float lattice(uint32_t p_x, uint32_t p_z, uint32_t p_seed) {
	return float(hash_fmix32(p_x * 0x9e3779b9U + p_z * 0x85ebca6bU + p_seed) >> 8) * (1.0f / 16777216.0f);
}

inline float noise(double p_x, double p_z, uint32_t p_seed) {
	const double ix = Math::floor(p_x);
	const double iz = Math::floor(p_z);
	const uint32_t x = uint32_t(int64_t(ix));
	const uint32_t z = uint32_t(int64_t(iz));
	const float u = Math::smoothstep(0.0f, 1.0f, float(p_x - ix));
	const float v = Math::smoothstep(0.0f, 1.0f, float(p_z - iz));
	return Math::lerp(Math::lerp(lattice(x, z, p_seed), lattice(x + 1, z, p_seed), u),
			Math::lerp(lattice(x, z + 1, p_seed), lattice(x + 1, z + 1, p_seed), u), v);
}

} // namespace CrimsonRegionNoise
