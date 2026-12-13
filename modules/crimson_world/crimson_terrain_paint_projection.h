/**************************************************************************/
/*  crimson_terrain_paint_projection.h                                    */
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

#include "core/math/vector3.h"
#include "core/math/vector4.h"
#include "core/string/string_name.h"

// Slots are RGB overlays followed by the automatic base. Resolve names once
// per cell so the mask loop only reads the source bytes and these bit sets.
class CrimsonTerrainPaintProjection {
	uint8_t members[3] = {};
	uint8_t legacy = 0;

	static _FORCE_INLINE_ int quantize(real_t p_weight) {
		return int(CLAMP(Math::round(p_weight * 255), real_t(0), real_t(255)));
	}

public:
	void set_groups(const StringName (&p_groups)[4]) {
		legacy = 0;
		for (int slot = 0; slot < 3; ++slot) {
			members[slot] = 0;
			if (p_groups[slot].is_empty()) {
				continue;
			}
			if (p_groups[slot] == SNAME("legacy")) {
				legacy |= 1 << slot;
			}
			for (int other = 0; other < 4; ++other) {
				if (p_groups[slot] == p_groups[other]) {
					members[slot] |= 1 << other;
				}
			}
		}
	}

	_FORCE_INLINE_ void write(uint8_t *r_pixel, int p_red, int p_green, int p_blue, int p_base) const {
		if (!(members[0] | members[1] | members[2]) && p_red + p_green + p_blue <= 255) {
			r_pixel[0] = p_red;
			r_pixel[1] = p_green;
			r_pixel[2] = p_blue;
			return;
		}

		// Preserve the scalar projection's operation order and cumulative
		// rounding. With no legacy data, the fallback base is already one.
		const Vector4 source(real_t(p_red) / 255, real_t(p_green) / 255, real_t(p_blue) / 255, real_t(p_base) / 255);
		Vector3 overlays(source.x, source.y, source.z);
		for (int slot = 0; slot < 3; ++slot) {
			if (!members[slot] || !source[slot]) {
				continue;
			}
			real_t sum = 0;
			for (int other = 0; other < 4; ++other) {
				if (members[slot] & (1 << other)) {
					sum += source[other];
				}
			}
			overlays[slot] /= (legacy & (1 << slot)) ? sum : MAX(real_t(1.0), sum);
		}
		overlays /= MAX(real_t(1.0), overlays.x + overlays.y + overlays.z);
		const int first = quantize(overlays.x);
		const int second = quantize(overlays.x + overlays.y);
		const int third = quantize(overlays.x + overlays.y + overlays.z);
		r_pixel[0] = first;
		r_pixel[1] = second - first;
		r_pixel[2] = third - second;
	}
};
