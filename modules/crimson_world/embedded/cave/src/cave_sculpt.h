#pragma once

#include "cave_data.h"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

namespace godot {
class CollisionShape3D;
class MeshInstance3D;
class StaticBody3D;

class CaveSculpt : public Node3D {
	GDCLASS(CaveSculpt, Node3D)

public:
	enum Operation { CARVE = cave::CARVE, ADD_ROCK = cave::ADD_ROCK };
	enum Shape { ELLIPSOID = cave::ELLIPSOID, PILLAR = cave::PILLAR, BOULDER = cave::BOULDER, DOORWAY = cave::DOORWAY };
	enum DoorwayForm { ARCH = cave::ARCH, SQUARE = cave::SQUARE, ROUND = cave::ROUND };

	void set_operation(int value);
	int get_operation() const;
	void set_shape(int value);
	int get_shape() const;
	void set_size(godot::Vector3 value);
	godot::Vector3 get_size() const;
	void set_falloff(float value);
	float get_falloff() const;

	void set_pillar_profile(const godot::PackedVector2Array &value);
	godot::PackedVector2Array get_pillar_profile() const;
	void set_waist(float value);
	float get_waist() const;
	void set_lean(godot::Vector2 value);
	godot::Vector2 get_lean() const;

	void set_doorway_form(int value);
	int get_doorway_form() const;
	void set_arch_rise(float value);
	float get_arch_rise() const;
	void set_boulder_resolution(int value);
	int get_boulder_resolution() const;
	void set_boulder_positive(const Vector3 &value);
	Vector3 get_boulder_positive() const;
	void set_boulder_negative(const Vector3 &value);
	Vector3 get_boulder_negative() const;
	Vector3 get_boulder_handle_position(int axis, bool positive) const;
	Vector3 get_boulder_surface_position(const Vector3 &direction) const;
	Vector3 get_pillar_handle_position(float station, const Vector3 &radial) const;
	void set_roughness(float value);
	float get_roughness() const;
	void set_material(const godot::Ref<godot::Material> &value);
	godot::Ref<godot::Material> get_material() const;
	void set_blend_with_cave(bool value);
	bool get_blend_with_cave() const;

	bool affects_cave() const;
	cave::RockEdit get_rock_edit(const godot::Transform3D &cave_from_sculpt) const;
	godot::Ref<godot::ArrayMesh> get_preview_mesh();
	godot::Ref<godot::ArrayMesh> get_boulder_mesh();
	Ref<Material> get_boulder_material();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &property) const;
	void _notification(int what);

private:
	void changed(bool geometry);
	void _refresh_boulder();
	void clear_boulder();
	std::vector<godot::Vector2> sanitized_profile() const;

	int operation = CARVE;
	int shape = ELLIPSOID;
	godot::Vector3 size = godot::Vector3(2, 2, 2);
	float falloff = 0.4f;
	godot::PackedVector2Array pillar_profile;
	float waist = 0.68f;
	godot::Vector2 lean;
	int doorway_form = ARCH;
	float arch_rise = 0.0f;
	int boulder_resolution = 24;
	Vector3 boulder_positive = Vector3(1, 1, 1);
	Vector3 boulder_negative = Vector3(1, 1, 1);
	float roughness = 1.0f;
	godot::Ref<godot::Material> material;
	bool blend_with_cave = false;

	godot::Ref<godot::Material> fallback_material;
	bool refresh_pending = false;
	godot::Ref<godot::ArrayMesh> preview_mesh;
	godot::Ref<godot::ConcavePolygonShape3D> collision_cache;
	godot::MeshInstance3D *visible_boulder = nullptr;
	godot::StaticBody3D *boulder_body = nullptr;
	godot::CollisionShape3D *boulder_collision = nullptr;
};

} // namespace godot

VARIANT_ENUM_CAST(godot::CaveSculpt::Operation);
VARIANT_ENUM_CAST(godot::CaveSculpt::Shape);
VARIANT_ENUM_CAST(godot::CaveSculpt::DoorwayForm);

