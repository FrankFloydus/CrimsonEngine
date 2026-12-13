#pragma once

#include "cave_data.h"
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>

namespace godot {

class CaveFit : public Node3D {
	GDCLASS(CaveFit, Node3D)

public:
	void set_dimensions(const Vector3 &value);
	Vector3 get_dimensions() const;
	void set_padding(const Vector3 &value);
	Vector3 get_padding() const;
	void set_falloff(float value);
	float get_falloff() const;

	Vector3 get_clearance_size() const;
	Ref<Mesh> get_preview_mesh() const;
	cave::RockEdit get_rock_edit(const Transform3D &cave_from_fit) const;

protected:
	static void _bind_methods();
	void _notification(int what);

private:
	void changed(bool geometry);

	Vector3 dimensions = Vector3(2.0f, 2.0f, 2.0f);
	Vector3 padding = Vector3(0.30f, 0.22f, 0.30f);
	float falloff = 0.18f;
	mutable Ref<BoxMesh> preview_mesh;
};

} // namespace godot

