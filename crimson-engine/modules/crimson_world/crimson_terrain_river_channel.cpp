#include "crimson_terrain.h"

#include "crimson_river.h"

namespace {

struct ChannelSample {
	real_t distance_squared;
	float height;
};

Vector2 ground_plane(const Vector3 &p_point) {
	return Vector2(p_point.x, p_point.z);
}

} // namespace

bool CrimsonTerrain::carve_river_channel(CrimsonRiver *p_river, real_t p_bed_depth, real_t p_bank_width) {
	if (!p_river || !_has_height_data() || !is_inside_tree() || !p_river->is_inside_tree() ||
			!Math::is_finite(p_bed_depth) || !Math::is_finite(p_bank_width) || p_bed_depth <= 0.0 || p_bank_width < 0.0 ||
			!p_river->get_authored_water().is_empty()) {
		return false;
	}

	const int river_point_count = p_river->get_points().size();
	if (river_point_count < 2) {
		return false;
	}

	const Transform3D terrain_to_world = get_global_transform();
	const Transform3D river_to_terrain = terrain_to_world.affine_inverse() * p_river->get_global_transform();
	if (!river_to_terrain.is_finite()) {
		return false;
	}

	const real_t height_scale = terrain_to_world.basis.get_column(1).length();
	if (!Math::is_finite(height_scale) || height_scale <= CMP_EPSILON) {
		return false;
	}
	const real_t bed_depth = p_bed_depth / height_scale;
	const real_t spacing = real_t(cell_size) / height_segments_per_cell;
	const int width = _sample_width();
	const Vector2 limit(width - 1, _sample_depth() - 1);
	const float *original = heights.ptr();
	HashMap<Vector2i, ChannelSample> channel;

	for (int i = 0; i + 1 < river_point_count; ++i) {
		const CrimsonRiver::CourseSegment segment = p_river->get_course_segment(i);
		Vector3 river_from = segment.from;
		real_t from_width = segment.from_width;
		for (int j = 1; j <= segment.steps; ++j) {
			const real_t progress = real_t(j) / segment.steps;
			const Vector3 river_to = segment.position_at(progress);
			const real_t to_width = segment.width_at(progress);
			const Vector3 from = river_to_terrain.xform(river_from);
			const Vector3 to = river_to_terrain.xform(river_to);
			const Vector2 start = ground_plane(from);
			const Vector2 end = ground_plane(to);
			const Vector2 reach = end - start;
			const real_t reach_squared = reach.length_squared();

			const Vector2 river_direction = ground_plane(river_to - river_from).normalized();
			const Vector3 river_side(river_direction.y, 0.0, -river_direction.x);
			const real_t previous_width = from_width;
			river_from = river_to;
			from_width = to_width;
			if (!Math::is_finite(reach_squared) || reach_squared <= CMP_EPSILON2) {
				continue;
			}
			const Vector2 direction = reach / Math::sqrt(reach_squared);
			const real_t width_scale = Math::abs(ground_plane(river_to_terrain.basis.xform(river_side)).cross(direction));
			if (width_scale <= CMP_EPSILON) {
				continue;
			}
			const Vector3 bank_direction(direction.y, 0.0, -direction.x);
			const real_t bank_scale = terrain_to_world.basis.xform(bank_direction).length();
			if (!Math::is_finite(bank_scale) || bank_scale <= CMP_EPSILON) {
				continue;
			}
			const real_t bank_width = p_bank_width / bank_scale;
			const real_t first_radius = previous_width * width_scale * 0.5;
			const real_t last_radius = to_width * width_scale * 0.5;
			const real_t reach_radius = MAX(first_radius, last_radius) + bank_width;
			const Vector2 padding(reach_radius, reach_radius);
			const Vector2 first_raw = (start.min(end) - padding) / spacing;
			const Vector2 last_raw = (start.max(end) + padding) / spacing;
			if (!first_raw.is_finite() || !last_raw.is_finite() || last_raw.x < 0.0 || last_raw.y < 0.0 ||
					first_raw.x > limit.x || first_raw.y > limit.y) {
				continue;
			}
			const Vector2i first(first_raw.ceil().clamp(Vector2(), limit));
			const Vector2i last(last_raw.floor().clamp(Vector2(), limit));
			for (int z = first.y; z <= last.y; ++z) {
				for (int x = first.x; x <= last.x; ++x) {
					const Vector2 offset = Vector2(x, z) * spacing - start;
					const real_t along = CLAMP(offset.dot(reach) / reach_squared, real_t(0.0), real_t(1.0));
					const real_t distance_squared = (offset - reach * along).length_squared();
					const real_t radius = Math::lerp(first_radius, last_radius, along);
					const real_t outer_radius = radius + bank_width;
					if (distance_squared >= outer_radius * outer_radius) {
						continue;
					}

					const Vector2i sample(x, z);
					const ChannelSample *nearest = channel.getptr(sample);
					if (nearest && nearest->distance_squared < distance_squared) {
						continue;
					}

					const real_t distance = MIN(Math::sqrt(distance_squared), outer_radius);
					const real_t across = Math::smoothstep(real_t(0.0), radius, MIN(distance, radius));
					const real_t weight = distance <= radius ? 1.0 : 1.0 - Math::smoothstep(radius, outer_radius, distance);
					const real_t water_height = Math::lerp(from.y, to.y, along);
					// Leave a shallow water column at the shore. Feather the cut
					// back to the existing ground on the outside of each bank.
					const real_t bed_height = water_height - bed_depth * Math::lerp(real_t(1.0), real_t(0.25), across);
					const float before = original[z * width + x];
					const float lowered = Math::lerp(real_t(before), MIN(real_t(before), bed_height), weight);
					if (Math::is_finite(lowered) && (!nearest || nearest->distance_squared > distance_squared || lowered < nearest->height)) {
						channel.insert(sample, { distance_squared, lowered });
					}
				}
			}
		}
	}

	HashSet<Vector2i> captured_blocks;
	uint8_t changed_cells[MAX_CELLS_PER_AXIS * MAX_CELLS_PER_AXIS] = {};
	float *destination = nullptr;
	for (const KeyValue<Vector2i, ChannelSample> &entry : channel) {
		const Vector2i sample = entry.key;
		const int index = sample.y * width + sample.x;
		if (entry.value.height >= original[index] || !_is_height_sculpt_sample_allowed(sample)) {
			continue;
		}

		const Vector2i block = sample / HEIGHT_UNDO_BLOCK;
		if (!captured_blocks.has(block)) {
			_capture_height_patch(Rect2i(sample, Vector2i(1, 1)));
			captured_blocks.insert(block);
		}
		if (!destination) {
			destination = heights.ptrw();
			original = destination;
		}
		destination[index] = entry.value.height;
		_mark_height_sample_cells(sample, changed_cells);
	}
	if (destination) {
		_update_changed_height_cells(changed_cells);
	}
	return destination != nullptr;
}
