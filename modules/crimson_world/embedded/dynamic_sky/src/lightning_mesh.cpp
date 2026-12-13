#include "lightning.hpp"

#include <godot_cpp/classes/surface_tool.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {

namespace {

Vector3 horizontal(RandomNumberGenerator &p_random) {
	const double yaw = p_random.randf_range(0.0, Math::TAU);
	return Vector3(std::cos(yaw), 0.0, std::sin(yaw));
}

PackedVector3Array refine_path(PackedVector3Array p_path, int p_depth, double p_displacement, RandomNumberGenerator &p_random, bool p_vertical_roughness) {
	const Vector3 end = p_path[p_path.size() - 1];
	for (int level = 0; level < p_depth; ++level) {
		PackedVector3Array refined;
		for (int64_t index = 0; index < p_path.size() - 1; ++index) {
			Vector3 midpoint = p_path[index].lerp(p_path[index + 1], 0.5);
			Vector3 direction = horizontal(p_random);
			if (p_vertical_roughness) {
				direction.y = p_random.randf_range(-0.65, 0.65);
			}
			midpoint += direction * p_random.randf_range(0.28, 1.0) * p_displacement;
			refined.append(p_path[index]);
			refined.append(midpoint);
		}
		refined.append(end);
		p_path = refined;
		p_displacement *= 0.52;
	}
	return p_path;
}

int64_t append_ribbon(SurfaceTool &p_surface, int64_t p_first_vertex, const PackedVector3Array &p_path, const Vector3 &p_view_position,
		double p_radius, double p_strength, double p_start_progress, double p_end_progress, bool p_is_fork) {
	const int64_t last_point = p_path.size() - 1;
	Vector3 previous_side;
	for (int64_t index = 0; index < p_path.size(); ++index) {
		const Vector3 point = p_path[index];
		const Vector3 tangent = p_path[std::min(index + 1, last_point)] - p_path[std::max<int64_t>(index - 1, 0)];
		Vector3 side = tangent.cross(p_view_position - point).normalized();
		if (side.is_zero_approx()) {
			side = tangent.cross(Vector3(1, 0, 0)).normalized();
		}
		if (side.is_zero_approx()) {
			side = Vector3(0, 0, 1);
		}
		if (side.dot(previous_side) < 0.0) {
			side = -side;
		}
		previous_side = side;
		const double progress = double(index) / last_point;
		const double taper = p_is_fork ? Math::lerp(1.0, 0.08, progress) : Math::lerp(0.68, 1.0, progress);
		const double opacity = p_is_fork ? p_strength * taper : p_strength;
		const double reveal = Math::lerp(p_start_progress, p_end_progress, progress);
		const double eye_distance = (p_view_position - point).length();
		const double angular_radius = std::max(0.055, eye_distance * 0.0085);
		const Vector3 offset = side * std::min(p_radius, angular_radius) * taper;
		p_surface.set_color(Color(opacity, 0.0, 0.0));
		p_surface.set_uv(Vector2(0.0, reveal));
		p_surface.add_vertex(point - offset);
		p_surface.set_uv(Vector2(1.0, reveal));
		p_surface.add_vertex(point + offset);
		if (index > 0) {
			const int64_t vertex = p_first_vertex + index * 2;
			p_surface.add_index(vertex - 2);
			p_surface.add_index(vertex);
			p_surface.add_index(vertex - 1);
			p_surface.add_index(vertex - 1);
			p_surface.add_index(vertex);
			p_surface.add_index(vertex + 1);
		}
	}
	return p_first_vertex + p_path.size() * 2;
}

} // namespace

void SkyLightningMeshNative::_bind_methods() {
	ClassDB::bind_static_method(get_class_static(), D_METHOD("build", "cloud_origin", "radius", "fork_count", "view_position", "random", "cloud_arc"), &SkyLightningMeshNative::build);
}

Ref<ArrayMesh> SkyLightningMeshNative::build(const Vector3 &p_cloud_origin, double p_radius, int p_fork_count,
		const Vector3 &p_view_position, const Ref<RandomNumberGenerator> &p_random, double p_cloud_arc) {
	const double span = p_cloud_origin.length();
	if (p_random.is_null() || !std::isfinite(span) || span <= 0.0) {
		return {};
	}
	RandomNumberGenerator &random = *p_random.ptr();
	const bool in_clouds = p_cloud_arc > 0.0;
	const Vector3 up(0, 1, 0);
	const Vector3 down(0, -1, 0);
	PackedVector3Array channel;
	channel.append(p_cloud_origin);
	if (in_clouds) {
		// Separate leader segments dip in and out of the storm deck at irregular depths.
		const Vector4 progress_steps(0.22, 0.42, 0.56, 0.73);
		const Vector4 dip_weights(0.46, 1.02, 0.57, 0.83);
		for (int index = 0; index < 4; ++index) {
			const double progress = double(progress_steps[index]) + random.randf_range(-0.045, 0.045);
			Vector3 point = p_cloud_origin.lerp(Vector3(), progress);
			point.y -= p_cloud_arc * dip_weights[index] * random.randf_range(0.88, 1.12);
			const Vector3 direction = horizontal(random);
			channel.append(point + direction * span * random.randf_range(0.02, 0.07));
		}
	}
	channel.append(Vector3());
	const PackedVector3Array leader = refine_path(channel, in_clouds ? 5 : 7, span * 0.074, random, in_clouds);

	Ref<SurfaceTool> surface;
	surface.instantiate();
	surface->begin(Mesh::PRIMITIVE_TRIANGLES);
	int64_t next_vertex = append_ribbon(*surface.ptr(), 0, leader, p_view_position, p_radius, 1.0, 0.0, 1.0, false);
	for (int fork = 0; fork < p_fork_count; ++fork) {
		const double slot = (double(fork) + random.randf_range(0.15, 0.85)) / p_fork_count;
		const int64_t fork_index = int64_t(std::round(Math::lerp(0.12, 0.76, slot) * (leader.size() - 1)));
		const Vector3 fork_origin = leader[fork_index];
		double drop = span * random.randf_range(0.12, 0.24);
		if (!in_clouds) {
			drop = std::min(drop, fork_origin.y * 0.68);
		}
		const Vector3 fork_direction = horizontal(random);
		const Vector3 fork_tip = fork_origin + fork_direction * drop * random.randf_range(0.44, 0.91) + down * drop;
		PackedVector3Array fork_points;
		fork_points.append(fork_origin);
		fork_points.append(fork_tip);
		const PackedVector3Array fork_path = refine_path(fork_points, 4, drop * 0.11, random, in_clouds);
		const double from_progress = double(fork_index) / (leader.size() - 1);
		const double to_progress = std::min(from_progress + drop / span, 0.98);
		next_vertex = append_ribbon(*surface.ptr(), next_vertex, fork_path, p_view_position, p_radius * 0.52,
				random.randf_range(0.39, 0.56), from_progress, to_progress, true);
		if (fork == 0) {
			const int64_t spur_index = random.randi_range(3, 7);
			const Vector3 spur_origin = fork_path[spur_index];
			double spur_drop = drop * random.randf_range(0.22, 0.47);
			if (!in_clouds) {
				spur_drop = std::min(spur_drop, spur_origin.y * 0.66);
			}
			const Vector3 spur_direction = fork_direction.rotated(up, random.randf_range(0.65, 1.4));
			const Vector3 spur_tip = spur_origin + (spur_direction + down) * spur_drop;
			PackedVector3Array spur_points;
			spur_points.append(spur_origin);
			spur_points.append(spur_tip);
			const PackedVector3Array spur = refine_path(spur_points, 3, spur_drop * 0.13, random, in_clouds);
			const double spur_start = Math::lerp(from_progress, to_progress, double(spur_index) / (fork_path.size() - 1));
			next_vertex = append_ribbon(*surface.ptr(), next_vertex, spur, p_view_position, p_radius * 0.30,
					0.24, spur_start, std::min(spur_start + spur_drop / span, 0.99), true);
		}
	}
	return surface->commit();
}

} // namespace dynamic_sky
