#include "weather_receivers.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/gpu_particles_collision_height_field3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double MIN_EMISSION = 0.001;
constexpr double COLLISION_GRID_METERS = 3.0;
constexpr std::array<double, 3> PROBE_OFFSETS = { 0.0, -0.42, 0.42 };
constexpr std::array<const char *, 3> LAYER_NAMES = { "Leaves", "Needles", "Twigs" };
constexpr std::array<const char *, 3> MESH_OVERRIDES = { "leaf_mesh_override", "needle_mesh_override", "twig_mesh_override" };

} // namespace

void SkyWindDebrisNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("setup", "owner"), &SkyWindDebrisNative::setup);
	ClassDB::bind_method(D_METHOD("enabled_changed", "owner"), &SkyWindDebrisNative::enabled_changed);
	ClassDB::bind_method(D_METHOD("update_capacity", "owner"), &SkyWindDebrisNative::update_capacity);
	ClassDB::bind_method(D_METHOD("update_meshes", "owner"), &SkyWindDebrisNative::update_meshes);
	ClassDB::bind_method(D_METHOD("apply_weather", "owner", "wind", "gustiness", "exposure"), &SkyWindDebrisNative::apply_weather);
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta"), &SkyWindDebrisNative::advance);
	ClassDB::bind_method(D_METHOD("copy_visual_settings", "owner", "source", "native_source"), &SkyWindDebrisNative::copy_visual_settings);
}

bool SkyWindDebrisNative::is_active_context(Node *p_owner) {
	return !Engine::get_singleton()->is_editor_hint() || bool(p_owner->get("editor_preview"));
}

void SkyWindDebrisNative::setup(Node3D *p_owner) {
	field_id = receiver::id(p_owner->get_node_or_null(NodePath("CollisionField")));
	max_lifetime = 0.0;
	for (size_t index = 0; index < LAYER_NAMES.size(); ++index) {
		auto *layer = Object::cast_to<GPUParticles3D>(p_owner->get_node_or_null(NodePath(LAYER_NAMES[index])));
		layers[index] = receiver::id(layer);
		if (layer) {
			authored_meshes[index] = layer->get("draw_pass_1");
			authored_amounts[index] = layer->get_amount();
			max_lifetime = MAX(max_lifetime, layer->get_lifetime());
		}
	}
	if (!is_active_context(p_owner)) {
		p_owner->set_physics_process(false);
		return;
	}
	update_capacity(p_owner);
	update_meshes(p_owner);
	p_owner->set_physics_process(bool(p_owner->get("enabled")) && strength > MIN_EMISSION);
}

void SkyWindDebrisNative::enabled_changed(Node3D *p_owner) {
	if (!p_owner->is_node_ready() || !is_active_context(p_owner)) {
		return;
	}
	if (!bool(p_owner->get("enabled"))) {
		hide_debris(p_owner);
	} else if (strength > MIN_EMISSION) {
		p_owner->set_physics_process(true);
	}
}

void SkyWindDebrisNative::update_capacity(Node3D *p_owner) {
	if (!p_owner->is_node_ready() || !is_active_context(p_owner)) {
		return;
	}
	const double capacity_scale = MAX(double(p_owner->get("emission_scale")), 1.0);
	for (size_t index = 0; index < layers.size(); ++index) {
		if (auto *layer = receiver::object<GPUParticles3D>(layers[index])) {
			const int capacity = int(Math::round(authored_amounts[index] * capacity_scale));
			if (layer->get_amount() != capacity) {
				layer->set_amount(capacity);
			}
		}
	}
}

void SkyWindDebrisNative::update_meshes(Node3D *p_owner) {
	if (!p_owner->is_node_ready() || !is_active_context(p_owner)) {
		return;
	}
	for (size_t index = 0; index < layers.size(); ++index) {
		if (auto *layer = receiver::object<GPUParticles3D>(layers[index])) {
			const Variant override = p_owner->get(MESH_OVERRIDES[index]);
			const Variant mesh = static_cast<Object *>(override) ? override : authored_meshes[index];
			if (layer->get("draw_pass_1") != mesh) {
				layer->set("draw_pass_1", mesh);
			}
		}
	}
}

void SkyWindDebrisNative::apply_weather(Node3D *p_owner, Vector2 p_wind, double p_gustiness, double p_exposure) {
	if (!is_active_context(p_owner)) {
		return;
	}
	wind = p_wind;
	gustiness = Math::clamp(p_gustiness, 0.0, 1.0);
	const double start = p_owner->get("start_wind_speed");
	const double full = p_owner->get("full_wind_speed");
	const double ramp = Math::clamp((wind.length() - start) / MAX(full - start, 0.01), 0.0, 1.0);
	strength = ramp * ramp * MIN(double(p_owner->get("emission_scale")), 1.0) * Math::clamp(p_exposure, 0.0, 1.0);
	if (!p_owner->is_node_ready()) {
		return;
	}
	if (p_exposure <= 0.0) {
		hide_debris(p_owner);
	} else if (bool(p_owner->get("enabled")) && strength > MIN_EMISSION && !p_owner->is_physics_processing()) {
		p_owner->set_physics_process(true);
	}
}

void SkyWindDebrisNative::advance(Node3D *p_owner, double p_delta) {
	auto *camera = get_camera(p_owner);
	if (!camera) {
		hide_debris(p_owner);
		p_owner->set_physics_process(bool(p_owner->get("enabled")) && strength > MIN_EMISSION);
		return;
	}

	p_owner->set_global_position(camera->get_camera_transform().origin);
	probe_remaining -= p_delta;
	const bool changed_camera = receiver::id(camera) != camera_id;
	if (changed_camera || probe_remaining <= 0.0) {
		target_openness = sample_exposure(p_owner, camera);
		probe_remaining = p_owner->get("shelter_sample_interval");
		camera_id = receiver::id(camera);
		if (changed_camera) {
			openness = target_openness;
		}
	}
	openness = Math::move_toward(openness, target_openness, p_delta * 4.0);

	const double amount = strength * openness;
	const bool spawning = amount > MIN_EMISSION;
	linger = spawning ? max_lifetime : MAX(linger - p_delta, 0.0);
	const bool visible = spawning || linger > 0.0;
	update_collision_field(p_owner, visible && bool(p_owner->get("surface_collision_enabled")) && !bool(p_owner->get("editor_preview")));
	const Vector2 fragment_wind = wind * double(p_owner->get("wind_velocity_scale"));
	const Variant fragment_scale = p_owner->get("fragment_scale");
	const Variant fragment_opacity = p_owner->get("fragment_opacity");
	for (const ObjectID layer_id : layers) {
		if (auto *layer = receiver::object<GPUParticles3D>(layer_id)) {
			const Ref<ShaderMaterial> process_material = layer->get_process_material();
			const Ref<ShaderMaterial> draw_material = layer->get_material_override();
			receiver::write_shader(process_material, "wind", fragment_wind);
			receiver::write_shader(process_material, "gustiness", gustiness);
			receiver::write_shader(process_material, "fragment_scale", fragment_scale);
			receiver::write_shader(draw_material, "openness", openness);
			receiver::write_shader(draw_material, "fragment_opacity", fragment_opacity);
			layer->set_visible(visible);
			layer->set_amount_ratio(amount);
			if (layer->is_emitting() != spawning) {
				layer->set_emitting(spawning);
			}
		}
	}
	if (strength <= MIN_EMISSION && !visible) {
		hide_debris(p_owner);
	}
}

void SkyWindDebrisNative::copy_visual_settings(Node3D *p_owner, Node3D *p_source, const Ref<SkyWindDebrisNative> &p_native_source) {
	if (!p_source || p_native_source.is_null()) {
		return;
	}
	for (const char *name : { "enabled", "start_wind_speed", "full_wind_speed", "emission_scale", "wind_velocity_scale",
				 "fragment_scale", "fragment_opacity" }) {
		p_owner->set(name, p_source->get(name));
	}
	for (size_t index = 0; index < MESH_OVERRIDES.size(); ++index) {
		const Variant override = p_source->get(MESH_OVERRIDES[index]);
		p_owner->set(MESH_OVERRIDES[index], static_cast<Object *>(override) ? override : p_native_source->authored_meshes[index]);
	}
}

Camera3D *SkyWindDebrisNative::get_camera(Node3D *p_owner) {
	const bool editor_preview = p_owner->get("editor_preview");
	auto *camera = receiver::camera_override(p_owner);
	if (camera && (editor_preview || camera->get_world_3d() == p_owner->get_world_3d())) {
		return camera;
	}
	return editor_preview ? nullptr : receiver::viewport_camera(p_owner);
}

double SkyWindDebrisNative::sample_exposure(Node3D *p_owner, Camera3D *p_camera) const {
	const uint32_t mask = p_owner->get("shelter_mask");
	if (bool(p_owner->get("editor_preview")) || !mask) {
		return 1.0;
	}
	const TypedArray<RID> excluded = receiver::camera_exclusions(p_camera);
	const Vector3 origin = p_camera->get_camera_transform().origin;
	const auto blocked_fraction = [&](Vector3 p_direction, Vector3 p_across) {
		int blocked = 0;
		for (double distance : PROBE_OFFSETS) {
			const Vector3 from = origin + p_across * distance;
			if (receiver::blocked(p_owner, from, from + p_direction, mask, excluded, true)) {
				++blocked;
			}
		}
		return double(blocked) / double(PROBE_OFFSETS.size());
	};
	const Vector3 upwind = Vector3(-wind.x, 0.0, -wind.y).normalized();
	const double roof = blocked_fraction(Vector3(0, 1, 0) * double(p_owner->get("roof_probe_distance")), Vector3(1, 0, 0));
	if (upwind.is_zero_approx()) {
		return 1.0 - roof;
	}
	const Vector3 incoming = upwind * double(p_owner->get("upwind_probe_distance")) + Vector3(0, 0.45, 0);
	const double windward = blocked_fraction(incoming, upwind.cross(Vector3(0, 1, 0)));
	return (1.0 - roof) * (1.0 - windward);
}

void SkyWindDebrisNative::update_collision_field(Node3D *p_owner, bool p_active) {
	auto *field = receiver::object<GPUParticlesCollisionHeightField3D>(field_id);
	if (!field) {
		return;
	}
	if (p_active) {
		const Vector3 target = p_owner->get_global_position().snappedf(COLLISION_GRID_METERS);
		if (field->get_global_position() != target) {
			field->set_global_position(target);
		}
	}
	if (field->is_visible() != p_active) {
		field->set_visible(p_active);
		auto *server = RenderingServer::get_singleton();
		if (p_active && bool(server->call("get_rendering_device"))) {
			server->particles_collision_height_field_update(field->get_base());
		}
	}
}

void SkyWindDebrisNative::hide_debris(Node3D *p_owner) {
	for (const ObjectID layer_id : layers) {
		if (auto *layer = receiver::object<GPUParticles3D>(layer_id)) {
			layer->set_emitting(false);
			layer->set_visible(false);
			layer->set_amount_ratio(0.0);
		}
	}
	update_collision_field(p_owner, false);
	linger = 0.0;
	camera_id = ObjectID();
	p_owner->set_physics_process(false);
}

DynamicSkyWindDebris::DynamicSkyWindDebris() {
	driver.instantiate();
}

void DynamicSkyWindDebris::_bind_methods() {
#define BIND_DEBRIS_PROPERTY(m_type, m_name, m_hint, m_options) \
	ClassDB::bind_method(D_METHOD("set_" #m_name, "value"), &DynamicSkyWindDebris::set_##m_name); \
	ClassDB::bind_method(D_METHOD("get_" #m_name), &DynamicSkyWindDebris::get_##m_name); \
	ADD_PROPERTY(PropertyInfo(Variant::m_type, #m_name, m_hint, m_options), "set_" #m_name, "get_" #m_name)
	BIND_DEBRIS_PROPERTY(BOOL, enabled, PROPERTY_HINT_NONE, "");
	BIND_DEBRIS_PROPERTY(OBJECT, camera_override, PROPERTY_HINT_NODE_TYPE, "Camera3D");
	BIND_DEBRIS_PROPERTY(FLOAT, start_wind_speed, PROPERTY_HINT_RANGE, "0.0,40.0,0.1,suffix:m/s");
	BIND_DEBRIS_PROPERTY(FLOAT, full_wind_speed, PROPERTY_HINT_RANGE, "1.0,60.0,0.1,suffix:m/s");
	BIND_DEBRIS_PROPERTY(INT, shelter_mask, PROPERTY_HINT_LAYERS_3D_PHYSICS, "");
	BIND_DEBRIS_PROPERTY(FLOAT, roof_probe_distance, PROPERTY_HINT_RANGE, "0.5,25.0,0.1,suffix:m");
	BIND_DEBRIS_PROPERTY(FLOAT, upwind_probe_distance, PROPERTY_HINT_RANGE, "0.5,25.0,0.1,suffix:m");
	BIND_DEBRIS_PROPERTY(FLOAT, shelter_sample_interval, PROPERTY_HINT_RANGE, "0.05,1.0,0.01,suffix:s");
	ADD_GROUP("Appearance", "");
	BIND_DEBRIS_PROPERTY(FLOAT, emission_scale, PROPERTY_HINT_RANGE, String::utf8("0.0,3.0,0.01,suffix:×"));
	BIND_DEBRIS_PROPERTY(FLOAT, wind_velocity_scale, PROPERTY_HINT_RANGE, String::utf8("0.0,2.0,0.01,suffix:×"));
	BIND_DEBRIS_PROPERTY(FLOAT, fragment_scale, PROPERTY_HINT_RANGE, String::utf8("0.1,3.0,0.01,suffix:×"));
	BIND_DEBRIS_PROPERTY(FLOAT, fragment_opacity, PROPERTY_HINT_RANGE, "0.0,1.0,0.01");
	BIND_DEBRIS_PROPERTY(OBJECT, leaf_mesh_override, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_DEBRIS_PROPERTY(OBJECT, needle_mesh_override, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_DEBRIS_PROPERTY(OBJECT, twig_mesh_override, PROPERTY_HINT_RESOURCE_TYPE, "Mesh");
	BIND_DEBRIS_PROPERTY(BOOL, surface_collision_enabled, PROPERTY_HINT_NONE, "");
#undef BIND_DEBRIS_PROPERTY
	ClassDB::bind_method(D_METHOD("set_editor_preview", "value"), &DynamicSkyWindDebris::set_editor_preview);
	ClassDB::bind_method(D_METHOD("get_editor_preview"), &DynamicSkyWindDebris::get_editor_preview);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "editor_preview", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_editor_preview", "get_editor_preview");
	ClassDB::bind_method(D_METHOD("apply_weather", "wind", "gustiness", "_delta", "exposure"), &DynamicSkyWindDebris::apply_weather, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("copy_visual_settings_from", "source"), &DynamicSkyWindDebris::copy_visual_settings_from);
}

void DynamicSkyWindDebris::_ready() {
	driver->setup(this);
}

void DynamicSkyWindDebris::_physics_process(double p_delta) {
	driver->advance(this, p_delta);
}

void DynamicSkyWindDebris::apply_weather(Vector2 p_wind, double p_gustiness, double, double p_exposure) {
	driver->apply_weather(this, p_wind, p_gustiness, p_exposure);
}

void DynamicSkyWindDebris::copy_visual_settings_from(DynamicSkyWindDebris *p_source) {
	if (p_source) {
		driver->copy_visual_settings(this, p_source, p_source->driver);
	}
}

void DynamicSkyWindDebris::set_enabled(bool p_value) {
	enabled = p_value;
	driver->enabled_changed(this);
}

void DynamicSkyWindDebris::set_emission_scale(double p_value) {
	emission_scale = Math::clamp(p_value, 0.0, 3.0);
	driver->update_capacity(this);
}

void DynamicSkyWindDebris::set_mesh_override(Ref<Mesh> &r_slot, const Ref<Mesh> &p_value) {
	r_slot = p_value;
	driver->update_meshes(this);
}

} // namespace dynamic_sky
