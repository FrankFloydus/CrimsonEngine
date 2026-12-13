#include "rendering_helpers.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace dynamic_sky {

void SkyEditorMaterialNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bind", "sky", "author_material", "rig"), &SkyEditorMaterialNative::bind);
	ClassDB::bind_method(D_METHOD("is_bound_to", "sky", "material", "rig"), &SkyEditorMaterialNative::is_bound_to);
	ClassDB::bind_method(D_METHOD("refresh"), &SkyEditorMaterialNative::refresh);
	ClassDB::bind_method(D_METHOD("clear"), &SkyEditorMaterialNative::clear);
}

SkyEditorMaterialNative::~SkyEditorMaterialNative() {
	clear();
}

Ref<ShaderMaterial> SkyEditorMaterialNative::bind(const Ref<Sky> &p_sky, const Ref<ShaderMaterial> &p_material, Node *p_rig) {
	if (!Engine::get_singleton()->is_editor_hint()) {
		return Ref<ShaderMaterial>();
	}
	if (is_bound_to(p_sky, p_material, p_rig)) {
		return preview_material;
	}
	clear();
	if (p_sky.is_null() || p_material.is_null() || p_sky->get_material() != p_material || p_material->get_shader().is_null()) {
		return Ref<ShaderMaterial>();
	}

	sky = p_sky;
	authored_material = p_material;
	authored_shader = p_material->get_shader();
	rig_id = p_rig ? ObjectID(p_rig->get_instance_id()) : ObjectID();
	preview_material = p_material->duplicate();
	authored_values = read_authored_values();
	RenderingServer::get_singleton()->connect("frame_pre_draw", callable_mp(this, &SkyEditorMaterialNative::bind_preview_to_renderer));
	bind_preview_to_renderer();
	return preview_material;
}

bool SkyEditorMaterialNative::is_bound_to(const Ref<Sky> &p_sky, const Ref<ShaderMaterial> &p_material, Node *p_rig) const {
	return preview_material.is_valid() && sky == p_sky && authored_material == p_material && p_rig &&
			rig_id == ObjectID(p_rig->get_instance_id()) && matches_authored_material() &&
			RenderingServer::get_singleton()->is_connected("frame_pre_draw",
					callable_mp(const_cast<SkyEditorMaterialNative *>(this), &SkyEditorMaterialNative::bind_preview_to_renderer));
}

SkyParameters SkyEditorMaterialNative::refresh() {
	SkyParameters changed;
	if (preview_material.is_null() || !matches_authored_material()) {
		return changed;
	}
	const SkyParameters current = read_authored_values();
	const Array current_keys = current.keys();
	for (int index = 0; index < current_keys.size(); ++index) {
		const StringName parameter = current_keys[index];
		if (!authored_values.has(parameter) || current[parameter] != authored_values[parameter]) {
			changed[parameter] = current[parameter];
		}
	}
	const Array old_keys = authored_values.keys();
	for (int index = 0; index < old_keys.size(); ++index) {
		const StringName parameter = old_keys[index];
		if (!current.has(parameter)) {
			changed[parameter] = Variant();
		}
	}
	authored_values = current;
	return changed;
}

void SkyEditorMaterialNative::clear() {
	RenderingServer *renderer = RenderingServer::get_singleton();
	if (renderer) {
		const Callable draw = callable_mp(this, &SkyEditorMaterialNative::bind_preview_to_renderer);
		if (renderer->is_connected("frame_pre_draw", draw)) {
			renderer->disconnect("frame_pre_draw", draw);
		}
		if (sky.is_valid() && preview_material.is_valid()) {
			const Ref<Material> current = sky->get_material();
			renderer->sky_set_material(sky->get_rid(), current.is_valid() ? current->get_rid() : RID());
		}
	}
	preview_material.unref();
	sky.unref();
	authored_material.unref();
	authored_shader.unref();
	rig_id = ObjectID();
	authored_values.clear();
}

void SkyEditorMaterialNative::bind_preview_to_renderer() {
	Node *rig = Object::cast_to<Node>(ObjectDB::get_instance(rig_id));
	if (!rig || !rig->is_inside_tree() || !matches_authored_material()) {
		return;
	}
	const Node *edited = rig->get_tree()->get_edited_scene_root();
	if (edited && (edited == rig || edited->is_ancestor_of(rig))) {
		// Reapply the preview RID just before draw, after the editor updates authored resources.
		RenderingServer::get_singleton()->sky_set_material(sky->get_rid(), preview_material->get_rid());
	}
}

bool SkyEditorMaterialNative::matches_authored_material() const {
	return sky.is_valid() && authored_material.is_valid() && sky->get_material() == authored_material &&
			authored_material->get_shader() == authored_shader;
}

SkyParameters SkyEditorMaterialNative::read_authored_values() const {
	const String prefix("shader_parameter/");
	SkyParameters values;
	const TypedArray<Dictionary> properties = authored_material->get_property_list();
	for (int index = 0; index < properties.size(); ++index) {
		const Dictionary property = properties[index];
		const String path = property.get("name", String());
		if (path.begins_with(prefix)) {
			const StringName name(path.trim_prefix(prefix));
			values[name] = authored_material->get_shader_parameter(name);
		}
	}
	return values;
}

} // namespace dynamic_sky
