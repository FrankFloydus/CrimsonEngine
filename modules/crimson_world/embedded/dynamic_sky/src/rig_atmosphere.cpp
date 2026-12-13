#include "sky_rig.hpp"

#include "atmosphere_settings.hpp"
#include "audio.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/collision_object3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/fog_volume.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/math.hpp>

#include <cmath>

namespace dynamic_sky {
namespace {

constexpr const char *FOG_NOISE_SHADER = "res://addons/dynamic_sky/weather/exposure/volumetric_fog_noise.gdshader";

void set_fog(const Environment &p_environment, bool p_enabled, double p_density, const Color &p_albedo,
		double p_anisotropy, double p_distance, double p_sky_affect) {
	RenderingServer::get_singleton()->environment_set_volumetric_fog(p_environment.get_rid(), p_enabled, p_density, p_albedo,
			p_environment.get_volumetric_fog_emission(), p_environment.get_volumetric_fog_emission_energy(), p_anisotropy,
			p_distance, p_environment.get_volumetric_fog_detail_spread(), p_environment.get_volumetric_fog_gi_inject(),
			p_environment.is_volumetric_fog_temporal_reprojection_enabled(), p_environment.get_volumetric_fog_temporal_reprojection_amount(),
			p_environment.get_volumetric_fog_ambient_inject(), p_sky_affect);
}

void set_ambient(const Environment &p_environment, double p_energy) {
	RenderingServer::get_singleton()->environment_set_ambient_light(p_environment.get_rid(), p_environment.get_ambient_light_color(),
			RenderingServer::EnvironmentAmbientSource(p_environment.get_ambient_source()), p_energy,
			p_environment.get_ambient_light_sky_contribution(), RenderingServer::EnvironmentReflectionSource(p_environment.get_reflection_source()));
}

void update_fog_light(DirectionalLight3D *p_light, ObjectID &r_light, double &r_base, double p_multiplier, double p_offset) {
	if (r_light.is_valid() && (!p_light || p_light->get_instance_id() != uint64_t(r_light))) {
		if (auto *previous = Object::cast_to<DirectionalLight3D>(ObjectDB::get_instance(r_light))) {
			previous->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, r_base);
		}
		r_light = ObjectID();
	}
	if (!p_light) {
		return;
	}
	if (!r_light.is_valid()) {
		r_light = p_light->get_instance_id();
		r_base = p_light->get_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY);
	}
	const double scattering = Math::max(0.0, r_base * p_multiplier + p_offset);
	if (!Math::is_equal_approx(double(p_light->get_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY)), scattering)) {
		p_light->set_param(Light3D::PARAM_VOLUMETRIC_FOG_ENERGY, scattering);
	}
}

void clear_fog_noise(ObjectID &r_volume) {
	if (auto *volume = Object::cast_to<FogVolume>(ObjectDB::get_instance(r_volume))) {
		volume->hide();
		volume->queue_free();
	}
	r_volume = ObjectID();
}

} // namespace

Ref<DynamicSkyInteriorAdjustments> SkyRigNative::active_interior_settings() const {
	const Ref<DynamicSkyInteriorAdjustments> settings = get("interior_adjustments");
	return settings.is_valid() && settings->get_enabled() ? settings : Ref<DynamicSkyInteriorAdjustments>();
}

Ref<DynamicSkyVolumetricFogSettings> SkyRigNative::active_volumetric_fog_settings() {
	const Ref<DynamicSkyVolumetricFogSettings> settings = get("volumetric_fog_settings");
	if (settings.is_null() || !settings->get_enabled() || space_mode() || bool(get("_observer_underwater")) ||
			RenderingServer::get_singleton()->get_current_rendering_method() != StringName("forward_plus")) {
		return {};
	}
	return settings;
}

void SkyRigNative::update_interior(Camera3D *p_camera, double p_delta) {
	const auto settings = active_interior_settings();
	if (settings.is_null() || settings->get_collision_mask() == 0 || !p_camera || !p_camera->is_inside_tree() ||
			space_mode() || bool(get("_observer_underwater"))) {
		clear_interior();
		return;
	}
	const ObjectID camera_id(p_camera->get_instance_id());
	const bool changed_camera = interior_camera != camera_id;
	interior_sample_remaining -= p_delta;
	if (changed_camera || interior_sample_remaining <= 0.0) {
		interior_camera = camera_id;
		interior_sample_remaining = settings->get_probe_interval();
		const Ref<World3D> world = p_camera->get_world_3d();
		TypedArray<RID> excluded;
		for (Node *ancestor = p_camera; ancestor; ancestor = ancestor->get_parent()) {
			if (const auto *body = Object::cast_to<CollisionObject3D>(ancestor)) {
				excluded.append(body->get_rid());
			}
		}
		if (!interior_probe) {
			interior_probe = std::make_shared<CardinalAudioOcclusion>();
		}
		const AudioOpenness openness = interior_probe->sample(world.is_valid() ? world->get_direct_space_state() : nullptr,
				p_camera->get_global_position(), settings->get_collision_mask(), excluded, settings->get_probe_distance());
		// A roof allows partial protection, while cave walls and ceilings close the full hemisphere.
		interior_target = (1.0 - openness.upward) * Math::lerp(0.35, 1.0, 1.0 - openness.global);
	}
	const double blend_seconds = settings->get_blend_seconds();
	const double blend = changed_camera || blend_seconds <= 0.0 ? 1.0 : 1.0 - std::exp(-p_delta * 3.0 / blend_seconds);
	interior_weight = Math::lerp(interior_weight, interior_target, blend);
	if (interior_target == 0.0 && interior_weight < 0.0001) {
		interior_weight = 0.0;
	}
}

void SkyRigNative::clear_interior() {
	interior_camera = ObjectID();
	interior_target = 0.0;
	interior_weight = 0.0;
	interior_sample_remaining = 0.0;
}

void SkyRigNative::apply_authored_volumetric_fog(Camera3D *p_camera, double p_sun_elevation) {
	const Ref<Environment> environment = get("_environment");
	const auto settings = active_volumetric_fog_settings();
	if (environment.is_null() || settings.is_null()) {
		restore_authored_volumetric_fog();
		return;
	}
	if (volumetric_weather_environment != environment) {
		restore_authored_volumetric_fog();
		volumetric_weather_environment = environment;
	}
	const Dictionary weather = get("_view_weather");
	const auto interior = active_interior_settings();
	const double interior_multiplier = interior.is_valid() ? Math::lerp(1.0, interior->get_fog_density_multiplier(), interior_weight) : 1.0;
	const double density = interior_multiplier * (settings->get_minimum_density() +
			settings->get_weather_density_multiplier() * double(weather.get(StringName("fog_density"), 0.0)) +
			settings->get_rain_density() * double(weather.get(StringName("rain"), 0.0)) +
			settings->get_snow_density() * double(weather.get(StringName("snow"), 0.0)) +
			settings->get_dust_density() * double(weather.get(StringName("dust"), 0.0)));
	const Color albedo = settings->get_night_albedo().lerp(settings->get_twilight_albedo(), Math::smoothstep(-0.25, 0.02, p_sun_elevation))
							 .lerp(settings->get_day_albedo(), Math::smoothstep(0.02, 0.27, p_sun_elevation));
	set_fog(*environment.ptr(), true, density, albedo, settings->get_anisotropy(), settings->get_distance(), settings->get_sky_affect());

	if (!p_camera || !p_camera->is_inside_tree() || density <= 0.0 || settings->get_noise_strength() <= 0.0) {
		if (fog_noise_volume.is_valid()) {
			clear_fog_noise(fog_noise_volume);
		}
		return;
	}
	auto *volume = Object::cast_to<FogVolume>(ObjectDB::get_instance(fog_noise_volume));
	if (!volume) {
		ResourceLoader *loader = ResourceLoader::get_singleton();
		const Ref<Shader> shader = loader->exists(FOG_NOISE_SHADER) ? Ref<Shader>(loader->load(FOG_NOISE_SHADER)) : Ref<Shader>();
		if (shader.is_null()) {
			return;
		}
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(shader);
		volume = memnew(FogVolume);
		volume->set_name("WeatherFogNoise");
		volume->set_shape(RenderingServer::FOG_VOLUME_SHAPE_WORLD);
		volume->set_material(material);
		add_child(volume, false, Node::INTERNAL_MODE_BACK);
		fog_noise_volume = volume->get_instance_id();
	}
	const Ref<ShaderMaterial> material = volume->get_material();
	const Vector2 wind = weather.get(StringName("wind"), Vector2());
	const Vector3 drift = Vector3(wind.x, 0.0, wind.y).normalized() * settings->get_noise_speed();
	material->set_shader_parameter("fog_tint", albedo);
	material->set_shader_parameter("fog_density", density * settings->get_noise_strength());
	material->set_shader_parameter("noise_scale_m", settings->get_noise_scale());
	material->set_shader_parameter("noise_drift", drift);
	material->set_shader_parameter("noise_distance", settings->get_noise_distance());
	material->set_shader_parameter("noise_octaves", settings->get_noise_octaves());
	material->set_shader_parameter("noise_offset", settings->get_noise_offset());
	material->set_shader_parameter("observer_position", p_camera->get_global_position());
}

void SkyRigNative::restore_authored_volumetric_fog() {
	if (volumetric_weather_environment.is_valid()) {
		const auto &environment = *volumetric_weather_environment.ptr();
		set_fog(environment, environment.is_volumetric_fog_enabled(), environment.get_volumetric_fog_density(),
				environment.get_volumetric_fog_albedo(), environment.get_volumetric_fog_anisotropy(),
				environment.get_volumetric_fog_length(), environment.get_volumetric_fog_sky_affect());
		volumetric_weather_environment.unref();
	}
	if (fog_noise_volume.is_valid()) {
		clear_fog_noise(fog_noise_volume);
	}
}

void SkyRigNative::apply_atmospheric_lighting(DirectionalLight3D *p_sun, DirectionalLight3D *p_moon,
		const Ref<Environment> &p_environment) {
	const auto interior = active_interior_settings();
	const auto fog = active_volumetric_fog_settings();
	if (interior.is_valid() && interior_weight > 0.0) {
		const double ambient = p_environment->get_ambient_light_energy() * Math::lerp(1.0, interior->get_ambient_multiplier(), interior_weight);
		if (interior_ambient_environment != p_environment && interior_ambient_environment.is_valid()) {
			set_ambient(*interior_ambient_environment.ptr(), interior_ambient_environment->get_ambient_light_energy());
		}
		interior_ambient_environment = p_environment;
		set_ambient(*p_environment.ptr(), ambient);
		p_sun->set_param(Light3D::PARAM_ENERGY, p_sun->get_param(Light3D::PARAM_ENERGY) * Math::lerp(1.0, interior->get_sun_multiplier(), interior_weight));
		p_moon->set_param(Light3D::PARAM_ENERGY, p_moon->get_param(Light3D::PARAM_ENERGY) * Math::lerp(1.0, interior->get_moon_multiplier(), interior_weight));
	} else if (interior_ambient_environment.is_valid()) {
		set_ambient(*interior_ambient_environment.ptr(), interior_ambient_environment->get_ambient_light_energy());
		interior_ambient_environment.unref();
	}
	if (fog.is_null() && (interior.is_null() || interior_weight <= 0.0)) {
		update_fog_light(nullptr, fog_sun, unadjusted_sun_fog, 1.0, 0.0);
		update_fog_light(nullptr, fog_moon, unadjusted_moon_fog, 1.0, 0.0);
		return;
	}
	update_fog_light(p_sun, fog_sun, unadjusted_sun_fog, fog.is_valid() ? fog->get_sun_scattering() : 1.0,
			interior.is_valid() ? interior_weight * interior->get_sun_scattering_offset() : 0.0);
	update_fog_light(p_moon, fog_moon, unadjusted_moon_fog, fog.is_valid() ? fog->get_moon_scattering() : 1.0,
			interior.is_valid() ? interior_weight * interior->get_moon_scattering_offset() : 0.0);
}

void SkyRigNative::restore_atmospheric_lighting() {
	if (interior_ambient_environment.is_valid()) {
		set_ambient(*interior_ambient_environment.ptr(), interior_ambient_environment->get_ambient_light_energy());
		interior_ambient_environment.unref();
	}
	update_fog_light(nullptr, fog_sun, unadjusted_sun_fog, 1.0, 0.0);
	update_fog_light(nullptr, fog_moon, unadjusted_moon_fog, 1.0, 0.0);
}

} // namespace dynamic_sky
