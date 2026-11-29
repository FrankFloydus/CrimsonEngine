#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace godot {

class CaveGraph : public Resource {
	GDCLASS(CaveGraph, Resource)

	TypedArray<Dictionary> points;
	TypedArray<Dictionary> passages;
	TypedArray<Dictionary> rock_edits;

protected:
	static void _bind_methods();

public:
	TypedArray<Dictionary> get_points() const { return points; }
	TypedArray<Dictionary> get_passages() const { return passages; }
	TypedArray<Dictionary> get_rock_edits() const { return rock_edits; }
	void set_points(const TypedArray<Dictionary> &value);
	void set_passages(const TypedArray<Dictionary> &value);
	void set_rock_edits(const TypedArray<Dictionary> &value);

	Dictionary validate_layout() const;
	TypedArray<Dictionary> get_segment_issues() const;
	static bool describe_module(const Ref<PackedScene> &scene, cave::Module &result, String &error);
	bool compile(cave::BuildInput &output, std::vector<Ref<PackedScene>> &scenes,
			std::vector<Transform3D> &placements, String &error) const;
};

} // namespace godot
