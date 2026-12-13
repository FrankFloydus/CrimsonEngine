#include "crimson_mountain_generator_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_authoring_option_picker.h"
#include "crimson_authoring_window.h"
#include "crimson_authoring_preview_camera.h"
#include "crimson_mountain_generator.h"
#include "crimson_snow_drift.h"
#include "crimson_terrain.h"
#include "crimson_weather_material.h"

#include "core/input/input_event.h"
#include "core/io/dir_access.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/math/face3.h"
#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/undo_redo.h"
#include "core/os/time.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/file_system/editor_file_system.h"
#include "editor/gui/editor_file_dialog.h"
#include "editor/gui/editor_toaster.h"
#include "editor/inspector/editor_inspector.h"
#include "editor/inspector/editor_resource_picker.h"
#include "editor/inspector/editor_resource_preview.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "editor/settings/editor_settings.h"
#include "editor/themes/editor_scale.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/light_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/button.h"
#include "scene/gui/color_picker.h"
#include "scene/gui/label.h"
#include "scene/gui/margin_container.h"
#include "scene/gui/option_button.h"
#include "scene/gui/popup_menu.h"
#include "scene/gui/scroll_container.h"
#include "scene/gui/slider.h"
#include "scene/gui/split_container.h"
#include "scene/gui/tab_container.h"
#include "scene/main/timer.h"
#include "scene/main/viewport.h"
#include "scene/main/window.h"
#include "scene/resources/3d/world_3d.h"
#include "scene/resources/environment.h"
#include "scene/resources/material.h"
#include "scene/resources/packed_scene.h"
#include "scene/scene_string_names.h"
#include "servers/rendering/rendering_server.h"

namespace {

struct ParameterPair {
	const char *minimum;
	const char *maximum;
};

constexpr ParameterPair ORDERED_PARAMETERS[] = {
	{ "boulder_min_scale", "boulder_max_scale" },
	{ "scatter_min_size", "scatter_max_size" },
	{ "scatter_min_distance", "scatter_max_distance" },
};

class RockFormationInspector : public EditorInspectorPlugin {
	Callable reroll_seed;
	Callable save_formation;
	Callable pick_density;

public:
	bool can_handle(Object *p_object) override {
		return Object::cast_to<RockFormation>(p_object) != nullptr;
	}

	void parse_begin(Object *p_object) override {
		const ObjectID formation = p_object->get_instance_id();
		HBoxContainer *actions = memnew(HBoxContainer);
		Button *reroll = memnew(Button(TTRC("Reroll Seed")));
		reroll->set_name("RockFormationRerollSeed");
		reroll->connect(SceneStringName(pressed), reroll_seed.bind(formation));
		actions->add_child(reroll);

		Button *save = memnew(Button(TTRC("Save Formation Scene...")));
		save->set_name("RockFormationSave");
		save->set_tooltip_text(TTRC("Save an editable copy of this formation at the scene origin."));
		save->set_h_size_flags(Control::SIZE_EXPAND_FILL);
		save->connect(SceneStringName(pressed), save_formation.bind(formation));
		actions->add_child(save);
		add_custom_control(actions);

		Button *pick = memnew(Button(TTRC("Pick Texture Density")));
		pick->set_name("RockFormationPickDensity");
		pick->set_toggle_mode(true);
		pick->set_tooltip_text(TTRC("Sample the texture density of another mesh in the 3D viewport."));
		pick->connect(SceneStringName(pressed), pick_density.bind(formation, pick->get_instance_id()));
		add_custom_control(pick);

		add_custom_control(make_crimson_formation_randomizer(Object::cast_to<RockFormation>(p_object)));
	}

	RockFormationInspector(const Callable &p_reroll_seed, const Callable &p_save_formation, const Callable &p_pick_density) :
			reroll_seed(p_reroll_seed), save_formation(p_save_formation), pick_density(p_pick_density) {}
};

constexpr int CLIFF_PRESET_COUNT = 3;
constexpr int MAX_CLIFF_STROKE_SAMPLES = 256;

class CliffPresetCards : public EditorProperty {
	Button *cards[CLIFF_PRESET_COUNT] = {};

	void _choose(int p_preset) {
		if (int(get_edited_property_value()) != p_preset) {
			emit_changed(get_edited_property(), p_preset);
		}
		_set_card_selection(p_preset);
	}

	void _set_card_selection(int p_preset) {
		for (int preset = 0; preset < CLIFF_PRESET_COUNT; ++preset) {
			cards[preset]->set_pressed_no_signal(preset == p_preset);
		}
	}

	void _thumbnail_ready(const String &p_path, const Ref<Texture2D> &p_texture, const Ref<Texture2D> &p_small_texture, int p_preset) {
		if (p_texture.is_valid()) {
			cards[p_preset]->set_button_icon(p_texture);
		}
	}

protected:
	void _set_read_only(bool p_read_only) override {
		for (Button *card : cards) {
			card->set_disabled(p_read_only);
		}
	}

public:
	void update_property() override {
		_set_card_selection(int(get_edited_property_value()));
	}

	explicit CliffPresetCards(const Ref<Mesh> (&p_previews)[CLIFF_PRESET_COUNT]) {
		static const char *card_names[CLIFF_PRESET_COUNT] = { "CliffPresetLayered", "CliffPresetRoadCut", "CliffPresetScree" };
		VBoxContainer *choices = memnew(VBoxContainer);
		add_child(choices);
		set_bottom_editor(choices);
		for (int preset = 0; preset < CLIFF_PRESET_COUNT; ++preset) {
			const String preset_name = CliffScree::preset_label(preset);
			Button *card = memnew(Button(preset_name));
			cards[preset] = card;
			card->set_name(card_names[preset]);
			card->set_tooltip_text(preset_name);
			card->set_toggle_mode(true);
			card->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
			card->set_expand_icon(true);
			card->add_theme_constant_override(SNAME("icon_max_width"), 80 * EDSCALE);
			card->set_custom_minimum_size(Size2(0, 62 * EDSCALE));
			card->connect(SceneStringName(pressed), callable_mp(this, &CliffPresetCards::_choose).bind(preset));
			choices->add_child(card);
			add_focusable(card);
			if (p_previews[preset].is_valid()) {
				EditorResourcePreview::get_singleton()->queue_edited_resource_preview(p_previews[preset], callable_mp(this, &CliffPresetCards::_thumbnail_ready).bind(preset));
			}
		}
	}
};

class CliffScreeInspector : public EditorInspectorPlugin {
	Callable draw;
	Callable clear;
	Callable save;
	Callable apply_footprint;
	Ref<Mesh> previews[CLIFF_PRESET_COUNT];

public:
	bool can_handle(Object *p_object) override {
		return Object::cast_to<CliffScree>(p_object) != nullptr;
	}

	void parse_begin(Object *p_object) override {
		const CliffScree *formation = Object::cast_to<CliffScree>(p_object);
		const ObjectID formation_id = formation->get_instance_id();
		const bool drift = Object::cast_to<SnowDrift>(formation) != nullptr;
		const bool has_stroke = formation->get_points().size() >= 2;
		Button *draw_button = memnew(Button(drift ? TTRC("Draw Drift") : TTRC("Draw on Terrain")));
		draw_button->set_name(drift ? "SnowDriftDraw" : "CliffScreeDraw");
		draw_button->set_toggle_mode(true);
		draw_button->set_tooltip_text(drift ?
				TTRC("Trace along the base of a rock, wall, road cut or shoreline. Start on Landscape or a visible mesh. Release to finish or press Esc to cancel.") :
				TTRC("Drag across Landscape or a visible mesh to place the cliff. Release to finish or press Esc to cancel."));
		draw_button->connect(SceneStringName(pressed), draw.bind(formation_id, draw_button->get_instance_id()));
		add_custom_control(draw_button);

		Button *clear_button = memnew(Button(TTRC("Clear Stroke")));
		clear_button->set_name(drift ? "SnowDriftClear" : "CliffScreeClear");
		clear_button->set_disabled(!has_stroke);
		clear_button->set_tooltip_text(TTRC("Remove the generated geometry and keep the formation and its settings. Undo restores the stroke."));
		clear_button->connect(SceneStringName(pressed), clear.bind(formation_id));
		add_custom_control(clear_button);

		if (drift) {
			Button *footprint_button = memnew(Button(TTRC("Apply Footprint")));
			footprint_button->set_name("SnowDriftApplyFootprint");
			footprint_button->set_disabled(!has_stroke);
			footprint_button->set_tooltip_text(TTRC("Blend the current drift into Landscape Paint. The footprint has its own Undo action. Apply it after adjusting the drift."));
			footprint_button->connect(SceneStringName(pressed), apply_footprint.bind(formation_id));
			add_custom_control(footprint_button);
		}

		Button *save_button = memnew(Button(drift ? TTRC("Save Drift Scene...") : TTRC("Save Cliff Scene...")));
		save_button->set_name(drift ? "SnowDriftSave" : "CliffScreeSave");
		save_button->set_tooltip_text(TTRC("Save an editable copy with its drawn path and settings."));
		save_button->connect(SceneStringName(pressed), save.bind(formation_id));
		add_custom_control(save_button);
	}

	bool parse_property(Object *p_object, Variant::Type p_type, const String &p_path, PropertyHint p_hint, const String &p_hint_text, BitField<PropertyUsageFlags> p_usage, bool p_wide) override {
		if (p_path != "preset") {
			return false;
		}
		if (Object::cast_to<SnowDrift>(p_object)) {
			return true;
		}
		// The editor's mesh-preview worker renders these three small examples asynchronously.
		// Keep the meshes alive so the same thumbnails are reused on future inspections.
		if (previews[0].is_null()) {
			PackedVector3Array points;
			points.push_back(Vector3(-7, 0, -0.7));
			points.push_back(Vector3(-3, 0.25, 0.35));
			points.push_back(Vector3(2, 0.1, -0.5));
			points.push_back(Vector3(7, -0.4, 0.5));
			PackedVector2Array grades;
			grades.resize(points.size());
			grades.fill(Vector2(-0.3, 0.25));
			PackedVector2Array outer_grades;
			outer_grades.resize(points.size());
			outer_grades.fill(Vector2(-0.36, 0.18));
			CliffScree *sample = memnew(CliffScree);
			for (int preset = 0; preset < CLIFF_PRESET_COUNT; ++preset) {
				sample->set_preset(preset);
				sample->set_stroke(points, grades, outer_grades);
				Ref<ArrayMesh> mesh = sample->get_mesh();
				if (mesh.is_valid()) {
					for (int surface = 0; surface < mesh->get_surface_count(); ++surface) {
						mesh->surface_set_material(surface, sample->get_effective_cliff_material(surface));
					}
				}
				previews[preset] = mesh;
			}
			memdelete(sample);
		}
		add_property_editor(p_path, memnew(CliffPresetCards(previews)));
		return true;
	}

	CliffScreeInspector(const Callable &p_draw, const Callable &p_clear, const Callable &p_save, const Callable &p_apply_footprint) :
			draw(p_draw), clear(p_clear), save(p_save), apply_footprint(p_apply_footprint) {}
};

CliffScree *cliff_in_edited_scene(ObjectID p_id) {
	CliffScree *formation = ObjectDB::get_instance<CliffScree>(p_id);
	const Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
	return formation && scene && (formation == scene || scene->is_ancestor_of(formation)) ? formation : nullptr;
}

Node3D *pick_cliff_surface(CliffScree *p_target, Camera3D *p_camera, const Vector2 &p_pixel, const Vector<ObjectID> &p_terrains, Vector3 &r_hit, Node3D *p_locked) {
	Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
	const Ref<World3D> world = p_camera->get_world_3d();
	if (!scene || world.is_null()) {
		return nullptr;
	}
	const Transform3D view = p_camera->get_camera_transform();
	const Vector3 forward = -view.basis.get_column(2).normalized();
	const Vector3 ray_origin = p_camera->project_ray_origin(p_pixel);
	const Vector3 direction = p_camera->project_ray_normal(p_pixel);
	const real_t depth_rate = forward.dot(direction);
	if (depth_rate <= 0.0) {
		return nullptr;
	}
	const real_t origin_depth = forward.dot(ray_origin - view.origin);
	const real_t start = MAX(real_t(0), (p_camera->get_near() - origin_depth) / depth_rate);
	const real_t end = (p_camera->get_far() - origin_depth) / depth_rate;
	if (start >= end) {
		return nullptr;
	}
	const Vector3 from = ray_origin + direction * start;
	Vector3 to = ray_origin + direction * end;
	Node3D *nearest = nullptr;
	const auto consider = [&](Node3D *p_surface) {
		if (!p_surface || !p_surface->is_visible_in_tree() || p_surface->is_queued_for_deletion() || p_surface->get_world_3d() != world ||
				(p_surface != scene && !scene->is_ancestor_of(p_surface)) || p_surface == p_target || p_target->is_ancestor_of(p_surface)) {
			return;
		}
		const MeshInstance3D *mesh = Object::cast_to<MeshInstance3D>(p_surface);
		if (mesh && !(mesh->get_layer_mask() & p_camera->get_cull_mask())) {
			return;
		}
		Vector3 hit;
		if (CliffScree::intersect_draw_surface(p_surface, from, to, hit) && (!nearest || from.distance_squared_to(hit) < from.distance_squared_to(to))) {
			nearest = p_surface;
			r_hit = hit;
			to = hit;
		}
	};
	if (p_locked) {
		consider(p_locked);
		if (!nearest) {
			return nullptr;
		}
	}
	for (const ObjectID &id : p_terrains) {
		if (!p_locked || id != p_locked->get_instance_id()) {
			consider(ObjectDB::get_instance<Terrain>(id));
		}
	}
	const Vector<ObjectID> candidates = RenderingServer::get_singleton()->instances_cull_ray(from, to, world->get_scenario());
	for (const ObjectID &id : candidates) {
		MeshInstance3D *mesh = ObjectDB::get_instance<MeshInstance3D>(id);
		// Ignore internal Landscape preview cells and editor gizmos.
		if (mesh && mesh != p_locked && (mesh == scene || mesh->get_owner())) {
			consider(mesh);
		}
	}
	return !p_locked || nearest == p_locked ? nearest : nullptr;
}

bool probe_cliff_height(Node3D *p_surface, const Vector3 &p_near, real_t p_height_range, Vector3 &r_hit) {
	if (Terrain *terrain = Object::cast_to<Terrain>(p_surface)) {
		return terrain->raycast_height_editor(p_near + Vector3(0, 384, 0), Vector3(0, -1, 0), r_hit, false);
	}
	const Vector3 offset(0, p_height_range, 0);
	return CliffScree::intersect_draw_surface(p_surface, p_near + offset, p_near - offset, r_hit);
}

bool probe_drift_landscape(const Terrain *p_terrain, const Vector3 &p_near, real_t p_range, Vector3 &r_hit) {
	return p_terrain->raycast_height_editor(p_near + Vector3(0, p_range, 0), Vector3(0, -1, 0), r_hit) &&
			Math::abs(r_hit.y - p_near.y) <= p_range;
}

Terrain *find_drift_landscape(const SnowDrift &p_drift) {
	Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
	const Ref<World3D> world = p_drift.get_world_3d();
	const auto visible = [&world](const Terrain *p_terrain) {
		return p_terrain && p_terrain->is_inside_world() && p_terrain->is_visible_in_tree() &&
				!p_terrain->is_queued_for_deletion() && p_terrain->get_world_3d() == world;
	};
	if (!scene || world.is_null()) {
		return nullptr;
	}
	if (!p_drift.get_stroke_support().is_empty()) {
		Terrain *linked = Object::cast_to<Terrain>(p_drift.get_node_or_null(p_drift.get_stroke_support()));
		if (visible(linked) && (linked == scene || scene->is_ancestor_of(linked))) {
			return linked;
		}
	}

	const AABB bounds = p_drift.get_footprint_bounds();
	if (bounds.size.x <= 0 || bounds.size.z <= 0) {
		return nullptr;
	}
	const Vector3 middle = bounds.get_center();
	const Transform3D drift_transform = p_drift.get_global_transform();
	const real_t range = bounds.size.y * 0.5 + MAX(real_t(0.5), p_drift.get_depth() * drift_transform.basis.get_column(1).length());
	const PackedVector3Array points = p_drift.get_points();
	const int steps = MIN(16, points.size());
	Terrain *nearest = nullptr;
	real_t nearest_distance = Math::INF;
	bool nearest_has_coverage = false;
	const auto consider = [&](Object *p_node) {
		Terrain *terrain = Object::cast_to<Terrain>(p_node);
		if (!visible(terrain)) {
			return;
		}
		const auto sample = [&](const Vector3 &p_query) {
			Vector3 hit;
			if (probe_drift_landscape(terrain, p_query, range, hit)) {
				const real_t distance = Math::abs(p_query.y - hit.y);
				const bool has_coverage = p_drift.sample_footprint(hit) > 0;
				if ((has_coverage && !nearest_has_coverage) || (has_coverage == nearest_has_coverage && distance < nearest_distance)) {
					nearest = terrain;
					nearest_distance = distance;
					nearest_has_coverage = has_coverage;
				}
			}
		};
		for (int i = 0; i < steps; ++i) {
			sample(drift_transform.xform(points[i * (points.size() - 1) / (steps - 1)]));
		}
		// A mesh-backed stroke can cross a gap with Landscape only under the apron.
		for (int z = -1; z <= 1; ++z) {
			for (int x = -1; x <= 1; ++x) {
				sample(middle + Vector3(x * bounds.size.x / 3, 0, z * bounds.size.z / 3));
			}
		}
	};
	consider(scene);
	const TypedArray<Node> descendants = scene->find_children("*", "Terrain", true, false);
	for (int i = 0; i < descendants.size(); ++i) {
		consider(descendants[i]);
	}
	return nearest;
}

struct DensitySurfaceHit {
	MeshInstance3D *instance = nullptr;
	int surface = -1;
	real_t distance = 0.0;
	Vector3 edges[2];
	Vector2 uv_edges[2];
	bool has_uv = false;
};

void find_density_surface(MeshInstance3D *p_instance, const Vector3 &p_origin, const Vector3 &p_direction, DensitySurfaceHit &r_hit) {
	const Ref<Mesh> mesh = p_instance->get_mesh();
	const Transform3D transform = p_instance->get_global_transform();
	if (mesh.is_null() || transform.basis.determinant() == 0.0) {
		return;
	}
	const Transform3D inverse = transform.affine_inverse();
	const Vector3 from = inverse.xform(p_origin);
	const Vector3 to = inverse.xform(p_origin + p_direction * r_hit.distance);
	const Vector3 ray = inverse.basis.xform(p_direction);
	if (!p_instance->get_aabb().intersects_segment(from, to)) {
		return;
	}

	for (int surface = 0; surface < mesh->get_surface_count(); ++surface) {
		if (mesh->surface_get_primitive_type(surface) != Mesh::PRIMITIVE_TRIANGLES) {
			continue;
		}
		const Array arrays = mesh->surface_get_arrays(surface);
		if (arrays.size() != Mesh::ARRAY_MAX) {
			continue;
		}
		const PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
		if (vertices.is_empty()) {
			continue;
		}
		const PackedInt32Array indices = arrays[Mesh::ARRAY_INDEX];
		const PackedVector2Array uv = arrays[Mesh::ARRAY_TEX_UV];
		const int count = indices.is_empty() ? vertices.size() : indices.size();
		const Vector3 *points = vertices.ptr();
		const int32_t *indexed = indices.is_empty() ? nullptr : indices.ptr();
		for (int i = 0; i + 2 < count; i += 3) {
			const int a = indexed ? indexed[i] : i;
			const int b = indexed ? indexed[i + 1] : i + 1;
			const int c = indexed ? indexed[i + 2] : i + 2;
			const Face3 face(points[a], points[b], points[c]);
			Vector3 intersection;
			if (!face.intersects_ray(from, ray, &intersection)) {
				continue;
			}
			const real_t distance = (transform.xform(intersection) - p_origin).dot(p_direction);
			if (distance >= r_hit.distance) {
				continue;
			}
			r_hit.instance = p_instance;
			r_hit.surface = surface;
			r_hit.distance = distance;
			r_hit.edges[0] = points[b] - points[a];
			r_hit.edges[1] = points[c] - points[a];
			r_hit.has_uv = !uv.is_empty() && uv.size() == vertices.size();
			if (r_hit.has_uv) {
				r_hit.uv_edges[0] = uv[b] - uv[a];
				r_hit.uv_edges[1] = uv[c] - uv[a];
			}
		}
	}
}

double measure_texture_density(const DensitySurfaceHit &p_hit) {
	const RockFormation *formation = Object::cast_to<RockFormation>(p_hit.instance);
	const Ref<Material> material = formation ? formation->get_effective_material() : p_hit.instance->get_active_material(p_hit.surface);
	const Ref<BaseMaterial3D> standard = material;
	const Basis basis = p_hit.instance->get_global_transform().basis;
	const Vector3 world_edge_a = basis.xform(p_hit.edges[0]);
	const Vector3 world_edge_b = basis.xform(p_hit.edges[1]);
	const double world_area = world_edge_a.cross(world_edge_b).length();
	if (world_area <= 0.0) {
		return 0.0;
	}

	Ref<Texture2D> texture;
	Vector3 scale;
	bool triplanar = false;
	bool local_triplanar = false;
	Vector3 projection_edge_a = p_hit.edges[0];
	Vector3 projection_edge_b = p_hit.edges[1];
	if (standard.is_valid()) {
		texture = standard->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
		if (texture.is_null()) {
			texture = standard->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
		}
		scale = standard->get_uv1_scale();
		triplanar = standard->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR);
		local_triplanar = triplanar && !standard->get_flag(BaseMaterial3D::FLAG_UV1_USE_WORLD_TRIPLANAR);
		if (triplanar && !local_triplanar) {
			projection_edge_a = world_edge_a;
			projection_edge_b = world_edge_b;
		}
	}
	if (texture.is_null()) {
		return 0.0;
	}

	double uv_area;
	double mapping_area = world_area;
	if (triplanar) {
		const Vector3 projection_normal = projection_edge_a.cross(projection_edge_b).abs();
		const int axis = projection_normal.max_axis_index();
		const Vector3 scaled_area = (projection_edge_a * scale).cross(projection_edge_b * scale);
		uv_area = Math::abs(scaled_area[axis]);
		// Sample the nominal density in the dominant projection plane. The face's
		// slope changes its projected area without changing the material's repeat.
		mapping_area = projection_normal[axis];
		if (local_triplanar) {
			const Vector3 first_axis = basis.get_column((axis + 1) % 3);
			const Vector3 second_axis = basis.get_column((axis + 2) % 3);
			mapping_area *= first_axis.cross(second_axis).length();
		}
	} else {
		if (!p_hit.has_uv) {
			return 0.0;
		}
		uv_area = Math::abs(p_hit.uv_edges[0].cross(p_hit.uv_edges[1]) * scale.x * scale.y);
	}
	return mapping_area > 0.0 ? Math::sqrt(uv_area * double(texture->get_width()) * texture->get_height() / mapping_area) : 0.0;
}

class MountainMaterialPicker : public EditorResourcePicker {
public:
	void set_create_options(Object *p_menu_node) override {
		EditorResourcePicker::set_create_options(p_menu_node);
		PopupMenu *menu = Object::cast_to<PopupMenu>(p_menu_node);
		for (int index = menu->get_item_count() - 1; index >= 0; --index) {
			const String type = menu->get_item_text(index);
			if (type == "StandardMaterial3D" || type == "ORMMaterial3D") {
				menu->remove_item(index);
			}
		}
	}
};

void add_field(VBoxContainer *p_fields, const String &p_caption, Control *p_control) {
	HBoxContainer *row = memnew(HBoxContainer);
	p_fields->add_child(row);
	Label *label = memnew(Label(p_caption));
	label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	label->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
	row->add_child(label);
	p_control->set_custom_minimum_size(Size2(115, 0) * EDSCALE);
	p_control->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(p_control);
}

Ref<WeatherMaterial3D> copy_material(const Ref<WeatherMaterial3D> &p_source) {
	Ref<WeatherMaterial3D> copy = p_source->duplicate();
	const Ref<SnowProjection> projection = p_source->get_authored_snow_projection();
	if (projection.is_valid()) {
		copy->set_authored_snow_projection(projection->duplicate());
	}
	copy->set_next_pass(Ref<Material>());
	return copy;
}

Dictionary make_default_uv_state(const Ref<WeatherMaterial3D> &p_material) {
	Dictionary state;
	state[SNAME("applied_scale")] = p_material->get_uv1_scale();
	return state;
}

Ref<WeatherMaterial3D> make_weather_material(const Ref<Resource> &p_source) {
	const Ref<BaseMaterial3D> base = p_source;
	if (base.is_null()) {
		return Ref<WeatherMaterial3D>();
	}
	const Ref<WeatherMaterial3D> weather = base;
	return weather.is_valid() ? copy_material(weather) : crimson_copy_weather_material(base);
}

} // namespace

void CrimsonMountainGeneratorEditorPlugin::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			add_tool_menu_item(TTRC("Mountain Generator"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_show_window));
			formation_inspector = Ref<RockFormationInspector>(memnew(RockFormationInspector(
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_reroll_formation_seed),
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_choose_formation_save_path),
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_toggle_density_picker))));
			add_inspector_plugin(formation_inspector);
			cliff_inspector = Ref<CliffScreeInspector>(memnew(CliffScreeInspector(
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_toggle_cliff_draw),
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_clear_cliff_stroke),
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_choose_cliff_save_path),
					callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_apply_drift_footprint))));
			add_inspector_plugin(cliff_inspector);
			set_input_event_forwarding_always_enabled();
			set_force_draw_over_forwarding_enabled();
			set_process_input(false);
			EditorInterface::get_singleton()->get_selection()->connect(SNAME("selection_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_density_selection_changed));
		} break;
		case NOTIFICATION_EXIT_TREE: {
			_cancel_cliff_draw();
			_cancel_density_picker();
			EditorInterface::get_singleton()->get_selection()->disconnect(SNAME("selection_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_density_selection_changed));
			remove_tool_menu_item(TTRC("Mountain Generator"));
			remove_inspector_plugin(formation_inspector);
			formation_inspector.unref();
			remove_inspector_plugin(cliff_inspector);
			cliff_inspector.unref();
			if (cliff_save_dialog) {
				memdelete(cliff_save_dialog);
				cliff_save_dialog = nullptr;
			}
			if (formation_save_dialog) {
				memdelete(formation_save_dialog);
				formation_save_dialog = nullptr;
			}
			if (window) {
				memdelete(window);
				window = nullptr;
			}
			if (history) {
				memdelete(history);
				history = nullptr;
			}
		} break;
		case NOTIFICATION_APPLICATION_FOCUS_OUT: {
			if (cliff_draw_camera.is_valid()) {
				_cancel_cliff_draw();
			}
		} break;
	}
}

HSlider *CrimsonMountainGeneratorEditorPlugin::_add_parameter(VBoxContainer *p_container, const StringName &p_key, const StringName &p_name, const String &p_caption, double p_min, double p_max, double p_step, double p_default, const String &p_suffix) {
	HSlider *input = add_crimson_authoring_slider(p_container, p_name, p_caption, p_min, p_max, p_step, p_default, p_suffix);
	input->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_shape_input_changed).bind(p_key, p_caption).unbind(1));
	parameters.push_back({ p_key, input });
	return input;
}

void CrimsonMountainGeneratorEditorPlugin::_build_window() {
	history = memnew(UndoRedo);
	history->set_max_steps(100);

	window = memnew(Window);
	window->set_name("MountainGenerator");
	window->set_title(TTRC("Mountain Generator"));
	window->set_min_size(Size2i(Size2(670, 425) * EDSCALE));
	window->set_transient(true);
	window->hide();
	window->connect(SNAME("close_requested"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_store_preview_background));
	window->connect(SNAME("close_requested"), callable_mp(window, &Window::hide));
	EditorInterface::get_singleton()->get_base_control()->add_child(window);

	MarginContainer *margin = memnew(MarginContainer);
	window->add_child(margin);
	margin->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT, Control::PRESET_MODE_MINSIZE, 14 * EDSCALE);
	VBoxContainer *layout = memnew(VBoxContainer);
	layout->add_theme_constant_override(SNAME("separation"), 10 * EDSCALE);
	margin->add_child(layout);

	HSplitContainer *main = memnew(HSplitContainer);
	main->set_name("MountainSidebarSplit");
	main->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	layout->add_child(main);
	TabContainer *settings_tabs = memnew(TabContainer);
	settings_tabs->set_name("MountainSettingsTabs");
	settings_tabs->set_custom_minimum_size(Size2(265, 0) * EDSCALE);
	settings_tabs->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	settings_tabs->set_stretch_ratio(0.46);
	main->add_child(settings_tabs);
	ScrollContainer *scroller = memnew(ScrollContainer);
	scroller->set_name("MountainShapeTab");
	scroller->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
	settings_tabs->add_child(scroller);
	settings_tabs->set_tab_title(0, TTRC("Shape"));
	VBoxContainer *fields = memnew(VBoxContainer);
	fields->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	fields->add_theme_constant_override(SNAME("separation"), 6 * EDSCALE);
	scroller->add_child(fields);

	presets = MountainGenerator::get_presets();
	preset = memnew(CrimsonAuthoringOptionPicker);
	preset->set_name("MountainPreset");
	for (const Variant &id : presets.keys()) {
		const Dictionary values = presets[id];
		preset->add_item(values.get("label", id));
		preset->set_item_metadata(preset->get_item_count() - 1, id);
	}
	add_field(fields, TTRC("Preset"), preset);
	preset->connect(SNAME("item_selected"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_apply_preset).unbind(1));

	seed = add_crimson_authoring_slider(fields, SNAME("MountainSeed"), TTRC("Seed"), 1.0, 2147483647.0, 1.0, 1.0);
	seed->set_exp_ratio(true);
	seed->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_shape_input_changed).bind(SNAME("seed"), String(TTRC("Seed"))).unbind(1));
	Button *reroll = memnew(Button(TTRC("Reroll Seed")));
	reroll->set_name("MountainRerollSeed");
	reroll->connect(SceneStringName(pressed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_reroll_seed));
	fields->add_child(reroll);

	VBoxContainer *dimension_fields = add_crimson_authoring_section(fields, SNAME("MountainDimensionsSection"), TTRC("Dimensions"));
	const String names[] = { TTRC("Width (X)"), TTRC("Height (Y)"), TTRC("Depth (Z)") };
	const StringName field_names[] = { SNAME("MountainWidth"), SNAME("MountainHeight"), SNAME("MountainDepth") };
	for (int axis = 0; axis < 3; ++axis) {
		dimensions[axis] = add_crimson_authoring_slider(dimension_fields, field_names[axis], names[axis], 1.0, 20000.0, 1.0, 200.0, TTRC("m"));
		dimensions[axis]->set_exp_ratio(true);
		dimensions[axis]->connect(SceneStringName(value_changed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_shape_input_changed).bind(SNAME("size"), names[axis]).unbind(1));
	}
	_add_parameter(dimension_fields, SNAME("resolution"), SNAME("MountainResolution"), TTRC("Resolution"), 16, 384, 1, 128);

	const String metres = TTRC("m");
	const String degrees = String::chr(0x00b0);
	const String scale_suffix = String::chr(0x00d7);
	boulder_fields = add_crimson_authoring_section(fields, SNAME("MountainBoulderSection"), TTRC("Boulders"), true);
	_add_parameter(boulder_fields, SNAME("boulder_count"), SNAME("MountainBoulderCount"), TTRC("Boulder Count"), 1, MountainGenerator::MAX_BOULDER_COUNT, 1, 4);
	_add_parameter(boulder_fields, SNAME("boulder_spread"), SNAME("MountainBoulderSpread"), TTRC("Boulder Spread"), 0.25, 2, 0.01, 1)
			->set_tooltip_text(TTRC("Adjust how tightly the central boulders are grouped."));
	_add_parameter(boulder_fields, SNAME("boulder_min_scale"), SNAME("MountainBoulderMinScale"), TTRC("Minimum Boulder Size"), 0.15, 1, 0.01, 0.45, scale_suffix)
			->set_tooltip_text(TTRC("Smallest secondary boulder as a fraction of the central boulder envelope."));
	_add_parameter(boulder_fields, SNAME("boulder_max_scale"), SNAME("MountainBoulderMaxScale"), TTRC("Maximum Boulder Size"), 0.15, 1, 0.01, 0.80, scale_suffix)
			->set_tooltip_text(TTRC("Largest secondary boulder as a fraction of the central boulder envelope."));

	scatter_fields = add_crimson_authoring_section(fields, SNAME("MountainScatterSection"), TTRC("Scatter"), true);
	_add_parameter(scatter_fields, SNAME("scatter_count"), SNAME("MountainScatterCount"), TTRC("Scatter Rocks"), 0, MountainGenerator::MAX_SCATTER_COUNT, 1, 5);
	_add_parameter(scatter_fields, SNAME("scatter_min_size"), SNAME("MountainScatterMinSize"), TTRC("Minimum Scatter Size"), 0.05, 20000.0, 0.01, 0.26, metres)
			->set_exp_ratio(true);
	_add_parameter(scatter_fields, SNAME("scatter_max_size"), SNAME("MountainScatterMaxSize"), TTRC("Maximum Scatter Size"), 0.05, 20000.0, 0.01, 0.76, metres)
			->set_exp_ratio(true);
	HSlider *scatter_min_distance = _add_parameter(scatter_fields, SNAME("scatter_min_distance"), SNAME("MountainScatterMinDistance"), TTRC("Minimum Scatter Distance"), 0.05, 20000.0, 0.01, 4.6, metres);
	scatter_min_distance->set_exp_ratio(true);
	scatter_min_distance->set_tooltip_text(TTRC("Closest distance from the clump center to a scatter rock's center."));
	HSlider *scatter_max_distance = _add_parameter(scatter_fields, SNAME("scatter_max_distance"), SNAME("MountainScatterMaxDistance"), TTRC("Maximum Scatter Distance"), 0.05, 20000.0, 0.01, 6.5, metres);
	scatter_max_distance->set_exp_ratio(true);
	scatter_max_distance->set_tooltip_text(TTRC("Farthest distance from the clump center to a scatter rock's center. Scatter rocks can extend beyond the clump dimensions."));
	_add_parameter(scatter_fields, SNAME("scatter_arc"), SNAME("MountainScatterArc"), TTRC("Scatter Arc"), 5, 360, 1, 360, degrees)
			->set_tooltip_text(TTRC("Use the full circle to surround the clump, or narrow the arc to scatter on one side."));
	_add_parameter(scatter_fields, SNAME("scatter_direction"), SNAME("MountainScatterDirection"), TTRC("Scatter Direction"), -180, 180, 1, 0, degrees)
			->set_tooltip_text(TTRC("Rotate the center of the scatter arc around the clump."));
	_add_parameter(scatter_fields, SNAME("scatter_regularity"), SNAME("MountainScatterRegularity"), TTRC("Scatter Spacing"), 0, 1, 0.01, 0.4)
			->set_tooltip_text(TTRC("Slide toward 1 to space the scatter rocks more evenly around the arc."));

	VBoxContainer *shape_fields = add_crimson_authoring_section(fields, SNAME("MountainShapeSection"), TTRC("Shape"));
	_add_parameter(shape_fields, SNAME("ruggedness"), SNAME("MountainRuggedness"), TTRC("Ruggedness"), 0, 1, 0.01, 0.5);
	_add_parameter(shape_fields, SNAME("sharpness"), SNAME("MountainSharpness"), TTRC("Peak Sharpness"), 0, 1, 0.01, 0.5);
	_add_parameter(shape_fields, SNAME("ridges"), SNAME("MountainRidges"), TTRC("Ridges"), 0, 1, 0.01, 0.5);
	_add_parameter(shape_fields, SNAME("detail_scale"), SNAME("MountainDetailScale"), TTRC("Detail Scale"), 0.5, 3, 0.01, 1);
	_add_parameter(shape_fields, SNAME("peak_count"), SNAME("MountainPeakCount"), TTRC("Peak Count"), 1, 9, 1, 1);
	_add_parameter(shape_fields, SNAME("spread"), SNAME("MountainSpread"), TTRC("Peak Spread"), 0.45, 1.5, 0.01, 1);
	_add_parameter(shape_fields, SNAME("lean"), SNAME("MountainLean"), TTRC("Peak Lean"), -1, 1, 0.01, 0);
	_add_parameter(shape_fields, SNAME("base_level"), SNAME("MountainBaseLevel"), TTRC("Base Level"), 0, 1, 0.01, 0);
	_add_parameter(shape_fields, SNAME("terraces"), SNAME("MountainTerraces"), TTRC("Terraces"), 0, 1, 0.01, 0);
	_add_parameter(shape_fields, SNAME("rock_softness"), SNAME("MountainRockSoftness"), TTRC("Rock Softness"), 0, 1, 0.01, 0);
	_add_parameter(shape_fields, SNAME("cliff_faces"), SNAME("MountainCliffFaces"), TTRC("Cliff Faces"), 0, 1, 0.01, 0);
	_add_parameter(shape_fields, SNAME("rock_ledges"), SNAME("MountainRockLedges"), TTRC("Rock Ledges"), 0, 1, 0.01, 0);

	rock_profile_fields = add_crimson_authoring_section(fields, SNAME("MountainRockProfileSection"), TTRC("Rock Profile"), true);
	_add_parameter(rock_profile_fields, SNAME("facet_strength"), SNAME("MountainFacetStrength"), TTRC("Face Cut"), 0, 1, 0.01, 0.5)
			->set_tooltip_text(TTRC("Increase the depth of the broad rock faces."));
	_add_parameter(rock_profile_fields, SNAME("facet_tilt"), SNAME("MountainFacetTilt"), TTRC("Face Tilt"), 0, 2, 0.01, 1)
			->set_tooltip_text(TTRC("Increase the angle variation of the side faces."));
	_add_parameter(rock_profile_fields, SNAME("taper"), SNAME("MountainTaper"), TTRC("Taper"), -1, 1, 0.01, 0)
			->set_tooltip_text(TTRC("Narrow the rock toward the top with positive values or toward the base with negative values."));
	_add_parameter(rock_profile_fields, SNAME("lean_x"), SNAME("MountainLeanX"), TTRC("Lean X"), -1, 1, 0.01, 0);
	_add_parameter(rock_profile_fields, SNAME("lean_z"), SNAME("MountainLeanZ"), TTRC("Lean Z"), -1, 1, 0.01, 0);
	_add_parameter(rock_profile_fields, SNAME("base_cut"), SNAME("MountainBaseCut"), TTRC("Base Cut"), 0, 1, 0.01, 0.30)
			->set_tooltip_text(TTRC("Cut a wider, flatter contact surface into the underside."));

	rock_top_fields = add_crimson_authoring_section(fields, SNAME("MountainRockTopSection"), TTRC("Top Surface"));
	_add_parameter(rock_top_fields, SNAME("top_flatness"), SNAME("MountainTopFlatness"), TTRC("Top Flatness"), 0, 1, 0.01, 0)
			->set_tooltip_text(TTRC("Flatten the upper surface to create a platform-like top."));
	_add_parameter(rock_top_fields, SNAME("top_width"), SNAME("MountainTopWidth"), TTRC("Top Width"), 0, 1, 0.01, 0.70)
			->set_tooltip_text(TTRC("Control how far the flattened top extends toward the edges."));
	_add_parameter(rock_top_fields, SNAME("top_roughness"), SNAME("MountainTopRoughness"), TTRC("Top Roughness"), 0, 1, 0.01, 0)
			->set_tooltip_text(TTRC("Add surface variation to the flattened top."));

	erosion_fields = add_crimson_authoring_section(fields, SNAME("MountainErosionSection"), TTRC("Erosion"), true);
	_add_parameter(erosion_fields, SNAME("erosion"), SNAME("MountainErosion"), TTRC("Strength"), 0, 1, 0.01, 0.5);
	_add_parameter(erosion_fields, SNAME("erosion_scale"), SNAME("MountainErosionScale"), TTRC("Scale"), 0.5, 3, 0.01, 1);
	_add_parameter(erosion_fields, SNAME("erosion_duration"), SNAME("MountainErosionDuration"), TTRC("Duration"), 0, 1, 0.01, 0.5);
	_add_parameter(erosion_fields, SNAME("deposition"), SNAME("MountainDeposition"), TTRC("Deposition"), 0, 1, 0.01, 0.5);
	_add_parameter(erosion_fields, SNAME("deposit_angle"), SNAME("MountainDepositAngle"), TTRC("Deposit Angle"), 5, 50, 0.1, 25);

	VBoxContainer *surface_settings = memnew(VBoxContainer);
	settings_tabs->add_child(surface_settings);
	settings_tabs->set_tab_title(1, TTRC("Base Material"));

	material_picker = memnew(MountainMaterialPicker);
	material_picker->set_name("MountainMaterial");
	material_picker->set_base_type("WeatherMaterial3D,StandardMaterial3D,ORMMaterial3D");
	material_picker->set_tooltip_text(TTRC("Assign a WeatherMaterial3D or start from a Standard or ORM material. The generated mesh saves an editable PBR weather material."));
	material_picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_select_material));
	add_field(surface_settings, TTRC("Material"), material_picker);

	base_color_picker = memnew(EditorResourcePicker);
	base_color_picker->set_name("MountainBaseColorTexture");
	base_color_picker->set_base_type("Texture2D");
	base_color_picker->set_tooltip_text(TTRC("Assign a Texture2D to replace the base color map on the current working material."));
	base_color_picker->connect(SNAME("resource_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_select_base_color));
	add_field(surface_settings, TTRC("Base Color Texture"), base_color_picker);

	material_inspector = memnew(EditorInspector);
	material_inspector->set_name("MountainBaseInspector");
	material_inspector->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	material_inspector->set_use_doc_hints(true);
	material_inspector->set_use_folding(true);
	material_inspector->set_local_undo_redo(history);
	surface_settings->add_child(material_inspector);
	settings_tabs->set_current_tab(0);

	VBoxContainer *preview_column = memnew(VBoxContainer);
	preview_column->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	main->add_child(preview_column);
	HBoxContainer *preview_controls = memnew(HBoxContainer);
	preview_column->add_child(preview_controls);
	preview_controls->add_child(memnew(Label(TTRC("Background"))));
	ColorPickerButton *background = memnew(ColorPickerButton);
	background->set_name("MountainPreviewBackground");
	background->set_custom_minimum_size(Size2(48, 0) * EDSCALE);
	background->set_edit_alpha(false);
	const Color background_color = EditorSettings::get_singleton()->get_project_metadata(
			"crimson_authoring", "mountain_preview_background", Color(0, 0, 0, 1));
	background->set_pick_color(background_color);
	background->connect(SNAME("color_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_preview_background));
	background->connect(SNAME("popup_closed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_store_preview_background));
	preview_controls->add_child(background);

	preview_panel = memnew(CrimsonAuthoringPreviewCamera);
	preview_panel->set_name("MountainLivePreview");
	preview_panel->set_stretch(true);
	preview_panel->set_custom_minimum_size(Size2(300, 230) * EDSCALE);
	preview_panel->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	preview_panel->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	preview_column->add_child(preview_panel);
	preview_panel->add_human_reference_toggle(preview_controls);
	SubViewport *preview = memnew(SubViewport);
	preview->set_name("MountainPreviewViewport");
	Ref<World3D> world;
	world.instantiate();
	preview->set_world_3d(world);
	preview->set_disable_input(true);
	preview->set_msaa_3d(Viewport::MSAA_4X);
	preview_panel->add_child(preview);

	camera = memnew(Camera3D);
	preview->add_child(camera);
	camera->set_current(true);
	preview_panel->set_preview_camera(camera);
	Ref<Environment> environment;
	environment.instantiate();
	environment->set_background(Environment::BG_COLOR);
	environment->set_bg_color(background_color);
	environment->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	environment->set_ambient_light_color(Color(0.78, 0.86, 1.0));
	environment->set_ambient_light_energy(0.46);
	camera->set_environment(environment);

	DirectionalLight3D *key = memnew(DirectionalLight3D);
	key->set_rotation_degrees(Vector3(-39, -28, 0));
	key->set_color(Color(1.0, 0.94, 0.84));
	preview->add_child(key);
	DirectionalLight3D *fill = memnew(DirectionalLight3D);
	fill->set_rotation_degrees(Vector3(-28, 147, 0));
	fill->set_color(Color(0.69, 0.83, 1.0));
	fill->set_param(Light3D::PARAM_ENERGY, 0.35);
	preview->add_child(fill);

	preview_mountain = memnew(MeshInstance3D);
	preview_mountain->set_name("MountainPreview");
	preview->add_child(preview_mountain);
	_load_default_material();
	_set_surface_material(copy_material(default_material), make_default_uv_state(default_material));

	HBoxContainer *actions = memnew(HBoxContainer);
	layout->add_child(actions);
	undo_button = memnew(Button(TTRC("Undo")));
	undo_button->set_name("MountainUndo");
	undo_button->set_shortcut(ED_GET_SHORTCUT("ui_undo"));
	undo_button->connect(SceneStringName(pressed), callable_mp(history, &UndoRedo::undo));
	actions->add_child(undo_button);
	redo_button = memnew(Button(TTRC("Redo")));
	redo_button->set_name("MountainRedo");
	redo_button->set_shortcut(ED_GET_SHORTCUT("ui_redo"));
	redo_button->connect(SceneStringName(pressed), callable_mp(history, &UndoRedo::redo));
	actions->add_child(redo_button);
	history->connect(SNAME("version_changed"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_update_history_controls));
	_update_history_controls();
	status = memnew(Label);
	status->set_name("MountainStatus");
	status->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	actions->add_child(status);
	save_button = memnew(Button(TTRC("Save Mountain...")));
	save_button->set_name("MountainSave");
	save_button->set_disabled(true);
	save_button->connect(SceneStringName(pressed), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_choose_save_path));
	actions->add_child(save_button);

	preview_timer = memnew(Timer);
	preview_timer->set_one_shot(true);
	preview_timer->set_wait_time(0.20);
	preview_timer->connect(SNAME("timeout"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_refresh_preview));
	window->add_child(preview_timer);

	save_dialog = memnew(EditorFileDialog);
	save_dialog->set_name("MountainSaveDialog");
	save_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
	save_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
	save_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_save_asset));
	window->add_child(save_dialog);

	_apply_preset();
}

void CrimsonMountainGeneratorEditorPlugin::_show_window() {
	if (!window) {
		_build_window();
	}
	show_crimson_authoring_window(window, Size2i(Size2(1000, 625) * EDSCALE));
	if (generated.is_null()) {
		_refresh_preview();
	}
}

void CrimsonMountainGeneratorEditorPlugin::_apply_preset() {
	Dictionary next;
	next["preset"] = preset->get_selected_metadata();
	next["seed"] = int64_t(seed->get_value());
	const Dictionary values = presets[next["preset"]];
	next["size"] = values["size"];
	for (const ParameterField &field : parameters) {
		if (values.has(field.key)) {
			next[field.key] = values[field.key];
		}
	}
	_record_shape_options(next, TTR("Change Preset"));
}

void CrimsonMountainGeneratorEditorPlugin::_shape_input_changed(const StringName &p_key, const String &p_label) {
	Dictionary next = _settings();
	for (const ParameterPair &pair : ORDERED_PARAMETERS) {
		const bool editing_minimum = p_key == pair.minimum;
		if (!editing_minimum && p_key != pair.maximum) {
			continue;
		}
		if (next.has(p_key) && double(next[pair.minimum]) > double(next[pair.maximum])) {
			next[editing_minimum ? pair.maximum : pair.minimum] = next[p_key];
		}
		break;
	}
	if (next != shape_options) {
		_record_shape_options(next, vformat(TTR("Change %s"), p_label), true);
	}
}

void CrimsonMountainGeneratorEditorPlugin::_record_shape_options(const Dictionary &p_options, const String &p_action_name, bool p_merge) {
	if (shape_options.is_empty()) {
		_set_shape_options(p_options);
		return;
	}
	history->create_action(p_action_name, p_merge ? UndoRedo::MERGE_ENDS : UndoRedo::MERGE_DISABLE);
	history->add_do_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_shape_options).bind(p_options));
	history->add_undo_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_shape_options).bind(shape_options));
	history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_set_shape_options(const Dictionary &p_options) {
	for (int index = 0; index < preset->get_item_count(); ++index) {
		if (preset->get_item_metadata(index) == p_options["preset"]) {
			preset->select(index);
			break;
		}
	}
	const Dictionary values = presets[p_options["preset"]];
	const bool is_rock = values.get("is_rock", false);
	const bool is_clump = values.has("boulder_count");
	const Vector3 size = p_options["size"];
	for (int axis = 0; axis < 3; ++axis) {
		HSlider *input = dimensions[axis];
		// Changing the range can clamp the previous preset's value.
		input->set_block_signals(true);
		input->set_step(is_rock ? 0.01 : 1.0);
		input->set_min(is_rock ? 0.05 : 1.0);
		input->set_value_no_signal(size[axis]);
		input->set_block_signals(false);
	}
	seed->set_value_no_signal(p_options["seed"]);
	for (const ParameterField &field : parameters) {
		const bool applicable = p_options.has(field.key);
		field.input->get_parent_control()->set_visible(applicable);
		if (applicable) {
			if (field.key == SNAME("resolution")) {
				field.input->set_block_signals(true);
				field.input->set_max(is_rock ? MountainGenerator::ROCK_MAX_RESOLUTION : 384);
				field.input->set_block_signals(false);
			}
			field.input->set_value_no_signal(p_options[field.key]);
		}
	}
	erosion_fields->get_parent_control()->set_visible(!is_rock);
	boulder_fields->get_parent_control()->set_visible(is_clump);
	scatter_fields->get_parent_control()->set_visible(is_clump);
	rock_profile_fields->get_parent_control()->set_visible(is_rock);
	rock_top_fields->get_parent_control()->set_visible(is_rock);
	save_button->set_text(is_rock ? vformat(TTR("Save %s..."), values["label"]) : TTR("Save Mountain..."));
	shape_options = _settings();
	_settings_changed();
}

void CrimsonMountainGeneratorEditorPlugin::_update_history_controls() {
	undo_button->set_disabled(!history->has_undo());
	redo_button->set_disabled(!history->has_redo());
}

void CrimsonMountainGeneratorEditorPlugin::_settings_changed() {
	save_button->set_disabled(true);
	preview_timer->start();
}

Dictionary CrimsonMountainGeneratorEditorPlugin::_settings() const {
	Dictionary options;
	options["preset"] = preset->get_selected_metadata();
	const Dictionary values = presets[options["preset"]];
	options["seed"] = int64_t(seed->get_value());
	options["size"] = Vector3(dimensions[0]->get_value(), dimensions[1]->get_value(), dimensions[2]->get_value());
	for (const ParameterField &field : parameters) {
		if (!values.has(field.key)) {
			continue;
		}
		if (values[field.key].get_type() == Variant::INT) {
			options[field.key] = int(field.input->get_value());
		} else {
			options[field.key] = field.input->get_value();
		}
	}
	return options;
}

void CrimsonMountainGeneratorEditorPlugin::_refresh_preview() {
	preview_timer->stop();
	generated_options = _settings();
	generated = MountainGenerator::generate(generated_options);
	preview_mountain->set_mesh(generated);
	_update_default_uv_scale();
	save_button->set_disabled(generated.is_null());
	if (generated.is_null()) {
		preview_panel->set_asset_bounds(AABB());
		status->set_text(TTRC("The preview mesh could not be generated."));
		return;
	}

	const AABB bounds = generated->get_aabb();
	const Vector3 focus = bounds.get_center();
	const real_t radius = MAX(bounds.size.length() * 0.5, 0.05);
	camera->set_perspective(42.0, radius * 0.02, radius * 10.0);
	preview_panel->set_asset_bounds(bounds);
	preview_panel->frame(focus, radius, Vector3(0.68, 0.59, 1.0).normalized(), 3.15);

	int64_t vertices = 0;
	int64_t triangles = 0;
	for (int surface = 0; surface < generated->get_surface_count(); ++surface) {
		const int surface_vertices = generated->surface_get_array_len(surface);
		const int indices = generated->surface_get_array_index_len(surface);
		vertices += surface_vertices;
		if (generated->surface_get_primitive_type(surface) == Mesh::PRIMITIVE_TRIANGLES) {
			triangles += (indices > 0 ? indices : surface_vertices) / 3;
		}
	}
	status->set_text(vformat(TTRC("%d vertices, %d triangles"), vertices, triangles));
}

void CrimsonMountainGeneratorEditorPlugin::_load_default_material() {
	default_material = MountainGenerator::load_default_material();
}

void CrimsonMountainGeneratorEditorPlugin::_update_default_uv_scale() {
	if (default_uv_state.is_empty() || generated.is_null() || !surface_material->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)) {
		return;
	}
	const Vector3 applied = default_uv_state[SNAME("applied_scale")];
	if (surface_material->get_uv1_scale() != applied) {
		// The author set a UV scale on the working copy.
		return;
	}

	const Vector3 next = MountainGenerator::get_default_uv_scale(default_material, generated_options, generated->get_aabb());
	if (next != applied) {
		// Material history shares this state with the stock working copy.
		default_uv_state[SNAME("applied_scale")] = next;
		surface_material->set_uv1_scale(next);
	}
}

void CrimsonMountainGeneratorEditorPlugin::_select_material(const Ref<Resource> &p_resource) {
	const Ref<WeatherMaterial3D> next = p_resource.is_valid() ? make_weather_material(p_resource) : copy_material(default_material);
	if (next.is_null()) {
		material_picker->set_edited_resource(surface_material);
		status->set_text(TTRC("Choose a WeatherMaterial3D, StandardMaterial3D, or ORMMaterial3D."));
		return;
	}
	history->create_action(TTR("Change Base Material"));
	const Dictionary next_uv_state = p_resource.is_null() ? make_default_uv_state(next) : Dictionary();
	history->add_do_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_surface_material).bind(next, next_uv_state));
	history->add_undo_method(callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_set_surface_material).bind(surface_material, default_uv_state));
	history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_set_surface_material(const Ref<WeatherMaterial3D> &p_material, const Dictionary &p_default_uv_state) {
	const Callable refresh = callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_refresh_base_color_picker);
	if (surface_material.is_valid()) {
		surface_material->disconnect_changed(refresh);
	}
	surface_material = p_material;
	default_uv_state = p_default_uv_state;
	_update_default_uv_scale();
	surface_material->connect_changed(refresh);
	material_picker->set_edited_resource(surface_material);
	material_inspector->edit(surface_material.ptr());
	_refresh_base_color_picker();
}

void CrimsonMountainGeneratorEditorPlugin::_select_base_color(const Ref<Resource> &p_resource) {
	const Ref<Texture2D> texture = p_resource;
	if (p_resource.is_valid() && texture.is_null()) {
		_refresh_base_color_picker();
		return;
	}
	const Ref<Texture2D> previous = surface_material->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
	if (texture == previous) {
		return;
	}
	const Callable refresh = callable_mp(material_inspector, &EditorInspector::update_property).bind("albedo_texture");
	history->create_action(TTR("Change Base Color Texture"));
	history->add_do_property(surface_material.ptr(), "albedo_texture", texture);
	history->add_undo_property(surface_material.ptr(), "albedo_texture", previous);
	history->add_do_method(refresh);
	history->add_undo_method(refresh);
	history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_refresh_base_color_picker() {
	const Ref<Texture2D> texture = surface_material->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
	if (base_color_picker->get_edited_resource() != texture) {
		base_color_picker->set_edited_resource(texture);
	}
	if (surface_material->get_authored_snow_projection().is_valid()) {
		const String bridge_path = "res://addons/dynamic_sky/surfaces/weather_standard_material.gd";
		if (weather_material_bridge.is_null() && ResourceLoader::exists(bridge_path, "Script")) {
			weather_material_bridge = ResourceLoader::load(bridge_path, "Script");
		}
		if (weather_material_bridge.is_valid() && weather_material_bridge->has_static_method(SNAME("create_render_material"))) {
			if (preview_render_material.is_valid()) {
				const bool synced = weather_material_bridge->call(SNAME("sync_render_material"), surface_material, preview_render_material);
				if (!synced) {
					preview_render_material.unref();
				}
			}
			if (preview_render_material.is_null()) {
				preview_render_material = weather_material_bridge->call(SNAME("create_render_material"), surface_material);
			}
		}
	} else {
		preview_render_material.unref();
	}
	preview_mountain->set_material_override(preview_render_material.is_valid() ? Ref<Material>(preview_render_material) : Ref<Material>(surface_material));
}

void CrimsonMountainGeneratorEditorPlugin::_set_preview_background(const Color &p_color) {
	camera->get_environment()->set_bg_color(Color(p_color, 1.0));
}

void CrimsonMountainGeneratorEditorPlugin::_store_preview_background() {
	EditorSettings::get_singleton()->set_project_metadata(
			"crimson_authoring", "mountain_preview_background", camera->get_environment()->get_bg_color());
}

void CrimsonMountainGeneratorEditorPlugin::_reroll_seed() {
	Dictionary next = _settings();
	next["seed"] = int64_t(1 + Math::rand() % 2147483647);
	_record_shape_options(next, TTR("Reroll Seed"));
}

void CrimsonMountainGeneratorEditorPlugin::_choose_save_path() {
	if (save_button->is_disabled()) {
		return;
	}
	const String destination = "res://world";
	if (DirAccess::exists(destination)) {
		save_dialog->set_current_dir(destination);
	}
	const String id = generated_options["preset"];
	const Dictionary values = presets[id];
	const bool is_rock = values.get("is_rock", false);
	const String slug = id.to_snake_case().replace("_", "-");
	const String filename = is_rock ? slug : "mountain-" + slug;
	save_dialog->set_title(is_rock ? vformat(TTR("Save %s"), values["label"]) : TTR("Save Mountain"));
	save_dialog->clear_filters();
	save_dialog->add_filter("*.tscn", is_rock ? TTR("Rock Scene") : TTR("Mountain Scene"));
	save_dialog->add_filter("*.res", is_rock ? TTR("Rock Mesh Geometry") : TTR("Mountain Mesh Geometry"));
	save_dialog->set_current_file(vformat("%s-%d.tscn", filename, int64_t(generated_options["seed"])));
	save_dialog->popup_file_dialog();
}

void CrimsonMountainGeneratorEditorPlugin::_save_asset(const String &p_path) {
	ERR_FAIL_COND(generated.is_null());
	const String extension = p_path.get_extension().to_lower();
	const String asset_name = p_path.get_file().get_basename();
	Ref<ArrayMesh> export_mesh = generated->duplicate();
	export_mesh->set_name(asset_name);
	export_mesh->set_meta(SNAME("mountain_generation_settings"), generated_options.duplicate(true));
	const Ref<WeatherMaterial3D> base = copy_material(surface_material);
	export_mesh->surface_set_material(0, base);

	Error result = ERR_FILE_UNRECOGNIZED;
	if (extension == "res") {
		result = ResourceSaver::save(export_mesh, p_path, ResourceSaver::FLAG_COMPRESS);
	} else if (extension == "tscn") {
		const String id = generated_options["preset"];
		const Dictionary values = presets[id];
		const bool is_rock = values.get("is_rock", false);
		MeshInstance3D *authored = memnew(MeshInstance3D);
		authored->set_name(is_rock ? id.to_pascal_case() : String("Mountain"));
		authored->set_mesh(export_mesh);
		authored->set_material_override(base);
		Ref<PackedScene> packed;
		packed.instantiate();
		result = packed->pack(authored);
		memdelete(authored);
		if (result == OK) {
			result = ResourceSaver::save(packed, p_path);
		}
	}
	if (result != OK) {
		status->set_text(vformat(TTRC("Could not save %s: %s"), p_path.get_file(), error_names[result]));
		return;
	}
	EditorFileSystem::get_singleton()->update_file(p_path);
	status->set_text(vformat(TTRC("Saved %s"), p_path.get_file()));
}

void CrimsonMountainGeneratorEditorPlugin::_reroll_formation_seed(ObjectID p_formation) {
	RockFormation *formation = ObjectDB::get_instance<RockFormation>(p_formation);
	if (!formation || !formation->is_inside_tree()) {
		return;
	}
	EditorUndoRedoManager *scene_history = get_undo_redo();
	scene_history->create_action(TTR("Reroll Formation Seed"), UndoRedo::MERGE_DISABLE, formation);
	scene_history->add_do_method(formation, SNAME("set_seed"), int64_t(1 + Math::rand() % 2147483647));
	scene_history->add_undo_method(formation, SNAME("set_seed"), formation->get_seed());
	scene_history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_toggle_density_picker(ObjectID p_formation, ObjectID p_button) {
	const bool was_active = density_pick_target == p_formation;
	_cancel_density_picker();
	if (was_active) {
		return;
	}
	RockFormation *formation = ObjectDB::get_instance<RockFormation>(p_formation);
	Button *button = ObjectDB::get_instance<Button>(p_button);
	if (!formation || !formation->is_inside_tree() || !button) {
		return;
	}
	const Ref<Material> material = formation->get_effective_material();
	if (material.is_valid() && !Object::cast_to<BaseMaterial3D>(material.ptr())) {
		button->set_pressed_no_signal(false);
		EditorToaster::get_singleton()->popup_str(TTR("Use a standard PBR material to match texture density."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	density_pick_target = p_formation;
	density_pick_button = p_button;
	button->set_pressed_no_signal(true);
	set_process_input(true);
	EditorToaster::get_singleton()->popup_str(TTR("Click another textured mesh in the 3D viewport. Press Esc to cancel."));
}

void CrimsonMountainGeneratorEditorPlugin::_cancel_density_picker() {
	if (Button *button = ObjectDB::get_instance<Button>(density_pick_button)) {
		button->set_pressed_no_signal(false);
	}
	density_pick_target = ObjectID();
	density_pick_button = ObjectID();
	set_process_input(cliff_draw_target.is_valid());
}

void CrimsonMountainGeneratorEditorPlugin::_density_selection_changed() {
	if (cliff_draw_target.is_valid()) {
		Node *cliff = cliff_in_edited_scene(cliff_draw_target);
		if (!cliff || !EditorInterface::get_singleton()->get_selection()->is_selected(cliff)) {
			_cancel_cliff_draw();
		}
	}
	if (density_pick_target.is_null()) {
		return;
	}
	Node *target = ObjectDB::get_instance<Node>(density_pick_target);
	if (!target || !EditorInterface::get_singleton()->get_selection()->is_selected(target)) {
		_cancel_density_picker();
	}
}

void CrimsonMountainGeneratorEditorPlugin::input(const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && key->get_keycode() == Key::ESCAPE) {
		if (cliff_draw_target.is_valid()) {
			_cancel_cliff_draw();
			get_viewport()->set_input_as_handled();
			return;
		}
		if (density_pick_target.is_null()) {
			return;
		}
		_cancel_density_picker();
		get_viewport()->set_input_as_handled();
		return;
	}
	if (cliff_draw_camera.is_valid()) {
		const Ref<InputEventMouseButton> button = p_event;
		if (button.is_valid() && button->get_button_index() == MouseButton::LEFT && !button->is_pressed()) {
			// Let the active 3D viewport sample the release first. This is the fallback
			// when the release happens over a dock or across a split viewport boundary.
			callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_finish_cliff_stroke).call_deferred();
		}
	}
}

EditorPlugin::AfterGUIInput CrimsonMountainGeneratorEditorPlugin::forward_3d_gui_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	if (cliff_draw_target.is_valid()) {
		return _cliff_draw_input(p_camera, p_event);
	}
	if (density_pick_target.is_null()) {
		return AFTER_GUI_INPUT_PASS;
	}
	RockFormation *target = ObjectDB::get_instance<RockFormation>(density_pick_target);
	const Button *button = ObjectDB::get_instance<Button>(density_pick_button);
	Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
	if (!scene || !target || !button || !button->is_visible_in_tree() || (scene != target && !scene->is_ancestor_of(target))) {
		_cancel_density_picker();
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> mouse = p_event;
	if (mouse.is_null() || mouse->get_button_index() != MouseButton::LEFT || !mouse->is_pressed()) {
		return AFTER_GUI_INPUT_PASS;
	}

	const Vector3 eye = p_camera->project_ray_origin(mouse->get_position());
	const Vector3 direction = p_camera->project_ray_normal(mouse->get_position());
	const Transform3D camera_transform = p_camera->get_camera_transform();
	const Vector3 forward = -camera_transform.basis.get_column(2).normalized();
	const real_t depth_rate = direction.dot(forward);
	if (depth_rate <= 0.0) {
		return AFTER_GUI_INPUT_STOP;
	}
	const real_t eye_depth = (eye - camera_transform.origin).dot(forward);
	const real_t near_depth = MAX(eye_depth, p_camera->get_near());
	const Vector3 origin = eye + direction * ((near_depth - eye_depth) / depth_rate);
	const Ref<World3D> world = p_camera->get_world_3d();
	DensitySurfaceHit hit;
	hit.distance = (p_camera->get_far() - near_depth) / depth_rate;
	const Vector<ObjectID> nearby = RenderingServer::get_singleton()->instances_cull_ray(origin, origin + direction * hit.distance, world->get_scenario());
	for (const ObjectID id : nearby) {
		MeshInstance3D *mesh = ObjectDB::get_instance<MeshInstance3D>(id);
		if (mesh && mesh->is_visible_in_tree() && (mesh->get_layer_mask() & p_camera->get_cull_mask()) && (mesh == scene || scene->is_ancestor_of(mesh))) {
			find_density_surface(mesh, origin, direction, hit);
		}
	}
	const double density = hit.instance && hit.instance != target ? measure_texture_density(hit) : 0.0;
	if (!Math::is_finite(density) || density <= 0.0) {
		EditorToaster::get_singleton()->popup_str(TTR("Pick another mesh with a measurable texture mapping."), EditorToaster::SEVERITY_WARNING);
		return AFTER_GUI_INPUT_STOP;
	}

	_cancel_density_picker();
	EditorUndoRedoManager *scene_history = get_undo_redo();
	scene_history->create_action(TTR("Match Formation Texture Density"), UndoRedo::MERGE_DISABLE, target);
	scene_history->add_do_method(target, SNAME("set_texture_density"), density);
	scene_history->add_undo_method(target, SNAME("set_texture_density"), target->get_texture_density());
	scene_history->commit_action();
	EditorToaster::get_singleton()->popup_str(vformat(TTR("Texture density set to %s texels/m."), String::num(target->get_texture_density(), 1)));
	return AFTER_GUI_INPUT_STOP;
}

void CrimsonMountainGeneratorEditorPlugin::_toggle_cliff_draw(ObjectID p_formation, ObjectID p_button) {
	const bool already_armed = cliff_draw_target == p_formation;
	_cancel_cliff_draw();
	_cancel_density_picker();
	Button *button = ObjectDB::get_instance<Button>(p_button);
	CliffScree *formation = cliff_in_edited_scene(p_formation);
	if (!button) {
		return;
	}
	if (already_armed || !formation || !formation->is_inside_tree() || !EditorInterface::get_singleton()->get_selection()->is_selected(formation)) {
		button->set_pressed_no_signal(false);
		return;
	}
	cliff_draw_target = p_formation;
	cliff_draw_button = p_button;
	button->set_pressed_no_signal(true);
	set_process_input(true);
	const bool drift = Object::cast_to<SnowDrift>(formation) != nullptr;
	EditorToaster::get_singleton()->popup_str(drift ?
			TTR("Trace along the base of an obstacle or a shoreline. Release to finish or press Esc to cancel.") :
			TTR("Drag across Landscape or a visible mesh. Release to finish or press Esc to cancel."));
}

void CrimsonMountainGeneratorEditorPlugin::_cancel_cliff_draw() {
	if (Button *button = ObjectDB::get_instance<Button>(cliff_draw_button)) {
		button->set_pressed_no_signal(false);
	}
	if (cliff_draw_preview.is_valid()) {
		if (Node3D *preview = ObjectDB::get_instance<Node3D>(cliff_draw_preview)) {
			preview->hide();
			preview->queue_free();
		}
		if (CliffScree *formation = ObjectDB::get_instance<CliffScree>(cliff_draw_target)) {
			RenderingServer::get_singleton()->instance_set_visible(formation->get_instance(), formation->is_visible_in_tree());
		}
	}
	const bool had_stroke = !cliff_samples.is_empty();
	cliff_draw_target = ObjectID();
	cliff_draw_button = ObjectID();
	cliff_draw_camera = ObjectID();
	cliff_draw_surface = ObjectID();
	cliff_draw_preview = ObjectID();
	cliff_preview_at = 0;
	cliff_draw_terrains.clear();
	cliff_samples.clear();
	cliff_sample_pixel = Vector2();
	cliff_stroke_blocked = false;
	set_process_input(density_pick_target.is_valid());
	if (had_stroke) {
		update_overlays();
	}
}

void CrimsonMountainGeneratorEditorPlugin::_clear_cliff_stroke(ObjectID p_formation) {
	CliffScree *formation = cliff_in_edited_scene(p_formation);
	if (!formation || formation->get_points().size() < 2) {
		return;
	}
	if (cliff_draw_target == p_formation) {
		_cancel_cliff_draw();
	}
	EditorUndoRedoManager *scene_history = get_undo_redo();
	const bool drift = Object::cast_to<SnowDrift>(formation) != nullptr;
	scene_history->create_action(drift ? TTR("Clear Drift Stroke") : TTR("Clear Cliff and Scree Stroke"), UndoRedo::MERGE_DISABLE, formation);
	scene_history->add_do_method(formation, SNAME("set_stroke_support"), NodePath(), Dictionary());
	scene_history->add_do_method(formation, SNAME("set_stroke"), PackedVector3Array(), PackedVector2Array(), PackedVector2Array());
	scene_history->add_do_method(formation, SNAME("notify_property_list_changed"));
	scene_history->add_undo_method(formation, SNAME("set_stroke_support"), formation->get_stroke_support(), formation->get_stroke_contacts());
	scene_history->add_undo_method(formation, SNAME("set_stroke"), formation->get_points(), formation->get_grades(), formation->get_outer_grades());
	scene_history->add_undo_method(formation, SNAME("notify_property_list_changed"));
	scene_history->commit_action();
}

void CrimsonMountainGeneratorEditorPlugin::_apply_drift_footprint(ObjectID p_formation) {
	SnowDrift *drift = Object::cast_to<SnowDrift>(cliff_in_edited_scene(p_formation));
	if (!drift || !drift->is_inside_world() || drift->get_points().size() < 2) {
		return;
	}
	if (cliff_draw_target == p_formation) {
		_cancel_cliff_draw();
	}
	drift->refresh_mesh();
	EditorToaster *messages = EditorToaster::get_singleton();
	Terrain *terrain = find_drift_landscape(*drift);
	if (!terrain) {
		messages->popup_str(TTR("Load the Landscape cells under the drift and place its footprint against the terrain."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	if (!terrain->can_edit_paint_targets()) {
		messages->popup_str(TTR("Select an editable Landscape Paint layer before applying the footprint."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	const StringName target = terrain->get_editor_snow_footprint_target();
	if (target.is_empty()) {
		messages->popup_str(TTR("Landscape Paint needs the Powder Snow material to apply this footprint."), EditorToaster::SEVERITY_WARNING);
		return;
	}

	const Dictionary previous_weights = terrain->get_paint_weights();
	const Ref<Material> previous_material = terrain->get_paint_target_material(target);
	const Rect2i changed = terrain->blend_editor_snow_footprint(*drift, target);
	const Dictionary weights = terrain->get_paint_weights();
	const Ref<Material> material = terrain->get_paint_target_material(target);
	if (!changed.has_area() && previous_weights == weights && previous_material == material) {
		messages->popup_str(TTR("The footprint left Landscape Paint unchanged. Check the terrain contact and the active paint layer."));
		return;
	}

	EditorUndoRedoManager *undo = get_undo_redo();
	undo->create_action(TTR("Apply Snowdrift Footprint"), UndoRedo::MERGE_DISABLE, terrain);
	if (previous_material != material) {
		undo->add_do_method(terrain, SNAME("set_paint_target_material"), target, material);
		undo->add_undo_method(terrain, SNAME("set_paint_target_material"), target, previous_material);
	}
	undo->add_do_method(terrain, SNAME("set_paint_weights"), weights);
	undo->add_undo_method(terrain, SNAME("set_paint_weights"), previous_weights);
	undo->commit_action(false);
	messages->popup_str(TTR("Applied drift footprint to Landscape Paint."));
}

void CrimsonMountainGeneratorEditorPlugin::_sample_cliff_stroke(Node3D *p_surface, Camera3D *p_camera, const Vector2 &p_pixel, const Vector3 &p_hit) {
	const Vector3 from = cliff_samples[cliff_samples.size() - 1];
	const real_t distance = Vector2(p_hit.x - from.x, p_hit.z - from.z).length();
	if (distance < 0.70) {
		return;
	}
	const int steps = int(Math::ceil(distance));
	const Vector2 start_pixel = cliff_sample_pixel;
	const bool terrain = Object::cast_to<Terrain>(p_surface) != nullptr;
	CliffScree *formation = cliff_in_edited_scene(cliff_draw_target);
	if (!formation) {
		return;
	}
	// Intermediate rays keep a fast drag from bridging a gap in the surface.
	for (int index = 1; index <= steps; ++index) {
		if (cliff_samples.size() >= MAX_CLIFF_STROKE_SAMPLES) {
			cliff_stroke_blocked = true;
			EditorToaster::get_singleton()->popup_str(TTR("This stroke has reached its length limit. Release to keep it, then begin a new formation."));
			break;
		}
		const real_t weight = real_t(index) / steps;
		const Vector2 pixel = start_pixel.lerp(p_pixel, weight);
		Vector3 ground = p_hit;
		if (index != steps) {
			const bool hit = terrain ? probe_cliff_height(p_surface, from.lerp(p_hit, weight), 0.0, ground) :
					pick_cliff_surface(formation, p_camera, pixel, cliff_draw_terrains, ground, p_surface) != nullptr;
			if (!hit) {
				cliff_stroke_blocked = true;
				break;
			}
		}
		cliff_samples.push_back(ground);
		cliff_sample_pixel = pixel;
	}
	update_overlays();
	_update_cliff_stroke_preview(p_surface);
}

void CrimsonMountainGeneratorEditorPlugin::_build_cliff_path(Node3D *p_surface, const Transform3D &p_placement, PackedVector3Array &r_points, PackedVector2Array &r_grades, PackedVector2Array &r_outer_grades) const {
	const Transform3D to_local = p_placement.affine_inverse();
	const bool terrain = Object::cast_to<Terrain>(p_surface) != nullptr;
	const bool use_adjacent_terrain = !terrain && ObjectDB::get_instance<SnowDrift>(cliff_draw_target);
	const Ref<World3D> support_world = use_adjacent_terrain ? p_surface->get_world_3d() : Ref<World3D>();
	const auto probe_grade = [&](const Vector3 &p_local, real_t p_range, Vector3 &r_hit) {
		const Vector3 world = p_placement.xform(p_local);
		if (probe_cliff_height(p_surface, world, p_range * 3.0, r_hit)) {
			return true;
		}
		if (use_adjacent_terrain) {
			real_t nearest = p_range;
			bool found = false;
			for (const ObjectID &id : cliff_draw_terrains) {
				const Terrain *candidate = ObjectDB::get_instance<Terrain>(id);
				Vector3 hit;
				if (candidate && candidate->is_inside_world() && candidate->is_visible_in_tree() && candidate->get_world_3d() == support_world &&
						probe_drift_landscape(candidate, world, nearest, hit)) {
					r_hit = hit;
					nearest = Math::abs(hit.y - world.y);
					found = true;
				}
			}
			return found;
		}
		return false;
	};
	const int count = cliff_samples.size();
	r_points.resize(count);
	r_grades.resize(count);
	r_outer_grades.resize(count);
	for (int index = 0; index < count; ++index) {
		r_points.set(index, to_local.xform(cliff_samples[index]));
	}
	for (int index = 0; index < count; ++index) {
		const Vector3 point = r_points[index];
		const Vector3 tangent = r_points[MIN(index + 1, count - 1)] - r_points[MAX(index - 1, 0)];
		const Vector3 right = tangent.cross(Vector3(0, 1, 0)).normalized();
		constexpr real_t near_distance = 2.0;
		constexpr real_t outer_distance = 8.0;
		Vector2 grade;
		Vector2 outer_grade;
		Vector3 hit;
		for (int side = 0; side < 2; ++side) {
			const Vector3 offset = side == 0 ? right : -right;
			const real_t world_step = p_placement.basis.xform(offset).length();
			const bool near_hit = probe_grade(point + offset * near_distance, near_distance * world_step, hit);
			if (near_hit) {
				grade[side] = CLAMP((to_local.xform(hit).y - point.y) / near_distance, real_t(-64), real_t(64));
			}
			if ((terrain || near_hit || use_adjacent_terrain) && probe_grade(point + offset * outer_distance, outer_distance * world_step, hit)) {
				outer_grade[side] = CLAMP((to_local.xform(hit).y - point.y) / outer_distance, real_t(-64), real_t(64));
				if (!near_hit) {
					grade[side] = outer_grade[side];
				}
			} else {
				outer_grade[side] = grade[side];
			}
		}
		r_grades.set(index, grade);
		r_outer_grades.set(index, outer_grade);
	}
}

void CrimsonMountainGeneratorEditorPlugin::_update_cliff_stroke_preview(Node3D *p_surface) {
	const uint64_t now = Time::get_singleton()->get_ticks_msec();
	if (cliff_samples.size() < 2 || now < cliff_preview_at) {
		return;
	}
	CliffScree *formation = cliff_in_edited_scene(cliff_draw_target);
	if (!formation) {
		return;
	}
	const Transform3D original = formation->get_global_transform();
	if (Math::is_zero_approx(original.basis.determinant())) {
		return;
	}
	cliff_preview_at = now + 70;
	const Transform3D placed(original.basis, cliff_samples[0]);
	PackedVector3Array points;
	PackedVector2Array grades;
	PackedVector2Array outer_grades;
	_build_cliff_path(p_surface, placed, points, grades, outer_grades);
	CliffScree *preview = ObjectDB::get_instance<CliffScree>(cliff_draw_preview);
	if (!preview) {
		preview = Object::cast_to<CliffScree>(formation->duplicate(0));
		if (!preview) {
			return;
		}
		while (preview->get_child_count() > 0) {
			memdelete(preview->get_child(0));
		}
		preview->set_name("CliffStrokePreview");
		preview->set_scene_file_path(String());
		preview->set_disable_gizmos(true);
		preview->set_as_top_level(false);
#ifndef PHYSICS_3D_DISABLED
		preview->set_generate_collision(false);
#endif
		preview->set_transform(original.affine_inverse() * placed);
		preview->set_stroke_support(NodePath());
		preview->set_stroke(PackedVector3Array(), PackedVector2Array());
		formation->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		preview->set_stroke_support(preview->get_path_to(p_surface));
		cliff_draw_preview = preview->get_instance_id();
		// Change only the render instance so the authored node stays untouched until release.
		RenderingServer::get_singleton()->instance_set_visible(formation->get_instance(), false);
	}
	preview->set_stroke(points, grades, outer_grades);
}

void CrimsonMountainGeneratorEditorPlugin::_finish_cliff_stroke() {
	if (cliff_draw_camera.is_null()) {
		return;
	}
	CliffScree *formation = cliff_in_edited_scene(cliff_draw_target);
	Node3D *surface = ObjectDB::get_instance<Node3D>(cliff_draw_surface);
	if (!formation || !formation->is_inside_tree() || !surface || !surface->is_inside_tree() || cliff_samples.size() < 2) {
		_cancel_cliff_draw();
		return;
	}
	const Transform3D previous = formation->get_global_transform();
	const Transform3D placed(previous.basis, cliff_samples[0]);
	if (Math::is_zero_approx(placed.basis.determinant())) {
		_cancel_cliff_draw();
		EditorToaster::get_singleton()->popup_str(TTR("Give the formation a nonzero scale before drawing."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	PackedVector3Array points;
	PackedVector2Array grades;
	PackedVector2Array outer_grades;
	_build_cliff_path(surface, placed, points, grades, outer_grades);
	const NodePath support = formation->get_path_to(surface);
	const bool was_empty = formation->get_points().size() < 2;
	_cancel_cliff_draw();
	EditorUndoRedoManager *scene_history = get_undo_redo();
	const bool drift = Object::cast_to<SnowDrift>(formation) != nullptr;
	scene_history->create_action(drift ? TTR("Draw Drift") : TTR("Draw Cliff and Scree"), UndoRedo::MERGE_DISABLE, formation);
	scene_history->add_do_method(formation, SNAME("set_global_transform"), placed);
	scene_history->add_do_method(formation, SNAME("set_stroke_support"), support, Dictionary());
	scene_history->add_do_method(formation, SNAME("set_stroke"), points, grades, outer_grades);
	scene_history->add_undo_method(formation, SNAME("set_global_transform"), previous);
	scene_history->add_undo_method(formation, SNAME("set_stroke_support"), formation->get_stroke_support(), formation->get_stroke_contacts());
	scene_history->add_undo_method(formation, SNAME("set_stroke"), formation->get_points(), formation->get_grades(), formation->get_outer_grades());
	if (was_empty) {
		scene_history->add_do_method(formation, SNAME("notify_property_list_changed"));
		scene_history->add_undo_method(formation, SNAME("notify_property_list_changed"));
	}
	scene_history->commit_action();
}

EditorPlugin::AfterGUIInput CrimsonMountainGeneratorEditorPlugin::_cliff_draw_input(Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	CliffScree *formation = cliff_in_edited_scene(cliff_draw_target);
	const Button *draw = ObjectDB::get_instance<Button>(cliff_draw_button);
	if (!formation || !formation->is_inside_tree() || !draw || !draw->is_visible_in_tree()) {
		_cancel_cliff_draw();
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid() && key->is_pressed() && key->get_keycode() == Key::ESCAPE) {
		_cancel_cliff_draw();
		return AFTER_GUI_INPUT_STOP;
	}
	const Ref<InputEventMouseButton> button = p_event;
	if (cliff_draw_camera.is_null()) {
		if (button.is_null() || button->get_button_index() != MouseButton::LEFT || !button->is_pressed() || button->is_alt_pressed()) {
			return AFTER_GUI_INPUT_PASS;
		}
		cliff_draw_terrains.clear();
		Node *scene = EditorInterface::get_singleton()->get_edited_scene_root();
		if (Object::cast_to<Terrain>(scene)) {
			cliff_draw_terrains.push_back(scene->get_instance_id());
		}
		const TypedArray<Node> terrains = scene->find_children("*", "Terrain", true, false);
		for (int i = 0; i < terrains.size(); ++i) {
			const Node *terrain = Object::cast_to<Terrain>(terrains[i]);
			if (terrain) {
				cliff_draw_terrains.push_back(terrain->get_instance_id());
			}
		}
		Vector3 hit;
		if (Node3D *surface = pick_cliff_surface(formation, p_camera, button->get_position(), cliff_draw_terrains, hit, nullptr)) {
			cliff_draw_camera = p_camera->get_instance_id();
			cliff_draw_surface = surface->get_instance_id();
			cliff_samples.push_back(hit);
			cliff_sample_pixel = button->get_position();
			update_overlays();
		} else {
			EditorToaster::get_singleton()->popup_str(TTR("Start the stroke on visible Landscape or a mesh in the edited scene."), EditorToaster::SEVERITY_WARNING);
		}
		return AFTER_GUI_INPUT_STOP;
	}
	if (cliff_draw_camera != p_camera->get_instance_id()) {
		return AFTER_GUI_INPUT_PASS;
	}
	Node3D *surface = ObjectDB::get_instance<Node3D>(cliff_draw_surface);
	if (!surface || !surface->is_inside_tree()) {
		_cancel_cliff_draw();
		return AFTER_GUI_INPUT_STOP;
	}
	const Ref<InputEventMouseMotion> motion = p_event;
	const bool released = button.is_valid() && button->get_button_index() == MouseButton::LEFT && !button->is_pressed();
	if (motion.is_null() && !released) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (!cliff_stroke_blocked) {
		Vector3 hit;
		const Vector2 pixel = released ? button->get_position() : motion->get_position();
		if (pick_cliff_surface(formation, p_camera, pixel, cliff_draw_terrains, hit, surface)) {
			_sample_cliff_stroke(surface, p_camera, pixel, hit);
		} else {
			cliff_stroke_blocked = true;
			update_overlays();
		}
	}
	if (released) {
		_finish_cliff_stroke();
	}
	return AFTER_GUI_INPUT_STOP;
}

void CrimsonMountainGeneratorEditorPlugin::forward_3d_force_draw_over_viewport(Control *p_overlay) {
	Camera3D *stroke_camera = ObjectDB::get_instance<Camera3D>(cliff_draw_camera);
	if (!stroke_camera || cliff_samples.is_empty()) {
		return;
	}
	Node3DEditor *editor = Node3DEditor::get_singleton();
	for (unsigned int index = 0; index < Node3DEditor::VIEWPORTS_COUNT; ++index) {
		Node3DEditorViewport *view = editor->get_editor_viewport(index);
		if (view->get_camera_3d() == stroke_camera && view->get_surface() == p_overlay) {
			const Color color = cliff_stroke_blocked ? Color(1.0, 0.67, 0.35) : Color(1.0, 0.87, 0.49);
			for (int sample = 1; sample < cliff_samples.size(); ++sample) {
				const Vector3 a = cliff_samples[sample - 1];
				const Vector3 b = cliff_samples[sample];
				if (!stroke_camera->is_position_behind(a) && !stroke_camera->is_position_behind(b)) {
					p_overlay->draw_line(stroke_camera->unproject_position(a), stroke_camera->unproject_position(b), color, 2.0 * EDSCALE, true);
				}
			}
			const Vector3 last = cliff_samples[cliff_samples.size() - 1];
			if (!stroke_camera->is_position_behind(last)) {
				p_overlay->draw_circle(stroke_camera->unproject_position(last), 3.5 * EDSCALE, color, true, -1.0, true);
			}
			return;
		}
	}
}

void CrimsonMountainGeneratorEditorPlugin::_choose_cliff_save_path(ObjectID p_formation) {
	const CliffScree *formation = cliff_in_edited_scene(p_formation);
	if (!formation || !formation->is_inside_tree()) {
		return;
	}
	const bool drift = Object::cast_to<SnowDrift>(formation) != nullptr;
	if (formation->get_points().size() < 2) {
		EditorToaster::get_singleton()->popup_str(drift ? TTR("Draw a drift before saving it.") : TTR("Draw a cliff on the terrain before saving it."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	if (!cliff_save_dialog) {
		cliff_save_dialog = memnew(EditorFileDialog);
		cliff_save_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
		cliff_save_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
		cliff_save_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_save_cliff_scene));
		EditorInterface::get_singleton()->get_base_control()->add_child(cliff_save_dialog);
	}
	cliff_save_dialog->set_name(drift ? "SnowDriftSaveDialog" : "CliffScreeSaveDialog");
	cliff_save_dialog->set_title(drift ? TTRC("Save Drift Scene") : TTRC("Save Cliff Scene"));
	cliff_save_dialog->clear_filters();
	cliff_save_dialog->add_filter("*.tscn", drift ? TTRC("Drift Scene") : TTRC("Cliff and Scree Scene"));
	cliff_to_save = p_formation;
	const String scene_path = EditorInterface::get_singleton()->get_edited_scene_root()->get_scene_file_path();
	cliff_save_dialog->set_current_dir(scene_path.is_empty() ? "res://" : scene_path.get_base_dir());
	String name = formation->get_name();
	if (name == formation->get_class()) {
		name = drift ? TTR("Snowdrift") : CliffScree::preset_label(formation->get_preset());
	}
	cliff_save_dialog->set_current_file(name.to_snake_case().replace("_", "-").validate_filename() + ".tscn");
	cliff_save_dialog->popup_file_dialog();
}

void CrimsonMountainGeneratorEditorPlugin::_save_cliff_scene(const String &p_path) {
	CliffScree *formation = cliff_in_edited_scene(cliff_to_save);
	cliff_to_save = ObjectID();
	EditorToaster *messages = EditorToaster::get_singleton();
	if (!formation || !formation->is_inside_tree()) {
		messages->popup_str(TTR("The formation is no longer in the current scene."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	const bool drift = Object::cast_to<SnowDrift>(formation) != nullptr;
	const String path = p_path.simplify_path();
	if (path.get_extension().to_lower() != "tscn") {
		messages->popup_str(drift ? TTR("Save the drift as a .tscn scene.") : TTR("Save the cliff as a .tscn scene."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	const Ref<DirAccess> resources = DirAccess::create(DirAccess::ACCESS_RESOURCES);
	const bool case_sensitive = resources->is_case_sensitive(path.get_base_dir());
	for (const String &open_scene : EditorInterface::get_singleton()->get_open_scenes()) {
		const String open_path = open_scene.simplify_path();
		if (case_sensitive ? path == open_path : path.nocasecmp_to(open_path) == 0) {
			messages->popup_str(TTR("Choose a different path. This scene is open in the editor."), EditorToaster::SEVERITY_WARNING);
			return;
		}
	}
	const Error error = formation->save_cliff_scene(path);
	if (error != OK) {
		messages->popup_str(vformat(TTR("Could not save %s (%s)."), path.get_file(), error_names[error]), EditorToaster::SEVERITY_ERROR);
		return;
	}
	EditorFileSystem::get_singleton()->update_file(path);
	messages->popup_str(vformat(drift ? TTR("Saved drift scene %s.") : TTR("Saved cliff scene %s."), path.get_file()));
}

void CrimsonMountainGeneratorEditorPlugin::_choose_formation_save_path(ObjectID p_formation) {
	const RockFormation *formation = ObjectDB::get_instance<RockFormation>(p_formation);
	if (!formation || !formation->is_inside_tree()) {
		return;
	}
	if (!formation_save_dialog) {
		formation_save_dialog = memnew(EditorFileDialog);
		formation_save_dialog->set_name("RockFormationSaveDialog");
		formation_save_dialog->set_title(TTRC("Save Formation Scene"));
		formation_save_dialog->set_access(EditorFileDialog::ACCESS_RESOURCES);
		formation_save_dialog->set_file_mode(EditorFileDialog::FILE_MODE_SAVE_FILE);
		formation_save_dialog->add_filter("*.tscn", TTRC("Rock Formation Scene"));
		formation_save_dialog->connect(SNAME("file_selected"), callable_mp(this, &CrimsonMountainGeneratorEditorPlugin::_save_formation_scene));
		EditorInterface::get_singleton()->get_base_control()->add_child(formation_save_dialog);
	}
	formation_to_save = p_formation;
	const Node *scene_root = EditorInterface::get_singleton()->get_edited_scene_root();
	if (scene_root && !scene_root->get_scene_file_path().is_empty()) {
		formation_save_dialog->set_current_dir(scene_root->get_scene_file_path().get_base_dir());
	}
	String name = formation->get_name();
	if (name == formation->get_class()) {
		name = String(formation->get_preset()) + "-" + itos(formation->get_seed());
	}
	formation_save_dialog->set_current_file(name.to_snake_case().replace("_", "-").validate_filename() + ".tscn");
	formation_save_dialog->popup_file_dialog();
}

void CrimsonMountainGeneratorEditorPlugin::_save_formation_scene(const String &p_path) {
	EditorToaster *messages = EditorToaster::get_singleton();
	RockFormation *formation = ObjectDB::get_instance<RockFormation>(formation_to_save);
	formation_to_save = ObjectID();
	if (!formation || !formation->is_inside_tree()) {
		messages->popup_str(TTR("The formation is no longer in the scene."), EditorToaster::SEVERITY_WARNING);
		return;
	}
	const String path = p_path.simplify_path();
	const Ref<DirAccess> resources = DirAccess::create(DirAccess::ACCESS_RESOURCES);
	const bool case_sensitive = resources->is_case_sensitive(path.get_base_dir());
	for (const String &open_scene : EditorInterface::get_singleton()->get_open_scenes()) {
		const String open_path = open_scene.simplify_path();
		const bool same_path = case_sensitive ? path == open_path : path.nocasecmp_to(open_path) == 0;
		if (same_path) {
			messages->popup_str(TTR("Choose a different path. This scene is open in the editor."), EditorToaster::SEVERITY_WARNING);
			return;
		}
	}
	if (path.get_extension().to_lower() != "tscn") {
		messages->popup_str(TTR("Save the formation as a .tscn scene."), EditorToaster::SEVERITY_WARNING);
		return;
	}

	formation->refresh_mesh();
	Node3D *asset = formation->get_mesh().is_valid() ? Object::cast_to<Node3D>(formation->duplicate(0)) : nullptr;
	if (!asset) {
		messages->popup_str(TTR("Could not generate the formation scene."), EditorToaster::SEVERITY_ERROR);
		return;
	}
	// Save the formation itself with its authored rotation and scale, rooted at the origin.
	asset->set_scene_file_path(String());
	asset->set_position(Vector3());
	while (asset->get_child_count() > 0) {
		memdelete(asset->get_child(0));
	}
	Ref<PackedScene> packed;
	packed.instantiate();
	Error result = packed->pack(asset);
	memdelete(asset);
	if (result == OK) {
		result = ResourceSaver::save(packed, path);
	}
	if (result != OK) {
		messages->popup_str(vformat(TTR("Could not save %s (%s)."), path.get_file(), error_names[result]), EditorToaster::SEVERITY_ERROR);
		return;
	}
	EditorFileSystem::get_singleton()->update_file(path);
	messages->popup_str(vformat(TTR("Saved formation scene %s."), path.get_file()));
}

#endif // TOOLS_ENABLED
