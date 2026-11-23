/**************************************************************************/
/*  crimson_sun_visibility.h                                              */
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

#pragma once

#include "core/math/vector3.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/compositor.h"

class CrimsonSunVisibility {
	RID compatibility_target;
	Ref<World3D> world;
	Ref<Compositor> authored_compositor;
	Ref<Compositor> active_compositor;
	Ref<CompositorEffect> effect;
	Ref<RefCounted> render_state;

public:
	static bool is_supported();
	static bool get_compatibility_request(RID p_target, Vector3 &r_direction, real_t &r_half_angle, uint64_t &r_generation);
	static void submit_compatibility_result(RID p_target, uint64_t p_generation, uint32_t p_visible, uint32_t p_total);

	// World-space direction and angular half-width of the square visibility probe.
	void update(const Ref<World3D> &p_world, RID p_viewport_render_target, const Vector3 &p_direction, real_t p_angular_radius, bool p_active);
	void stop();
	bool can_sample(const Ref<Compositor> &p_camera_override) const;
	// A negative result means the current request has no completed sample.
	float get_visible_fraction() const;

	~CrimsonSunVisibility();
};
