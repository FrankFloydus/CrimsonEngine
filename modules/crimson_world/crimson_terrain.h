/**************************************************************************/
/*  crimson_terrain.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include "crimson_water_immersion.h"
#include "crimson_water_profile.h"
#include "crimson_water_rain.h"
#include "crimson_water_ssr.h"
#include "crimson_water_wake.h"

#include "core/math/aabb.h"
#include "core/math/rect2i.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/variant/typed_array.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

class ArrayMesh;
class Camera3D;
class Image;
class MeshInstance3D;
class ReflectionProbe;

class CrimsonTerrain : public Node3D {
	GDCLASS(CrimsonTerrain, Node3D);

	static constexpr int MAX_CELL_PREVIEWS = 256;
	static constexpr int LARGE_TERRAIN_INITIAL_PREVIEWS = 128;

	Vector2i cell_count;
	Vector2i saved_cell_count;
	int cell_size = 125;
	String storage_path = "res://world/terrain";
	PackedFloat32Array heights;
	HashSet<Vector2i> dirty_cells;
	Dictionary paint_weights;
	Dictionary fine_paint_weights;
	Dictionary legacy_paint_weights;
#ifdef TOOLS_ENABLED
	HashSet<Vector2i> pending_fine_paint_previews;
#endif
	TypedArray<Material> paint_layer_materials;
	bool paint_palette_dirty = false;
	bool auto_material_enabled = false;
	Ref<Material> auto_rock_material;
	Ref<Material> auto_mud_material;
	Vector2 auto_slope_degrees = Vector2(30, 45);
	real_t auto_shore_height = 1.5;

	HashMap<Vector2i, MeshInstance3D *> preview_cells;
	mutable Ref<ShaderMaterial> preview_material;
	bool show_terrain_overview = false;
	bool water_enabled = false;
	bool water_scene_reflections = true;
	real_t water_level = -1.0;
	Ref<CrimsonWaterProfile> water_profile;
	Ref<Texture2D> water_flow_map;
	real_t water_flow_speed = 1.0;
	Vector2i water_origin_cell;
	MeshInstance3D *water_surface = nullptr;
	ReflectionProbe *water_reflection_probe = nullptr;
	Color water_reflection_sky_top;
	Color water_reflection_sky_horizon;
	Color water_reflection_sky_lower;
	Color water_reflection_captured_sky_top;
	Color water_reflection_captured_sky_horizon;
	Color water_reflection_captured_sky_lower;
	Vector3 water_reflection_key_direction;
	Color water_reflection_key_radiance;
	Vector3 water_solar_direction;
	Color water_solar_radiance;
	Vector3 water_reflection_captured_key_direction;
	Color water_reflection_captured_key_radiance;
	Color water_reflection_ambient;
	float water_reflection_ambient_energy = 0.0f;
	float water_reflection_fog_density = 0.0f;
	uint64_t water_reflection_next_update = 0;
	Color water_weather_tint = Color(1, 1, 1);
	real_t water_weather_rain = 0.0;
	CrimsonWaterRain water_rain_field;
	bool water_rain_field_visible = false;
	CrimsonWaterWake water_wake_field;
	ObjectID water_wake_source;
	Vector3 water_wake_last_contact;
	double water_wake_entry_cooldown = 0.0;
	bool water_wake_field_visible = false;
	CrimsonWaterImmersion water_immersion;
	CrimsonWaterSSR water_screen_reflections;
	Ref<Texture2D> water_ssr_raw;
	Ref<Texture2D> water_ssr_filtered;
	Transform3D water_ssr_camera;
	Vector2 water_ssr_projection_scale;
	bool water_ssr_enabled = false;
	Ref<Image> water_ground_heightfield;
	String water_ground_heightfield_path;
	Color water_underwater_haze;
	bool water_has_wet_view = false;
	StringName water_rendering_group;

	void _refresh_water_surface();
	void _update_water_profile_uniforms();
	void _update_water_flow_uniforms();
	Camera3D *_get_water_camera() const;
	void _update_water_reflection_probe();
	void _stop_water_reflection_updates();
	void _update_staged_water_reflections(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent);
	void _stop_staged_water_reflections();
	void _set_water_view_processing();
	void _update_water_view();
	void _update_water_rain(const Vector3 &p_eye, const Vector2 &p_extent);
	void _hide_water_rain();
	void _update_water_wake(const Vector3 &p_eye, const Vector2 &p_extent);
	void _hide_water_wake();
	void _update_water_immersion(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent);
	void _set_water_wet_view(bool p_enabled);
	bool _is_wet_near_point(const Vector3 &p_point, const Vector2 &p_extent);

#ifdef TOOLS_ENABLED
	Vector<uint32_t> ground_material_versions;
	Node3D *terrain_overview = nullptr;
	HashMap<Vector2i, MeshInstance3D *> overview_patches;
	HashSet<Vector2i> dirty_overview_patches;
	HashSet<Vector2i> hidden_overview_cells;
	Vector<Vector2i> brush_preview_cells;
	HashSet<Vector2i> editor_view_preview_cells;
	Rect2i editor_view_detail_region;
	bool overview_update_queued = false;

	void _update_editor_view_detail();
	void _set_editor_view_detail_region(const Rect2i &p_region);
	void _queue_overview_update(const Rect2i &p_cells);
	void _update_overview();
	void _clear_overview();
	void _rebuild_overview_patch(Vector2i p_patch);
	bool _raycast_overview(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_max_distance, Vector3 &r_hit) const;
	Vector<uint32_t> _get_ground_material_versions() const;
	void _on_ground_material_history_changed();
#endif

	int _sample_width() const;
	int _sample_depth() const;
	void _set_cell_count(Vector2i p_cell_count);
	void _set_cell_size(int p_cell_size);
	bool _has_height_data() const;
	bool _is_valid_cell(Vector2i p_cell) const;
	void _load_heightfield();
	void _mark_saved();
	void _update_changed_samples(Vector2i p_first, Vector2i p_last);
	void _refresh_changed_height_cell(Vector2i p_cell);
	void _mark_height_sample_cells(Vector2i p_sample, uint8_t *r_changed_cells) const;
	void _update_changed_height_cells(const uint8_t *p_changed_cells);
	static void _bind_terrain_paint_methods();
	void _load_paint_weights(const Ref<Image> &p_heightfield);
	void _clip_paint_weights();
	void _update_coarse_paint(const Rect2i &p_changed_samples);
	Ref<Image> _make_fine_paint_mask(Vector2i p_cell) const;
#ifdef TOOLS_ENABLED
	void _set_preview_cell_paint_material(Vector2i p_cell, MeshInstance3D *p_preview) const;
	void _update_fine_paint_previews();
	void _refresh_fine_paint_materials() const;
#endif
	void _collect_painted_cells(const Rect2i &p_samples, HashSet<Vector2i> &r_cells) const;
	void _update_painted_cells(const HashSet<Vector2i> &p_cells);
	void _set_paint_layer_textures(const TypedArray<Texture2D> &p_textures);
	TypedArray<Texture2D> _get_paint_layer_textures() const;
	void _set_paint_layer_materials(const TypedArray<Material> &p_materials);
	TypedArray<Material> _get_paint_layer_materials() const;
	void _set_auto_rule_material(Ref<Material> &r_material, const Ref<Material> &p_material);
	void _on_ground_material_resource_changed();
	void _refresh_ground_material();
	void _refresh_preview_cell(Vector2i p_cell);
	void _remove_cell_preview(Vector2i p_cell);
	Rect2i _get_brush_samples(const Vector2 &p_center, real_t p_radius, bool &r_single_sample) const;
	static real_t _height_brush_falloff(real_t p_distance, real_t p_falloff);
	void _apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff, bool p_flatten, real_t p_local_height);
	bool _get_extension_size(const Rect2i &p_region, Vector2i &r_count) const;
	const Ref<ShaderMaterial> &_get_ground_material() const;
	Ref<ArrayMesh> _make_tile_mesh(Vector2i p_cell) const;
	Error _save_distant_heightfield(const String &p_path) const;
	Error _save_terrain(bool p_distant_only);

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	static constexpr int MAX_CELLS_PER_AXIS = 48;
	static constexpr int SEGMENTS_PER_CELL = 64;
	static constexpr int DISTANT_SEGMENTS_PER_CELL = 8;
	static constexpr int PAINT_LAYER_COUNT = 4;
	static constexpr int PAINT_SEGMENTS_PER_CELL = 512;

	static void configure_fine_paint_material(const Ref<ShaderMaterial> &p_material, const Ref<Image> &p_mask, Vector2i p_cell, int p_cell_size);

	bool create_flat(Vector2i p_cell_count, int p_cell_size);
	bool can_extend_to_region(const Rect2i &p_region) const;
	Error extend_to_region(const Rect2i &p_region);
	void set_terrain_layout(Vector2i p_cell_count, const PackedFloat32Array &p_heights, const Rect2i &p_preview_region);
	AABB get_region_bounds(const Rect2i &p_region) const;
	Vector2i get_cell_count() const { return cell_count; }
	int get_cell_size() const { return cell_size; }
	bool has_terrain() const;
	bool has_unsaved_changes() const { return !dirty_cells.is_empty() || paint_palette_dirty; }

	PackedFloat32Array get_heights() const { return heights; }
	void set_heights(const PackedFloat32Array &p_heights);
	void apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount);
	void flatten_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height);
	void apply_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff);
	void flatten_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height, real_t p_falloff);
	void smooth_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff);
	void apply_mountain_ridge(const Vector<Vector3> &p_global_points, real_t p_width, real_t p_rise);
	Dictionary get_paint_weights() const;
	void set_paint_weights(const Dictionary &p_weights);
	void apply_paint_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_opacity, int p_layer);
	bool has_paint_at_cell(Vector2i p_cell) const;
	static Color get_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample);
	static Color get_filtered_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample, int p_radius, Vector2i p_sample_limit);
	Ref<Texture2D> get_paint_layer_texture(int p_layer) const;
	void set_paint_layer_texture(int p_layer, const Ref<Texture2D> &p_texture);
	Ref<Material> get_paint_layer_material(int p_layer) const;
	void set_paint_layer_material(int p_layer, const Ref<Material> &p_material);
	void configure_ground_material(const Ref<ShaderMaterial> &p_material) const;
	void set_auto_material_enabled(bool p_enabled);
	bool is_auto_material_enabled() const { return auto_material_enabled; }
	void set_auto_rock_material(const Ref<Material> &p_material);
	Ref<Material> get_auto_rock_material() const;
	void set_auto_mud_material(const Ref<Material> &p_material);
	Ref<Material> get_auto_mud_material() const;
	void set_auto_slope_degrees(Vector2 p_degrees);
	Vector2 get_auto_slope_degrees() const { return auto_slope_degrees; }
	void set_auto_shore_height(real_t p_height);
	real_t get_auto_shore_height() const { return auto_shore_height; }
	bool raycast_editor(const Vector3 &p_global_from, const Vector3 &p_global_dir, Vector3 &r_global_hit) const;
#ifdef TOOLS_ENABLED
	bool ensure_editor_brush_detail(const Vector3 &p_global_hit, real_t p_radius);
	Ref<Texture2D> get_paint_layer_preview_texture(int p_layer) const;
#endif

	void set_storage_path(const String &p_path) { storage_path = p_path; }
	String get_storage_path() const { return storage_path; }
	String get_cell_scene_path(Vector2i p_cell) const;
	String get_distant_heightfield_path() const;
	Error save_terrain();
	Error bake_distant_terrain();

	void set_cell_preview_visible(Vector2i p_cell, bool p_visible);
	bool is_cell_preview_visible(Vector2i p_cell) const;
	void set_show_terrain_overview(bool p_enabled);
	bool get_show_terrain_overview() const { return show_terrain_overview; }
	void set_water_enabled(bool p_enabled);
	bool get_water_enabled() const { return water_enabled; }
	void set_water_scene_reflections(bool p_enabled);
	bool get_water_scene_reflections() const { return water_scene_reflections; }
	void set_water_level(real_t p_level);
	real_t get_water_level() const { return water_level; }
	void set_water_profile(const Ref<CrimsonWaterProfile> &p_profile);
	Ref<CrimsonWaterProfile> get_water_profile() const { return water_profile; }
	void set_water_flow_map(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_water_flow_map() const { return water_flow_map; }
	void set_water_flow_speed(real_t p_speed);
	real_t get_water_flow_speed() const { return water_flow_speed; }
	void set_water_origin_cell(Vector2i p_origin);
	void set_water_reflection_sky(const Color &p_top, const Color &p_horizon, const Color &p_lower = Color());
	void set_water_reflection_key(const Vector3 &p_direction, const Color &p_radiance);
	void set_water_solar_light(const Vector3 &p_direction, const Color &p_radiance);
	void set_water_weather_tint(const Color &p_tint);
	void set_water_weather_rain(real_t p_intensity);
};
