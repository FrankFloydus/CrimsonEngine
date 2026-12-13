#include "lightning.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace dynamic_sky {

namespace {

constexpr int PLACEMENT_ATTEMPTS = 5;
constexpr double NOMINAL_FLASH_DURATION = 1.975;
constexpr double FLASH_DURATION_VARIATION = 0.225 / NOMINAL_FLASH_DURATION;
constexpr double FULL_LIGHT_NEAR_DISTANCE = 1550.0;
constexpr double FULL_LIGHT_FAR_DISTANCE = 6500.0;

template <typename T>
T *instance(ObjectID p_id) {
	return Object::cast_to<T>(ObjectDB::get_instance(p_id));
}

ObjectID instance_id(Object *p_object) {
	return p_object == nullptr ? ObjectID() : ObjectID(p_object->get_instance_id());
}

double setting(Node3D *p_owner, const char *p_property) {
	return p_owner->get(p_property);
}

Vector3 horizontal_heading(Node3D *p_view) {
	Vector3 forward = -p_view->get_global_basis().get_column(2);
	forward.y = 0.0;
	return forward.length_squared() < 0.001 ? Vector3(0, 0, -1) : forward.normalized();
}

double hermite(double p_first, double p_last, double p_first_tangent, double p_last_tangent, double p_t) {
	const double t2 = p_t * p_t;
	const double t3 = t2 * p_t;
	return (2.0 * t3 - 3.0 * t2 + 1.0) * p_first + (t3 - 2.0 * t2 + p_t) * p_first_tangent +
			(-2.0 * t3 + 3.0 * t2) * p_last + (t3 - t2) * p_last_tangent;
}

double bolt_intensity(double p_age) {
	// The visible channel peaks before the light reaching the scene.
	constexpr double PEAK_AGE = 0.10;
	constexpr double PEAK_TANGENT = -3.509785;
	constexpr double TAIL = 1.0 - PEAK_AGE;
	const double curve = p_age <= PEAK_AGE
			? hermite(0.0, 1.0, 0.0, PEAK_TANGENT * PEAK_AGE, p_age / PEAK_AGE)
			: hermite(1.0, 0.0, PEAK_TANGENT * TAIL, 0.0, (p_age - PEAK_AGE) / TAIL);
	return std::pow(std::max(curve, 0.0), 3.0);
}

double flash_gradient(int64_t p_cell) {
	const int index = UtilityFunctions::hash(p_cell) & 15;
	return double(index < 8 ? index - 8 : index - 7) / 8.0;
}

double flash_noise(double p_sample) {
	const int64_t cell = int64_t(std::floor(p_sample));
	const double phase = p_sample - double(cell);
	const double weight = phase * phase * phase * (phase * (phase * 6.0 - 15.0) + 10.0);
	return 2.0 * Math::lerp(flash_gradient(cell) * phase, flash_gradient(cell + 1) * (phase - 1.0), weight);
}

} // namespace

SkyLightningNative::SkyLightningNative() {
	random.instantiate();
	envelope_random.instantiate();
}

void SkyLightningNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("ready", "owner"), &SkyLightningNative::ready);
	ClassDB::bind_method(D_METHOD("advance", "owner", "delta"), &SkyLightningNative::advance);
	ClassDB::bind_method(D_METHOD("physics_advance", "owner"), &SkyLightningNative::physics_advance);
	ClassDB::bind_method(D_METHOD("set_glow_environment", "owner", "sun_elevation", "cloud_base_m", "cloud_top_m", "wind", "intensity_scale"), &SkyLightningNative::set_glow_environment);
	ClassDB::bind_method(D_METHOD("get_intensity_scale", "owner", "sun_elevation", "ambient_brightness"), &SkyLightningNative::get_intensity_scale);
	ClassDB::bind_method(D_METHOD("strike_near_observer", "owner", "sheet_only"), &SkyLightningNative::strike_near_observer);
	ClassDB::bind_method(D_METHOD("copy_preview_settings_from", "owner", "source", "fields"), &SkyLightningNative::copy_preview_settings_from);
	ClassDB::bind_method(D_METHOD("preview_near_observer", "owner", "view", "sheet_only"), &SkyLightningNative::preview_near_observer);
	ClassDB::bind_method(D_METHOD("strike_at", "owner", "world_position"), &SkyLightningNative::strike_at);
	ClassDB::bind_method(D_METHOD("get_flash_position"), &SkyLightningNative::get_flash_position);
	ClassDB::bind_method(D_METHOD("get_full_flash_intensity"), &SkyLightningNative::get_full_flash_intensity);
	ClassDB::bind_method(D_METHOD("clear_flash", "owner"), &SkyLightningNative::clear_flash);
	ClassDB::bind_method(D_METHOD("preview_setting_changed", "owner"), &SkyLightningNative::preview_setting_changed);
	ClassDB::bind_method(D_METHOD("apply_light_appearance", "owner"), &SkyLightningNative::apply_light_appearance);
	ClassDB::bind_method(D_METHOD("apply_effect_tint", "owner"), &SkyLightningNative::apply_effect_tint);
	ClassDB::bind_method(D_METHOD("refresh_ray_intensity", "owner"), &SkyLightningNative::refresh_ray_intensity);
	ClassDB::bind_method(D_METHOD("refresh_ray_envelope", "owner"), &SkyLightningNative::refresh_ray_envelope);
}

void SkyLightningNative::ready(Node3D *p_owner) {
	p_owner->set_process(false);
	p_owner->set_physics_process(false);
	MeshInstance3D *bolt = Object::cast_to<MeshInstance3D>(p_owner->get_node_or_null("Bolt"));
	DirectionalLight3D *impact_light = Object::cast_to<DirectionalLight3D>(p_owner->get_node_or_null("ImpactLight"));
	MeshInstance3D *glow = Object::cast_to<MeshInstance3D>(p_owner->get_node_or_null("FlashGlow"));
	bolt_id = instance_id(bolt);
	impact_light_id = instance_id(impact_light);
	glow_id = instance_id(glow);
	rays_id = instance_id(p_owner->get_node_or_null("CloudRays"));
	material = bolt != nullptr ? Ref<ShaderMaterial>(bolt->get_material_override()) : Ref<ShaderMaterial>();
	glow_material = glow != nullptr ? Ref<ShaderMaterial>(glow->get_material_override()) : Ref<ShaderMaterial>();
	if (!editor_preview) {
		if (impact_light != nullptr) {
			impact_light_base_color = impact_light->get_color();
		}
		if (Engine::get_singleton()->is_editor_hint()) {
			return;
		}
	}
	apply_light_appearance(p_owner);
	apply_effect_tint(p_owner);
	if (glow_material.is_valid()) {
		glow->hide();
		glow_material->set_shader_parameter("cloud_base_m", p_owner->get_global_position().y + setting(p_owner, "cloud_base_height"));
	}
}

void SkyLightningNative::advance(Node3D *p_owner, double p_delta) {
	elapsed += p_delta;
	if (!hit_ground) {
		const double leader_duration = setting(p_owner, "leader_duration");
		if (elapsed < leader_duration) {
			show_bolt(elapsed / leader_duration, 0.12 * return_intensity);
		} else {
			begin_return_stroke(p_owner);
		}
		return;
	}
	if (elapsed >= active_return_duration * 1.1) {
		end_channel(p_owner);
		return;
	}
	apply_return_stroke(p_owner);
}

void SkyLightningNative::physics_advance(Node3D *p_owner) {
	p_owner->set_physics_process(false);
	if (!auto_requested) {
		return;
	}
	auto_requested = false;
	Node3D *view = get_observer(p_owner);
	if (view == nullptr) {
		return;
	}
	const Vector3 forward = horizontal_heading(view);
	const Vector3 view_position = view->get_global_position();
	Vector3 candidate = distant_candidate(p_owner, view_position, forward);
	if (sheet_requested) {
		emit_sheet_flash(p_owner, candidate);
		return;
	}
	const uint32_t mask = p_owner->get("ground_mask");
	if (mask == 0 || random->randf() < setting(p_owner, "cloud_to_cloud_fraction")) {
		strike_in_clouds(p_owner, candidate, forward, view);
		return;
	}
	const double deck_y = p_owner->get_global_position().y + setting(p_owner, "cloud_base_height");
	const double start_y = deck_y + setting(p_owner, "channel_depth");
	const double end_y = std::min(double(view_position.y), deck_y) - setting(p_owner, "ground_search_depth");
	const Ref<World3D> world = p_owner->get_world_3d();
	PhysicsDirectSpaceState3D *space = world.is_valid() ? world->get_direct_space_state() : nullptr;
	if (space != nullptr) {
		for (int attempt = 0; attempt < PLACEMENT_ATTEMPTS; ++attempt) {
			const Vector3 start(candidate.x, start_y, candidate.z);
			const Vector3 end(candidate.x, end_y, candidate.z);
			const Dictionary hit = space->intersect_ray(PhysicsRayQueryParameters3D::create(start, end, mask));
			if (!hit.is_empty()) {
				const Vector3 ground = hit["position"];
				if (ground.y < deck_y) {
					strike_at(p_owner, ground);
					return;
				}
			}
			candidate = distant_candidate(p_owner, view_position, forward);
		}
	}
	strike_in_clouds(p_owner, candidate, forward, view);
}

void SkyLightningNative::set_glow_environment(Node3D *p_owner, double p_sun_elevation, double p_cloud_base_m,
		double p_cloud_top_m, const Vector2 &p_wind, double p_intensity_scale) {
	visual_intensity_scale = p_intensity_scale;
	if (glow_material.is_valid()) {
		glow_material->set_shader_parameter("sun_elevation", p_sun_elevation);
		glow_material->set_shader_parameter("cloud_base_m", p_cloud_base_m);
	}
	Object *rays = ObjectDB::get_instance(rays_id);
	if (rays != nullptr) {
		refresh_ray_intensity(p_owner);
		rays->call("set_environment", p_cloud_top_m, p_wind);
	}
}

double SkyLightningNative::get_intensity_scale(Node3D *p_owner, double p_sun_elevation, double p_ambient_brightness) const {
	const double daylight = Math::smoothstep(-0.10, 0.18, p_sun_elevation);
	const double scale = Math::lerp(setting(p_owner, "nighttime_flash_intensity"), setting(p_owner, "daytime_flash_intensity"), daylight);
	return scale * (1.0 + setting(p_owner, "ambient_light_scale") * std::max(p_ambient_brightness, 0.0));
}

void SkyLightningNative::strike_near_observer(Node3D *p_owner, bool p_sheet_only) {
	if (Engine::get_singleton()->is_editor_hint() || !p_owner->is_node_ready() || p_owner->is_processing()) {
		return;
	}
	sheet_requested = auto_requested ? sheet_requested && p_sheet_only : p_sheet_only;
	auto_requested = true;
	p_owner->set_physics_process(true);
}

void SkyLightningNative::copy_preview_settings_from(Node3D *p_owner, Node3D *p_source, const Array &p_fields) {
	if (!Engine::get_singleton()->is_editor_hint() || p_owner->get_owner() != nullptr || p_source == nullptr) {
		return;
	}
	editor_preview = true;
	Node *rays = p_owner->get_node_or_null("CloudRays");
	if (rays != nullptr) {
		rays->set("editor_preview", true);
	}
	DirectionalLight3D *light = Object::cast_to<DirectionalLight3D>(p_source->get_node_or_null("ImpactLight"));
	if (light != nullptr) {
		impact_light_base_color = light->get_color();
	}
	for (int64_t index = 0; index < p_fields.size(); ++index) {
		const StringName field = p_fields[index];
		p_owner->set(field, p_source->get(field));
	}
}

void SkyLightningNative::preview_near_observer(Node3D *p_owner, Camera3D *p_view, bool p_sheet_only) {
	if (!editor_preview || !bool(p_owner->get("preview_flashes")) || !p_owner->is_node_ready() || p_owner->is_processing() || p_view == nullptr) {
		return;
	}
	const Vector3 forward = horizontal_heading(p_view);
	const Vector3 candidate = distant_candidate(p_owner, p_view->get_global_position(), forward);
	if (p_sheet_only) {
		emit_sheet_flash(p_owner, candidate);
	} else {
		strike_in_clouds(p_owner, candidate, forward, p_view);
	}
}

void SkyLightningNative::strike_at(Node3D *p_owner, const Vector3 &p_world_position) {
	if (Engine::get_singleton()->is_editor_hint() || !p_owner->is_node_ready() || !p_world_position.is_finite()) {
		return;
	}
	auto_requested = false;
	p_owner->set_physics_process(false);
	const double deck_y = p_owner->get_global_position().y + setting(p_owner, "cloud_base_height");
	const double start_y = std::max(deck_y + setting(p_owner, "channel_depth") * random->randf_range(0.75, 1.25), p_world_position.y + 35.0);
	const double drift = (start_y - p_world_position.y) * random->randf_range(0.07, 0.19);
	const double yaw = random->randf_range(0.0, Math::TAU);
	const Vector3 start(p_world_position.x + std::cos(yaw) * drift, start_y, p_world_position.z + std::sin(yaw) * drift);
	begin_channel(p_owner, start, p_world_position, get_observer(p_owner), 0.0);
}

void SkyLightningNative::clear_flash(Node3D *p_owner) {
	if (auto_requested) {
		auto_requested = false;
		sheet_requested = false;
		p_owner->set_physics_process(false);
	}
	if (p_owner->is_processing()) {
		end_channel(p_owner);
	}
}

void SkyLightningNative::preview_setting_changed(Node3D *p_owner) {
	if (editor_preview && p_owner->is_node_ready() && !bool(p_owner->get("preview_flashes"))) {
		clear_flash(p_owner);
	}
}

void SkyLightningNative::apply_light_appearance(Node3D *p_owner) {
	DirectionalLight3D *light = instance<DirectionalLight3D>(impact_light_id);
	if (light != nullptr && (editor_preview || !Engine::get_singleton()->is_editor_hint())) {
		light->set_color(impact_light_base_color * Color(p_owner->get("light_source_tint")));
		light->set_shadow(p_owner->get("cast_shadows"));
	}
}

void SkyLightningNative::apply_effect_tint(Node3D *p_owner) {
	if (Engine::get_singleton()->is_editor_hint() && !editor_preview) {
		return;
	}
	const Color linear = Color(p_owner->get("effect_tint")).srgb_to_linear();
	const Vector3 rgb(linear.r, linear.g, linear.b);
	if (material.is_valid()) {
		material->set_shader_parameter("effect_tint", rgb);
	}
	if (glow_material.is_valid()) {
		glow_material->set_shader_parameter("effect_tint", rgb);
	}
	Object *rays = ObjectDB::get_instance(rays_id);
	if (rays != nullptr) {
		rays->call("set_effect_tint", rgb);
	}
}

void SkyLightningNative::refresh_ray_intensity(Node3D *p_owner) {
	Object *rays = ObjectDB::get_instance(rays_id);
	if (rays != nullptr) {
		rays->set("intensity", setting(p_owner, "cloud_ray_intensity") * visual_intensity_scale);
	}
}

void SkyLightningNative::refresh_ray_envelope(Node3D *p_owner) {
	Object *rays = ObjectDB::get_instance(rays_id);
	if (rays != nullptr) {
		rays->set("envelope", p_owner->get("cloud_ray_envelope"));
	}
}

Node3D *SkyLightningNative::get_observer(Node3D *p_owner) const {
	Node3D *authored = Object::cast_to<Node3D>(p_owner->get("observer"));
	if (authored != nullptr && authored->is_inside_tree()) {
		return authored;
	}
	Viewport *viewport = p_owner->get_viewport();
	return viewport != nullptr ? viewport->get_camera_3d() : nullptr;
}

Vector3 SkyLightningNative::distant_candidate(Node3D *p_owner, const Vector3 &p_view_position, const Vector3 &p_forward) {
	const double strike_angle = setting(p_owner, "strike_angle");
	const Vector3 direction = p_forward.rotated(Vector3(0, 1, 0), Math::deg_to_rad(double(random->randf_range(-strike_angle, strike_angle))));
	const double near_distance = setting(p_owner, "near_distance");
	const double distance = random->randf_range(near_distance, std::max(setting(p_owner, "far_distance"), near_distance));
	return p_view_position + direction * distance;
}

void SkyLightningNative::emit_sheet_flash(Node3D *p_owner, Vector3 p_candidate) {
	p_candidate.y = p_owner->get_global_position().y + setting(p_owner, "cloud_base_height") + setting(p_owner, "channel_depth") * 0.68;
	flash_position = p_candidate;
	p_owner->emit_signal("struck", p_candidate, setting(p_owner, "intensity") * random->randf_range(0.45, 0.64));
}

void SkyLightningNative::strike_in_clouds(Node3D *p_owner, const Vector3 &p_candidate, const Vector3 &p_forward, Node3D *p_view) {
	const double deck_y = p_owner->get_global_position().y + setting(p_owner, "cloud_base_height");
	const Vector3 up(0, 1, 0);
	Vector3 span = p_forward.cross(up) * random->randf_range(160.0, 340.0);
	span = span.rotated(up, random->randf_range(-0.52, 0.52));
	if (random->randf() < 0.5) {
		span = -span;
	}
	Vector3 start = p_candidate + span;
	Vector3 end = p_candidate - span;
	const double depth = setting(p_owner, "channel_depth");
	start.y = deck_y + depth * random->randf_range(0.67, 1.28);
	end.y = deck_y + depth * random->randf_range(0.54, 1.06);
	const double dip = (double(start.y) + end.y) * 0.5 - deck_y + random->randf_range(32.0, 105.0);
	begin_channel(p_owner, start, end, p_view, dip);
}

void SkyLightningNative::begin_channel(Node3D *p_owner, const Vector3 &p_start, const Vector3 &p_end, Node3D *p_view, double p_cloud_arc) {
	MeshInstance3D *bolt = instance<MeshInstance3D>(bolt_id);
	DirectionalLight3D *light = instance<DirectionalLight3D>(impact_light_id);
	if (bolt == nullptr || light == nullptr || material.is_null()) {
		return;
	}
	const bool cloud_channel = p_cloud_arc > 0.0;
	reported_position = cloud_channel ? p_start.lerp(p_end, 0.5) : p_end;
	flash_position = cloud_channel ? reported_position : p_start;
	Vector3 view_offset(0, 0, setting(p_owner, "far_distance"));
	Viewport *viewport = p_owner->get_viewport();
	Node3D *camera = Engine::get_singleton()->is_editor_hint() ? p_view : (viewport != nullptr ? viewport->get_camera_3d() : nullptr);
	if (camera != nullptr) {
		view_offset = camera->get_global_position() - p_end;
	} else if (p_view != nullptr) {
		view_offset = p_view->get_global_position() - p_end;
	}
	bolt->set_global_transform(Transform3D(Basis(), p_end));
	const int branch_count = p_owner->get("branch_count");
	bolt->set_mesh(SkyLightningMeshNative::build(p_start - p_end, setting(p_owner, "bolt_radius"), branch_count, view_offset, random, p_cloud_arc));
	const double relative_base = p_owner->get_global_position().y + setting(p_owner, "cloud_base_height") - p_end.y;
	material->set_shader_parameter("cloud_base_local", relative_base);
	material->set_shader_parameter("cloud_veil_depth", std::max(setting(p_owner, "channel_depth"), 25.0));
	bolt->show();
	const Vector3 eye = p_end + view_offset;
	const Vector3 light_origin = p_start + (p_end - p_start) * Vector3(0.3, 0.0, 0.3);
	const Vector3 light_direction = eye - light_origin;
	if (!light_direction.is_zero_approx()) {
		const Vector3 up = std::abs(light_direction.normalized().y) > 0.99 ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
		light->set_global_basis(Basis::looking_at(light_direction, up));
	}
	MeshInstance3D *glow = instance<MeshInstance3D>(glow_id);
	if (glow != nullptr && glow_material.is_valid()) {
		glow->set_global_position(eye);
		glow->hide();
		glow_material->set_shader_parameter("strike_position", p_start);
		glow_material->set_shader_parameter("strike_forward", -light->get_global_basis().get_column(2));
	}
	light_distance_scale = std::clamp(Math::inverse_lerp(FULL_LIGHT_FAR_DISTANCE, FULL_LIGHT_NEAR_DISTANCE, double(eye.distance_to(p_start))), 0.15, 1.0);
	light->set_param(Light3D::PARAM_ENERGY, 0.0);
	light->hide();
	return_intensity = setting(p_owner, "intensity") * random->randf_range(0.86, 1.0);
	active_return_duration = std::max(setting(p_owner, "return_duration"), 0.05) * envelope_random->randf_range(1.0 - FLASH_DURATION_VARIATION, 1.0 + FLASH_DURATION_VARIATION);
	noise_phase = envelope_random->randf_range(0.0, 25.6);
	Object *rays = ObjectDB::get_instance(rays_id);
	if (rays != nullptr) {
		refresh_ray_intensity(p_owner);
		refresh_ray_envelope(p_owner);
		rays->call("begin", flash_position, active_return_duration, noise_phase);
	}
	full_flash_intensity = 0.0;
	hit_ground = false;
	elapsed = 0.0;
	show_bolt(0.0, 0.0);
	p_owner->set_process(true);
	if (setting(p_owner, "leader_duration") == 0.0) {
		begin_return_stroke(p_owner);
	}
}

void SkyLightningNative::begin_return_stroke(Node3D *p_owner) {
	hit_ground = true;
	elapsed = std::max(elapsed - setting(p_owner, "leader_duration"), 0.0);
	if (elapsed < active_return_duration * 1.1) {
		apply_return_stroke(p_owner);
	}
	p_owner->emit_signal("struck", reported_position, return_intensity);
	// Keep long ticks classified as a channel during the callback, then recheck its state.
	if (p_owner->is_processing() && elapsed >= active_return_duration * 1.1) {
		end_channel(p_owner);
	}
}

void SkyLightningNative::apply_return_stroke(Node3D *p_owner) {
	const double progress = std::min(elapsed / active_return_duration, 1.0);
	const double light_pulse = 1.0 - 2.0 * std::abs(std::pow(progress, 0.4) - 0.5);
	const double modulation = 1.0 + 0.25 * flash_noise((noise_phase + elapsed) * 10.0);
	const double light_curve = std::pow(light_pulse * light_pulse * modulation, 3.0);
	full_flash_intensity = light_curve * return_intensity * light_distance_scale * visual_intensity_scale;
	const double light_energy = setting(p_owner, "impact_light_energy") * full_flash_intensity;
	DirectionalLight3D *light = instance<DirectionalLight3D>(impact_light_id);
	if (light != nullptr) {
		light->set_param(Light3D::PARAM_ENERGY, bool(p_owner->get("light_source_enabled")) ? light_energy : 0.0);
		light->set_visible(light->get_param(Light3D::PARAM_ENERGY) > 0.01);
	}
	MeshInstance3D *glow = instance<MeshInstance3D>(glow_id);
	if (glow != nullptr && glow_material.is_valid()) {
		const double glow_energy = light_energy * setting(p_owner, "flash_glow_intensity") / 170.0;
		glow->set_visible(glow_energy > 0.0001 && RenderingServer::get_singleton()->get_current_rendering_method() == StringName("forward_plus"));
		if (glow->is_visible()) {
			glow_material->set_shader_parameter("energy", glow_energy);
		}
	}
	const double bolt_age = elapsed / (active_return_duration * 1.1);
	show_bolt(1.055, bolt_intensity(bolt_age) * return_intensity);
}

void SkyLightningNative::end_channel(Node3D *p_owner) {
	MeshInstance3D *bolt = instance<MeshInstance3D>(bolt_id);
	if (bolt != nullptr) {
		bolt->hide();
	}
	DirectionalLight3D *light = instance<DirectionalLight3D>(impact_light_id);
	if (light != nullptr) {
		light->set_param(Light3D::PARAM_ENERGY, 0.0);
		light->hide();
	}
	MeshInstance3D *glow = instance<MeshInstance3D>(glow_id);
	if (glow != nullptr) {
		glow->hide();
	}
	Object *rays = ObjectDB::get_instance(rays_id);
	if (rays != nullptr) {
		rays->call("clear");
	}
	full_flash_intensity = 0.0;
	p_owner->set_process(false);
}

void SkyLightningNative::show_bolt(double p_progress, double p_brightness) {
	if (material.is_valid()) {
		material->set_shader_parameter("leader_progress", p_progress);
		material->set_shader_parameter("brightness", p_brightness * visual_intensity_scale);
	}
}

void register_lightning_types() {
	ClassDB::register_class<SkyLightningMeshNative>();
	ClassDB::register_class<SkyCloudRaysNative>();
	ClassDB::register_class<SkyLightningNative>();
}

} // namespace dynamic_sky
