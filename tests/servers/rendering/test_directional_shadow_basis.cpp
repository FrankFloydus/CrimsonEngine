/**************************************************************************/
/*  test_directional_shadow_basis.cpp                                     */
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

#include "servers/rendering/directional_shadow_basis.h"
#include "tests/test_macros.h"

TEST_FORCE_LINK(test_directional_shadow_basis)

namespace TestDirectionalShadowBasis {

constexpr uint64_t update_interval_usec = 100000;

TEST_CASE("[Rendering] Directional shadow basis samples at its wall-time interval") {
	const RID light = RID::from_uint64(1);
	const Basis dawn;
	const Basis later(Vector3(1, 0, 0), Math::deg_to_rad(real_t(0.1)));
	DirectionalShadowBasisSample sample;

	CHECK(sample.update(light, 1, dawn, 1000000, update_interval_usec, false) == dawn);
	CHECK(sample.update(light, 1, later, 1099999, update_interval_usec, false) == dawn);
	CHECK(sample.update(light, 1, later, 1100000, update_interval_usec, false) == later);
	CHECK(sample.update(light, 1, dawn, 1100001, 0, false) == dawn);
}

TEST_CASE("[Rendering] Directional shadow basis refreshes on camera translation, projection and cut") {
	const RID light = RID::from_uint64(1);
	const RID camera = RID::from_uint64(2);
	const RID other_camera = RID::from_uint64(3);
	const Projection projection = Projection::create_perspective(60, 1.5, 0.05, 100);
	const Projection wider_projection = Projection::create_perspective(65, 1.5, 0.05, 100);
	const Basis original_basis;
	const Basis later_basis(Vector3(1, 0, 0), Math::deg_to_rad(real_t(0.1)));
	const Vector3 moved_position(0, 0, 0.003);

	DirectionalShadowCameraState view;
	DirectionalShadowBasisSample sample;

	CHECK(view.update(camera, Vector3(), projection));
	CHECK_FALSE(view.update(camera, Vector3(), projection));
	CHECK_FALSE(view.update(camera, Vector3(0, 0, 0.000001), projection));
	CHECK(sample.update(light, 1, original_basis, 1000000, update_interval_usec, true) == original_basis);
	CHECK(sample.update(light, 1, later_basis, 1001000, update_interval_usec, view.update(camera, moved_position, projection)) == later_basis);
	CHECK(sample.update(light, 1, original_basis, 1002000, update_interval_usec, view.update(camera, moved_position, wider_projection)) == original_basis);
	CHECK(sample.update(light, 1, later_basis, 1003000, update_interval_usec, view.update(other_camera, moved_position, wider_projection)) == later_basis);
}

TEST_CASE("[Rendering] Directional shadow basis can keep its cadence while refitting a moving view") {
	const RID light = RID::from_uint64(1);
	const RID camera = RID::from_uint64(2);
	const Projection projection = Projection::create_perspective(60, 1.5, 0.05, 100);
	const Basis original_basis;
	const Basis animated_basis(Vector3(1, 0, 0), Math::deg_to_rad(real_t(0.01)));
	DirectionalShadowCameraState view;
	DirectionalShadowBasisSample sample;

	CHECK(view.update(camera, Vector3(), projection, false));
	CHECK(sample.update(light, 1, original_basis, 1000000, update_interval_usec, true) == original_basis);
	CHECK_FALSE(view.update(camera, Vector3(0, 0, 0.003), projection, false));
	CHECK(sample.update(light, 1, animated_basis, 1016667, update_interval_usec, false) == original_basis);
	CHECK(sample.update(light, 1, animated_basis, 1100000, update_interval_usec, false) == animated_basis);
	CHECK(view.update(camera, Vector3(0, 0, 9.0), projection, false));
}

TEST_CASE("[Rendering] Directional shadow basis isolates views and refreshes after light edits") {
	const RID light = RID::from_uint64(1);
	const Basis original_basis;
	const Basis later_basis(Vector3(1, 0, 0), Math::deg_to_rad(real_t(0.1)));
	const Basis edited_basis(Vector3(1, 0, 0), Math::deg_to_rad(real_t(2.0)));
	const Basis revised_basis(Vector3(1, 0, 0), Math::deg_to_rad(real_t(2.1)));
	const Basis rolled_basis = revised_basis * Basis(Vector3(0, 0, 1), Math::deg_to_rad(real_t(2.0)));
	DirectionalShadowBasisSample first_view;
	DirectionalShadowBasisSample second_view;

	CHECK(first_view.update(light, 1, original_basis, 1000000, update_interval_usec, false) == original_basis);
	CHECK(second_view.update(light, 1, later_basis, 1001000, update_interval_usec, false) == later_basis);
	CHECK(first_view.update(light, 1, later_basis, 1002000, update_interval_usec, false) == original_basis);
	CHECK(first_view.update(light, 1, edited_basis, 1003000, update_interval_usec, false) == edited_basis);
	CHECK(first_view.update(light, 2, revised_basis, 1004000, update_interval_usec, false) == revised_basis);
	CHECK(first_view.update(light, 2, rolled_basis, 1005000, update_interval_usec, false) == rolled_basis);
	CHECK(second_view.update(RID::from_uint64(4), 1, original_basis, 1006000, update_interval_usec, false) == original_basis);
}

TEST_CASE("[Rendering] Stabilized directional shadow grid preserves light rays and bounds the projection") {
	const real_t elevations[] = { -1.0, -0.5, 0.0, 0.4, 0.5, 0.62, 0.65, 0.84, 1.0 };
	const RID light_id = RID::from_uint64(1);
	const Vector3 point(4, -2, 6);
	for (real_t elevation : elevations) {
		const real_t horizontal = Math::sqrt(real_t(1.0) - elevation * elevation);
		for (int sample = 0; sample < 8; sample++) {
			const real_t azimuth = sample * Math::TAU / 8.0;
			const Vector3 light(Math::cos(azimuth) * horizontal, elevation, Math::sin(azimuth) * horizontal);
			DirectionalShadowGrid grid;
			DirectionalShadowGridRoll roll;
			grid.set_light_direction(light, light.get_any_perpendicular(), light_id, roll);
			CHECK(grid.x_axis.is_finite());
			CHECK(grid.y_axis.is_finite());
			CHECK(Math::is_finite(grid.stretch));

			const real_t determinant = grid.x_axis.cross(grid.y_axis).dot(light);
			CHECK(determinant > 0.0);
			CHECK(determinant <= grid.stretch + CMP_EPSILON);
			const Vector3 along_ray = point + 4.0 * light;
			CHECK(Math::is_equal_approx(grid.x_axis.dot(point), grid.x_axis.dot(along_ray)));
			CHECK(Math::is_equal_approx(grid.y_axis.dot(point), grid.y_axis.dot(along_ray)));
			CHECK(Math::is_equal_approx((along_ray - point).dot(light), real_t(4.0)));
		}
	}
}

TEST_CASE("[Rendering] Stabilized daylight shadow grid stays fixed on its reference plane") {
	const RID light_id = RID::from_uint64(1);
	const Vector3 point_on_plane(4, 0, -6);
	const Vector3 first_direction = Vector3(0.5, 0.8, 0.3).normalized();
	const Vector3 second_direction = Vector3(-0.2, 0.9, 0.4).normalized();
	DirectionalShadowGrid grid;
	DirectionalShadowGridRoll roll;
	grid.set_light_direction(first_direction, first_direction.get_any_perpendicular(), light_id, roll);
	const real_t fixed_stretch = grid.stretch;
	CHECK(Math::is_equal_approx(grid.x_axis.dot(point_on_plane), real_t(4.0)));
	CHECK(Math::is_equal_approx(grid.y_axis.dot(point_on_plane), real_t(6.0)));
	grid.set_light_direction(second_direction, second_direction.get_any_perpendicular(), light_id, roll);
	CHECK(Math::is_equal_approx(grid.stretch, fixed_stretch));
	CHECK(Math::is_equal_approx(grid.x_axis.dot(point_on_plane), real_t(4.0)));
	CHECK(Math::is_equal_approx(grid.y_axis.dot(point_on_plane), real_t(6.0)));
}

TEST_CASE("[Rendering] Directional shadow grid starts at the original light orientation and unwraps roll") {
	const RID light_id = RID::from_uint64(1);
	const Vector3 light_x(1, 0, 0);
	const Vector3 dawn_light = Vector3(0, 0.3, 0.95).normalized();
	const Vector3 transition_light = Vector3(0, 0.525, Math::sqrt(real_t(1.0) - real_t(0.525 * 0.525)));
	DirectionalShadowGrid grid;
	DirectionalShadowGridRoll roll;
	grid.set_light_direction(dawn_light, light_x, light_id, roll);
	CHECK(grid.weight == 0.0);
	CHECK(grid.stretch == 1.0);
	CHECK(grid.x_axis == light_x);
	CHECK(grid.y_axis == dawn_light.cross(light_x));

	grid.set_light_direction(transition_light, light_x.rotated(transition_light, Math::PI - 0.01), light_id, roll);
	const Vector3 before_wrap = grid.x_axis.normalized();
	grid.set_light_direction(transition_light, light_x.rotated(transition_light, Math::PI + 0.01), light_id, roll);
	const Vector3 after_wrap = grid.x_axis.normalized();
	CHECK(grid.weight > 0.0);
	CHECK(grid.weight < 1.0);
	CHECK(before_wrap.dot(after_wrap) > 0.99);
}

TEST_CASE("[Rendering] Directional shadow grid anchors persist until a camera cut") {
	const RID camera = RID::from_uint64(2);
	const RID other_camera = RID::from_uint64(3);
	DirectionalShadowGridAnchor anchor;
	DirectionalShadowGridAnchor other_view;
	anchor.update_view(camera, Vector3());
	other_view.update_view(camera, Vector3(3, 10, 0));
	CHECK(anchor.get_height(8.0) == 8.0);
	CHECK(other_view.get_height(14.0) == 14.0);

	anchor.update_view(camera, Vector3(0, 1, 0));
	CHECK(anchor.get_height(8.5) == 8.0);
	anchor.update_view(camera, Vector3(0, 12, 0));
	CHECK(anchor.get_height(18.0) == 18.0);
	anchor.update_view(other_camera, Vector3(0, 12, 0));
	CHECK(anchor.get_height(21.0) == 21.0);
	CHECK(other_view.get_height(15.0) == 14.0);
}

} // namespace TestDirectionalShadowBasis
