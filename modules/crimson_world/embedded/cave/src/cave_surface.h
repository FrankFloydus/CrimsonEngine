#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/ref.hpp>

namespace godot { class ConcavePolygonShape3D; }

namespace cave {

Surface extract_surface(const DensityField &field, const std::atomic_bool *cancel = nullptr, bool record_edges = false);
Surface extract_changed_patch(const Surface &installed, const DensityField &comparison, const std::atomic_bool *cancel = nullptr);
godot::Ref<godot::ConcavePolygonShape3D> make_collision_shape(const Surface &surface,
		const std::vector<std::vector<int32_t>> &material_groups = {});

} // namespace cave
