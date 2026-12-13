/**************************************************************************/
/*  directional_shadow_basis.h                                            */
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

#include "core/math/basis.h"
#include "core/math/projection.h"
#include "core/math/quaternion.h"
#include "core/templates/rid.h"

struct DirectionalShadowCameraState {
	RID camera;
	Vector3 position;
	Projection projection;

	bool update(RID p_camera, const Vector3 &p_position, const Projection &p_projection, bool p_refresh_on_small_motion = true) {
		// A moving camera still refits the cascades every frame. Its motion need not resample the light direction.
		const real_t translation_threshold = p_refresh_on_small_motion ? 0.00015 : 8.0;
		const bool changed = camera != p_camera || position.distance_squared_to(p_position) > translation_threshold * translation_threshold || projection != p_projection;
		camera = p_camera;
		position = p_position;
		projection = p_projection;
		return changed;
	}
};

struct DirectionalShadowBasisSample {
	RID light;
	Basis basis;
	uint64_t last_update_usec = 0;
	uint64_t light_version = 0;

	const Basis &update(RID p_light, uint64_t p_light_version, const Basis &p_basis, uint64_t p_now_usec, uint64_t p_interval_usec, bool p_refresh) {
		// Treat jumps of more than a degree as edits or cuts, not continuous animation.
		constexpr real_t min_basis_alignment = 0.999847695;
		if (p_refresh || light != p_light || light_version != p_light_version ||
				p_now_usec - last_update_usec >= p_interval_usec ||
				basis.get_column(0).dot(p_basis.get_column(0)) < min_basis_alignment ||
				basis.get_column(2).dot(p_basis.get_column(2)) < min_basis_alignment) {
			light = p_light;
			basis = p_basis;
			last_update_usec = p_now_usec;
			light_version = p_light_version;
		}
		return basis;
	}
};

struct DirectionalShadowGridAnchor {
	RID camera;
	Vector3 camera_position;
	real_t height = 0.0;
	bool sampled = false;

	bool update_view(RID p_camera, const Vector3 &p_camera_position) {
		// A camera switch or a teleport establishes a new local reference plane.
		constexpr real_t cut_distance = 8.0;
		const bool cut = camera != p_camera || camera_position.distance_squared_to(p_camera_position) > cut_distance * cut_distance;
		if (cut) {
			sampled = false;
		}
		camera = p_camera;
		camera_position = p_camera_position;
		return cut;
	}

	real_t get_height(real_t p_frustum_center_height) {
		if (!sampled) {
			height = p_frustum_center_height;
			sampled = true;
		}
		return height;
	}
};

struct DirectionalShadowGridRoll {
	RID light;
	real_t angle = 0.0;

	real_t unwrap(RID p_light, real_t p_angle) {
		if (light == p_light) {
			// Follow the same rotation across the signed-angle wrap while its blend weight is fractional.
			constexpr real_t pi = real_t(Math::PI);
			angle += Math::wrapf(p_angle - angle, -pi, pi);
		} else {
			light = p_light;
			angle = p_angle;
		}
		return angle;
	}

	void reset() { light = RID(); }
};

struct DirectionalShadowGrid {
	Vector3 x_axis;
	Vector3 y_axis;
	real_t stretch = 1.0;
	real_t weight = 0.0;

	void set_light_direction(const Vector3 &p_light_direction, const Vector3 &p_light_x_axis, RID p_light, DirectionalShadowGridRoll &r_roll) {
		constexpr real_t transition_start = 0.4;
		constexpr real_t transition_end = 0.65;
		weight = Math::smoothstep(transition_start, transition_end, p_light_direction.y);
		if (weight == 0.0) {
			x_axis = p_light_x_axis;
			y_axis = p_light_direction.cross(p_light_x_axis);
			stretch = 1.0;
			r_roll.reset();
			return;
		}
		const Vector3 up(0, 1, 0);
		const Vector3 plane_normal = p_light_direction.lerp(up, weight).normalized();
		const Quaternion from_horizontal(up, plane_normal);
		const Vector3 world_aligned_x = from_horizontal.xform(Vector3(1, 0, 0)).slide(plane_normal).normalized();
		Vector3 plane_x = world_aligned_x;
		if (weight < 1.0) {
			const Quaternion from_light(p_light_direction, plane_normal);
			const Vector3 light_aligned_x = from_light.xform(p_light_x_axis).slide(plane_normal).normalized();
			const real_t roll = r_roll.unwrap(p_light, light_aligned_x.signed_angle_to(world_aligned_x, plane_normal));
			plane_x = light_aligned_x.rotated(plane_normal, roll * weight);
		} else {
			r_roll.reset();
		}
		const Vector3 plane_y = plane_normal.cross(plane_x).normalized();
		const real_t cosine = plane_normal.dot(p_light_direction);
		// Oblique projection along the light direction keeps the reference plane fixed at full daylight.
		x_axis = plane_x - plane_normal * (plane_x.dot(p_light_direction) / cosine);
		y_axis = plane_y - plane_normal * (plane_y.dot(p_light_direction) / cosine);
		// Fit the maximum projected length of a sphere and hold a constant texel size above the transition.
		stretch = MAX(real_t(1.0) / cosine, Math::lerp(real_t(1.0), real_t(1.0) / transition_end, weight));
	}
};
