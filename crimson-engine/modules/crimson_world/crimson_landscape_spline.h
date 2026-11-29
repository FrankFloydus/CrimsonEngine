#pragma once

#include "crimson_landscape_spline_mesh.h"

#include "core/variant/typed_array.h"
#include "scene/3d/marker_3d.h"

class CrimsonTerrain;
class MeshInstance3D;

struct CrimsonLandscapeSplineCurve {
	Vector3 from;
	Vector3 to;
	Vector3 tangent_start;
	Vector3 tangent_end;

	Vector3 at(real_t p_t) const;
	Vector3 derivative(real_t p_t) const;
	real_t approximate_length(real_t p_from, real_t p_to) const;
};

class CrimsonLandscapeSplineSocket : public Marker3D {
	GDCLASS(CrimsonLandscapeSplineSocket, Marker3D);

protected:
	void _notification(int p_what);

public:
	CrimsonLandscapeSplineSocket();
};

class CrimsonLandscapeSplinePoint : public Marker3D {
	GDCLASS(CrimsonLandscapeSplinePoint, Marker3D);

	real_t width = 10.0;
	real_t layer_width_ratio = 1.0;
	real_t side_falloff = 10.0;
	real_t end_falloff = 20.0;
	Vector2 side_factors = Vector2(1, 1);
	Vector2 layer_side_factors = Vector2(0.5, 0.5);
	Ref<Mesh> static_mesh;
	Vector3 mesh_scale = Vector3(1, 1, 1);
	real_t mesh_vertical_offset = 0.0;
	bool mesh_collision = true;
	bool mesh_casts_shadow = true;
	bool raise_terrain = true;
	bool lower_terrain = true;
	StringName paint_layer;
	ObjectID mesh_preview;
	ObjectID mesh_preview_collision;

	const CrimsonLandscapeSplineSocket *_get_connection_socket(const StringName &p_socket) const;
	void _sockets_changed();

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	CrimsonLandscapeSplinePoint();
	void set_static_mesh(const Ref<Mesh> &p_mesh);
	Ref<Mesh> get_static_mesh() const { return static_mesh; }
	void set_mesh_scale(const Vector3 &p_scale);
	Vector3 get_mesh_scale() const { return mesh_scale; }
	void set_mesh_vertical_offset(real_t p_offset);
	real_t get_mesh_vertical_offset() const { return mesh_vertical_offset; }
	void set_mesh_collision(bool p_enabled);
	bool has_mesh_collision() const { return mesh_collision; }
	void set_mesh_casts_shadow(bool p_enabled);
	bool is_mesh_casting_shadow() const { return mesh_casts_shadow; }
	real_t get_spline_roll() const;
	StringName choose_connection_socket(const Vector3 &p_destination) const;
	Basis get_connection_local_basis(const StringName &p_socket) const;
	Transform3D get_connection_transform(const StringName &p_socket) const;
	void set_raise_terrain(bool p_enabled);
	bool is_raising_terrain() const { return raise_terrain; }
	void set_lower_terrain(bool p_enabled);
	bool is_lowering_terrain() const { return lower_terrain; }
	void set_paint_layer(const StringName &p_target);
	StringName get_paint_layer() const { return paint_layer; }
	void rebuild_static_mesh();
	void set_width(real_t p_value);
	real_t get_width() const { return width; }
	void set_layer_width_ratio(real_t p_value);
	real_t get_layer_width_ratio() const { return layer_width_ratio; }
	void set_side_falloff(real_t p_value);
	real_t get_side_falloff() const { return side_falloff; }
	void set_end_falloff(real_t p_value);
	real_t get_end_falloff() const { return end_falloff; }
	void set_side_factors(const Vector2 &p_value);
	Vector2 get_side_factors() const { return side_factors; }
	void set_layer_side_factors(const Vector2 &p_value);
	Vector2 get_layer_side_factors() const { return layer_side_factors; }
	void inherit_profile(const CrimsonLandscapeSplinePoint &p_source);
};

class CrimsonLandscapeSplineSegment : public Node {
	GDCLASS(CrimsonLandscapeSplineSegment, Node);

	NodePath start_path;
	NodePath end_path;
	StringName start_socket;
	StringName end_socket;
	Vector2 tangent_lengths;
	bool raise_terrain = true;
	bool lower_terrain = true;
	StringName paint_layer;
	TypedArray<CrimsonLandscapeSplineMesh> mesh_entries;
	int64_t mesh_seed = 0;
	bool mesh_collision = true;
	bool mesh_casts_shadow = true;
	ObjectID mesh_preview;

	void _mesh_entry_changed();

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	CrimsonLandscapeSplineSegment();
	void set_mesh_entries(const TypedArray<CrimsonLandscapeSplineMesh> &p_meshes);
	TypedArray<CrimsonLandscapeSplineMesh> get_mesh_entries() const { return mesh_entries; }
	void set_mesh_seed(int64_t p_seed);
	int64_t get_mesh_seed() const { return mesh_seed; }
	void set_mesh_collision(bool p_enabled);
	bool has_mesh_collision() const { return mesh_collision; }
	void set_mesh_casts_shadow(bool p_enabled);
	bool is_mesh_casting_shadow() const { return mesh_casts_shadow; }
	void clear_generated_meshes();
	void add_generated_mesh(const Ref<ArrayMesh> &p_mesh, const Vector3 &p_position);
	void set_start_path(const NodePath &p_path);
	NodePath get_start_path() const { return start_path; }
	void set_end_path(const NodePath &p_path);
	NodePath get_end_path() const { return end_path; }
	void set_start_socket(const StringName &p_socket);
	StringName get_start_socket() const { return start_socket; }
	void set_end_socket(const StringName &p_socket);
	StringName get_end_socket() const { return end_socket; }
	Transform3D get_connection_transform(int p_index) const;
	real_t get_connection_roll(int p_index) const;
	void set_tangent_lengths(const Vector2 &p_value);
	Vector2 get_tangent_lengths() const { return tangent_lengths; }
	void set_raise_terrain(bool p_value);
	bool is_raising_terrain() const { return raise_terrain; }
	void set_lower_terrain(bool p_value);
	bool is_lowering_terrain() const { return lower_terrain; }
	void set_paint_layer(const StringName &p_value);
	StringName get_paint_layer() const { return paint_layer; }
	CrimsonLandscapeSplinePoint *get_endpoint(int p_index) const;
	void inherit_profile(const CrimsonLandscapeSplineSegment &p_source);
};

class CrimsonLandscapeSpline : public Node3D {
	GDCLASS(CrimsonLandscapeSpline, Node3D);

	real_t resolution = 5.12;
	bool update_queued = false;
	ObjectID generated_mesh_root;
	void _flush_update();

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	CrimsonLandscapeSpline();
	struct Section {
		Vector3 center;
		Vector3 height_edges[4];
		Vector3 layer_edges[4];
		real_t end_alpha = 1.0;
	};

	void set_resolution(real_t p_value);
	real_t get_resolution() const { return resolution; }
	CrimsonLandscapeSplinePoint *add_control_point(const Vector3 &p_local_position);
	CrimsonLandscapeSplineSegment *connect_control_points(CrimsonLandscapeSplinePoint *p_start, CrimsonLandscapeSplinePoint *p_end);
	void orient_control_point(CrimsonLandscapeSplinePoint *p_point);
	TypedArray<CrimsonLandscapeSplinePoint> get_control_points() const;
	TypedArray<CrimsonLandscapeSplineSegment> get_segments() const;
	Vector<CrimsonLandscapeSplineSegment *> get_connections(const CrimsonLandscapeSplinePoint *p_point) const;
	PackedVector3Array sample_segment(const CrimsonLandscapeSplineSegment *p_segment) const;
	Vector<Section> evaluate_segment(const CrimsonLandscapeSplineSegment *p_segment) const;
	Vector<Section> evaluate_junction(const CrimsonLandscapeSplinePoint *p_point) const;
	bool get_segment_curve(const CrimsonLandscapeSplineSegment *p_segment, CrimsonLandscapeSplineCurve &r_curve) const;
	CrimsonTerrain *get_terrain() const;
	void queue_update();
	Node3D *get_generated_mesh_root();
#ifdef TOOLS_ENABLED
	void apply_to_terrain();
	CrimsonLandscapeSplinePoint *split_segment(CrimsonLandscapeSplineSegment *p_segment, const Vector3 &p_local_hit, CrimsonLandscapeSplineSegment **r_new_segment);
#endif
};
