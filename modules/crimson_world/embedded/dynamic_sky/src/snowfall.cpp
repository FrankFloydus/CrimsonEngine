#include "snowfall.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <cmath>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr double MAXIMUM_CAMERA_SPAWN_MULTIPLIER = 7.0;
constexpr auto SNOW_SETTINGS = "res://addons/dynamic_sky/precipitation/snow/snow_settings.tres";

} // namespace

SkySnowfallNative::SkySnowfallNative() {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (loader->exists(SNOW_SETTINGS)) {
		set_settings(loader->load(SNOW_SETTINGS));
	}
}

void SkySnowfallNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_settings", "settings"), &SkySnowfallNative::set_settings);
	ClassDB::bind_method(D_METHOD("get_settings"), &SkySnowfallNative::get_settings);
	ClassDB::bind_method(D_METHOD("set_editor_preview", "enabled"), &SkySnowfallNative::set_editor_preview);
	ClassDB::bind_method(D_METHOD("get_editor_preview"), &SkySnowfallNative::get_editor_preview);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "settings", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkySnowSettings"), "set_settings", "get_settings");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "editor_preview", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_editor_preview", "get_editor_preview");
	ClassDB::bind_method(D_METHOD("refresh_settings"), &SkySnowfallNative::refresh_settings);
	ClassDB::bind_method(D_METHOD("apply_snow", "intensity", "wind", "active", "contact_enabled",
			"surface_collision_enabled", "camera", "solar_elevation"), &SkySnowfallNative::apply_snow,
			DEFVAL(false), DEFVAL(true), DEFVAL(Variant()), DEFVAL(-1.0));
}

void SkySnowfallNative::_ready() {
	if (Engine::get_singleton()->is_editor_hint() && !editor_preview) {
		set_physics_process(false);
		return;
	}
	refresh_settings();
}

void SkySnowfallNative::set_settings(const Ref<DynamicSkySnowSettings> &p_settings) {
	const Callable refresh(this, "refresh_settings");
	if (authored_settings.is_valid() && authored_settings->is_connected("changed", refresh)) {
		authored_settings->disconnect("changed", refresh);
	}
	authored_settings = p_settings;
	if (authored_settings.is_valid()) {
		authored_settings->connect("changed", refresh);
	}
	if (is_node_ready()) {
		refresh_settings();
	}
}

void SkySnowfallNative::refresh_settings() {
	auto *particles = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("SnowParticles")));
	auto *contact = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("SnowContact")));
	if (!particles || !contact || (Engine::get_singleton()->is_editor_hint() && !editor_preview)) {
		return;
	}
	const Ref<Resource> settings = authored_settings;
	apply_render_after_dof(particles, settings.is_valid() && bool(settings->get("render_after_depth_of_field")));
	if (settings.is_null()) {
		apply_daytime_blizzard_visibility(particles, settings);
		update_emission(particles, contact, settings);
		return;
	}
	const int path_count = settings->get("cached_path_count");
	if (cache.is_null() || cached_settings != settings || cached_path_count != path_count) {
		cache.instantiate();
		cache->initialize(settings);
		cached_settings = settings;
		cached_path_count = path_count;
	}
	const bool enabled = settings->get("enabled");
	particles->set_visible(enabled);
	contact->set_visible(enabled);
	const double lifetime = settings->get("maximum_lifetime_seconds");
	particles->set_lifetime(lifetime);
	particles->set_amount(int(std::ceil(double(settings->get("spawn_rate")) * lifetime * MAXIMUM_CAMERA_SPAWN_MULTIPLIER)));
	const double speed = settings->get("simulation_speed");
	if (!Math::is_equal_approx(particles->get_speed_scale(), speed)) {
		drain_seconds *= particles->get_speed_scale() / speed;
		particles->set_speed_scale(speed);
		contact->set_speed_scale(speed);
	}
	contact->set_lifetime(settings->get("surface_stick_duration"));
	const Ref<ShaderMaterial> process = particles->get_process_material();
	if (process.is_valid()) {
		process->set_shader_parameter("path_cache", cache->get_texture());
		process->set_shader_parameter("path_count", path_count);
		process->set_shader_parameter("sprite_size_meters", settings->get("sprite_size_meters"));
		process->set_shader_parameter("maximum_spawn_distance", settings->get("spawn_radius_meters"));
	}
	const Ref<ShaderMaterial> draw = particles->get_material_override();
	if (draw.is_valid()) {
		const Color tint = Color(settings->get("flake_tint")).srgb_to_linear();
		draw->set_shader_parameter("snow_color", Vector3(tint.r, tint.g, tint.b));
		draw->set_shader_parameter("snow_sprite_alpha", settings->get("flake_opacity"));
		draw->set_shader_parameter("snow_ambient_intensity", settings->get("extra_ambient_light"));
		draw->set_shader_parameter("maximum_visual_stretch", settings->get("maximum_visual_stretch"));
		draw->set_shader_parameter("circle_dof_parameters", Vector3(double(settings->get("dof_blur_pixels")) * 0.5, 0.0, 0.0));
		draw->set_shader_parameter("focus_distance_meters", settings->get("dof_focus_distance_meters"));
		const Variant near_cutoff = process.is_valid() ? process->get_shader_parameter("minimum_view_distance") : Variant();
		minimum_view_distance = near_cutoff.get_type() == Variant::NIL ? 0.45 : double(near_cutoff);
		draw->set_shader_parameter("near_feather_range", Vector2(minimum_view_distance, settings->get("near_feather_end_meters")));
	}
	apply_daytime_blizzard_visibility(particles, settings);
	update_emission(particles, contact, settings);
}

void SkySnowfallNative::apply_render_after_dof(GPUParticles3D *particles, bool enabled) {
	if (enabled == render_after_dof_applied) {
		return;
	}
	auto *renderer = RenderingServer::get_singleton();
	const StringName method("instance_geometry_set_render_after_dof");
	if (renderer->has_method(method) && renderer->get_current_rendering_method() == "forward_plus") {
		renderer->call(method, particles->get_instance(), enabled);
		render_after_dof_applied = enabled;
	}
}

void SkySnowfallNative::apply_snow(double next_intensity, Vector2 next_wind, bool next_active, bool next_contact_enabled,
		bool surface_collision_enabled, Camera3D *camera, double next_solar_elevation) {
	next_intensity = Math::clamp(next_intensity, 0.0, 1.0);
	const bool changed = intensity != next_intensity || wind != next_wind || solar_elevation != next_solar_elevation;
	intensity = next_intensity;
	wind = next_wind;
	solar_elevation = next_solar_elevation;
	active = next_active;
	contact_enabled = next_contact_enabled;
	collision_enabled = surface_collision_enabled;
	camera_override = ObjectID(camera ? camera->get_instance_id() : 0);
	if (!is_node_ready()) {
		return;
	}
	auto *particles = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("SnowParticles")));
	auto *contact = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("SnowContact")));
	if (!particles || !contact) {
		return;
	}
	const Ref<Resource> settings = authored_settings;
	if (changed) {
		apply_daytime_blizzard_visibility(particles, settings);
	}
	update_emission(particles, contact, settings);
}

void SkySnowfallNative::apply_daytime_blizzard_visibility(GPUParticles3D *particles, const Ref<Resource> &settings) {
	const Ref<ShaderMaterial> material = particles->get_material_override();
	if (material.is_null()) {
		return;
	}
	Vector3 visibility(1, 1, 0);
	if (settings.is_valid()) {
		const double daylight = Math::smoothstep(-0.02, 0.24, solar_elevation);
		const double blizzard = Math::smoothstep(0.76, 1.0, intensity) * Math::smoothstep(8.0, 12.0, double(wind.length()));
		const double weight = daylight * blizzard;
		visibility.x = Math::lerp(1.0, double(settings->get("blizzard_daytime_opacity")), weight);
		visibility.y = Math::lerp(1.0, double(settings->get("blizzard_distant_receiver_opacity")), weight);
		const double feather_end = settings->get("blizzard_near_feather_end_meters");
		if (weight > 0.0 && feather_end > minimum_view_distance) {
			visibility.z = Math::lerp(minimum_view_distance, feather_end, weight);
		}
	}
	if (material->get_shader_parameter("daytime_blizzard_visibility") != Variant(visibility)) {
		material->set_shader_parameter("daytime_blizzard_visibility", visibility);
	}
}

void SkySnowfallNative::update_emission(GPUParticles3D *particles, GPUParticles3D *contact, const Ref<Resource> &settings) {
	if (settings.is_null() || !bool(settings->get("enabled"))) {
		particles->set_emitting(false);
		was_emitting = false;
		drain_seconds = 0.0;
		camera_initialized = false;
		set_physics_process(false);
		return;
	}
	const bool emitting = active && intensity > 0.001;
	if (was_emitting && !emitting) {
		drain_seconds = (double(settings->get("maximum_lifetime_seconds")) + contact->get_lifetime()) / particles->get_speed_scale();
	}
	was_emitting = emitting;
	particles->set_emitting(emitting);
	particles->set_amount_ratio(std::pow(intensity, 1.5) * camera_spawn_multiplier / MAXIMUM_CAMERA_SPAWN_MULTIPLIER);
	set_physics_process(emitting || drain_seconds > 0.0);
}

void SkySnowfallNative::_physics_process(double delta) {
	drain_seconds = Math::max(0.0, drain_seconds - delta);
	auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_override));
	if (!camera) {
		camera = get_viewport()->get_camera_3d();
	}
	auto *particles = Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("SnowParticles")));
	const Ref<Resource> settings = authored_settings;
	if (!camera || !particles || settings.is_null()) {
		return;
	}
	if (double(settings->get("extra_ambient_light")) > 0.0) {
		update_flake_ambient(particles, camera);
	}
	const Transform3D view = camera->get_camera_transform();
	const Vector3 position = view.origin;
	const Vector3 forward = -view.basis.get_column(2).normalized();
	const double effective_delta = Math::max(delta / Math::max(particles->get_speed_scale(), 0.0001), 0.000001);
	Vector3 camera_velocity;
	Vector3 forward_derivative;
	if (camera_initialized) {
		camera_velocity = (position - previous_camera_position) / effective_delta;
		forward_derivative = (forward - previous_camera_forward) / effective_delta;
	}
	previous_camera_position = position;
	previous_camera_forward = forward;
	camera_initialized = true;
	camera_spawn_multiplier = Math::min(1.0 + Math::min(double(camera_velocity.length()), 20.0) / 5.55 +
			Math::min(forward_derivative.length() / 3.0, 3.0), MAXIMUM_CAMERA_SPAWN_MULTIPLIER);
	particles->set_amount_ratio(std::pow(intensity, 1.5) * camera_spawn_multiplier / MAXIMUM_CAMERA_SPAWN_MULTIPLIER);

	const double wind_scale = settings->get("wind_velocity_scale");
	const double wind_squared = wind_scale > 0.0 ? Math::clamp(wind.length() / wind_scale, 0.0, 1.0) : 0.0;
	const Vector2 direction = wind.normalized();
	const Vector3 general_velocity = (Vector3(direction.x, -0.4, direction.y) * wind_squared * wind_scale + Vector3(0.0, -2.0, 0.0)) *
			Math::lerp(0.4, 0.64, intensity);
	const double randomness = Math::lerp(0.4, 0.23, wind_squared) * double(settings->get("velocity_randomization"));
	const Vector3 lead = (camera_velocity * Vector3(0.2, 0.4, 0.2)).clamp(Vector3(-50, -50, -50), Vector3(50, 50, 50));
	const Vector3 origin = position + forward * double(settings->get("camera_forward_offset_meters")) +
			lead - general_velocity * Vector3(0.3, 0.0, 0.3);
	if (was_emitting && cache.is_valid()) {
		cache->update(delta, get_world_3d(), origin, forward, general_velocity, randomness, collision_enabled,
				camera_spawn_multiplier, contact_enabled);
	}
	const Ref<ShaderMaterial> process = particles->get_process_material();
	if (process.is_valid()) {
		const double twirl = Math::lerp(0.15, 1.0, Math::clamp(std::sqrt(wind_squared) / 0.3, 0.0, 1.0));
		process->set_shader_parameter("snow_twirl", twirl);
		process->set_shader_parameter("custom_time_dilation", particles->get_speed_scale());
		process->set_shader_parameter("camera_position", position);
		process->set_shader_parameter("spawn_origin", origin);
		process->set_shader_parameter("camera_velocity", camera_velocity);
		process->set_shader_parameter("camera_forward_derivative", forward_derivative);
		process->set_shader_parameter("emit_contact", contact_enabled && collision_enabled);
	}
	set_physics_process(was_emitting || drain_seconds > 0.0);
}

void SkySnowfallNative::update_flake_ambient(GPUParticles3D *particles, Camera3D *camera) {
	const Ref<ShaderMaterial> material = particles->get_material_override();
	if (material.is_null()) {
		return;
	}
	const Ref<World3D> world = camera->get_world_3d();
	Ref<Environment> environment = camera->get_environment();
	if (environment.is_null() && world.is_valid()) {
		environment = world->get_environment();
		if (environment.is_null()) {
			environment = world->get_fallback_environment();
		}
	}
	Vector3 radiance(1, 1, 1);
	if (environment.is_valid()) {
		const Color color = environment->get_fog_light_color().srgb_to_linear() * environment->get_fog_light_energy();
		radiance = Vector3(color.r, color.g, color.b);
	}
	if (material->get_shader_parameter("ambient_fog_color") != Variant(radiance)) {
		material->set_shader_parameter("ambient_fog_color", radiance);
	}
}

} // namespace dynamic_sky
