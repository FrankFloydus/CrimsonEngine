#include "cave_stairs.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/collision_shape3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/static_body3d.hpp>
#include <godot_cpp/classes/surface_tool.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace cave {
namespace {

constexpr double MAX_RISER = 0.18;
constexpr double SKIRT_DEPTH = 0.39;
constexpr int MAX_STRIPS = 16;
const Vector3 UP(0, 1, 0);
using Section = std::array<Vector3, MAX_STRIPS + 1>;

Vector3 at_height(const Vector3 &point, double height) {
	return point + UP * static_cast<godot::real_t>(height);
}

Vector3 bottom(const Vector3 &point, const Vector3 &forward, double grade) {
	return at_height(point, point.dot(forward) * grade - SKIRT_DEPTH);
}

void triangle(godot::SurfaceTool &surface, const Vector3 &a, Vector3 b, Vector3 c, const Vector3 &outward) {
	Vector3 normal = (c - a).cross(b - a).normalized();
	if (normal.dot(outward) < 0.0f) {
		normal = -normal;
		std::swap(b, c);
	}
	surface.set_normal(normal);
	surface.add_vertex(a);
	surface.add_vertex(b);
	surface.add_vertex(c);
}

void quad(godot::SurfaceTool &surface, const Vector3 &a, const Vector3 &b, const Vector3 &c,
		const Vector3 &d, const Vector3 &outward) {
	triangle(surface, a, b, c, outward);
	triangle(surface, a, c, d, outward);
}

Section make_section(const Vector3 &forward, const Vector3 &right, double station, float width,
		int strips, int step, double wobble) {
	Section points;
	for (int column = 0; column <= strips; ++column) {
		const double across = double(column) / strips;
		const double phase = step * 2.047 + across * 5.6;
		const double offset = wobble * (0.73 * std::sin(phase) + 0.27 * std::sin(phase * 2.28 - 1.2));
		points[column] = forward * static_cast<godot::real_t>(station + offset) +
				right * static_cast<godot::real_t>((across - 0.5) * width);
	}
	return points;
}

void add_side(godot::SurfaceTool &surface, const Vector3 &near, const Vector3 &far, double height,
		double before, double after, const Vector3 &forward, double grade, const Vector3 &outward) {
	const Vector3 bottom_near = bottom(near, forward, grade);
	const Vector3 bottom_far = bottom(far, forward, grade);
	const Vector3 near_top = at_height(near, height);
	const Vector3 far_top = at_height(far, height);
	const Vector3 center = (bottom_near + bottom_far + near_top + far_top) * 0.25f;
	std::array<Vector3, 6> outline{bottom_near, bottom_far};
	int count = 2;
	// Extra vertices join the lower neighboring tread and the exposed riser.
	if (after < height) {
		outline[count++] = at_height(far, after);
	}
	outline[count++] = far_top;
	outline[count++] = near_top;
	if (before < height) {
		outline[count++] = at_height(near, before);
	}
	for (int index = 0; index < count; ++index) {
		triangle(surface, center, outline[index], outline[(index + 1) % count], outward);
	}
}

void add_cap(godot::SurfaceTool &surface, const Section &section, int strips, double height,
		const Vector3 &forward, double grade, const Vector3 &outward) {
	for (int index = 0; index < strips; ++index) {
		const auto &first = section[index];
		const auto &second = section[index + 1];
		quad(surface, at_height(first, height), at_height(second, height),
				bottom(second, forward, grade), bottom(first, forward, grade), outward);
	}
}

void add_ramp(godot::Node3D *staircase, const Vector3 &delta, const Vector3 &right, float width) {
	const Vector3 side = right * static_cast<godot::real_t>(0.5 * width - std::min(0.07, width * 0.09));
	const Vector3 near_left = -side;
	const Vector3 near_right = side;
	const Vector3 far_right = delta + side;
	const Vector3 far_left = delta - side;
	const std::array<Vector3, 6> vertices = {near_left, far_right, near_right, near_left, far_left, far_right};
	godot::PackedVector3Array faces;
	faces.resize(vertices.size());
	std::copy(vertices.begin(), vertices.end(), faces.ptrw());

	godot::Ref<godot::ConcavePolygonShape3D> ramp;
	ramp.instantiate();
	ramp->set_faces(faces);
	auto *body = memnew(godot::StaticBody3D);
	body->set_name("WalkRamp");
	staircase->add_child(body);
	auto *shape = memnew(godot::CollisionShape3D);
	shape->set_shape(ramp);
	body->add_child(shape);
}

} // namespace

godot::Node3D *make_stairs(const Vector3 &start, const Vector3 &finish, float width,
		const godot::Ref<godot::Material> &material, bool collision) {
	auto *staircase = memnew(godot::Node3D);
	staircase->set_name("CaveStairs");
	if (!start.is_finite() || !finish.is_finite() || !std::isfinite(width) || width <= 0.0f) {
		return staircase;
	}
	const Vector3 delta = finish - start;
	const Vector3 run(delta.x, 0, delta.z);
	const double length = run.length();
	const double required_risers = std::ceil(std::abs(double(delta.y)) / MAX_RISER);
	if (!std::isfinite(length) || godot::Math::is_zero_approx(length) ||
			!std::isfinite(required_risers) || required_risers >= (std::numeric_limits<int>::max)() - 1) {
		return staircase;
	}
	staircase->set_position(start);
	const Vector3 forward = run / static_cast<godot::real_t>(length);
	const Vector3 right = forward.cross(UP);
	const int risers = static_cast<int>(required_risers);
	const double rise = double(delta.y) / std::max(1, risers);
	const double grade = double(delta.y) / length;
	const int strips = static_cast<int>(std::clamp(std::ceil(width / 0.42), 3.0, double(MAX_STRIPS)));
	std::vector<Section> sections;
	sections.reserve(size_t(risers) + 2);
	sections.push_back(make_section(forward, right, 0.0, width, strips, -1, 0.0));
	if (risers > 0) {
		const double spacing = length / risers;
		const double wobble = std::min(spacing * 0.13, 0.06);
		for (int step = 0; step < risers; ++step) {
			sections.push_back(make_section(forward, right, (step + 0.5) * spacing, width, strips, step, wobble));
		}
	}
	sections.push_back(make_section(forward, right, length, width, strips, -1, 0.0));

	godot::Ref<godot::SurfaceTool> surface;
	surface.instantiate();
	surface->begin(godot::Mesh::PRIMITIVE_TRIANGLES);
	surface->set_color(Color(1, 1, 1, 1));
	for (int step = 0; step <= risers; ++step) {
		const Section &first = sections[step];
		const Section &last = sections[step + 1];
		const double height = step * rise;
		const double before = std::max(0, step - 1) * rise;
		const double after = std::min(risers, step + 1) * rise;
		for (int strip = 0; strip < strips; ++strip) {
			const Vector3 &a = first[strip];
			const Vector3 &b = first[strip + 1];
			const Vector3 &c = last[strip + 1];
			const Vector3 &d = last[strip];
			quad(**surface, at_height(a, height), at_height(b, height), at_height(c, height), at_height(d, height), UP);
			quad(**surface, bottom(a, forward, grade), bottom(b, forward, grade),
					bottom(c, forward, grade), bottom(d, forward, grade), -UP);
			if (step < risers) {
				quad(**surface, at_height(d, height), at_height(c, height), at_height(c, after), at_height(d, after),
						rise > 0.0 ? -forward : forward);
			}
		}
		add_side(**surface, first.front(), last.front(), height, before, after, forward, grade, -right);
		add_side(**surface, first[strips], last[strips], height, before, after, forward, grade, right);
	}
	add_cap(**surface, sections.front(), strips, 0.0, forward, grade, -forward);
	add_cap(**surface, sections.back(), strips, delta.y, forward, grade, forward);
	if (material.is_valid()) {
		surface->set_material(material);
	}
	surface->index();
	auto *steps = memnew(godot::MeshInstance3D);
	steps->set_name("StoneSteps");
	steps->set_mesh(surface->commit());
	staircase->add_child(steps);
	if (collision) {
		add_ramp(staircase, delta, right, width);
	}
	return staircase;
}

} // namespace cave
