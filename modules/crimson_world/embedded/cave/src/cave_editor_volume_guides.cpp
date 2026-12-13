#include "cave_editor.h"

#include "cave_density.h"
#include "cave_edit_overlay.h"
#include "cave_edit_surface.h"
#include "cave_editor_ui.h"
#include "cave_fit.h"
#include "cave_node.h"
#include "cave_pick.h"
#include "cave_sculpt.h"
#include "cave_sculpt_outline.h"
#include "cave_section.h"
#include "cave_shelf.h"
#include "cave_surface.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>

#include <algorithm>
#include <chrono>
#include <future>
#include <memory>

namespace godot {
namespace {

constexpr char guide_shader[] = R"(
uniform vec4 ink : source_color;
uniform float opacity;
uniform bool surface_patch;
uniform bool local_cutaway;
uniform vec4 cut_planes[7];
varying vec3 cave_position;

void vertex() {
	cave_position = VERTEX;
	POSITION = PROJECTION_MATRIX * MODELVIEW_MATRIX * vec4(VERTEX, 1.0);
	if (surface_patch) {
		// Reverse Z: offset a coplanar overlay slightly toward the camera.
		POSITION.z += POSITION.w * 0.000006;
	}
}

bool inside_cutaway() {
	if (!local_cutaway) { return false; }
	for (int i = 0; i < 7; i++) {
		if (dot(cut_planes[i].xyz, cave_position) > cut_planes[i].w) { return false; }
	}
	return true;
}
)";

enum class Display { SURFACE, BOULDER, MODULE };

struct Candidate {
	Node3D *node = nullptr;
	Display display = Display::SURFACE;
	bool carve = false;
};

Candidate selected_candidate(Cave &cave, Node *target, const String &passage_id) {
	if (auto *sculpt = Object::cast_to<CaveSculpt>(target)) {
		return {sculpt, sculpt->affects_cave() ? Display::SURFACE : Display::BOULDER,
			sculpt->get_operation() == cave::CARVE};
	}
	if (auto *spatial = Object::cast_to<Node3D>(target)) {
		if (Object::cast_to<CaveShelf>(spatial)) {
			return {spatial, Display::SURFACE, false};
		}
		if (Object::cast_to<CaveSection>(spatial) || Object::cast_to<CaveFit>(spatial)) {
			return {spatial, Display::SURFACE, true};
		}
	}
	if (!passage_id.is_empty() && cave.get_generated()) {
		const String name = passage_id.validate_node_name() + String("Module");
		if (auto *module = Object::cast_to<Node3D>(cave.get_generated()->get_node_or_null(NodePath(name)))) {
			return {module, Display::MODULE, false};
		}
	}
	return {};
}

void free_guide(uint64_t &id) {
	if (auto *node = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(id))) {
		node->hide();
		if (Node *parent = node->get_parent()) {
			parent->remove_child(node);
		}
		node->queue_free();
	}
	id = 0;
}

void show_guide(Node3D &parent, uint64_t &id, const StringName &name, const Ref<Mesh> &mesh,
		const Ref<ShaderMaterial> &style) {
	if (mesh.is_null()) {
		free_guide(id);
		return;
	}
	auto *node = Object::cast_to<MeshInstance3D>(ObjectDB::get_instance(id));
	if (!node) {
		node = memnew(MeshInstance3D);
		node->set_name(name);
		node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
		parent.add_child(node, false, Node::INTERNAL_MODE_BACK);
		id = node->get_instance_id();
	}
	if (node->get_mesh() != mesh) {
		node->set_mesh(mesh);
	}
	if (node->get_material_override() != style) {
		node->set_material_override(style);
	}
}

Ref<ShaderMaterial> material(bool dashed = false) {
	Ref<Shader> shader;
	shader.instantiate();
	const String prefix = dashed ? String("depth_test_inverted, ") : String();
	const String dash = dashed ? String("if (fract(UV.x / 0.24) > 0.54) { discard; }") : String();
	shader->set_code(String("shader_type spatial; render_mode ") + prefix +
			"unshaded, cull_back, depth_draw_never, fog_disabled, shadows_disabled;" + guide_shader +
			"void fragment() { if (inside_cutaway()) { discard; }" + dash + "ALBEDO = ink.rgb; ALPHA = opacity; }");
	Ref<ShaderMaterial> result;
	result.instantiate();
	result->set_shader(shader);
	return result;
}

cave::Surface compare_edit(const cave::EditSurfaceSnapshot &snapshot, uint64_t owner,
		const std::atomic_bool &cancel) {
	cave::BuildInput comparison = snapshot.input;
	comparison.cancel = &cancel;
	const auto selected = [owner](const auto &edit) { return edit.editor_owner == owner; };
	comparison.rock_edits.erase(
			std::remove_if(comparison.rock_edits.begin(), comparison.rock_edits.end(), selected), comparison.rock_edits.end());
	comparison.section_edits.erase(
			std::remove_if(comparison.section_edits.begin(), comparison.section_edits.end(), selected), comparison.section_edits.end());
	const auto field = cave::sample_density_on_grid(comparison, snapshot.origin, snapshot.dimensions);
	return cave::extract_changed_patch(snapshot.surface, field, &cancel);
}

struct PatchJob {
	uint64_t owner = 0;
	std::shared_ptr<const cave::EditSurfaceSnapshot> snapshot;
	std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
	std::future<cave::Surface> result;
};

} // namespace

struct CaveEditorVolumeState {
	CaveVolumeStyle style = CaveVolumeStyle::read();
	std::unique_ptr<PatchJob> job;
	uint64_t selection = 0;
	uint64_t fill_id = 0;
	uint64_t outline_id = 0;
	Display display = Display::SURFACE;
	std::shared_ptr<const cave::EditSurfaceSnapshot> snapshot;
	cave::Surface patch;
	bool patch_ready = false;
	bool patch_open = false;
	Ref<Mesh> fill, outline;
	Ref<ShaderMaterial> fill_material, outline_material, hidden_material;
	PackedVector4Array clip_planes;
	bool clip_active = false;
	bool style_dirty = true;

	~CaveEditorVolumeState() {
		if (job) {
			job->cancel->store(true, std::memory_order_relaxed);
		}
	}

	void reset_geometry() {
		free_guide(fill_id);
		free_guide(outline_id);
		fill.unref();
		outline.unref();
		patch = {};
		patch_ready = false;
		snapshot.reset();
		selection = 0;
	}

	void update_job(const std::shared_ptr<const cave::EditSurfaceSnapshot> &desired, uint64_t owner) {
		if (job) {
			if (job->snapshot != desired || job->owner != owner) {
				job->cancel->store(true, std::memory_order_relaxed);
			}
			if (job->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
				return;
			}
			try {
				auto result = job->result.get();
				if (!job->cancel->load(std::memory_order_relaxed)) {
					patch = std::move(result);
					patch_ready = true;
				}
			} catch (const std::exception &) {
				if (!job->cancel->load(std::memory_order_relaxed)) {
					patch_ready = true;
				}
			}
			job.reset();
		}
		if (patch_ready || !desired || owner == 0) {
			return;
		}
		const auto belongs_to_owner = [owner](const auto &edit) { return edit.editor_owner == owner; };
		if (std::none_of(desired->input.rock_edits.begin(), desired->input.rock_edits.end(), belongs_to_owner) &&
				std::none_of(desired->input.section_edits.begin(), desired->input.section_edits.end(), belongs_to_owner)) {
			patch_ready = true;
			return;
		}
		try {
			auto next = std::make_unique<PatchJob>();
			next->owner = owner;
			next->snapshot = desired;
			next->result = std::async(std::launch::async, [desired, owner, cancel = next->cancel] {
				return compare_edit(*desired, owner, *cancel);
			});
			job = std::move(next);
		} catch (const std::exception &) {
			patch_ready = true;
		}
	}

	void update_materials(bool surface, bool carve, const cave::LocalClip *clip) {
		if (fill_material.is_null()) {
			fill_material = material();
			outline_material = material();
			hidden_material = material(true);
		}
		if (style_dirty) {
			const Color tint = carve ? style.carve_color : style.add_color;
			fill_material->set_shader_parameter("ink", tint);
			outline_material->set_shader_parameter("ink", tint);
			hidden_material->set_shader_parameter("ink", tint);
			fill_material->set_shader_parameter("opacity", style.fill_opacity);
			outline_material->set_shader_parameter("opacity", style.outline_opacity);
			hidden_material->set_shader_parameter("opacity", style.hidden_outline_opacity);
			fill_material->set_shader_parameter("surface_patch", surface);
			outline_material->set_shader_parameter("surface_patch", surface);
			outline_material->set_next_pass(surface ? Ref<Material>() : Ref<Material>(hidden_material));
			style_dirty = false;
		}
		PackedVector4Array planes;
		if (surface && clip) {
			for (const Plane &plane : clip->planes) {
				planes.append(Vector4(plane.normal.x, plane.normal.y, plane.normal.z, plane.d));
			}
		}
		if (clip_active != !planes.is_empty() || clip_planes != planes) {
			clip_planes = planes;
			clip_active = !planes.is_empty();
			for (const Ref<ShaderMaterial> &active_material : {fill_material, outline_material}) {
				active_material->set_shader_parameter("local_cutaway", clip_active);
				if (clip_active) {
					active_material->set_shader_parameter("cut_planes", clip_planes);
				}
			}
		}
	}
};

void CaveEditor::_volume_settings_changed() {
	if (!volume_state) {
		volume_state = std::make_shared<CaveEditorVolumeState>();
	}
	volume_state->style = CaveVolumeStyle::read();
	volume_state->style_dirty = true;
	_update_volume_guides();
}

void CaveEditor::_clear_volume_guides() {
	if (volume_state) {
		volume_state->reset_geometry();
		volume_state->update_job({}, 0);
	}
}

void CaveEditor::_update_volume_guides() {
	Cave *cave = _cave();
	const Candidate candidate = cave && cave->is_inside_tree() && (tool == SELECT || tool == SECTION)
			? selected_candidate(*cave, _target(), _route_context() ? selected_passage : String()) : Candidate();
	if (!candidate.node || !candidate.node->is_visible_in_tree() || candidate.node->is_queued_for_deletion()) {
		_clear_volume_guides();
		return;
	}
	if (!volume_state) {
		volume_state = std::make_shared<CaveEditorVolumeState>();
	}
	CaveEditorVolumeState &state = *volume_state;
	if (!state.style.enabled) {
		_clear_volume_guides();
		return;
	}
	const bool surface = candidate.display == Display::SURFACE;
	const uint64_t owner = candidate.node->get_instance_id();
	const auto snapshot = surface ? cave->get_edit_surface() : nullptr;
	const bool changed = state.selection != owner || state.display != candidate.display || state.snapshot != snapshot;
	if (changed) {
		state.reset_geometry();
		state.selection = owner;
		state.display = candidate.display;
		state.snapshot = snapshot;
		state.style_dirty = true;
	}
	const bool ready_before = state.patch_ready;
	state.update_job(snapshot, surface ? owner : 0);
	if (surface) {
		const bool open = cave->get_full_mesh() != cave->get_editor_shell_mesh();
		if (state.patch_ready && (!ready_before || open != state.patch_open)) {
			state.patch_open = open;
			const auto &indices = open ? state.patch.cutaway : state.patch.indices;
			state.fill = cave::make_edit_overlay_fill(state.patch, indices);
			state.outline = cave::make_edit_overlay_boundary(state.patch, indices);
			if (state.outline.is_null() && state.fill.is_valid()) {
				// An affected island can be closed and have no perimeter edges.
				state.outline = cave::make_sculpt_outline(state.fill);
			}
		}
	} else {
		Ref<Mesh> mesh = state.fill;
		if (candidate.display == Display::BOULDER) {
			mesh = Object::cast_to<CaveSculpt>(candidate.node)->get_boulder_mesh();
		} else if (changed) {
			mesh = cave::make_module_overlay(*candidate.node);
		}
		if (mesh != state.fill) {
			state.fill = mesh;
			state.outline = cave::make_sculpt_outline(mesh);
		}
	}
	state.update_materials(surface, candidate.carve, cave->get_local_clip());
	Node3D &parent = surface ? static_cast<Node3D &>(*cave) : *candidate.node;
	show_guide(parent, state.fill_id, "_CaveVolumeFill", state.fill, state.fill_material);
	show_guide(parent, state.outline_id, "_CaveVolumeOutline", state.outline, state.outline_material);
}

} // namespace godot
