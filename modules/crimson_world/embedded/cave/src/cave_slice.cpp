#include "cave_slice.h"

#include <algorithm>
#include <limits>

namespace cave {
namespace {

struct Vertex {
	SliceVertex value;
	int32_t original = -1;
};

struct Polygon {
	std::array<Vertex, 12> vertices;
	size_t count = 0;

	void add(const Vertex &vertex) {
		if (count == 0 || vertex.value.position != vertices[count - 1].value.position) {
			vertices[count++] = vertex;
		}
	}

	void close() {
		if (count > 1 && vertices[0].value.position == vertices[count - 1].value.position) {
			--count;
		}
	}
};

Vertex crossing_vertex(const Vertex &a, const Vertex &b, godot::real_t a_distance, godot::real_t b_distance) {
	const godot::real_t fraction = a_distance / (a_distance - b_distance);
	if (fraction <= 0.0f) {
		return a;
	}
	if (fraction >= 1.0f) {
		return b;
	}
	return {
		{ a.value.position.lerp(b.value.position, fraction),
			a.value.normal.lerp(b.value.normal, fraction),
			a.value.color.lerp(b.value.color, fraction),
			a.value.uv.lerp(b.value.uv, fraction) },
		-1,
	};
}

void split(const Polygon &source, const godot::Plane &plane, Polygon &inside, Polygon &outside) {
	const Vertex *previous = &source.vertices[source.count - 1];
	auto previous_distance = plane.distance_to(previous->value.position);
	for (size_t index = 0; index < source.count; ++index) {
		const Vertex &current = source.vertices[index];
		const auto distance = plane.distance_to(current.value.position);
		if ((previous_distance > 0.0f) != (distance > 0.0f)) {
			const Vertex cut = crossing_vertex(*previous, current, previous_distance, distance);
			inside.add(cut);
			outside.add(cut);
		}
		(distance > 0.0f ? outside : inside).add(current);
		previous = &current;
		previous_distance = distance;
	}
	inside.close();
	outside.close();
}

void emit(const Polygon &polygon, size_t original_count, SliceOutput &output) {
	if (polygon.count < 3) {
		return;
	}
	std::array<int32_t, 12> saved;
	saved.fill(-1);
	const auto index_for_vertex = [&](size_t index) {
		if (polygon.vertices[index].original >= 0) {
			return polygon.vertices[index].original;
		}
		if (saved[index] < 0) {
			saved[index] = static_cast<int32_t>(original_count + output.extra_vertices.size());
			output.extra_vertices.push_back(polygon.vertices[index].value);
		}
		return saved[index];
	};
	const Vector3 a = polygon.vertices[0].value.position;
	for (size_t index = 1; index + 1 < polygon.count; ++index) {
		const Vector3 b = polygon.vertices[index].value.position;
		const Vector3 c = polygon.vertices[index + 1].value.position;
		if ((b - a).cross(c - a).length_squared() > 1e-16f) {
			output.indices.push_back(index_for_vertex(0));
			output.indices.push_back(index_for_vertex(index));
			output.indices.push_back(index_for_vertex(index + 1));
		}
	}
}

Vertex read_vertex(const SliceInput &input, int32_t index) {
	const size_t at = static_cast<size_t>(index);
	return {
		{ input.vertices[at],
			at < input.normals.size() ? input.normals[at] : Vector3(0, 1, 0),
			at < input.colors.size() ? input.colors[at] : Color(1, 1, 1, 1),
			at < input.uvs.size() ? input.uvs[at] : Vector2() },
		index,
	};
}

} // namespace

bool slice_surface(const SliceInput &input, const LocalClip &clip, SliceOutput &output,
		const std::atomic_bool &cancel) {
	output.indices.clear();
	output.extra_vertices.clear();
	if (input.vertices.size() > size_t(std::numeric_limits<int32_t>::max()) || input.indices.size() % 3 != 0) {
		return false;
	}
	const size_t count = input.vertices.size();
	std::vector<uint8_t> outside_mask(count);
	for (size_t index = 0; index < count; ++index) {
		if ((index & 0x1fffu) == 0 && cancel.load(std::memory_order_relaxed)) {
			return false;
		}
		const Vector3 &position = input.vertices[index];
		uint8_t mask = 0;
		for (size_t plane = 0; plane < clip.planes.size(); ++plane) {
			if (clip.planes[plane].distance_to(position) > 0.0f) {
				mask |= uint8_t(1u << plane);
			}
		}
		outside_mask[index] = mask;
	}
	output.indices.reserve(input.indices.size());
	for (size_t index = 0; index < input.indices.size(); index += 3) {
		if ((index & 0x3fffu) == 0 && cancel.load(std::memory_order_relaxed)) {
			return false;
		}
		const int32_t a = input.indices[index];
		const int32_t b = input.indices[index + 1];
		const int32_t c = input.indices[index + 2];
		if (a < 0 || b < 0 || c < 0 || size_t(a) >= count || size_t(b) >= count || size_t(c) >= count) {
			return false;
		}
		const uint8_t a_mask = outside_mask[a];
		const uint8_t b_mask = outside_mask[b];
		const uint8_t c_mask = outside_mask[c];
		if ((a_mask & b_mask & c_mask) != 0) {
			output.indices.push_back(a);
			output.indices.push_back(b);
			output.indices.push_back(c);
		} else if ((a_mask | b_mask | c_mask) != 0) {
			Polygon remaining;
			remaining.add(read_vertex(input, a));
			remaining.add(read_vertex(input, b));
			remaining.add(read_vertex(input, c));
			// A fragment outside a plane can never be inside the cut volume. Retain it immediately.
			for (const godot::Plane &plane : clip.planes) {
				if (remaining.count < 3) {
					break;
				}
				Polygon inside, outside;
				split(remaining, plane, inside, outside);
				emit(outside, count, output);
				remaining = inside;
			}
		}
	}
	return !cancel.load(std::memory_order_relaxed);
}

} // namespace cave
