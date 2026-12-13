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

#include "crimson_foliage_renderer.h"
#include "crimson_foliage_type.h"
#include "crimson_terrain_auto_material.h"
#include "crimson_terrain_height_publication.h"
#include "crimson_water_immersion.h"
#include "crimson_water_profile.h"
#include "crimson_water_rain.h"
#include "crimson_water_ssr.h"
#include "crimson_water_wake.h"

#ifdef TOOLS_ENABLED
#include "crimson_foliage_mesh_query.h"
#include "core/templates/list.h"
#endif

#include "core/math/aabb.h"
#include "core/io/resource_uid.h"
#include "core/math/rect2i.h"
#include "core/templates/hash_map.h"
#include "core/templates/hash_set.h"
#include "core/variant/typed_array.h"
#include "crimson_terrain_height_layers.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/shader_include.h"
#include "scene/resources/texture.h"

#include <functional>
#include <memory>

class ArrayMesh;
class Camera3D;
class ConcavePolygonShape3D;
class FoliageAttachment;
class River;
class LandscapeSpline;
class CrimsonTerrainRegionSource;
#ifdef TOOLS_ENABLED
class SnowDrift;
class EditorNode;
#endif
class Image;
class MeshInstance3D;
class RandomPCG;
class ReflectionProbe;

#ifdef TOOLS_ENABLED
// A brush touching a grid corner can update four cells in one frame. Keep
// their CPU slope sources only while this partition has a live edit session.
class CrimsonTerrainLiveSlopes {
	struct Cell {
		Vector2i cell;
		Vector2i grid;
		int segments = 0;
		int cell_size = 0;
		PackedFloat32Array source;
		Ref<Image> mask;
	};
	static constexpr int CAPACITY = 4;
	Cell cells[CAPACITY];
	int next = 0;

public:
	Ref<Image> update(Vector2i p_cell, int p_segments, int p_cell_size, const PackedFloat32Array &p_heights, Vector2i p_grid);
};
#endif

class Terrain : public Node3D {
	GDCLASS(Terrain, Node3D);

#ifdef TOOLS_ENABLED
public:
	enum class LandscapeVisualizationMode {
		SURFACE,
		LAYER_DENSITY,
		LAYER_DEBUG,
		WIREFRAME,
		LAYER_USAGE,
		LOD,
		LAYER_CONTRIBUTION,
	};

	void set_landscape_visualization_mode(LandscapeVisualizationMode p_mode);
	void set_landscape_debug_layer(int p_channel, const StringName &p_layer);
	StringName get_landscape_debug_layer(int p_channel) const;
	void set_landscape_contribution_target(const StringName &p_layer, bool p_visibility);

	struct LandscapeEditorBrushSettings {
		int shape = SCULPT_BRUSH_CIRCLE;
		int falloff_curve = SCULPT_FALLOFF_SMOOTH;
		Ref<Texture2D> texture;
		int texture_channel = 0;
		bool auto_rotate = true;
		real_t rotation_degrees = 0.0;
		real_t pattern_scale = 0.5;
		Vector2 pattern_pan = Vector2(0.5, 0.5);
		bool pattern_world_space = false;
		Vector2 pattern_world_origin;
		real_t pattern_world_rotation_degrees = 0.0;
		bool pattern_world_centered = false;
		real_t pattern_world_repeat_m = 32.0;
		int component_size = 1;
		bool component_include_border = true;
	};

private:
	LandscapeEditorBrushSettings landscape_editor_brush;
	PackedByteArray landscape_editor_brush_texels;
	Vector2i landscape_editor_brush_texel_size;
	Ref<Texture2D> landscape_editor_preview_texture;
	Vector2 landscape_editor_texture_rotation = Vector2(1.0, 0.0);
	Vector2 landscape_editor_pattern_scale;
	Vector2 landscape_editor_pattern_bias;
	Vector2 landscape_editor_alpha_position;
	Vector2 landscape_editor_alpha_rotation = Vector2(1.0, 0.0);
	real_t landscape_editor_alpha_angle = 0.0;
	uint64_t landscape_editor_alpha_time_usec = 0;

	void _update_landscape_editor_brush_texture();
	bool _landscape_editor_uses_single_stamp() const;
	real_t _landscape_editor_local_radius(real_t p_world_radius) const;
	real_t _landscape_editor_stamp_weight(const Vector2 &p_sample, const Vector2 &p_center, real_t p_sample_radius, real_t p_falloff) const;
	bool _build_landscape_component_brush(const Vector3 &p_world_position, Rect2i &r_bounds, Vector<float> &r_weights, bool p_apply_region_mask, int p_segments) const;
#endif

	static constexpr int MAX_CELL_PREVIEWS = 256;
	static constexpr int LARGE_TERRAIN_INITIAL_PREVIEWS = 128;

	Vector2i cell_count;
	Vector2i saved_cell_count;
	// A dense heightfield shares border samples even when some components are absent.
	HashSet<Vector2i> inactive_terrain_components;
	TypedArray<Vector2i> selected_terrain_components;
	Dictionary landscape_component_levels;
	HashMap<Vector2i, ObjectID> standalone_component_instances;
	HashSet<ObjectID> standalone_level_anchors;
	bool standalone_levels_connected = false;
	bool standalone_levels_refresh_pending = false;
	int cell_size = 125;
	static constexpr const char *DEFAULT_STORAGE_PATH = "res://world/terrain";
	String storage_path = DEFAULT_STORAGE_PATH;
	PackedFloat32Array heights;
	int height_segments_per_cell = 64;
	Dictionary height_visibility;
	Dictionary visibility_base_vertices;
	Dictionary visibility_edit_vertices;
	Dictionary visibility_script_deltas;
	Dictionary visibility_composed_vertices;
	int sculpt_resolution = 128;
	// Zero follows height sampling for existing scenes. Explicit paint resolution is fixed at creation.
	int paint_resolution = 0;
	bool landscape_quad_diagonal = false;
	static constexpr int HEIGHT_UNDO_BLOCK = 32;
	Dictionary height_stroke_before;
	Dictionary height_erase_baseline;
	bool height_stroke_active = false;
	bool landscape_spline_layer_update_pending = false;
	bool landscape_spline_has_paint = false;
	bool height_stroke_editor_brush = false;
	bool height_stroke_combined = true;
#ifdef TOOLS_ENABLED
	struct FlattenHeightRevision {
		int64_t revision = 0;
		Dictionary previous_blocks;
	};
	List<FlattenHeightRevision> flatten_height_readbacks;
	Dictionary flatten_height_unsubmitted;
	CrimsonTerrainHeightPublication flatten_height_pages;
	Dictionary landscape_heightmap_layout;
	Vector2i flatten_height_size;
	int64_t flatten_height_next_revision = 0;
	int64_t flatten_height_awaiting_draw = 0;
	bool flatten_height_capturing = false;
	bool flatten_height_paged = false;
	bool flatten_height_layout_dirty = true;

	Rect2i _get_landscape_heightmap_bulk_cells() const;
	int _get_landscape_heightmap_components_per_page() const;
	void _clear_flatten_height_reference();
	void _capture_flatten_height_pages(const Rect2i &p_samples);
	Vector3i _flatten_height_page_for_sample(Vector2i p_sample) const;
	static void _submit_flatten_height_reference(ObjectID p_terrain, int64_t p_revision);
	static void _request_flatten_height_page(const Ref<IndependentBufferReadback> &p_readback);
	void _resolve_flatten_height_pages();
	void _stop_flatten_height_resolve();
	static void _request_flatten_height_reference(ObjectID p_terrain, int64_t p_revision);
	static void _flatten_height_readback_complete(const PackedByteArray &p_data, RID p_buffer, ObjectID p_terrain, int64_t p_revision);
	static void _defer_flatten_height_publication(ObjectID p_terrain, int64_t p_revision);
	static void _publish_flatten_height_reference(ObjectID p_terrain, int64_t p_revision);
	float _read_flatten_height_reference(Vector2i p_sample) const;
#endif
	CrimsonTerrainHeightLayers height_edit_layers;
	int64_t height_stroke_layer = 0;
	Dictionary pending_composite_before;
	bool height_edit_layers_dirty = false;
	bool height_edit_layers_combined = true;
	HashSet<Vector2i> dirty_cells;
	static constexpr int FOLIAGE_CHUNKS_PER_CELL = 8;
	TypedArray<FoliageType> foliage_types;
	Dictionary foliage_chunks;
	Dictionary foliage_mesh_receivers;
	Dictionary foliage_instance_transforms;
	int next_foliage_transform_id = 1;
	Dictionary foliage_stroke_before;
	HashSet<Vector2i> foliage_render_dirty;
	HashSet<Vector2i> foliage_render_force_update;
	HashSet<Vector2i> foliage_live_cells;
	HashMap<int, int64_t> foliage_type_counts;
	HashMap<NodePath, ObjectID> foliage_mesh_attachments;
	HashMap<NodePath, ObjectID> foliage_mesh_bound_nodes;
	HashSet<NodePath> foliage_mesh_dirty_receivers;
	HashSet<NodePath> foliage_mesh_force_update;
	CrimsonFoliageRenderer foliage_renderer;
	bool foliage_dirty = false;
	bool foliage_stroke_active = false;
	bool foliage_flush_queued = false;
	Dictionary paint_weights;
	Dictionary fine_paint_weights;
	Dictionary legacy_paint_weights;
	Dictionary paint_target_maps;
	// Persistent retouches share the sparse paint blocks and edit-layer history.
	// Keep them out of material palettes and legacy RGB projections.
	static StringName _generated_cut_key(const String &p_path);
	static bool _is_generated_cut(const StringName &p_key);
	bool _has_generated_cuts() const;
	void _refresh_generated_cuts(const Rect2i &p_area = Rect2i()) const;
	Ref<Resource> _generated_source() const;
	PackedFloat32Array _generated_weights_at(Vector2 p_cell_position) const;
	PackedStringArray imported_paint_target_keys;
	PackedStringArray deleted_paint_target_keys;
	Dictionary paint_edit_layer_maps;
	Dictionary paint_edit_layer_absolute;
	Dictionary paint_edit_layer_alpha;
	Dictionary paint_edit_layer_subtractive;
	int64_t paint_edit_layer_base = 0;
	Dictionary paint_spline_layer_targets;
	int64_t paint_spline_layer_id = 0;
	int paint_target_segments = 0;
	Dictionary paint_target_groups;
	Dictionary paint_component_allow_list;
	bool paint_target_state_dirty = false;
	Dictionary paint_target_materials;
	PackedStringArray named_paint_material_order;
	Dictionary paint_target_display;
#ifdef TOOLS_ENABLED
	HashSet<Vector2i> pending_fine_paint_previews;
	HashSet<Vector2i> pending_height_previews;
#endif
	TypedArray<Material> paint_layer_materials;
	Vector4 paint_layer_hardness;
	Dictionary named_paint_target_hardness;
	Dictionary paint_target_blend_modes;
	bool unassigned_ground_grid = false;
	Ref<TerrainAutoMaterial> auto_terrain_material;
	mutable Ref<RefCounted> automatic_surfaces;
#ifdef TOOLS_ENABLED
	// Render-only override. Not an authored palette entry or a sculpt checkpoint.
	String kit_profile_path;
	Ref<TerrainAutoMaterial> kit_profile_draft;
	Ref<RefCounted> kit_region_surfaces;
#endif
	bool paint_palette_dirty = false;
	bool auto_material_enabled = false;
	Ref<Material> auto_rock_material;
	Ref<Material> auto_mud_material;
	Ref<Material> auto_ground_cover_material;
	Vector2 auto_slope_degrees = Vector2(30, 45);
	bool auto_rock_elevation_enabled = false;
	Vector2 auto_rock_elevation = Vector2(14, 18);
	real_t auto_shore_height = 1.5;
	real_t auto_ground_cover_amount = 0.45;
	real_t auto_pattern_scale = 85.0;
	real_t auto_transition_breakup = 0.55;
	real_t auto_macro_variation = 0.28;
	Vector2 auto_far_blend = Vector2(42, 180);
	real_t auto_height_blend = 0.55;

	HashMap<Vector2i, MeshInstance3D *> preview_cells;
	mutable Ref<ShaderMaterial> preview_material;
	bool show_terrain_overview = false;
	bool water_enabled = false;
	bool water_scene_reflections = true;
	real_t water_level = -1.0;
	Ref<WaterProfile> water_profile;
	Ref<Texture2D> water_flow_map;
	real_t water_flow_speed = 1.0;
	Vector2i water_origin_cell;
	MeshInstance3D *water_surface = nullptr;
	ReflectionProbe *water_reflection_probe = nullptr;
	Vector2 water_reflection_anchor;
	bool water_reflection_anchor_valid = false;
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
	Vector3 water_weather_wind;
	Vector3 water_render_wind;
	Vector2 water_wind_phase;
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
	Ref<Texture2D> water_ssr_camera;
	double water_ssr_strength = 0.0;
	bool water_ssr_enabled = false;
	Ref<Image> water_ground_heightfield;
	String water_ground_heightfield_path;
	Color water_underwater_haze;
	bool water_has_wet_view = false;
	StringName water_rendering_group;

	void _refresh_water_surface();
	void _update_water_profile_uniforms();
	void _update_water_flow_uniforms();
	void _update_water_reflection_probe();
	Vector2 _get_water_reflection_anchor(const Vector2 &p_extent);
	void _stop_water_reflection_updates();
	void _update_staged_water_reflections(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent);
	void _stop_staged_water_reflections();
	void _set_water_view_processing();
	void _update_water_view();
	void _advance_water_wind(double p_delta);
	void _update_water_rain(const Vector3 &p_eye, const Vector2 &p_extent);
	void _hide_water_rain();
	void _update_water_wake(const Vector3 &p_eye, const Vector2 &p_extent);
	void _hide_water_wake();
	void _update_water_immersion(Camera3D *p_camera, const Transform3D &p_world_from_water, const Vector2 &p_extent);
	void _set_water_wet_view(bool p_enabled);
	Transform3D _get_water_transform() const;
	bool _is_wet_near_point(const Vector3 &p_point, const Vector2 &p_extent);

#ifdef TOOLS_ENABLED
	static constexpr int OVERVIEW_PATCH_CELLS = 8;
	LandscapeVisualizationMode landscape_visualization_mode = LandscapeVisualizationMode::SURFACE;
	StringName landscape_debug_layers[3];
	StringName landscape_contribution_target;
	int64_t landscape_contribution_layer = 0;
	bool landscape_contribution_visibility = false;
	Ref<Shader> landscape_color_visualization_shader;
	Ref<Shader> landscape_wire_visualization_shader;

	void _refresh_landscape_visualization(const Rect2i &p_components = Rect2i());
	void _refresh_landscape_contribution_height(int64_t p_layer, const Rect2i &p_height_samples = Rect2i());
	void _apply_landscape_visualization(MeshInstance3D *p_node, const Rect2i &p_area, int p_samples);
	void _sync_landscape_visualization_geometry(MeshInstance3D *p_node) const;
	Ref<Image> _make_landscape_visualization_image(const Rect2i &p_area, int p_samples) const;
	Ref<Image> _make_landscape_layer_usage_image(const Rect2i &p_area) const;
	Ref<Image> _make_landscape_contribution_image(const Rect2i &p_area, int p_samples) const;

	Vector<uint32_t> ground_material_versions;
	Node3D *terrain_overview = nullptr;
	HashMap<Vector2i, MeshInstance3D *> overview_patches;
	HashSet<Vector2i> dirty_overview_patches;
	// Explicitly unloaded in the editor. Camera and brush preview eviction leave this set alone.
	HashSet<Vector2i> hidden_overview_cells;
	HashSet<Vector2i> editor_hidden_level_cells;
	Vector<Vector2i> brush_preview_cells;
	HashSet<Vector2i> editor_view_preview_cells;
	Rect2i editor_view_detail_region;
	Rect2i editor_camera_detail_region;
	bool overview_update_queued = false;

	void _update_editor_view_detail();
	void _set_editor_view_detail_regions(const Rect2i &p_focus_region, const Rect2i &p_camera_region);
	bool _is_editor_view_detail_cell(Vector2i p_cell) const;
	void _queue_overview_update(const Rect2i &p_cells);
	void _update_overview();
	void _clear_overview();
	void _rebuild_overview_patch(Vector2i p_patch);
	int _get_overview_stitch_neighbors(Vector2i p_cell) const;
	bool _raycast_overview(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_max_distance, Vector3 &r_hit) const;
	Vector<uint32_t> _get_ground_material_versions() const;
	void _on_ground_material_history_changed();
#endif

	int _sample_width() const;
	int _sample_depth() const;
	PackedFloat32Array _conform_heights_to_resolution(const PackedFloat32Array &p_heights, Vector2i p_cell_count) const;
	int _paint_sample_width() const { return cell_count.x * SEGMENTS_PER_CELL + 1; }
	int _paint_sample_depth() const { return cell_count.y * SEGMENTS_PER_CELL + 1; }
	static PackedFloat32Array _refine_heightfield(const PackedFloat32Array &p_source, Vector2i p_count, int p_source_segments, int p_target_segments, bool p_landscape_diagonal);
	static void _bind_height_edit_methods();
	static void _bind_height_edit_layer_methods();
	void _capture_height_patch(const Rect2i &p_samples, bool p_layer_tool = false);
	Rect2i _height_layer_block_bounds(Vector2i p_block) const;
	int64_t _get_height_tool_layer() const;
	bool _height_tool_uses_combined_layers() const { return height_stroke_active ? height_stroke_combined : height_edit_layers_combined; }
	PackedFloat32Array _read_height_layer_tool_samples(const Rect2i &p_region, bool p_raw) const;
	void _start_height_stroke(bool p_editor_brush);
	void _apply_height_layer_tool_samples(const Rect2i &p_region, const Vector<float> &p_samples, bool p_raw, bool p_apply_region_mask);
	void _commit_legacy_height_layer_writes();
	bool _replace_composed_height_region(const Rect2i &p_region, const PackedFloat32Array &p_values, uint8_t *r_changed_cells);
	void _refresh_height_edit_layers();
	void _apply_height_edit_layer_patch(const Dictionary &p_patch);
	bool _can_change_height_edit_layers() const;
#ifdef TOOLS_ENABLED
	Error _build_height_layer_grid_state(Vector2i p_size, Vector2i p_offset, bool p_resample, bool p_taper, Dictionary &r_state, Rect2i p_source_bounds = Rect2i(), const CrimsonTerrainRegionSource *p_retile_source = nullptr) const;
#endif
	PackedFloat32Array _get_height_patch_block(Vector2i p_block) const;
	PackedFloat32Array _get_height_erase_baseline_block(Vector2i p_block) const { return height_erase_baseline.get(p_block, PackedFloat32Array()); }
	Color _get_coarse_paint_color(const Vector2 &p_sample) const;
	void _set_cell_count(Vector2i p_cell_count);
	void _set_cell_size(int p_cell_size);
	void _set_unassigned_ground_grid(bool p_enabled);
	bool _get_unassigned_ground_grid() const { return unassigned_ground_grid; }
	bool _has_height_data() const;
	bool _is_valid_cell(Vector2i p_cell) const;
	Error _load_heightfield(bool p_strict = false);
	static void _bind_height_visibility_methods();
	static void _bind_component_methods();
	void _undo_create_landscape();
	Error _pack_landscape_import_targets(const Vector2i &p_grid, const Dictionary &p_images, Dictionary &r_targets) const;
	bool _has_component_at_sample(Vector2i p_sample, int p_segments = 0) const;
	Dictionary _sanitize_height_visibility(const Dictionary &p_masks) const;
	bool _is_legacy_height_quad_hidden(Vector2i p_quad) const;
	void _load_height_visibility(const Ref<Image> &p_heightfield);
	void _write_height_visibility(const Ref<Image> &p_heightfield) const;
	void _apply_native_height_visibility(const Vector<Vector3> &p_points, real_t p_radius, bool p_hide, real_t p_falloff);
	Dictionary _compose_visibility_vertices(int64_t p_below_layer = 0) const;
	Dictionary _get_visibility_pre_script_vertices(int64_t p_id) const;
	void _deserialize_visibility_edit_layer_state(const Dictionary &p_state);
	bool _refresh_visibility_edit_layers();
	void _visibility_authoring_changed();
	void _write_region_visibility(int64_t p_layer, const Dictionary &p_authored, const Rect2i &p_region, const PackedByteArray &p_values);
	void _mark_saved();
	bool terrain_save_in_progress = false;
	void _update_changed_samples(Vector2i p_first, Vector2i p_last);
	void _refresh_changed_height_cell(Vector2i p_cell);
	void _mark_height_sample_cells(Vector2i p_sample, uint8_t *r_changed_cells) const;
	void _update_changed_height_cells(const uint8_t *p_changed_cells);
	static void _bind_foliage_methods();
	static void _bind_ground_cover_methods();
	bool _sample_foliage_surface(const Vector2 &p_local_xz, Vector3 &r_position, Vector3 &r_normal) const;
	real_t _sample_foliage_paint_layer(const Vector2 &p_local_xz, int p_layer) const;
	bool _is_foliage_site_allowed(const FoliageType &p_type, const Vector3 &p_point, const Vector3 &p_normal, uint32_t p_seed) const;
	Vector2i _foliage_chunk_at(const Vector2 &p_local_xz) const;
	real_t _foliage_chunk_size() const { return real_t(cell_size) / FOLIAGE_CHUNKS_PER_CELL; }
	void _update_foliage_count(const Dictionary &p_buckets, int p_direction);
	static Dictionary _sanitize_foliage_buckets(const Dictionary &p_buckets);
	void _replace_foliage_chunk(Vector2i p_chunk, const Dictionary &p_buckets);
	void _queue_foliage_chunk(Vector2i p_chunk);
	void _schedule_foliage_flush();
	void _flush_foliage_chunks();
	void _replace_foliage_mesh_chunk(const NodePath &p_path, Vector2i p_chunk, const Dictionary &p_buckets);
	void _apply_foliage_mesh_patch(const NodePath &p_path, const Dictionary &p_chunks);
	void _queue_foliage_mesh_receiver(const NodePath &p_path, bool p_force = false);
	void _flush_foliage_mesh_receivers();
	void _on_foliage_receiver_tree_changed();
	void _clear_foliage_mesh_attachments();
	FoliageAttachment *_get_foliage_mesh_attachment(const NodePath &p_path) const;
	MeshInstance3D *_resolve_foliage_mesh_receiver(const NodePath &p_path) const;
	Dictionary _get_saved_foliage_mesh_receivers() const;
	void _refresh_foliage_heights(Vector2i p_cell);
	void _on_foliage_type_changed(int p_index);
	Error _load_foliage();
	Error _write_foliage(const String &p_path, ResourceUID::ID p_uid) const;
	static void _bind_terrain_paint_methods();
	Error _load_paint_weights(const Ref<Image> &p_heightfield);
	void _clip_paint_weights();
	Dictionary _get_paint_target_state() const;
	Dictionary _get_named_paint_materials() const;
	void _set_named_paint_materials(const Dictionary &p_materials);
	PackedStringArray _get_named_paint_material_order() const { return named_paint_material_order; }
	void _set_named_paint_material_order(const PackedStringArray &p_order);
	PackedStringArray _get_imported_paint_target_keys() const { return imported_paint_target_keys; }
	void _set_imported_paint_target_keys(const PackedStringArray &p_keys);
	PackedStringArray _get_deleted_paint_target_keys() const { return deleted_paint_target_keys; }
	void _set_deleted_paint_target_keys(const PackedStringArray &p_keys);
	Dictionary _get_named_paint_target_hardness() const { return named_paint_target_hardness.duplicate(); }
	void _set_named_paint_target_hardness(const Dictionary &p_hardness);
	Dictionary _get_paint_target_blend_modes() const { return paint_target_blend_modes.duplicate(); }
	void _set_paint_target_blend_modes(const Dictionary &p_modes);
	StringName _paint_blend_group_key(const StringName &p_layer) const;
	void _refresh_paint_blend_projection();
	Dictionary _get_paint_edit_layer_state() const;
	bool _set_paint_edit_layer_state(const Dictionary &p_state);
	void _initialize_paint_edit_layers();
	void _remove_paint_edit_layer(int64_t p_id);
	void _refresh_paint_edit_layers(const Rect2i &p_region = Rect2i());
	PackedByteArray _compose_paint_layer_block(Vector2i p_block, const StringName &p_target, int64_t p_before_layer, const Array &p_layers) const;
#ifdef TOOLS_ENABLED
	Error _retile_paint_edit_layer_state(Vector2i p_count, Vector2 p_offset, real_t p_ratio, int p_target_segments, Dictionary &r_state, Rect2i p_source_area = Rect2i(), bool p_resample = false, const CrimsonTerrainRegionSource *p_retile_source = nullptr) const;
#endif
	real_t _sample_active_paint_edit_layer(const StringName &p_target, Vector2 p_cell_position) const;
	Ref<Image> _get_paint_target_image(const StringName &p_layer, bool p_active_layer) const;
	bool _is_paint_edit_layer_editable(int64_t p_id) const;
	bool _paint_sample_in_loaded_component(Vector2i p_sample, int p_density, bool p_loaded_only) const;
	bool _validate_paint_target_state(const Dictionary &p_state, Dictionary &r_maps, int &r_segments, Dictionary &r_groups, Dictionary &r_allow_list) const;
	void _write_paint_target_state(const Ref<Image> &p_heightfield) const;
	void _clip_paint_target_maps();
	void _ensure_paint_target_grid();
	real_t _sample_legacy_paint_target(const Vector2 &p_cell_position, int p_layer) const;
	real_t _sample_paint_target(const StringName &p_layer, const Vector2 &p_cell_position) const;
	StringName _editor_paint_target_key(int p_layer) const;
	bool _paint_targets_intersect(const Rect2 &p_cell_region) const;
	Color _project_paint_targets(const Vector2 &p_cell_position) const;
	Color _project_paint_targets(const Vector2i &p_fine_sample) const;
	Vector2i _paint_target_size() const { return cell_count * get_paint_segments_per_cell() + Vector2i(1, 1); }
	void _refresh_paint_target_cells(const Rect2i &p_target_region, bool p_composite_current = false);
	Rect2i _edit_paint_target(const StringName &p_layer, const Rect2i &p_height_region, const std::function<uint8_t(const Vector2i &, uint8_t)> &p_operation);
	Rect2i _edit_paint_samples(const StringName &p_layer, const Rect2i &p_target_region, const std::function<uint8_t(const Vector2i &, uint8_t)> &p_operation, bool p_allocated_only = false);
#ifdef TOOLS_ENABLED
	struct PaintStrokeSample {
		float coverage = 0.0f;
		uint8_t original = 0;
	};
	HashMap<StringName, HashMap<Vector2i, PaintStrokeSample>> paint_stroke_originals;
	real_t paint_stroke_gamma = 2.2;
	bool paint_stroke_startup_slowdown = false;
	bool editor_paint_stroke_active = false;

	void apply_editor_paint_operation(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, int p_layer,
			const std::function<uint8_t(const Vector2i &, uint8_t, float)> &p_operation, int p_restriction = 0, int p_max_layers = 0);
	bool _paint_component_has_target(const StringName &p_layer, Vector2i p_cell, bool p_composed = false) const;
	bool _paint_target_can_edit_component(const StringName &p_layer, Vector2i p_cell, int p_restriction, int p_max_layers) const;
	bool _paint_target_within_component_limit(const StringName &p_layer, Vector2i p_cell, int p_max_layers, bool p_composed, bool p_visibility = false) const;
	HashSet<Vector2i> _landscape_paint_overlapped_components(const Vector<Vector3> &p_points, real_t p_radius, bool p_preview) const;
	static bool _filter_landscape_editor_detail(const Rect2i &p_region, const float *p_source, int p_source_stride, real_t p_detail_scale, Vector<float> &r_filtered);
#endif
	void _update_coarse_paint(const Rect2i &p_changed_samples);
	void _apply_paint_brushes(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_falloff, int p_layer, bool p_inverted, bool p_use_target_value, real_t p_target_value, bool p_editor, real_t p_pressure);
	void _refresh_edited_paint_samples(const Rect2i &p_changed_samples);
	void _copy_region_paint(const Rect2i &p_region, Dictionary &r_clip) const;
	struct RegionPasteBrush {
		Rect2i bounds;
		Vector<float> weights;

		real_t get_weight(Vector2i p_sample) const;
		real_t interpolate_weight(Vector2 p_sample) const;
	};
	real_t _region_paste_weight(const Vector2 &p_offset, const Vector2 &p_half_extent, real_t p_edge) const;
	bool _paste_region_paint(const Dictionary &p_clip, Vector2 p_center, real_t p_angle, real_t p_strength, real_t p_edge, const Vector2 &p_planar_scale, const RegionPasteBrush *p_brush);
	bool _paste_independent_region_paint(const Dictionary &p_clip, Vector2 p_center, real_t p_angle, real_t p_strength, real_t p_edge, Vector2 p_planar_scale, const RegionPasteBrush *p_brush);
	bool _paste_height_region(Vector3 p_global_center, const Dictionary &p_clip, real_t p_strength, real_t p_rotation_degrees, real_t p_edge_feather, int p_mode, bool p_include_paint, const Vector3 &p_scale, bool p_gizmo, const RegionPasteBrush *p_brush = nullptr);
	bool _mirror_region_paint(const Rect2i &p_region, int p_direction, int p_smoothing, int p_plane_twice);
	bool _mirror_height_region_at(const Rect2i &p_region, int p_direction, int p_smoothing, bool p_include_paint, int p_plane_twice);
	Ref<Image> _make_fine_paint_mask(Vector2i p_cell, bool p_live_upload = false) const;
	Ref<Image> _stitch_partition_paint(Vector2i p_cell, Ref<Image> p_mask) const;
#ifdef TOOLS_ENABLED
	void _set_preview_cell_ground_material(Vector2i p_cell, MeshInstance3D *p_preview, bool p_update_slope) const;
	void _update_fine_paint_previews();
	void _update_height_previews();
	void _refresh_fine_paint_materials() const;
#endif
	void _collect_painted_cells(const Rect2i &p_samples, HashSet<Vector2i> &r_cells) const;
	void _update_painted_cells(const HashSet<Vector2i> &p_cells);
	void _set_paint_layer_textures(const TypedArray<Texture2D> &p_textures);
	TypedArray<Texture2D> _get_paint_layer_textures() const;
	void _set_paint_layer_materials(const TypedArray<Material> &p_materials);
	TypedArray<Material> _get_paint_layer_materials() const;
	void _set_auto_rule_material(Ref<Material> &r_material, const Ref<Material> &p_material);
	void _set_auto_ground_parameter(real_t &r_value, real_t p_value, real_t p_min, real_t p_max);
	void _on_ground_material_resource_changed();
	void _on_auto_terrain_material_changed();
	void _update_ground_material_resources(bool p_refresh);
	void _refresh_ground_material();
	bool _uses_generated_paint(const Ref<ShaderMaterial> &p_ground) const;
	void _refresh_preview_cell(Vector2i p_cell);
	void _remove_cell_preview(Vector2i p_cell);
	Rect2i _get_brush_samples(const Vector2 &p_center, real_t p_radius, bool &r_single_sample) const;
	static real_t _height_brush_falloff(real_t p_distance, real_t p_falloff);
	struct AdvancedSculptBrush;
	struct LandscapeErosionPatch;
	static void _bind_advanced_sculpt_methods();
	bool _prepare_advanced_sculpt_brush(Vector3 p_hit, real_t p_radius, real_t p_falloff, AdvancedSculptBrush &r_brush) const;
	void _apply_advanced_sculpt_samples(const Rect2i &p_region, const Vector<float> &p_samples, bool p_apply_region_mask = true);
	Vector2i _partition_sample_offset(int p_pitch) const;
	void _apply_height_ramp_profile(Vector3 p_global_from, Vector3 p_global_to, real_t p_width, real_t p_side_falloff, real_t p_strength, bool p_landscape_profile);
	Rect2 height_sculpt_region_mask;
	Dictionary height_region_selection;
	real_t height_region_selection_step = 0.0;
	bool height_sculpt_region_enabled = true;
	bool height_sculpt_region_inverted = true;
	int sculpt_falloff_curve = SCULPT_FALLOFF_SMOOTH;
	int sculpt_brush_shape = SCULPT_BRUSH_CIRCLE;
	Ref<Texture2D> sculpt_brush_texture;
	PackedByteArray sculpt_brush_samples;
	Vector2i sculpt_brush_texture_size;
	Vector2 sculpt_brush_aspect = Vector2(1, 1);
	Vector2 sculpt_brush_rotation = Vector2(1, 0);
	real_t sculpt_brush_angle = 0.0;
	real_t sculpt_brush_pattern_size = 20.0;
	static void _bind_region_sculpt_methods();
	Rect2i _height_samples_in_rect(const Rect2 &p_local_meters) const;
	bool _is_height_sculpt_sample_allowed(Vector2i p_sample) const;
	bool _is_height_sculpt_position_allowed(Vector2 p_position) const;
	real_t _height_region_sample_weight(Vector2i p_sample) const;
	real_t _height_region_position_weight(Vector2 p_position) const;
	void _apply_height_visibility_disks(const Vector<Vector3> &p_points, real_t p_radius, bool p_hide, bool p_editor, real_t p_falloff);
	real_t _sculpt_brush_falloff(real_t p_distance, real_t p_falloff) const;
	real_t _sculpt_brush_sample_weight(const Vector2 &p_offset, Vector2i p_sample, real_t p_sample_radius, real_t p_falloff) const;
#ifdef TOOLS_ENABLED
	bool _build_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, Rect2i &r_bounds, Vector<float> &r_weights, bool p_apply_region_mask = true, bool p_sweep_circle = false, int p_segments = 0) const;
#endif
	void _apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff, bool p_flatten, real_t p_local_height);
	bool _get_extension_size(const Rect2i &p_region, Vector2i &r_count) const;
#ifdef TOOLS_ENABLED
	Dictionary _landscape_retile_snapshot() const;
	Error _retile_paint_weights(Vector2i p_count, Vector2 p_offset, real_t p_ratio, int p_target_segments, Dictionary &r_paint, Rect2i p_source_area = Rect2i(), bool p_resample = false, const CrimsonTerrainRegionSource *p_retile_source = nullptr) const;
	Dictionary _retile_foliage(Vector2i p_count, int p_cell_size, Vector2 p_offset, real_t p_grid_scale = 1.0) const;
	void _retile_visibility(Vector2i p_count, real_t p_component_ratio, Vector2 p_offset, const Rect2i &p_source_area, Dictionary &r_visibility, TypedArray<Vector2i> &r_inactive) const;
#endif
	const Ref<ShaderMaterial> &_get_ground_material() const;
	Ref<ArrayMesh> _make_tile_mesh(Vector2i p_cell, bool p_collision = false) const;
	void _attach_standalone_terrain();
	void _detach_standalone_terrain_levels();
	void _start_standalone_level_tracking();
	void _queue_standalone_level_refresh();
	void _refresh_standalone_terrain_levels();
	void _update_standalone_level_anchors(HashSet<ObjectID> p_anchors);
#ifdef TOOLS_ENABLED
	void _refresh_editor_terrain_levels();
#endif
	Node3D *_instantiate_standalone_component(Vector2i p_cell);
	static void _bind_landscape_component_level_methods();
	void configure_visual_lod(const Ref<ShaderMaterial> &p_material, const Ref<Mesh> &p_mesh, Vector2i p_cell) const;
	void _refresh_preview_visual_lod_neighbors(Vector2i p_cell, const Ref<ShaderMaterial> &p_material) const;
	void _refresh_visual_lod_visibility() const;
	void _write_streaming_visual_lod(const Ref<Image> &p_image) const;
	Ref<Image> _make_auto_slope_mask(Vector2i p_cell) const;
	Error _make_auto_slope_edges(PackedByteArray &r_horizontal, PackedByteArray &r_vertical) const;
	int _get_auto_slope_sample_radius() const;
	Error _save_distant_heightfield(const String &p_path, ResourceUID::ID p_uid) const;
	enum SavedTerrainData {
		SAVED_TERRAIN_GROUND = 1,
		SAVED_TERRAIN_HEIGHTFIELD = 2,
		SAVED_TERRAIN_FOLIAGE = 4,
		SAVED_TERRAIN_DISTANT = 8,
	};
	struct TerrainSceneSave {
		bool copy = false;
		int saved_data = 0;
		std::function<bool(bool)> finish;
		std::function<Error()> validate_publication;
	};
	Error _save_terrain(bool p_distant_only, bool p_foliage_only = false, TerrainSceneSave *r_scene_save = nullptr);
	void _apply_terrain_save_result(int p_saved_data);
#ifdef TOOLS_ENABLED
	struct SculptPatch {
		Dictionary height;
		Dictionary foliage;
		// NIL means unchanged. An empty dictionary restores the first unpainted surface.
		Variant paint;
		Variant visibility;
		Variant selection;
		Dictionary palette;
		Dictionary layers;

		void remember(const SculptPatch &p_previous) {
			height.merge(p_previous.height);
			foliage.merge(p_previous.foliage);
			if (paint.get_type() == Variant::NIL) {
				paint = p_previous.paint;
			}
			if (visibility.get_type() == Variant::NIL) {
				visibility = p_previous.visibility;
			}
			if (selection.get_type() == Variant::NIL) {
				selection = p_previous.selection;
			}
		}
	};
	struct SculptStroke {
		SculptPatch before;
		SculptPatch after;
	};
	struct SculptSession {
		String scene;
		String storage;
		Dictionary hashes;
		String revision;
		Vector<SculptStroke> history;
		CrimsonTerrainLiveSlopes live_slopes;
		int cursor = 0;
		int published = 0;
		SculptPatch baseline;
		// Deltas on either side of a stack or palette change can refer to
		// different layers. Keep the sparse baseline within each interval.
		Vector<SculptPatch> checkpoints;
		bool palette_changed = false;
		void remember(const SculptPatch &p_before) {
			if (p_before.palette.is_empty() && p_before.layers.is_empty()) {
				baseline.remember(p_before);
				return;
			}
			checkpoints.push_back(baseline);
			checkpoints.push_back(p_before);
			baseline = SculptPatch();
			palette_changed |= !p_before.palette.is_empty();
		}
		void reset_baseline() {
			baseline = SculptPatch();
			checkpoints.clear();
			palette_changed = false;
		}
		Vector3 last_hit;
		real_t radius = 0;
		real_t strength = 0;
		real_t falloff = 0.5;
		real_t opacity = 1.0;
		Dictionary paint_before;
		// Authored weights at press (or the last Shift transition). Separate
		// from the undo snapshot, which always spans the whole gesture.
		Dictionary paint_pass_sources;
		bool paint_pass_inverted = false;
		int paint_slot = -1;
		String paint_path;
		StringName cut_key;
		HashSet<StringName> edited_cuts;
		bool cover_base = false;
		Dictionary stroke_palette;
		bool paint_changed = false;
		StringName tool;
		Dictionary settings;
		Vector<Vector3> path;
		Dictionary mask_before;
		real_t anchor = 0;
		bool texture_stroke = false;
		bool auxiliary_active = false;
		Rect2i partition_samples;
		bool edges_finished = false;
		double sample_ms = 0;
		double bake_ms = 0;
		int baked_cells = 0;
	};
	std::unique_ptr<SculptSession> sculpt_session;
	bool _sample_terrain_brush(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius, real_t p_strength, bool p_invert, real_t p_delta, bool p_begin, const StringName &p_target, real_t p_falloff, real_t p_opacity, const StringName &p_tool, const Dictionary &p_settings);
	void _restore_sculpt_patch(const SculptPatch &p_patch);
	void _apply_deferred_sculpt_tool();
	void _finish_partition_edges();
	void _copy_partition_edge(const Terrain &p_source, const Rect2i &p_area, Vector2i p_source_delta);
	Dictionary _sculpt_status(const String &p_error = String()) const;
	String _save_sculpt_session();
	Dictionary capture_kit_palette() const;
	void restore_kit_palette(const Dictionary &p_state);
	String edit_kit_palette(const Dictionary &p_request);
	Dictionary capture_kit_layers() const;
	void restore_kit_layers(const Dictionary &p_state);
	String edit_kit_layers(const Dictionary &p_request);
	bool _needs_terrain_storage() const;
	Error _save_terrain_to_new_storage(bool p_foliage_only);
	Error _prepare_editor_scene_save(EditorNode &p_editor);
#endif

protected:
	static void _bind_methods();
	void _notification(int p_what);
	void _validate_property(PropertyInfo &p_property) const;

public:
	static constexpr int MAX_CELLS_PER_AXIS = 48;
	static constexpr int SEGMENTS_PER_CELL = 64;
	static constexpr int LEGACY_MAX_HEIGHT_SEGMENTS_PER_CELL = SEGMENTS_PER_CELL * 4;
	static constexpr int MAX_HEIGHT_SEGMENTS_PER_CELL = 510;
	static constexpr int DISTANT_SEGMENTS_PER_CELL = 8;
	static constexpr int PAINT_LAYER_COUNT = 4;
	static constexpr int PAINT_SEGMENTS_PER_CELL = 512;
	static constexpr int MAX_PAINT_SEGMENTS_PER_CELL = 2048;

	enum FoliageBrushMode {
		FOLIAGE_PAINT,
		FOLIAGE_ERASE,
		FOLIAGE_SINGLE,
		FOLIAGE_REAPPLY,
		FOLIAGE_FILL,
	};

	struct FoliageBrushDensity {
		real_t paint = 1.0;
		real_t erase = 0.0;

		int paint_target(real_t p_type_density, real_t p_area, RandomPCG &r_random) const;
		int erase_count(real_t p_type_density, real_t p_area, int p_existing, real_t p_pressure) const;
		static int paint_count(int p_target, int p_sampled, int p_valid, int p_existing, real_t p_pressure);
	};

	static void configure_fine_paint_material(const Ref<ShaderMaterial> &p_material, const Ref<Image> &p_mask, Vector2i p_cell, int p_cell_size);
	static bool is_supported_height_resolution(int64_t p_segments);
	static bool can_refine_height_resolution(int p_from, int p_to);

	bool create_flat(Vector2i p_cell_count, int p_cell_size, int p_height_segments = SEGMENTS_PER_CELL);
	bool create_landscape_from_data(Vector2i p_cell_count, int p_cell_size, int p_height_segments, const PackedFloat32Array &p_heights, const Dictionary &p_weights, bool p_create_edit_layer = false);
	bool has_terrain_component(Vector2i p_cell) const;
	Dictionary get_landscape_component_levels() const { return landscape_component_levels.duplicate(); }
	void set_landscape_component_levels(const Dictionary &p_levels);
#ifdef TOOLS_ENABLED
	Dictionary get_landscape_heightmap_layout() const { return landscape_heightmap_layout.duplicate(true); }
	void set_landscape_heightmap_layout(const Dictionary &p_layout);
	Dictionary build_shifted_landscape_heightmap_layout(Vector2i p_shift) const;
	Dictionary build_moved_landscape_heightmap_layout(const TypedArray<Vector2i> &p_cells) const;
	void separate_landscape_component_heightmaps(const TypedArray<Vector2i> &p_cells);
#endif
	void fill_new_component_heights(const Rect2i &p_area, Vector2i p_previous_count, const TypedArray<Vector2i> &p_previous_gaps, const PackedFloat32Array &p_previous_heights);
	void clear_new_terrain_component_paint(const Rect2i &p_area, Vector2i p_previous_count, const TypedArray<Vector2i> &p_previous_gaps);
	Error build_component_expansion(const Rect2i &p_bounds, Dictionary &r_before, Dictionary &r_with_gaps) const;
	TypedArray<Vector2i> get_inactive_terrain_components() const;
	void set_inactive_terrain_components(const TypedArray<Vector2i> &p_cells);
	TypedArray<Vector2i> get_selected_terrain_components() const { return selected_terrain_components.duplicate(); }
	void set_selected_terrain_components(const TypedArray<Vector2i> &p_cells);
	bool can_extend_to_region(const Rect2i &p_region) const;
	Error extend_to_region(const Rect2i &p_region);
	void set_terrain_layout(Vector2i p_cell_count, const PackedFloat32Array &p_heights, const Rect2i &p_preview_region, const Dictionary &p_layers = Dictionary());
	AABB get_region_bounds(const Rect2i &p_region) const;
	Vector2i get_cell_count() const { return cell_count; }
	int get_cell_size() const { return cell_size; }
	bool has_terrain() const;
	bool has_unsaved_changes() const { return !dirty_cells.is_empty() || paint_palette_dirty || paint_target_state_dirty || foliage_dirty || height_edit_layers_dirty; }

	void set_foliage_types(const TypedArray<FoliageType> &p_types);
	TypedArray<FoliageType> get_foliage_types() const;
	int64_t get_foliage_instance_count(int p_type_index) const;
	void begin_foliage_stroke();
	void end_foliage_stroke(Dictionary &r_before, Dictionary &r_after);
	Dictionary finish_foliage_stroke();
	void apply_foliage_patch(const Dictionary &p_patch);
	int apply_foliage_brush(const Vector3 &p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed);
	int apply_ground_cover_patch(const Vector3 &p_global_hit, real_t p_radius, const Dictionary &p_recipe, uint32_t p_seed);
	static real_t get_ground_cover_radius_scale(real_t p_angle, real_t p_irregularity, uint32_t p_seed);
	bool is_ground_cover_patch_blocked(const Vector3 &p_global_hit, real_t p_radius) const;
	Dictionary sample_foliage_ground(Vector2 p_local_xz) const;
	bool sample_foliage_surface(const Vector2 &p_local_xz, Vector3 &r_position, Vector3 &r_normal) const { return _sample_foliage_surface(p_local_xz, r_position, r_normal); }
	Dictionary get_foliage_chunks() const;
	Dictionary get_foliage_chunk(Vector2i p_chunk) const;
	Dictionary get_foliage_mesh_receivers() const;
	const Dictionary &get_foliage_instance_transforms() const { return foliage_instance_transforms; }
#ifdef TOOLS_ENABLED
	int allocate_foliage_transform_id();
	void create_foliage_drag_preview(const NodePath &p_receiver, const CrimsonFoliageRenderer::EditorSelectionChunks &p_selection,
			Node3D &p_group, LocalVector<CrimsonFoliageRenderer::DragPreviewBatch> &r_batches) const;
#endif
	Dictionary get_foliage_mesh_chunk(const NodePath &p_path, Vector2i p_chunk) const;
	NodePath get_foliage_mesh_receiver_path(ObjectID p_receiver) const;
#ifdef TOOLS_ENABLED
	int apply_foliage_editor_brush(const Vector3 &p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed, real_t p_paint_density, real_t p_erase_density);
	int apply_foliage_mesh_brush(CrimsonFoliageMeshQuery &p_query, const CrimsonFoliageMeshQuery::Hit &p_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed, const FoliageBrushDensity *p_density = nullptr);
	void clear_deleted_component_foliage(const TypedArray<Vector2i> &p_cells, Dictionary &r_before);
#endif
	real_t get_foliage_chunk_size() const { return _foliage_chunk_size(); }
	void set_foliage_chunks(const Dictionary &p_chunks);
	Dictionary get_foliage_statistics() const;
	Error save_foliage();
	void set_foliage_cell_live(Vector2i p_cell, bool p_live);
	void set_foliage_origin_offset(const Vector3 &p_offset);

	PackedFloat32Array get_heights() const { return heights; }
	int get_height_segments_per_cell() const { return height_segments_per_cell; }
#ifdef TOOLS_ENABLED
	void replace_landscape_sampling(int p_segments, int p_editor_segments, const PackedFloat32Array &p_heights, const Dictionary &p_layers = Dictionary(), const Dictionary &p_visibility = Dictionary(), const Dictionary &p_paint = Dictionary());
	Error build_landscape_resample_layers(int p_segments, Dictionary &r_state) const;
	Error build_landscape_resample_paint(int p_segments, Dictionary &r_state) const;
	Rect2i get_landscape_resize_bounds() const;
	bool get_landscape_retile_grid(int p_segments, bool p_expand, Vector2i &r_count, real_t &r_component_width, bool p_resample = false) const;
	Error build_landscape_retile(int p_segments, bool p_expand, Dictionary &r_before, Dictionary &r_after, bool p_resample = false) const;
	void apply_landscape_retile(const Dictionary &p_state);
#endif
	int get_sculpt_resolution() const { return !_has_height_data() || can_refine_height_resolution(height_segments_per_cell, sculpt_resolution) ? sculpt_resolution : height_segments_per_cell; }
	void set_sculpt_resolution(int p_segments);
	void set_paint_resolution(int p_segments);
	int get_paint_resolution() const { return paint_resolution; }
	int get_paint_segments_per_cell() const { return paint_resolution > 0 ? paint_resolution : height_segments_per_cell; }
	void prepare_height_edit();
	void begin_height_stroke(bool p_editor_brush = false);
	void end_height_stroke(Dictionary &r_before, Dictionary &r_after);
	Dictionary finish_height_stroke();
	void apply_height_patch(const Dictionary &p_patch);
	bool enable_height_edit_layers();
	bool can_edit_active_height_edit_layer() const;
#ifdef TOOLS_ENABLED
	PackedFloat32Array get_heightmap_import_samples() const;
	void import_height_edit_layer_samples(const PackedFloat32Array &p_samples, Dictionary &r_before, Dictionary &r_after);
#endif
	Array get_height_edit_layers() const { return height_edit_layers.get_layers(); }
	Dictionary get_height_edit_layer_state() const;
	bool set_height_edit_layer_state(const Dictionary &p_state);
	int64_t get_active_height_edit_layer() const { return height_edit_layers.get_selected_layer(); }
	int64_t add_height_edit_layer(const String &p_name, int p_blend_mode = CrimsonTerrainHeightLayers::ADDITIVE);
	bool remove_height_edit_layer(int64_t p_id);
	bool move_height_edit_layer(int64_t p_id, int p_destination);
	bool select_height_edit_layer(int64_t p_id);
	bool rename_height_edit_layer(int64_t p_id, const String &p_name);
	bool set_height_edit_layer_alpha(int64_t p_id, float p_alpha);
	bool set_height_edit_layer_visible(int64_t p_id, bool p_visible);
	bool set_height_edit_layer_locked(int64_t p_id, bool p_locked);
	void set_height_edit_layers_combined(bool p_enabled);
	bool get_height_edit_layers_combined() const { return height_edit_layers_combined; }
	PackedFloat32Array get_height_edit_layer_input(int64_t p_id) const;
	Error write_height_edit_layer_surface(int64_t p_id, const PackedFloat32Array &p_absolute_surface);
	int64_t get_landscape_spline_height_layer() const { return height_edit_layers.get_layer_by_blend(CrimsonTerrainHeightLayers::LEGACY_ALPHA_BLEND); }
	Error write_height_edit_layer_alpha_blocks(int64_t p_id, const Dictionary &p_blocks);
	bool raycast_height_editor(const Vector3 &p_global_from, const Vector3 &p_global_dir, Vector3 &r_global_hit, bool p_through_holes = false) const;
#ifdef TOOLS_ENABLED
	bool raycast_landscape_editor_brush(const Vector3 &p_global_from, const Vector3 &p_global_dir, real_t p_world_brush_radius, Vector3 &r_global_hit, bool p_through_holes = false) const;
#endif
	void set_heights(const PackedFloat32Array &p_heights);
	void apply_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount);
	void flatten_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height);
	void apply_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_falloff);
	void flatten_height_brush_with_falloff(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height, real_t p_falloff);
	void smooth_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff);
	void clay_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_signed_amount, real_t p_falloff);
	void smooth_height_brush_advanced(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_filter_radius, real_t p_preserve_detail);
	void flatten_height_brush_advanced(Vector3 p_global_hit, real_t p_radius, real_t p_amount, real_t p_global_height, real_t p_falloff, int p_mode, real_t p_terrace_interval, real_t p_terrace_smoothness, Vector3 p_world_normal = Vector3(0, 1, 0), Vector2 p_world_reference = Vector2(Math::INF, Math::INF), bool p_blend_strength = false);
#ifdef TOOLS_ENABLED
	bool sample_landscape_flatten_target(const Vector3 &p_world_hit, bool p_use_slope, bool p_combined, Vector3 &r_world_target, Vector3 &r_world_normal) const;
	void begin_landscape_height_publication();
	void end_landscape_height_publication();
	real_t get_landscape_flatten_local_height(real_t p_elevation) const;
	real_t get_landscape_flatten_hit_elevation(const Vector3 &p_local_hit) const;
	void smooth_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, real_t p_strength, int p_filter_radius, bool p_detail_smoothing, real_t p_detail_scale);
	void flatten_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, real_t p_strength, const Vector3 &p_world_target, int p_mode, const Vector3 &p_world_normal, real_t p_terrace_interval_units, real_t p_terrace_smoothness);
	void apply_landscape_editor_ramp(Vector3 p_global_from, Vector3 p_global_to, real_t p_width, real_t p_side_falloff);
	void apply_landscape_editor_spline(LandscapeSpline *p_spline);
	void queue_landscape_spline_layer_update();
	void rebuild_landscape_spline_layer();
#endif
	void noise_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_amplitude, real_t p_falloff, real_t p_wavelength, int p_octaves, int p_seed, int p_direction = 0);
	void erode_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_talus_degrees, int p_iterations, real_t p_surface_thickness = 0.0);
	void hydro_erode_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_rainfall, real_t p_sediment_capacity, int p_iterations, real_t p_evaporation = 0.35, real_t p_rain_wavelength = 0.0, int p_rain_direction = 0);
#ifdef TOOLS_ENABLED
	void sculpt_landscape_noise(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, real_t p_scale, int p_mode);
	void paint_landscape_noise(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, int p_layer, real_t p_scale, int p_mode, bool p_use_target, real_t p_target_weight, int p_restriction = 0, int p_max_layers = 0);
	void sculpt_landscape_erosion(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, int p_threshold, int p_iterations, real_t p_noise_scale, int p_noise_mode, bool p_use_layer_hardness);
	void sculpt_landscape_hydro(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_falloff, int p_rainfall, real_t p_capacity, int p_iterations, real_t p_rain_scale, int p_rain_mode, bool p_smooth, real_t p_detail_scale);
#endif
	void apply_height_visibility_brush(Vector3 p_global_hit, real_t p_radius, bool p_hide);
	void apply_editor_visibility_tick(const Vector<Vector3> &p_points, real_t p_radius, bool p_hide, real_t p_falloff = 0.5);
	Dictionary get_height_visibility() const;
	void set_height_visibility(const Dictionary &p_masks);
	void set_runtime_height_visibility(const Dictionary &p_masks);
	void set_runtime_visibility_vertices(const Dictionary &p_vertices, int p_segments);
	const Dictionary &get_composed_visibility_vertices() const { return visibility_composed_vertices; }
	Dictionary get_visibility_edit_layer_state() const;
	Dictionary build_visibility_grid_state(Vector2i p_size, Vector2i p_offset, bool p_resample, Rect2i p_source_bounds = Rect2i(), const CrimsonTerrainRegionSource *p_retile_source = nullptr) const;
	void set_visibility_edit_layer_state(const Dictionary &p_state);
#ifdef TOOLS_ENABLED
	bool can_clear_active_visibility_layer() const;
	bool clear_active_visibility_layer();
#endif
	Ref<Image> get_visibility_edit_layer_input(int64_t p_id) const;
	Error write_visibility_edit_layer_surface(int64_t p_id, const Ref<Image> &p_surface);
	bool has_height_visibility_at_cell(Vector2i p_cell) const;
	bool has_any_height_visibility() const { return !height_visibility.is_empty() || !visibility_composed_vertices.is_empty(); }
	bool configure_height_visibility_material(const Ref<ShaderMaterial> &p_material, const Rect2i &p_cells) const;
	bool is_height_quad_hidden(Vector2i p_quad) const;
	bool is_height_visibility_region_hidden(const Rect2i &p_quads, bool p_collision = true) const;
	void apply_mountain_ridge(const Vector<Vector3> &p_global_points, real_t p_width, real_t p_rise);
	void apply_height_ramp(Vector3 p_global_from, Vector3 p_global_to, real_t p_width, real_t p_side_falloff, real_t p_strength);
	bool carve_river_channel(River *p_river, real_t p_bed_depth, real_t p_bank_width);
	Dictionary copy_height_region(const Rect2 &p_local_meters, bool p_include_paint = false) const;
	bool paste_height_region(Vector3 p_global_center, const Dictionary &p_clip, real_t p_strength = 1.0, real_t p_rotation_degrees = 0.0, real_t p_edge_feather_meters = 0.0, int p_mode = 0, bool p_include_paint = false);
	bool mirror_height_region(const Rect2 &p_local_meters, int p_direction, int p_smoothing = 0, bool p_include_paint = false);
#ifdef TOOLS_ENABLED
	bool mirror_landscape_editor(Vector2 p_local_axis, int p_direction, int p_smoothing);
	Dictionary copy_landscape_editor_region(Vector2 p_local_center, Vector2 p_size, real_t p_rotation_degrees, real_t p_bottom, real_t p_height, bool p_include_paint) const;
	bool paste_landscape_editor_region(Vector3 p_global_center, const Dictionary &p_clip, Vector3 p_scale, real_t p_rotation_degrees, real_t p_falloff, int p_mode, bool p_include_paint);
	bool paste_landscape_editor_brush(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, real_t p_strength, real_t p_pressure,
			Vector3 p_global_center, const Dictionary &p_clip, const Vector3 &p_scale, real_t p_rotation_degrees, int p_mode, bool p_include_paint);
#endif
	void set_height_region_mask(const Rect2 &p_local_meters, bool p_inverted = false);
	void set_height_region_mask_enabled(bool p_enabled);
	void set_height_region_mask_inverted(bool p_inverted);
	bool is_height_region_mask_enabled() const { return height_sculpt_region_enabled; }
	bool is_height_region_mask_inverted() const { return height_sculpt_region_inverted; }
	Dictionary get_height_region_mask_state() const;
	void set_height_region_mask_state(const Dictionary &p_state);
	real_t sample_height_region_selection(Vector2 p_local_meters) const;
#ifdef TOOLS_ENABLED
	void apply_height_region_mask_tick(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_falloff, bool p_erase, real_t p_pressure = 1.0);
	bool clear_deleted_component_region_selection(const TypedArray<Vector2i> &p_cells);
#endif
	void clear_height_region_mask();
	bool has_height_region_mask() const { return height_sculpt_region_mask.has_area() || !height_region_selection.is_empty(); }
	enum SculptFalloffCurve {
		SCULPT_FALLOFF_SMOOTH,
		SCULPT_FALLOFF_LINEAR,
		SCULPT_FALLOFF_SPHERICAL,
		SCULPT_FALLOFF_TIP,
	};
	void set_sculpt_falloff_curve(int p_curve);
	int get_sculpt_falloff_curve() const { return sculpt_falloff_curve; }
	enum SculptBrushShape {
		SCULPT_BRUSH_CIRCLE,
		SCULPT_BRUSH_ALPHA,
		SCULPT_BRUSH_PATTERN,
		SCULPT_BRUSH_COMPONENT,
	};
	void set_sculpt_brush_shape(int p_shape);
	int get_sculpt_brush_shape() const { return sculpt_brush_shape; }
	void set_sculpt_brush_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_sculpt_brush_texture() const { return sculpt_brush_texture; }
	void set_sculpt_brush_angle(real_t p_degrees);
	real_t get_sculpt_brush_angle() const { return sculpt_brush_angle; }
	void set_sculpt_brush_pattern_size(real_t p_meters);
	real_t get_sculpt_brush_pattern_size() const { return sculpt_brush_pattern_size; }
	void erase_height_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff);
	Dictionary get_paint_weights() const;
	Dictionary build_region_paint(int p_layer, const TypedArray<Dictionary> &p_rules) const;
	void set_paint_weights(const Dictionary &p_weights);
	void apply_paint_brush(Vector3 p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, real_t p_opacity, int p_layer);
#ifdef TOOLS_ENABLED
	void begin_editor_paint_stroke();
	void end_editor_paint_stroke();
	bool can_apply_editor_paint_at_hover(const Vector3 &p_world_hit, real_t p_radius, int p_layer, int p_restriction, int p_max_layers, bool p_composed, bool p_visibility = false) const;
	StringName get_editor_snow_footprint_target() const;
	Rect2i blend_editor_snow_footprint(const SnowDrift &p_drift, const StringName &p_target);
#endif
	void apply_editor_paint_tick(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_falloff, int p_layer, bool p_inverted, bool p_use_target_value, real_t p_target_value, real_t p_pressure = 1.0, bool p_alternate = false, int p_exclusive_mode = 1, int p_restriction = 0, int p_max_layers = 0, int p_allow_list_action = 0);
	static StringName get_paint_target_key(int p_layer);
	PackedStringArray get_paint_target_keys() const;
	PackedStringArray get_visible_paint_target_keys() const;
	bool has_paint_target_data(const StringName &p_layer) const { return paint_target_maps.has(p_layer); }
	PackedStringArray get_paint_targets_in_material_order() const;
	bool is_deleted_paint_target(const StringName &p_key) const { return !deleted_paint_target_keys.is_empty() && deleted_paint_target_keys.has(p_key); }
#ifdef TOOLS_ENABLED
	bool delete_paint_target_layer(const StringName &p_key);
	bool is_paint_target_used_in_cell(const StringName &p_layer, Vector2i p_cell) const;
#endif
	Dictionary get_paint_target_display() const { return paint_target_display.duplicate(); }
	void set_paint_target_display(const Dictionary &p_display);
	bool is_paint_target_used(const StringName &p_layer) const;
	bool can_edit_paint_targets() const;
	bool fill_paint_target_layer(const StringName &p_layer, bool p_fill);
	Ref<Material> get_paint_target_material(const StringName &p_layer) const;
	void set_paint_target_material(const StringName &p_layer, const Ref<Material> &p_material);
	bool configure_named_paint_material(const Ref<ShaderMaterial> &p_material, const Rect2i &p_region, int p_samples_per_cell, int p_near_snow_samples_per_cell = 0) const;
	void load_streaming_paint_targets(const Ref<Image> &p_distant_heightfield);
	Ref<Image> get_paint_target_image(const StringName &p_layer) const;
	Ref<Image> get_active_paint_target_image(const StringName &p_layer) const;
	bool set_paint_target_image(const StringName &p_layer, const Ref<Image> &p_full_grid);
	void set_paint_target_blend_group(const StringName &p_layer, const StringName &p_group);
	StringName get_paint_target_blend_group(const StringName &p_layer) const;
	void set_paint_component_allowed(const StringName &p_layer, Vector2i p_component, bool p_allowed);
	bool is_paint_component_allowed(const StringName &p_layer, Vector2i p_component) const;
	float get_editor_layer_weight_at_height_vertex(Vector2i p_sample, int p_layer) const;
#ifdef TOOLS_ENABLED
	bool sample_editor_paint_target(Vector3 p_global_hit, int p_layer, uint8_t &r_target) const;
	void flatten_editor_paint_target(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, int p_layer, real_t p_strength, real_t p_pressure,
			uint8_t p_target, int p_direction, int p_restriction, int p_max_layers);
	void smooth_editor_paint_target(const Vector<Vector3> &p_points, real_t p_radius, real_t p_falloff, int p_layer, real_t p_strength, real_t p_pressure,
			int p_filter_radius, bool p_detail, real_t p_detail_scale, int p_restriction, int p_max_layers);
#endif
	bool has_paint_at_cell(Vector2i p_cell) const;
	static Color get_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample);
	static Color get_filtered_paint_vertex_color(const Dictionary &p_weights, Vector2i p_sample, int p_radius, Vector2i p_sample_limit);
	Ref<Texture2D> get_paint_layer_texture(int p_layer) const;
	void set_paint_layer_texture(int p_layer, const Ref<Texture2D> &p_texture);
	Ref<Material> get_paint_layer_material(int p_layer) const;
	void set_paint_layer_material(int p_layer, const Ref<Material> &p_material);
	void set_paint_layer_hardness(const Vector4 &p_hardness);
	Vector4 get_paint_layer_hardness() const { return paint_layer_hardness; }
	real_t get_paint_target_hardness(const StringName &p_layer) const;
	void set_paint_target_hardness(const StringName &p_layer, real_t p_hardness);
	enum PaintTargetBlendMode { PAINT_BLEND_NONE, PAINT_BLEND_FINAL, PAINT_BLEND_ADVANCED };
	int get_paint_target_blend_mode(const StringName &p_layer) const;
	void set_paint_target_blend_mode(const StringName &p_layer, int p_mode);
	float get_paint_edit_layer_alpha(int64_t p_id) const;
	bool set_paint_edit_layer_alpha(int64_t p_id, float p_alpha);
	bool is_paint_edit_layer_subtractive(int64_t p_id, const StringName &p_target) const;
	bool set_paint_edit_layer_subtractive(int64_t p_id, const StringName &p_target, bool p_enabled);
	Ref<Image> get_paint_edit_layer_input(int64_t p_id, const StringName &p_target) const;
	Error write_paint_edit_layer_surface(int64_t p_id, const StringName &p_target, const Ref<Image> &p_surface);
	void set_landscape_spline_paint_layer(int64_t p_layer_id, const Dictionary &p_targets);
	void configure_ground_material(const Ref<ShaderMaterial> &p_material, bool p_include_specular = true) const;
	void configure_automatic_profiles(const Ref<ShaderMaterial> &p_ground) const;
#ifdef TOOLS_ENABLED
	bool preview_auto_material(const String &p_path, const Ref<TerrainAutoMaterial> &p_draft);
	Dictionary kit_generated_targets() const;
	bool preview_generated_paint(const Ref<Resource> &p_data);
	bool preview_region_materials(const Array &p_weights, const Array &p_profiles, const Vector4 &p_uv, const Ref<TerrainAutoMaterial> &p_world_default, bool p_active);
	Ref<ShaderMaterial> get_auto_material_sample(const Ref<TerrainAutoMaterial> &p_profile);
#endif
	bool is_using_unassigned_ground_grid() const { return unassigned_ground_grid; }
	Ref<TerrainAutoMaterial> get_world_auto_material() const;
	void set_auto_terrain_material(const Ref<TerrainAutoMaterial> &p_material);
	Ref<TerrainAutoMaterial> get_auto_terrain_material() const { return auto_terrain_material; }
	void set_auto_material_enabled(bool p_enabled);
	bool is_auto_material_enabled() const { return auto_material_enabled; }
	void set_auto_rock_material(const Ref<Material> &p_material);
	Ref<Material> get_auto_rock_material() const;
	void set_auto_mud_material(const Ref<Material> &p_material);
	Ref<Material> get_auto_mud_material() const;
	void set_auto_ground_cover_material(const Ref<Material> &p_material);
	Ref<Material> get_auto_ground_cover_material() const { return auto_ground_cover_material; }
	void set_auto_ground_cover_amount(real_t p_amount);
	real_t get_auto_ground_cover_amount() const { return auto_ground_cover_amount; }
	void set_auto_pattern_scale(real_t p_scale);
	real_t get_auto_pattern_scale() const { return auto_pattern_scale; }
	void set_auto_transition_breakup(real_t p_amount);
	real_t get_auto_transition_breakup() const { return auto_transition_breakup; }
	void set_auto_macro_variation(real_t p_amount);
	real_t get_auto_macro_variation() const { return auto_macro_variation; }
	void set_auto_far_blend(Vector2 p_distances);
	Vector2 get_auto_far_blend() const { return auto_far_blend; }
	void set_auto_height_blend(real_t p_amount);
	real_t get_auto_height_blend() const { return auto_height_blend; }
	void set_auto_slope_degrees(Vector2 p_degrees);
	Vector2 get_auto_slope_degrees() const { return auto_slope_degrees; }
	void set_auto_rock_elevation_enabled(bool p_enabled);
	bool is_auto_rock_elevation_enabled() const { return auto_rock_elevation_enabled; }
	void set_auto_rock_elevation(Vector2 p_elevation);
	Vector2 get_auto_rock_elevation() const { return auto_rock_elevation; }
	void set_auto_shore_height(real_t p_height);
	real_t get_auto_shore_height() const { return auto_shore_height; }
	Variant pick_surface(const Vector3 &p_origin, const Vector3 &p_direction) const;
	bool raycast_editor(const Vector3 &p_global_from, const Vector3 &p_global_dir, Vector3 &r_global_hit) const;
#ifdef TOOLS_ENABLED
	Error hydrate_terrain_source();
	Dictionary open_sculpt_session(Node *p_scene, const String &p_scene_sha256 = String());
	Dictionary sculpt_command(const StringName &p_action);
	Dictionary kit_terrain_edit(const Dictionary &p_request);
	Dictionary kit_palette_status() const;
	Dictionary kit_layers_status() const;
	PackedVector3Array sculpt_selection_points(int p_limit = 2048) const;
	Variant sculpt_hit(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius) const;
	bool sculpt_sample(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius, real_t p_strength, bool p_lower, real_t p_delta, bool p_begin, real_t p_falloff = 0.5, const StringName &p_tool = StringName(), const Dictionary &p_settings = Dictionary());
	bool paint_sample(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius, real_t p_strength, bool p_erase, real_t p_delta, bool p_begin, const StringName &p_target, real_t p_falloff = 0.5, real_t p_opacity = 1.0, const StringName &p_tool = StringName(), const Dictionary &p_settings = Dictionary());
	real_t kit_manual_coverage_at(Vector2 p_at) const;
	real_t manual_paint_weights(const Vector2 &p_at, const Color &p_projected, const PackedStringArray &p_keys, StringName &r_picked, real_t &r_strongest) const;
	StringName pick_paint_target(const Vector3 &p_origin, const Vector3 &p_direction, real_t p_radius) const;
	bool supports_live_height_texture() const { return landscape_quad_diagonal && inactive_terrain_components.is_empty() && height_visibility.is_empty(); }
	bool update_live_height_texture(Vector2i p_cell, const Ref<ShaderMaterial> &p_ground) const;
	Ref<ArrayMesh> get_sculpt_mesh(Vector2i p_cell) const;
	Ref<ConcavePolygonShape3D> get_sculpt_collision(Vector2i p_cell, const Ref<ArrayMesh> &p_mesh) const;
	void apply_landscape_sculpt_tick(const Vector<Vector3> &p_points, real_t p_radius, real_t p_strength, real_t p_pressure, real_t p_delta, real_t p_falloff, bool p_lower, bool p_clay);
	void copy_editor_terrain_data_to(Terrain &r_copy) const;
	void set_landscape_editor_brush_settings(const LandscapeEditorBrushSettings &p_settings);
	void begin_landscape_height_stroke(bool p_combined, bool p_editor_brush = true);
	Rect2i get_landscape_component_brush_rectangle(const Vector3 &p_world_position, int p_size) const;
	bool is_editor_terrain_component_loaded(Vector2i p_cell) const;
	bool is_editor_terrain_height_sample_loaded(Vector2i p_sample) const;
	Rect2i get_editor_terrain_height_extent() const;
	bool is_landscape_editor_brush_blocked(Span<Vector3> p_world_points, real_t p_radius, bool p_preview = false) const;
	void move_landscape_editor_brush(const Vector3 &p_world_hit, uint64_t p_time_usec);
	bool prepare_landscape_editor_brush_tick(const Vector3 &p_world_hit, uint64_t p_time_usec);
	bool configure_landscape_editor_brush_preview(ShaderMaterial &p_material, const Vector3 &p_world_hit, real_t p_radius, real_t p_falloff, Rect2 &r_bounds);
	bool ensure_editor_brush_detail(const Vector3 &p_global_hit, real_t p_radius);
	real_t get_editor_circular_sculpt_support_radius(real_t p_radius) const;
	void apply_landscape_editor_sculpt(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_amount, real_t p_falloff, bool p_clay = false);
	void erase_landscape_editor_brush(const Vector<Vector3> &p_world_points, real_t p_radius, real_t p_falloff, real_t p_strength);
	Ref<Texture2D> get_paint_layer_preview_texture(int p_layer) const;
	bool can_save_scene_data(const Node *p_scene) const;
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
	Camera3D *get_water_camera() const;
	void set_water_level(real_t p_level);
	real_t get_water_level() const { return water_level; }
	bool is_point_in_water(const Vector3 &p_world_position);
	void set_water_profile(const Ref<WaterProfile> &p_profile);
	Ref<WaterProfile> get_water_profile() const { return water_profile; }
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
	// Wind velocity in world space in meters per second. Water uses the component along its plane.
	void set_water_weather_wind(const Vector3 &p_velocity);
	Vector3 get_water_weather_wind() const { return water_weather_wind; }
	void configure_water_surface_weather(const Ref<ShaderMaterial> &p_material) const;

private:
	bool _get_ground_cover_footprint(const Vector3 &p_global_hit, real_t p_radius, Vector2 &r_center, real_t &r_radius) const;
	int _apply_foliage_brush(const Vector3 &p_global_hit, real_t p_radius, real_t p_strength, real_t p_falloff, int p_type_index, FoliageBrushMode p_mode, uint32_t p_seed,
			const std::function<real_t(const Vector2 &, const Vector3 &)> &p_patch_mask, const FoliageBrushDensity *p_density = nullptr);
};

VARIANT_ENUM_CAST(Terrain::FoliageBrushMode);
VARIANT_ENUM_CAST(Terrain::SculptFalloffCurve);
VARIANT_ENUM_CAST(Terrain::SculptBrushShape);
