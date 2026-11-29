#pragma once

#include "core/io/resource.h"
#include "core/variant/typed_array.h"
#include "scene/resources/mesh.h"

class CrimsonLandscapeSpline;
class CrimsonLandscapeSplineSegment;

class CrimsonLandscapeSplineMesh : public Resource {
	GDCLASS(CrimsonLandscapeSplineMesh, Resource);

	Ref<Mesh> mesh;
	TypedArray<Material> materials;
	Vector2 center_adjust;
	Vector3 scale = Vector3(1, 1, 1);
	int forward_axis = Vector3::AXIS_X;
	int up_axis = Vector3::AXIS_Y;
	bool center_horizontally = true;
	bool scale_to_width = true;
	bool preserve_vertical_scale = false;

protected:
	static void _bind_methods();

public:
	void set_mesh(const Ref<Mesh> &p_mesh);
	Ref<Mesh> get_mesh() const { return mesh; }
	void set_materials(const TypedArray<Material> &p_materials);
	TypedArray<Material> get_materials() const { return materials; }
	void set_center_adjust(const Vector2 &p_offset);
	Vector2 get_center_adjust() const { return center_adjust; }
	void set_scale(const Vector3 &p_scale);
	Vector3 get_scale() const { return scale; }
	void set_forward_axis(int p_axis);
	int get_forward_axis() const { return forward_axis; }
	void set_up_axis(int p_axis);
	int get_up_axis() const { return up_axis; }
	int get_side_axis() const { return 3 ^ forward_axis ^ up_axis; }
	void set_center_horizontally(bool p_enabled);
	bool is_centering_horizontally() const { return center_horizontally; }
	void set_scale_to_width(bool p_enabled);
	bool is_scaling_to_width() const { return scale_to_width; }
	void set_preserve_vertical_scale(bool p_enabled);
	bool is_preserving_vertical_scale() const { return preserve_vertical_scale; }
	bool is_usable() const;
};

void rebuild_landscape_spline_segment_meshes(const CrimsonLandscapeSpline &p_graph, CrimsonLandscapeSplineSegment &p_segment);
