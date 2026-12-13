#include "sky_rig.hpp"
#include "airborne_lightning_nodes.hpp"
#include "live_weather.hpp"
#include "surface_materials.hpp"
#include "weather_receivers.hpp"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/core/math.hpp>

namespace dynamic_sky {

using namespace godot;

namespace {

constexpr auto PRECIPITATION_SCENE = "res://addons/dynamic_sky/precipitation/precipitation.tscn";
constexpr auto AIRBORNE_SCENE = "res://addons/dynamic_sky/weather/airborne/airborne_weather.tscn";
constexpr auto WIND_DEBRIS_SCENE = "res://addons/dynamic_sky/weather/wind_debris/wind_debris.tscn";
constexpr auto LIGHTNING_SCENE = "res://addons/dynamic_sky/lightning/lightning.tscn";

Node *instantiate_preview(const char *path) {
	const Ref<PackedScene> scene = ResourceLoader::get_singleton()->load(path);
	return scene.is_valid() ? scene->instantiate() : nullptr;
}

bool preview_is_flashing(const Object *rig) {
	const auto *lightning = Object::cast_to<Node>(rig->get("_preview_lightning"));
	return double(rig->get("_flash_remaining")) > 0.0 || (lightning && lightning->is_processing());
}

} // namespace

void SkyRigNative::update_editor_weather_preview(Camera3D *camera, double delta, Node *scene_root) {
	const Ref<ShaderMaterial> material = get("_sky_material");
	if (!Engine::get_singleton()->is_editor_hint() || !is_node_ready() || material.is_null() || !camera) {
		return;
	}
	const Vector3 position = camera->get_global_position();
	const bool observer_changed = Object::cast_to<Camera3D>(get("_editor_weather_camera")) != camera ||
			Vector3(get("_editor_weather_position")) != position;
	set("_editor_weather_camera", camera);
	set("_editor_weather_position", position);
	update_interior(camera, delta);
	const Ref<Resource> clouds = get("cloud_settings");
	const bool cloud_motion = clouds.is_valid() && bool(clouds->get("preview_cloud_movement"));
	if (cloud_motion) {
		advance_cloud_motion(delta);
	}
	const bool was_flashing = preview_is_flashing(this);
	update_preview_lightning(camera, delta);
	const uint64_t refresh_at = get("_editor_shader_refresh_at");
	if (observer_changed || cloud_motion || was_flashing || preview_is_flashing(this) || Time::get_singleton()->get_ticks_msec() >= refresh_at) {
		apply_sky();
	}
	update_cloud_projector(camera, delta);
	const bool active = !space_mode();
	if (auto *screen = Object::cast_to<DynamicSkyScreenWeather>(get("_screen_weather"))) {
		screen->preview_optics(active ? camera : nullptr);
	}
	const Dictionary view = get("_view_weather");
	const double rain = active ? double(view[StringName("rain")]) : 0.0;
	const double snow = active ? double(view[StringName("snow")]) : 0.0;
	const double dust = active ? double(view[StringName("dust")]) : 0.0;
	const auto wind_settings = get_wind_settings();
	if (wind_settings.is_valid()) {
		set("_wind_phase", get_wind_phase() + delta * SkyWindNative::phase_speed(wind_settings));
		set("_wind_direction_elapsed", get_wind_direction_elapsed() + delta);
	}
	const Vector4 sample = get_view_wind_sample();
	const Vector2 wind(sample.x, sample.z);
	const double elevation = get_sun_direction().y;
	(void)update_camera_weather_exposure(camera, rain, dust, elevation, delta);
	auto *precipitation = Object::cast_to<Node>(get("_preview_precipitation"));
	if (!precipitation && Object::cast_to<Node>(get("_precipitation")) && Math::max(rain, snow) > 0.0) {
		precipitation = instantiate_preview(PRECIPITATION_SCENE);
		if (precipitation) {
			precipitation->set("editor_preview", true);
			precipitation->set("surface_collision_enabled", false);
			precipitation->set("camera_override", camera);
			set("_preview_precipitation", precipitation);
			synchronize_preview_effect_settings();
			add_child(precipitation, false, Node::INTERNAL_MODE_BACK);
		}
	}
	if (precipitation) {
		precipitation->set("camera_override", camera);
		precipitation->call("set_observer_active", weather_particles_enabled());
		precipitation->call("apply_weather", rain, snow, wind, dust, elevation);
	}
	auto *airborne = Object::cast_to<Node3D>(get("_preview_airborne"));
	if (!airborne && Object::cast_to<Node>(get("_airborne")) && (Math::max(rain, Math::max(snow, dust)) > 0.0 || wind.length() > 5.0)) {
		airborne = Object::cast_to<Node3D>(instantiate_preview(AIRBORNE_SCENE));
		if (airborne) {
			airborne->set("editor_preview", true);
			set("_preview_airborne", airborne);
			synchronize_preview_effect_settings();
			add_child(airborne, false, Node::INTERNAL_MODE_BACK);
		}
	}
	if (airborne) {
		airborne->call("bind_environment", get("_environment"));
		apply_airborne_weather(airborne, rain, snow, dust, wind, delta, elevation, camera, false);
	}
	update_preview_wind_debris(camera, wind, delta);
	if (scene_root) {
		apply_preview_surfaces(scene_root, delta);
		if (auto *materials = Object::cast_to<SkyMaterialWeatherPreviewNative>(get("_preview_material_weather"))) {
			materials->update_wind(this, delta);
		}
	}
}

void SkyRigNative::update_preview_wind_debris(Camera3D *camera, Vector2 wind, double delta) {
	const auto *authored = Object::cast_to<Node>(get("_wind_debris"));
	if (!authored || !bool(authored->get("enabled")) || !weather_particles_enabled()) {
		free_preview_node("_preview_wind_debris");
		return;
	}
	const double exposure = get("_airborne_exposure");
	auto *preview = Object::cast_to<Node>(get("_preview_wind_debris"));
	if (!preview) {
		if (wind.length() <= double(authored->get("start_wind_speed")) || exposure <= 0.0) {
			return;
		}
		preview = instantiate_preview(WIND_DEBRIS_SCENE);
		if (!preview) {
			return;
		}
		preview->set("editor_preview", true);
		set("_preview_wind_debris", preview);
		synchronize_preview_effect_settings();
		add_child(preview, false, Node::INTERNAL_MODE_BACK);
	}
	preview->set("camera_override", camera);
	const Dictionary view = get("_view_weather");
	preview->call("apply_weather", wind, view[StringName("gustiness")], delta, exposure);
}

void SkyRigNative::update_preview_lightning(Camera3D *camera, double delta) {
	auto *strikes = Object::cast_to<Node>(get("_strikes"));
	if (!strikes || !bool(strikes->get("preview_flashes")) || space_mode()) {
		clear_preview_lightning();
		return;
	}
	if (!Object::cast_to<Node>(get("_preview_lightning"))) {
		Node *preview = instantiate_preview(LIGHTNING_SCENE);
		if (!preview) {
			return;
		}
		set("_preview_lightning", preview);
		preview->call("copy_preview_settings_from", strikes);
		preview->connect("struck", Callable(this, "_on_lightning_struck"));
		add_child(preview, false, Node::INTERNAL_MODE_BACK);
		if (auto *lightning = Object::cast_to<DirectionalLight3D>(get("_lightning"))) {
			auto *sheet = Object::cast_to<DirectionalLight3D>(lightning->duplicate(0));
			if (sheet) {
				set("_preview_sheet_light", sheet);
				sheet->set_param(Light3D::PARAM_ENERGY, 0.0);
				add_child(sheet, false, Node::INTERNAL_MODE_BACK);
			}
		}
	}
	set("_flash_remaining", Math::max(double(get("_flash_remaining")) - delta, 0.0));
	advance_lightning(delta, camera);
}

void SkyRigNative::free_preview_node(const StringName &property) {
	auto *node = Object::cast_to<Node>(get(property));
	set(property, Variant());
	if (node) {
		node->call("free");
	}
}

void SkyRigNative::clear_preview_lightning() {
	if (!Object::cast_to<Node>(get("_preview_lightning"))) {
		return;
	}
	free_preview_node("_preview_lightning");
	free_preview_node("_preview_sheet_light");
	set("_flash_remaining", 0.0);
	set("_lightning_budget", 0.0);
}

void SkyRigNative::end_editor_weather_preview() {
	if (!Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	const bool was_active = weather_camera() != nullptr;
	set("_editor_weather_camera", Variant());
	clear_interior();
	if (auto *screen = Object::cast_to<DynamicSkyScreenWeather>(get("_screen_weather"))) {
		screen->preview_optics(nullptr);
	}
	if (Object *exposure = get("_exposure")) {
		exposure->call("clear_observer");
	}
	if (Object *projector = get("_cloud_shadows")) {
		projector->call("clear_editor_projection");
		set("_cloud_projector_active", false);
	}
	free_preview_node("_preview_precipitation");
	free_preview_node("_preview_airborne");
	free_preview_node("_preview_wind_debris");
	clear_preview_lightning();
	Array surfaces = get("_preview_surfaces");
	for (const Variant &entry : surfaces) {
		Object *surface = entry;
		if (surface) {
			surface->call("clear_weather_preview");
		}
	}
	surfaces.clear();
	if (Object *materials = get("_preview_material_weather")) {
		materials->call("clear");
	}
	set("_preview_material_refresh", 0.0);
	if (was_active && is_inside_tree() && is_node_ready()) {
		apply_sky();
	}
}

void SkyRigNative::synchronize_preview_effect_settings() {
	auto *precipitation = Object::cast_to<Node>(get("_precipitation"));
	auto *preview_precipitation = Object::cast_to<Node>(get("_preview_precipitation"));
	if (precipitation && preview_precipitation) {
		for (const NodePath &path : { NodePath("Rain"), NodePath("Snowfall") }) {
			Node *authored = precipitation->get_node_or_null(path);
			Node *preview = preview_precipitation->get_node_or_null(path);
			if (authored && preview && preview->get("settings") != authored->get("settings")) {
				preview->set("settings", authored->get("settings"));
			}
		}
	}
	Object *airborne = get("_airborne");
	Object *preview_airborne = get("_preview_airborne");
	auto *authored_native_airborne = Object::cast_to<DynamicSkyAirborneWeather>(airborne);
	auto *preview_native_airborne = Object::cast_to<DynamicSkyAirborneWeather>(preview_airborne);
	if (authored_native_airborne && preview_native_airborne) {
		preview_native_airborne->copy_visual_settings_from(*authored_native_airborne);
	} else if (airborne && preview_airborne) {
		const Ref<Script> script = airborne->get_script();
		if (script.is_valid()) {
			for (const Variant &entry : script->get_script_property_list()) {
				const Dictionary property = entry;
				const int64_t usage = property[StringName("usage")];
				if ((usage & PROPERTY_USAGE_SCRIPT_VARIABLE) && (usage & PROPERTY_USAGE_EDITOR)) {
					const StringName name = property[StringName("name")];
					preview_airborne->set(name, airborne->get(name));
				}
			}
		}
		preview_airborne->set("dust_particle_density_scale", airborne->get("dust_particle_density_scale"));
	}
	Object *preview_debris = get("_preview_wind_debris");
	Object *authored_debris = get("_wind_debris");
	if (preview_debris && authored_debris) {
		preview_debris->call("copy_visual_settings_from", authored_debris);
	}
	Object *preview_lightning = get("_preview_lightning");
	Object *authored_lightning = get("_strikes");
	if (preview_lightning && authored_lightning) {
		preview_lightning->call("copy_preview_settings_from", authored_lightning);
	}
	apply_particle_draw_distance(preview_precipitation);
	apply_particle_draw_distance(Object::cast_to<Node>(preview_airborne));
	apply_particle_draw_distance(Object::cast_to<Node>(preview_debris));
}

void SkyRigNative::apply_preview_surfaces(Node *scene_root, double delta) {
	Object *materials = get("_preview_material_weather");
	if (!materials) {
		return;
	}
	const Variant hour = get("time_of_day");
	materials->call("apply_time", hour);
	const double remaining = double(get("_preview_material_refresh")) - delta;
	if (remaining > 0.0) {
		set("_preview_material_refresh", remaining);
		return;
	}
	set("_preview_material_refresh", 0.5);
	const auto world = get_world_3d();
	const Array previous = get("_preview_surfaces");
	Array current = previous.duplicate();
	current.clear();
	const Ref<Resource> profile = space_mode() ? Ref<Resource>() : SkyLiveWeatherNative::preview_profile(Ref<Resource>(call("_starting_profile")));
	double temperature = get_clear_temperature();
	const auto *weather = get_weather_simulation();
	if (profile.is_valid() && weather && weather->uses_global_monthly_temperature()) {
		// The preview surface sampler adds the preset offset to its base input.
		temperature -= double(profile->get("temperature_offset"));
	}
	materials->call("apply", scene_root, world, profile, temperature, get("material_weather_settings"), hour, get_sun_direction().y);
	if (profile.is_valid()) {
		for (const Variant &entry : get_tree()->get_nodes_in_group("dynamic_sky_surfaces")) {
			auto *surface = Object::cast_to<Node>(entry);
			if (surface && scene_root->is_ancestor_of(surface) && surface->call("get_surface_world") == Variant(world)) {
				surface->call("preview_weather", profile, temperature);
				current.push_back(surface);
			}
		}
	}
	for (const Variant &entry : previous) {
		Object *surface = entry;
		if (surface && !current.has(entry)) {
			surface->call("clear_weather_preview");
		}
	}
	set("_preview_surfaces", current);
}

void SkyRigNative::refresh_editor_sky_authoring() {
	if (Engine::get_singleton()->is_editor_hint() && is_node_ready()) {
		set("_editor_shader_refresh_at", 0);
		apply_sky();
	}
}

void SkyRigNative::refresh_editor_material_parameters() {
	const uint64_t now = Time::get_singleton()->get_ticks_msec();
	if (!Engine::get_singleton()->is_editor_hint() || now < uint64_t(get("_editor_shader_refresh_at"))) {
		return;
	}
	set("_editor_shader_refresh_at", now + 250);
	Object *adapter = get("_editor_sky_material");
	if (!adapter) {
		return;
	}
	const Dictionary changes = adapter->call("refresh");
	Dictionary bases = get("_sky_parameter_bases");
	for (const Variant &entry : changes.keys()) {
		const StringName parameter = entry;
		if ((parameter == StringName("cloud_mode") && int(get("cloud_mode")) >= 0) ||
				(parameter == StringName("sky_color_mode") && int(get("color_mode")) >= 0) ||
				(parameter == StringName("volumetric_quality") && int(get("volumetric_quality")) >= 0)) {
			continue;
		}
		if (bases.has(parameter)) {
			bases[parameter] = changes[parameter];
		} else {
			set_sky_parameter(parameter, changes[parameter]);
		}
	}
}

} // namespace dynamic_sky
