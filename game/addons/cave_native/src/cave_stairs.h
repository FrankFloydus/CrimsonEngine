#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>

namespace cave {

godot::Node3D *make_stairs(const Vector3 &start, const Vector3 &finish, float width,
        const godot::Ref<godot::Material> &material, bool collision);

} // namespace cave
