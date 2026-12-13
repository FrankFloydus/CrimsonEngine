#pragma once

#include "crimson_water_profile.h"

#include "core/variant/typed_array.h"
#include "scene/3d/marker_3d.h"
#include "scene/resources/texture.h"

class RiverPoint;
class Terrain;
class ReflectionProbe;
class ShaderMaterial;

class River : public Node3D {
	GDCLASS(River, Node3D);

	PackedVector3Array points;
	PackedFloat32Array widths;
	PackedVector3Array legacy_points;
	PackedFloat32Array legacy_widths;
	bool use_point_nodes = false;
	bool setting_point_transforms = false;
	PackedInt32Array waterfall_segments;
	NodePath waterfall_effect_layout;
	NodePath authored_water;
	TypedArray<NodePath> rock_contacts;
	Ref<WaterProfile> water_profile;
	Ref<Texture2D> cascade_foam_texture;
	Ref<Texture2D> cascade_mist_atlas;
	Ref<ShaderMaterial> water_material;
	Vector<Ref<ShaderMaterial>> surface_materials;
	Vector<ObjectID> authored_surface_ids;
	Node3D *generated = nullptr;
	ReflectionProbe *reflection_probe = nullptr;
	Color captured_reflection_light;
	double reflection_check_cooldown = 0.0;
	bool reflection_capture_dirty = true;
	bool reflection_receivers_active = false;
	bool scene_reflections_supported = false;
	ObjectID weather_source;
	struct SurfaceWeather {
		Color tint = Color(1.0, 1.0, 1.0);
		real_t rain = 0.0;
		Vector3 solar_direction;
		Color solar_radiance = Color(0.0, 0.0, 0.0);
	};
	SurfaceWeather surface_weather;
	Vector3 surface_weather_wind;
	Vector3 terrain_weather_wind;
	Vector3 render_weather_wind;
	Vector2 weather_wind_phase;
	bool has_surface_weather_override = false;
	bool has_surface_weather_wind_override = false;
	real_t default_width = 8.0;
	real_t flow_speed = 1.4;
	real_t visibility_distance = 650.0;
	bool rebuild_pending = false;

	void _queue_rebuild();
	void _course_changed();
	void _rebuild();
	void _bind_authored_surfaces(Node3D *p_root);
	void _configure_surface_environment();
	void _update_profile();
	void _set_origin_offset(const Vector3 &p_offset);
	void _mark_reflection_dirty();
	void _set_reflection_receivers(bool p_enabled);
	void _update_reflection_probe();
	void _set_weather_source(Terrain *p_terrain);
	void _on_terrain_weather_changed(const StringName &p_parameter, const Variant &p_value);
	void _on_terrain_weather_wind_changed(const Vector3 &p_velocity);
	void _set_weather_parameter(const StringName &p_parameter, const Variant &p_value);
	void _apply_surface_weather_values();
	void _apply_surface_weather();
	void _advance_surface_weather_wind(double p_delta);
	void _apply_surface_weather_wind();
	real_t _width_at(int p_index) const;

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	static constexpr int MAX_CONTROL_POINTS = 256;
	static constexpr real_t MAX_SEGMENT_LENGTH = 6000.0;

	struct CourseSegment {
		Vector3 from;
		Vector3 to;
		Vector2 start_handle;
		Vector2 end_handle;
		real_t from_width = 0.0;
		real_t to_width = 0.0;
		int steps = 0;
		bool waterfall = false;

		Vector3 position_at(real_t p_progress) const;
		real_t width_at(real_t p_progress) const { return Math::lerp(from_width, to_width, p_progress); }
	};

	CourseSegment get_course_segment(int p_index) const;
	Dictionary sample_course(const Vector3 &p_global_point) const;
	void set_points(const PackedVector3Array &p_points);
	PackedVector3Array get_points() const { return points; }

	void set_widths(const PackedFloat32Array &p_widths);
	PackedFloat32Array get_widths() const { return widths; }

	void set_use_point_nodes(bool p_enabled);
	bool is_using_point_nodes() const { return use_point_nodes; }
	RiverPoint *get_point_edit_node(int p_index) const;
	Vector<RiverPoint *> get_point_edit_nodes() const;
	void point_nodes_changed();

	void set_waterfall_segments(const PackedInt32Array &p_segments);
	PackedInt32Array get_waterfall_segments() const { return waterfall_segments; }

	void set_waterfall_effect_layout(const NodePath &p_layout);
	NodePath get_waterfall_effect_layout() const { return waterfall_effect_layout; }

	void set_authored_water(const NodePath &p_path);
	NodePath get_authored_water() const { return authored_water; }

	void set_rock_contacts(const TypedArray<NodePath> &p_contacts);
	TypedArray<NodePath> get_rock_contacts() const { return rock_contacts; }

	void set_water_profile(const Ref<WaterProfile> &p_profile);
	Ref<WaterProfile> get_water_profile() const { return water_profile; }
	void set_surface_weather(const Color &p_tint, real_t p_rain, const Vector3 &p_solar_direction, const Color &p_solar_radiance);
	void set_surface_weather_wind(const Vector3 &p_velocity);
	void clear_surface_weather_override();

	void set_cascade_foam_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_cascade_foam_texture() const { return cascade_foam_texture; }
	void set_cascade_mist_atlas(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_cascade_mist_atlas() const { return cascade_mist_atlas; }

	void set_default_width(real_t p_width);
	real_t get_default_width() const { return default_width; }

	void set_flow_speed(real_t p_speed);
	real_t get_flow_speed() const { return flow_speed; }

	void set_visibility_distance(real_t p_distance);
	real_t get_visibility_distance() const { return visibility_distance; }
};

class RiverPoint : public Marker3D {
	GDCLASS(RiverPoint, Marker3D);

	real_t _get_scale_width() const;

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	static constexpr real_t MIN_SECTION_WIDTH = 0.5;

	RiverPoint();
	River *get_river() const;
	int get_point_index() const;
	real_t get_section_width() const;
	void set_section_width(real_t p_width);
};
