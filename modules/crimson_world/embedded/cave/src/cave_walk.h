#pragma once

#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace godot { class Cave; }

namespace cave {

struct WalkResult {
	bool passed = false;
	bool has_stop = false;
	double distance = 0.0;
	godot::String message;
	godot::Vector3 stop;
	godot::PackedVector3Array passed_points;
	godot::PackedVector3Array remaining_points;
};

WalkResult check_walk_route(godot::Cave &cave, const godot::String &from, const godot::String &to);

} // namespace cave
