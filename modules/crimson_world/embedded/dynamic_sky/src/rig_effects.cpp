#include "sky_rig.hpp"

#include "airborne.hpp"
#include "atmosphere_settings.hpp"
#include "live_weather.hpp"
#include "weather_profile.hpp"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr auto HEIGHT_FOG_METHOD = "environment_set_fog_height_integrated";

} // namespace

Camera3D *SkyRigNative::weather_camera() const {
	if (Engine::get_singleton()->is_editor_hint()) {
		return Object::cast_to<Camera3D>(get("_editor_weather_camera"));
	}
	const auto *viewport = is_inside_tree() ? get_viewport() : nullptr;
	return viewport ? viewport->get_camera_3d() : nullptr;
}

Ref<Resource> SkyRigNative::effective_wind_fog_settings() const {
	const Ref<Resource> settings = get("wind_fog_settings");
	const Object *airborne = get("_airborne");
	return settings.is_null() && airborne ? Ref<Resource>(airborne->get("wind_fog_settings")) : settings;
}

void SkyRigNative::trigger_lightning() {
	if (space_mode()) {
		return;
	}
	Object *preview = get("_preview_lightning");
	Object *strikes = get("_strikes");
	auto *camera = Object::cast_to<Camera3D>(get("_editor_weather_camera"));
	if (preview && camera) {
		preview->call("preview_near_observer", camera);
	} else if (strikes && !Engine::get_singleton()->is_editor_hint()) {
		strikes->call("strike_near_observer");
	}
}

void SkyRigNative::trigger_lightning_at(Vector3 position) {
	Object *strikes = get("_strikes");
	if (strikes && !Engine::get_singleton()->is_editor_hint() && !space_mode()) {
		strikes->call("strike_at", position);
	}
}

void SkyRigNative::on_lightning_struck(Vector3 position, double intensity) {
	if (space_mode()) {
		return;
	}
	const bool editor = Engine::get_singleton()->is_editor_hint();
	auto *effect = Object::cast_to<Node>(get(editor ? "_preview_lightning" : "_strikes"));
	if (!effect) {
		return;
	}
	set("_flash_remaining", effect->is_processing() ? 0.0 : Math::max(double(get("lightning_duration")), 0.05));
	set("_flash_intensity", intensity);
	set("_flash_world_position", effect->call("get_flash_position"));
	if (editor) {
		apply_sky();
		return;
	}
	Object *exposure = get("_exposure");
	if (exposure && effect->is_processing()) {
		exposure->call("hold_night_storm_exposure");
	}
	Object *audio = get("_audio");
	const double thunder_exposure = get("_thunder_exposure");
	if (audio && thunder_exposure > 0.0) {
		Ref<AudioStream> thunder_sound;
		Ref<AudioStream> sheltered_sound;
		if (auto *weather = get_weather_simulation()) {
			weather->collect_zones(get_world_3d(), get_tree());
			const Ref<DynamicSkyWeather> profile = SkyLiveWeatherNative::preview_profile(weather->get_dominant_profile_at(position));
			if (profile.is_valid()) {
				if (const Ref<DynamicSkyWeatherAudioClips> clips = profile->get_audio_clips(); clips.is_valid()) {
					thunder_sound = clips->get_thunder();
					sheltered_sound = clips->get_thunder_sheltered();
				}
				if (thunder_sound.is_null()) {
					thunder_sound = profile->get_thunder_sound();
				}
			}
		}
		if (sheltered_sound.is_valid()) {
			audio->call("play_thunder", position, intensity * thunder_exposure, thunder_sound, sheltered_sound);
		} else if (thunder_sound.is_valid()) {
			audio->call("play_thunder", position, intensity * thunder_exposure, thunder_sound);
		} else {
			audio->call("play_thunder", position, intensity * thunder_exposure);
		}
	}
	emit_signal("lightning_struck", position, intensity);
}

void SkyRigNative::advance_lightning(double delta, Camera3D *editor_camera) {
	auto *effect = Object::cast_to<Node>(get(Engine::get_singleton()->is_editor_hint() ? "_preview_lightning" : "_strikes"));
	const Dictionary view = get("_view_weather");
	const double bolt = view.get(StringName("lightning_rate"), 0.0);
	const double sheet = view.get(StringName("sheet_lightning_rate"), 0.0);
	const double rate = bolt + sheet;
	const Ref<RandomNumberGenerator> rng = get("_lightning_rng");
	if (!effect || rng.is_null() || rate < 0.05 || space_mode()) {
		set("_lightning_budget", 0.0);
		return;
	}
	double budget = get("_lightning_budget");
	if (budget == 0.0) {
		budget = rng->randf_range(0.32, 0.55);
	}
	budget -= rate * delta / 60.0;
	if (budget <= 0.0 && double(get("_flash_remaining")) == 0.0 && !effect->is_processing()) {
		const bool sheet_only = sheet > 0.0 && rng->randf() * rate >= bolt;
		if (editor_camera) {
			effect->call("preview_near_observer", editor_camera, sheet_only);
		} else {
			effect->call("strike_near_observer", sheet_only);
		}
		budget = rng->randf_range(0.56, 1.44);
	}
	set("_lightning_budget", budget);
}

void SkyRigNative::apply_weather_height_fog() {
	const Ref<Environment> environment = get("_environment");
	const bool weather_driven_height = get("drive_height_fog_from_weather");
	const auto interior = active_interior_settings();
	const auto volumetric = active_volumetric_fog_settings();
	const double interior_offset = interior.is_valid() ? interior_weight * interior->get_fog_start_offset() : 0.0;
	if (environment.is_null() || (!weather_driven_height && interior_offset <= 0.0 && volumetric.is_null()) ||
			environment->get_fog_mode() != Environment::FOG_MODE_EXPONENTIAL) {
		restore_authored_height_fog();
		return;
	}
	auto *renderer = RenderingServer::get_singleton();
	if (!renderer->has_method(HEIGHT_FOG_METHOD) || renderer->get_current_rendering_method() != "forward_plus") {
		return;
	}
	// Override the renderer RID while retaining the Environment resource's authored values.
	const Dictionary view = get("_view_weather");
	const double falloff = weather_driven_height ? double(view[StringName("fog_height_falloff")]) : double(environment->get("fog_height_falloff"));
	const double start = weather_driven_height ? double(view[StringName("fog_start_distance")]) : double(environment->get("fog_start_distance"));
	const double volume_reach = volumetric.is_valid() ? volumetric->get_distance() : 0.0;
	renderer->call(HEIGHT_FOG_METHOD, environment->get_rid(), true, falloff, Math::max(start + interior_offset, volume_reach));
	height_fog_environment = environment;
}

void SkyRigNative::restore_authored_height_fog() {
	const Ref<Environment> previous = height_fog_environment;
	height_fog_environment.unref();
	if (previous.is_valid()) {
		RenderingServer::get_singleton()->call(HEIGHT_FOG_METHOD, previous->get_rid(), previous->get("fog_height_integrated"),
				previous->get("fog_height_falloff"), previous->get("fog_start_distance"));
	}
}

double SkyRigNative::rainbow_target() const {
	const auto *weather = get_weather_simulation();
	const Ref<Resource> settings = get("rainbow_settings");
	const Dictionary view = weather ? Dictionary(weather->get_view()) : Dictionary();
	if (settings.is_null() || view.is_empty()) {
		return 0.0;
	}
	return settings->call("weather_target", view.get(StringName("rain"), 0.0), view.get(StringName("fog_amount"), 0.0));
}

void SkyRigNative::advance_rainbow(double delta) {
	const Ref<Resource> settings = get("rainbow_settings");
	set("_rainbow_moisture", settings.is_valid() ? settings->call("advance_strength", get("_rainbow_moisture"), rainbow_target(), delta) : Variant(0.0));
}

void SkyRigNative::apply_rainbow(Camera3D *camera) {
	const Ref<Resource> settings = get("rainbow_settings");
	if (settings.is_null()) {
		set_sky_parameter("rainbow_enabled", false);
		set_sky_parameter("rainbow_strength", 0.0);
		return;
	}
	const bool editor = Engine::get_singleton()->is_editor_hint();
	if (editor) {
		set("_rainbow_moisture", rainbow_target());
	}
	const auto *weather = get_weather_simulation();
	const int64_t mode = cloud_mode();
	double cloud_visibility = 1.0;
	if (mode != CLEAR && weather) {
		cloud_visibility = settings->call("cloud_transmission", weather->get_view()[StringName("cloud_coverage")], mode == VOLUMETRIC);
	}
	double above_clouds = 0.0;
	Object *exposure = get("_exposure");
	if (exposure && camera && !editor) {
		above_clouds = exposure->call("get_above_cloud_suppression", camera->get_global_position(), get_global_position(),
				get_cloud_layer_value("cloud_base_km", 0.60), get_cloud_layer_value("cloud_thickness_km", 0.70), mode, space_mode());
	}
	const auto *sun = Object::cast_to<DirectionalLight3D>(get("_sun"));
	const double energy = sun ? sun->get_param(Light3D::PARAM_ENERGY) : 0.0;
	settings->call("apply_to", get("_sky_material"), get("_rainbow_moisture"), energy / Math::max(double(get("sun_energy")), 0.0001),
			cloud_visibility, above_clouds, bool(get("_observer_underwater")) ? 1.0 : 0.0, space_mode());
}

double SkyRigNative::night_storm_weight(double rain, double elevation) {
	Object *exposure = get("_exposure");
	return exposure ? double(exposure->call("get_night_storm_weight", rain, elevation)) : 0.0;
}

Vector2 SkyRigNative::update_camera_weather_exposure(Camera3D *camera, double rain, double dust, double elevation, double delta) {
	Object *exposure = get("_exposure");
	if (!exposure) {
		return {};
	}
	const bool underwater = get("_observer_underwater");
	const double storm = underwater ? 0.0 : night_storm_weight(rain, elevation);
	const Dictionary view = get("_view_weather");
	const auto interior = active_interior_settings();
	const double interior_bias = interior.is_valid() ? interior_weight * interior->get_exposure_bias() : 0.0;
	const auto volumetric = active_volumetric_fog_settings();
	exposure->call("update_camera_exposure", camera, dust, elevation, storm, delta, view[StringName("cloud_coverage")], view[StringName("fog_amount")], interior_bias);
	exposure->call("update_cloud_interior", camera, get("_sky_material"), get("_environment"), get_global_position(),
			!space_mode() && !underwater && cloud_mode() == VOLUMETRIC, volumetric.is_valid() ? volumetric->get_distance() : 0.0);
	return exposure->call("get_night_storm_grade", camera, storm);
}

void SkyRigNative::apply_airborne_weather(Node3D *airborne, double rain, double snow, double dust, Vector2 wind, double delta,
		double elevation, Camera3D *camera, bool collision_enabled) {
	if (!airborne) {
		return;
	}
	double scattering = Math::lerp(1.0, 1.0 / 1.65, daylight_dust_weight(dust, elevation));
	// The distant haze provides the lunar glow, while the near veil stays subdued.
	scattering *= Math::lerp(1.0, 0.42, Math::max(moonlit_dust_weight(dust, elevation), 0.0));
	const Dictionary view = get("_view_weather");
	airborne->set("particles_visible", weather_particles_enabled());
	airborne->call("apply_weather", rain, snow, dust, wind, delta, elevation, camera, collision_enabled,
			get("_airborne_exposure"), view[StringName("fog_amount")], Vector2(view[StringName("wind")]).length(), scattering);
}

void SkyRigNative::apply_underwater_fog_mask(bool underwater, bool fog_updated) {
	const Ref<Environment> environment = get("_environment");
	auto *previous = Object::cast_to<Environment>(ObjectDB::get_instance(underwater_fog_environment));
	if (underwater_fog_environment.is_valid() && (!previous || !underwater || previous != environment.ptr())) {
		if (previous && (previous != environment.ptr() || !fog_updated)) {
			previous->set_volumetric_fog_enabled(underwater_fog_enabled);
		}
		underwater_fog_environment = ObjectID();
	}
	if (underwater && environment.is_valid()) {
		if (!underwater_fog_environment.is_valid()) {
			underwater_fog_environment = ObjectID(environment->get_instance_id());
			const auto *airborne = Object::cast_to<SkyAirborneNative>(get("_airborne"));
			underwater_fog_enabled = airborne ? airborne->get_authored_volumetric_fog_enabled() : environment->is_volumetric_fog_enabled();
		}
		environment->set_volumetric_fog_enabled(false);
	}
}

bool SkyRigNative::weather_particles_enabled() const {
	const Ref<Resource> settings = get("particle_settings");
	return settings.is_null() || bool(settings->get("enabled"));
}

void SkyRigNative::synchronize_particle_draw_distance() {
	if (!Engine::get_singleton()->is_editor_hint()) {
		for (const StringName &field : { StringName("_precipitation"), StringName("_airborne"), StringName("_wind_debris") }) {
			apply_particle_draw_distance(Object::cast_to<Node>(get(field)));
		}
	}
}

void SkyRigNative::apply_particle_draw_distance(Node *effect) {
	if (!effect) {
		return;
	}
	const Ref<Resource> settings = get("particle_settings");
	const Vector2 range = settings.is_valid() ? Vector2(settings->call("get_distance_range")) : Vector2();
	for (const Variant &node : effect->find_children("*", "GPUParticles3D", true, false)) {
		if (auto *particles = Object::cast_to<GPUParticles3D>(node)) {
			particles->set_instance_shader_parameter("weather_particle_distance_range", range);
		}
	}
}

} // namespace dynamic_sky
