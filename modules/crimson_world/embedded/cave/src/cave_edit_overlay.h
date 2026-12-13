#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/array_mesh.hpp>

namespace godot { class Node3D; }

namespace cave {

godot::Ref<godot::ArrayMesh> make_edit_overlay_fill(const Surface &surface, const std::vector<int32_t> &indices);
godot::Ref<godot::ArrayMesh> make_edit_overlay_boundary(const Surface &surface, const std::vector<int32_t> &indices);
godot::Ref<godot::Mesh> make_module_overlay(godot::Node3D &module);

} // namespace cave
