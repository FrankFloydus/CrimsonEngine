#include "airborne.hpp"

#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/fog_volume.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/math.hpp>
#include <cmath>
#include <limits>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr auto SOURCE_WIND_FOG_MATERIAL = "res://addons/dynamic_sky/weather/airborne/wind_fog_source_material.tres";
constexpr int VOLUMETRIC_FOG = 0;
constexpr int POST_PROCESS_FOG = 1;
constexpr int SOURCE_SNOW = 3;
constexpr int SOURCE_SNOW_AND_DUST = 4;
constexpr double NOISE_PERIOD_METERS = 64.0;
constexpr double PROBE_INTERVAL = 0.15;
constexpr double NIGHT_DUST_FOG_SCATTERING = 0.12;
constexpr double DEFAULT_DUST_WIND_VELOCITY = 14.0;
constexpr double CALM_PRESET_WIND = 2.20;
constexpr double STORM_PRESET_WIND = 19.31;
constexpr int ROOF_QUERY_LIMIT = 32;
constexpr double MAXIMUM_BOX_THICKNESS_RATIO = 0.30;

double post_process_weather_amount(const Ref<Resource> &settings, double rain, double snow, double dust, double wind_speed) {
	const double storm_weight = Math::smoothstep(7.0, 17.0, wind_speed);
	const double rain_amount = Math::lerp(double(settings->get("rain_amount")), double(settings->get("storm_amount")), storm_weight) * rain;
	const double snow_amount = double(settings->get("blizzard_amount")) * snow * Math::lerp(0.15, 1.0, storm_weight);
	const double dust_amount = double(settings->get("dust_amount")) * dust;
	const double dry_amount = double(settings->get("dry_wind_amount")) * Math::smoothstep(5.0, 16.0, wind_speed);
	return Math::max(rain_amount + snow_amount + dust_amount, dry_amount) * double(settings->get("intensity_scale"));
}

Vector3 rgb(Color color) {
	return Vector3(color.r, color.g, color.b);
}

} // namespace

SkyAirborneRoofNative::SkyAirborneRoofNative() {
	shape.instantiate();
	query.instantiate();
	query->set_shape(shape);
	query->set_collide_with_areas(false);
	query->set_collide_with_bodies(true);
}

void SkyAirborneRoofNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("decode_roof", "observer", "hit"), &SkyAirborneRoofNative::decode_roof);
	ClassDB::bind_method(D_METHOD("find_nearby_roof", "space", "observer", "span", "probe_height", "mask", "excluded"),
			&SkyAirborneRoofNative::find_nearby_roof);
}

Dictionary SkyAirborneRoofNative::decode_roof(Vector3 observer, const Dictionary &hit) const {
	auto *body = Object::cast_to<CollisionObject3D>(hit.get(StringName("collider"), Variant()));
	if (!body || hit.is_empty()) {
		return {};
	}
	const int id = hit[StringName("shape")];
	const uint32_t owner = body->shape_find_owner(id);
	const Transform3D transform = body->get_global_transform() * body->shape_owner_get_transform(owner);
	const Vector3 up(0, 1, 0);
	if (transform.basis.get_column(1).normalized().dot(up) < 0.995) {
		return {};
	}
	for (int index = 0; index < body->shape_owner_get_shape_count(owner); ++index) {
		if (body->shape_owner_get_shape_index(owner, index) != id) {
			continue;
		}
		const Ref<BoxShape3D> box = body->shape_owner_get_shape(owner, index);
		if (box.is_null()) {
			return {};
		}
		const Vector3 size = box->get_size();
		if (size.y > Math::min(size.x, size.z) * MAXIMUM_BOX_THICKNESS_RATIO) {
			return {};
		}
		const Transform3D from_world = transform.affine_inverse();
		const Vector3 local = from_world.xform(observer);
		const Vector3 half_size = size * 0.5;
		if (local.y >= half_size.y) {
			return {};
		}
		const Vector2 margin(std::abs(local.x) - half_size.x, std::abs(local.z) - half_size.z);
		const Vector2 scale(transform.basis.get_column(0).length(), transform.basis.get_column(2).length());
		Dictionary result;
		result[StringName("box_from_world")] = from_world;
		result[StringName("half_size")] = half_size;
		result[StringName("distance_squared")] = (margin.max(Vector2()) * scale).length_squared();
		return result;
	}
	return {};
}

Dictionary SkyAirborneRoofNative::find_nearby_roof(PhysicsDirectSpaceState3D *space, Vector3 observer, double span,
		double probe_height, uint32_t mask, const TypedArray<RID> &excluded) {
	if (!space || mask == 0 || probe_height <= 0.0) {
		return {};
	}
	// Search across the fog footprint and the existing overhead probe's vertical span.
	shape->set_size(Vector3(span * 2.0, probe_height + 0.2, span * 2.0));
	query->set_transform(Transform3D(Basis(), observer + Vector3(0, (probe_height - 0.2) * 0.5, 0)));
	query->set_collision_mask(mask);
	query->set_exclude(excluded);
	Dictionary closest;
	double best_distance = std::numeric_limits<double>::infinity();
	for (const Variant &entry : space->intersect_shape(query, ROOF_QUERY_LIMIT)) {
		const Dictionary candidate = decode_roof(observer, entry);
		if (candidate.is_empty()) {
			continue;
		}
		const double distance = candidate[StringName("distance_squared")];
		if (distance < best_distance) {
			best_distance = distance;
			closest = candidate;
		}
	}
	return closest;
}

void SkyAirborneNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("bind_environment", "environment"), &SkyAirborneNative::bind_environment);
	ClassDB::bind_method(D_METHOD("get_authored_volumetric_fog_enabled"), &SkyAirborneNative::get_authored_volumetric_fog_enabled);
	ClassDB::bind_method(D_METHOD("apply_weather", "rain", "snow", "dust", "wind", "delta", "sun_elevation", "camera_override",
			"use_surface_collision", "exposure", "fog_amount", "nominal_wind_speed", "dust_fog_radiance_scale"),
			&SkyAirborneNative::apply_weather, DEFVAL(0.7), DEFVAL(Variant()), DEFVAL(false), DEFVAL(1.0), DEFVAL(0.0), DEFVAL(-1.0), DEFVAL(1.0));
	ClassDB::bind_static_method("SkyAirborneNative", D_METHOD("source_wind_fraction", "speed"), &SkyAirborneNative::source_wind_fraction);
}

bool SkyAirborneNative::is_preview() const {
	return get("editor_preview");
}

void SkyAirborneNative::_ready() {
	set_physics_process(false);
	if (Engine::get_singleton()->is_editor_hint() && !is_preview()) {
		return;
	}
	ground_height = get_global_position().y;
	ground_target = ground_height;
	const Ref<ShaderMaterial> source = ResourceLoader::get_singleton()->load(SOURCE_WIND_FOG_MATERIAL);
	if (source.is_valid()) {
		source_fog_material = source->duplicate();
	}
	auto *post = Object::cast_to<MeshInstance3D>(get_node_or_null(NodePath("PostProcessWindFog")));
	if (post) {
		post_process_material = post->get_material_override();
	}
}

void SkyAirborneNative::restore_fog() {
	if (environment.is_valid() && !is_preview()) {
		environment->set_volumetric_fog_enabled(authored_fog_enabled);
	}
}

void SkyAirborneNative::_exit_tree() {
	restore_fog();
	camera_id = ObjectID();
}

void SkyAirborneNative::bind_environment(const Ref<Environment> &next_environment) {
	if (environment == next_environment) {
		return;
	}
	restore_fog();
	environment = next_environment;
	authored_fog_enabled = environment.is_valid() && environment->is_volumetric_fog_enabled();
}

bool SkyAirborneNative::get_authored_volumetric_fog_enabled() const {
	return authored_fog_enabled;
}

double SkyAirborneNative::source_wind_fraction(double speed) {
	if (speed <= CALM_PRESET_WIND) {
		return Math::clamp(speed / CALM_PRESET_WIND, 0.0, 1.0) * 0.1;
	}
	return Math::lerp(0.1, 1.0, Math::clamp(Math::inverse_lerp(CALM_PRESET_WIND, STORM_PRESET_WIND, speed), 0.0, 1.0));
}

void SkyAirborneNative::apply_weather(double rain, double snow, double dust, Vector2 wind, double delta, double sun_elevation,
		Camera3D *camera_override, bool use_surface_collision, double exposure, double fog_amount, double nominal_wind_speed,
		double dust_fog_radiance_scale) {
	const bool preview = is_preview();
	if (!is_inside_tree() || (Engine::get_singleton()->is_editor_hint() && !preview)) {
		return;
	}
	auto *volume = Object::cast_to<FogVolume>(get_node_or_null(NodePath("GroundHaze")));
	auto *post = Object::cast_to<MeshInstance3D>(get_node_or_null(NodePath("PostProcessWindFog")));
	Node *sandstorm = get_node_or_null(NodePath("SandstormParticles"));
	Node *source_dust = get_node_or_null(NodePath("SourceDustParticles"));
	if (!volume || !post || !sandstorm) {
		return;
	}

	const double local_exposure = Math::clamp(exposure, 0.0, 1.0);
	auto *camera = camera_override && camera_override->is_inside_tree() ? camera_override :
			(preview ? nullptr : get_viewport()->get_camera_3d());
	const double gust_speed = wind.length();
	const double strength = Math::smoothstep(2.0, 15.0, gust_speed);
	const double rain_mist = double(get("rain_density")) * std::pow(rain, 1.4) * Math::lerp(0.56, 1.0, strength);
	const double snow_mist = double(get("snow_density")) * std::pow(snow, 1.2) * Math::lerp(0.16, 1.0, strength);
	const double dust_mist = double(get("dust_density")) * dust;
	const double dry_mist = Math::max(double(get("dry_wind_density")) * Math::smoothstep(5.0, 16.0, gust_speed) -
			rain_mist - snow_mist - dust_mist, 0.0);
	const double density = rain_mist + snow_mist + dust_mist + dry_mist;
	const Ref<Resource> fog_settings = get("wind_fog_settings");
	const int mode = fog_settings.is_valid() ? int(fog_settings->get("mode")) : VOLUMETRIC_FOG;
	const bool source_dust_mode = mode == SOURCE_SNOW_AND_DUST;
	const bool source_fog = mode == SOURCE_SNOW || source_dust_mode;
	const bool dust_field = source_dust_mode && source_dust && dust > Math::max(0.30, Math::max(rain, snow));
	double post_amount = 0.0;
	double source_weight = 0.0;
	if (mode == POST_PROCESS_FOG) {
		post_amount = post_process_weather_amount(fog_settings, rain, snow, dust, gust_speed) * local_exposure;
	} else if (dust_field) {
		source_weight = Math::smoothstep(0.30, 0.70, dust) * (1.0 - Math::smoothstep(0.0, 0.32, Math::max(rain, snow)));
		post_amount = double(fog_settings->get("dust_amount")) * dust * source_weight *
				double(fog_settings->get("intensity_scale")) * local_exposure;
	} else if (source_fog) {
		source_weight = Math::smoothstep(0.0, 0.20, snow) * (1.0 - Math::smoothstep(0.0, 0.32, Math::max(rain, dust)));
		const double fog_contribution = Math::clamp((fog_amount - 0.4) / 0.6, 0.0, 1.0);
		post_amount = (fog_contribution + snow * snow) * 0.28 * double(fog_settings->get("intensity_scale")) * source_weight * local_exposure;
	}
	const double exposed_density = density * local_exposure * (1.0 - source_weight);
	const bool forward_plus = RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus";
	const bool fog_active = camera && exposed_density > 0.0002 && environment.is_valid() && forward_plus &&
			(!preview || environment->is_volumetric_fog_enabled()) && (mode == VOLUMETRIC_FOG || source_fog);
	const bool post_active = camera && environment.is_valid() && post_amount > 0.0002;
	const uint32_t mask = get("shelter_mask");
	const bool next_roof_active = !preview && camera && (dust_field || (post_active && source_fog && forward_plus)) &&
			mask != 0 && double(get("roof_probe_height")) > 0.0 && camera->get_world_3d() == get_world_3d();
	if (roof_active != next_roof_active) {
		roof_active = next_roof_active;
		probe_time = 0.0;
		if (roof_active && roof_probe.is_null()) {
			roof_probe.instantiate();
		} else if (!roof_active) {
			bind_source_roof({}, false);
		}
	}
	const bool tracking_active = fog_active || post_active || (camera && dust * local_exposure > 0.001);
	volume->set_visible(fog_active);
	post->set_visible(post_active);
	if (environment.is_valid() && !preview) {
		environment->set_volumetric_fog_enabled(authored_fog_enabled || fog_active);
	}
	set_physics_process(tracking_active && !preview);
	if (!tracking_active) {
		camera_id = ObjectID();
		probe_time = 0.0;
		sandstorm->call("apply_dust", 0.0, wind, Variant(), ground_height, 0.0, sun_elevation);
		if (source_dust) {
			source_dust->call("stop");
		}
		return;
	}
	const ObjectID next_camera_id(camera->get_instance_id());
	if (camera_id != next_camera_id) {
		camera_id = next_camera_id;
		probe_time = 0.0;
		bind_source_roof({}, false);
	}

	wind_travel = (wind_travel + wind * delta).posmod(NOISE_PERIOD_METERS);
	const double tracking = 1.0 - std::exp(-delta * 5.0);
	if (preview) {
		ground_target = get_global_position().y;
	}
	ground_height = Math::lerp(ground_height, ground_target, tracking);
	shelter = Math::lerp(shelter, shelter_target, tracking);
	const double wind_speed = nominal_wind_speed >= 0.0 ? nominal_wind_speed : gust_speed;
	const bool emit_dust = bool(get("dust_particles_enabled")) && bool(get("particles_visible"));
	const double legacy_dust = dust_field || !emit_dust ? 0.0 : dust * local_exposure;
	const bool collision = use_surface_collision && !preview;
	const Color radiance = environment.is_valid() ? environment->get_fog_light_color().srgb_to_linear() * environment->get_fog_light_energy() :
			Color(get("dust_color")).srgb_to_linear();
	const Vector2 sprite_sizes(get("dust_card_size"), get("dust_grain_size"));
	const double wind_velocity = get("dust_wind_velocity");
	const double alpha = get("dust_particle_alpha");
	const double night_opacity = get("night_billow_opacity");
	const Color tint = get("dust_particle_tint");
	const double randomness = get("dust_velocity_randomization");
	const double time_scale = get("dust_particle_time_scale");
	sandstorm->call("apply_dust", legacy_dust, wind * (wind_velocity / DEFAULT_DUST_WIND_VELOCITY), camera,
			ground_height, shelter, sun_elevation, collision, radiance, alpha, night_opacity, tint, sprite_sizes, randomness, time_scale);
	if (dust_field && emit_dust) {
		source_dust->call("apply_dust", dust * local_exposure, wind, camera, shelter, sun_elevation, radiance, wind_speed,
				collision ? mask : 0, alpha, night_opacity, tint, sprite_sizes, wind_velocity, randomness, time_scale);
	} else if (source_dust) {
		source_dust->call("stop");
	}
	if (post_active) {
		double radiance_scale = 1.0;
		if (source_fog) {
			const double fraction = dust_field ? source_wind_fraction(wind_speed) : std::sqrt(Math::clamp(wind_speed / 15.0, 0.0, 1.0));
			// Keep the calibrated base advection and carry the resolved gust into its speed.
			const double gust_gain = dust_field && wind_speed > 0.001 ? gust_speed / wind_speed : 1.0;
			update_source_fog_motion(fog_settings, wind.normalized(), fraction, gust_gain, snow, delta);
		}
		if (dust_field) {
			radiance_scale = Math::lerp(NIGHT_DUST_FOG_SCATTERING, double(fog_settings->get("daylight_dust_scattering")),
					Math::smoothstep(0.0, 0.30, sun_elevation)) * dust_fog_radiance_scale;
		}
		update_post_process(fog_settings, camera, wind, post_amount, delta, source_fog, radiance_scale);
	}
	if (!fog_active) {
		return;
	}

	const Vector3 position = camera->get_global_position();
	volume->set_global_position(Vector3(Math::snapped(position.x, real_t(8.0)), ground_height + volume->get_size().y * 0.34,
			Math::snapped(position.z, real_t(8.0))));
	const Color mist_tint = Color(get("rain_color")) * (rain_mist / density) + Color(get("snow_color")) * (snow_mist / density) +
			Color(get("dust_color")) * (dust_mist / density) + Color(0.75, 0.76, 0.75) * (dry_mist / density);
	const double height = (rain_mist * 2.6 + snow_mist * 1.9 + dust_mist * 5.5 + dry_mist * 2.1) / density;
	const double dust_weight = dust_mist / density;
	const double daylight = Math::smoothstep(-0.12, 0.32, sun_elevation);
	const double dust_fill = double(get("dust_ambient_scattering")) * Math::lerp(0.45, 1.0, daylight);
	const double fill_strength = Math::lerp(density * 0.13, dust_fill, dust_weight);
	const Color source_color = mist_tint.srgb_to_linear().lerp(environment->get_fog_light_color().srgb_to_linear(), dust_weight);
	const Color source_radiance = source_color * fill_strength * environment->get_fog_light_energy() * local_exposure * (1.0 - source_weight);
	const Ref<ShaderMaterial> material = volume->get_material();
	if (material.is_valid()) {
		material->set_shader_parameter("mass_density", exposed_density);
		material->set_shader_parameter("mist_color", mist_tint);
		material->set_shader_parameter("height_scale", height);
		material->set_shader_parameter("wind_travel", wind_travel);
		material->set_shader_parameter("ground_height", ground_height);
		material->set_shader_parameter("camera_position", position);
		material->set_shader_parameter("shelter", shelter);
		material->set_shader_parameter("ambient_scattering", rgb(source_radiance));
	}
}

void SkyAirborneNative::update_source_fog_motion(const Ref<Resource> &settings, Vector2 direction, double fraction,
		double gust_gain, double snow, double delta) {
	const Vector2 horizontal = direction * (7.168 * Math::clamp(0.7 * std::pow(fraction, 1.4), 0.05, 1.0) * gust_gain);
	const double downward = Math::clamp((snow * 10.0 - 1.0) / 5600.0, 0.0, 0.00125) * 640.0;
	const double tile = Math::max(double(settings->get("noise_scale_meters")) * 0.625, 0.1);
	// The long Blizzard layer repeats over eight short wind fog tiles.
	source_fog_travel = (source_fog_travel + Vector3(horizontal.x, -downward, horizontal.y) * delta).posmod(tile * 8.0);
}

void SkyAirborneNative::update_post_process(const Ref<Resource> &settings, Camera3D *camera, Vector2 wind, double amount,
		double delta, bool source, double radiance_scale) {
	auto *post = Object::cast_to<MeshInstance3D>(get_node_or_null(NodePath("PostProcessWindFog")));
	const Ref<ShaderMaterial> material = source ? source_fog_material : post_process_material;
	if (!post || material.is_null()) {
		return;
	}
	const double fog_scale = Math::max(double(settings->get("noise_scale_meters")), 0.1);
	if (post->get_material_override() != material) {
		post->set_material_override(material);
	}
	if (source) {
		material->set_shader_parameter("fog_travel", source_fog_travel);
	} else {
		// Both legacy octaves repeat over ten broad tiles.
		post_process_travel = (post_process_travel + wind * delta).posmod(fog_scale * 10.0);
		material->set_shader_parameter("wind_travel", post_process_travel);
	}
	const Vector3 observer = camera->get_camera_transform().origin;
	post->set_global_position(observer);
	const Color radiance = environment->get_fog_light_color().srgb_to_linear() * (environment->get_fog_light_energy() * radiance_scale);
	material->set_shader_parameter("fog_radiance", rgb(radiance));
	material->set_shader_parameter("observer_world", observer);
	material->set_shader_parameter("weather_amount", amount);
	material->set_shader_parameter("trace_distance", settings->get("trace_distance_meters"));
	material->set_shader_parameter("sample_step", settings->get("sample_step_meters"));
	material->set_shader_parameter("noise_scale", fog_scale);
	material->set_shader_parameter("extinction_per_meter", settings->get("extinction_per_meter"));
	material->set_shader_parameter("density_variation", settings->get("density_variation"));
	material->set_shader_parameter("shelter", shelter);
}

void SkyAirborneNative::bind_source_roof(const Dictionary &box, bool replace_scalar) {
	const Vector3 half_size = box.get(StringName("half_size"), Vector3());
	const Transform3D from_world = box.get(StringName("box_from_world"), Transform3D());
	if (half_size == source_roof_half_size && from_world == source_roof_from_world && replace_scalar == source_roof_replaces_scalar) {
		return;
	}
	source_roof_half_size = half_size;
	source_roof_from_world = from_world;
	source_roof_replaces_scalar = replace_scalar;
	if (source_fog_material.is_valid()) {
		source_fog_material->set_shader_parameter("roof_half_size", half_size);
		source_fog_material->set_shader_parameter("roof_from_world", from_world);
		source_fog_material->set_shader_parameter("replace_scalar_shelter", replace_scalar);
	}
	if (auto *dust = get_node_or_null(NodePath("SourceDustParticles"))) {
		dust->call("bind_roof", from_world, replace_scalar ? half_size : Vector3());
	}
}

void SkyAirborneNative::_physics_process(double delta) {
	probe_time -= delta;
	auto *camera = Object::cast_to<Camera3D>(ObjectDB::get_instance(camera_id));
	if (probe_time > 0.0 || !camera) {
		return;
	}
	probe_time = PROBE_INTERVAL;
	const uint32_t mask = get("shelter_mask");
	if (mask == 0) {
		shelter_target = 0.0;
		ground_target = get_global_position().y;
		bind_source_roof({}, false);
		return;
	}
	const Vector3 position = camera->get_global_position();
	auto *space = get_world_3d()->get_direct_space_state();
	if (!space) {
		return;
	}
	TypedArray<RID> excluded;
	for (Node *node = camera; node; node = node->get_parent()) {
		if (const auto *body = Object::cast_to<CollisionObject3D>(node)) {
			excluded.push_back(body->get_rid());
		}
	}
	shelter_target = 0.0;
	Dictionary roof_hit;
	const double roof_height = get("roof_probe_height");
	if (roof_height > 0.0) {
		const auto query = PhysicsRayQueryParameters3D::create(position, position + Vector3(0, roof_height, 0), mask, excluded);
		roof_hit = space->intersect_ray(query);
		shelter_target = roof_hit.is_empty() ? 0.0 : 1.0;
	}
	if (roof_active && roof_probe.is_valid()) {
		Dictionary box = roof_probe->decode_roof(position, roof_hit);
		const bool replace_scalar = !box.is_empty() || roof_hit.is_empty();
		const Ref<Resource> settings = get("wind_fog_settings");
		if (box.is_empty() && settings.is_valid()) {
			box = roof_probe->find_nearby_roof(space, position, settings->get("trace_distance_meters"), roof_height, mask, excluded);
		}
		bind_source_roof(box, replace_scalar && !box.is_empty());
	}
	const double depth = get("ground_probe_depth");
	if (depth > 0.0) {
		const auto query = PhysicsRayQueryParameters3D::create(position, position - Vector3(0, depth, 0), mask, excluded);
		const Dictionary hit = space->intersect_ray(query);
		if (!hit.is_empty()) {
			ground_target = Vector3(hit[StringName("position")]).y;
		}
	}
}

void register_airborne_types() {
	ClassDB::register_class<SkyAirborneRoofNative>();
	ClassDB::register_class<SkyAirborneNative>();
}

} // namespace dynamic_sky
