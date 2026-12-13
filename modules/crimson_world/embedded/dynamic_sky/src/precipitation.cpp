#include "precipitation.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/gpu_particles_collision_height_field3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

using namespace godot;

void SkyPrecipitationNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_camera_override", "camera"), &SkyPrecipitationNative::set_camera_override);
	ClassDB::bind_method(D_METHOD("get_camera_override"), &SkyPrecipitationNative::get_camera_override);
	ClassDB::bind_method(D_METHOD("set_surface_collision_enabled", "enabled"), &SkyPrecipitationNative::set_surface_collision_enabled);
	ClassDB::bind_method(D_METHOD("get_surface_collision_enabled"), &SkyPrecipitationNative::get_surface_collision_enabled);
	ClassDB::bind_method(D_METHOD("set_enable_snow_contact", "enabled"), &SkyPrecipitationNative::set_enable_snow_contact);
	ClassDB::bind_method(D_METHOD("get_enable_snow_contact"), &SkyPrecipitationNative::get_enable_snow_contact);
	ClassDB::bind_method(D_METHOD("set_editor_preview", "enabled"), &SkyPrecipitationNative::set_editor_preview);
	ClassDB::bind_method(D_METHOD("get_editor_preview"), &SkyPrecipitationNative::get_editor_preview);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "camera_override", PROPERTY_HINT_NODE_TYPE, "Camera3D"), "set_camera_override", "get_camera_override");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "surface_collision_enabled"), "set_surface_collision_enabled", "get_surface_collision_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enable_snow_contact"), "set_enable_snow_contact", "get_enable_snow_contact");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "editor_preview", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_editor_preview", "get_editor_preview");
	ClassDB::bind_method(D_METHOD("set_observer_active", "active"), &SkyPrecipitationNative::set_observer_active);
	ClassDB::bind_method(D_METHOD("apply_weather", "rain", "snow", "wind", "dust", "solar_elevation"),
			&SkyPrecipitationNative::apply_weather, DEFVAL(0.0), DEFVAL(-1.0));
	ClassDB::bind_method(D_METHOD("_follow_camera", "delta"), &SkyPrecipitationNative::follow_camera, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("get_effect_camera"), &SkyPrecipitationNative::get_effect_camera);
	ClassDB::bind_method(D_METHOD("set_rain_contact_receivers", "receivers"), &SkyPrecipitationNative::set_rain_contact_receivers);
}

void SkyPrecipitationNative::_enter_tree() {
	if (!Engine::get_singleton()->is_editor_hint() || !editor_preview) {
		return;
	}
	if (auto *emitter = get_node_or_null(NodePath("Rain"))) {
		emitter->set("editor_preview", true);
	}
	if (auto *emitter = get_node_or_null(NodePath("Snowfall"))) {
		emitter->set("editor_preview", true);
	}
}

void SkyPrecipitationNative::_ready() {
	if (Engine::get_singleton()->is_editor_hint() && !editor_preview) {
		set_process(false);
		return;
	}
	update_particles();
}

void SkyPrecipitationNative::_process(double delta) {
	follow_camera(delta);
}

void SkyPrecipitationNative::set_camera_override(Camera3D *p_camera) {
	camera_override = ObjectID(p_camera ? p_camera->get_instance_id() : 0);
}

Camera3D *SkyPrecipitationNative::get_camera_override() const {
	return Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_override));
}

void SkyPrecipitationNative::set_enable_snow_contact(bool p_enabled) {
	enable_snow_contact = p_enabled;
	if (is_node_ready() && (!Engine::get_singleton()->is_editor_hint() || editor_preview)) {
		follow_camera();
	}
}

void SkyPrecipitationNative::set_observer_active(bool active) {
	if (observer_active == active) {
		return;
	}
	observer_active = active;
	if (active) {
		set_visible(previous_visibility);
	} else {
		previous_visibility = is_visible();
		set_visible(false);
	}
	if (is_node_ready()) {
		update_particles();
	}
}

void SkyPrecipitationNative::apply_weather(double next_rain, double next_snow, Vector2 next_wind, double next_dust, double next_elevation) {
	next_rain = Math::clamp(next_rain, 0.0, 1.0);
	next_snow = Math::clamp(next_snow, 0.0, 1.0);
	next_dust = Math::clamp(next_dust, 0.0, 1.0);
	if (rain == next_rain && snow == next_snow && dust == next_dust && wind == next_wind && solar_elevation == next_elevation) {
		return;
	}
	rain = next_rain;
	snow = next_snow;
	dust = next_dust;
	wind = next_wind;
	solar_elevation = next_elevation;
	if (is_node_ready()) {
		update_particles();
	}
}

void SkyPrecipitationNative::update_particles() {
	follow_camera();
	set_process(has_precipitation());
}

bool SkyPrecipitationNative::has_precipitation() const {
	return rain > 0.0 || snow > 0.0 || dust > 0.0;
}

Camera3D *SkyPrecipitationNative::get_effect_camera() const {
	auto *camera = get_camera_override();
	if (camera && camera->is_inside_tree()) {
		return camera;
	}
	auto *viewport = is_inside_tree() ? get_viewport() : nullptr;
	return viewport ? viewport->get_camera_3d() : nullptr;
}

void SkyPrecipitationNative::follow_camera(double delta) {
	auto *camera = get_effect_camera();
	if (camera && is_inside_tree()) {
		set_global_position(camera->get_camera_transform().origin);
	}
	const bool active = camera && observer_active;
	if (auto *emitter = get_node_or_null(NodePath("Rain"))) {
		emitter->call("apply_rain", rain, wind, active, camera, delta, surface_collision_enabled);
	}
	if (auto *emitter = get_node_or_null(NodePath("Snowfall"))) {
		emitter->call("apply_snow", snow, wind, active, enable_snow_contact && surface_collision_enabled,
				surface_collision_enabled, camera, solar_elevation);
	}
	update_collision_field(active && has_precipitation() && surface_collision_enabled);
}

void SkyPrecipitationNative::set_rain_contact_receivers(const TypedArray<MeshInstance3D> &receivers) {
	if (auto *emitter = get_node_or_null(NodePath("Rain"))) {
		emitter->call("set_contact_receivers", receivers);
	}
}

void SkyPrecipitationNative::update_collision_field(bool enabled) {
	auto *field = Object::cast_to<GPUParticlesCollisionHeightField3D>(get_node_or_null(NodePath("CollisionField")));
	if (!field) {
		return;
	}
	if (field->is_visible() != enabled) {
		field->set_visible(enabled);
	}
	if (enabled) {
		// Move the heightfield on a grid so camera motion does not regenerate it every frame.
		const Vector3 position = get_global_position().snappedf(3.0);
		if (field->get_global_position() != position) {
			field->set_global_position(position);
		}
	}
}

} // namespace dynamic_sky
