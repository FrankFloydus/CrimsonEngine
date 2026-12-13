#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_foliage_selection_gizmo.h"
#include "crimson_terrain.h"

#include "core/input/input_event.h"
#include "core/math/triangle_mesh.h"
#include "core/object/callable_mp.h"
#include "editor/editor_data.h"
#include "editor/editor_interface.h"
#include "editor/editor_node.h"
#include "editor/editor_undo_redo_manager.h"
#include "editor/gui/editor_spin_slider.h"
#include "editor/scene/3d/node_3d_editor_plugin.h"
#include "editor/scene/3d/node_3d_editor_viewport.h"
#include "scene/3d/camera_3d.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/gui/option_button.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"

namespace {
constexpr int MAX_FOLIAGE_SELECTION_MARKERS = 2048;
constexpr int PLACEMENT_STRIDE = CrimsonFoliageRenderer::PLACEMENT_STRIDE;
constexpr real_t FOLIAGE_GROUND_TOLERANCE = 0.05;
constexpr int FOLIAGE_GROUP_GIZMO = 0;

Vector4 foliage_selection_key(const Vector3 &p_anchor, real_t p_seed, bool p_mesh) {
	return Vector4(p_anchor.x, p_mesh ? p_anchor.y : real_t(0), p_anchor.z, p_seed);
}

template <typename Visitor>
void visit_foliage_chunks(const Terrain &p_terrain, Visitor p_visit) {
	p_visit(NodePath(), p_terrain.get_foliage_chunks());
	for (const KeyValue<Variant, Variant> &receiver : p_terrain.get_foliage_mesh_receivers()) {
		p_visit(receiver.key, Dictionary(receiver.value));
	}
}
} // namespace

Transform3D CrimsonTerrainEditorPlugin::_get_foliage_world_transform(const Terrain &p_terrain, const Node3D *p_receiver, const FoliageType &p_type, const Vector3 *p_record) {
	const Dictionary &transforms = p_terrain.get_foliage_instance_transforms();
	if (p_receiver) {
		const Transform3D frame = p_receiver->get_global_transform();
		const Vector3 normal = frame.basis.inverse().transposed().xform(p_record[1]).normalized();
		return CrimsonFoliageRenderer::make_placement_transform(p_type, frame.xform(p_record[0]), normal, p_record[2], transforms, frame.basis);
	}
	return p_terrain.get_global_transform() * CrimsonFoliageRenderer::make_placement_transform(p_type, p_record[0], p_record[1], p_record[2], transforms);
}

bool CrimsonTerrainEditorPlugin::_forward_foliage_selection_input(Terrain *p_terrain, Camera3D *p_camera, const Ref<InputEvent> &p_event, AfterGUIInput &r_result) {
	const Ref<InputEventMouseButton> button = p_event;
	const bool click = button.is_valid() && button->get_button_index() == MouseButton::LEFT && button->is_pressed() && !button->is_alt_pressed();
	if (foliage_gizmo_terrain_id == p_terrain->get_instance_id()) {
		Node3DEditor *spatial = Node3DEditor::get_singleton();
		for (int i = 0; i < Node3DEditor::VIEWPORTS_COUNT; ++i) {
			Node3DEditorViewport *viewport = spatial->get_editor_viewport(i);
			if (viewport && viewport->get_camera_3d() == p_camera && (viewport->is_transform_gizmo_dragging() || (click && viewport->is_transform_gizmo_hit(button->get_position())))) {
				r_result = AFTER_GUI_INPUT_PASS;
				return true;
			}
		}
	}
	if (foliage_tool->get_selected_id() == int(BrushMode::FOLIAGE_SELECT) && Ref<InputEventMouse>(p_event).is_valid()) {
		_hide_brush_ring();
		if (click) {
			_select_foliage_at_cursor(p_terrain, p_camera, button->get_position(), button->is_command_or_control_pressed(), button->is_shift_pressed());
			r_result = AFTER_GUI_INPUT_STOP;
		} else {
			r_result = AFTER_GUI_INPUT_PASS;
		}
		return true;
	}
	return false;
}

void CrimsonTerrainEditorPlugin::_select_foliage_at_cursor(Terrain *p_terrain, Camera3D *p_camera, const Vector2 &p_position, bool p_toggle, bool p_extend) {
	_finish_stroke();
	const Vector3 origin = p_camera->project_ray_origin(p_position);
	const Vector3 direction = p_camera->project_ray_normal(p_position);
	real_t closest = p_camera->get_far();
	Vector3 ground;
	if (p_terrain->raycast_editor(origin, direction, ground)) {
		closest = MIN(closest, origin.distance_to(ground) + 0.015);
	}
	foliage_mesh_query.refresh(get_editor_interface()->get_edited_scene_root());
	CrimsonFoliageMeshQuery::Hit occluder;
	if (foliage_mesh_query.raycast(origin, direction, closest, occluder)) {
		closest = occluder.distance + 0.015;
	}
	struct Pick {
		NodePath receiver;
		Vector2i chunk;
		int type = -1;
		Vector4 key;
		Vector3 anchor;
	} pick;
	const TypedArray<FoliageType> types = p_terrain->get_foliage_types();
	const int receiver_filter = foliage_receiver_filter->get_selected_id();
	const int chunks_per_cell = int(Math::round(real_t(p_terrain->get_cell_size()) / p_terrain->get_foliage_chunk_size()));
	visit_foliage_chunks(*p_terrain, [&](const NodePath &p_receiver, const Dictionary &p_chunks) {
		const bool is_mesh = !p_receiver.is_empty();
		if ((receiver_filter == 1 && is_mesh) || (receiver_filter == 2 && !is_mesh)) {
			return;
		}
		const MeshInstance3D *mesh = is_mesh ? Object::cast_to<MeshInstance3D>(p_terrain->get_node_or_null(p_receiver)) : nullptr;
		if (is_mesh && (!mesh || !mesh->is_visible_in_tree() || Math::is_zero_approx(mesh->get_global_basis().determinant()))) {
			return;
		}
		for (const KeyValue<Variant, Variant> &chunk : p_chunks) {
			if (!is_mesh && !p_terrain->is_editor_terrain_component_loaded(Vector2i(chunk.key) / chunks_per_cell)) {
				continue;
			}
			const Dictionary buckets = chunk.value;
			for (const KeyValue<Variant, Variant> &bucket : buckets) {
				const int index = bucket.key;
				const Ref<FoliageType> type = index >= 0 && index < types.size() ? Ref<FoliageType>(types[index]) : Ref<FoliageType>();
				if (type.is_null()) {
					continue;
				}
				const AABB bounds = type->get_bounds().grow(0.01);
				const Vector<FoliageType::VisualPart> &parts = type->get_visual_parts();
				const PackedVector3Array records = bucket.value;
				const Vector3 *placements = records.ptr();
				for (int64_t i = 0; i + PLACEMENT_STRIDE <= records.size(); i += PLACEMENT_STRIDE) {
					const real_t seed = placements[i + 2].x;
					if (!placements[i].is_finite() || !Math::is_finite(seed) || seed < 0 || seed > 0xffffff) {
						continue;
					}
					const Transform3D pose = _get_foliage_world_transform(*p_terrain, mesh, *type.ptr(), &placements[i]);
					if (!pose.is_finite() || Math::is_zero_approx(pose.basis.determinant())) {
						continue;
					}
					const Transform3D local = pose.affine_inverse();
					if (!bounds.intersects_segment(local.xform(origin), local.xform(origin + direction * closest))) {
						continue;
					}
					for (const FoliageType::VisualPart &part : parts) {
						if (part.mesh.is_null() || Math::is_zero_approx(part.transform.basis.determinant())) {
							continue;
						}
						const Transform3D surface = pose * part.transform;
						const Transform3D inverse = surface.affine_inverse();
						const Ref<TriangleMesh> triangles = part.mesh->generate_triangle_mesh();
						Vector3 hit;
						Vector3 normal;
						if (triangles.is_valid() && triangles->intersect_ray(inverse.xform(origin), inverse.basis.xform(direction).normalized(), hit, normal)) {
							const real_t distance = direction.dot(surface.xform(hit) - origin);
							if (distance >= 0 && distance < closest) {
								closest = distance;
								pick = { p_receiver, chunk.key, index, foliage_selection_key(placements[i], seed, is_mesh), placements[i] };
							}
						}
					}
				}
			}
		}
	});
	if (!p_toggle && !p_extend) {
		_clear_foliage_selection();
	}
	if (pick.type < 0) {
		return;
	}
	subtract_foliage_selection = false;
	if (p_toggle) {
		const FoliageSelectionChunks *chunks = foliage_selection.getptr(pick.receiver);
		const FoliageSelectionTypes *types_at = chunks ? chunks->getptr(pick.chunk) : nullptr;
		const FoliageSelectionKeys *keys = types_at ? types_at->getptr(pick.type) : nullptr;
		subtract_foliage_selection = keys && keys->has(pick.key);
	}
	_change_foliage_selection(pick.receiver, pick.chunk, pick.type, pick.key, pick.anchor);
	_update_foliage_selection_preview();
}

void CrimsonTerrainEditorPlugin::_select_all_enabled_foliage() {
	_select_foliage_type_instances(-1, false);
}

void CrimsonTerrainEditorPlugin::_select_foliage_type_instances(int p_type, bool p_invalid_only) {
	Terrain *terrain = _get_terrain();
	if (!terrain) {
		return;
	}
	_finish_stroke();
	subtract_foliage_selection = false;
	if (p_invalid_only) {
		foliage_mesh_query.refresh(get_editor_interface()->get_edited_scene_root());
	}
	const TypedArray<FoliageType> types = terrain->get_foliage_types();
	visit_foliage_chunks(*terrain, [&](const NodePath &p_receiver, const Dictionary &p_chunks) {
		const bool is_mesh = !p_receiver.is_empty();
		const MeshInstance3D *mesh = is_mesh ? Object::cast_to<MeshInstance3D>(terrain->get_node_or_null(p_receiver)) : nullptr;
		const Transform3D to_world = mesh ? mesh->get_global_transform() : terrain->get_global_transform();
		for (const KeyValue<Variant, Variant> &chunk : p_chunks) {
			const Dictionary buckets = chunk.value;
			for (const KeyValue<Variant, Variant> &bucket : buckets) {
				const int index = bucket.key;
				if (index < 0 || index >= types.size() || (p_type >= 0 ? index != p_type : inactive_foliage_types.has(index))) {
					continue;
				}
				const Ref<FoliageType> type = types[index];
				if (type.is_null()) {
					continue;
				}
				const PackedVector3Array records = bucket.value;
				const Vector3 *placements = records.ptr();
				for (int64_t i = 0; i + PLACEMENT_STRIDE <= records.size(); i += PLACEMENT_STRIDE) {
					const Vector3 &anchor = placements[i];
					const real_t seed = placements[i + 2].x;
					if (!anchor.is_finite() || !Math::is_finite(seed) || seed < 0 || seed > 0xffffff) {
						continue;
					}
					if (p_invalid_only) {
						const Transform3D plant = type->make_transform(anchor, placements[i + 1], uint32_t(seed));
						const real_t tolerance = MAX(real_t(0.001), FOLIAGE_GROUND_TOLERANCE * plant.basis.get_column(1).length());
						if (is_mesh && mesh) {
							const Vector3 point = to_world.xform(anchor);
							const Vector3 axis = to_world.basis.inverse().transposed().xform(placements[i + 1]).normalized();
							const real_t reach = tolerance * to_world.basis.get_scale_abs().length();
							CrimsonFoliageMeshQuery::Hit hit;
							if (foliage_mesh_query.raycast(point + axis * reach, -axis, 2 * reach, hit, mesh->get_instance_id())) {
								continue;
							}
						} else if (!is_mesh) {
							Vector3 point;
							Vector3 normal;
							if (terrain->sample_foliage_surface(Vector2(anchor.x, anchor.z), point, normal) && point.distance_to(anchor) <= tolerance) {
								continue;
							}
						}
					}
					_change_foliage_selection(p_receiver, chunk.key, index, foliage_selection_key(anchor, seed, is_mesh), anchor);
				}
			}
		}
	});
	_update_foliage_selection_preview();
}

void CrimsonTerrainEditorPlugin::_deselect_foliage_type_instances(int p_type) {
	_finish_stroke();
	for (auto receiver = foliage_selection.begin(); receiver != foliage_selection.end();) {
		const auto current_receiver = receiver;
		++receiver;
		FoliageSelectionChunks &chunks = current_receiver->value;
		for (auto chunk = chunks.begin(); chunk != chunks.end();) {
			const auto current_chunk = chunk;
			++chunk;
			FoliageSelectionTypes &types = current_chunk->value;
			if (const FoliageSelectionKeys *keys = types.getptr(p_type)) {
				foliage_selection_count -= keys->size();
				types.erase(p_type);
			}
			if (types.is_empty()) {
				chunks.remove(current_chunk);
			}
		}
		if (chunks.is_empty()) {
			foliage_selection.remove(current_receiver);
		}
	}
	_update_foliage_selection_preview();
}

void CrimsonTerrainEditorPlugin::_select_foliage_in_brush(Terrain *p_terrain, const Vector3 &p_at, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	const bool nearest_only = brush_mode == BrushMode::FOLIAGE_SELECT;
	const real_t selection_radius = nearest_only ? FOLIAGE_SELECT_RADIUS : foliage_radius->get_value();
	const real_t radius_squared = selection_radius * selection_radius;
	const real_t chunk_size = p_terrain->get_foliage_chunk_size();
	NodePath receiver_path;
	Transform3D receiver_transform;
	Vector2 center;
	Vector2i first;
	Vector2i last;
	if (p_mesh_hit) {
		const MeshInstance3D *receiver = ObjectDB::get_instance<MeshInstance3D>(p_mesh_hit->receiver);
		receiver_path = p_terrain->get_foliage_mesh_receiver_path(p_mesh_hit->receiver);
		if (!receiver || receiver_path.is_empty()) {
			return;
		}
		receiver_transform = receiver->get_global_transform();
		const Transform3D receiver_inverse = receiver_transform.affine_inverse();
		const Vector3 local_hit = receiver_inverse.xform(p_at);
		center = Vector2(local_hit.x, local_hit.z);
		const Vector2 reach = Vector2(receiver_inverse.basis.rows[0].length(), receiver_inverse.basis.rows[2].length()) * selection_radius;
		const AABB bounds = receiver->get_aabb();
		const Vector2 minimum = (center - reach).max(Vector2(bounds.position.x, bounds.position.z));
		const Vector2 maximum = (center + reach).min(Vector2(bounds.get_end().x, bounds.get_end().z));
		first = Vector2i((minimum / chunk_size).floor());
		last = Vector2i((maximum / chunk_size).floor());
	} else {
		const Vector3 local_hit = p_terrain->to_local(p_at);
		center = Vector2(local_hit.x, local_hit.z);
		const Vector2 reach(selection_radius, selection_radius);
		const Vector2i last_valid = Vector2i(Vector2(p_terrain->get_cell_count()) * p_terrain->get_cell_size() / chunk_size) - Vector2i(1, 1);
		first = Vector2i(((center - reach) / chunk_size).floor()).clamp(Vector2i(), last_valid);
		last = Vector2i(((center + reach) / chunk_size).floor()).clamp(Vector2i(), last_valid);
	}
	HashMap<Vector2i, Dictionary> &stroke_chunks = foliage_selection_stroke_chunks[receiver_path];
	const int64_t previous_count = foliage_selection_count;
	Vector2i nearest_chunk;
	int nearest_type = -1;
	Vector4 nearest_key;
	Vector3 nearest_anchor;
	real_t nearest_distance = radius_squared;
	for (int z = first.y; z <= last.y; ++z) {
		for (int x = first.x; x <= last.x; ++x) {
			const Vector2i chunk(x, z);
			const Dictionary *buckets = stroke_chunks.getptr(chunk);
			if (!buckets) {
				const Dictionary fetched = p_mesh_hit ? p_terrain->get_foliage_mesh_chunk(receiver_path, chunk) : p_terrain->get_foliage_chunk(chunk);
				buckets = &stroke_chunks.insert(chunk, fetched)->value;
			}
			for (int type : foliage_stroke_types) {
				const Variant *bucket = buckets->getptr(type);
				if (!bucket) {
					continue;
				}
				const PackedVector3Array records = *bucket;
				const Vector3 *placements = records.ptr();
				for (int64_t i = 0; i < records.size(); i += PLACEMENT_STRIDE) {
					const Vector3 &anchor = placements[i];
					const real_t seed = placements[i + 2].x;
					const real_t distance = p_mesh_hit ? p_at.distance_squared_to(receiver_transform.xform(anchor)) : center.distance_squared_to(Vector2(anchor.x, anchor.z));
					if (distance > radius_squared || !anchor.is_finite() || !Math::is_finite(seed)) {
						continue;
					}
					const Vector4 key = foliage_selection_key(anchor, seed, p_mesh_hit != nullptr);
					if (!nearest_only) {
						_change_foliage_selection(receiver_path, chunk, type, key, anchor);
					} else if (distance <= nearest_distance) {
						nearest_distance = distance;
						nearest_chunk = chunk;
						nearest_type = type;
						nearest_key = key;
						nearest_anchor = anchor;
					}
				}
			}
		}
	}
	if (nearest_type >= 0) {
		_change_foliage_selection(receiver_path, nearest_chunk, nearest_type, nearest_key, nearest_anchor);
	}
	if (previous_count != foliage_selection_count && !foliage_selection_preview_pending) {
		foliage_selection_preview_pending = true;
		callable_mp(this, &CrimsonTerrainEditorPlugin::_update_foliage_selection_preview).call_deferred();
	}
}

void CrimsonTerrainEditorPlugin::_change_foliage_selection(const NodePath &p_receiver, Vector2i p_chunk, int p_type, const Vector4 &p_key, const Vector3 &p_anchor) {
	if (!subtract_foliage_selection) {
		FoliageSelectionKeys &keys = foliage_selection[p_receiver][p_chunk][p_type];
		if (!keys.has(p_key)) {
			keys.insert(p_key, p_anchor);
			++foliage_selection_count;
		}
		return;
	}
	FoliageSelectionChunks *chunks = foliage_selection.getptr(p_receiver);
	if (!chunks) {
		return;
	}
	FoliageSelectionTypes *types = chunks->getptr(p_chunk);
	if (!types) {
		return;
	}
	FoliageSelectionKeys *keys = types->getptr(p_type);
	if (!keys || !keys->erase(p_key)) {
		return;
	}
	--foliage_selection_count;
	if (keys->is_empty()) {
		types->erase(p_type);
	}
	if (types->is_empty()) {
		chunks->erase(p_chunk);
	}
	if (chunks->is_empty()) {
		foliage_selection.erase(p_receiver);
	}
}

void CrimsonTerrainEditorPlugin::_update_foliage_selection_preview() {
	foliage_selection_preview_pending = false;
	Terrain *terrain = _get_terrain();
	if (!terrain || !is_inside_tree()) {
		return;
	}
	_update_foliage_selection();
	if (!foliage_gizmo_dragging) {
		callable_mp(this, &CrimsonTerrainEditorPlugin::_sync_foliage_selection_gizmo).call_deferred();
	}
	MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(foliage_selection_preview_id);
	if (foliage_selection_count == 0) {
		if (preview) {
			preview->hide();
		}
		return;
	}
	if (!preview) {
		preview = memnew(MeshInstance3D);
		preview->set_name(SNAME("TerrainFoliageSelectionPreview"));
		preview->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		Ref<StandardMaterial3D> material;
		material.instantiate();
		material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
		material->set_albedo(Color(0.43, 0.86, 1.0));
		preview->set_material_override(material);
		Ref<ImmediateMesh> mesh;
		mesh.instantiate();
		preview->set_mesh(mesh);
		terrain->add_child(preview, false, Node::INTERNAL_MODE_BACK);
		foliage_selection_preview_id = preview->get_instance_id();
	}
	const Ref<ImmediateMesh> mesh = preview->get_mesh();
	mesh->clear_surfaces();
	const Transform3D terrain_from_world = terrain->get_global_transform().affine_inverse();
	const Transform3D preview_delta = foliage_gizmo_dragging ? foliage_gizmo_pose * foliage_gizmo_start.affine_inverse() : Transform3D();
	bool started = false;
	int remaining = MAX_FOLIAGE_SELECTION_MARKERS;
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		Transform3D terrain_from_receiver;
		if (!receiver.key.is_empty()) {
			const MeshInstance3D *receiver_node = Object::cast_to<MeshInstance3D>(terrain->get_node_or_null(receiver.key));
			if (!receiver_node || !receiver_node->is_visible_in_tree()) {
				continue;
			}
			terrain_from_receiver = terrain_from_world * receiver_node->get_global_transform();
		}
		for (const KeyValue<Vector2i, FoliageSelectionTypes> &chunk : receiver.value) {
			for (const KeyValue<int, FoliageSelectionKeys> &type : chunk.value) {
				for (const KeyValue<Vector4, Vector3> &placement : type.value) {
					if (!started) {
						mesh->surface_begin(Mesh::PRIMITIVE_LINES);
						started = true;
					}
					const Vector3 center = preview_delta.xform(terrain_from_receiver.xform(placement.value)) + Vector3(0, 0.15, 0);
					mesh->surface_add_vertex(center - Vector3(0.35, 0, 0));
					mesh->surface_add_vertex(center + Vector3(0.35, 0, 0));
					mesh->surface_add_vertex(center - Vector3(0, 0, 0.35));
					mesh->surface_add_vertex(center + Vector3(0, 0, 0.35));
					mesh->surface_add_vertex(center);
					mesh->surface_add_vertex(center + Vector3(0, 0.65, 0));
					if (--remaining == 0) {
						mesh->surface_end();
						preview->show();
						return;
					}
				}
			}
		}
	}
	if (started) {
		mesh->surface_end();
	}
	preview->set_visible(started);
}

void CrimsonTerrainEditorPlugin::_clear_foliage_selection() {
	_clear_foliage_selection_gizmo();
	if (MeshInstance3D *preview = ObjectDB::get_instance<MeshInstance3D>(foliage_selection_preview_id)) {
		preview->hide();
		preview->queue_free();
	}
	foliage_selection_preview_id = ObjectID();
	if (foliage_selection_count == 0) {
		return;
	}
	foliage_selection.clear();
	foliage_selection_count = 0;
	_update_foliage_selection();
}

bool CrimsonFoliageSelectionGizmo::has_gizmo(Node3D *p_node) {
	return Object::cast_to<Terrain>(p_node) != nullptr;
}

String CrimsonFoliageSelectionGizmo::get_gizmo_name() const {
	return "Foliage Selection";
}

bool CrimsonFoliageSelectionGizmo::can_be_hidden() const {
	return false;
}

Transform3D CrimsonFoliageSelectionGizmo::get_subgizmo_transform(const EditorNode3DGizmo *p_gizmo, int p_id) const {
	const CrimsonTerrainEditorPlugin *editor = CrimsonTerrainEditorPlugin::instance;
	return editor && editor->foliage_gizmo_terrain_id == p_gizmo->get_node_3d()->get_instance_id() ? editor->foliage_gizmo_pose : Transform3D();
}

void CrimsonFoliageSelectionGizmo::set_subgizmo_transform(const EditorNode3DGizmo *p_gizmo, int p_id, Transform3D p_transform) {
	CrimsonTerrainEditorPlugin *editor = CrimsonTerrainEditorPlugin::instance;
	if (!editor || editor->foliage_gizmo_terrain_id != p_gizmo->get_node_3d()->get_instance_id() || !p_transform.is_finite()) {
		return;
	}
	if (!editor->foliage_gizmo_dragging) {
		Terrain *terrain = Object::cast_to<Terrain>(p_gizmo->get_node_3d());
		editor->_begin_foliage_drag_preview(*terrain);
	}
	editor->foliage_gizmo_pose = p_transform;
	editor->foliage_gizmo_dragging = true;
	if (Node3D *group = ObjectDB::get_instance<Node3D>(editor->foliage_drag_preview_group)) {
		group->set_transform(p_transform * editor->foliage_gizmo_start.affine_inverse());
	}
	editor->_update_foliage_selection_preview();
}

void CrimsonFoliageSelectionGizmo::commit_subgizmos(const EditorNode3DGizmo *p_gizmo, const Vector<int> &p_ids, const Vector<Transform3D> &p_restore, bool p_cancel) {
	CrimsonTerrainEditorPlugin *editor = CrimsonTerrainEditorPlugin::instance;
	if (editor && editor->foliage_gizmo_terrain_id == p_gizmo->get_node_3d()->get_instance_id()) {
		editor->_commit_foliage_gizmo(p_cancel);
	}
}

void CrimsonTerrainEditorPlugin::_clear_foliage_selection_gizmo() {
	_clear_foliage_drag_preview();
	if (Terrain *terrain = ObjectDB::get_instance<Terrain>(foliage_gizmo_terrain_id)) {
		terrain->clear_subgizmo_selection();
	}
	foliage_gizmo_terrain_id = ObjectID();
	foliage_gizmo_dragging = false;
}

void CrimsonTerrainEditorPlugin::_begin_foliage_drag_preview(Terrain &p_terrain) {
	Node3D *group = memnew(Node3D);
	group->set_name(SNAME("FoliageDragPreview"));
	p_terrain.add_child(group, false, Node::INTERNAL_MODE_BACK);
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		p_terrain.create_foliage_drag_preview(receiver.key, receiver.value, *group, foliage_drag_preview_batches);
	}
	if (foliage_drag_preview_batches.is_empty()) {
		memdelete(group);
	} else {
		foliage_drag_preview_group = group->get_instance_id();
	}
}

void CrimsonTerrainEditorPlugin::_clear_foliage_drag_preview() {
	CrimsonFoliageRenderer::restore_drag_preview(foliage_drag_preview_batches);
	foliage_drag_preview_batches.clear();
	if (Node3D *group = ObjectDB::get_instance<Node3D>(foliage_drag_preview_group)) {
		memdelete(group);
	}
	foliage_drag_preview_group = ObjectID();
}

void CrimsonTerrainEditorPlugin::_sync_foliage_selection_gizmo() {
	Terrain *terrain = _get_terrain();
	if (!is_inside_tree() || !terrain || !foliage_gizmo.is_valid() || !_is_foliage_tab() || foliage_selection_count == 0) {
		_clear_foliage_selection_gizmo();
		return;
	}
	if (foliage_gizmo_dragging) {
		return;
	}
	const Transform3D terrain_from_world = terrain->get_global_transform().affine_inverse();
	Vector3 sum;
	int64_t found = 0;
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		const Node3D *node = receiver.key.is_empty() ? terrain : Object::cast_to<Node3D>(terrain->get_node_or_null(receiver.key));
		if (!node) {
			continue;
		}
		const Transform3D terrain_from_receiver = terrain_from_world * node->get_global_transform();
		for (const KeyValue<Vector2i, FoliageSelectionTypes> &chunk : receiver.value) {
			for (const KeyValue<int, FoliageSelectionKeys> &type : chunk.value) {
				for (const KeyValue<Vector4, Vector3> &placement : type.value) {
					sum += terrain_from_receiver.xform(placement.value);
					++found;
				}
			}
		}
	}
	if (found == 0) {
		_clear_foliage_selection_gizmo();
		return;
	}
	const Transform3D pivot(Basis(), sum / real_t(found));
	for (const Ref<Node3DGizmo> &candidate : terrain->get_gizmos()) {
		const Ref<EditorNode3DGizmo> gizmo = candidate;
		if (gizmo.is_valid() && gizmo->get_plugin() == foliage_gizmo) {
			EditorSelection *selection = EditorNode::get_singleton()->get_editor_selection();
			Node3DEditor *spatial = Node3DEditor::get_singleton();
			if (!selection->is_selected(terrain)) {
				selection->clear();
				selection->add_node(terrain);
				spatial->edit(terrain);
			}
			spatial->ensure_transform_tool();
			foliage_gizmo_terrain_id = terrain->get_instance_id();
			foliage_gizmo_start = pivot;
			foliage_gizmo_pose = pivot;
			terrain->set_subgizmo_selection(candidate, FOLIAGE_GROUP_GIZMO, pivot);
			return;
		}
	}
}

void CrimsonTerrainEditorPlugin::_commit_foliage_gizmo(bool p_cancel) {
	Terrain *terrain = _get_terrain();
	_clear_foliage_drag_preview();
	foliage_gizmo_dragging = false;
	if (!terrain || p_cancel || foliage_gizmo_pose.is_equal_approx(foliage_gizmo_start) || Math::is_zero_approx(foliage_gizmo_pose.basis.determinant())) {
		foliage_gizmo_pose = foliage_gizmo_start;
		_update_foliage_selection_preview();
		return;
	}
	const Transform3D terrain_frame = terrain->get_global_transform();
	const Transform3D delta = terrain_frame * foliage_gizmo_pose * foliage_gizmo_start.affine_inverse() * terrain_frame.affine_inverse();
	const real_t chunk_size = terrain->get_foliage_chunk_size();
	const int chunks_per_cell = int(Math::round(real_t(terrain->get_cell_size()) / chunk_size));
	const Vector2i chunk_limit = terrain->get_cell_count() * chunks_per_cell;
	const TypedArray<FoliageType> types = terrain->get_foliage_types();
	Dictionary before;
	Dictionary after;
	struct Placement {
		NodePath receiver;
		Vector2i previous_chunk;
		Vector3 previous_point;
		Vector2i chunk;
		int type;
		Vector3 point;
		Vector3 normal;
		Vector3 data;
		Transform3D transform;
	};
	Vector<Placement> moved;
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		const bool is_mesh = !receiver.key.is_empty();
		Node3D *mesh = is_mesh ? Object::cast_to<MeshInstance3D>(terrain->get_node_or_null(receiver.key)) : nullptr;
		if (is_mesh && !mesh) {
			continue;
		}
		const Transform3D frame = (mesh ? mesh : terrain)->get_global_transform();
		const Transform3D inverse = frame.affine_inverse();
		Dictionary receiver_before;
		Dictionary receiver_after;
		for (const KeyValue<Vector2i, FoliageSelectionTypes> &chunk : receiver.value) {
			const Dictionary original = is_mesh ? terrain->get_foliage_mesh_chunk(receiver.key, chunk.key) : terrain->get_foliage_chunk(chunk.key);
			Dictionary updated = original.duplicate();
			bool changed = false;
			for (const KeyValue<int, FoliageSelectionKeys> &type : chunk.value) {
				const Ref<FoliageType> config = type.key < types.size() ? Ref<FoliageType>(types[type.key]) : Ref<FoliageType>();
				if (config.is_null()) {
					continue;
				}
				const PackedVector3Array records = original.get(type.key, PackedVector3Array());
				const Vector3 *data = records.ptr();
				PackedVector3Array kept;
				for (int64_t i = 0; i + PLACEMENT_STRIDE <= records.size(); i += PLACEMENT_STRIDE) {
					const Vector4 key = foliage_selection_key(data[i], data[i + 2].x, is_mesh);
					if (!type.value.has(key)) {
						for (int j = 0; j < PLACEMENT_STRIDE; ++j) {
							kept.push_back(data[i + j]);
						}
						continue;
					}
					const Vector3 point = inverse.xform(delta.xform(frame.xform(data[i])));
					const Vector2i target = Vector2i((Vector2(point.x, point.z) / chunk_size).floor());
					if (!is_mesh && (target.x < 0 || target.y < 0 || target.x >= chunk_limit.x || target.y >= chunk_limit.y || !terrain->has_terrain_component(target / chunks_per_cell))) {
						EditorNode::get_singleton()->show_warning(TTR("The selected foliage must stay within existing terrain components."));
						foliage_gizmo_pose = foliage_gizmo_start;
						_update_foliage_selection_preview();
						return;
					}
					Transform3D authored = inverse * delta * _get_foliage_world_transform(*terrain, mesh, *config.ptr(), data + i);
					authored.origin -= point;
					moved.push_back({ receiver.key, chunk.key, data[i], target, type.key, point, data[i + 1], data[i + 2], authored });
				}
				if (kept.size() != records.size()) {
					changed = true;
					if (kept.is_empty()) {
						updated.erase(type.key);
					} else {
						updated[type.key] = kept;
					}
				}
			}
			if (changed) {
				receiver_before[chunk.key] = original;
				receiver_after[chunk.key] = updated;
			}
		}
		if (is_mesh) {
			before[receiver.key] = receiver_before;
			after[receiver.key] = receiver_after;
		} else {
			before.merge(receiver_before);
			after.merge(receiver_after);
		}
	}
	if (moved.is_empty()) {
		_update_foliage_selection_preview();
		return;
	}
	Dictionary add_transforms;
	Dictionary undo_transforms;
	Array selection_moves;
	for (const Placement &placement : moved) {
		const int id = terrain->allocate_foliage_transform_id();
		if (!id) {
			_update_foliage_selection_preview();
			return;
		}
		const bool is_mesh = !placement.receiver.is_empty();
		Dictionary mesh_before = is_mesh ? Dictionary(before.get(placement.receiver, Dictionary())) : before;
		Dictionary mesh_after = is_mesh ? Dictionary(after.get(placement.receiver, Dictionary())) : after;
		if (!mesh_after.has(placement.chunk)) {
			const Dictionary original = is_mesh ? terrain->get_foliage_mesh_chunk(placement.receiver, placement.chunk) : terrain->get_foliage_chunk(placement.chunk);
			mesh_before[placement.chunk] = original;
			mesh_after[placement.chunk] = original.duplicate();
		}
		Dictionary bucket = mesh_after[placement.chunk];
		PackedVector3Array records = bucket.get(placement.type, PackedVector3Array());
		records.push_back(placement.point);
		records.push_back(placement.normal);
		records.push_back(Vector3(placement.data.x, id, placement.data.z));
		bucket[placement.type] = records;
		add_transforms[id] = placement.transform;
		undo_transforms[id] = Variant();
		Array move;
		move.resize(7);
		move[0] = placement.receiver;
		move[1] = placement.type;
		move[2] = placement.data.x;
		move[3] = placement.previous_chunk;
		move[4] = placement.previous_point;
		move[5] = placement.chunk;
		move[6] = placement.point;
		selection_moves.push_back(move);
	}
	before[SNAME("foliage_instance_transforms")] = undo_transforms;
	after[SNAME("foliage_instance_transforms")] = add_transforms;
	EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
	undo->create_action(TTR("Transform Foliage Instances"), UndoRedo::MERGE_DISABLE, terrain);
	undo->add_do_method(terrain, SNAME("apply_foliage_patch"), after);
	undo->add_undo_method(terrain, SNAME("apply_foliage_patch"), before);
	UndoRedo *history = undo->get_history_for_object(terrain).undo_redo;
	const ObjectID terrain_id = terrain->get_instance_id();
	history->add_do_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_relocate_foliage_selection).bind(terrain_id, selection_moves, false));
	history->add_undo_method(callable_mp(this, &CrimsonTerrainEditorPlugin::_relocate_foliage_selection).bind(terrain_id, selection_moves, true));
	undo->commit_action();
}

void CrimsonTerrainEditorPlugin::_relocate_foliage_selection(ObjectID p_terrain_id, const Array &p_moves, bool p_undo) {
	const Terrain *terrain = _get_terrain();
	if (!terrain || terrain->get_instance_id() != p_terrain_id || foliage_selection.is_empty()) {
		return;
	}
	const int source = p_undo ? 5 : 3;
	const int destination = p_undo ? 3 : 5;
	const bool was_subtracting = subtract_foliage_selection;
	for (const Variant &entry : p_moves) {
		const Array move = entry;
		const NodePath receiver = move[0];
		const int type = move[1];
		const real_t seed = move[2];
		const Vector2i source_chunk = move[source];
		const Vector4 source_key = foliage_selection_key(move[source + 1], seed, !receiver.is_empty());
		const FoliageSelectionChunks *chunks = foliage_selection.getptr(receiver);
		const FoliageSelectionTypes *types = chunks ? chunks->getptr(source_chunk) : nullptr;
		const FoliageSelectionKeys *keys = types ? types->getptr(type) : nullptr;
		if (!keys || !keys->has(source_key)) {
			continue;
		}
		const Vector3 point = move[destination + 1];
		const Vector4 target_key = foliage_selection_key(point, seed, !receiver.is_empty());
		subtract_foliage_selection = true;
		_change_foliage_selection(receiver, source_chunk, type, source_key, Vector3());
		subtract_foliage_selection = false;
		_change_foliage_selection(receiver, move[destination], type, target_key, point);
	}
	subtract_foliage_selection = was_subtracting;
	_update_foliage_selection_preview();
}

void CrimsonTerrainEditorPlugin::_delete_selected_foliage() {
	Terrain *terrain = _get_terrain();
	if (!terrain || foliage_selection.is_empty()) {
		return;
	}
	_finish_stroke();
	Dictionary before;
	Dictionary after;
	for (const KeyValue<NodePath, FoliageSelectionChunks> &receiver : foliage_selection) {
		const bool mesh = !receiver.key.is_empty();
		Dictionary receiver_before;
		Dictionary receiver_after;
		for (const KeyValue<Vector2i, FoliageSelectionTypes> &chunk : receiver.value) {
			const Dictionary original = mesh ? terrain->get_foliage_mesh_chunk(receiver.key, chunk.key) : terrain->get_foliage_chunk(chunk.key);
			Dictionary updated = original.duplicate();
			bool changed = false;
			for (const KeyValue<int, FoliageSelectionKeys> &type : chunk.value) {
				const PackedVector3Array records = original.get(type.key, PackedVector3Array());
				PackedVector3Array kept;
				kept.resize(records.size());
				Vector3 *destination = kept.ptrw();
				int64_t written = 0;
				for (int64_t i = 0; i < records.size(); i += PLACEMENT_STRIDE) {
					if (!type.value.has(foliage_selection_key(records[i], records[i + 2].x, mesh))) {
						for (int component = 0; component < PLACEMENT_STRIDE; ++component) {
							destination[written++] = records[i + component];
						}
					}
				}
				if (written == records.size()) {
					continue;
				}
				changed = true;
				if (written == 0) {
					updated.erase(type.key);
				} else {
					kept.resize(written);
					updated[type.key] = kept;
				}
			}
			if (changed) {
				receiver_before[chunk.key] = original;
				receiver_after[chunk.key] = updated;
			}
		}
		if (!receiver_before.is_empty()) {
			if (mesh) {
				before[receiver.key] = receiver_before;
				after[receiver.key] = receiver_after;
			} else {
				before.merge(receiver_before);
				after.merge(receiver_after);
			}
		}
	}
	_clear_foliage_selection();
	if (!before.is_empty()) {
		EditorUndoRedoManager *undo_redo = EditorUndoRedoManager::get_singleton();
		undo_redo->create_action(TTR("Delete Selected Foliage"), UndoRedo::MERGE_DISABLE, terrain);
		undo_redo->add_do_method(terrain, SNAME("apply_foliage_patch"), after);
		undo_redo->add_undo_method(terrain, SNAME("apply_foliage_patch"), before);
		undo_redo->commit_action();
	}
}

#endif // TOOLS_ENABLED
