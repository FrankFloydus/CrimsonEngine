#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

namespace godot {

class CaveShelf : public Node3D {
	GDCLASS(CaveShelf, Node3D)

public:
	void set_stroke(const PackedVector3Array &points, const PackedVector3Array &normals);
	void set_stroke_points(const PackedVector3Array &value);
	PackedVector3Array get_stroke_points() const;
	void set_stroke_normals(const PackedVector3Array &value);
	PackedVector3Array get_stroke_normals() const;
	void set_width(float value);
	float get_width() const;
	void set_height_offset(float value);
	float get_height_offset() const;
	void set_protrusion(float value);
	float get_protrusion() const;
	void set_thickness(float value);
	float get_thickness() const;
	void set_falloff(float value);
	float get_falloff() const;
	void set_material(const Ref<Material> &value);
	Ref<Material> get_material() const;

	void append_rock_edits(const Transform3D &cave_from_shelf, std::vector<cave::RockEdit> &edits,
			int material_slot = -1) const;

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	void changed();
	void set_dimension(float &dimension, float value, float minimum, float maximum);

	PackedVector3Array stroke_points;
	PackedVector3Array stroke_normals;
	float width = 1.10f;
	float height_offset = 0.0f;
	float protrusion = 0.85f;
	float thickness = 0.52f;
	float falloff = 0.19f;
	Ref<Material> material;
};

} // namespace godot
