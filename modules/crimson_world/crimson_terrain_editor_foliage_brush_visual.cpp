#include "crimson_terrain_editor.h"

#ifdef TOOLS_ENABLED

#include "crimson_terrain.h"
#include "core/math/math_funcs.h"
#include "editor/gui/editor_spin_slider.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/immediate_mesh.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"

namespace {

const char *brush_volume_shader = R"SHADER(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_never, fog_disabled, shadows_disabled;

uniform vec4 brush_tint : source_color;
varying vec3 dome_position;

void vertex() {
	dome_position = VERTEX;
}

void fragment() {
	// Leave the base open so the terrain can meet it without z-fighting.
	if (dome_position.y <= 0.00001) {
		discard;
	}
	vec3 direction = normalize(dome_position);
	float facing = abs(dot(normalize(NORMAL), VIEW));
	float rim = 1.0 - smoothstep(0.0, 0.47, facing);
	float belt_width = max(fwidth(direction.y), 0.0015);
	float belt = 1.0 - smoothstep(belt_width * 0.7, belt_width * 2.2, abs(direction.y));
	float phase = fract(atan(direction.z, direction.x) * (24.0 / TAU));
	float dash = smoothstep(0.10, 0.23, phase) * (1.0 - smoothstep(0.70, 0.86, phase));
	ALBEDO = brush_tint.rgb;
	ALPHA = 0.038 + 0.53 * rim + 0.23 * belt * dash;
}
)SHADER";

MeshInstance3D *make_preview_mesh(const StringName &p_name) {
	MeshInstance3D *mesh = memnew(MeshInstance3D);
	mesh->set_name(p_name);
	mesh->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	mesh->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
	mesh->set_ignore_occlusion_culling(true);
	return mesh;
}

MeshInstance3D *make_volume() {
	Ref<SphereMesh> sphere;
	sphere.instantiate();
	sphere->set_radius(1.0);
	sphere->set_height(1.0);
	sphere->set_is_hemisphere(true);
	sphere->set_radial_segments(64);
	sphere->set_rings(31);

	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(brush_volume_shader);
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);

	MeshInstance3D *volume = make_preview_mesh(SNAME("FoliageBrushVolume"));
	volume->set_mesh(sphere);
	volume->set_material_override(material);
	return volume;
}

MeshInstance3D *make_placement_marker() {
	constexpr float marker_radius = 0.15f;
	const Vector3 corners[] = {
		Vector3(marker_radius, marker_radius, 0), Vector3(0, marker_radius, marker_radius),
		Vector3(-marker_radius, marker_radius, 0), Vector3(0, marker_radius, -marker_radius)
	};
	const Vector3 tip(0, 0, 0);
	const Vector3 top(0, 0.34f, 0);
	Ref<ImmediateMesh> diamond;
	diamond.instantiate();
	diamond->surface_begin(Mesh::PRIMITIVE_TRIANGLES);
	for (int i = 0; i < 4; ++i) {
		const Vector3 &a = corners[i];
		const Vector3 &b = corners[(i + 1) % 4];
		const float tone = i % 2 == 0 ? 1.0f : 0.73f;
		diamond->surface_set_color(Color(tone, tone, tone));
		diamond->surface_add_vertex(top);
		diamond->surface_add_vertex(a);
		diamond->surface_add_vertex(b);
		diamond->surface_set_color(Color(tone * 0.53f, tone * 0.53f, tone * 0.53f));
		diamond->surface_add_vertex(tip);
		diamond->surface_add_vertex(b);
		diamond->surface_add_vertex(a);
	}
	diamond->surface_end();

	Ref<StandardMaterial3D> material;
	material.instantiate();
	material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
	material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
	material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
	material->set_flag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST, true);
	material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	material->set_flag(BaseMaterial3D::FLAG_DISABLE_FOG, true);
	material->set_render_priority(1);

	MeshInstance3D *marker = make_preview_mesh(SNAME("FoliagePlacementMarker"));
	marker->set_mesh(diamond);
	marker->set_material_override(material);
	return marker;
}

Vector3 brush_surface_normal(const Terrain *p_terrain, const Vector3 &p_at, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	Vector3 normal = Vector3(0, 1, 0);
	if (p_mesh_hit) {
		normal = p_mesh_hit->normal;
	} else {
		const Basis &terrain_basis = p_terrain->get_global_transform().basis;
		if (!Math::is_zero_approx(terrain_basis.determinant())) {
			const Vector3 local_hit = p_terrain->to_local(p_at);
			Vector3 local_point;
			Vector3 local_normal;
			if (p_terrain->sample_foliage_surface(Vector2(local_hit.x, local_hit.z), local_point, local_normal)) {
				normal = terrain_basis.inverse().transposed().xform(local_normal);
			}
		}
	}
	return normal.is_finite() && !normal.is_zero_approx() ? normal.normalized() : Vector3(0, 1, 0);
}

} // namespace

void CrimsonTerrainEditorPlugin::_show_foliage_brush_visual(Terrain *p_terrain, const Vector3 &p_at, BrushMode p_mode, const CrimsonFoliageMeshQuery::Hit *p_mesh_hit) {
	const bool point = p_mode == BrushMode::FOLIAGE_SINGLE || p_mode == BrushMode::FOLIAGE_SELECT;
	const real_t preview_radius = foliage_radius ? foliage_radius->get_value() : 0.0;
	if (!p_at.is_finite() || (!point && (!Math::is_finite(preview_radius) || preview_radius <= 0.0))) {
		_hide_foliage_brush_visual();
		return;
	}

	Node3D *visual = ObjectDB::get_instance<Node3D>(foliage_brush_visual_id);
	if (visual && visual->get_parent() != p_terrain) {
		_remove_foliage_brush_visual();
		visual = nullptr;
	}
	if (!visual) {
		visual = memnew(Node3D);
		visual->set_name(SNAME("FoliageBrushVisual"));
		visual->set_as_top_level(true);
		visual->set_physics_interpolation_mode(Node::PHYSICS_INTERPOLATION_MODE_OFF);
		visual->add_child(make_volume());
		visual->add_child(make_placement_marker());
		p_terrain->add_child(visual, false, Node::INTERNAL_MODE_BACK);
		foliage_brush_visual_id = visual->get_instance_id();
	}

	MeshInstance3D *volume = Object::cast_to<MeshInstance3D>(visual->get_child(0));
	MeshInstance3D *marker = Object::cast_to<MeshInstance3D>(visual->get_child(1));
	if (point) {
		const Ref<StandardMaterial3D> material = marker->get_material_override();
		material->set_albedo(p_mode == BrushMode::FOLIAGE_SINGLE ? Color(1.0, 0.79, 0.36, 0.96) : Color(0.58, 0.84, 1.0, 0.96));
	} else {
		Color tint(0.22, 0.91, 0.73);
		if (p_mode == BrushMode::FOLIAGE_ERASE) {
			tint = Color(1.0, 0.37, 0.32);
		} else if (p_mode == BrushMode::FOLIAGE_REAPPLY || p_mode == BrushMode::FOLIAGE_LASSO) {
			tint = Color(0.55, 0.71, 1.0);
		}
		const Ref<ShaderMaterial> material = volume->get_material_override();
		if (material->get_shader_parameter(SNAME("brush_tint")) != Variant(tint)) {
			material->set_shader_parameter(SNAME("brush_tint"), tint);
		}
		volume->set_scale(Vector3(preview_radius, preview_radius, preview_radius));
	}
	volume->set_visible(!point);
	marker->set_visible(point);
	const Basis basis = point ? Basis() : Basis(Quaternion(Vector3(0, 1, 0), brush_surface_normal(p_terrain, p_at, p_mesh_hit)));
	visual->set_global_transform(Transform3D(basis, p_at));
	visual->show();
}

void CrimsonTerrainEditorPlugin::_hide_foliage_brush_visual() {
	if (Node3D *visual = ObjectDB::get_instance<Node3D>(foliage_brush_visual_id)) {
		visual->hide();
	}
}

void CrimsonTerrainEditorPlugin::_remove_foliage_brush_visual() {
	if (Node3D *visual = ObjectDB::get_instance<Node3D>(foliage_brush_visual_id)) {
		visual->hide();
		visual->queue_free();
	}
	foliage_brush_visual_id = ObjectID();
}

#endif // TOOLS_ENABLED
