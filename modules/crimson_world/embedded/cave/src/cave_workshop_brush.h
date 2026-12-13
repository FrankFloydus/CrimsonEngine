#pragma once

#include "cave_data.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <utility>

namespace godot {

class CaveWorkshopBrush : public Node3D {
	GDCLASS(CaveWorkshopBrush, Node3D)

public:
	enum Shape { SPHERE, BOX, CYLINDER };

	CaveWorkshopBrush();
	virtual bool is_cutter() const = 0;

	int get_shape() const { return shape; }
	void set_shape(int value);
	Vector3 get_size() const { return size; }
	void set_size(const Vector3 &value);
	double get_softness() const { return softness; }
	void set_softness(double value);

	// Sections use normalized height, then the X and Z radius scales.
	PackedVector3Array get_sections() const { return sections; }
	void set_sections(const PackedVector3Array &value);
	// Centers use X and Z offsets in multiples of the primitive's half-extents.
	PackedVector2Array get_centers() const { return centers; }
	void set_centers(const PackedVector2Array &value);
	void set_profile(const PackedVector3Array &p_sections, const PackedVector2Array &p_centers);

	Vector2 get_profile_radii(double t) const;
	Vector2 get_profile_center(double t) const;
	cave::RockEdit get_rock_edit(const Transform3D &cave_from_brush) const;

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	void changed(bool geometry);
	std::pair<Vector2, Vector2> profile_at(real_t t) const;

	int shape = SPHERE;
	Vector3 size = Vector3(2.0f, 2.0f, 2.0f);
	double softness = 0.3;
	PackedVector3Array sections;
	PackedVector2Array centers;
};

class CaveCutter : public CaveWorkshopBrush {
	GDCLASS(CaveCutter, CaveWorkshopBrush)

protected:
	static void _bind_methods() {}

public:
	bool is_cutter() const override { return true; }
};

class CaveAdder : public CaveWorkshopBrush {
	GDCLASS(CaveAdder, CaveWorkshopBrush)

protected:
	static void _bind_methods() {}

public:
	bool is_cutter() const override { return false; }
};

} // namespace godot

VARIANT_ENUM_CAST(godot::CaveWorkshopBrush::Shape);
