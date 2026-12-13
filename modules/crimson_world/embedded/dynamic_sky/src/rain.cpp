#include "rain.hpp"

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr auto RAIN_SETTINGS = "res://addons/dynamic_sky/precipitation/rain/rain_settings.tres";
constexpr auto CONTACT_NORMAL_FIELD_SCENE = "res://addons/dynamic_sky/precipitation/rain/contact_normals/rain_contact_normal_field.tscn";
constexpr double CONTACT_SEARCH_SECONDS = 0.40;
constexpr int MAX_WATER_REGIONS = 8;
constexpr double NO_WATER_PLANE = -1e20;
constexpr int CAMERA_BIASED_VOLUME = 1;
constexpr int TRAJECTORY_CACHE = 1;
constexpr int FALLING_DROP_CONTACT = 2;

Ref<ShaderMaterial> process_material(GPUParticles3D *particles) {
	return particles ? Ref<ShaderMaterial>(particles->get_process_material()) : Ref<ShaderMaterial>();
}

Ref<ShaderMaterial> draw_material(GPUParticles3D *particles, int pass) {
	const Ref<QuadMesh> mesh = particles->get_draw_pass_mesh(pass);
	return mesh.is_valid() ? Ref<ShaderMaterial>(mesh->get_material()) : Ref<ShaderMaterial>();
}

void set_width(const Ref<QuadMesh> &mesh, double width) {
	if (mesh.is_valid()) {
		const Vector2 size = mesh->get_size();
		mesh->set_size(Vector2(width, size.y));
	}
}

void set_impact_pass(GPUParticles3D *particles, int pass, Vector2 size, Color tint) {
	const Ref<QuadMesh> mesh = particles->get_draw_pass_mesh(pass);
	if (mesh.is_valid()) {
		mesh->set_size(size);
		const Ref<ShaderMaterial> material = mesh->get_material();
		if (material.is_valid()) {
			material->set_shader_parameter("tint", tint);
		}
	}
}

Vector2 water_region_extents(Node3D *region) {
	const Ref<Resource> shape = region->get("region");
	const Ref<BoxShape3D> box = shape;
	if (box.is_valid()) {
		const Vector3 size = box->get_size();
		return Vector2(size.x, size.z) * 0.5;
	}
	const Ref<SphereShape3D> sphere = shape;
	if (sphere.is_valid()) {
		return Vector2(sphere->get_radius(), sphere->get_radius());
	}
	return {};
}

} // namespace

SkyRainNative::SkyRainNative() {
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (loader->exists(RAIN_SETTINGS)) {
		set_settings(loader->load(RAIN_SETTINGS));
	}
}

void SkyRainNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_settings", "settings"), &SkyRainNative::set_settings);
	ClassDB::bind_method(D_METHOD("get_settings"), &SkyRainNative::get_settings);
	ClassDB::bind_method(D_METHOD("set_editor_preview", "enabled"), &SkyRainNative::set_editor_preview);
	ClassDB::bind_method(D_METHOD("get_editor_preview"), &SkyRainNative::get_editor_preview);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "settings", PROPERTY_HINT_RESOURCE_TYPE, "DynamicSkyRainSettings"), "set_settings", "get_settings");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "editor_preview", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_editor_preview", "get_editor_preview");
	ClassDB::bind_method(D_METHOD("refresh_settings"), &SkyRainNative::refresh_settings);
	ClassDB::bind_method(D_METHOD("apply_rain", "intensity", "wind", "active", "camera", "delta", "collision_enabled"),
			&SkyRainNative::apply_rain, DEFVAL(Variant()), DEFVAL(0.0), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("set_contact_receivers", "receivers"), &SkyRainNative::set_contact_receivers);
}

void SkyRainNative::set_settings(const Ref<DynamicSkyRainSettings> &p_settings) {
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

GPUParticles3D *SkyRainNative::middle() const {
	return Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("MiddleRain")));
}

GPUParticles3D *SkyRainNative::distant() const {
	return Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("DistantRain")));
}

GPUParticles3D *SkyRainNative::spray() const {
	return Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("StormSpray")));
}

GPUParticles3D *SkyRainNative::splashes() const {
	return Object::cast_to<GPUParticles3D>(get_node_or_null(NodePath("../RainSplashes")));
}

Camera3D *SkyRainNative::get_observer() const {
	auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(view_camera));
	return camera ? camera : get_viewport()->get_camera_3d();
}

void SkyRainNative::_ready() {
	set_physics_process(false);
	near_mesh = get_draw_pass_mesh(0);
	if (auto *layer = middle()) {
		middle_mesh = layer->get_draw_pass_mesh(0);
	}
	if (auto *layer = distant()) {
		distant_mesh = layer->get_draw_pass_mesh(0);
	}
	authored_sub_emitter = get_sub_emitter();
	if (near_mesh.is_valid()) {
		const auto material = draw_material(this, 0);
		near_defaults = { get_amount(), get_lifetime(), get_visibility_aabb(), near_mesh->get_size().x,
			material.is_valid() ? material->get_shader_parameter("view_depth_range") : Variant() };
	}
	if (Engine::get_singleton()->is_editor_hint()) {
		if (!editor_preview) {
			return;
		}
		surface_collision_enabled = false;
	}
	refresh_settings();
	if (intensity >= 0.0) {
		update_layers(authored_settings);
	}
}

void SkyRainNative::refresh_settings() {
	const Ref<Resource> settings = authored_settings;
	const bool editor = Engine::get_singleton()->is_editor_hint();
	if (settings.is_null() || (editor && !editor_preview)) {
		return;
	}
	const bool camera_biased = int(settings->get("fall_distribution")) == CAMERA_BIASED_VOLUME;
	const bool changed = camera_biased != camera_biased_fall;
	const Ref<Resource> near_settings = settings->get("near_layer");
	auto *middle_layer = middle();
	auto *distant_layer = distant();
	auto *splash = splashes();
	if (changed && !camera_biased && near_settings.is_null() && near_mesh.is_valid()) {
		set_amount(near_defaults.amount);
		set_lifetime(near_defaults.lifetime);
		set_visibility_aabb(near_defaults.bounds);
		set_width(near_mesh, near_defaults.width);
		const Ref<ShaderMaterial> draw = near_mesh->get_material();
		if (draw.is_valid()) {
			draw->set_shader_parameter("view_depth_range", near_defaults.depth_range);
		}
	}
	apply_layer_settings(this, near_mesh, settings, near_settings, !splash && bool(settings->get("splashes_enabled")),
			!camera_biased, settings->get("splash_frequency"));
	apply_layer_settings(middle_layer, middle_mesh, settings, settings->get("middle_layer"), settings->get("spray_enabled"));
	apply_layer_settings(distant_layer, distant_mesh, settings, settings->get("distant_layer"), true);
	if (changed) {
		if (middle_layer) {
			middle_layer->set_draw_pass_mesh(0, camera_biased ? Ref<QuadMesh>() : middle_mesh);
		}
		if (distant_layer) {
			distant_layer->set_draw_pass_mesh(0, camera_biased ? Ref<QuadMesh>() : distant_mesh);
		}
	}
	camera_biased_fall = camera_biased;
	if (const auto process = process_material(this); process.is_valid()) {
		process->set_shader_parameter("camera_biased_volume", camera_biased);
	}
	if (camera_biased) {
		apply_fall_volume_settings(settings);
	}
	if (splash) {
		splash->set_amount(settings->get("splash_amount"));
		splash->set_speed_scale(settings->get("simulation_speed"));
		splash->set_instance_shader_parameter("impact_lifetime", settings->get("splash_lifetime"));
		const auto contacts = process_material(splash);
		if (contacts.is_valid()) {
			if (!editor) {
				configure_contact_search(splash, contacts, settings);
			}
			contacts->set_shader_parameter("impact_lifetime", settings->get("splash_lifetime"));
			contacts->set_shader_parameter("splash_frequency", settings->get("splash_frequency"));
			contacts->set_shader_parameter("collision_radius", splash->get_collision_base_size());
			if (near_settings.is_valid()) {
				contacts->set_shader_parameter("contact_chance", near_settings->get("contact_chance"));
				contacts->set_shader_parameter("contact_surface_offset", near_settings->get("contact_surface_offset"));
			}
		}
		set_impact_pass(splash, 0, settings->get("ripple_size"), settings->get("ripple_tint"));
		set_impact_pass(splash, 1, settings->get("crown_size"), settings->get("crown_tint"));
		set_impact_pass(splash, 2, settings->get("bounce_size"), settings->get("bounce_tint"));
		if (const auto ripple = draw_material(splash, 0); ripple.is_valid()) {
			ripple->set_shader_parameter("contact_tint", settings->get("contact_tint"));
		}
		if (const auto crown = draw_material(splash, 1); crown.is_valid()) {
			crown->set_shader_parameter("visible_fraction", settings->get("crown_visible_fraction"));
		}
		if (const auto bounce = draw_material(splash, 2); bounce.is_valid()) {
			bounce->set_shader_parameter("visible_fraction", settings->get("bounce_visible_fraction"));
			bounce->set_shader_parameter("launch_speed_range", settings->get("bounce_launch_speed_range"));
			bounce->set_shader_parameter("outward_speed_range", settings->get("bounce_outward_speed_range"));
		}
		splash->set_visible(surface_contacts_visible(settings));
	}
	const bool enabled = settings->get("enabled");
	if (auto *mist = spray()) {
		mist->set_amount(settings->get("spray_amount"));
		mist->set_speed_scale(settings->get("simulation_speed"));
		mist->set_lifetime(settings->get("spray_lifetime"));
		mist->set_instance_shader_parameter("impact_lifetime", mist->get_lifetime());
		set_impact_pass(mist, 0, settings->get("spray_size"), settings->get("spray_tint"));
		const Vector3 sizes = settings->get("spray_droplet_sizes");
		const Color tint = settings->get("spray_droplet_tint");
		for (int index = 0; index < 3; ++index) {
			set_impact_pass(mist, index + 1, Vector2(sizes[index], sizes[index]), tint);
		}
		mist->set_visible(enabled && bool(settings->get("spray_enabled")));
	}
	set_visible(enabled);
	if (intensity >= 0.0) {
		update_layers(settings);
		if (changed && is_emitting()) {
			restart(true);
		}
	}
}

void SkyRainNative::apply_layer_settings(GPUParticles3D *layer, const Ref<QuadMesh> &mesh, const Ref<Resource> &settings,
		const Ref<Resource> &authored, bool contacts_enabled, bool apply_fall_shape, double splash_frequency) {
	if (!layer || mesh.is_null()) {
		return;
	}
	layer->set_speed_scale(settings->get("simulation_speed"));
	const Ref<ShaderMaterial> process = layer->get_process_material();
	const Ref<ShaderMaterial> draw = mesh->get_material();
	if (process.is_null() || draw.is_null()) {
		return;
	}
	process->set_shader_parameter("collision_radius", layer->get_collision_base_size());
	process->set_shader_parameter("wind_velocity_scale", settings->get("wind_velocity_scale"));
	process->set_shader_parameter("velocity_randomization", settings->get("velocity_randomization"));
	process->set_shader_parameter("splash_frequency", splash_frequency);
	draw->set_shader_parameter("simulation_speed", settings->get("simulation_speed"));
	draw->set_shader_parameter("extra_ambient_light", settings->get("extra_ambient_light"));
	draw->set_shader_parameter("light_sparkle", settings->get("light_sparkle"));
	if (authored.is_null()) {
		return;
	}
	Vector3 position = layer->get_position();
	position.y = authored->get("vertical_offset");
	layer->set_position(position);
	for (const StringName &field : { StringName("spawn_radii"), StringName("spawn_half_height"), StringName("fall_speed_range"),
				 StringName("drop_scale_range"), StringName("contact_surface_offset"), StringName("storm_spray_contact") }) {
		process->set_shader_parameter(field, authored->get(field));
	}
	process->set_shader_parameter("contact_chance", contacts_enabled ? authored->get("contact_chance") : Variant(0.0));
	if (apply_fall_shape) {
		layer->set_amount(authored->get("amount"));
		layer->set_lifetime(authored->get("lifetime"));
		layer->set_visibility_aabb(authored->get("visibility_aabb"));
		set_width(mesh, authored->get("sprite_width"));
		draw->set_shader_parameter("view_depth_range", authored->get("view_depth_range"));
	}
	Color tint = authored->get("tint");
	tint.a = authored->get("opacity");
	draw->set_shader_parameter("tint", tint);
	for (const StringName &field : { StringName("surface_fade_distance"), StringName("shutter_seconds"), StringName("minimum_pixel_width"),
				 StringName("refraction_pixels"), StringName("transmission_weight"), StringName("storm_opacity_boost"), StringName("storm_shutter_boost") }) {
		draw->set_shader_parameter(field, authored->get(field));
	}
}

void SkyRainNative::apply_fall_volume_settings(const Ref<Resource> &settings) {
	const double radius = Math::max(double(settings->get("fall_volume_radius")), 0.1);
	const double offset = Math::max(double(settings->get("fall_volume_forward_offset")), 0.0);
	const double near_fade = Math::max(double(settings->get("fall_volume_minimum_view_distance")), 0.05);
	const double edge = Math::max(radius + offset, near_fade + 0.30);
	const double lifetime = Math::max(double(settings->get("fall_volume_lifetime")), 0.05);
	set_lifetime(lifetime);
	set_amount(Math::max(1, int(std::round(double(settings->get("fall_volume_maximum_rate")) * lifetime))));
	const Vector3 bounds = Vector3(1, 1, 1) * (edge + get_position().length() + 1.0);
	set_visibility_aabb(AABB(-bounds, 2.0 * bounds));
	set_width(near_mesh, Math::max(double(settings->get("fall_volume_sprite_width")), 0.001));
	if (const auto draw = draw_material(this, 0); draw.is_valid()) {
		draw->set_shader_parameter("view_depth_range", Vector4(near_fade, near_fade + 0.05, edge - 0.25, edge));
	}
	if (const auto process = process_material(this); process.is_valid()) {
		process->set_shader_parameter("fall_volume", Vector4(radius, Math::max(double(settings->get("fall_volume_height")), 0.1),
				offset, Math::max(double(settings->get("fall_volume_forward_bias")), 0.0)));
		process->set_shader_parameter("fall_radial_distribution", Math::max(double(settings->get("fall_volume_radial_distribution")), 0.1));
	}
	update_fall_observer(get_observer());
}

void SkyRainNative::update_fall_observer(Camera3D *camera) {
	auto *observer = camera ? camera : get_viewport()->get_camera_3d();
	const Transform3D view = observer ? observer->get_camera_transform() : get_global_transform();
	const Vector3 forward = -view.basis.get_column(2).normalized();
	if (fall_observer_initialized && fall_observer_position == view.origin && fall_observer_forward == forward) {
		return;
	}
	fall_observer_initialized = true;
	fall_observer_position = view.origin;
	fall_observer_forward = forward;
	if (const auto process = process_material(this); process.is_valid()) {
		process->set_shader_parameter("fall_camera_position", view.origin);
		process->set_shader_parameter("fall_camera_forward", forward);
	}
}

void SkyRainNative::configure_contact_search(GPUParticles3D *splash, const Ref<ShaderMaterial> &material, const Ref<Resource> &settings) {
	const int mode = settings->get("splash_collision");
	const bool cached = mode == TRAJECTORY_CACHE;
	auto *renderer = RenderingServer::get_singleton();
	const String method = renderer->get_current_rendering_method();
	const bool falling = mode == FALLING_DROP_CONTACT && camera_biased_fall && (method == "forward_plus" || method == "mobile");
	const bool changed = cached != contact_cache.is_valid() || falling != falling_drop_contacts;
	if (falling_drop_contacts && !falling) {
		set_sub_emitter(authored_sub_emitter);
		if (const auto process = process_material(this); process.is_valid()) {
			process->set_shader_parameter("contact_chance", 0.0);
		}
	}
	falling_drop_contacts = falling;
	if (falling) {
		splash->set_emitting(false);
	}
	splash->set_lifetime(double(settings->get("splash_lifetime")) + (cached || falling ? 0.0 : CONTACT_SEARCH_SECONDS));
	material->set_shader_parameter("external_impacts", falling);
	material->set_shader_parameter("cached_impacts", cached);
	if (cached) {
		if (contact_cache.is_null()) {
			contact_cache.instantiate();
		}
		contact_cache->configure(settings);
		const auto texture = contact_cache->get_texture();
		material->set_shader_parameter("impact_cache", texture);
		material->set_shader_parameter("impact_path_count", texture->get_width());
		material->set_shader_parameter("duplicate_radius", Math::max(double(settings->get("splash_duplicate_radius")), 0.0));
		material->set_shader_parameter("trajectory_radius", Math::max(double(settings->get("fall_volume_radius")), 0.1));
	} else if (contact_cache.is_valid()) {
		contact_cache.unref();
		material->set_shader_parameter("impact_cache", Variant());
	}
	if (changed) {
		// Restart the particle RID without enabling autonomous emission in a passive receiver.
		renderer->particles_restart(splash->get_base());
	}
}

void SkyRainNative::_physics_process(double delta) {
	if (contact_cache.is_valid()) {
		if (auto *camera = get_observer()) {
			contact_cache->update(delta, get_world_3d(), camera->get_camera_transform(), wind);
		}
	}
}

void SkyRainNative::apply_rain(double next_intensity, Vector2 next_wind, bool next_active, Camera3D *camera, double delta, bool collision_enabled) {
	next_intensity = Math::clamp(next_intensity, 0.0, 1.0);
	const Ref<Resource> settings = authored_settings;
	if (is_node_ready()) {
		const bool visible = next_active && next_intensity > 0.0 && (settings.is_null() || bool(settings->get("enabled")));
		update_camera_motion(camera, delta, visible);
		if (visible && camera_biased_fall) {
			update_fall_observer(camera);
		}
		if (visible && collision_enabled && camera && splashes()) {
			update_contact_view(camera, settings);
		}
		update_contact_normal_field(camera, visible && collision_enabled, settings);
	}
	if (intensity == next_intensity && wind == next_wind && active == next_active && surface_collision_enabled == collision_enabled) {
		return;
	}
	intensity = next_intensity;
	wind = next_wind;
	active = next_active;
	surface_collision_enabled = collision_enabled;
	if (is_node_ready()) {
		update_layers(settings);
	}
}

void SkyRainNative::set_contact_receivers(const Array &receivers) {
	contact_receivers = receivers;
}

void SkyRainNative::update_contact_normal_field(Camera3D *camera, bool visible, const Ref<Resource> &settings) {
	auto *field = Object::cast_to<Node>(ObjectDB::get_instance(contact_normal_field));
	auto *splash = splashes();
	auto *renderer = RenderingServer::get_singleton();
	if (!visible || !camera || !splash || !falling_drop_contacts || !is_visible_in_tree() || !splash->is_visible_in_tree() ||
			settings.is_null() || !bool(settings->get("splashes_enabled")) || double(settings->get("contact_normal_strength")) <= 0.0 ||
			contact_receivers.is_empty() || renderer->get_current_rendering_method() != "forward_plus" ||
			DisplayServer::get_singleton()->get_name() == "headless") {
		if (field) {
			field->call("deactivate");
		}
		return;
	}
	if (!field) {
		const Ref<PackedScene> scene = ResourceLoader::get_singleton()->load(CONTACT_NORMAL_FIELD_SCENE);
		if (scene.is_null()) {
			return;
		}
		field = scene->instantiate();
		contact_normal_field = ObjectID(field->get_instance_id());
		add_child(field);
	}
	field->call("update_contacts", splash, camera, contact_receivers, settings->get("contact_normal_strength"));
}

void SkyRainNative::update_camera_motion(Camera3D *camera, double delta, bool visible) {
	if (!visible || !camera) {
		view_camera = ObjectID();
		set_camera_motion(Vector3());
		return;
	}
	const Transform3D view = camera->get_camera_transform();
	const ObjectID id(camera->get_instance_id());
	if (view_camera != id) {
		view_camera = id;
		view_transform = view;
		set_camera_motion(Vector3());
		return;
	}
	if (delta <= 0.0) {
		return;
	}
	const Vector3 translation = view.origin - view_transform.origin;
	const Vector3 forward = -view.basis.get_column(2).normalized();
	const Vector3 previous_forward = -view_transform.basis.get_column(2).normalized();
	view_transform = view;
	// Reset streaks on a camera cut.
	if (delta > 0.25 || translation.length_squared() > 16.0 || forward.dot(previous_forward) < 0.70) {
		set_camera_motion(Vector3());
		return;
	}
	set_camera_motion((translation * 0.5 + (forward - previous_forward)) / delta);
}

void SkyRainNative::set_camera_motion(Vector3 value) {
	if (camera_motion.is_equal_approx(value)) {
		return;
	}
	camera_motion = value;
	set_instance_shader_parameter("camera_motion", value);
	if (auto *layer = middle()) {
		layer->set_instance_shader_parameter("camera_motion", value);
	}
	if (auto *layer = distant()) {
		layer->set_instance_shader_parameter("camera_motion", value);
	}
}

void SkyRainNative::update_contact_view(Camera3D *camera, const Ref<Resource> &settings) {
	const Transform3D view = camera->get_camera_transform();
	const Vector3 direction = -view.basis.get_column(2);
	const Vector2 forward = Vector2(direction.x, direction.z).normalized();
	if (!forward.is_equal_approx(contact_forward)) {
		contact_forward = forward;
		if (const auto contacts = process_material(splashes()); contacts.is_valid()) {
			contacts->set_shader_parameter("camera_forward", forward);
		}
	}
	sync_contact_water(view.origin, settings);
}

void SkyRainNative::sync_contact_water(Vector3 center, const Ref<Resource> &settings) {
	const Node *exposure = get_node_or_null(NodePath("../../WeatherExposure"));
	const Ref<Resource> water = exposure ? Ref<Resource>(exposure->get("settings")) : Ref<Resource>();
	double plane = NO_WATER_PLANE;
	struct Candidate {
		Transform3D transform;
		Vector2 half_extents;
		double distance_squared;
		bool sphere;
	};
	std::vector<Candidate> regions;
	if (water.is_valid() && bool(water->get("enabled"))) {
		const double level = water->get("global_water_level");
		if (bool(water->get("global_water_enabled")) && std::isfinite(level)) {
			plane = level;
		}
		if (bool(water->get("local_water_regions_enabled"))) {
			const Ref<Resource> middle_settings = settings.is_valid() ? Ref<Resource>(settings->get("middle_layer")) : Ref<Resource>();
			const double reach = middle_settings.is_valid() ? Math::max(16.0, Vector2(middle_settings->get("spawn_radii")).y + 8.0) : 36.0;
			const auto world = get_world_3d();
			for (const Variant &entry : get_tree()->get_nodes_in_group("dynamic_sky_water_regions")) {
				auto *region = Object::cast_to<Node3D>(entry);
				if (!region || !bool(region->get("enabled")) || region->get_world_3d() != world) {
					continue;
				}
				const Transform3D transform = region->get_global_transform();
				const Basis &basis = transform.basis;
				if (std::abs(basis.determinant()) < 0.000001 || basis.get_column(1).normalized().y < 0.9999) {
					continue;
				}
				const Vector2 extents = water_region_extents(region);
				if (extents == Vector2()) {
					continue;
				}
				const double radius = basis.get_column(0).length() * extents.x + basis.get_column(2).length() * extents.y;
				const Vector3 offset = transform.origin - center;
				const double distance = Vector2(offset.x, offset.z).length_squared();
				if (distance <= (reach + radius) * (reach + radius)) {
					const bool sphere = Object::cast_to<SphereShape3D>(region->get("region")) != nullptr;
					regions.push_back({ transform, extents, distance, sphere });
				}
			}
		}
	}
	std::stable_sort(regions.begin(), regions.end(), [](const Candidate &a, const Candidate &b) { return a.distance_squared < b.distance_squared; });
	const int count = Math::min(int(regions.size()), MAX_WATER_REGIONS);
	PackedVector4Array rows;
	if (count > 0) {
		rows.resize(MAX_WATER_REGIONS * 3);
	}
	for (int index = 0; index < count; ++index) {
		const Candidate &region = regions[index];
		const double height = region.transform.origin.y;
		const Transform3D local = region.transform.affine_inverse();
		const Vector3 x = local.basis.get_column(0);
		const Vector3 y = local.basis.get_column(1);
		const Vector3 z = local.basis.get_column(2);
		rows.set(index * 3, Vector4(x.x, z.x, local.origin.x + y.x * height, region.half_extents.x));
		rows.set(index * 3 + 1, Vector4(x.z, z.z, local.origin.z + y.z * height, region.half_extents.y));
		rows.set(index * 3 + 2, Vector4(height, region.sphere ? 1.0 : 0.0, 0.0, 0.0));
	}
	if (plane == contact_water_plane && rows == contact_water_regions) {
		return;
	}
	contact_water_plane = plane;
	contact_water_regions = rows;
	auto *splash = splashes();
	const Ref<ShaderMaterial> materials[] = { process_material(splash), draw_material(splash, 0), process_material(middle()), process_material(this) };
	for (const Ref<ShaderMaterial> &material : materials) {
		if (material.is_valid()) {
			material->set_shader_parameter("rain_water_plane", plane);
			material->set_shader_parameter("rain_water_count", count);
			if (!rows.is_empty()) {
				material->set_shader_parameter("rain_water_regions", rows);
			}
		}
	}
}

void SkyRainNative::update_layers(const Ref<Resource> &settings) {
	const double storm = Math::smoothstep(0.68, 1.0, intensity) * Math::smoothstep(7.0, 13.5, double(wind.length()));
	const bool spray_active = storm > 0.0 && surface_collision_enabled && (settings.is_null() || bool(settings->get("spray_enabled")));
	const bool enabled = settings.is_null() || bool(settings->get("enabled"));
	apply_layer(this, storm, enabled, true);
	// Middle rain can feed StormSpray even with its visible drop pass detached.
	apply_layer(middle(), storm, enabled, !camera_biased_fall || spray_active);
	apply_layer(distant(), storm, enabled, !camera_biased_fall);
	auto *splash = splashes();
	if (!splash) {
		return;
	}
	const bool visible = surface_contacts_visible(settings);
	splash->set_visible(visible);
	splash->set_amount_ratio(intensity);
	if (const auto process = process_material(splash); process.is_valid()) {
		const double scale = settings.is_valid() ? double(settings->get("wind_velocity_scale")) : 1.0;
		process->set_shader_parameter("wind", wind * scale);
	}
	if (!visible) {
		if (auto *field = ObjectDB::get_instance(contact_normal_field)) {
			field->call("deactivate");
		}
	}
	const bool should_emit = visible && active && intensity > 0.0;
	if (falling_drop_contacts) {
		update_falling_drop_contact_source(splash, should_emit, visible, settings);
	} else if (splash->is_emitting() != should_emit) {
		if (!should_emit && contact_cache.is_valid()) {
			contact_cache->clear();
		}
		splash->set_emitting(should_emit);
	}
	set_physics_process(should_emit && contact_cache.is_valid());
}

bool SkyRainNative::surface_contacts_visible(const Ref<Resource> &settings) const {
	return surface_collision_enabled && (settings.is_null() ||
			(bool(settings->get("enabled")) && bool(settings->get("splashes_enabled")) && double(settings->get("splash_frequency")) > 0.0));
}

void SkyRainNative::update_falling_drop_contact_source(GPUParticles3D *splash, bool emitting, bool visible, const Ref<Resource> &settings) {
	const NodePath target = emitting ? get_path_to(splash) : NodePath();
	if (get_sub_emitter() != target) {
		set_sub_emitter(target);
		if (!visible) {
			RenderingServer::get_singleton()->particles_restart(splash->get_base());
		}
	}
	const Ref<Resource> near_settings = settings.is_valid() ? Ref<Resource>(settings->get("near_layer")) : Ref<Resource>();
	const double chance = near_settings.is_valid() ? double(near_settings->get("contact_chance")) : 0.92;
	if (const auto process = process_material(this); process.is_valid()) {
		process->set_shader_parameter("contact_chance", emitting ? chance : 0.0);
	}
}

void SkyRainNative::apply_layer(GPUParticles3D *layer, double storm, bool enabled, bool should_simulate) {
	if (!layer) {
		return;
	}
	layer->set_amount_ratio(intensity);
	if (const auto material = process_material(layer); material.is_valid()) {
		material->set_shader_parameter("wind", wind);
		material->set_shader_parameter("storm", storm);
	}
	layer->set_instance_shader_parameter("storm", storm);
	const bool should_emit = should_simulate && active && intensity > 0.0 && enabled;
	if (layer->is_emitting() != should_emit) {
		layer->set_emitting(should_emit);
	}
}

} // namespace dynamic_sky
