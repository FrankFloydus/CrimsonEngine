#pragma once

#include "crimson_mountain_generator.h"

#include "core/math/rect2.h"

class SnowDrift : public CliffScree {
	GDCLASS(SnowDrift, CliffScree);

public:
	enum DriftSide {
		SIDE_AUTO,
		SIDE_RIGHT,
		SIDE_LEFT,
	};

private:
	struct FootprintTriangle {
		Vector2 origin;
		Vector2 edge_b;
		Vector2 edge_c;
		Vector3 transverse;
		Vector3 end_weight;
		Vector3 ground_height;
		Rect2 bounds;
		real_t inverse_area = 0;
	};
	struct FootprintNode {
		Rect2 bounds;
		int first = 0;
		int limit = 0;
		int right_child = -1;
	};

	bool retire_legacy_stroke = false;
	DriftSide drift_side = SIDE_AUTO;
	real_t width = 2.0;
	real_t depth = 0.48;
	real_t wind_direction = 0;
	real_t edge_softness = 0.50;
	Ref<Material> surface_material;
	Ref<Material> stock_material;
	Ref<Material> observed_surface_material;
	Vector<FootprintTriangle> footprint;
	Vector<FootprintNode> footprint_nodes;
	AABB footprint_bounds;

	void _append_footprint(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_c, const Vector3 &p_transverse, const Vector3 &p_end_weight);
	void _build_footprint_tree(int p_first, int p_limit);
	real_t _sample_footprint_node(int p_index, const Vector3 &p_local_point, real_t p_tolerance) const;
	void _observe_surface_material(const Ref<Material> &p_material);
	void _surface_material_changed();
	Ref<Material> _get_render_material();

protected:
	static void _bind_methods();
	bool _set(const StringName &p_name, const Variant &p_value);
	bool _get(const StringName &p_name, Variant &r_value) const;
	void _get_property_list(List<PropertyInfo> *p_list) const;
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_drift_side(DriftSide p_side);
	DriftSide get_drift_side() const { return drift_side; }
	void set_width(real_t p_width);
	real_t get_width() const { return width; }
	void set_depth(real_t p_depth);
	real_t get_depth() const { return depth; }
	void set_wind_direction(real_t p_direction);
	real_t get_wind_direction() const { return wind_direction; }
	void set_edge_softness(real_t p_softness);
	real_t get_edge_softness() const { return edge_softness; }
	static const char *get_stock_surface_material_path();
	void set_surface_material(const Ref<Material> &p_material);
	Ref<Material> get_surface_material();
	Ref<Material> get_custom_surface_material() const { return surface_material; }

	void refresh_mesh() override;
	real_t sample_footprint(const Vector3 &p_world_point) const;
	AABB get_footprint_bounds() const;
};

VARIANT_ENUM_CAST(SnowDrift::DriftSide);
