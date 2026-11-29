#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "streaming_world.h"

#include "core/input/input_event.h"
#include "core/math/geometry_3d.h"
#include "core/object/callable_mp.h"
#include "editor/editor_undo_redo_manager.h"
#include "scene/3d/camera_3d.h"
#include "scene/gui/box_container.h"
#include "scene/gui/label.h"
#include "scene/gui/option_button.h"
#include "scene/gui/spin_box.h"

namespace {

class TerrainComponentAddPreview {
	const CrimsonTerrain &terrain;
	const PackedFloat32Array heights;
	const Vector2i count;
	const int segments;
	const int stride;
	const real_t size;

public:
	explicit TerrainComponentAddPreview(const CrimsonTerrain &p_terrain) :
			terrain(p_terrain), heights(terrain.get_heights()), count(terrain.get_cell_count()),
			segments(terrain.get_height_segments_per_cell()), stride(count.x * segments + 1), size(terrain.get_cell_size()) {}

	bool get_corners(Vector2i p_cell, Vector3 (&r_corners)[4]) const {
		if (terrain.has_terrain_component(p_cell) || heights.size() != stride * (count.y * segments + 1)) {
			return false;
		}
		const Vector2i recipient_offsets[] = { Vector2i(0, 0), Vector2i(1, 0), Vector2i(0, 1), Vector2i(1, 1) };
		const Vector2i donor_offsets[] = { Vector2i(-1, -1), Vector2i(0, -1), Vector2i(-1, 0), Vector2i(0, 0) };
		uint8_t known = 0;
		for (int index = 0; index < 4; ++index) {
			const Vector2i vertex = p_cell + recipient_offsets[index];
			r_corners[index] = Vector3(vertex.x * size, 0.0, vertex.y * size);
			for (const Vector2i offset : donor_offsets) {
				const Vector2i donor = vertex + offset;
				if (donor != p_cell && terrain.is_editor_terrain_component_loaded(donor)) {
					// All components incident to this vertex share its height sample.
					const Vector2i sample = vertex * segments;
					r_corners[index].y = heights[sample.y * stride + sample.x];
					known |= 1 << index;
					break;
				}
			}
		}
		if (known == 0) {
			return false;
		}
		// Fill neighboring missing corners first, then use those filled samples for the opposite corner.
		while (known != 0b1111) {
			const uint8_t donors = known;
			for (int index = 0; index < 4; ++index) {
				if (!(donors & (1 << index))) {
					continue;
				}
				for (const int adjacent : { index ^ 1, index ^ 2 }) {
					if (!(known & (1 << adjacent))) {
						r_corners[adjacent].y = r_corners[index].y;
						known |= 1 << adjacent;
					}
				}
			}
		}
		return true;
	}

	bool raycast(const Rect2i &p_bounds, const Vector3 &p_origin, const Vector3 &p_direction, Vector3 &r_hit) const {
		const Rect2i candidates = Rect2i(Vector2i(), count).grow(1).intersection(p_bounds);
		const Transform3D transform = terrain.get_global_transform();
		const Transform3D inverse = transform.affine_inverse();
		const Vector3 origin = inverse.xform(p_origin);
		const Vector3 direction = inverse.basis.xform(p_direction);
		real_t best_distance = Math::INF;
		for (int z = candidates.position.y; z < candidates.get_end().y; ++z) {
			for (int x = candidates.position.x; x < candidates.get_end().x; ++x) {
				Vector3 corners[4];
				if (!get_corners(Vector2i(x, z), corners)) {
					continue;
				}
				const int triangles[2][3] = { { 0, 3, 1 }, { 0, 2, 3 } };
				for (const auto &triangle : triangles) {
					Vector3 hit;
					if (Geometry3D::ray_intersects_triangle(origin, direction, corners[triangle[0]], corners[triangle[1]], corners[triangle[2]], &hit)) {
						const real_t distance = origin.distance_squared_to(hit);
						if (distance < best_distance) {
							best_distance = distance;
							r_hit = transform.xform(hit);
						}
					}
				}
			}
		}
		return Math::is_finite(best_distance);
	}
};

Rect2i get_component_add_bounds(const CrimsonTerrain &p_terrain) {
	if (const StreamingWorld *world = Object::cast_to<StreamingWorld>(p_terrain.get_parent())) {
		return Rect2i(Vector2i(), world->get_cell_count());
	}
	return Rect2i(Vector2i(), p_terrain.get_cell_count()).grow(1);
}

TypedArray<Vector2i> loaded_selection(const CrimsonTerrain &p_terrain, const TypedArray<Vector2i> &p_selection) {
	TypedArray<Vector2i> loaded;
	for (const Vector2i cell : p_selection) {
		if (p_terrain.is_editor_terrain_component_loaded(cell)) {
			loaded.push_back(cell);
		}
	}
	return loaded;
}

void assign_component_level(Dictionary &r_levels, Vector2i p_cell, const NodePath &p_level) {
	if (p_level.is_empty()) {
		r_levels.erase(p_cell);
	} else {
		r_levels[p_cell] = p_level;
	}
}

Dictionary component_edit_state(const CrimsonTerrain &p_terrain, bool p_delete) {
	Dictionary state;
	state[SNAME("count")] = p_terrain.get_cell_count();
	state[SNAME("inactive_components")] = p_terrain.get_inactive_terrain_components();
	state[SNAME("selected_components")] = p_terrain.get_selected_terrain_components();
	state[SNAME("component_levels")] = p_terrain.get_landscape_component_levels();
	state[SNAME("heightmap_layout")] = p_terrain.get_landscape_heightmap_layout();
	if (p_delete) {
		state[SNAME("region_selection")] = p_terrain.get_height_region_mask_state();
	} else {
		state[SNAME("heights")] = p_terrain.get_heights();
		state[SNAME("height_edit_layers")] = p_terrain.get_height_edit_layer_state();
		state[SNAME("paint")] = p_terrain.get_paint_weights();
	}
	return state;
}

} // namespace

void CrimsonTerrainEditorPlugin::_build_component_tools(VBoxContainer *p_parent) {
	Label *heading = memnew(Label);
	heading->set_text(TTR("Terrain Components"));
	p_parent->add_child(heading);

	OptionButton *tool = memnew(OptionButton);
	component_tool_picker = tool;
	tool->set_name("TerrainComponentTool");
	tool->add_item(TTR("Select"));
	tool->add_item(TTR("Add"));
	tool->add_item(TTR("Delete"));
	tool->add_item(TTR("Move to Level"));
	tool->set_item_tooltip(0, TTR("Drag across components to select them. Start on a selected component to deselect."));
	tool->set_item_tooltip(1, TTR("Click an empty component next to the landscape to add terrain."));
	tool->set_item_tooltip(2, TTR("Delete the selected components, or the brush footprint when the selection is empty."));
	tool->set_item_tooltip(3, TTR("Transfer standalone landscape components to an instanced level scene."));
	tool->connect(SNAME("item_selected"), callable_mp(this, &CrimsonTerrainEditorPlugin::_set_component_tool));
	p_parent->add_child(tool);

	HBoxContainer *row = memnew(HBoxContainer);
	p_parent->add_child(row);
	Label *size_label = memnew(Label);
	size_label->set_text(TTR("Brush Size"));
	size_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	row->add_child(size_label);
	component_brush_size = memnew(SpinBox);
	component_brush_size->set_name("TerrainComponentBrushSize");
	component_brush_size->set_min(1);
	component_brush_size->set_max(128);
	component_brush_size->set_step(1);
	component_brush_size->set_value(1);
	component_brush_size->set_update_on_text_changed(false);
	component_brush_size->set_tooltip_text(TTR("Number of components covered along each axis."));
	row->add_child(component_brush_size);
	_build_component_move_tools(p_parent);
}

void CrimsonTerrainEditorPlugin::_set_component_tool(int p_tool) {
	_finish_component_stroke();
	component_tool = ComponentTool(p_tool);
	if (CrimsonTerrain *terrain = _get_terrain(); terrain &&
			(component_tool == ComponentTool::SELECT || component_tool == ComponentTool::REMOVE)) {
		const TypedArray<Vector2i> selected = terrain->get_selected_terrain_components();
		const TypedArray<Vector2i> loaded = loaded_selection(*terrain, selected);
		if (loaded.size() != selected.size()) {
			terrain->set_selected_terrain_components(loaded);
		}
	}
	component_hover = Rect2i();
	_refresh_edit_status();
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_finish_component_stroke() {
	if (!component_painting) {
		return;
	}
	component_painting = false;
	CrimsonTerrain *terrain = ObjectDB::get_instance<CrimsonTerrain>(component_stroke_terrain);
	component_stroke_terrain = ObjectID();
	if (component_tool != ComponentTool::SELECT) {
		if (terrain && !component_stroke_before.is_empty()) {
			const bool removing = component_tool == ComponentTool::REMOVE;
			const Dictionary before = component_stroke_before;
			const Dictionary after = component_edit_state(*terrain, removing);
			EditorUndoRedoManager *manager = EditorUndoRedoManager::get_singleton();
			manager->create_action(removing ? TTR("Delete Terrain Components") : TTR("Add Terrain Components"), UndoRedo::MERGE_DISABLE, terrain);
			const auto record = [&](const StringName &p_method, const StringName &p_key) {
				if (before[p_key] != after[p_key]) {
					manager->add_do_method(terrain, p_method, after[p_key]);
					manager->add_undo_method(terrain, p_method, before[p_key]);
				}
			};
			if (!component_stroke_retile.is_empty()) {
				Dictionary after_retile = component_stroke_retile;
				after_retile.merge(after, true);
				manager->add_do_method(terrain, SNAME("_apply_landscape_retile"), after_retile);
				manager->add_undo_method(terrain, SNAME("_apply_landscape_retile"), before);
			} else {
				if (before[SNAME("count")] != after[SNAME("count")]) {
					manager->add_do_method(terrain, SNAME("set_terrain_layout"), after[SNAME("count")], after[SNAME("heights")], component_stroke_preview, after[SNAME("height_edit_layers")]);
					manager->add_undo_method(terrain, SNAME("set_terrain_layout"), before[SNAME("count")], before[SNAME("heights")], component_stroke_preview, before[SNAME("height_edit_layers")]);
				} else if (!removing) {
					if (Dictionary(before[SNAME("height_edit_layers")]).is_empty()) {
						record(SNAME("set_heights"), SNAME("heights"));
					} else {
						record(SNAME("set_height_edit_layer_state"), SNAME("height_edit_layers"));
					}
				}
				record(SNAME("set_inactive_terrain_components"), SNAME("inactive_components"));
				record(SNAME("set_landscape_component_levels"), SNAME("component_levels"));
				record(SNAME("_set_landscape_heightmap_layout"), SNAME("heightmap_layout"));
				if (removing) {
					record(SNAME("set_height_region_mask_state"), SNAME("region_selection"));
					if (!component_stroke_deleted_foliage.is_empty()) {
						Dictionary removed;
						for (const KeyValue<Variant, Variant> &chunk : component_stroke_deleted_foliage) {
							removed[chunk.key] = Dictionary();
						}
						manager->add_do_method(terrain, SNAME("apply_foliage_patch"), removed);
						manager->add_undo_method(terrain, SNAME("apply_foliage_patch"), component_stroke_deleted_foliage);
					}
				} else {
					record(SNAME("set_paint_weights"), SNAME("paint"));
				}
			}
			// Retile clears editor selection, even when the endpoints have the same selected cells.
			manager->add_do_method(terrain, SNAME("set_selected_terrain_components"), after[SNAME("selected_components")]);
			manager->add_undo_method(terrain, SNAME("set_selected_terrain_components"), before[SNAME("selected_components")]);
			manager->commit_action(false);
		}
		component_stroke_before = Dictionary();
		component_stroke_retile = Dictionary();
		component_stroke_deleted_foliage = Dictionary();
		component_stroke_preview = Rect2i();
		return;
	}
	if (!terrain) {
		component_selection_before = TypedArray<Vector2i>();
		return;
	}
	const TypedArray<Vector2i> selected = terrain->get_selected_terrain_components();
	const TypedArray<Vector2i> after = loaded_selection(*terrain, selected);
	if (after.size() != selected.size()) {
		terrain->set_selected_terrain_components(after);
	}
	const TypedArray<Vector2i> before = loaded_selection(*terrain, component_selection_before);
	if (after != before) {
		EditorUndoRedoManager *undo = EditorUndoRedoManager::get_singleton();
		undo->create_action(TTR("Select Terrain Components"), UndoRedo::MERGE_DISABLE, terrain);
		undo->add_do_method(terrain, SNAME("set_selected_terrain_components"), after);
		undo->add_undo_method(terrain, SNAME("set_selected_terrain_components"), before);
		undo->commit_action(false);
	}
	component_selection_before = TypedArray<Vector2i>();
}

EditorPlugin::AfterGUIInput CrimsonTerrainEditorPlugin::_forward_component_tools(CrimsonTerrain *p_terrain, Camera3D *p_camera, const Ref<InputEvent> &p_event) {
	const Ref<InputEventKey> key = p_event;
	if (key.is_valid()) {
		if (key->is_pressed() && key->get_keycode() == Key::ESCAPE) {
			_set_editing(false);
			update_overlays();
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}

	const Ref<InputEventMouse> mouse = p_event;
	if (mouse.is_null() || !p_camera) {
		return AFTER_GUI_INPUT_PASS;
	}
	const Ref<InputEventMouseButton> button = p_event;
	const Ref<InputEventMouseMotion> motion = p_event;
	const bool left_button = button.is_valid() && button->get_button_index() == MouseButton::LEFT;
	if (component_painting && ((left_button && !button->is_pressed()) ||
									 (motion.is_valid() && !motion->get_button_mask().has_flag(MouseButtonMask::LEFT)))) {
		_finish_component_stroke();
		return AFTER_GUI_INPUT_STOP;
	}

	const Vector3 origin = p_camera->project_ray_origin(mouse->get_position());
	const Vector3 direction = p_camera->project_ray_normal(mouse->get_position());
	const bool adding = component_tool == ComponentTool::ADD;
	const Rect2i bounds = adding ? get_component_add_bounds(*p_terrain) : Rect2i(Vector2i(), p_terrain->get_cell_count());
	Vector3 hit;
	const bool found = (adding && TerrainComponentAddPreview(*p_terrain).raycast(bounds, origin, direction, hit)) ||
			p_terrain->raycast_editor(origin, direction, hit);
	component_hover = Rect2i();
	component_overlay_camera = p_camera->get_instance_id();
	Vector2i center;
	if (found) {
		const Vector3 local = p_terrain->to_local(hit) / p_terrain->get_cell_size();
		const int size = int(component_brush_size->get_value());
		center = Vector2i(Math::floor(local.x), Math::floor(local.z));
		const bool loaded_only = component_tool == ComponentTool::SELECT || component_tool == ComponentTool::REMOVE;
		if (!loaded_only || p_terrain->is_editor_terrain_component_loaded(center)) {
			component_hover = p_terrain->get_landscape_component_brush_rectangle(hit, size).intersection(bounds);
		}
	}
	update_overlays();
	if (!component_hover.has_area() || mouse->is_alt_pressed() || (button.is_valid() && !left_button)) {
		return component_painting && motion.is_valid() && !mouse->is_alt_pressed() ? AFTER_GUI_INPUT_STOP : AFTER_GUI_INPUT_PASS;
	}

	if (component_tool == ComponentTool::MOVE_TO_LEVEL) {
		if (left_button && button->is_pressed()) {
			_move_components_to_level(p_terrain, component_hover);
			return AFTER_GUI_INPUT_STOP;
		}
		return AFTER_GUI_INPUT_PASS;
	}
	if (left_button && button->is_pressed() && !component_painting) {
		component_painting = true;
		component_stroke_terrain = p_terrain->get_instance_id();
		if (component_tool == ComponentTool::SELECT) {
			component_selection_before = loaded_selection(*p_terrain, p_terrain->get_selected_terrain_components());
			component_deselecting = component_selection_before.has(center);
		}
	}
	if (!component_painting) {
		return AFTER_GUI_INPUT_PASS;
	}
	if (component_tool != ComponentTool::SELECT) {
		_edit_components(p_terrain, component_hover);
		return AFTER_GUI_INPUT_STOP;
	}
	TypedArray<Vector2i> selection = loaded_selection(*p_terrain, p_terrain->get_selected_terrain_components());
	for (int z = component_hover.position.y; z < component_hover.get_end().y; ++z) {
		for (int x = component_hover.position.x; x < component_hover.get_end().x; ++x) {
			const Vector2i cell(x, z);
			if (!p_terrain->is_editor_terrain_component_loaded(cell)) {
				continue;
			}
			if (component_deselecting) {
				selection.erase(cell);
			} else if (!selection.has(cell)) {
				selection.push_back(cell);
			}
		}
	}
	p_terrain->set_selected_terrain_components(selection);
	return AFTER_GUI_INPUT_STOP;
}

void CrimsonTerrainEditorPlugin::_edit_components(CrimsonTerrain *p_terrain, const Rect2i &p_area) {
	const bool removing = component_tool == ComponentTool::REMOVE;
	const bool standalone = !Object::cast_to<StreamingWorld>(p_terrain->get_parent());
	NodePath active_level;
	if (!removing && standalone && !_get_active_component_level(p_terrain, active_level)) {
		_refresh_component_move_tools();
		return;
	}
	const Vector2i size_before = p_terrain->get_cell_count();
	if (!removing && standalone && !Rect2i(Vector2i(), size_before).encloses(p_area)) {
		_expand_components(p_terrain, p_area, active_level);
		return;
	}
	const TypedArray<Vector2i> before = p_terrain->get_inactive_terrain_components();
	const bool extending = !removing && p_terrain->can_extend_to_region(p_area);
	if (!removing && !extending) {
		bool includes_gap = false;
		for (const Vector2i cell : before) {
			if (p_area.has_point(cell)) {
				includes_gap = true;
				break;
			}
		}
		if (!includes_gap) {
			return;
		}
	}
	TypedArray<Vector2i> after = before.duplicate();
	const TypedArray<Vector2i> selected = p_terrain->get_selected_terrain_components();
	const TypedArray<Vector2i> selection = removing ? loaded_selection(*p_terrain, selected) : selected;
	if (selection.size() != selected.size()) {
		p_terrain->set_selected_terrain_components(selection);
	}
	const Dictionary stroke_start = component_stroke_before.is_empty() ? component_edit_state(*p_terrain, removing) : Dictionary();
	const PackedFloat32Array heights_before = removing ? PackedFloat32Array() : p_terrain->get_heights();
	Dictionary owners = p_terrain->get_landscape_component_levels();
	TypedArray<Vector2i> deleted_cells;
	TypedArray<Vector2i> added_cells;
	if (removing && !selection.is_empty()) {
		deleted_cells = selection;
	} else {
		if (extending) {
			if (p_terrain->extend_to_region(p_area) != OK) {
				return;
			}
			const Vector2i size_after = p_terrain->get_cell_count();
			const Rect2i old_area(Vector2i(), size_before);
			for (int z = 0; z < size_after.y; ++z) {
				for (int x = 0; x < size_after.x; ++x) {
					const Vector2i cell(x, z);
					if (!old_area.has_point(cell) && !p_area.has_point(cell) && !after.has(cell)) {
						after.push_back(cell);
					}
				}
			}
		}
		for (int z = p_area.position.y; z < p_area.get_end().y; ++z) {
			for (int x = p_area.position.x; x < p_area.get_end().x; ++x) {
				const Vector2i cell(x, z);
				if (removing) {
					if (p_terrain->is_editor_terrain_component_loaded(cell)) {
						deleted_cells.push_back(cell);
					}
				} else {
					if (standalone && after.has(cell)) {
						assign_component_level(owners, cell, active_level);
						added_cells.push_back(cell);
					}
					after.erase(cell);
				}
			}
		}
	}
	for (const Vector2i cell : deleted_cells) {
		after.push_back(cell);
		owners.erase(cell);
	}

	const Vector2i size_after = p_terrain->get_cell_count();
	if (size_before == size_after && before == after) {
		return;
	}
	const TypedArray<Vector2i> selection_after = removing ? TypedArray<Vector2i>() : selection;
	if (removing) {
		p_terrain->clear_deleted_component_region_selection(deleted_cells);
		p_terrain->clear_deleted_component_foliage(deleted_cells, component_stroke_deleted_foliage);
	} else {
		p_terrain->fill_new_component_heights(p_area, size_before, before, heights_before);
		p_terrain->clear_new_terrain_component_paint(p_area, size_before, before);
		p_terrain->separate_landscape_component_heightmaps(added_cells);
	}
	p_terrain->set_inactive_terrain_components(after);
	p_terrain->set_landscape_component_levels(owners);
	p_terrain->set_selected_terrain_components(selection_after);
	if (!stroke_start.is_empty()) {
		component_stroke_before = stroke_start;
	}
	if (size_before != size_after) {
		component_stroke_preview = component_stroke_preview.has_area() ? component_stroke_preview.merge(p_area) : p_area;
	}
}

void CrimsonTerrainEditorPlugin::_expand_components(CrimsonTerrain *p_terrain, const Rect2i &p_area, const NodePath &p_level) {
	const Rect2i previous_bounds(Vector2i(), p_terrain->get_cell_count());
	const Rect2i bounds = previous_bounds.merge(p_area);
	Dictionary before, after;
	if (p_terrain->build_component_expansion(bounds, before, after) != OK) {
		return;
	}
	const TypedArray<Vector2i> previous_selection = p_terrain->get_selected_terrain_components();
	p_terrain->apply_landscape_retile(after);
	const Rect2i new_area(p_area.position - bounds.position, p_area.size);
	const TypedArray<Vector2i> gaps = p_terrain->get_inactive_terrain_components();
	const PackedFloat32Array padding = p_terrain->get_heights();
	p_terrain->fill_new_component_heights(new_area, bounds.size, gaps, padding);
	p_terrain->clear_new_terrain_component_paint(new_area, bounds.size, gaps);
	Dictionary owners = p_terrain->get_landscape_component_levels();
	TypedArray<Vector2i> final_gaps;
	TypedArray<Vector2i> added_cells;
	for (const Vector2i cell : gaps) {
		if (!new_area.has_point(cell)) {
			final_gaps.push_back(cell);
		} else {
			assign_component_level(owners, cell, p_level);
			added_cells.push_back(cell);
		}
	}
	TypedArray<Vector2i> final_selection;
	for (const Vector2i cell : previous_selection) {
		final_selection.push_back(cell - bounds.position);
	}
	p_terrain->set_inactive_terrain_components(final_gaps);
	p_terrain->separate_landscape_component_heightmaps(added_cells);
	p_terrain->set_landscape_component_levels(owners);
	p_terrain->set_selected_terrain_components(final_selection);
	if (component_stroke_retile.is_empty()) {
		// The stroke may already have filled an existing gap before its first expansion.
		before[SNAME("selected_components")] = previous_selection;
		before.merge(component_stroke_before, true);
		component_stroke_before = before;
	}
	// Keep only the retile envelope. Mutable rasters are taken from the live terrain at release.
	after.erase(SNAME("inactive_components"));
	after.erase(SNAME("heights"));
	after.erase(SNAME("height_edit_layers"));
	after.erase(SNAME("paint"));
	after.erase(SNAME("component_levels"));
	after.erase(SNAME("heightmap_layout"));
	component_stroke_retile = after;
	component_hover = Rect2i();
	update_overlays();
}

void CrimsonTerrainEditorPlugin::_draw_component_tools(Control *p_overlay) {
	CrimsonTerrain *terrain = _get_terrain();
	Camera3D *camera = ObjectDB::get_instance<Camera3D>(component_overlay_camera);
	if (!terrain || !camera) {
		return;
	}

	const Vector2i count = terrain->get_cell_count();
	const int segments = terrain->get_height_segments_per_cell();
	const int stride = count.x * segments + 1;
	const real_t cell_size = terrain->get_cell_size();
	const PackedFloat32Array heights = terrain->get_heights();
	if (heights.size() != stride * (count.y * segments + 1)) {
		return;
	}
	const Transform3D transform = terrain->get_global_transform();
	const auto draw = [&](Vector2i p_cell, const Color &p_color) {
		const Vector2i base = p_cell * segments;
		const Vector2i edges[] = { Vector2i(0, 0), Vector2i(1, 0), Vector2i(1, 1), Vector2i(0, 1), Vector2i(0, 0) };
		for (int edge = 0; edge < 4; ++edge) {
			Vector3 previous;
			for (int step = 0; step <= 8; ++step) {
				const Vector2i vertex = base + edges[edge] * segments + (edges[edge + 1] - edges[edge]) * (step * segments / 8);
				const Vector2i sample = vertex.clamp(Vector2i(), count * segments);
				const Vector3 current = transform.xform(Vector3(real_t(vertex.x) * cell_size / segments, heights[sample.y * stride + sample.x], real_t(vertex.y) * cell_size / segments));
				if (step > 0 && !camera->is_position_behind(previous) && !camera->is_position_behind(current)) {
					p_overlay->draw_line(camera->unproject_position(previous), camera->unproject_position(current), p_color, 2);
				}
				previous = current;
			}
		}
	};
	const Color accent = p_overlay->get_theme_color(SNAME("accent_color"), SNAME("Editor"));
	const bool loaded_only = component_tool == ComponentTool::SELECT || component_tool == ComponentTool::REMOVE;
	const TypedArray<Vector2i> selection = terrain->get_selected_terrain_components();
	for (const Vector2i cell : selection) {
		if (loaded_only ? terrain->is_editor_terrain_component_loaded(cell) : terrain->has_terrain_component(cell)) {
			draw(cell, accent);
		}
	}
	if (component_tool == ComponentTool::ADD) {
		NodePath active_level;
		if (!Object::cast_to<StreamingWorld>(terrain->get_parent()) && !_get_active_component_level(terrain, active_level)) {
			return;
		}
		const TerrainComponentAddPreview preview(*terrain);
		const int edges[] = { 0, 1, 3, 2, 0 };
		const Color ghost_color(0.20, 0.95, 0.58);
		for (int z = component_hover.position.y; z < component_hover.get_end().y; ++z) {
			for (int x = component_hover.position.x; x < component_hover.get_end().x; ++x) {
				Vector3 corners[4];
				if (!preview.get_corners(Vector2i(x, z), corners)) {
					continue;
				}
				for (int edge = 0; edge < 4; ++edge) {
					const Vector3 from = transform.xform(corners[edges[edge]]);
					const Vector3 to = transform.xform(corners[edges[edge + 1]]);
					if (!camera->is_position_behind(from) && !camera->is_position_behind(to)) {
						p_overlay->draw_line(camera->unproject_position(from), camera->unproject_position(to), ghost_color, 2);
					}
				}
			}
		}
		return;
	}
	const Color hover_color = component_tool == ComponentTool::REMOVE ? Color(1, 0.39, 0.3) : Color(0.78, 0.91, 1);
	if (component_tool == ComponentTool::MOVE_TO_LEVEL) {
		for (const Vector2i cell : _get_component_move_brush(terrain, component_hover)) {
			draw(cell, hover_color);
		}
		return;
	}
	for (int z = component_hover.position.y; z < component_hover.get_end().y; ++z) {
		for (int x = component_hover.position.x; x < component_hover.get_end().x; ++x) {
			const Vector2i cell(x, z);
			if (terrain->is_editor_terrain_component_loaded(cell)) {
				draw(cell, hover_color);
			}
		}
	}
}

#endif
