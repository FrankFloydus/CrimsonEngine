#pragma once

#include <godot_cpp/classes/array_mesh.hpp>

namespace cave {

/// Three mesh-local center sections. UV.x stores cumulative distance along each contour.
godot::Ref<godot::ArrayMesh> make_sculpt_outline(const godot::Ref<godot::Mesh> &mesh);

} // namespace cave

